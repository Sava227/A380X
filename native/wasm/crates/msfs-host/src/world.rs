//! What every WASM module of one aircraft shares, as in MSFS (FlyByWire runs systems, fbw, fadec, extras
//! and terronnd side by side and they talk through these):
//!  - SimConnect client data areas, by name (CreateClientData / SetClientData / RequestClientData);
//!  - named events: a client event one module transmits (TransmitClientEvent[_EX1]) or the simulator fires
//!    reaches every module that mapped that event name;
//!  - numeric key events (trigger_key_event[_EX1]) reach every registered key event handler;
//!  - CommBus messages between modules (and to / from the JS instruments);
//!  - H: events (`(>H:NAME)`) for the JS instruments.
//! `World` is a handle: clones share one store. Each module keeps cursors into the event logs.

use std::collections::{HashMap, VecDeque};
use std::sync::{Arc, Mutex, MutexGuard};

const LOG_KEEP: usize = 4096;

#[derive(Clone, Debug)]
pub struct WorldEvent {
    pub name: String,
    pub data: [u32; 5],
    pub ex1: bool,
    /// Instance id of the module that transmitted it (0: the simulator / the plugin). A module's own
    /// SimConnect_TransmitClientEvent doesn't come back to it: msfs-rs transmits at its notification group's
    /// priority, and SimConnect passes such an event on to lower-priority groups only (FlyByWire masks the
    /// pilot's AXIS_*_BRAKE_SET and re-fires the computed value; a loop-back would feed it back as pedal input).
    pub from: u64,
}

#[derive(Clone, Debug)]
pub struct CommBusMessage {
    pub event: String,
    pub data: Vec<u8>,
    /// Instance id of the sending module (0: JS / the plugin).
    pub from: u64,
    /// The sender asked to be called too (FsCommBusBroadcast_WasmSelfCall).
    pub self_call: bool,
    pub to_wasm: bool,
    pub to_js: bool,
}

#[derive(Default)]
pub struct Area {
    pub data: Vec<u8>,
    /// Bumped by every SetClientData (requests with PERIOD_ON_SET compare it).
    pub revision: u64,
}

struct Log<T> {
    items: VecDeque<(u64, T)>,
    next: u64,
}

impl<T: Clone> Default for Log<T> {
    fn default() -> Self {
        Log { items: VecDeque::new(), next: 1 }
    }
}

impl<T: Clone> Log<T> {
    fn push(&mut self, v: T) {
        self.items.push_back((self.next, v));
        self.next += 1;
        while self.items.len() > LOG_KEEP {
            self.items.pop_front();
        }
    }
    /// Entries after `cursor`; moves the cursor to the newest.
    fn since(&self, cursor: &mut u64) -> Vec<T> {
        let out: Vec<T> = self.items.iter().filter(|(s, _)| *s > *cursor).map(|(_, v)| v.clone()).collect();
        *cursor = self.next - 1;
        out
    }
}

#[derive(Default)]
struct Inner {
    areas: HashMap<String, Area>,
    events: Log<WorldEvent>,
    keys: Log<(u32, [u32; 5])>,
    commbus: Log<CommBusMessage>,
    h_events: Log<String>,
    next_instance: u64,
    /// Sim event names a module masks (AddClientEventToNotificationGroup with bMaskable): the simulator
    /// doesn't act on them when the pilot fires them, the masking module does (and re-fires what it wants).
    masked: std::collections::HashSet<String>,
}

#[derive(Clone, Default)]
pub struct World {
    inner: Arc<Mutex<Inner>>,
}

