use std::collections::hash_map::DefaultHasher;
use std::hash::{Hash, Hasher};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::{Duration, Instant};

use wasmtime::{Config, Engine, Func, Instance, Linker, Module, OptLevel, Result, Store, TypedFunc, Val, ValType};

use crate::render::RenderBackend;
use crate::simconnect::SimConnect;
use crate::state::{HostState, Interner, NamedVars, Pending, SimBackend, Stats};

/// Outbound HTTP from the guest. Off by default: the module (and its crash
/// reporter) would otherwise talk to third-party servers.
#[derive(Clone, Debug, Default)]
pub enum NetPolicy {
    #[default]
    Disabled,
    AllowHosts(Vec<String>),
}

impl NetPolicy {
    pub fn allows(&self, url: &str) -> bool {
        match self {
            NetPolicy::Disabled => false,
            NetPolicy::AllowHosts(hosts) => {
                let host = url.split("://").nth(1).unwrap_or(url).split(['/', ':', '?']).next().unwrap_or("");
                hosts.iter().any(|h| host == h || host.ends_with(&format!(".{h}")))
            }
        }
    }
}

pub struct LoadOptions {
    pub wasm: PathBuf,
    /// Package root (the folder holding layout.json). Read-only, like MSFS.
    pub package_root: PathBuf,
    /// Persistent per-package storage, MSFS's `\work` folder.
    pub work_dir: PathBuf,
    /// Where to keep the precompiled native module.
    pub cache_dir: Option<PathBuf>,
    pub net: NetPolicy,
    pub inherit_stdio: bool,
    /// Longest a single per-frame guest call may run before it is interrupted.
    pub call_budget: Duration,
    /// Budget for one-off calls (constructors, module_init, gauge init), which
    /// load databases (terrain, navdata) and can take long from slow disks.
    pub init_budget: Duration,
    /// The aircraft's L:var store, shared by every module instance (None: a private one).
    pub lvars: Option<NamedVars>,
    /// Client data, events, CommBus and H: events shared by every module instance (None: a private world).
    pub world: Option<crate::world::World>,
}

/// MSFS 2020 panel services (gauges.h): the `service_id` of `<name>_gauge_callback`.
pub mod panel_service {
    pub const PRE_INSTALL: i32 = 2;
    pub const POST_INSTALL: i32 = 3;
    pub const PRE_INITIALIZE: i32 = 4;
    pub const POST_INITIALIZE: i32 = 5;
    pub const PRE_UPDATE: i32 = 6;
    pub const POST_UPDATE: i32 = 7;
    pub const PRE_DRAW: i32 = 10;
    pub const POST_DRAW: i32 = 11;
    pub const PRE_KILL: i32 = 12;
    pub const POST_KILL: i32 = 13;
}

