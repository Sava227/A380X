//! What the plugin's parts share each frame (modules' simulator backends, the systems bridge, the fuel
//! emulator), and the Lua API they get (simvars.lua, systems.lua).
//!
//! Lua API:
//!   xp.get(name [, i]) -> number          xp.set(name, value [, i])        xp.exists(name) -> bool
//!   xp.command(name)  (once)              xp.begin(name) / xp.finish(name)  (held commands)
//!   sim.get(name [, i]) -> number|nil     sim.set(name, value [, i])        MSFS state X-Plane has no dataref for
//!   owns(system) -> bool                  a380x/wasm/owns has that system's bit ("gear", "engines", ...)
//!   fbw.get(name) -> number|nil           fbw.set(name, value)              FlyByWire L:vars (no "L:")
//!   fbw.event(name [, d0 .. d4])          a K: event, as the cockpit fires it in MSFS: every module that mapped it
//!                                         gets it, and the simulator (systems.lua events, the fuel emulator) acts
//!                                         on it unless a module masks it
//!   fbw.masked(name) -> bool              log(text)

use std::collections::HashMap;
use std::sync::atomic::{AtomicU32, Ordering};
use std::sync::{Arc, Mutex};

use mlua::{Lua, MultiValue, Value, Variadic};
use msfs_host::{NamedVars, SimStore, World};
use xplm_sys::util;
use xplm_sys::*;

/// A sim event for the X-Plane side (systems.lua `events`, the fuel emulator).
#[derive(Clone, Debug)]
pub struct SimEvent {
    pub name: String,
    pub data: [u32; 5],
    /// A module transmitted it (a re-fired / computed event); else the cockpit.
    pub from_module: bool,
}

#[derive(Clone)]
pub struct Shared {
    /// The published ownership mask (a380x_wasm_link.h bits).
    pub owns: Arc<AtomicU32>,
    pub store: SimStore,
    pub lvars: NamedVars,
    pub world: World,
    /// Sim events of this frame, in order.
    pub outbox: Arc<Mutex<Vec<SimEvent>>>,
}

impl Shared {
    pub fn new(lvars: NamedVars, world: World) -> Shared {
        Shared { owns: Default::default(), store: SimStore::default(), lvars, world, outbox: Default::default() }
    }

    pub fn owns_mask(&self) -> u32 {
        self.owns.load(Ordering::Relaxed)
    }

    pub fn owns(&self, system: &str) -> bool {
        let b = crate::link::owns_bit(system);
        b != 0 && self.owns_mask() & b != 0
    }

    pub fn push_event(&self, e: SimEvent) {
        if let Ok(mut o) = self.outbox.lock() {
            if o.len() < 4096 {
                o.push(e);
            }
        }
    }

    pub fn take_events(&self) -> Vec<SimEvent> {
        self.outbox.lock().map(|mut o| std::mem::take(&mut *o)).unwrap_or_default()
    }

    /// A K: event from the cockpit / plugin (see the module doc).
    pub fn fire(&self, name: &str, data: [u32; 5]) {
        self.fire_ex1(name, data, data[1..].iter().any(|&d| d != 0));
    }

    pub fn fire_ex1(&self, name: &str, data: [u32; 5], ex1: bool) {
        self.world.post_event(name, data, ex1);
        if !self.world.is_masked(name) {
            self.push_event(SimEvent { name: name.to_string(), data, from_module: false });
        }
    }
}

/// X-Plane handles are only used on the sim thread (HostState requires Send).
#[derive(Clone, Copy)]
pub struct SendRef(pub XPLMDataRef);
// SAFETY: see above.
unsafe impl Send for SendRef {}

#[derive(Default)]
struct Refs {
    drefs: HashMap<String, Option<SendRef>>,
    cmds: HashMap<String, Option<SendRef>>,
}

impl Refs {
    fn dref(&mut self, name: &str) -> Option<XPLMDataRef> {
        if let Some(r) = self.drefs.get(name) {
            return r.map(|r| r.0);
        }
        let r = util::find_dataref(name);
        // Datarefs of plugins loaded after us appear later: only cache hits.
        if r.is_some() {
            self.drefs.insert(name.to_string(), r.map(SendRef));
        }
        r
    }
    fn cmd(&mut self, name: &str) -> Option<XPLMCommandRef> {
        if let Some(r) = self.cmds.get(name) {
            return r.map(|r| r.0);
        }
        let r = util::find_command(name);
        if r.is_some() {
            self.cmds.insert(name.to_string(), r.map(SendRef));
        }
        r
    }
}

