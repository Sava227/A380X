//! FlyByWire flies the A380X: the flight-control bridge between X-Plane and the WASM modules.
//!
//! Chain (as in MSFS): pilot stick -> fbw.wasm (PRIM/SEC laws) -> actuator orders (L:vars) -> systems.wasm
//! (hydraulic actuators) -> AILERON / ELEVATOR / RUDDER POSITION written to the sim.
//!
//! In:  X-Plane's yoke ratios (sim/joystick/yoke_*_ratio: joystick, mouse, keyboard; + = aft / right / right
//!      pedal) go to the modules every frame as the MSFS axis events, sign reversed (MSFS: -16384 = full aft,
//!      right roll, right pedal; checked in the A350 port and FlyByWire's SIDESTICK_POSITION_X/Y = -input).
//! Out: the positions systems.wasm writes, in MSFS's sense (+ = right roll, trailing edge up, nose right; from
//!      FlyByWire's own sums: the roll feedback adds right-minus-left elevator and spoiler terms; the elevator
//!      maps 30 deg TE-up to +1), become X-Plane's control positions through the artificial-stability channel,
//!      as the C law does: sim/operation/override/override_artstab with artstab = order - pilot input, so
//!      X-Plane's yoke + artstab = FlyByWire's order and the pilot's input path stays X-Plane's.
//!      The elevator is rescaled to the ACF's up / down travel (FlyByWire: +1 = 30 deg up, -0.667 = 20 deg down).
//! Only with "flight_controls" in config.json "owns", or after a380x/wasm/toggle_flight_controls.
//! Hand-over: the A380XAvionics C law is switched off with its own command (a380x/xp12/fbw/toggle) when
//! FlyByWire takes over and back on when it gives up (plugin stop, a380x/wasm/toggle_flight_controls). While
//! the autopilot's servos fly, the corrections are zero (the AP has its own path), like the C law.
//! Not here: pitch trim (X-Plane's trim and A380XTrim stay; FlyByWire's THS sign is not verified), spoilers,
//! steering, brakes, throttles (the C systems keep them).

use xplm_sys::util::{self, find_command, find_dataref, log};
use xplm_sys::*;

/// Last surface positions systems.wasm wrote this frame.
#[derive(Default)]
pub struct Surfaces {
    pub aileron: Option<f64>,
    pub elevator: Option<f64>,
    pub rudder: Option<f64>,
    pub trim_deg: Option<f64>,
    pub frames_written: u64,
}

impl Surfaces {
    /// Keep the value if `simvar` is one of the surfaces; true when it was.
    pub fn capture(&mut self, simvar: &str, unit: &str, value: f64) -> bool {
        if !value.is_finite() {
            return false;
        }
        let pos = || msfs_host::units::to_base(value, unit);
        match simvar {
            "AILERON POSITION" => self.aileron = Some(pos()),
            "ELEVATOR POSITION" => self.elevator = Some(pos()),
            "RUDDER POSITION" => self.rudder = Some(pos()),
            "ELEVATOR TRIM POSITION" => self.trim_deg = Some(msfs_host::units::to_base(value, unit).to_degrees()),
            _ => return false,
        }
        self.frames_written += 1;
        true
    }
}

const YOKE: [&str; 3] = ["sim/joystick/yoke_pitch_ratio", "sim/joystick/yoke_roll_ratio", "sim/joystick/yoke_heading_ratio"];
const ART: [&str; 3] = ["sim/joystick/artstab_pitch_ratio", "sim/joystick/artstab_roll_ratio", "sim/joystick/artstab_heading_ratio"];
const EVENTS: [&str; 3] = ["AXIS_ELEVATOR_SET", "AXIS_AILERONS_SET", "AXIS_RUDDER_SET"];

pub struct Bridge {
    pub wanted: bool,
    active: bool,
    yoke: [Option<XPLMDataRef>; 3],
    art: [Option<XPLMDataRef>; 3],
    override_art: Option<XPLMDataRef>,
    servos: Option<XPLMDataRef>,
    c_law_enabled: Option<XPLMDataRef>,
    c_law_toggle: Option<XPLMCommandRef>,
    elev_up: Option<XPLMDataRef>,
    elev_dn: Option<XPLMDataRef>,
    /// We switched the C law off (and switch it back on when giving up).
    turned_c_law_off: bool,
    own_override: bool,
    stale_frames: u32,
    pub frames_flown: u64,
}

