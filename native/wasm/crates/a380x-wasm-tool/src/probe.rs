//! `probe`: run FlyByWire's WASM modules outside X-Plane and report what they need.

use std::collections::{BTreeMap, BTreeSet};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use msfs_host::{GaugeHandle, LoadOptions, MsfsModule, NamedVars, NetPolicy, NullRender, World, panel};
use serde_json::json;

use crate::arg;
use crate::parked::ParkedSim;

type Res<T> = Result<T, Box<dyn std::error::Error>>;

/// `<package>/SimObjects/AirPlanes/<aircraft>/panel` holding a panel.cfg with WASM gauges.
pub fn find_panel(package: &Path) -> Res<PathBuf> {
    let planes = package.join("SimObjects").join("AirPlanes");
    let mut found = Vec::new();
    for e in std::fs::read_dir(&planes).map_err(|e| format!("{}: {e} (not an MSFS aircraft package?)", planes.display()))? {
        let panel = e?.path().join("panel");
        if let Ok(cfg) = std::fs::read_to_string(panel.join("panel.cfg")) {
            if cfg.contains("wasm_module=") {
                found.push(panel);
            }
        }
    }
    found.sort();
    found.into_iter().next().ok_or_else(|| format!("no panel.cfg with WASM gauges under {}", planes.display()).into())
}

pub struct Loaded {
    pub file: String,
    pub module: MsfsModule,
    pub gauges: Vec<(String, GaugeHandle)>,
    pub compile_s: f64,
    pub init_s: f64,
}

/// Compile (cached), instantiate and start every WASM module panel.cfg declares, sharing one L:var store.
pub fn load_all(package: &Path, work: &Path, cache: &Path, only: Option<&[String]>, lvars: &NamedVars, world: &World, log: Arc<Mutex<Vec<String>>>) -> Res<Vec<Loaded>> {
    load_all_with(package, work, cache, only, lvars, world, log, &|| Box::new(ParkedSim::new()))
}

/// As `load_all`, with the simulator each module instance gets.
#[allow(clippy::too_many_arguments)]
pub fn load_all_with(
    package: &Path,
    work: &Path,
    cache: &Path,
    only: Option<&[String]>,
    lvars: &NamedVars,
    world: &World,
    log: Arc<Mutex<Vec<String>>>,
    make_sim: &dyn Fn() -> Box<dyn msfs_host::SimBackend>,
) -> Res<Vec<Loaded>> {
    let panel_dir = find_panel(package)?;
    let cfg = std::fs::read_to_string(panel_dir.join("panel.cfg"))?;
    let mut by_module: BTreeMap<String, Vec<msfs_host::GaugeSpec>> = BTreeMap::new();
    for g in panel::parse(&cfg).into_iter().filter(|g| !g.wasm_module.is_empty()) {
        if only.is_some_and(|o| !o.iter().any(|n| *n == g.gauge.name || *n == g.wasm_module)) {
            continue;
        }
        by_module.entry(g.wasm_module.clone()).or_default().push(g.gauge);
    }
    let engine = msfs_host::engine()?;
    let mut out = Vec::new();
    for (file, specs) in by_module {
        let wasm = panel_dir.join(&file);
        let t0 = Instant::now();
        let module = {
            let log = log.clone();
            msfs_host::compile(&engine, &wasm, Some(cache), &mut |m| log.lock().unwrap().push(format!("[{file}] {m}")))?
        };
        let compile_s = t0.elapsed().as_secs_f64();
        let opts = LoadOptions {
            wasm: wasm.clone(),
            package_root: package.to_path_buf(),
            work_dir: work.to_path_buf(),
            cache_dir: Some(cache.to_path_buf()),
            net: NetPolicy::Disabled,
            inherit_stdio: false,
            call_budget: Duration::from_millis(500),
            init_budget: Duration::from_secs(30),
            lvars: Some(lvars.clone()),
            world: Some(world.clone()),
        };
        let t1 = Instant::now();
        let sink = log.clone();
        let tag = file.clone();
        let mut m = MsfsModule::instantiate(
            &engine,
            &module,
            &opts,
            make_sim(),
            Box::new(NullRender::default()),
            Box::new(move |s: &str| sink.lock().unwrap().push(format!("[{tag}] {s}"))),
        )?;
        let mut gauges = Vec::new();
        for spec in specs {
            let name = format!("{}({})", spec.name, spec.params);
            match m.add_gauge(spec) {
                Ok(h) => gauges.push((name, h)),
                Err(e) => log.lock().unwrap().push(format!("[{file}] {name} could not start: {e:?}")),
            }
        }
        out.push(Loaded { file, module: m, gauges, compile_s, init_s: t1.elapsed().as_secs_f64() });
    }
    Ok(out)
}