#[derive(Clone, Debug)]
pub struct GaugeSpec {
    pub name: String,
    pub width: i32,
    pub height: i32,
    pub params: String,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct GaugeHandle(pub usize);

/// How a gauge is driven: MSFS 2024 separate exports, or the MSFS 2020 single
/// `<name>_gauge_callback(FsContext, int service_id, void* data)` (FlyByWire's modules).
enum Entry {
    Modern {
        update: TypedFunc<(i64, f32), i32>,
        draw: TypedFunc<(i64, i32), i32>,
        kill: TypedFunc<i64, i32>,
        mouse: TypedFunc<(i64, f32, f32, i32), ()>,
    },
    Callback(Func),
}

struct Gauge {
    spec: GaugeSpec,
    ctx: u64,
    entry: Entry,
    draw_data: u32,
    alive: bool,
    /// A 1x1 (or smaller) gauge draws nothing: MSFS still sends it PRE_DRAW every
    /// frame, which is where backend modules (FBW systems, fbw, fadec) step. Its
    /// whole frame then runs in `update`.
    headless: bool,
}

pub struct MsfsModule {
    pub store: Store<HostState>,
    instance: Instance,
    gauges: Vec<Gauge>,
    time: f64,
    budget_ticks: u64,
    init_ticks: u64,
    ticker_stop: Arc<AtomicBool>,
    ticker: Option<std::thread::JoinHandle<()>>,
}

const EPOCH_TICK: Duration = Duration::from_millis(10);

/// All modules share one engine and so one clock, but each of them has a ticker thread: only the first one after a tick
/// moves the clock. Until 2026-12-24 all of them did, and with four modules a call had a quarter of its budget.
static LAST_TICK: Mutex<Option<Instant>> = Mutex::new(None);

fn tick_is_due() -> bool {
    let mut last = LAST_TICK.lock().unwrap_or_else(|e| e.into_inner());
    let due = last.is_none_or(|t| t.elapsed() >= EPOCH_TICK);
    if due {
        *last = Some(Instant::now());
    }
    due
}

impl Drop for MsfsModule {
    fn drop(&mut self) {
        self.ticker_stop.store(true, Ordering::Relaxed);
        // The thread runs this library's code and holds an Engine: both must be gone before the plugin is unloaded.
        if let Some(t) = self.ticker.take() {
            let _ = t.join();
        }
    }
}

pub fn engine() -> Result<Engine> {
    let mut cfg = Config::new();
    cfg.epoch_interruption(true);
    cfg.cranelift_opt_level(OptLevel::Speed);
    cfg.parallel_compilation(true);
    // MSFS modules are plain wasm32 + bulk-memory; nothing else is needed.
    Engine::new(&cfg)
}

/// Removes the exception handlers wasmtime registered for the whole process. On Windows they stay registered when
/// the plugin's library is unloaded, and the next exception anywhere in X-Plane then calls code that is gone.
///
/// # Safety
/// `engine` must be the last `Engine` of the process: every store, module and epoch thread is dropped (it panics
/// otherwise), and this library runs no wasm afterwards.
#[cfg(windows)]
pub unsafe fn unload_handlers(engine: Engine) {
    // SAFETY: the caller's contract is wasmtime's.
    unsafe { engine.unload_process_handlers() }
}

/// Compile `wasm`, reusing a native artifact from `cache_dir` when it matches
/// this engine and the input file.
pub fn compile(engine: &Engine, wasm: &Path, cache_dir: Option<&Path>, log: &mut dyn FnMut(&str)) -> Result<Module> {
    let meta = std::fs::metadata(wasm)?;
    let mut h = DefaultHasher::new();
    engine.precompile_compatibility_hash().hash(&mut h);
    meta.len().hash(&mut h);
    meta.modified().ok().hash(&mut h);
    let stem = wasm.file_stem().and_then(|s| s.to_str()).unwrap_or("module");
    let cached = cache_dir.map(|d| d.join(format!("{stem}-{:016x}.cwasm", h.finish())));

    if let Some(path) = cached.as_ref().filter(|p| p.exists()) {
        // SAFETY: the file was produced by `Engine::precompile_module` for an
        // engine with the same compatibility hash (encoded in the file name)
        // and lives in our private cache directory.
        match unsafe { Module::deserialize_file(engine, path) } {
            Ok(m) => {
                log(&format!("loaded precompiled {}", path.display()));
                return Ok(m);
            }
            Err(e) => log(&format!("cache {} unusable ({e}); recompiling", path.display())),
        }
    }
    let t0 = Instant::now();
    let bytes = std::fs::read(wasm)?;
    let module = Module::new(engine, &bytes)?;
    log(&format!("compiled {} ({:.1} MB) in {:.1}s", wasm.display(), bytes.len() as f64 / 1e6, t0.elapsed().as_secs_f64()));
    if let (Some(path), Ok(art)) = (cached.as_ref(), module.serialize()) {
        if let Some(dir) = path.parent() {
            let _ = std::fs::create_dir_all(dir);
        }
        if std::fs::write(path, art).is_ok() {
            log(&format!("cached native module at {}", path.display()));
        }
    }
    Ok(module)
}

impl MsfsModule {
    pub fn instantiate(
        engine: &Engine,
        module: &Module,
        opts: &LoadOptions,
        sim: Box<dyn SimBackend>,
        render: Box<dyn RenderBackend>,
        log: Box<dyn FnMut(&str) + Send>,
    ) -> Result<Self> {
        std::fs::create_dir_all(&opts.work_dir)?;
        let wasi = crate::wasi::Wasi::new(opts.package_root.clone(), opts.work_dir.clone());

        let world = opts.world.clone().unwrap_or_default();
        let instance = world.instance_id();
        let cursors = world.cursors_now();
        let state = HostState {
            world,
            instance,
            cursors,
            key_handlers: Vec::new(),
            calc_cache: Default::default(),
            wasi,
            memory: None,
            table: None,
            malloc: None,
            lvars: opts.lvars.clone().unwrap_or_default(),
            lvars_traced: Default::default(),
            reads_traced: Default::default(),
            simvar_ids: Interner { base: 1, ..Default::default() },
            unit_ids: Interner::default(),
            sim: Box::new(crate::state::Clocked::new(sim)),
            render,
            simconnect: SimConnect::default(),
            commbus: Vec::new(),
            commbus_outbox: Vec::new(),
            http: Default::default(),
            io_files: Default::default(),
            next_io: 0,
            next_http: 0,
            net_policy: opts.net.clone(),
            pending: Vec::new(),
            tex_meta: Default::default(),
            gauge_names: Default::default(),
            stats: Stats::default(),
            log,
        };
        let mut store = Store::new(engine, state);
        let budget_ticks = (opts.call_budget.as_millis() / EPOCH_TICK.as_millis()).max(1) as u64;
        let init_ticks = (opts.init_budget.as_millis() / EPOCH_TICK.as_millis()).max(budget_ticks as u128) as u64;
        store.set_epoch_deadline(budget_ticks);

        let mut linker: Linker<HostState> = Linker::new(engine);
        crate::wasi::add_to_linker(&mut linker)?;
        crate::imports::add_to_linker(&mut linker)?;
        linker.define_unknown_imports_as_traps(module)?;
        let instance = linker.instantiate(&mut store, module)?;

        let memory = instance.get_memory(&mut store, "memory");
        let table = instance.get_table(&mut store, "__indirect_function_table");
        let malloc = instance.get_typed_func::<u32, u32>(&mut store, "malloc").ok();
        {
            let st = store.data_mut();
            st.memory = memory;
            st.table = table;
            st.malloc = malloc;
        }

        let ticker_stop = Arc::new(AtomicBool::new(false));
        let ticker = {
            let engine = engine.clone();
            let stop = ticker_stop.clone();
            std::thread::Builder::new().name("wasm-epoch".into()).spawn(move || {
                while !stop.load(Ordering::Relaxed) {
                    std::thread::sleep(EPOCH_TICK);
                    if tick_is_due() {
                        engine.increment_epoch();
                    }
                }
            })?
        };

        let mut this = MsfsModule { store, instance, gauges: Vec::new(), time: 0.0, budget_ticks, init_ticks, ticker_stop, ticker: Some(ticker) };
        this.call0("__wasm_call_ctors")?;
        this.call0("module_init")?;
        Ok(this)
    }

