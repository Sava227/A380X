//! `flytest`: FlyByWire's flight controls closed outside X-Plane, before they fly the aircraft in it.
//!
//!   a380x-wasm-tool flytest <package> [--flt runway.FLT] [--frames N]
//!
//! An A380 airborne at 250 kt / 10,000 ft, four engines running (N1 85 %), gear and flaps up; the cockpit
//! state from the package's flight file ([LocalVars.0] of runway.FLT, as MSFS applies at spawn), A32NX_IS_READY
//! and A32NX_START_STATE set as the JS instruments would. The pilot's stick goes in as the MSFS axis events
//! (sign reversed: -16384 = full aft / right / right pedal) and the surface positions the systems module writes
//! (AILERON / ELEVATOR / RUDDER POSITION) come back. Checks: right stick -> AILERON POSITION > 0 (right roll),
//! aft stick -> ELEVATOR POSITION > 0 (trailing edge up), right pedal -> RUDDER POSITION > 0, neutral -> ~0.

use std::collections::{BTreeMap, HashMap};
use std::path::PathBuf;
use std::sync::{Arc, Mutex};

use msfs_host::{NamedVars, SimBackend, World, units};

use crate::arg;
use crate::probe::{find_panel, load_all_with};

type Res<T> = Result<T, Box<dyn std::error::Error>>;

#[derive(Default)]
struct FlyState {
    base: HashMap<String, f64>,
    written: HashMap<(String, u32), f64>,
    time: f64,
    dt: f64,
}

#[derive(Clone)]
struct FlySim(Arc<Mutex<FlyState>>);

impl SimBackend for FlySim {
    fn get(&mut self, simvar: &str, unit: &str, index: u32) -> f64 {
        let s = self.0.lock().unwrap();
        if let Some(v) = s.written.get(&(simvar.to_string(), index)) {
            return units::from_base(*v, unit);
        }
        let v = match simvar {
            "ANIMATION DELTA TIME" | "E:SIMULATION DELTA TIME" => s.dt,
            "E:SIMULATION TIME" => s.time,
            _ => *s.base.get(simvar).unwrap_or(&0.0),
        };
        units::from_base(v, unit)
    }
    fn set(&mut self, simvar: &str, unit: &str, index: u32, value: f64) {
        self.0.lock().unwrap().written.insert((simvar.to_string(), index), units::to_base(value, unit));
    }
    fn key_event(&mut self, _id: u32, _args: [u32; 5]) {}
    fn sim_time(&self) -> f64 {
        self.0.lock().unwrap().time
    }
    fn advance_clock(&mut self, dt: f64) {
        let mut s = self.0.lock().unwrap();
        s.time += dt;
        s.dt = dt;
    }
}

/// `[LocalVars.0]` of an MSFS flight file: NAME = value lines.
pub fn flt_local_vars(text: &str) -> Vec<(String, f64)> {
    let mut out = Vec::new();
    let mut inside = false;
    for line in text.lines() {
        let l = line.trim();
        if l.starts_with('[') {
            inside = l.eq_ignore_ascii_case("[LocalVars.0]");
            continue;
        }
        if inside {
            if let Some((k, v)) = l.split_once('=') {
                if let Ok(v) = v.trim().parse::<f64>() {
                    out.push((k.trim().to_string(), v));
                }
            }
        }
    }
    out
}

