//! The A380XAvionics <-> A380XWasm link (mirrors native/avionics/a380x_wasm_link.h): plugin messages for L:var
//! deltas, L:var writes, K: events and L:var reads, and the ownership mask a380x/wasm/owns that tells each C
//! system to stand down.

use std::ffi::{CStr, c_char, c_int, c_void};
use std::fmt::Write as _;

use msfs_host::{CommBusMessage, NamedVars, World};
use xplm_sys::*;

pub const MSG_LVARS_DELTA: c_int = 0x0A38_0F01;
pub const MSG_LVAR_SET: c_int = 0x0A38_0F02;
pub const MSG_EVENT: c_int = 0x0A38_0F03;
pub const MSG_LVAR_GET: c_int = 0x0A38_0F04;
pub const MSG_COMMBUS: c_int = 0x0A38_0F05;

/// Ownership bits (a380x_wasm_link.h), by config.json name.
pub const OWNS: [(&str, u32); 14] = [
    ("flight_controls", 1 << 0),
    ("displays", 1 << 1),
    ("engines", 1 << 2),
    ("autopilot", 1 << 3),
    ("fuel", 1 << 4),
    ("electrics", 1 << 5),
    ("hydraulics", 1 << 6),
    ("gear", 1 << 7),
    ("flaps", 1 << 8),
    ("spoilers", 1 << 9),
    ("brakes", 1 << 10),
    ("steering", 1 << 11),
    ("adirs", 1 << 12),
    ("pitch_trim", 1 << 13),
];

/// What is left of `owns` when a gauge has stopped. Every system needs FlyByWire's systems and extra backend; the laws,
/// the spoilers, the trim and the displays' words come from fbw.wasm too, the fuel burn and the thrust from the FADEC.
/// The rest goes on without them: a stopped fbw.wasm must not take the hydraulics away in flight.
pub fn still_owned(owns: u32, alive: impl Fn(&str) -> bool) -> u32 {
    const NEEDS_FBW: [&str; 6] = ["flight_controls", "displays", "engines", "autopilot", "spoilers", "pitch_trim"];
    const NEEDS_FADEC: [&str; 2] = ["engines", "fuel"];
    let without = |names: &[&str]| names.iter().fold(0, |m, n| m | owns_bit(n));
    if !alive("systems") || !alive("Gauge_Extra_Backend") {
        return 0;
    }
    let mut left = owns;
    if !alive("fbw") {
        left &= !without(&NEEDS_FBW);
    }
    if !alive("Gauge_Fadec") {
        left &= !without(&NEEDS_FADEC);
    }
    left
}

pub fn owns_bit(name: &str) -> u32 {
    OWNS.iter().find(|(n, _)| *n == name).map_or(0, |(_, b)| *b)
}

#[repr(C)]
struct Delta {
    size: u32,
    more: u32,
    cursor: u64,
    buf: *mut c_char,
    cap: u32,
    len: u32,
}

#[repr(C)]
struct Set {
    size: u32,
    reserved: u32,
    name: *const c_char,
    value: f64,
}

#[repr(C)]
struct Event {
    size: u32,
    ex1: u32,
    name: *const c_char,
    data: [u32; 5],
}

#[repr(C)]
struct Get {
    size: u32,
    found: i32,
    name: *const c_char,
    value: f64,
}

#[repr(C)]
struct CommBus {
    size: u32,
    len: u32,
    name: *const c_char,
    data: *const c_char,
}

/// "NAME=value\n" lines of every L:var changed after `since`; value as Rust's shortest exact decimal.
pub fn delta_text(vars: &NamedVars, since: u64) -> (String, u64) {
    let (changed, rev) = vars.changed_since(since);
    let mut s = String::with_capacity(changed.len() * 48);
    for (n, v) in changed {
        let v = if v.is_finite() { v } else { 0.0 };
        let _ = writeln!(s, "{n}={v}");
    }
    (s, rev)
}

fn name_of(p: *const c_char) -> Option<String> {
    if p.is_null() {
        return None;
    }
    // SAFETY: the caller passes a NUL-terminated string valid for the call.
    let n = unsafe { CStr::from_ptr(p) }.to_string_lossy().trim().to_string();
    let n = n.strip_prefix("L:").unwrap_or(&n).to_string();
    (!n.is_empty() && n.len() < 256).then_some(n)
}

