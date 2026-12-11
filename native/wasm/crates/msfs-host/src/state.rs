use std::collections::{BTreeMap, BTreeSet, HashMap};

use wasmtime::{Memory, Table, TypedFunc};

use crate::render::RenderBackend;
use crate::simconnect::SimConnect;

/// What the WASM sees as "the simulator": aircraft variables (A:vars) and
/// key events (K:events). The X-Plane plugin maps these onto datarefs and
/// commands; the probe records them.
pub trait SimBackend: Send {
    /// Read an aircraft variable, e.g. ("PLANE ALTITUDE", "feet", 0).
    fn get(&mut self, simvar: &str, unit: &str, index: u32) -> f64;
    /// Write an aircraft variable (SimConnect_SetDataOnSimObject, `(>A:...)`).
    fn set(&mut self, simvar: &str, unit: &str, index: u32, value: f64);
    /// Numeric key event from `trigger_key_event[_EX1]` (gauges.h KEY_* ids).
    fn key_event(&mut self, id: u32, args: [u32; 5]);
    /// Named sim event (SimConnect client events mapped to sim event names).
    fn sim_event(&mut self, name: &str, data: u32) {
        let _ = (name, data);
    }
    /// Named sim event with all five parameters (TransmitClientEvent_EX1, e.g. FUELSYSTEM_PUMP_SET index, state).
    fn sim_event_ex1(&mut self, name: &str, data: [u32; 5]) {
        self.sim_event(name, data[0])
    }
    /// String simvars: TITLE, ATC ID, LIVERY FOLDER, ADF NAME:1 ...
    fn get_string(&mut self, simvar: &str, index: u32) -> Option<String> {
        let _ = (simvar, index);
        None
    }
    /// Seconds since sim start; drives SimConnect periods and gauge timing.
    fn sim_time(&self) -> f64;
    /// Whether the backend maps `simvar` itself. Clock/date simvars it doesn't
    /// map are answered by [`Clocked`] from the system clock.
    fn provides(&self, simvar: &str) -> bool {
        let _ = simvar;
        false
    }
    /// Advance the simulation clock by one frame (only [`Clocked`] keeps one).
    fn advance_clock(&mut self, dt: f64) {
        let _ = dt;
    }
}

/// The simulator clock as the WASM sees it, wrapped around any backend.
///
/// MSFS systems code runs its timers (power-up sequencing, IRS alignment, …)
/// on `E:SIMULATION TIME` / `E:SIMULATION DELTA TIME`; if those stay 0 the
/// systems never progress. They advance here with every
/// `MsfsModule::update(dt)`. Rate, absolute/zulu/local time and the date come
/// from the backend when it maps them, otherwise from the system clock (UTC).
pub struct Clocked {
    pub inner: Box<dyn SimBackend>,
    pub time: f64,
    pub dt: f64,
}

impl Clocked {
    pub fn new(inner: Box<dyn SimBackend>) -> Clocked {
        Clocked { inner, time: 0.0, dt: 0.0 }
    }

    /// Base-unit value (seconds / raw) of a clock simvar, or None to ask the backend.
    fn clock_var(&self, simvar: &str) -> Option<f64> {
        let name = simvar.strip_prefix("E:").unwrap_or(simvar).trim().to_ascii_uppercase();
        match name.as_str() {
            "SIMULATION TIME" => return Some(self.time),
            "SIMULATION DELTA TIME" => return Some(self.dt),
            _ => {}
        }
        if self.inner.provides(simvar) {
            return None;
        }
        let now = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0.0, |d| d.as_secs_f64());
        let days = (now / 86_400.0).floor() as i64;
        let secs = now - days as f64 * 86_400.0;
        let (y, m, d) = civil_from_days(days);
        let doy = days - days_from_civil(y, 1, 1) + 1;
        Some(match name.as_str() {
            "SIMULATION RATE" => 1.0,
            // seconds since 1 January 0000
            "ABSOLUTE TIME" => now + 62_167_219_200.0,
            "ZULU TIME" | "LOCAL TIME" => secs,
            "ZULU YEAR" | "LOCAL YEAR" => y as f64,
            "ZULU MONTH OF YEAR" | "LOCAL MONTH OF YEAR" => m as f64,
            "ZULU DAY OF MONTH" | "LOCAL DAY OF MONTH" => d as f64,
            "ZULU DAY OF YEAR" | "LOCAL DAY OF YEAR" => doy as f64,
            "ZULU DAY OF WEEK" | "LOCAL DAY OF WEEK" => ((days + 4).rem_euclid(7)) as f64, // 0 = Sunday
            "TIME OF DAY" => 1.0, // day
            "IS AVATAR" | "IS SLEW ACTIVE" => 0.0,
            _ => return None,
        })
    }
}