pub fn run(args: &[String]) -> Res<()> {
    let package = PathBuf::from(args.first().filter(|a| !a.starts_with("--")).ok_or("probe needs the package folder")?);
    let frames: u32 = arg(args, "--frames").and_then(|v| v.parse().ok()).unwrap_or(300);
    let out = PathBuf::from(arg(args, "--out").unwrap_or_else(|| "build/probe/a380x-report.json".into()));
    let cache = PathBuf::from(arg(args, "--cache").unwrap_or_else(|| "build/cache".into()));
    let only: Option<Vec<String>> = arg(args, "--only").map(|s| s.split(',').map(str::to_string).collect());
    let work = out.parent().unwrap_or(Path::new(".")).join("work");
    std::fs::create_dir_all(&work)?;
    std::fs::create_dir_all(&cache)?;

    let log = Arc::new(Mutex::new(Vec::<String>::new()));
    let lvars = NamedVars::default();
    let world = World::default();
    let mut loaded = load_all(&package, &work, &cache, only.as_deref(), &lvars, &world, log.clone())?;
    for l in &loaded {
        println!("{}: compiled {:.1}s, started {:.1}s, gauges {:?}", l.file, l.compile_s, l.init_s, l.gauges.iter().map(|g| &g.0).collect::<Vec<_>>());
    }

    let dt = 1.0f32 / 30.0;
    let mut ms: BTreeMap<String, f64> = BTreeMap::new();
    for frame in 0..frames {
        for l in loaded.iter_mut() {
            let t = Instant::now();
            if let Err(e) = l.module.update(dt) {
                log.lock().unwrap().push(format!("[{}] frame {frame}: update failed: {e:?}", l.file));
            }
            for (_, h) in l.gauges.clone() {
                let _ = l.module.draw(h, (0.0, 0.0), dt as f64);
            }
            *ms.entry(l.file.clone()).or_default() += t.elapsed().as_secs_f64() * 1e3;
        }
    }

    let lines = log.lock().unwrap().clone();
    let unknown: BTreeSet<String> = lines
        .iter()
        .filter_map(|l| {
            let i = l.find("unknown import")?;
            Some(l[i..].split(['\n', '\\']).next().unwrap_or("").chars().take(160).collect())
        })
        .collect();
    let mut modules = Vec::new();
    for l in &loaded {
        let s = l.module.stats();
        let alive: Vec<_> = l.gauges.iter().map(|(n, h)| json!({"gauge": n, "running": l.module.gauge_alive(*h)})).collect();
        modules.push(json!({
            "module": l.file,
            "compile_s": l.compile_s,
            "start_s": l.init_s,
            "gauges": alive,
            "ms_per_frame": ms.get(&l.file).copied().unwrap_or(0.0) / frames.max(1) as f64,
            "calls": s.calls,
            "simvars_read": s.simvars,
            "simvars_written": s.simvar_writes,
            "key_events": s.key_events.iter().map(|(k, v)| (k.to_string(), *v)).collect::<BTreeMap<_, _>>(),
            "sim_events": s.sim_events,
            "system_events": s.system_events,
            "data_definitions": s.data_defs,
            "client_data": s.client_data,
            "calculator_code": s.calc_code,
            "commbus_registered": s.commbus_registered,
            "commbus_called": s.commbus_called,
            "files": s.io_paths,
            "notes": s.notes,
        }));
    }
    let lv = lvars.snapshot();
    let report = json!({
        "package": package.display().to_string(),
        "frames": frames,
        "dt": dt,
        "modules": modules,
        "unknown_imports_called": unknown,
        "client_data_areas": world.area_names(),
        "lvars_count": lv.len(),
        "lvars": lv.iter().map(|(n, v)| (n.clone(), *v)).collect::<BTreeMap<_, _>>(),
        "log": lines,
    });
    if let Some(dir) = out.parent() {
        std::fs::create_dir_all(dir)?;
    }
    std::fs::write(&out, serde_json::to_vec_pretty(&report)?)?;
    for l in &loaded {
        let dead: Vec<_> = l.gauges.iter().filter(|(_, h)| !l.module.gauge_alive(*h)).map(|g| g.0.clone()).collect();
        println!(
            "{}: {:.3} ms/frame, gauges stopped: {:?}",
            l.file,
            ms.get(&l.file).copied().unwrap_or(0.0) / frames.max(1) as f64,
            dead
        );
    }
    println!("unknown MSFS functions called: {}", unknown.len());
    for u in &unknown {
        println!("  {u}");
    }
    println!("L:vars: {}", lv.len());
    println!("report: {}", out.display());
    for l in loaded.iter_mut() {
        l.module.kill_all();
    }
    Ok(())
}
