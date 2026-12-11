//! `import`: the FlyByWire A380X MSFS package (dropped as a folder) into an X-Plane A380X.
//!
//!   a380x-wasm-tool import <package> [--aircraft <X-Plane A380X folder>] [--plugins <dir>] [--frames N]
//!   a380x-wasm-tool uninstall [--aircraft <folder>]
//!
//! 1. Checks the package (FlyByWire Simulations, A380X, panel.cfg with WASM gauges).
//! 2. Copies what the modules use into <aircraft>/plugins/A380XWasm/msfs (MSFS layout, ~6 MB of the 4 GB):
//!    layout.json, manifest.json, a380x_build_info.json, the panel folder (the .wasm modules, panel.cfg) and
//!    the aircraft .cfg files.
//! 3. Installs the plugin (mac_x64 universal, win_x64) from <plugins>, the simvar mapping (simvars.lua) and
//!    config.json (shadow mode) unless they exist (the user's edits are kept).
//! 4. Runs every module outside X-Plane from the installed copy (the probe) and writes report.json.
//! 5. Sounds: checks the package's Wwise files against the ones the installed FlyByWire sound pack
//!    (plugins/A380XAvionics/sounds/fbw) was built from.
//! 6. Writes import.json (package version, file hashes, what was installed).

use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};

use msfs_host::{NamedVars, World};
use serde_json::json;
use sha2::{Digest, Sha256};

use crate::arg;
use crate::probe::{find_panel, load_all};

type Res<T> = Result<T, Box<dyn std::error::Error>>;

const SIMVARS_LUA: &str = include_str!("../../../xplane/simvars.lua");
const SYSTEMS_LUA: &str = include_str!("../../../xplane/systems.lua");
const CONFIG_JSON: &str = r#"{
  "shadow": false,
  "start_flt": "runway.FLT",
  "gauges": ["systems", "fbw", "Gauge_Fadec", "Gauge_Extra_Backend"],
  "owns": ["flight_controls", "displays", "engines", "autopilot", "fuel", "electrics", "hydraulics", "gear", "flaps", "spoilers", "brakes", "steering", "adirs", "pitch_trim"],
  "fqms_stand_in": true,
  "_comment": "owns: the systems FlyByWire's modules run (a380x/wasm/owns; the matching A380XAvionics systems stand down while the four backend gauges run). Take a name out and A380XAvionics (or A380XTrim for pitch_trim) runs that system again. shadow true: nothing FlyByWire computes is applied. start_flt: the package flight file whose cockpit state (LocalVars, fuel system) FlyByWire starts in. fqms_stand_in: keep the feed tanks topped up from the transfer tanks (FlyByWire's fuel management is JavaScript). Add \"terronnd\" to gauges for FBW's terrain display module. systems.lua: the cockpit and X-Plane side of each system."
}
"#;
/// The Wwise packages the installed FlyByWire sound pack was built from (tools/sound_fbw_stage.py).
const SOUND_SOURCES: [(&str, &str); 3] = [
    ("FBW_A320_NEO_1.PC.PCK", "30d8ef9e80f89476d7541b186cde47e054493ee01090a04bb47e1f516e944060"),
    ("FBW_A320_NEO_2.PC.PCK", "ece812d8588cc1e02a681aff1f2c361d4eb991088b78abc50e073fbd80486c8f"),
    ("FBW_A320_NEO_3.PC.PCK", "7b9b527ec390189deb5577f7b519b4e0d30173cba9ae84c32b9589d463286a6f"),
];

fn sha256(path: &Path) -> Res<String> {
    let mut h = Sha256::new();
    let mut f = std::fs::File::open(path)?;
    std::io::copy(&mut f, &mut h)?;
    Ok(h.finalize().iter().map(|b| format!("{b:02x}")).collect())
}

