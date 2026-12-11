//! Hand-written FFI bindings for the parts of the X-Plane 12 SDK (XPLM 4.3)
//! the A350 and A380X WASM plugins use. Symbols resolve against X-Plane at load time
//! (`-undefined dynamic_lookup`), so nothing is linked here.
//!
//! Declarations follow `sdk/CHeaders/XPLM/*.h`.

#![allow(non_camel_case_types)]

use std::ffi::{c_char, c_double, c_float, c_int, c_void};

pub type XPLMDataRef = *mut c_void;
pub type XPLMCommandRef = *mut c_void;
/// 0 begin, 1 continue, 2 end.
pub type XPLMCommandPhase = c_int;
pub type XPLMCommandCallback_f = unsafe extern "C" fn(cmd: XPLMCommandRef, phase: XPLMCommandPhase, refcon: *mut c_void) -> c_int;
pub type XPLMGetDatai_f = unsafe extern "C" fn(refcon: *mut c_void) -> c_int;
pub type XPLMSetDatai_f = unsafe extern "C" fn(refcon: *mut c_void, v: c_int);
pub type XPLMGetDataf_f = unsafe extern "C" fn(refcon: *mut c_void) -> c_float;
pub type XPLMSetDataf_f = unsafe extern "C" fn(refcon: *mut c_void, v: c_float);
pub type XPLMGetDatad_f = unsafe extern "C" fn(refcon: *mut c_void) -> c_double;
pub type XPLMSetDatad_f = unsafe extern "C" fn(refcon: *mut c_void, v: c_double);
pub type XPLMGetDatavi_f = unsafe extern "C" fn(refcon: *mut c_void, out: *mut c_int, offset: c_int, max: c_int) -> c_int;
pub type XPLMSetDatavi_f = unsafe extern "C" fn(refcon: *mut c_void, values: *mut c_int, offset: c_int, count: c_int);
pub type XPLMGetDatavf_f = unsafe extern "C" fn(refcon: *mut c_void, out: *mut c_float, offset: c_int, max: c_int) -> c_int;
pub type XPLMSetDatavf_f = unsafe extern "C" fn(refcon: *mut c_void, values: *mut c_float, offset: c_int, count: c_int);
pub type XPLMGetDatab_f = unsafe extern "C" fn(refcon: *mut c_void, out: *mut c_void, offset: c_int, max: c_int) -> c_int;
pub type XPLMSetDatab_f = unsafe extern "C" fn(refcon: *mut c_void, values: *mut c_void, offset: c_int, count: c_int);
pub type XPLMFlightLoopID = *mut c_void;
pub type XPLMPluginID = c_int;

/// float (*)(float elapsedSinceLastCall, float elapsedTimeSinceLastFlightLoop, int counter, void* refcon)
pub type XPLMFlightLoop_f = Option<unsafe extern "C" fn(c_float, c_float, c_int, *mut c_void) -> c_float>;

pub type XPLMAvionicsID = *mut c_void;

// XPLMDisplay.h (XPLM410) custom avionics devices
pub type XPLMAvionicsScreenCallback_f = Option<unsafe extern "C" fn(*mut c_void)>;
pub type XPLMAvionicsBezelCallback_f = Option<unsafe extern "C" fn(c_float, c_float, c_float, *mut c_void)>;
/// int (*)(int x, int y, XPLMMouseStatus, void* refcon)
pub type XPLMAvionicsMouse_f = Option<unsafe extern "C" fn(c_int, c_int, c_int, *mut c_void) -> c_int>;
pub type XPLMAvionicsMouseWheel_f = Option<unsafe extern "C" fn(c_int, c_int, c_int, c_int, *mut c_void) -> c_int>;
/// XPLMCursorStatus (*)(int x, int y, void* refcon)
pub type XPLMAvionicsCursor_f = Option<unsafe extern "C" fn(c_int, c_int, *mut c_void) -> c_int>;
pub type XPLMAvionicsKeyboard_f = Option<unsafe extern "C" fn(c_char, c_int, c_char, *mut c_void, c_int) -> c_int>;
pub type XPLMAvionicsBrightness_f = Option<unsafe extern "C" fn(c_float, c_float, c_float, *mut c_void) -> c_float>;

#[repr(C)]
pub struct XPLMCreateAvionics_t {
    pub struct_size: c_int,
    pub screen_width: c_int,
    pub screen_height: c_int,
    pub bezel_width: c_int,
    pub bezel_height: c_int,
    pub screen_offset_x: c_int,
    pub screen_offset_y: c_int,
    pub draw_on_demand: c_int,
    pub bezel_draw_callback: XPLMAvionicsBezelCallback_f,
    pub draw_callback: XPLMAvionicsScreenCallback_f,
    pub bezel_click_callback: XPLMAvionicsMouse_f,
    pub bezel_right_click_callback: XPLMAvionicsMouse_f,
    pub bezel_scroll_callback: XPLMAvionicsMouseWheel_f,
    pub bezel_cursor_callback: XPLMAvionicsCursor_f,
    pub screen_touch_callback: XPLMAvionicsMouse_f,
    pub screen_right_touch_callback: XPLMAvionicsMouse_f,
    pub screen_scroll_callback: XPLMAvionicsMouseWheel_f,
    pub screen_cursor_callback: XPLMAvionicsCursor_f,
    pub keyboard_callback: XPLMAvionicsKeyboard_f,
    pub brightness_callback: XPLMAvionicsBrightness_f,
    pub device_id: *const c_char,
    pub device_name: *const c_char,
    pub refcon: *mut c_void,
}

