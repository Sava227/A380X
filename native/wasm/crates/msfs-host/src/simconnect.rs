//! In-process SimConnect emulation for WASM modules.
//!
//! Messages are serialised in the real SIMCONNECT_RECV_* layouts and handed
//! to the guest through `SimConnect_GetNextDispatch`.

use std::collections::{HashMap, VecDeque};

use crate::state::SimBackend;

pub const S_OK: i32 = 0;
pub const E_FAIL: i32 = 0x8000_4005_u32 as i32;

pub const RECV_ID_EXCEPTION: u32 = 1;
pub const RECV_ID_OPEN: u32 = 2;
pub const RECV_ID_EVENT: u32 = 4;
pub const RECV_ID_EVENT_FRAME: u32 = 7;
pub const RECV_ID_SIMOBJECT_DATA: u32 = 8;
pub const RECV_ID_CLIENT_DATA: u32 = 16;
/// SIMCONNECT_RECV_ID_EVENT_EX1: the enum's 27th entry (after EVENT_RACE_LAP) in MSFS's SimConnect.h, whose
/// list ends at ENUMERATE_INPUT_EVENT_PARAMS = 37 (fbw.wasm carries a 38-entry table over it).
pub const RECV_ID_EVENT_EX1: u32 = 27;

/// SIMCONNECT_CLIENT_DATA_PERIOD
const CD_PERIOD_ONCE: u32 = 1;
const CD_PERIOD_VISUAL_FRAME: u32 = 2;
const CD_PERIOD_ON_SET: u32 = 3;
const CD_PERIOD_SECOND: u32 = 4;

const PERIOD_NEVER: u32 = 0;
const PERIOD_ONCE: u32 = 1;
const PERIOD_VISUAL_FRAME: u32 = 2;
const PERIOD_SIM_FRAME: u32 = 3;
const PERIOD_SECOND: u32 = 4;
const FLAG_CHANGED: u32 = 1;
const FLAG_TAGGED: u32 = 2;

#[derive(Clone, Debug)]
pub struct Datum {
    pub name: String,
    pub unit: String,
    pub ty: u32,
    pub epsilon: f32,
    pub datum_id: u32,
}

impl Datum {
    /// Size in bytes of one value of this SIMCONNECT_DATATYPE.
    pub fn size(&self) -> usize {
        match self.ty {
            1 | 3 => 4,
            0 | 2 | 4 | 5 => 8,
            6 => 32,
            7 => 64,
            8 => 128,
            9 => 256,
            10 => 260,
            12 => 56,
            13 => 68,
            14 => 48,
            15 | 16 => 24,
            _ => 8,
        }
    }
    fn is_string(&self) -> bool {
        (5..=11).contains(&self.ty)
    }
}

struct Request {
    request_id: u32,
    define_id: u32,
    object_id: u32,
    period: u32,
    flags: u32,
    origin: u32,
    interval: u32,
    counter: u32,
    sent: bool,
    last_second: f64,
    last: Vec<f64>,
}

/// A RequestClientData subscription: the area is the world's, by name.
pub struct ClientRequest {
    pub request_id: u32,
    pub area: String,
    pub define_id: u32,
    pub period: u32,
    pub flags: u32,
    pub interval: u32,
    counter: u32,
    sent: bool,
    last_second: f64,
    last_revision: u64,
    last: Vec<u8>,
}

/// Messages kept for a module that does not read them; one that does has a few dozen a frame.
const QUEUE_LIMIT: usize = 4096;