/// The X-Plane A380X: --aircraft, else "A380X-XP12 Latest" in the usual Steam X-Plane 12 folder.
fn aircraft_dir(args: &[String]) -> Res<PathBuf> {
    if let Some(a) = arg(args, "--aircraft") {
        return Ok(PathBuf::from(a));
    }
    let home = std::env::var_os("HOME").or_else(|| std::env::var_os("USERPROFILE")).map(PathBuf::from).unwrap_or_default();
    let candidates = [
        home.join("Library/Application Support/Steam/steamapps/common/X-Plane 12/Aircraft/A380X-XP12 Latest"),
        PathBuf::from("C:/Program Files (x86)/Steam/steamapps/common/X-Plane 12/Aircraft/A380X-XP12 Latest"),
        PathBuf::from("C:/X-Plane 12/Aircraft/A380X-XP12 Latest"),
    ];
    candidates.into_iter().find(|p| p.is_dir()).ok_or_else(|| "X-Plane A380X folder not found: pass --aircraft <folder>".into())
}

/// Plugin binaries: --plugins, else `plugins` next to the tool (or the app bundle's Resources).
fn plugins_dir(args: &[String]) -> Option<PathBuf> {
    if let Some(p) = arg(args, "--plugins") {
        return Some(PathBuf::from(p));
    }
    let exe = std::env::current_exe().ok()?;
    let dir = exe.parent()?.to_path_buf();
    [dir.join("plugins"), dir.join("../Resources/plugins")].into_iter().find(|p| p.join("mac_x64").is_dir() || p.join("win_x64").is_dir())
}

/// macOS metadata files (AppleDouble "._x" on non-APFS drives, .DS_Store) are not package content.
fn is_junk(name: &std::ffi::OsStr) -> bool {
    let n = name.to_string_lossy();
    n.starts_with("._") || n == ".DS_Store"
}

fn copy_file(from: &Path, to: &Path) -> Res<()> {
    if let Some(d) = to.parent() {
        std::fs::create_dir_all(d)?;
    }
    std::fs::copy(from, to).map_err(|e| format!("{} -> {}: {e}", from.display(), to.display()))?;
    Ok(())
}