fn idx(i: Option<f64>) -> usize {
    i.filter(|v| v.is_finite() && *v >= 0.0).map_or(0, |v| v as usize)
}

/// Install xp / sim / owns / fbw / log into `lua`.
pub fn install(lua: &Lua, shared: &Shared, tag: &'static str) -> mlua::Result<()> {
    let refs: Arc<Mutex<Refs>> = Default::default();
    let xp = lua.create_table()?;
    let r = refs.clone();
    xp.set(
        "get",
        lua.create_function(move |_, (name, i): (String, Option<f64>)| {
            let d = r.lock().ok().and_then(|mut r| r.dref(&name));
            Ok(d.map_or(0.0, |d| util::read(d, idx(i))))
        })?,
    )?;
    let r = refs.clone();
    xp.set(
        "set",
        lua.create_function(move |_, (name, v, i): (String, f64, Option<f64>)| {
            if v.is_finite() {
                if let Some(d) = r.lock().ok().and_then(|mut r| r.dref(&name)) {
                    util::write(d, idx(i), v);
                }
            }
            Ok(())
        })?,
    )?;
    let r = refs.clone();
    xp.set("exists", lua.create_function(move |_, name: String| Ok(r.lock().ok().and_then(|mut r| r.dref(&name)).is_some()))?)?;
    for (key, which) in [("command", 0), ("begin", 1), ("finish", 2)] {
        let r = refs.clone();
        xp.set(
            key,
            lua.create_function(move |_, name: String| {
                let c = r.lock().ok().and_then(|mut r| r.cmd(&name));
                if let Some(c) = c {
                    // SAFETY: command found by name; X-Plane runs handlers synchronously on this thread.
                    unsafe {
                        match which {
                            0 => XPLMCommandOnce(c),
                            1 => XPLMCommandBegin(c),
                            _ => XPLMCommandEnd(c),
                        }
                    }
                }
                Ok(c.is_some())
            })?,
        )?;
    }
    lua.globals().set("xp", xp)?;

    let sim = lua.create_table()?;
    let s = shared.store.clone();
    sim.set("get", lua.create_function(move |_, (name, i): (String, Option<f64>)| Ok(s.get(&name, idx(i) as u32)))?)?;
    let s = shared.store.clone();
    sim.set(
        "set",
        lua.create_function(move |_, (name, v, i): (String, f64, Option<f64>)| {
            s.set(&name, idx(i) as u32, v);
            Ok(())
        })?,
    )?;
    lua.globals().set("sim", sim)?;

    let sh = shared.clone();
    lua.globals().set("owns", lua.create_function(move |_, name: String| Ok(sh.owns(&name)))?)?;

    let fbw = lua.create_table()?;
    let sh = shared.clone();
    fbw.set("get", lua.create_function(move |_, name: String| Ok(sh.lvars.get_by_name(name.strip_prefix("L:").unwrap_or(&name))))?)?;
    let sh = shared.clone();
    fbw.set(
        "set",
        lua.create_function(move |_, (name, v): (String, f64)| {
            if v.is_finite() {
                sh.lvars.set_by_name(name.strip_prefix("L:").unwrap_or(&name), v);
            }
            Ok(())
        })?,
    )?;
    let sh = shared.clone();
    fbw.set(
        "event",
        lua.create_function(move |_, (name, args): (String, Variadic<f64>)| {
            let mut data = [0u32; 5];
            for (k, a) in args.iter().take(5).enumerate() {
                data[k] = if a.is_finite() { *a as i64 as u32 } else { 0 };
            }
            sh.fire(&name, data);
            Ok(())
        })?,
    )?;
    let sh = shared.clone();
    fbw.set("masked", lua.create_function(move |_, name: String| Ok(sh.world.is_masked(&name)))?)?;
    lua.globals().set("fbw", fbw)?;

    lua.globals().set(
        "log",
        lua.create_function(move |_, args: MultiValue| {
            let parts: Vec<String> = args
                .iter()
                .map(|v| match v {
                    Value::String(s) => s.to_string_lossy().to_string(),
                    other => format!("{other:?}"),
                })
                .collect();
            util::log(&format!("{tag}: {}", parts.join(" ")));
            Ok(())
        })?,
    )?;
    Ok(())
}