    fn call0(&mut self, name: &str) -> Result<()> {
        if let Ok(f) = self.instance.get_typed_func::<(), ()>(&mut self.store, name) {
            self.store.set_epoch_deadline(self.init_ticks);
            f.call(&mut self.store, ())?;
            self.store.data_mut().logf(format!("{name}() ok"));
        }
        Ok(())
    }

    fn malloc(&mut self, size: u32) -> Result<u32> {
        let f = self.store.data().malloc.clone().ok_or_else(|| wasmtime::Error::msg("no malloc export"))?;
        self.store.set_epoch_deadline(self.budget_ticks);
        f.call(&mut self.store, size)
    }

    fn poke(&mut self, ptr: u32, data: &[u8]) {
        if let Some(m) = self.store.data().memory {
            let d = m.data_mut(&mut self.store);
            if let Some(dst) = d.get_mut(ptr as usize..ptr as usize + data.len()) {
                dst.copy_from_slice(data);
            }
        }
    }

    /// Set an L:var by name (registering it if the module hasn't yet).
    pub fn set_lvar(&mut self, name: &str, value: f64) {
        let st = self.store.data_mut();
        let id = st.lvars.register(name);
        st.lvars.set(id, value);
    }

    pub fn lvar(&self, name: &str) -> Option<f64> {
        self.store.data().lvars.get_by_name(name)
    }

