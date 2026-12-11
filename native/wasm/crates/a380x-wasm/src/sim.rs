//! `SimBackend` for X-Plane: MSFS simvars resolved through a Lua 5.4 mapping file (`plugins/A380XWasm/simvars.lua`)
//! so mappings can be tuned without a rebuild. Each entry is
//!   - a table { dref = "sim/...", scale = 1, offset = 0, indexed = true, index_base = 1, writable = false,
//!     owner = "gear" } giving the simvar's base-unit value (m, m/s, rad, kg, K, Pa, ratio, m³) as
//!     `dataref * scale + offset`;
//!   - a function `(index) -> base value`;
//!   - a table { get = function(index) ... end, set = function(index, base value) ... end, owner = "engines" }.
//! Inside functions the Lua API of shared.rs is available (xp.get / xp.set / sim.get / owns / fbw.get ...).
//!
//! Writes (SetDataOnSimObject, `(>A:...)`): every write is kept in the shared simulator store (msfs-host SimStore)
//! so the modules read it back as in MSFS; it reaches X-Plane only when the entry is writable and FlyByWire owns
//! its system (`owner`, a380x/wasm/owns). Reads: the mapping first, then the store, else 0 (listed as unmapped).
//! Sim events the modules fire go to the frame's outbox (systems.lua `events`, the fuel emulator).

use std::collections::{BTreeSet, HashMap};
use std::path::Path;
use std::sync::{Arc, Mutex};

use mlua::{Function, Lua, Table, Value};
use msfs_host::{SimBackend, units};
use xplm_sys::util;

use crate::shared::{SendRef, Shared, SimEvent};

struct DrefEntry {
    dref: Option<SendRef>,
    name: String,
    scale: f64,
    offset: f64,
    indexed: bool,
    index_base: i64,
    writable: bool,
}

enum Kind {
    Dref(DrefEntry),
    Func { get: Option<mlua::RegistryKey>, set: Option<mlua::RegistryKey> },
}

struct Entry {
    kind: Kind,
    /// a380x/wasm/owns bit that must be set for writes to reach X-Plane (0: never).
    owner: u32,
}

pub struct DatarefSim {
    lua: Lua,
    map: HashMap<String, Entry>,
    shared: Shared,
    pub unmapped: Arc<Mutex<BTreeSet<String>>>,
    pub unknown_keys: BTreeSet<u32>,
    /// Shadow mode: nothing the modules write reaches X-Plane.
    pub shadow: bool,
    /// Writes the modules asked for that X-Plane didn't get (listed in Log.txt at stop).
    pub requested: Arc<Mutex<BTreeSet<String>>>,
    /// The surface positions the systems module writes (AILERON, ELEVATOR, RUDDER POSITION in MSFS "Position"
    /// units, ELEVATOR TRIM POSITION in degrees), for the flight-control bridge (fctl.rs). Shared by all modules.
    pub surfaces: Arc<Mutex<crate::fctl::Surfaces>>,
    errors: u32,
}

fn lua_err(e: mlua::Error) -> String {
    e.to_string()
}

impl DatarefSim {
    pub fn load(mapping: &Path, shared: Shared) -> Result<Self, String> {
        let lua = Lua::new();
        crate::shared::install(&lua, &shared, "simvars.lua").map_err(lua_err)?;
        let src = std::fs::read_to_string(mapping).map_err(|e| format!("{}: {e}", mapping.display()))?;
        let table: Table = lua.load(&src).set_name("simvars.lua").eval().map_err(lua_err)?;
        let mut map = HashMap::new();
        for pair in table.pairs::<String, Value>() {
            let (k, v) = pair.map_err(lua_err)?;
            let entry = match v {
                Value::Function(f) => Entry { kind: Kind::Func { get: Some(lua.create_registry_value(f).map_err(lua_err)?), set: None }, owner: 0 },
                Value::Table(t) => {
                    let owner = t.get::<Option<String>>("owner").ok().flatten().map_or(0, |o| crate::link::owns_bit(&o));
                    if let Ok(Some(name)) = t.get::<Option<String>>("dref") {
                        let dref = util::find_dataref(&name).map(SendRef);
                        if dref.is_none() && !name.starts_with("a380x/") {
                            util::log(&format!("simvars.lua: dataref not found for {k}: {name}"));
                        }
                        Entry {
                            kind: Kind::Dref(DrefEntry {
                                dref,
                                name,
                                scale: t.get::<Option<f64>>("scale").ok().flatten().unwrap_or(1.0),
                                offset: t.get::<Option<f64>>("offset").ok().flatten().unwrap_or(0.0),
                                indexed: t.get::<Option<bool>>("indexed").ok().flatten().unwrap_or(false),
                                index_base: t.get::<Option<i64>>("index_base").ok().flatten().unwrap_or(1),
                                writable: t.get::<Option<bool>>("writable").ok().flatten().unwrap_or(false),
                            }),
                            owner,
                        }
                    } else {
                        let get = match t.get::<Value>("get").map_err(lua_err)? {
                            Value::Function(f) => Some(lua.create_registry_value(f).map_err(lua_err)?),
                            _ => None,
                        };
                        let set = match t.get::<Value>("set").map_err(lua_err)? {
                            Value::Function(f) => Some(lua.create_registry_value(f).map_err(lua_err)?),
                            _ => None,
                        };
                        if get.is_none() && set.is_none() {
                            return Err(format!("simvars.lua: {k}: needs dref, get or set"));
                        }
                        Entry { kind: Kind::Func { get, set }, owner }
                    }
                }
                _ => continue,
            };
            map.insert(k.to_ascii_uppercase(), entry);
        }
        Ok(DatarefSim {
            lua,
            map,
            shared,
            unmapped: Default::default(),
            unknown_keys: BTreeSet::new(),
            shadow: false,
            requested: Default::default(),
            surfaces: Default::default(),
            errors: 0,
        })
    }

