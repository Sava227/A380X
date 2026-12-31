//! A380XWasm: FlyByWire's A380X WASM modules in X-Plane 12 (docs/WASM_HOST.md).
//!
//! The drop tool (`a380x-wasm-tool import`) copies the modules from the FlyByWire MSFS package into
//! `plugins/A380XWasm/msfs/` (MSFS layout, panel.cfg included). Each module the panel.cfg declares as a
//! WasmInstrument gauge (systems, fbw, Gauge_Fadec, Gauge_Extra_Backend; terronnd when enabled) runs here
//! every flight loop under wasmtime against the emulated MSFS API (msfs-host): one shared L:var store and one
//! shared world (client data, events, CommBus), as in MSFS.
//!
//! X-Plane side:
//!  - A:vars the modules read come from `simvars.lua` (MSFS simvar -> dataref / Lua function, base units);
//!  - config.json "shadow": false (the default since 2026-12-01): FlyByWire's flight laws fly the aircraft
//!    (fctl.rs: stick -> fbw.wasm -> systems.wasm -> surfaces, through X-Plane's artificial-stability channel; the
//!    A380XAvionics C law steps aside). "shadow": true: nothing is applied;
//!  - config.json "owns": the systems FlyByWire runs, published as a380x/wasm/owns (link.rs) while the gauges each of
//!    them needs run; A380XAvionics' matching systems stand down. Without "flight_controls" in the list
//!    A380XAvionics' flight law moves the surfaces (docs/FLIGHT_CONTROLS.md) and FlyByWire keeps the hydraulics and
//!    the rest. systems.lua (systems.rs) is the cockpit and
//!    X-Plane side of each; simvars.lua writes reach X-Plane only for owned systems (sim.rs); MSFS's fuel system
//!    is emulated (msfs-host fuel.rs) on the shared simulator store (docs/WASM_TAKEOVER_PLAN.md);
//!  - start state: [LocalVars.0] of the package's flight file (config "start_flt", default runway.FLT), then
//!    A32NX_IS_READY = 1 and A32NX_START_STATE, as MSFS and FlyByWire's JS instruments do at spawn;
//!  - command a380x/wasm/toggle_flight_controls hands the flight controls to the C law and back;
//!  - every FBW L:var is a read/write dataref `a380x/fbw/L/<NAME>` (cockpit switches, the C plugin and
//!    DataRefTool can read and set them);
//!  - status: a380x/wasm/running (modules running), a380x/wasm/ms_per_frame, a380x/wasm/lvars,
//!    a380x/wasm/flight_controls (1 while FlyByWire flies).
//! Nothing runs while X-Plane is paused (MSFS's simulation time stops too).

mod fctl;
mod link;
mod lvars;
mod shared;
mod sim;
mod systems;

use std::cell::RefCell;
use std::collections::{BTreeMap, BTreeSet};
use std::ffi::{c_char, c_float, c_int, c_void};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use msfs_host::fuel;
use msfs_host::{GaugeHandle, LoadOptions, MsfsModule, NamedVars, NetPolicy, NullRender, World, panel};
use xplm_sys::util::{self, log};
use xplm_sys::*;

/// Longest a module may run in one frame before it counts as hung and is ended for good. The time the host needs for its
/// files counts too, and so does any moment in which the computer is busy with something else: with 250 ms (in truth 60, see
/// LAST_TICK in msfs-host) one slow write of its flight recorder, while X-Plane loaded scenery, ended FlyByWire's module
/// four to seven minutes into the flights of 2026-12-18 and 2026-12-19.
const CALL_BUDGET: Duration = Duration::from_secs(5);

struct Loaded {
    file: String,
    module: MsfsModule,
    gauges: Vec<(String, GaugeHandle)>,
    ms: f64,
    reported_dead: BTreeSet<String>,
}