    /// Apply an iniBuilds panel-state file (`[VARIABLES]` NAME=VALUE lines).
    pub fn apply_panel_state(&mut self, text: &str) -> usize {
        let mut n = 0;
        for line in text.lines() {
            let line = line.trim();
            if line.starts_with('[') || line.starts_with(';') {
                continue;
            }
            if let Some((k, v)) = line.split_once('=') {
                if let Ok(v) = v.trim().parse::<f64>() {
                    self.set_lvar(k.trim(), v);
                    n += 1;
                }
            }
        }
        n
    }

    /// FsContext of a gauge (the key its framebuffer is stored under).
    pub fn gauge_ctx(&self, h: GaugeHandle) -> u64 {
        self.gauges[h.0].ctx
    }

    pub fn gauge_names(&self) -> Vec<String> {
        self.gauges.iter().map(|g| g.spec.name.clone()).collect()
    }

    /// The shared L:var store of this module instance.
    pub fn lvars(&self) -> NamedVars {
        self.store.data().lvars.clone()
    }

    /// Call `<name>_gauge_callback(ctx, service, data)`; the callee's real parameter
    /// types (FsContext as i64 or i32) are matched.
    fn call_service(&mut self, i: usize, service: i32, data: u32, init: bool) -> Result<bool> {
        let Entry::Callback(f) = &self.gauges[i].entry else { return Ok(true) };
        let (f, ctx) = (*f, self.gauges[i].ctx);
        let ty = f.ty(&self.store);
        let args = [Val::I64(ctx as i64), Val::I32(service), Val::I32(data as i32)];
        let params: Vec<Val> = ty
            .params()
            .zip(args.iter())
            .map(|(t, v)| match (t, v) {
                (ValType::I32, Val::I64(x)) => Val::I32(*x as i32),
                (ValType::I64, Val::I32(x)) => Val::I64(*x as i64),
                (_, v) => v.clone(),
            })
            .collect();
        let mut results: Vec<Val> = ty.results().map(|_| Val::I32(0)).collect();
        self.store.set_epoch_deadline(if init { self.init_ticks } else { self.budget_ticks });
        f.call(&mut self.store, &params, &mut results)?;
        Ok(results.first().map(|r| r.i32().unwrap_or(1) != 0).unwrap_or(true))
    }

    fn write_draw_data(&mut self, i: usize, mouse: (f64, f64), dt: f64) -> u32 {
        let (ptr, w, hh) = (self.gauges[i].draw_data, self.gauges[i].spec.width, self.gauges[i].spec.height);
        let mut d = Vec::with_capacity(48);
        for v in [mouse.0, mouse.1, self.time, dt] {
            d.extend_from_slice(&v.to_le_bytes());
        }
        for v in [w, hh, w, hh] {
            d.extend_from_slice(&v.to_le_bytes());
        }
        self.poke(ptr, &d);
        ptr
    }

    /// One frame of a callback gauge (PRE_DRAW is where FlyByWire's modules step).
    fn callback_frame(&mut self, i: usize, dt: f64, draw: bool) {
        let mut services = vec![(panel_service::PRE_UPDATE, 0u32), (panel_service::POST_UPDATE, 0)];
        if draw {
            let ptr = self.write_draw_data(i, (0.0, 0.0), dt);
            services.push((panel_service::PRE_DRAW, ptr));
            services.push((panel_service::POST_DRAW, ptr));
        }
        for (service, data) in services {
            if let Err(e) = self.call_service(i, service, data, false) {
                self.gauges[i].alive = false;
                let name = self.gauges[i].spec.name.clone();
                self.store.data_mut().logf(format!("{name}_gauge_callback({service}) trapped, gauge disabled: {e:?}"));
                return;
            }
        }
    }