    pub fn mappings(&self) -> usize {
        self.map.len()
    }

    fn report(&mut self, what: String) {
        self.errors += 1;
        if self.errors <= 20 {
            util::log(&what);
        }
    }

    /// The mapping's base value (None: not mapped, or the mapping has no getter).
    fn base_value(&mut self, simvar: &str, index: u32) -> Option<f64> {
        let key = simvar.to_ascii_uppercase();
        if let Kind::Dref(e) = &mut self.map.get_mut(&key)?.kind {
            let i = if e.indexed { (index as i64 - e.index_base).max(0) as usize } else { 0 };
            let r = match e.dref {
                Some(r) => r.0,
                // A dataref of a plugin loaded after us (a380x/...) is looked up again until found.
                None => {
                    let r = util::find_dataref(&e.name)?;
                    e.dref = Some(SendRef(r));
                    r
                }
            };
            return Some(util::read(r, i) * e.scale + e.offset);
        }
        let r = match &self.map.get(&key)?.kind {
            Kind::Dref(_) => return None,
            Kind::Func { get: Some(k), .. } => {
                let f: Function = self.lua.registry_value(k).ok()?;
                f.call::<f64>(index).map_err(|e| format!("simvars.lua {simvar}: {e}"))
            }
            Kind::Func { get: None, .. } => return None,
        };
        match r {
            Ok(v) => Some(v),
            Err(e) => {
                self.report(e);
                None
            }
        }
    }

    /// Apply a module's write to X-Plane when its system is FlyByWire's; true when applied.
    fn apply(&mut self, simvar: &str, index: u32, base: f64) -> bool {
        let Some(entry) = self.map.get(&simvar.to_ascii_uppercase()) else { return false };
        if entry.owner == 0 || self.shared.owns_mask() & entry.owner == 0 {
            return false;
        }
        let r = match &entry.kind {
            Kind::Dref(e) => {
                if !e.writable || e.scale == 0.0 {
                    return false;
                }
                let Some(r) = e.dref else { return false };
                let i = if e.indexed { (index as i64 - e.index_base).max(0) as usize } else { 0 };
                util::write(r.0, i, (base - e.offset) / e.scale);
                return true;
            }
            Kind::Func { set: Some(k), .. } => self.lua.registry_value::<Function>(k).and_then(|f| f.call::<()>((index, base))),
            Kind::Func { set: None, .. } => return false,
        };
        match r {
            Ok(()) => true,
            Err(e) => {
                self.report(format!("simvars.lua {simvar} set: {e}"));
                false
            }
        }
    }
}

impl SimBackend for DatarefSim {
    fn get(&mut self, simvar: &str, unit: &str, index: u32) -> f64 {
        if let Some(v) = self.base_value(simvar, index) {
            return units::from_base(v, unit);
        }
        if let Some(v) = self.shared.store.get(simvar, index) {
            return units::from_base(v, unit);
        }
        if let Ok(mut u) = self.unmapped.lock() {
            u.insert(simvar.to_string());
        }
        0.0
    }

    fn set(&mut self, simvar: &str, unit: &str, index: u32, value: f64) {
        if !value.is_finite() {
            return;
        }
        let base = units::to_base(value, unit);
        self.shared.store.set(simvar, index, base);
        if let Ok(mut s) = self.surfaces.lock() {
            if s.capture(simvar, unit, value) {
                return; // the flight-control bridge applies these (or not)
            }
        }
        if self.shadow || !self.apply(simvar, index, base) {
            if let Ok(mut r) = self.requested.lock() {
                r.insert(format!("write A:{simvar}"));
            }
        }
    }

    fn sim_event(&mut self, name: &str, data: u32) {
        self.shared.push_event(SimEvent { name: name.to_string(), data: [data, 0, 0, 0, 0], from_module: true });
    }

    fn sim_event_ex1(&mut self, name: &str, data: [u32; 5]) {
        self.shared.push_event(SimEvent { name: name.to_string(), data, from_module: true });
    }

    fn key_event(&mut self, id: u32, _args: [u32; 5]) {
        // Numeric gauges.h KEY_* ids need the MSFS SDK's table to name them.
        self.unknown_keys.insert(id);
    }

    fn sim_time(&self) -> f64 {
        // SAFETY: plain query, called on the sim thread.
        unsafe { xplm_sys::XPLMGetElapsedTime() as f64 }
    }

    fn provides(&self, simvar: &str) -> bool {
        self.map.contains_key(&simvar.to_ascii_uppercase())
    }
}