#[derive(Default)]
pub struct SimConnect {
    pub open: bool,
    pub app_name: String,
    pub defs: HashMap<u32, Vec<Datum>>,
    requests: Vec<Request>,
    /// client event id → sim event name ("" for private client events)
    pub client_events: HashMap<u32, String>,
    /// client event id → notification group
    pub event_groups: HashMap<u32, u32>,
    /// client event ids added to a group as maskable
    pub masked_ids: std::collections::HashSet<u32>,
    /// system event id → name ("1sec", "Frame", "SimStart", ...)
    pub system_events: HashMap<u32, String>,
    pub client_data_ids: HashMap<String, u32>,
    pub client_data_sizes: HashMap<u32, u32>,
    pub facility_defs: HashMap<u32, Vec<String>>,
    /// Client data definitions: (offset, size) entries in order.
    pub client_defs: HashMap<u32, Vec<(usize, usize)>>,
    pub client_requests: Vec<ClientRequest>,
    /// Messages that only become available on the next frame (RECV_OPEN): delivering them during the call
    /// that caused them re-enters the guest's executor (FlyByWire's msfs-rs gauge panics).
    deferred: Vec<Vec<u8>>,
    /// A dispatch proc is running (SimConnect_CallDispatch is not re-entered).
    pub dispatching: bool,
    /// The DispatchProc registered by SimConnect_CallDispatch (table index, context). In MSFS WASM one call
    /// registers it and the simulator then calls it with every message (FlyByWire's msfs-rs calls it once).
    pub dispatch_proc: Option<(u32, u32)>,
    pub queue: VecDeque<Vec<u8>>,
    pub dispatch_buf: (u32, u32),
    pub packet_id: u32,
    sim_started: bool,
    last_1sec: f64,
    last_4sec: f64,
    last_6hz: f64,
}

fn header(buf: &mut Vec<u8>, id: u32) {
    buf.extend_from_slice(&0u32.to_le_bytes()); // dwSize patched in finish()
    buf.extend_from_slice(&6u32.to_le_bytes()); // dwVersion (SimConnect protocol)
    buf.extend_from_slice(&id.to_le_bytes());
}

fn finish(mut buf: Vec<u8>) -> Vec<u8> {
    let n = buf.len() as u32;
    buf[0..4].copy_from_slice(&n.to_le_bytes());
    buf
}

fn put_u32(buf: &mut Vec<u8>, v: u32) {
    buf.extend_from_slice(&v.to_le_bytes());
}

impl SimConnect {
    pub fn on_open(&mut self, name: &str) {
        self.open = true;
        self.app_name = name.to_string();
        let mut b = Vec::with_capacity(308);
        header(&mut b, RECV_ID_OPEN);
        let mut app = [0u8; 256];
        let src = b"MSFS-on-X-Plane";
        app[..src.len()].copy_from_slice(src);
        b.extend_from_slice(&app);
        for v in [12u32, 4, 0, 0, 12, 4, 0, 0, 0, 0] {
            put_u32(&mut b, v);
        }
        self.deferred.push(finish(b));
    }

    pub fn add_datum(&mut self, define_id: u32, d: Datum) {
        self.defs.entry(define_id).or_default().push(d);
    }

    #[allow(clippy::too_many_arguments)]
    pub fn request_data(&mut self, request_id: u32, define_id: u32, object_id: u32, period: u32, flags: u32, origin: u32, interval: u32) {
        self.requests.retain(|r| r.request_id != request_id);
        if period == PERIOD_NEVER {
            return;
        }
        self.requests.push(Request {
            request_id,
            define_id,
            object_id,
            period,
            flags,
            origin,
            interval,
            counter: 0,
            sent: false,
            last_second: f64::NEG_INFINITY,
            last: Vec::new(),
        });
    }

    /// A module that no longer asks for its messages must not fill the memory for the rest of the flight.
    pub fn forget_unread(&mut self) {
        self.queue.drain(..self.queue.len().saturating_sub(QUEUE_LIMIT));
    }

    fn event_msg(group: u32, event: u32, data: u32) -> Vec<u8> {
        let mut b = Vec::with_capacity(24);
        header(&mut b, RECV_ID_EVENT);
        put_u32(&mut b, group);
        put_u32(&mut b, event);
        put_u32(&mut b, data);
        finish(b)
    }

    /// The area name this connection mapped to `id` (MapClientDataNameToID).
    pub fn client_area(&self, id: u32) -> Option<String> {
        self.client_data_ids.iter().find(|(_, v)| **v == id).map(|(n, _)| n.clone())
    }