/// Handle one link message; false when it isn't one.
pub fn handle(msg: c_int, param: *mut c_void, vars: &NamedVars, world: &World, shared: &crate::shared::Shared) -> bool {
    if param.is_null() {
        return matches!(msg, MSG_LVARS_DELTA | MSG_LVAR_SET | MSG_EVENT | MSG_LVAR_GET | MSG_COMMBUS);
    }
    match msg {
        MSG_LVARS_DELTA => {
            // SAFETY: the C side passes an A380XWasmDelta (size checked).
            let d = unsafe { &mut *(param as *mut Delta) };
            if d.size as usize != std::mem::size_of::<Delta>() {
                return true;
            }
            let (text, rev) = delta_text(vars, d.cursor);
            let bytes = text.as_bytes();
            if d.buf.is_null() || bytes.len() + 1 > d.cap as usize {
                d.len = bytes.len() as u32 + 1;
                d.more = 1;
                return true;
            }
            // SAFETY: buf has cap bytes (checked above).
            unsafe {
                std::ptr::copy_nonoverlapping(bytes.as_ptr(), d.buf as *mut u8, bytes.len());
                *d.buf.add(bytes.len()) = 0;
            }
            d.len = bytes.len() as u32;
            d.more = 0;
            d.cursor = rev;
            true
        }
        MSG_LVAR_SET => {
            // SAFETY: as above.
            let s = unsafe { &*(param as *const Set) };
            if s.size as usize == std::mem::size_of::<Set>() && s.value.is_finite() {
                if let Some(n) = name_of(s.name) {
                    vars.set_by_name(&n, s.value);
                }
            }
            true
        }
        MSG_EVENT => {
            // SAFETY: as above.
            let e = unsafe { &*(param as *const Event) };
            if e.size as usize == std::mem::size_of::<Event>() {
                if let Some(n) = name_of(e.name) {
                    // As the cockpit fires it in MSFS: the modules that mapped it, and X-Plane's side unless masked.
                    shared.fire_ex1(&n, e.data, e.ex1 != 0);
                }
            }
            true
        }
        MSG_LVAR_GET => {
            // SAFETY: as above.
            let g = unsafe { &mut *(param as *mut Get) };
            if g.size as usize == std::mem::size_of::<Get>() {
                match name_of(g.name).and_then(|n| vars.get_by_name(&n)) {
                    Some(v) => {
                        g.value = v;
                        g.found = 1;
                    }
                    None => g.found = 0,
                }
            }
            true
        }
        MSG_COMMBUS => {
            // SAFETY: as above.
            let c = unsafe { &*(param as *const CommBus) };
            if c.size as usize == std::mem::size_of::<CommBus>() && !c.data.is_null() && (1..=65536).contains(&c.len) {
                if let Some(event) = name_of(c.name) {
                    // SAFETY: data holds len bytes (its final NUL counted: FlyByWire's C++ listeners ask for it).
                    let data = unsafe { std::slice::from_raw_parts(c.data as *const u8, c.len as usize) }.to_vec();
                    world.post_commbus(CommBusMessage { event, data, from: 0, self_call: false, to_wasm: true, to_js: false });
                }
            }
            true
        }
        _ => false,
    }
}

/// a380x/wasm/owns (int, read-only).
pub struct Owns {
    value: Box<i32>,
    dref: XPLMDataRef,
}

unsafe extern "C" fn read_owns(refcon: *mut c_void) -> c_int {
    // SAFETY: refcon is the boxed i32 owned by Owns until unregister().
    unsafe { *(refcon as *const i32) }
}

impl Owns {
    pub fn register(mask: u32) -> Owns {
        let mut value = Box::new(mask as i32);
        let ptr = &mut *value as *mut i32 as *mut c_void;
        // SAFETY: static name; refcon outlives the registration.
        let dref = unsafe {
            XPLMRegisterDataAccessor(
                c"a380x/wasm/owns".as_ptr(),
                XPLM_TYPE_INT,
                0,
                Some(read_owns),
                None,
                None,
                None,
                None,
                None,
                None,
                None,
                None,
                None,
                None,
                None,
                ptr,
                std::ptr::null_mut(),
            )
        };
        Owns { value, dref }
    }

    pub fn set(&mut self, mask: u32) {
        *self.value = mask as i32;
    }

    pub fn get(&self) -> u32 {
        *self.value as u32
    }

    pub fn unregister(&mut self) {
        *self.value = 0;
        if !self.dref.is_null() {
            // SAFETY: registered in register().
            unsafe { XPLMUnregisterDataAccessor(self.dref) };
            self.dref = std::ptr::null_mut();
        }
    }
}