    /// `<name>_gauge_init(FsContext, sGaugeInstallData*)` (MSFS 2024), or the MSFS 2020
    /// `<name>_gauge_callback` sequence PRE/POST_INSTALL, PRE/POST_INITIALIZE.
    pub fn add_gauge(&mut self, spec: GaugeSpec) -> Result<GaugeHandle> {
        let n = spec.name.clone();
        let entry = match self.instance.get_typed_func::<(i64, i32), i32>(&mut self.store, &format!("{n}_gauge_init")) {
            Ok(_) => Entry::Modern {
                update: self.instance.get_typed_func::<(i64, f32), i32>(&mut self.store, &format!("{n}_gauge_update"))?,
                draw: self.instance.get_typed_func::<(i64, i32), i32>(&mut self.store, &format!("{n}_gauge_draw"))?,
                kill: self.instance.get_typed_func::<i64, i32>(&mut self.store, &format!("{n}_gauge_kill"))?,
                mouse: self.instance.get_typed_func::<(i64, f32, f32, i32), ()>(&mut self.store, &format!("{n}_gauge_mouse_handler"))?,
            },
            Err(_) => match self.instance.get_func(&mut self.store, &format!("{n}_gauge_callback")) {
                Some(f) => Entry::Callback(f),
                None => return Err(wasmtime::Error::msg(format!("module exports neither {n}_gauge_init nor {n}_gauge_callback"))),
            },
        };
        if let Entry::Callback(_) = entry {
            return self.add_callback_gauge(spec, entry);
        }
        let init = self.instance.get_typed_func::<(i64, i32), i32>(&mut self.store, &format!("{n}_gauge_init"))?;

        let ctx = 0x1000 + self.gauges.len() as u64;
        let params = self.malloc(spec.params.len() as u32 + 1)?;
        let mut p = spec.params.as_bytes().to_vec();
        p.push(0);
        self.poke(params, &p);
        // sGaugeInstallData { int iSizeX; int iSizeY; char* strParameters; }
        let install = self.malloc(12)?;
        let mut d = Vec::with_capacity(12);
        d.extend_from_slice(&spec.width.to_le_bytes());
        d.extend_from_slice(&spec.height.to_le_bytes());
        d.extend_from_slice(&params.to_le_bytes());
        self.poke(install, &d);
        let draw_data = self.malloc(48)?;

        self.store.data_mut().gauge_names.insert(ctx, format!("{}({})", spec.name, spec.params));
        self.store.set_epoch_deadline(self.init_ticks);
        let ok = init.call(&mut self.store, (ctx as i64, install as i32))?;
        self.store.data_mut().logf(format!("{}_gauge_init({}x{} '{}') -> {ok}", spec.name, spec.width, spec.height, spec.params));
        let headless = spec.width <= 1 && spec.height <= 1;
        self.gauges.push(Gauge { spec, ctx, entry, draw_data, alive: true, headless });
        Ok(GaugeHandle(self.gauges.len() - 1))
    }

    fn add_callback_gauge(&mut self, spec: GaugeSpec, entry: Entry) -> Result<GaugeHandle> {
        let ctx = 0x1000 + self.gauges.len() as u64;
        let params = self.malloc(spec.params.len() as u32 + 1)?;
        let mut p = spec.params.as_bytes().to_vec();
        p.push(0);
        self.poke(params, &p);
        let install = self.malloc(12)?;
        let mut d = Vec::with_capacity(12);
        d.extend_from_slice(&spec.width.to_le_bytes());
        d.extend_from_slice(&spec.height.to_le_bytes());
        d.extend_from_slice(&params.to_le_bytes());
        self.poke(install, &d);
        let draw_data = self.malloc(48)?;
        let headless = spec.width <= 1 && spec.height <= 1;
        self.store.data_mut().gauge_names.insert(ctx, format!("{}({})", spec.name, spec.params));
        let name = spec.name.clone();
        self.gauges.push(Gauge { spec, ctx, entry, draw_data, alive: true, headless });
        let i = self.gauges.len() - 1;
        for (service, data) in [
            (panel_service::PRE_INSTALL, install),
            (panel_service::POST_INSTALL, install),
            (panel_service::PRE_INITIALIZE, 0),
            (panel_service::POST_INITIALIZE, 0),
        ] {
            match self.call_service(i, service, data, true) {
                Ok(ok) => self.store.data_mut().logf(format!("{name}_gauge_callback({service}) -> {ok}")),
                Err(e) => {
                    self.gauges[i].alive = false;
                    self.store.data_mut().logf(format!("{name}_gauge_callback({service}) trapped, gauge disabled: {e:?}"));
                    break;
                }
            }
        }
        Ok(GaugeHandle(i))
    }