struct Plugin {
    modules: Vec<Loaded>,
    lvars: NamedVars,
    world: World,
    exports: lvars::Exports,
    flight_loop: XPLMFlightLoopID,
    frames: u64,
    paused: Option<XPLMDataRef>,
    unmapped: Vec<Arc<Mutex<BTreeSet<String>>>>,
    requested: Vec<Arc<Mutex<BTreeSet<String>>>>,
    status: lvars::Status,
    surfaces: Arc<Mutex<fctl::Surfaces>>,
    bridge: fctl::Bridge,
    toggle: XPLMCommandRef,
    /// Systems config.json gives FlyByWire (a380x_wasm_link.h bits); published only while its modules run.
    owns_wanted: u32,
    owns: link::Owns,
    shared: shared::Shared,
    /// systems.lua: the cockpit <-> FlyByWire <-> X-Plane glue per system.
    systems: Option<systems::Systems>,
    /// MSFS's fuel system, emulated (fuel.rs).
    fuel: Option<fuel::FuelSystem>,
    fqms_stand_in: bool,
    unhandled: BTreeMap<String, u64>,
}

thread_local! {
    static STATE: RefCell<Option<Plugin>> = const { RefCell::new(None) };
    /// Outlives the modules, for XPluginStop.
    static ENGINE: RefCell<Option<msfs_host::wasmtime::Engine>> = const { RefCell::new(None) };
}

fn copy_c(dst: *mut c_char, s: &str) {
    let b = s.as_bytes();
    let n = b.len().min(255);
    // SAFETY: X-Plane passes 256-byte buffers for name/signature/description.
    unsafe {
        std::ptr::copy_nonoverlapping(b.as_ptr() as *const c_char, dst, n);
        *dst.add(n) = 0;
    }
}