/// Days since 1970-01-01 → (year, month 1..12, day 1..31), proleptic Gregorian.
pub fn civil_from_days(z: i64) -> (i64, u32, u32) {
    let z = z + 719_468;
    let era = if z >= 0 { z } else { z - 146_096 } / 146_097;
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = (doy - (153 * mp + 2) / 5 + 1) as u32;
    let m = if mp < 10 { mp + 3 } else { mp - 9 } as u32;
    (yoe + era * 400 + i64::from(m <= 2), m, d)
}

/// (year, month, day) → days since 1970-01-01.
pub fn days_from_civil(y: i64, m: u32, d: u32) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = if y >= 0 { y } else { y - 399 } / 400;
    let yoe = y - era * 400;
    let mp = (i64::from(m) + 9) % 12;
    let doy = (153 * mp + 2) / 5 + i64::from(d) - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146_097 + doe - 719_468
}

impl SimBackend for Clocked {
    fn get(&mut self, simvar: &str, unit: &str, index: u32) -> f64 {
        match self.clock_var(simvar) {
            Some(v) => crate::units::from_base(v, unit),
            None => self.inner.get(simvar, unit, index),
        }
    }
    fn set(&mut self, simvar: &str, unit: &str, index: u32, value: f64) {
        self.inner.set(simvar, unit, index, value)
    }
    fn key_event(&mut self, id: u32, args: [u32; 5]) {
        self.inner.key_event(id, args)
    }
    fn sim_event(&mut self, name: &str, data: u32) {
        self.inner.sim_event(name, data)
    }
    fn sim_event_ex1(&mut self, name: &str, data: [u32; 5]) {
        self.inner.sim_event_ex1(name, data)
    }
    fn get_string(&mut self, simvar: &str, index: u32) -> Option<String> {
        self.inner.get_string(simvar, index)
    }
    fn sim_time(&self) -> f64 {
        self.time
    }
    fn provides(&self, simvar: &str) -> bool {
        self.inner.provides(simvar)
    }
    fn advance_clock(&mut self, dt: f64) {
        self.time += dt;
        self.dt = dt;
        self.inner.advance_clock(dt);
    }
}

/// Backend that returns zero for everything. Used by the probe.
#[derive(Default)]
pub struct NullSim {
    pub time: f64,
}

impl SimBackend for NullSim {
    fn get(&mut self, _: &str, _: &str, _: u32) -> f64 {
        0.0
    }
    fn set(&mut self, _: &str, _: &str, _: u32, _: f64) {}
    fn key_event(&mut self, _: u32, _: [u32; 5]) {}
    fn sim_time(&self) -> f64 {
        self.time
    }
}

/// String → small integer ids, as MSFS does for simvar/unit enums.
#[derive(Default)]
pub struct Interner {
    pub names: Vec<String>,
    pub(crate) index: HashMap<String, i32>,
    /// First id handed out. Simvar ids start at 1 because MSFS uses 0 for "none".
    pub base: i32,
}