fn airborne() -> HashMap<String, f64> {
    let d = std::f64::consts::PI / 180.0;
    let kt = 1852.0 / 3600.0;
    let mut m: HashMap<String, f64> = [
        ("PLANE ALTITUDE", 3048.0),
        ("INDICATED ALTITUDE", 3048.0),
        ("PRESSURE ALTITUDE", 3048.0),
        ("PLANE ALT ABOVE GROUND", 3000.0),
        ("RADIO HEIGHT", 3000.0),
        ("AIRSPEED INDICATED", 250.0 * kt),
        ("AIRSPEED TRUE", 285.0 * kt),
        ("AIRSPEED MACH", 0.44),
        ("GROUND VELOCITY", 285.0 * kt),
        ("PLANE PITCH DEGREES", -2.5 * d), // MSFS: nose up is negative
        ("INCIDENCE ALPHA", 2.5 * d),
        ("PLANE BANK DEGREES", 0.0),
        ("PLANE HEADING DEGREES TRUE", 284.0 * d),
        ("PLANE HEADING DEGREES MAGNETIC", 271.0 * d),
        ("G FORCE", 1.0),
        ("SIM ON GROUND", 0.0),
        ("TOTAL WEIGHT", 400_000.0),
        ("AMBIENT PRESSURE", 69_682.0),
        ("AMBIENT TEMPERATURE", 268.3),
        ("AMBIENT DENSITY", 0.905),
        ("SEA LEVEL PRESSURE", 101_325.0),
        ("KOHLSMAN SETTING MB", 101_325.0),
        ("PLANE LATITUDE", 37.6 * d),
        ("PLANE LONGITUDE", -122.4 * d),
        ("CG PERCENT", 0.30),
        ("NUMBER OF ENGINES", 4.0),
        ("APU PCT RPM", 0.0),
    ]
    .iter()
    .map(|(k, v)| (k.to_string(), *v))
    .collect();
    for (k, v) in [
        ("TURB ENG N1", 0.85),
        ("TURB ENG N2", 0.95),
        ("TURB ENG CORRECTED N1", 0.85),
        ("TURB ENG CORRECTED N2", 0.95),
        ("GENERAL ENG COMBUSTION", 1.0),
        ("ENG COMBUSTION", 1.0),
        ("GENERAL ENG RPM", 9000.0),
        ("GENERAL ENG THROTTLE LEVER POSITION", 0.7),
        ("TURB ENG FUEL FLOW PPH", 12_000.0),
    ] {
        m.insert(k.to_string(), v);
    }
    m
}