fn guarded<T>(what: &str, default: T, f: impl FnOnce() -> T) -> T {
    match std::panic::catch_unwind(std::panic::AssertUnwindSafe(f)) {
        Ok(v) => v,
        Err(_) => {
            log(&format!("panic in {what}; plugin state left unchanged"));
            default
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn XPluginStart(name: *mut c_char, sig: *mut c_char, desc: *mut c_char) -> c_int {
    // SAFETY: static NUL-terminated feature name.
    unsafe { XPLMEnableFeature(c"XPLM_USE_NATIVE_PATHS".as_ptr(), 1) };
    copy_c(name, "A380X FlyByWire WASM");
    copy_c(sig, "org.a380x.xp12.fbw-wasm");
    copy_c(desc, "Runs FlyByWire's A380X WASM modules (systems, fbw, fadec, extras) under wasmtime with an emulated MSFS API.");
    1
}

#[unsafe(no_mangle)]
pub extern "C" fn XPluginStop() {
    guarded("XPluginStop", (), || {
        let engine = ENGINE.with(|e| e.borrow_mut().take());
        // X-Plane unloads this library next; wasmtime's exception handlers must not stay behind (docs/RELOAD_CRASH.md).
        #[cfg(windows)]
        if let Some(engine) = engine {
            // SAFETY: XPluginDisable dropped the modules and joined their epoch threads; no wasm runs any more.
            unsafe { msfs_host::unload_handlers(engine) };
        }
        #[cfg(not(windows))]
        drop(engine);
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn XPluginEnable() -> c_int {
    guarded("XPluginEnable", 0, || match start() {
        Ok(p) => {
            STATE.with(|s| *s.borrow_mut() = Some(p));
            1
        }
        Err(e) => {
            log(&format!("not started: {e}"));
            0
        }
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn XPluginDisable() {
    guarded("XPluginDisable", (), || {
        if let Some(mut p) = STATE.with(|s| s.borrow_mut().take()) {
            // SAFETY: id was created by XPLMCreateFlightLoop in start().
            unsafe { XPLMDestroyFlightLoop(p.flight_loop) };
            p.bridge.give_back("plugin stopped");
            if !p.toggle.is_null() {
                // SAFETY: registered in start() with the same arguments.
                unsafe { XPLMUnregisterCommandHandler(p.toggle, toggle_command, 1, std::ptr::null_mut()) };
            }
            log(&format!("flight controls: FlyByWire flew {} frames", p.bridge.frames_flown));
            for l in p.modules.iter_mut() {
                l.module.kill_all();
                log(&format!("{}: {:.3} ms/frame", l.file, l.ms / p.frames.max(1) as f64));
            }
            let mut unmapped = BTreeSet::new();
            for u in &p.unmapped {
                if let Ok(u) = u.lock() {
                    unmapped.extend(u.iter().cloned());
                }
            }
            log(&format!("{} simvars read without a simvars.lua mapping (read as 0): {:?}", unmapped.len(), unmapped));
            let mut requested = BTreeSet::new();
            for r in &p.requested {
                if let Ok(r) = r.lock() {
                    requested.extend(r.iter().cloned());
                }
            }
            log(&format!("{} writes the modules asked for that X-Plane didn't get (system not owned / no mapping): {:?}", requested.len(), requested));
            log(&format!("sim events nothing in X-Plane acted on (name: count): {:?}", p.unhandled));
            if let Some(sys) = &p.systems {
                log(&format!("systems.lua handled {} sim events", sys.handled));
            }
            if let Some(f) = &p.fuel {
                log(&format!("fuel system: {:.0} kg moved by pumps", f.transferred / 0.003_785_411_784 * 6.7 * 0.453_592_37));
            }
            p.owns.unregister();
            p.exports.unregister();
            p.status.unregister();
            log(&format!("stopped after {} frames", p.frames));
        }
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn XPluginReceiveMessage(_from: XPLMPluginID, msg: c_int, param: *mut c_void) {
    guarded("XPluginReceiveMessage", (), || {
        STATE.with(|s| {
            if let Some(p) = s.borrow().as_ref() {
                link::handle(msg, param, &p.lvars, &p.world, &p.shared);
            }
        })
    })
}

unsafe extern "C" fn flight_loop(dt: c_float, _since: c_float, _counter: c_int, _refcon: *mut c_void) -> c_float {
    guarded("flight loop", -1.0, || {
        frame(dt);
        -1.0
    })
}

fn frame(dt: f32) {
    {
        STATE.with(|s| {
            let mut s = s.borrow_mut();
            let Some(p) = s.as_mut() else { return };
            if p.paused.is_some_and(|r| util::read(r, 0) != 0.0) {
                return;
            }
            let dt = dt.clamp(0.0, 0.25);
            let t0 = Instant::now();
            let mut running = 0;
            let mut alive: BTreeSet<String> = BTreeSet::new();
            if let Some(sys) = p.systems.as_mut() {
                sys.inputs(dt as f64);
            }
            p.bridge.inputs(&p.world);
            for l in p.modules.iter_mut() {
                let t = Instant::now();
                if let Err(e) = l.module.update(dt) {
                    log(&format!("{}: update failed: {e:?}", l.file));
                }
                for (name, h) in l.gauges.clone() {
                    let _ = l.module.draw(h, (0.0, 0.0), dt as f64);
                    if l.module.gauge_alive(h) {
                        running += 1;
                        alive.insert(name.clone());
                    } else if l.reported_dead.insert(name.clone()) {
                        log(&format!("{}: gauge {name} stopped (see the messages above)", l.file));
                    }
                }
                l.ms += t.elapsed().as_secs_f64() * 1e3;
            }
            if let Ok(mut s) = p.surfaces.lock() {
                p.bridge.outputs(&mut s, alive.contains("fbw"));
            }
            // The simulator's side of this frame's sim events: the fuel system's, else systems.lua's.
            for e in p.shared.take_events() {
                let fuel = p.fuel.as_mut().is_some_and(|f| f.event(&e.name, e.data));
                let handled = fuel || p.systems.as_mut().is_some_and(|sys| sys.event(&e));
                if !handled {
                    *p.unhandled.entry(e.name.clone()).or_default() += 1;
                }
            }
            if let Some(f) = p.fuel.as_mut() {
                let apu = p.lvars.get_by_name("A32NX_APU_N").unwrap_or(0.0) > 50.0;
                f.step(dt as f64, apu);
                if p.fqms_stand_in && p.shared.owns("fuel") {
                    fuel::fqms_stand_in(f, dt as f64);
                }
            }
            if let Some(sys) = p.systems.as_mut() {
                sys.outputs(dt as f64);
            }
            // Ownership follows what really runs (else the C systems take over).
            let mask = link::still_owned(p.owns_wanted, |g| alive.contains(g));
            let mask = if p.bridge.active() { mask | link::owns_bit("flight_controls") } else { mask & !link::owns_bit("flight_controls") };
            if mask != p.owns.get() {
                let names: Vec<&str> = link::OWNS.iter().filter(|(_, b)| mask & b != 0).map(|(n, _)| *n).collect();
                log(&format!("ownership a380x/wasm/owns = {mask:#06x} ({})", if names.is_empty() { "nothing: A380XAvionics runs every system".to_string() } else { names.join(", ") }));
                p.owns.set(mask);
                p.shared.owns.store(mask, std::sync::atomic::Ordering::Relaxed);
            }
            p.frames += 1;
            p.status.set(running, t0.elapsed().as_secs_f64() * 1e3, p.lvars.len(), p.bridge.active());
            // New L:vars (modules register more as systems come alive) become datarefs.
            if p.frames % 120 == 1 {
                p.exports.sync(&p.lvars);
            }
            if p.frames == 600 {
                let per: Vec<String> = p.modules.iter().map(|l| format!("{} {:.2} ms", l.file, l.ms / p.frames as f64)).collect();
                log(&format!("{running} gauges running, {} L:vars, {} client data areas; per frame: {}", p.lvars.len(), p.world.area_names().len(), per.join(", ")));
            }
        })
    }
}

unsafe extern "C" fn toggle_command(_cmd: XPLMCommandRef, phase: XPLMCommandPhase, _refcon: *mut c_void) -> c_int {
    if phase == 0 {
        guarded("toggle_flight_controls", (), || {
            STATE.with(|s| {
                if let Some(p) = s.borrow_mut().as_mut() {
                    p.bridge.wanted = !p.bridge.wanted;
                    if !p.bridge.wanted {
                        p.bridge.give_back("a380x/wasm/toggle_flight_controls");
                    }
                    log(&format!("flight controls: FlyByWire {}", if p.bridge.wanted { "wanted again" } else { "off" }));
                }
            })
        });
    }
    0
}

/// `[LocalVars.0]` of an MSFS flight file: NAME = value lines.
fn flt_local_vars(text: &str) -> Vec<(String, f64)> {
    let mut out = Vec::new();
    let mut inside = false;
    for line in text.lines() {
        let l = line.trim();
        if l.starts_with('[') {
            inside = l.eq_ignore_ascii_case("[LocalVars.0]");
            continue;
        }
        if inside {
            if let Some((k, v)) = l.split_once('=') {
                if let Ok(v) = v.trim().parse::<f64>() {
                    out.push((k.trim().to_string(), v));
                }
            }
        }
    }
    out
}

/// FlyByWire's A32NX_START_STATE for an MSFS flight file name (hangar 1 .. final 8).
fn start_state(flt: &str) -> f64 {
    let f = flt.to_ascii_lowercase();
    [("hangar", 1.0), ("apron", 2.0), ("taxi", 3.0), ("runway", 4.0), ("climb", 5.0), ("cruise", 6.0), ("approach", 7.0), ("final", 8.0)]
        .iter()
        .find(|(k, _)| f.starts_with(k))
        .map_or(4.0, |(_, v)| *v)
}

fn config(dir: &Path) -> serde_json::Value {
    std::fs::read(dir.join("config.json")).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or(serde_json::json!({}))
}

/// `<package>/SimObjects/AirPlanes/<aircraft>/panel` holding a panel.cfg with WASM gauges.
fn find_panel(package: &Path) -> Result<PathBuf, String> {
    let planes = package.join("SimObjects").join("AirPlanes");
    let mut found = Vec::new();
    for e in std::fs::read_dir(&planes).map_err(|e| format!("{}: {e} (run the A380X WASM import tool first)", planes.display()))?.flatten() {
        let panel = e.path().join("panel");
        if std::fs::read_to_string(panel.join("panel.cfg")).is_ok_and(|c| c.contains("wasm_module=")) {
            found.push(panel);
        }
    }
    found.sort();
    found.into_iter().next().ok_or_else(|| format!("no panel.cfg with WASM gauges under {}", planes.display()))
}

fn start() -> Result<Plugin, String> {
    let acf_dir = util::user_aircraft_dir().ok_or("no user aircraft")?;
    let dir = acf_dir.join("plugins").join("A380XWasm");
    let package = dir.join("msfs");
    let cfg = config(&dir);
    let shadow = cfg.get("shadow").and_then(|v| v.as_bool()).unwrap_or(false);
    let start_flt = cfg.get("start_flt").and_then(|v| v.as_str()).unwrap_or("runway.FLT").to_string();
    // "owns": the systems FlyByWire runs (a380x_wasm_link.h); flight_controls follows the bridge.
    let owns_wanted: u32 = if shadow {
        0
    } else {
        cfg.get("owns")
            .and_then(|v| v.as_array())
            .map(|a| a.iter().filter_map(|x| x.as_str()).map(link::owns_bit).fold(0, |m, b| m | b))
            .unwrap_or(0)
    };
    let wanted: Vec<String> = cfg
        .get("gauges")
        .and_then(|v| v.as_array())
        .map(|a| a.iter().filter_map(|x| x.as_str().map(str::to_string)).collect())
        .unwrap_or_else(|| ["systems", "fbw", "Gauge_Fadec", "Gauge_Extra_Backend"].iter().map(|s| s.to_string()).collect());

    let panel_dir = find_panel(&package)?;
    let cfg_text = std::fs::read_to_string(panel_dir.join("panel.cfg")).map_err(|e| e.to_string())?;
    let mut by_module: BTreeMap<String, Vec<msfs_host::GaugeSpec>> = BTreeMap::new();
    for g in panel::parse(&cfg_text).into_iter().filter(|g| !g.wasm_module.is_empty()) {
        if wanted.iter().any(|w| *w == g.gauge.name) {
            by_module.entry(g.wasm_module.clone()).or_default().push(g.gauge);
        }
    }
    if by_module.is_empty() {
        return Err(format!("none of the gauges {wanted:?} is in {}", panel_dir.join("panel.cfg").display()));
    }

    let engine = msfs_host::engine().map_err(|e| e.to_string())?;
    ENGINE.with(|e| *e.borrow_mut() = Some(engine.clone()));
    let lvars = NamedVars::default();
    let world = World::default();
    let shared = shared::Shared::new(lvars.clone(), world.clone());
    let work = dir.join("work");
    let cache = dir.join("cache");
    let mut modules = Vec::new();
    let mut unmapped = Vec::new();
    let mut requested = Vec::new();
    let surfaces: Arc<Mutex<fctl::Surfaces>> = Default::default();
    for (file, specs) in by_module {
        let wasm = panel_dir.join(&file);
        let module = msfs_host::compile(&engine, &wasm, Some(&cache), &mut |m| log(&format!("{file}: {m}"))).map_err(|e| format!("{file}: {e}"))?;
        let mut sim = sim::DatarefSim::load(&dir.join("simvars.lua"), shared.clone())?;
        if modules.is_empty() {
            log(&format!("simvars.lua: {} mappings", sim.mappings()));
        }
        // Writes reach X-Plane only for the systems FlyByWire owns (a380x/wasm/owns); shadow: never.
        sim.shadow = shadow;
        sim.surfaces = surfaces.clone();
        unmapped.push(sim.unmapped.clone());
        requested.push(sim.requested.clone());
        let opts = LoadOptions {
            wasm: wasm.clone(),
            package_root: package.clone(),
            work_dir: work.clone(),
            cache_dir: Some(cache.clone()),
            net: NetPolicy::Disabled,
            inherit_stdio: false,
            call_budget: CALL_BUDGET,
            init_budget: Duration::from_secs(20),
            lvars: Some(lvars.clone()),
            world: Some(world.clone()),
        };
        let tag = file.clone();
        let mut m = MsfsModule::instantiate(&engine, &module, &opts, Box::new(sim), Box::new(NullRender::default()), Box::new(move |s: &str| log(&format!("{tag}: {s}"))))
            .map_err(|e| format!("{file}: {e:?}"))?;
        let mut gauges = Vec::new();
        for spec in specs {
            let name = spec.name.clone();
            match m.add_gauge(spec) {
                Ok(h) => gauges.push((name, h)),
                Err(e) => log(&format!("{file}: gauge {name} could not start: {e:?}")),
            }
        }
        modules.push(Loaded { file, module: m, gauges, ms: 0.0, reported_dead: BTreeSet::new() });
    }

    // Start state, as MSFS at spawn and FlyByWire's JS once the instruments are up.
    let flt_path = panel_dir.parent().map(|d| d.join(&start_flt));
    match flt_path.as_ref().and_then(|p| std::fs::read_to_string(p).ok()) {
        Some(text) => {
            let vars = flt_local_vars(&text);
            for (k, v) in &vars {
                lvars.set_by_name(k, *v);
            }
            log(&format!("start state: {} L:vars from {start_flt}", vars.len()));
        }
        None => log(&format!("start state: {start_flt} not found (import the package again): FlyByWire starts cold")),
    }
    lvars.set_by_name("A32NX_IS_READY", 1.0);
    lvars.set_by_name("A32NX_START_STATE", start_state(&start_flt));

    // MSFS's fuel system from the package's flight_model.cfg, in the flight file's state.
    let acf_cfg = panel_dir.parent().map(|d| d.join("flight_model.cfg"));
    let mut fuel = acf_cfg.as_ref().and_then(|p| std::fs::read_to_string(p).ok()).and_then(|c| fuel::FuelSystem::parse(&c, shared.store.clone()));
    match fuel.as_mut() {
        Some(f) => {
            let n = flt_path.as_ref().and_then(|p| std::fs::read_to_string(p).ok()).map_or(0, |t| f.apply_flt(&t));
            log(&format!("fuel system: {} ({n} states from {start_flt})", f.summary()));
        }
        None => log("fuel system: no [FUEL_SYSTEM] in the package's flight_model.cfg (import the package again)"),
    }
    let fqms_stand_in = cfg.get("fqms_stand_in").and_then(|v| v.as_bool()).unwrap_or(true);

    // systems.lua: the cockpit and X-Plane side of each system.
    let systems = match systems::Systems::load(&dir.join("systems.lua"), shared.clone()) {
        Ok(s) => {
            log(&format!("systems.lua: {} sim event handlers", s.event_count()));
            Some(s)
        }
        Err(e) => {
            log(&format!("systems.lua not loaded ({e}): FlyByWire gets no cockpit inputs and owns no system but the flight controls"));
            None
        }
    };
    let flies = owns_wanted & link::owns_bit("flight_controls") != 0;
    let owns_wanted = if systems.is_some() { owns_wanted } else { 0 };

    let mut exports = lvars::Exports::default();
    exports.sync(&lvars);
    let status = lvars::Status::register();
    let mut params = XPLMCreateFlightLoop_t {
        struct_size: std::mem::size_of::<XPLMCreateFlightLoop_t>() as c_int,
        phase: XPLM_FLIGHT_LOOP_PHASE_AFTER_FLIGHT_MODEL,
        callback_func: Some(flight_loop),
        refcon: std::ptr::null_mut(),
    };
    // SAFETY: params is a valid, fully initialised struct; X-Plane copies it.
    let id = unsafe { XPLMCreateFlightLoop(&mut params) };
    // SAFETY: id was just created.
    unsafe { XPLMScheduleFlightLoop(id, -1.0, 1) };
    // SAFETY: static names; the handler stays registered until XPluginDisable.
    let toggle = unsafe { XPLMCreateCommand(c"a380x/wasm/toggle_flight_controls".as_ptr(), c"A380X: FlyByWire WASM flight controls on/off (C law takes over)".as_ptr()) };
    if !toggle.is_null() {
        // SAFETY: as above.
        unsafe { XPLMRegisterCommandHandler(toggle, toggle_command, 1, std::ptr::null_mut()) };
    }
    log(&format!(
        "started {} modules ({}), {} L:vars; flight controls: {}",
        modules.len(),
        modules.iter().map(|l| l.file.as_str()).collect::<Vec<_>>().join(", "),
        lvars.len(),
        if flies { "FlyByWire flies once its systems write the surfaces" } else { "A380XAvionics flies" }
    ));
    Ok(Plugin {
        modules,
        lvars,
        world,
        exports,
        flight_loop: id,
        frames: 0,
        paused: util::find_dataref("sim/time/paused"),
        unmapped,
        requested,
        status,
        surfaces,
        bridge: fctl::Bridge::new(flies),
        toggle,
        owns_wanted,
        owns: link::Owns::register(0),
        shared,
        systems,
        fuel,
        fqms_stand_in,
        unhandled: BTreeMap::new(),
    })
}