impl Interner {
    pub fn intern(&mut self, name: &str) -> i32 {
        if let Some(&id) = self.index.get(name) {
            return id;
        }
        let id = self.base + self.names.len() as i32;
        self.names.push(name.to_string());
        self.index.insert(name.to_string(), id);
        id
    }
    pub fn lookup(&self, name: &str) -> Option<i32> {
        self.index.get(name).copied()
    }
    pub fn name(&self, id: i32) -> &str {
        usize::try_from(id - self.base)
            .ok()
            .and_then(|i| self.names.get(i))
            .map(String::as_str)
            .unwrap_or("")
    }
}

/// L:vars. MSFS keeps these per aircraft, shared by every WASM module, every
/// gauge, the JS instruments and the model behaviours. `NamedVars` is a handle:
/// clones share one store, so every module instance of an aircraft (FBW runs
/// systems.wasm, fbw.wasm, fadec and extras side by side) sees the same values.
#[derive(Clone, Default)]
pub struct NamedVars {
    inner: std::sync::Arc<std::sync::Mutex<VarStore>>,
}

#[derive(Default)]
struct VarStore {
    ids: Interner,
    values: Vec<f64>,
    /// Revision at which each value last changed (or was registered).
    changed: Vec<u64>,
    /// Bumped on every write that changes a value (consumers poll it).
    revision: u64,
}

/// MSFS L:var names are case-insensitive ("INI_battery_on" in the model
/// behaviors is the WASM's "INI_BATTERY_ON"): keys are upper-cased.
fn lkey(name: &str) -> String {
    name.trim().to_ascii_uppercase()
}

impl NamedVars {
    fn store(&self) -> std::sync::MutexGuard<'_, VarStore> {
        self.inner.lock().unwrap_or_else(|e| e.into_inner())
    }
    pub fn lookup(&self, name: &str) -> Option<i32> {
        self.store().ids.lookup(&lkey(name))
    }
    pub fn register(&self, name: &str) -> i32 {
        let mut s = self.store();
        let id = s.ids.intern(&lkey(name));
        while id as usize >= s.values.len() {
            s.revision += 1;
            let r = s.revision;
            s.values.push(0.0);
            s.changed.push(r);
        }
        id
    }
    pub fn get(&self, id: i32) -> f64 {
        usize::try_from(id).ok().and_then(|i| self.store().values.get(i).copied()).unwrap_or(0.0)
    }
    pub fn set(&self, id: i32, v: f64) {
        let mut s = self.store();
        let Ok(i) = usize::try_from(id) else { return };
        if s.values.get(i).is_some_and(|old| *old != v) {
            s.revision += 1;
            let r = s.revision;
            s.values[i] = v;
            s.changed[i] = r;
        }
    }
    pub fn get_by_name(&self, name: &str) -> Option<f64> {
        self.lookup(name).map(|id| self.get(id))
    }
    /// Register (if needed) and set by name.
    pub fn set_by_name(&self, name: &str, v: f64) {
        let id = self.register(name);
        self.set(id, v);
    }
    pub fn name(&self, id: i32) -> String {
        self.store().ids.name(id).to_string()
    }
    pub fn len(&self) -> usize {
        self.store().values.len()
    }
    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }
    pub fn revision(&self) -> u64 {
        self.store().revision
    }
    /// (name, value) of every variable that changed (or appeared) after revision `since`, and the revision
    /// to pass next time. `since` = 0 gives them all.
    pub fn changed_since(&self, since: u64) -> (Vec<(String, f64)>, u64) {
        let s = self.store();
        let out = s
            .changed
            .iter()
            .enumerate()
            .filter(|(_, r)| **r > since)
            .map(|(i, _)| (s.ids.names[i].clone(), s.values[i]))
            .collect();
        (out, s.revision)
    }

    /// Every (name, value), in registration order.
    pub fn snapshot(&self) -> Vec<(String, f64)> {
        let s = self.store();
        s.ids.names.iter().zip(s.values.iter()).map(|(n, v)| (n.clone(), *v)).collect()
    }
}