    /// Byte layout of a client data definition: (offset, size) entries; a definition never declared
    /// covers the whole area as one block.
    pub fn client_layout(&self, define_id: u32) -> Vec<(usize, usize)> {
        self.client_defs.get(&define_id).cloned().unwrap_or_default()
    }

    #[allow(clippy::too_many_arguments)]
    pub fn request_client_data(&mut self, area: String, request_id: u32, define_id: u32, period: u32, flags: u32, interval: u32) {
        self.client_requests.retain(|r| r.request_id != request_id);
        if period == 0 {
            return;
        }
        self.client_requests.push(ClientRequest {
            request_id,
            area,
            define_id,
            period,
            flags,
            interval,
            counter: 0,
            sent: false,
            last_second: f64::NEG_INFINITY,
            last_revision: u64::MAX,
            last: Vec::new(),
        });
    }

    /// Client data subscriptions due this frame, read from the shared areas.
    pub fn client_data_tick(&mut self, world: &crate::world::World, t: f64) {
        let mut out = Vec::new();
        for r in &mut self.client_requests {
            let Some(rev) = world.area_revision(&r.area) else { continue };
            let due = match r.period {
                CD_PERIOD_ONCE => !r.sent,
                CD_PERIOD_VISUAL_FRAME => {
                    r.counter += 1;
                    r.counter > r.interval
                }
                CD_PERIOD_ON_SET => rev != r.last_revision,
                CD_PERIOD_SECOND => t - r.last_second >= 1.0 + r.interval as f64,
                _ => false,
            };
            if !due {
                continue;
            }
            r.counter = 0;
            if r.period == CD_PERIOD_SECOND {
                r.last_second = t;
            }
            let layout = self.client_defs.get(&r.define_id).cloned().unwrap_or_default();
            // A definition never declared covers the whole area as one block.
            let layout = if layout.is_empty() { vec![(0usize, world.area_len(&r.area).unwrap_or(0))] } else { layout };
            let mut data = Vec::new();
            for (off, size) in &layout {
                if let Some((b, _)) = world.read_area(&r.area, *off, *size) {
                    data.extend_from_slice(&b);
                }
            }
            r.last_revision = rev;
            if r.flags & FLAG_CHANGED != 0 && r.sent && data == r.last {
                continue;
            }
            let mut b = Vec::with_capacity(40 + data.len());
            header(&mut b, RECV_ID_CLIENT_DATA);
            put_u32(&mut b, r.request_id);
            put_u32(&mut b, 0); // dwObjectID
            put_u32(&mut b, r.define_id);
            put_u32(&mut b, r.flags);
            put_u32(&mut b, 1); // dwentrynumber
            put_u32(&mut b, 1); // dwoutof
            put_u32(&mut b, layout.len() as u32); // dwDefineCount
            b.extend_from_slice(&data);
            // SimConnect pads messages to a DWORD multiple.
            while b.len() % 4 != 0 {
                b.push(0);
            }
            r.sent = true;
            r.last = data;
            out.push(finish(b));
        }
        self.queue.extend(out);
        self.client_requests.retain(|r| !(r.period == CD_PERIOD_ONCE && r.sent));
    }

    /// Deliver a named event (another module's TransmitClientEvent[_EX1], or the simulator) to every client
    /// event this connection mapped to that name: SIMCONNECT_RECV_EVENT, or SIMCONNECT_RECV_EVENT_EX1 with
    /// all five parameters.
    pub fn fire_named(&mut self, name: &str, data: [u32; 5], ex1: bool) -> bool {
        let ids: Vec<u32> = self.client_events.iter().filter(|(_, n)| n.eq_ignore_ascii_case(name)).map(|(&id, _)| id).collect();
        for &id in &ids {
            let group = self.event_groups.get(&id).copied().unwrap_or(u32::MAX);
            if ex1 {
                let mut b = Vec::with_capacity(40);
                header(&mut b, RECV_ID_EVENT_EX1);
                put_u32(&mut b, group);
                put_u32(&mut b, id);
                for v in data {
                    put_u32(&mut b, v);
                }
                self.queue.push_back(finish(b));
            } else {
                self.queue.push_back(Self::event_msg(group, id, data[0]));
            }
        }
        !ids.is_empty()
    }