impl World {
    fn lock(&self) -> MutexGuard<'_, Inner> {
        self.inner.lock().unwrap_or_else(|e| e.into_inner())
    }

    /// A new module instance id (CommBus sender identity).
    pub fn instance_id(&self) -> u64 {
        let mut i = self.lock();
        i.next_instance += 1;
        i.next_instance
    }

    // ---- client data ----

    /// Create (or grow) the named area.
    pub fn create_area(&self, name: &str, size: usize) {
        let mut i = self.lock();
        let a = i.areas.entry(name.to_string()).or_default();
        if a.data.len() < size {
            a.data.resize(size, 0);
        }
    }

    /// Write `bytes` at `offset` (the area grows if needed).
    pub fn write_area(&self, name: &str, offset: usize, bytes: &[u8]) {
        let mut i = self.lock();
        let a = i.areas.entry(name.to_string()).or_default();
        if a.data.len() < offset + bytes.len() {
            a.data.resize(offset + bytes.len(), 0);
        }
        a.data[offset..offset + bytes.len()].copy_from_slice(bytes);
        a.revision += 1;
    }

    /// `size` bytes at `offset` (zero-filled past the end) and the area's revision.
    pub fn read_area(&self, name: &str, offset: usize, size: usize) -> Option<(Vec<u8>, u64)> {
        let i = self.lock();
        let a = i.areas.get(name)?;
        let mut out = vec![0u8; size];
        if offset < a.data.len() {
            let n = size.min(a.data.len() - offset);
            out[..n].copy_from_slice(&a.data[offset..offset + n]);
        }
        Some((out, a.revision))
    }

    pub fn area_len(&self, name: &str) -> Option<usize> {
        self.lock().areas.get(name).map(|a| a.data.len())
    }

    pub fn area_revision(&self, name: &str) -> Option<u64> {
        self.lock().areas.get(name).map(|a| a.revision)
    }

    pub fn area_names(&self) -> Vec<(String, usize)> {
        let mut v: Vec<_> = self.lock().areas.iter().map(|(n, a)| (n.clone(), a.data.len())).collect();
        v.sort();
        v
    }

    // ---- events ----

    pub fn add_mask(&self, name: &str) {
        if !name.is_empty() {
            self.lock().masked.insert(name.to_ascii_uppercase());
        }
    }
    pub fn is_masked(&self, name: &str) -> bool {
        self.lock().masked.contains(&name.to_ascii_uppercase())
    }
    pub fn masked(&self) -> Vec<String> {
        let mut v: Vec<String> = self.lock().masked.iter().cloned().collect();
        v.sort();
        v
    }

    pub fn post_event(&self, name: &str, data: [u32; 5], ex1: bool) {
        self.post_event_from(name, data, ex1, 0);
    }
    pub fn post_event_from(&self, name: &str, data: [u32; 5], ex1: bool, from: u64) {
        self.lock().events.push(WorldEvent { name: name.to_string(), data, ex1, from });
    }
    pub fn events_since(&self, cursor: &mut u64) -> Vec<WorldEvent> {
        self.lock().events.since(cursor)
    }

    pub fn post_key(&self, id: u32, data: [u32; 5]) {
        self.lock().keys.push((id, data));
    }
    pub fn keys_since(&self, cursor: &mut u64) -> Vec<(u32, [u32; 5])> {
        self.lock().keys.since(cursor)
    }

    pub fn post_commbus(&self, m: CommBusMessage) {
        self.lock().commbus.push(m);
    }
    pub fn commbus_since(&self, cursor: &mut u64) -> Vec<CommBusMessage> {
        self.lock().commbus.since(cursor)
    }

    pub fn post_h_event(&self, name: &str) {
        self.lock().h_events.push(name.to_string());
    }
    pub fn h_events_since(&self, cursor: &mut u64) -> Vec<String> {
        self.lock().h_events.since(cursor)
    }

    /// Cursors that start at "now" (a module started later doesn't replay old events).
    pub fn cursors_now(&self) -> [u64; 4] {
        let i = self.lock();
        [i.events.next - 1, i.keys.next - 1, i.commbus.next - 1, i.h_events.next - 1]
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn areas_and_logs_are_shared() {
        let w = World::default();
        let w2 = w.clone();
        w.create_area("A", 8);
        w2.write_area("A", 4, &[1, 2, 3, 4]);
        let (b, rev) = w.read_area("A", 2, 8).unwrap();
        assert_eq!(b, vec![0, 0, 1, 2, 3, 4, 0, 0]);
        assert_eq!(rev, 1);
        let mut c = 0;
        w.post_event("X", [1, 0, 0, 0, 0], false);
        assert_eq!(w2.events_since(&mut c).len(), 1);
        assert_eq!(w2.events_since(&mut c).len(), 0);
        w2.post_event("Y", [2, 0, 0, 0, 0], true);
        let e = w.events_since(&mut c);
        assert_eq!((e.len(), e[0].name.as_str(), e[0].ex1), (1, "Y", true));
    }
}
