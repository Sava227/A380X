//! An A380-842 parked at San Francisco, engines off, external power available: the simulator the probe
//! runs FlyByWire's modules against. Values in base units (m, m/s, rad, kg, K, Pa, ratio 0..1).
//! Every A:var a module asks for is counted in the report; unknown ones read 0, as in a cold MSFS aircraft.

use std::collections::HashMap;

use msfs_host::{SimBackend, units};

pub struct ParkedSim {
    time: f64,
    dt: f64,
    base: HashMap<&'static str, f64>,
    /// A:vars a module wrote (SetDataOnSimObject, `(>A:...)`): read back like MSFS does.
    written: HashMap<(String, u32), f64>,
    pub events: Vec<(u32, [u32; 5])>,
    pub named_events: Vec<(String, u32)>,
}

impl ParkedSim {
    pub fn new() -> Self {
        let d = std::f64::consts::PI / 180.0;
        let base = HashMap::from([
            ("TOTAL WEIGHT", 400_000.0),
            ("EMPTY WEIGHT", 277_000.0),
            ("FUEL TOTAL QUANTITY WEIGHT", 60_000.0),
            ("CG PERCENT", 0.30),
            ("AMBIENT PRESSURE", 101_325.0),
            ("AMBIENT TEMPERATURE", 288.15),
            ("TOTAL AIR TEMPERATURE", 288.15),
            ("AMBIENT DENSITY", 1.225),
            ("KOHLSMAN SETTING HG", 101_325.0),
            ("KOHLSMAN SETTING MB", 101_325.0),
            ("SEA LEVEL PRESSURE", 101_325.0),
            ("PLANE ALTITUDE", 4.0),
            ("INDICATED ALTITUDE", 4.0),
            ("PRESSURE ALTITUDE", 4.0),
            ("PLANE LATITUDE", 37.6189 * d),
            ("PLANE LONGITUDE", -122.3750 * d),
            ("PLANE HEADING DEGREES TRUE", 284.0 * d),
            ("PLANE HEADING DEGREES MAGNETIC", 271.0 * d),
            ("GPS GROUND TRUE TRACK", 284.0 * d),
            ("MAGVAR", 13.0 * d),
            ("SIM ON GROUND", 1.0),
            ("GEAR HANDLE POSITION", 1.0),
            ("GEAR ANIMATION POSITION", 1.0),
            ("GEAR POSITION", 1.0),
            ("BRAKE PARKING POSITION", 1.0),
            ("BRAKE PARKING INDICATOR", 1.0),
            ("G FORCE", 1.0),
            ("EXTERNAL POWER AVAILABLE", 1.0),
            ("CAMERA STATE", 2.0),
            ("FUEL TANK LEFT MAIN QUANTITY", 5_000.0),
            ("FUEL TANK RIGHT MAIN QUANTITY", 5_000.0),
            ("LIGHT POTENTIOMETER", 1.0),
            ("NUMBER OF ENGINES", 4.0),
        ]);
        ParkedSim { time: 0.0, dt: 1.0 / 30.0, base, written: HashMap::new(), events: Vec::new(), named_events: Vec::new() }
    }
}

impl SimBackend for ParkedSim {
    fn get(&mut self, simvar: &str, unit: &str, index: u32) -> f64 {
        if let Some(v) = self.written.get(&(simvar.to_string(), index)) {
            return units::from_base(*v, unit);
        }
        let v = match simvar {
            "ANIMATION DELTA TIME" | "E:SIMULATION DELTA TIME" => self.dt,
            "E:SIMULATION TIME" => self.time,
            "E:ABSOLUTE TIME" => 63_963_000_000.0 + self.time,
            "E:SIMULATION RATE" => 1.0,
            "E:ZULU TIME" | "E:LOCAL TIME" => 36_000.0 + self.time,
            "E:TIME OF DAY" => 1.0,
            "E:ZULU DAY OF MONTH" => 1.0,
            "E:ZULU MONTH OF YEAR" => 12.0,
            "E:ZULU YEAR" => 2026.0,
            "E:ZULU DAY OF YEAR" => 335.0,
            _ => *self.base.get(simvar).unwrap_or(&0.0),
        };
        units::from_base(v, unit)
    }
    fn set(&mut self, simvar: &str, unit: &str, index: u32, value: f64) {
        self.written.insert((simvar.to_string(), index), units::to_base(value, unit));
    }
    fn key_event(&mut self, id: u32, args: [u32; 5]) {
        if self.events.len() < 10_000 {
            self.events.push((id, args));
        }
    }
    fn sim_event(&mut self, name: &str, data: u32) {
        if self.named_events.len() < 10_000 {
            self.named_events.push((name.to_string(), data));
        }
    }
    fn get_string(&mut self, simvar: &str, _index: u32) -> Option<String> {
        Some(match simvar {
            "TITLE" => "A380X".into(),
            "ATC ID" => "FBW380".into(),
            "ATC MODEL" => "A388".into(),
            "ATC TYPE" => "Airbus".into(),
            _ => String::new(),
        })
    }
    fn sim_time(&self) -> f64 {
        self.time
    }
    fn provides(&self, simvar: &str) -> bool {
        matches!(
            simvar,
            "E:SIMULATION RATE" | "E:ZULU TIME" | "E:LOCAL TIME" | "E:ABSOLUTE TIME" | "E:TIME OF DAY" | "E:ZULU DAY OF MONTH" | "E:ZULU MONTH OF YEAR" | "E:ZULU YEAR" | "E:ZULU DAY OF YEAR"
        )
    }
    fn advance_clock(&mut self, dt: f64) {
        self.time += dt;
        self.dt = dt;
    }
}