    /// Deliver a simulator-side event (an X-Plane command mapped to an MSFS
    /// event name) to every client event the module mapped to it.
    pub fn fire_sim_event(&mut self, name: &str, data: u32) -> bool {
        let mut hit = false;
        let ids: Vec<u32> = self.client_events.iter().filter(|(_, n)| n.eq_ignore_ascii_case(name)).map(|(&id, _)| id).collect();
        for id in ids {
            let group = self.event_groups.get(&id).copied().unwrap_or(u32::MAX);
            self.queue.push_back(Self::event_msg(group, id, data));
            hit = true;
        }
        hit
    }

    fn system_event(&mut self, name: &str, frame: Option<(f32, f32)>) {
        let ids: Vec<u32> = self.system_events.iter().filter(|(_, n)| n.eq_ignore_ascii_case(name)).map(|(&id, _)| id).collect();
        for id in ids {
            match frame {
                Some((fps, speed)) => {
                    let mut b = Vec::with_capacity(32);
                    header(&mut b, RECV_ID_EVENT_FRAME);
                    put_u32(&mut b, u32::MAX);
                    put_u32(&mut b, id);
                    put_u32(&mut b, 0);
                    b.extend_from_slice(&fps.to_le_bytes());
                    b.extend_from_slice(&speed.to_le_bytes());
                    self.queue.push_back(finish(b));
                }
                None => self.queue.push_back(Self::event_msg(u32::MAX, id, 1)),
            }
        }
    }

    /// Called once per simulator frame before the gauges update.
    pub fn tick(&mut self, sim: &mut dyn SimBackend, lvars: &crate::state::NamedVars, dt: f32) {
        if !self.open {
            return;
        }
        self.queue.extend(self.deferred.drain(..));
        let t = sim.sim_time();
        if !self.sim_started {
            self.sim_started = true;
            self.system_event("SimStart", None);
            self.system_event("FlightLoaded", None);
            self.system_event("AircraftLoaded", None);
        }
        self.system_event("Frame", Some((if dt > 0.0 { 1.0 / dt } else { 30.0 }, 1.0)));
        if t - self.last_1sec >= 1.0 {
            self.last_1sec = t;
            self.system_event("1sec", None);
        }
        if t - self.last_4sec >= 4.0 {
            self.last_4sec = t;
            self.system_event("4sec", None);
        }
        if t - self.last_6hz >= 1.0 / 6.0 {
            self.last_6hz = t;
            self.system_event("6Hz", None);
        }

        let mut out = Vec::new();
        for r in &mut self.requests {
            let due = match r.period {
                PERIOD_ONCE => !r.sent,
                PERIOD_VISUAL_FRAME | PERIOD_SIM_FRAME => {
                    r.counter += 1;
                    r.counter > r.interval
                }
                PERIOD_SECOND => t - r.last_second >= 1.0 + r.interval as f64,
                _ => false,
            };
            if !due || (r.origin > 0 && !r.sent && t < r.origin as f64) {
                continue;
            }
            r.counter = 0;
            if r.period == PERIOD_SECOND {
                r.last_second = t;
            }
            let Some(def) = self.defs.get(&r.define_id) else { continue };
            // "L:NAME" in a data definition is an L:var (FlyByWire reads A32NX_IS_READY and others this way).
            let values: Vec<f64> = def
                .iter()
                .map(|d| match d.name.strip_prefix("L:") {
                    Some(l) => lvars.get_by_name(l).unwrap_or(0.0),
                    None if d.is_string() => 0.0,
                    None => sim.get(simvar_base(&d.name), &d.unit, simvar_index(&d.name)),
                })
                .collect();
            let changed: Vec<bool> = def
                .iter()
                .enumerate()
                .map(|(i, d)| r.last.get(i).is_none_or(|&old| (old - values[i]).abs() > d.epsilon.max(0.0) as f64 || !r.sent))
                .collect();
            if r.flags & FLAG_CHANGED != 0 && r.sent && !changed.iter().any(|&c| c) {
                continue;
            }
            let tagged = r.flags & FLAG_TAGGED != 0;
            let mut b = Vec::with_capacity(40 + def.len() * 12);
            header(&mut b, RECV_ID_SIMOBJECT_DATA);
            put_u32(&mut b, r.request_id);
            put_u32(&mut b, r.object_id);
            put_u32(&mut b, r.define_id);
            put_u32(&mut b, r.flags);
            put_u32(&mut b, 1); // dwentrynumber
            put_u32(&mut b, 1); // dwoutof
            let count_pos = b.len();
            put_u32(&mut b, 0); // dwDefineCount
            let mut count = 0u32;
            for (i, d) in def.iter().enumerate() {
                if tagged && r.flags & FLAG_CHANGED != 0 && !changed[i] {
                    continue;
                }
                if tagged {
                    put_u32(&mut b, d.datum_id);
                }
                encode_value(&mut b, d, values[i], sim);
                count += 1;
            }
            b[count_pos..count_pos + 4].copy_from_slice(&count.to_le_bytes());
            r.sent = true;
            r.last = values;
            out.push(finish(b));
        }
        self.queue.extend(out);
        self.requests.retain(|r| !(r.period == PERIOD_ONCE && r.sent));
    }
}

