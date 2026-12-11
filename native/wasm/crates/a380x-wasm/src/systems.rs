//! The systems bridge: `plugins/A380XWasm/systems.lua`, the aircraft-specific glue between the A380X's X-Plane
//! cockpit (A380XAvionics' switches and levers) and FlyByWire's modules, per system. It returns
//!   {
//!     inputs  = function(dt) ... end,   -- every frame before the modules: cockpit -> FlyByWire L:vars / K: events
//!     outputs = function(dt) ... end,   -- every frame after them: FlyByWire -> X-Plane, for the systems it owns
//!     events  = { NAME = { owner = "gear", fn = function(d0, d1, d2, d3, d4, from_module) ... end }, ... },
//!   }
//! `events` are what X-Plane does with a sim event (MSFS's own reaction): a module's (systems.wasm re-fires the
//! brake and steering axes, sets the gear handle ...) or the cockpit's when no module masks it. A handler runs
//! only while FlyByWire owns its system (`owner`; "" or absent: always).
//! The Lua API is shared.rs's. Errors are logged (the first 20) and the frame goes on.

use std::collections::HashMap;
use std::path::Path;

use mlua::{Function, Lua, RegistryKey, Table, Value};
use xplm_sys::util::log;

use crate::shared::{Shared, SimEvent};

struct Handler {
    owner: u32,
    f: RegistryKey,
}

pub struct Systems {
    lua: Lua,
    inputs: Option<RegistryKey>,
    outputs: Option<RegistryKey>,
    events: HashMap<String, Handler>,
    shared: Shared,
    errors: u32,
    pub handled: u64,
}

impl Systems {
    pub fn load(path: &Path, shared: Shared) -> Result<Systems, String> {
        let lua = Lua::new();
        crate::shared::install(&lua, &shared, "systems.lua").map_err(|e| e.to_string())?;
        let src = std::fs::read_to_string(path).map_err(|e| format!("{}: {e}", path.display()))?;
        let t: Table = lua.load(&src).set_name("systems.lua").eval().map_err(|e| e.to_string())?;
        let key = |name: &str| -> Result<Option<RegistryKey>, String> {
            match t.get::<Value>(name).map_err(|e| e.to_string())? {
                Value::Function(f) => Ok(Some(lua.create_registry_value(f).map_err(|e| e.to_string())?)),
                _ => Ok(None),
            }
        };
        let inputs = key("inputs")?;
        let outputs = key("outputs")?;
        let mut events = HashMap::new();
        if let Ok(Value::Table(ev)) = t.get::<Value>("events") {
            for pair in ev.pairs::<String, Value>() {
                let (name, v) = pair.map_err(|e| e.to_string())?;
                let (owner, f) = match v {
                    Value::Function(f) => (0, f),
                    Value::Table(h) => {
                        let owner = h.get::<Option<String>>("owner").ok().flatten().unwrap_or_default();
                        let bit = crate::link::owns_bit(&owner);
                        if !owner.is_empty() && bit == 0 {
                            return Err(format!("systems.lua events.{name}: unknown owner {owner}"));
                        }
                        (bit, h.get::<Function>("fn").map_err(|e| format!("systems.lua events.{name}.fn: {e}"))?)
                    }
                    _ => continue,
                };
                events.insert(name.to_ascii_uppercase(), Handler { owner, f: lua.create_registry_value(f).map_err(|e| e.to_string())? });
            }
        }
        drop(t);
        Ok(Systems { lua, inputs, outputs, events, shared, errors: 0, handled: 0 })
    }

    pub fn event_count(&self) -> usize {
        self.events.len()
    }

    fn report(&mut self, what: String) {
        self.errors += 1;
        if self.errors <= 20 {
            log(&what);
        }
    }

    fn call(&mut self, which: bool, dt: f64) {
        let key = if which { &self.inputs } else { &self.outputs };
        let Some(k) = key else { return };
        let r = self.lua.registry_value::<Function>(k).and_then(|f| f.call::<()>(dt));
        if let Err(e) = r {
            self.report(format!("systems.lua {}: {e}", if which { "inputs" } else { "outputs" }));
        }
    }

    pub fn inputs(&mut self, dt: f64) {
        self.call(true, dt);
    }

    pub fn outputs(&mut self, dt: f64) {
        self.call(false, dt);
    }

    /// X-Plane's reaction to one sim event; false when nobody handled it.
    pub fn event(&mut self, e: &SimEvent) -> bool {
        let Some(h) = self.events.get(&e.name.to_ascii_uppercase()) else { return false };
        if h.owner != 0 && self.shared.owns_mask() & h.owner == 0 {
            return false;
        }
        let d = e.data.map(|v| v as i32 as f64);
        let r = self.lua.registry_value::<Function>(&h.f).and_then(|f| f.call::<()>((d[0], d[1], d[2], d[3], d[4], e.from_module)));
        match r {
            Ok(()) => {
                self.handled += 1;
                true
            }
            Err(err) => {
                self.report(format!("systems.lua events.{}: {err}", e.name));
                false
            }
        }
    }
}