/// Usage report: everything the module asked of the simulator.
#[derive(Default)]
pub struct Stats {
    pub calls: BTreeMap<&'static str, u64>,
    /// "SIMVAR NAME|unit" → read count.
    pub simvars: BTreeMap<String, u64>,
    pub simvar_writes: BTreeSet<String>,
    pub key_events: BTreeMap<u32, u64>,
    pub calc_code: BTreeMap<String, u64>,
    pub commbus_registered: BTreeSet<String>,
    pub commbus_called: BTreeMap<String, u64>,
    pub sim_events: BTreeSet<String>,
    pub system_events: BTreeSet<String>,
    pub data_defs: BTreeSet<String>,
    pub client_data: BTreeSet<String>,
    pub io_paths: BTreeSet<String>,
    pub http_urls: BTreeSet<String>,
    pub notes: BTreeSet<String>,
}

impl Stats {
    pub fn hit(&mut self, name: &'static str) {
        *self.calls.entry(name).or_default() += 1;
    }
}

pub struct CommBusListener {
    pub event: String,
    pub callback: u32,
    pub ctx: u32,
}

/// Work the host must hand back to the guest outside of an import call.
pub enum Pending {
    CommBus { callback: u32, ctx: u32, args: Vec<u8> },
    Http { callback: u32, ctx: u32, id: u64, error: i32 },
    /// FsIOFileReadCallback(FsIOFile, char* outBuffer, int byteOffset, int byteRead, void* user)
    IoRead { callback: u32, ctx: u32, file: u64, buffer: u32, offset: i32, read: i32 },
    /// GAUGE_KEY_EVENT_HANDLER_EX1(ID32 event, UINT32 d0..d4, PVOID userdata)
    KeyEvent { callback: u32, userdata: u32, id: u32, data: [u32; 5] },
}

pub struct IoFile {
    pub path: std::path::PathBuf,
    pub error: u32,
}

pub struct HttpRequest {
    pub url: String,
    pub data: Option<Vec<u8>>,
    pub guest_ptr: u32,
    pub done: bool,
}

pub struct HostState {
    pub wasi: crate::wasi::Wasi,
    pub memory: Option<Memory>,
    pub table: Option<Table>,
    pub malloc: Option<TypedFunc<u32, u32>>,
    pub lvars: NamedVars,
    /// L:var ids already reported by A350_TRACE_LVARS.
    pub lvars_traced: std::collections::HashSet<i32>,
    /// Variables already reported by A350_TRACE_FN.
    pub reads_traced: std::collections::HashSet<String>,
    pub simvar_ids: Interner,
    pub unit_ids: Interner,
    pub sim: Box<dyn SimBackend>,
    pub render: Box<dyn RenderBackend>,
    pub simconnect: SimConnect,
    pub commbus: Vec<CommBusListener>,
    /// CommBus calls the guest made towards JS/external listeners.
    pub commbus_outbox: Vec<(String, Vec<u8>)>,
    pub http: HashMap<u64, HttpRequest>,
    pub io_files: HashMap<u64, IoFile>,
    pub next_io: u64,
    pub next_http: u64,
    pub net_policy: crate::module::NetPolicy,
    pub pending: Vec<Pending>,
    /// NanoVG image id → (type, width, height); needed to size texture uploads.
    pub tex_meta: HashMap<i32, (i32, i32, i32)>,
    /// Gauge contexts → gauge names, for logging and render routing.
    pub gauge_names: HashMap<u64, String>,
    pub stats: Stats,
    pub log: Box<dyn FnMut(&str) + Send>,
    /// What all module instances of the aircraft share (client data, events, CommBus, H: events).
    pub world: crate::world::World,
    /// This instance's id in the world (CommBus sender).
    pub instance: u64,
    /// Cursors into the world's event, key event, CommBus and H: event logs.
    pub cursors: [u64; 4],
    /// register_key_event_handler_EX1 (handler table index, userdata).
    pub key_handlers: Vec<(u32, u32)>,
    /// Compiled calculator code (execute_calculator_code), by source text.
    pub calc_cache: HashMap<String, std::sync::Arc<crate::rpn::Program>>,
}

impl HostState {
    pub fn logf(&mut self, msg: impl AsRef<str>) {
        (self.log)(msg.as_ref());
    }
}