pub fn run(args: &[String]) -> Res<()> {
    let package = PathBuf::from(args.first().filter(|a| !a.starts_with("--")).ok_or("import needs the package folder")?);
    let manifest: serde_json::Value = serde_json::from_slice(&std::fs::read(package.join("manifest.json")).map_err(|e| format!("{}: {e} (drop the flybywire-aircraft-a380-842 folder)", package.join("manifest.json").display()))?)?;
    let creator = manifest.get("creator").and_then(|v| v.as_str()).unwrap_or("");
    let title = manifest.get("title").and_then(|v| v.as_str()).unwrap_or("");
    let version = manifest.get("package_version").and_then(|v| v.as_str()).unwrap_or("?");
    if !creator.contains("FlyByWire") || !title.contains("A380") {
        return Err(format!("not the FlyByWire A380X package (creator \"{creator}\", title \"{title}\"). This tool imports FlyByWire's open-source A380X only.").into());
    }
    let panel = find_panel(&package)?;
    let aircraft_cfg_dir = panel.parent().ok_or("panel folder has no parent")?.to_path_buf();
    let plane = aircraft_cfg_dir.file_name().map(|s| s.to_string_lossy().into_owned()).unwrap_or_default();
    let aircraft = aircraft_dir(args)?;
    let dest = aircraft.join("plugins").join("A380XWasm");
    let msfs = dest.join("msfs");
    println!("FlyByWire {title} {version}\n  from {}\n  into {}", package.display(), dest.display());

    // 2. the package subset, MSFS layout
    if msfs.exists() {
        std::fs::remove_dir_all(&msfs)?;
    }
    let mut copied = Vec::new();
    for top in ["layout.json", "manifest.json", "a380x_build_info.json"] {
        if package.join(top).is_file() {
            copy_file(&package.join(top), &msfs.join(top))?;
            copied.push(top.to_string());
        }
    }
    let rel_plane = PathBuf::from("SimObjects").join("AirPlanes").join(&plane);
    for e in std::fs::read_dir(&panel)?.flatten() {
        let p = e.path();
        if p.is_file() && !is_junk(&e.file_name()) {
            let rel = rel_plane.join("panel").join(e.file_name());
            copy_file(&p, &msfs.join(&rel))?;
            copied.push(rel.display().to_string());
        }
    }
    for e in std::fs::read_dir(&aircraft_cfg_dir)?.flatten() {
        let p = e.path();
        // the .cfg files and the flight files (.FLT: the start states' cockpit L:vars)
        if p.is_file() && !is_junk(&e.file_name()) && p.extension().is_some_and(|x| x.eq_ignore_ascii_case("cfg") || x.eq_ignore_ascii_case("flt")) {
            let rel = rel_plane.join(e.file_name());
            copy_file(&p, &msfs.join(&rel))?;
            copied.push(rel.display().to_string());
        }
    }
    let mut modules = Vec::new();
    for e in std::fs::read_dir(msfs.join(&rel_plane).join("panel"))?.flatten() {
        if !is_junk(&e.file_name()) && e.path().extension().is_some_and(|x| x == "wasm") {
            modules.push(json!({"file": e.file_name().to_string_lossy(), "bytes": e.metadata()?.len(), "sha256": sha256(&e.path())?}));
        }
    }
    println!("  copied {} files ({} WASM modules)", copied.len(), modules.len());

    // 3. plugin, mapping, config
    let mut installed = Vec::new();
    match plugins_dir(args) {
        Some(dir) => {
            for (platform, file) in [("mac_x64", "A380XWasm.xpl"), ("win_x64", "A380XWasm.xpl")] {
                let src = dir.join(platform).join(file);
                if src.is_file() {
                    copy_file(&src, &dest.join(platform).join(file))?;
                    installed.push(format!("{platform}/{file}"));
                }
            }
        }
        None => println!("  no plugin binaries next to the tool (--plugins <dir>): the plugin itself was not installed"),
    }
    let refresh = args.iter().any(|a| a == "--refresh");
    for (name, text) in [("simvars.lua", SIMVARS_LUA), ("systems.lua", SYSTEMS_LUA), ("config.json", CONFIG_JSON)] {
        let p = dest.join(name);
        let current = std::fs::read_to_string(&p).ok();
        if current.as_deref() == Some(text) {
            continue;
        }
        if current.is_some() && !refresh {
            println!("  kept your {name} (--refresh replaces it; yours is kept as {name}.bak)");
        } else {
            if current.is_some() {
                std::fs::copy(&p, dest.join(format!("{name}.bak")))?;
                println!("  replaced {name} (previous one: {name}.bak)");
            }
            std::fs::write(&p, text)?;
            installed.push(name.to_string());
        }
    }
    println!("  installed: {}", installed.join(", "));

    // 4. probe from the installed copy
    let frames: u32 = arg(args, "--frames").and_then(|v| v.parse().ok()).unwrap_or(180);
    let work = std::env::temp_dir().join(format!("a380x-wasm-import-{}", std::process::id()));
    std::fs::create_dir_all(&work)?;
    let log = Arc::new(Mutex::new(Vec::<String>::new()));
    let (lvars, world) = (NamedVars::default(), World::default());
    let mut loaded = load_all(&msfs, &work, &dest.join("cache"), None, &lvars, &world, log.clone())?;
    for _ in 0..frames {
        for l in loaded.iter_mut() {
            let _ = l.module.update(1.0 / 30.0);
            for (_, h) in l.gauges.clone() {
                let _ = l.module.draw(h, (0.0, 0.0), 1.0 / 30.0);
            }
        }
    }
    let mut probe = Vec::new();
    let mut all_running = true;
    for l in loaded.iter_mut() {
        let running: Vec<_> = l.gauges.iter().map(|(n, h)| (n.clone(), l.module.gauge_alive(*h))).collect();
        all_running &= running.iter().all(|r| r.1);
        println!("  {}: {}", l.file, running.iter().map(|(n, ok)| format!("{n} {}", if *ok { "runs" } else { "STOPPED" })).collect::<Vec<_>>().join(", "));
        probe.push(json!({"module": l.file, "gauges": running.iter().map(|(n, ok)| json!({"gauge": n, "running": ok})).collect::<Vec<_>>()}));
        l.module.kill_all();
    }
    let lines = log.lock().unwrap().clone();
    let problems: Vec<&String> = lines.iter().filter(|l| l.contains("trapped") || l.contains("unknown import") || l.contains("could not start")).collect();
    let _ = std::fs::remove_dir_all(&work);
    std::fs::write(dest.join("report.json"), serde_json::to_vec_pretty(&json!({"frames": frames, "modules": probe, "lvars": lvars.len(), "problems": problems, "log": lines}))?)?;
    println!("  probe: {frames} frames outside X-Plane, {} L:vars, {}", lvars.len(), if all_running { "every gauge running".to_string() } else { format!("{} problems (report.json)", problems.len()) });

    // 5. sounds
    let sound_dir = aircraft_cfg_dir.join("sound");
    let mut sounds = Vec::new();
    let mut same = true;
    for (name, expected) in SOUND_SOURCES {
        let found = std::fs::read_dir(&sound_dir).ok().and_then(|d| d.flatten().find(|e| !is_junk(&e.file_name()) && e.file_name().to_string_lossy().eq_ignore_ascii_case(name)).map(|e| e.path()));
        let hash = match &found {
            Some(p) => sha256(p)?,
            None => String::new(),
        };
        same &= hash == expected;
        sounds.push(json!({"file": name, "sha256": hash, "pack_source": expected, "same": hash == expected}));
    }
    let pack = aircraft.join("plugins").join("A380XAvionics").join("sounds").join("fbw").join("events.txt");
    let sound_status = if same && pack.is_file() {
        "the installed FlyByWire sound pack (plugins/A380XAvionics/sounds/fbw) was built from these exact Wwise files: current".to_string()
    } else if same {
        "same Wwise files as the sound pack, but no pack is installed: install sounds-20261129 (install.py)".to_string()
    } else {
        "these Wwise files differ from the ones the sound pack was built from: rebuild it with tools/sound_fbw_stage.py, sound_port_map.py and fbw_sound_pack.py (needs FlyByWire's source checkout and vgmstream)".to_string()
    };
    println!("  sounds: {sound_status}");

    // 6. record
    std::fs::write(
        dest.join("import.json"),
        serde_json::to_vec_pretty(&json!({
            "package": package.display().to_string(),
            "title": title,
            "version": version,
            "aircraft_folder": plane,
            "modules": modules,
            "copied": copied,
            "installed": installed,
            "probe_all_running": all_running,
            "sounds": sounds,
            "sound_status": sound_status,
            "licence": "FlyByWire A380X: GPL-3.0 code (the WASM modules). FlyByWire's audio licence is unconfirmed: the sound pack stays local.",
        }))?,
    )?;
    println!("done: start X-Plane with the A380X; Log.txt shows \"A380X WASM:\" lines. Undo: a380x-wasm-tool uninstall");
    Ok(())
}

pub fn uninstall(args: &[String]) -> Res<()> {
    let dest = aircraft_dir(args)?.join("plugins").join("A380XWasm");
    if !dest.join("import.json").is_file() {
        return Err(format!("{} was not installed by this tool (no import.json): left alone", dest.display()).into());
    }
    std::fs::remove_dir_all(&dest)?;
    println!("removed {}", dest.display());
    Ok(())
}