/// "GENERAL ENG RPM:2" → index 2.
pub fn simvar_index(name: &str) -> u32 {
    name.rsplit_once(':').and_then(|(_, i)| i.trim().parse().ok()).unwrap_or(0)
}

/// Strip an index suffix: "GENERAL ENG RPM:2" → "GENERAL ENG RPM".
pub fn simvar_base(name: &str) -> &str {
    match name.rsplit_once(':') {
        Some((base, idx)) if idx.trim().parse::<u32>().is_ok() => base,
        _ => name,
    }
}

fn encode_value(b: &mut Vec<u8>, d: &Datum, v: f64, sim: &mut dyn SimBackend) {
    match d.ty {
        // XYZ of "STRUCT BODY ROTATION VELOCITY" / "ACCELERATION": the three simvars with the same meaning, rad/s.
        16 if d.name.starts_with("STRUCT BODY ROTATION ") => {
            let what = &d.name["STRUCT BODY ROTATION ".len()..];
            for axis in ["X", "Y", "Z"] {
                let w = sim.get(&format!("ROTATION {what} BODY {axis}"), "", 0);
                b.extend_from_slice(&w.to_le_bytes());
            }
        }
        1 => b.extend_from_slice(&(v as i32).to_le_bytes()),
        2 => b.extend_from_slice(&(v as i64).to_le_bytes()),
        3 => b.extend_from_slice(&(v as f32).to_le_bytes()),
        0 | 4 => b.extend_from_slice(&v.to_le_bytes()),
        _ => b.extend(std::iter::repeat_n(0u8, d.size())),
    }
}

/// Decode one datum from guest data (SetDataOnSimObject).
pub fn decode_value(d: &Datum, bytes: &[u8]) -> Option<f64> {
    Some(match d.ty {
        1 => i32::from_le_bytes(bytes.get(..4)?.try_into().ok()?) as f64,
        2 => i64::from_le_bytes(bytes.get(..8)?.try_into().ok()?) as f64,
        3 => f32::from_le_bytes(bytes.get(..4)?.try_into().ok()?) as f64,
        0 | 4 => f64::from_le_bytes(bytes.get(..8)?.try_into().ok()?),
        _ => return None,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn unread_messages_do_not_pile_up() {
        let mut c = SimConnect::default();
        c.queue.extend((0..QUEUE_LIMIT as u32 + 10).map(|i| i.to_le_bytes().to_vec()));
        c.forget_unread();
        assert_eq!(c.queue.len(), QUEUE_LIMIT);
        assert_eq!(c.queue[0], 10u32.to_le_bytes()); // the oldest go
        c.queue.truncate(3);
        c.forget_unread();
        assert_eq!(c.queue.len(), 3);
    }
}