    pub fn gauge_alive(&self, h: GaugeHandle) -> bool {
        self.gauges[h.0].alive
    }

    /// One simulator frame: SimConnect messages, deferred callbacks, then
    /// every gauge's update.
    pub fn update(&mut self, dt: f32) -> Result<()> {
        self.time += dt as f64;
        if !self.gauges.is_empty() && self.gauges.iter().all(|g| !g.alive) {
            self.store.data_mut().simconnect.queue.clear();
            return Ok(()); // it has stopped for good: nobody would read its messages
        }
        self.deliver_world();
        {
            let st = self.store.data_mut();
            st.sim.advance_clock(dt as f64);
            let HostState { simconnect, sim, world, lvars, .. } = st;
            simconnect.tick(sim.as_mut(), lvars, dt);
            let t = sim.sim_time();
            simconnect.client_data_tick(world, t);
        }
        self.pump()?;
        self.dispatch_registered();
        self.store.data_mut().simconnect.forget_unread();
        for i in 0..self.gauges.len() {
            if !self.gauges[i].alive {
                continue;
            }
            let (f, ctx) = match &self.gauges[i].entry {
                Entry::Modern { update, .. } => (update.clone(), self.gauges[i].ctx),
                Entry::Callback(_) => {
                    let headless = self.gauges[i].headless;
                    self.callback_frame(i, dt as f64, headless);
                    continue;
                }
            };
            self.store.set_epoch_deadline(self.budget_ticks);
            if let Err(e) = f.call(&mut self.store, (ctx as i64, dt)) {
                self.gauges[i].alive = false;
                let name = self.gauges[i].spec.name.clone();
                self.store.data_mut().logf(format!("{name}_gauge_update trapped, gauge disabled: {e:?}"));
            }
        }
        Ok(())
    }

    /// `<name>_gauge_draw` with sGaugeDrawData {mx, my, t, dt, winW, winH, fbW, fbH}.
    pub fn draw(&mut self, h: GaugeHandle, mouse: (f64, f64), dt: f64) -> Result<bool> {
        let g = &self.gauges[h.0];
        if !g.alive {
            return Ok(false);
        }
        let (f, ctx) = match &g.entry {
            Entry::Modern { draw, .. } => (draw.clone(), g.ctx),
            Entry::Callback(_) => {
                if g.headless {
                    return Ok(false); // its frame ran in update()
                }
                let ptr = self.write_draw_data(h.0, mouse, dt);
                for service in [panel_service::PRE_DRAW, panel_service::POST_DRAW] {
                    if let Err(e) = self.call_service(h.0, service, ptr, false) {
                        self.gauges[h.0].alive = false;
                        let name = self.gauges[h.0].spec.name.clone();
                        self.store.data_mut().logf(format!("{name}_gauge_callback({service}) trapped, gauge disabled: {e:?}"));
                        return Ok(false);
                    }
                }
                return Ok(true);
            }
        };
        let ptr = self.write_draw_data(h.0, mouse, dt);
        self.store.set_epoch_deadline(self.budget_ticks);
        match f.call(&mut self.store, (ctx as i64, ptr as i32)) {
            Ok(r) => Ok(r != 0),
            Err(e) => {
                self.gauges[h.0].alive = false;
                let name = self.gauges[h.0].spec.name.clone();
                self.store.data_mut().logf(format!("{name}_gauge_draw trapped, gauge disabled: {e:?}"));
                Ok(false)
            }
        }
    }

