//! FlyByWire's L:vars as X-Plane datarefs (`a380x/fbw/L/<NAME>`, read/write, double), plus status datarefs.
//! The modules keep registering L:vars as systems come alive; `sync` adds the new ones.

use std::collections::HashMap;
use std::ffi::{CString, c_double, c_float, c_int, c_void};

use msfs_host::NamedVars;
use xplm_sys::*;

struct Slot {
    vars: NamedVars,
    id: i32,
}

unsafe extern "C" fn read_lvar(refcon: *mut c_void) -> c_double {
    // SAFETY: refcon is a Box<Slot> owned by Exports until unregister().
    let s = unsafe { &*(refcon as *const Slot) };
    s.vars.get(s.id)
}

unsafe extern "C" fn write_lvar(refcon: *mut c_void, v: c_double) {
    // SAFETY: as above.
    let s = unsafe { &*(refcon as *const Slot) };
    if v.is_finite() {
        s.vars.set(s.id, v);
    }
}

unsafe extern "C" fn read_lvar_f(refcon: *mut c_void) -> c_float {
    // SAFETY: as above.
    unsafe { read_lvar(refcon) as c_float }
}

unsafe extern "C" fn write_lvar_f(refcon: *mut c_void, v: c_float) {
    // SAFETY: as above.
    unsafe { write_lvar(refcon, v as c_double) }
}

#[derive(Default)]
pub struct Exports {
    by_name: HashMap<String, (XPLMDataRef, *mut Slot)>,
}

impl Exports {
    /// Register a dataref for every L:var not exported yet.
    pub fn sync(&mut self, vars: &NamedVars) {
        for (id, (name, _)) in vars.snapshot().into_iter().enumerate() {
            if self.by_name.contains_key(&name) || name.is_empty() {
                continue;
            }
            let Ok(dref) = CString::new(format!("a380x/fbw/L/{name}")) else { continue };
            let slot = Box::into_raw(Box::new(Slot { vars: vars.clone(), id: id as i32 }));
            // SAFETY: valid name; callbacks and refcon stay valid until XPLMUnregisterDataAccessor.
            let r = unsafe {
                XPLMRegisterDataAccessor(
                    dref.as_ptr(),
                    XPLM_TYPE_FLOAT | XPLM_TYPE_DOUBLE,
                    1,
                    None,
                    None,
                    Some(read_lvar_f),
                    Some(write_lvar_f),
                    Some(read_lvar),
                    Some(write_lvar),
                    None,
                    None,
                    None,
                    None,
                    None,
                    None,
                    slot as *mut c_void,
                    slot as *mut c_void,
                )
            };
            self.by_name.insert(name, (r, slot));
        }
    }

    pub fn unregister(&mut self) {
        for (_, (r, slot)) in self.by_name.drain() {
            // SAFETY: registered in sync(); the slot is freed after X-Plane no longer calls back.
            unsafe {
                if !r.is_null() {
                    XPLMUnregisterDataAccessor(r);
                }
                drop(Box::from_raw(slot));
            }
        }
    }
}

/// a380x/wasm/running (gauges running), a380x/wasm/ms_per_frame, a380x/wasm/lvars, a380x/wasm/flight_controls.
pub struct Status {
    values: Box<[f64; 4]>,
    refs: Vec<XPLMDataRef>,
}

unsafe extern "C" fn read_status_i(refcon: *mut c_void) -> c_int {
    // SAFETY: refcon points into Status.values, alive until unregister().
    unsafe { *(refcon as *const f64) as c_int }
}

unsafe extern "C" fn read_status_f(refcon: *mut c_void) -> c_float {
    // SAFETY: as above.
    unsafe { *(refcon as *const f64) as c_float }
}

impl Status {
    pub fn register() -> Status {
        let mut s = Status { values: Box::new([0.0; 4]), refs: Vec::new() };
        let base = s.values.as_mut_ptr();
        for (i, (name, float)) in [("a380x/wasm/running", false), ("a380x/wasm/ms_per_frame", true), ("a380x/wasm/lvars", false), ("a380x/wasm/flight_controls", false)].iter().enumerate() {
            let c = CString::new(*name).expect("static name");
            // SAFETY: refcon points into the boxed array, which outlives the registration.
            let r = unsafe {
                XPLMRegisterDataAccessor(
                    c.as_ptr(),
                    if *float { XPLM_TYPE_FLOAT } else { XPLM_TYPE_INT },
                    0,
                    if *float { None } else { Some(read_status_i) },
                    None,
                    if *float { Some(read_status_f) } else { None },
                    None,
                    None,
                    None,
                    None,
                    None,
                    None,
                    None,
                    None,
                    None,
                    base.wrapping_add(i) as *mut c_void,
                    std::ptr::null_mut(),
                )
            };
            s.refs.push(r);
        }
        s
    }

    pub fn set(&mut self, running: usize, ms: f64, lvars: usize, flying: bool) {
        self.values[0] = running as f64;
        self.values[1] = ms;
        self.values[2] = lvars as f64;
        self.values[3] = if flying { 1.0 } else { 0.0 };
    }

    pub fn unregister(&mut self) {
        for r in self.refs.drain(..) {
            if !r.is_null() {
                // SAFETY: registered in register().
                unsafe { XPLMUnregisterDataAccessor(r) };
            }
        }
    }
}