pub const XPLM_MOUSE_DOWN: c_int = 1;
pub const XPLM_MOUSE_DRAG: c_int = 2;
pub const XPLM_MOUSE_UP: c_int = 3;

pub const XPLM_FLIGHT_LOOP_PHASE_BEFORE_FLIGHT_MODEL: c_int = 0;
pub const XPLM_FLIGHT_LOOP_PHASE_AFTER_FLIGHT_MODEL: c_int = 1;

#[repr(C)]
pub struct XPLMCreateFlightLoop_t {
    pub struct_size: c_int,
    pub phase: c_int,
    pub callback_func: XPLMFlightLoop_f,
    pub refcon: *mut c_void,
}

// XPLMPlugin.h messages
pub const XPLM_MSG_PLANE_LOADED: c_int = 102;
pub const XPLM_MSG_PLANE_UNLOADED: c_int = 106;
pub const XPLM_USER_AIRCRAFT: c_int = 0;

unsafe extern "C" {
    // XPLMUtilities
    pub fn XPLMDebugString(s: *const c_char);
    pub fn XPLMGetSystemPath(out_path: *mut c_char);
    pub fn XPLMFindCommand(name: *const c_char) -> XPLMCommandRef;
    pub fn XPLMCreateCommand(name: *const c_char, description: *const c_char) -> XPLMCommandRef;
    pub fn XPLMRegisterCommandHandler(cmd: XPLMCommandRef, handler: XPLMCommandCallback_f, before: c_int, refcon: *mut c_void);
    pub fn XPLMUnregisterCommandHandler(cmd: XPLMCommandRef, handler: XPLMCommandCallback_f, before: c_int, refcon: *mut c_void);
    #[allow(clippy::too_many_arguments)]
    pub fn XPLMRegisterDataAccessor(
        name: *const c_char,
        types: c_int,
        writable: c_int,
        read_int: Option<XPLMGetDatai_f>,
        write_int: Option<XPLMSetDatai_f>,
        read_float: Option<XPLMGetDataf_f>,
        write_float: Option<XPLMSetDataf_f>,
        read_double: Option<XPLMGetDatad_f>,
        write_double: Option<XPLMSetDatad_f>,
        read_int_array: Option<XPLMGetDatavi_f>,
        write_int_array: Option<XPLMSetDatavi_f>,
        read_float_array: Option<XPLMGetDatavf_f>,
        write_float_array: Option<XPLMSetDatavf_f>,
        read_data: Option<XPLMGetDatab_f>,
        write_data: Option<XPLMSetDatab_f>,
        read_refcon: *mut c_void,
        write_refcon: *mut c_void,
    ) -> XPLMDataRef;
    pub fn XPLMUnregisterDataAccessor(r: XPLMDataRef);
    pub fn XPLMCommandOnce(cmd: XPLMCommandRef);
    pub fn XPLMCommandBegin(cmd: XPLMCommandRef);
    pub fn XPLMCommandEnd(cmd: XPLMCommandRef);

    pub fn XPLMEnableFeature(feature: *const c_char, enable: c_int);
    pub fn XPLMHasFeature(feature: *const c_char) -> c_int;

    // XPLMPlanes
    pub fn XPLMGetNthAircraftModel(index: c_int, out_file_name: *mut c_char, out_path: *mut c_char);

    // XPLMDataAccess
    pub fn XPLMFindDataRef(name: *const c_char) -> XPLMDataRef;
    pub fn XPLMGetDataRefTypes(r: XPLMDataRef) -> c_int;
    pub fn XPLMCanWriteDataRef(r: XPLMDataRef) -> c_int;
    pub fn XPLMGetDatai(r: XPLMDataRef) -> c_int;
    pub fn XPLMSetDatai(r: XPLMDataRef, v: c_int);
    pub fn XPLMGetDataf(r: XPLMDataRef) -> c_float;
    pub fn XPLMSetDataf(r: XPLMDataRef, v: c_float);
    pub fn XPLMGetDatad(r: XPLMDataRef) -> c_double;
    pub fn XPLMSetDatad(r: XPLMDataRef, v: c_double);
    pub fn XPLMGetDatavi(r: XPLMDataRef, out: *mut c_int, offset: c_int, max: c_int) -> c_int;
    pub fn XPLMSetDatavi(r: XPLMDataRef, values: *mut c_int, offset: c_int, count: c_int);
    pub fn XPLMGetDatavf(r: XPLMDataRef, out: *mut c_float, offset: c_int, max: c_int) -> c_int;
    pub fn XPLMSetDatavf(r: XPLMDataRef, values: *mut c_float, offset: c_int, count: c_int);

    // XPLMDisplay avionics
    pub fn XPLMCreateAvionicsEx(params: *mut XPLMCreateAvionics_t) -> XPLMAvionicsID;
    pub fn XPLMDestroyAvionics(id: XPLMAvionicsID);

    // XPLMGraphics
    pub fn XPLMGenerateTextureNumbers(out: *mut c_int, count: c_int);
    pub fn XPLMBindTexture2d(tex: c_int, unit: c_int);
    pub fn XPLMSetGraphicsState(fog: c_int, tex_units: c_int, lighting: c_int, alpha_testing: c_int, alpha_blending: c_int, depth_testing: c_int, depth_writing: c_int);

    // XPLMProcessing
    pub fn XPLMCreateFlightLoop(params: *mut XPLMCreateFlightLoop_t) -> XPLMFlightLoopID;
    pub fn XPLMDestroyFlightLoop(id: XPLMFlightLoopID);
    pub fn XPLMScheduleFlightLoop(id: XPLMFlightLoopID, interval: c_float, relative_to_now: c_int);
    pub fn XPLMGetElapsedTime() -> c_float;
}