    pub fn mouse(&mut self, h: GaugeHandle, x: f32, y: f32, flags: i32) -> Result<()> {
        let g = &self.gauges[h.0];
        if !g.alive {
            return Ok(());
        }
        let Entry::Modern { mouse, .. } = &g.entry else { return Ok(()) };
        let (f, ctx) = (mouse.clone(), g.ctx);
        self.store.set_epoch_deadline(self.budget_ticks);
        f.call(&mut self.store, (ctx as i64, x, y, flags))
    }

    pub fn kill_all(&mut self) {
        for i in (0..self.gauges.len()).rev() {
            match &self.gauges[i].entry {
                Entry::Modern { kill, .. } => {
                    let (f, ctx) = (kill.clone(), self.gauges[i].ctx);
                    self.store.set_epoch_deadline(self.budget_ticks);
                    let _ = f.call(&mut self.store, ctx as i64);
                }
                Entry::Callback(_) => {
                    if self.gauges[i].alive {
                        let _ = self.call_service(i, panel_service::PRE_KILL, 0, true);
                        let _ = self.call_service(i, panel_service::POST_KILL, 0, true);
                    }
                }
            }
            self.gauges[i].alive = false;
        }
        let _ = self.call0("module_deinit");
    }

    /// Hand queued SimConnect messages to the DispatchProc the module registered (SimConnect_CallDispatch),
    /// outside of any guest call.
    fn dispatch_registered(&mut self) {
        let Some((proc_, ctx)) = self.store.data().simconnect.dispatch_proc else { return };
        for _ in 0..4096 {
            let Some(msg) = self.store.data_mut().simconnect.queue.pop_front() else { break };
            let ptr = match self.malloc(msg.len() as u32) {
                Ok(p) => p,
                Err(e) => {
                    self.store.data_mut().logf(format!("dispatch: malloc failed: {e:?}"));
                    return;
                }
            };
            self.poke(ptr, &msg);
            self.store.data_mut().simconnect.dispatching = true;
            let r = self.call_indirect(proc_, &[Val::I32(ptr as i32), Val::I32(msg.len() as i32), Val::I32(ctx as i32)]);
            self.store.data_mut().simconnect.dispatching = false;
            if let Ok(free) = self.instance.get_typed_func::<u32, ()>(&mut self.store, "free") {
                let _ = free.call(&mut self.store, ptr);
            }
            if let Err(e) = r {
                self.store.data_mut().logf(format!("dispatch proc trapped: {e:?}"));
                self.store.data_mut().simconnect.dispatch_proc = None;
                return;
            }
        }
    }

    /// What other module instances (and the simulator / JS) posted since the last frame: named events for
    /// this connection's mapped client events, key events for its key event handlers, CommBus messages for
    /// its listeners.
    fn deliver_world(&mut self) {
        let st = self.store.data_mut();
        let world = st.world.clone();
        let mut cur = st.cursors;
        for e in world.events_since(&mut cur[0]) {
            if e.from != 0 && e.from == st.instance {
                continue; // its own TransmitClientEvent (see WorldEvent::from)
            }
            st.simconnect.fire_named(&e.name, e.data, e.ex1);
        }
        for (id, data) in world.keys_since(&mut cur[1]) {
            let handlers = st.key_handlers.clone();
            for (callback, userdata) in handlers {
                st.pending.push(Pending::KeyEvent { callback, userdata, id, data });
            }
        }
        for m in world.commbus_since(&mut cur[2]) {
            if !m.to_wasm || m.from == st.instance {
                continue; // the sender's own listeners were called at once (WasmSelfCall)
            }
            let targets: Vec<(u32, u32)> = st.commbus.iter().filter(|l| l.event == m.event).map(|l| (l.callback, l.ctx)).collect();
            for (callback, ctx) in targets {
                st.pending.push(Pending::CommBus { callback, ctx, args: m.data.clone() });
            }
        }
        let _ = world.h_events_since(&mut cur[3]); // H: events are for the JS instruments
        st.cursors = cur;
    }