pub fn run(args: &[String]) -> Res<()> {
    let package = PathBuf::from(args.first().filter(|a| !a.starts_with("--")).ok_or("flytest needs the package folder")?);
    let flt = arg(args, "--flt").unwrap_or_else(|| "runway.FLT".into());
    let frames: u32 = arg(args, "--frames").and_then(|v| v.parse().ok()).unwrap_or(1500);
    let panel = find_panel(&package)?;
    let flt_text = std::fs::read_to_string(panel.parent().unwrap().join(&flt)).map_err(|e| format!("{flt}: {e}"))?;
    let local = flt_local_vars(&flt_text);
    let work = std::env::temp_dir().join(format!("a380x-flytest-{}", std::process::id()));
    std::fs::create_dir_all(&work)?;
    let state = Arc::new(Mutex::new(FlyState { base: airborne(), ..Default::default() }));
    let (lvars, world) = (NamedVars::default(), World::default());
    let log = Arc::new(Mutex::new(Vec::new()));
    let only: Vec<String> = ["systems", "fbw", "Gauge_Fadec", "Gauge_Extra_Backend"].iter().map(|s| s.to_string()).collect();
    let st = state.clone();
    let mut loaded = load_all_with(&package, &work, &std::env::temp_dir().join("a380x-flytest-cache"), Some(&only), &lvars, &world, log.clone(), &move || {
        Box::new(FlySim(st.clone()))
    })?;
    for (k, v) in &local {
        lvars.set_by_name(k, *v);
    }
    lvars.set_by_name("A32NX_IS_READY", 1.0);
    lvars.set_by_name("A32NX_START_STATE", 4.0);
    println!("{} L:vars from {flt}; modules: {}", local.len(), loaded.iter().map(|l| l.file.as_str()).collect::<Vec<_>>().join(", "));

    // (frame from, frame to, elevator, aileron, rudder) in X-Plane yoke ratios (+ = aft / right / right pedal)
    let phases: [(u32, u32, f64, f64, f64, &str); 5] = [
        (0, 900, 0.0, 0.0, 0.0, "neutral (systems come alive)"),
        (900, 1050, 0.0, 0.5, 0.0, "half right stick"),
        (1050, 1200, 0.0, 0.0, 0.0, "neutral"),
        (1200, 1350, 0.5, 0.0, 0.0, "half aft stick"),
        (1350, 1500, 0.0, 0.0, 0.5, "half right pedal"),
    ];
    let surfaces = ["AILERON POSITION", "ELEVATOR POSITION", "RUDDER POSITION"];
    let mut at_end: BTreeMap<&str, [f64; 3]> = BTreeMap::new();
    let mut trims: BTreeMap<&str, f64> = BTreeMap::new();
    for frame in 0..frames {
        let (_, _, p, r, y, label) = *phases.iter().find(|ph| frame >= ph.0 && frame < ph.1).unwrap_or(&phases[0]);
        for (event, v) in [("AXIS_ELEVATOR_SET", p), ("AXIS_AILERONS_SET", r), ("AXIS_RUDDER_SET", y)] {
            world.post_event(event, [(-v * 16384.0).round() as i32 as u32, 0, 0, 0, 0], false);
        }
        for l in loaded.iter_mut() {
            let _ = l.module.update(1.0 / 30.0);
        }
        if phases.iter().any(|ph| frame + 1 == ph.1) {
            let s = state.lock().unwrap();
            let v: Vec<f64> = surfaces.iter().map(|n| *s.written.get(&(n.to_string(), 0)).unwrap_or(&f64::NAN)).collect();
            let trim = s.written.get(&("ELEVATOR TRIM POSITION".to_string(), 0)).map_or(f64::NAN, |r| r.to_degrees());
            println!("  frame {:4} {:<30} aileron {:+.3}  elevator {:+.3}  rudder {:+.3}  THS {:+.3} deg", frame + 1, label, v[0], v[1], v[2], trim);
            at_end.insert(label, [v[0], v[1], v[2]]);
            trims.insert(label, trim);
        }
    }
    let laws: Vec<String> = lvars
        .snapshot()
        .into_iter()
        .filter(|(n, _)| {
            n.contains("LAW") || (n.contains("HYD") && n.contains("PRESS") && !n.contains("SWITCH")) || n.contains("SIDESTICK_POSITION") || n == "A32NX_IS_READY"
                || (n.starts_with("A32NX_PRIM_") && n.contains("HEALTHY")) || (n.starts_with("A32NX_ELEC_DC_ESS_BUS") && n.contains("POWERED"))
        })
        .map(|(n, v)| format!("{n}={v:.2}"))
        .collect();
    println!("state: {}", laws.join(" "));
    for l in loaded.iter_mut() {
        let dead: Vec<_> = l.gauges.iter().filter(|(_, h)| !l.module.gauge_alive(*h)).map(|g| g.0.clone()).collect();
        if !dead.is_empty() {
            println!("  {} stopped: {dead:?}", l.file);
        }
        l.module.kill_all();
    }
    let _ = std::fs::remove_dir_all(&work);
    // The aircraft here does not respond (no flight model), so FBW's rate / load-factor laws hold their last order
    // with the stick neutral: each input is judged by the change it makes.
    let get = |k: &str| at_end.get(k).copied().unwrap_or([f64::NAN; 3]);
    let (start, right, neutral, aft, pedal) = (get("neutral (systems come alive)"), get("half right stick"), get("neutral"), get("half aft stick"), get("half right pedal"));
    // Pitch trim sign (ELEVATOR TRIM POSITION as FlyByWire's THS writes it): under sustained aft stick the
    // normal law's auto-trim moves the THS nose-up, so the sign of that change is FlyByWire's nose-up sign.
    let (t0, t1) = (trims.get("neutral").copied().unwrap_or(f64::NAN), trims.get("half aft stick").copied().unwrap_or(f64::NAN));
    if (t1 - t0).abs() > 0.01 {
        println!("pitch trim: THS {t0:+.3} -> {t1:+.3} deg under aft stick: FlyByWire's ELEVATOR TRIM POSITION is {} for nose up", if t1 > t0 { "+" } else { "-" });
    } else {
        println!("pitch trim: THS did not move under aft stick ({t0:+.3} -> {t1:+.3} deg): sign not established");
    }
    let ok = start[0].abs() < 0.05 && start[2].abs() < 0.05 && right[0] - start[0] > 0.1 && aft[1] - neutral[1] > 0.1 && pedal[2] - aft[2] > 0.1;
    println!("{}", if ok { "FLYTEST PASSED: right stick -> right roll, aft stick -> nose up, right pedal -> nose right (MSFS conventions)" } else { "FLYTEST FAILED" });
    if !ok {
        return Err("flytest failed".into());
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    #[test]
    fn local_vars() {
        let v = super::flt_local_vars("[SimVars.0]\nA=1\n[LocalVars.0]\nA32NX_X = 2\nB=0.5\n[Gauges.0]\nC=3\n");
        assert_eq!(v, vec![("A32NX_X".to_string(), 2.0), ("B".to_string(), 0.5)]);
    }
}