impl Bridge {
    pub fn new(wanted: bool) -> Bridge {
        Bridge {
            wanted,
            active: false,
            yoke: YOKE.map(find_dataref),
            art: ART.map(find_dataref),
            override_art: find_dataref("sim/operation/override/override_artstab"),
            servos: find_dataref("sim/cockpit2/autopilot/servos_on"),
            c_law_enabled: find_dataref("a380x/xp12/fbw/enabled"),
            c_law_toggle: find_command("a380x/xp12/fbw/toggle"),
            elev_up: find_dataref("sim/aircraft/controls/acf_elev_up"),
            elev_dn: find_dataref("sim/aircraft/controls/acf_elev_dn"),
            turned_c_law_off: false,
            own_override: false,
            stale_frames: 0,
            frames_flown: 0,
        }
    }

    pub fn active(&self) -> bool {
        self.active
    }

    fn yoke(&self) -> [f64; 3] {
        self.yoke.map(|r| r.map_or(0.0, |r| util::read(r, 0)))
    }

    /// Before the modules run: the pilot's stick and pedals as the MSFS axis events.
    pub fn inputs(&mut self, world: &msfs_host::World) {
        // The C law can be loaded after us: find its switch late.
        if self.c_law_enabled.is_none() {
            self.c_law_enabled = find_dataref("a380x/xp12/fbw/enabled");
        }
        if self.c_law_toggle.is_none() {
            self.c_law_toggle = find_command("a380x/xp12/fbw/toggle");
        }
        let y = self.yoke();
        for (i, event) in EVENTS.iter().enumerate() {
            let v = (-y[i].clamp(-1.0, 1.0) * 16384.0).round() as i32;
            world.post_event(event, [v as u32, 0, 0, 0, 0], false);
        }
    }

    fn c_law_on(&self) -> bool {
        self.c_law_enabled.is_some_and(|r| util::read(r, 0) != 0.0)
    }

    fn set_c_law(&mut self, on: bool) {
        if self.c_law_on() != on {
            if let Some(c) = self.c_law_toggle {
                // SAFETY: command found by name; X-Plane runs its handlers synchronously.
                unsafe { XPLMCommandOnce(c) };
                log(&format!("flight controls: A380XAvionics flight law switched {}", if on { "back ON" } else { "OFF (FlyByWire flies)" }));
            }
        }
    }

    fn release(&mut self) {
        for r in self.art.iter().flatten() {
            util::write(*r, 0, 0.0);
        }
        if self.own_override {
            if let Some(r) = self.override_art {
                util::write(r, 0, 0.0);
            }
            self.own_override = false;
        }
    }

    /// After the modules ran: FlyByWire's surface positions to X-Plane (or hand back).
    /// `laws`: fbw.wasm runs. Its systems go on moving the surfaces to the last orders when it has stopped.
    pub fn outputs(&mut self, s: &mut Surfaces, laws: bool) {
        let fresh = s.aileron.is_some() || s.elevator.is_some() || s.rudder.is_some();
        self.stale_frames = if fresh { 0 } else { self.stale_frames + 1 };
        // FlyByWire flies while wanted and its systems keep writing the surfaces (they stop if the module traps).
        let fly = self.wanted && laws && self.stale_frames < 30 && self.art.iter().all(Option::is_some) && self.override_art.is_some();
        if fly && !self.active {
            self.set_c_law(false);
            self.turned_c_law_off = true;
            self.active = true;
            log("flight controls: FlyByWire's laws fly the aircraft (stick -> fbw.wasm -> systems.wasm -> surfaces)");
        } else if !fly && self.active {
            self.give_back(if !self.wanted { "switched off" } else if laws { "FlyByWire's surfaces stopped coming" } else { "fbw.wasm has stopped" });
        }
        if self.active && fresh {
            let pilot = self.yoke();
            let up = self.elev_up.map_or(30.0, |r| util::read(r, 0)).max(1.0);
            let dn = self.elev_dn.map_or(20.0, |r| util::read(r, 0)).max(1.0);
            let elev = s.elevator.unwrap_or(0.0);
            let pitch = if elev >= 0.0 { elev * 30.0 / up } else { elev * 30.0 / dn };
            let order = [pitch, s.aileron.unwrap_or(0.0), s.rudder.unwrap_or(0.0)].map(|v| v.clamp(-1.0, 1.0));
            let ap = self.servos.is_some_and(|r| util::read(r, 0) != 0.0);
            if let (Some(o), false) = (self.override_art, self.own_override) {
                util::write(o, 0, 1.0);
                self.own_override = true;
            }
            for i in 0..3 {
                if let Some(r) = self.art[i] {
                    util::write(r, 0, if ap { 0.0 } else { order[i] - pilot[i] });
                }
            }
            self.frames_flown += 1;
        }
        s.aileron = None;
        s.elevator = None;
        s.rudder = None;
    }

    pub fn give_back(&mut self, why: &str) {
        if !self.active {
            return;
        }
        self.release();
        if self.turned_c_law_off {
            self.set_c_law(true);
            self.turned_c_law_off = false;
        }
        self.active = false;
        log(&format!("flight controls: back to A380XAvionics' law ({why})"));
    }
}