    /// Queue a CommBus message for the guest's listeners (from JS or another module).
    pub fn post_commbus(&mut self, event: &str, data: &[u8]) {
        let st = self.store.data_mut();
        let targets: Vec<(u32, u32)> = st.commbus.iter().filter(|l| l.event == event).map(|l| (l.callback, l.ctx)).collect();
        for (callback, ctx) in targets {
            st.pending.push(Pending::CommBus { callback, ctx, args: data.to_vec() });
        }
    }

    /// CommBus calls made by the guest since the last drain.
    pub fn drain_commbus_outbox(&mut self) -> Vec<(String, Vec<u8>)> {
        std::mem::take(&mut self.store.data_mut().commbus_outbox)
    }

    fn table_func(&mut self, index: u32) -> Option<Func> {
        let table = self.store.data().table?;
        let r = table.get(&mut self.store, index as u64)?;
        r.as_func().flatten().copied()
    }

    fn call_indirect(&mut self, index: u32, args: &[Val]) -> Result<()> {
        let Some(f) = self.table_func(index) else {
            return Err(wasmtime::Error::msg(format!("no function at table index {index}")));
        };
        let ty = f.ty(&self.store);
        // Coerce to the callee's real parameter types (i32 vs i64 ids).
        let params: Vec<Val> = ty
            .params()
            .zip(args.iter().chain(std::iter::repeat(&Val::I32(0))))
            .map(|(t, v)| match (t, v) {
                (ValType::I64, Val::I32(x)) => Val::I64(*x as i64),
                (ValType::I32, Val::I64(x)) => Val::I32(*x as i32),
                (_, v) => v.clone(),
            })
            .collect();
        let mut results: Vec<Val> = ty.results().map(|_| Val::I32(0)).collect();
        self.store.set_epoch_deadline(self.budget_ticks);
        f.call(&mut self.store, &params, &mut results)
    }

    /// Deliver deferred callbacks (CommBus messages, HTTP completions).
    pub fn pump(&mut self) -> Result<()> {
        let pending = std::mem::take(&mut self.store.data_mut().pending);
        for p in pending {
            let r = match p {
                Pending::CommBus { callback, ctx, args } => {
                    let ptr = self.malloc(args.len() as u32 + 1)?;
                    let mut a = args.clone();
                    a.push(0);
                    self.poke(ptr, &a);
                    let r = self.call_indirect(callback, &[Val::I32(ptr as i32), Val::I32(args.len() as i32), Val::I32(ctx as i32)]);
                    if let Ok(free) = self.instance.get_typed_func::<u32, ()>(&mut self.store, "free") {
                        let _ = free.call(&mut self.store, ptr);
                    }
                    r
                }
                Pending::Http { callback, ctx, id, error } => {
                    self.call_indirect(callback, &[Val::I64(id as i64), Val::I32(error), Val::I32(ctx as i32)])
                }
                Pending::IoRead { callback, ctx, file, buffer, offset, read } => self.call_indirect(
                    callback,
                    &[Val::I64(file as i64), Val::I32(buffer as i32), Val::I32(offset), Val::I32(read), Val::I32(ctx as i32)],
                ),
                Pending::KeyEvent { callback, userdata, id, data } => self.call_indirect(
                    callback,
                    &[
                        Val::I32(id as i32),
                        Val::I32(data[0] as i32),
                        Val::I32(data[1] as i32),
                        Val::I32(data[2] as i32),
                        Val::I32(data[3] as i32),
                        Val::I32(data[4] as i32),
                        Val::I32(userdata as i32),
                    ],
                ),
            };
            if let Err(e) = r {
                self.store.data_mut().logf(format!("callback failed: {e:?}"));
            }
        }
        Ok(())
    }

    pub fn stats(&self) -> &Stats {
        &self.store.data().stats
    }

    pub fn state(&mut self) -> &mut HostState {
        self.store.data_mut()
    }
}