// XPLMDataTypeID bits
pub const XPLM_TYPE_INT: c_int = 1;
pub const XPLM_TYPE_FLOAT: c_int = 2;
pub const XPLM_TYPE_DOUBLE: c_int = 4;
pub const XPLM_TYPE_FLOAT_ARRAY: c_int = 8;
pub const XPLM_TYPE_INT_ARRAY: c_int = 16;

/// Safe-ish helpers used by the plugin.
pub mod util {
    use super::*;
    use std::ffi::CString;

    pub fn log(msg: &str) {
        if let Ok(c) = CString::new(format!("A380X WASM: {msg}\n")) {
            // SAFETY: X-Plane copies the NUL-terminated string.
            unsafe { XPLMDebugString(c.as_ptr()) };
        }
    }

    pub fn find_dataref(name: &str) -> Option<XPLMDataRef> {
        let c = CString::new(name).ok()?;
        // SAFETY: valid C string; X-Plane returns null when not found.
        let r = unsafe { XPLMFindDataRef(c.as_ptr()) };
        (!r.is_null()).then_some(r)
    }

    pub fn find_command(name: &str) -> Option<XPLMCommandRef> {
        let c = CString::new(name).ok()?;
        // SAFETY: as above.
        let r = unsafe { XPLMFindCommand(c.as_ptr()) };
        (!r.is_null()).then_some(r)
    }

    /// Read a dataref (any numeric type; `index` selects an array element).
    pub fn read(r: XPLMDataRef, index: usize) -> f64 {
        // SAFETY: `r` came from XPLMFindDataRef; array reads are bounds-checked by X-Plane.
        unsafe {
            let t = XPLMGetDataRefTypes(r);
            if t & XPLM_TYPE_DOUBLE != 0 {
                XPLMGetDatad(r)
            } else if t & XPLM_TYPE_FLOAT != 0 {
                XPLMGetDataf(r) as f64
            } else if t & XPLM_TYPE_INT != 0 {
                XPLMGetDatai(r) as f64
            } else if t & XPLM_TYPE_FLOAT_ARRAY != 0 {
                let mut v = 0f32;
                XPLMGetDatavf(r, &mut v, index as c_int, 1);
                v as f64
            } else if t & XPLM_TYPE_INT_ARRAY != 0 {
                let mut v = 0i32;
                XPLMGetDatavi(r, &mut v, index as c_int, 1);
                v as f64
            } else {
                0.0
            }
        }
    }

    pub fn write(r: XPLMDataRef, index: usize, value: f64) {
        // SAFETY: as for `read`.
        unsafe {
            let t = XPLMGetDataRefTypes(r);
            if t & XPLM_TYPE_DOUBLE != 0 {
                XPLMSetDatad(r, value)
            } else if t & XPLM_TYPE_FLOAT != 0 {
                XPLMSetDataf(r, value as f32)
            } else if t & XPLM_TYPE_INT != 0 {
                XPLMSetDatai(r, value as i32)
            } else if t & XPLM_TYPE_FLOAT_ARRAY != 0 {
                let mut v = value as f32;
                XPLMSetDatavf(r, &mut v, index as c_int, 1)
            } else if t & XPLM_TYPE_INT_ARRAY != 0 {
                let mut v = value as i32;
                XPLMSetDatavi(r, &mut v, index as c_int, 1)
            }
        }
    }

    /// Folder of the user's aircraft (.acf), with a trailing separator removed.
    pub fn user_aircraft_dir() -> Option<std::path::PathBuf> {
        let mut file = [0 as c_char; 512];
        let mut path = [0 as c_char; 1024];
        // SAFETY: buffers are larger than X-Plane's documented 256/512 limits.
        unsafe { XPLMGetNthAircraftModel(XPLM_USER_AIRCRAFT, file.as_mut_ptr(), path.as_mut_ptr()) };
        // SAFETY: X-Plane NUL-terminates the path.
        let p = unsafe { std::ffi::CStr::from_ptr(path.as_ptr()) }.to_string_lossy().into_owned();
        std::path::Path::new(&p).parent().map(|d| d.to_path_buf())
    }
}
