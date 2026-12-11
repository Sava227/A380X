//! MSFS's fuel system (flight_model.cfg `[FUEL_SYSTEM]` Version 5), which X-Plane doesn't have, emulated on the
//! shared simulator store so FlyByWire's modules see it as in MSFS:
//!   tanks       FUELSYSTEM TANK QUANTITY / CAPACITY / LEVEL / WEIGHT :n   (n = Tank.n)
//!   valves      FUELSYSTEM VALVE SWITCH / OPEN :n                         (n = Valve.n; OpeningTime ramps OPEN)
//!   pumps       FUELSYSTEM PUMP SWITCH / ACTIVE / PRESSURE :n              (n = the pump's Index, else Pump.n)
//!   junctions   FUELSYSTEM JUNCTION SETTING :n
//!   lines       FUELSYSTEM LINE FUEL FLOW / PRESSURE :n                   (n = Line.n)
//!   triggers    FUELSYSTEM TRIGGER STATUS :n                              (Condition:Manual; EffectTrue / EffectFalse)
//!   engines     FUELSYSTEM ENGINE PRESSURE :n
//! Events: FUELSYSTEM_VALVE_OPEN / CLOSE / TOGGLE, FUELSYSTEM_PUMP_ON / OFF / TOGGLE / SET, FUELSYSTEM_JUNCTION_SET,
//! FUELSYSTEM_TRIGGER_ON / OFF / TOGGLE (data0 = index, data1 = value).
//!
//! Flow: every running pump (switched on, its TankFuelRequired not empty) pushes fuel down its lines, through
//! junctions and open valves, into the tanks it reaches that have room, at a rate set by its pressure; line flows
//! are what went through. The engines take their fuel from the small "Extra" collector tanks (FlyByWire's FADEC
//! burns from those, writing FUELSYSTEM TANK QUANTITY 12..15) and the feed pumps keep them full. The APU burns
//! `FuelBurnRate` (lb/h) from its collector while it runs.
//! Initial state: the flight file's [FuelSystem.0] (valves, pumps, tank levels, junctions).

use std::collections::{HashMap, VecDeque};

use crate::SimStore;

const GAL: f64 = 0.003_785_411_784; // m³
const PSI: f64 = 6894.757; // Pa
/// Pump delivery per psi of pump pressure: 36.8 psi (A380 transfer pump) moves about 0.9 gal/s (~10 t/h).
const RATE_PER_PSI: f64 = 0.025 * GAL; // m³/s per psi
const DENSITY: f64 = 6.7 * 0.453_592_37 / GAL; // kg/m³ (MSFS jet fuel, 6.7 lb/gal)

#[derive(Debug, Clone, Copy, PartialEq)]
enum Kind {
    Tank(usize),
    Valve(usize),
    Pump(usize),
    Junction(usize),
    Engine,
    Apu,
}

#[derive(Debug)]
pub struct Tank {
    pub n: u32,
    pub name: String,
    pub capacity: f64, // m³
    pub unusable: f64,
}

#[derive(Debug)]
struct Valve {
    n: u32,
    name: String,
    opening_time: f64,
    switch: bool,
    open: f64,
}

#[derive(Debug)]
struct Pump {
    n: u32,
    index: u32,
    name: String,
    pressure: f64, // psi
    tank: Option<usize>,
    switch: u8,
    active: bool,
}

#[derive(Debug)]
struct Junction {
    n: u32,
    setting: u32,
}

#[derive(Debug)]
struct Line {
    n: u32,
    dest: String,
    flow: f64, // m³ this step
    pressure: f64,
}

#[derive(Debug)]
enum Action {
    Valve(String, bool),
    Pump(String, bool),
    Junction(String, u32),
}

#[derive(Debug)]
struct Trigger {
    n: u32,
    on_true: Vec<Action>,
    on_false: Vec<Action>,
    status: bool,
}

pub struct FuelSystem {
    pub tanks: Vec<Tank>,
    valves: Vec<Valve>,
    pumps: Vec<Pump>,
    junctions: Vec<Junction>,
    lines: Vec<Line>,
    triggers: Vec<Trigger>,
    nodes: HashMap<String, Kind>,
    /// node name -> outgoing line indices
    out: HashMap<String, Vec<usize>>,
    engines: Vec<(u32, String)>,
    apu_burn: f64, // m³/s while running
    store: SimStore,
    pub transferred: f64, // m³ moved by pumps since start
}

/// `Key:value#Key:value` fields of one cfg entry.
fn fields(v: &str) -> HashMap<String, String> {
    v.split('#')
        .filter_map(|f| f.split_once(':'))
        .map(|(k, v)| (k.trim().to_ascii_lowercase(), v.trim().to_string()))
        .collect()
}

fn list(v: Option<&String>) -> Vec<String> {
    v.map(|s| s.split(',').map(|x| x.trim().to_string()).filter(|x| !x.is_empty()).collect()).unwrap_or_default()
}

fn num(v: Option<&String>) -> Option<f64> {
    v.and_then(|s| s.trim().parse::<f64>().ok())
}

fn actions(v: Option<&String>) -> Vec<Action> {
    let mut out = Vec::new();
    for a in list(v) {
        let mut p = a.splitn(3, '.');
        let (verb, name, arg) = (p.next().unwrap_or(""), p.next().unwrap_or("").to_string(), p.next());
        match verb.to_ascii_lowercase().as_str() {
            "openvalve" => out.push(Action::Valve(name, true)),
            "closevalve" => out.push(Action::Valve(name, false)),
            "startpump" => out.push(Action::Pump(name, true)),
            "stoppump" => out.push(Action::Pump(name, false)),
            "setjunction" => out.push(Action::Junction(name, arg.and_then(|a| a.parse().ok()).unwrap_or(1))),
            _ => {}
        }
    }
    out
}

impl FuelSystem {
    /// Parse the `[FUEL_SYSTEM]` section of a flight_model.cfg. None when there is none.
    pub fn parse(cfg: &str, store: SimStore) -> Option<FuelSystem> {
        let mut inside = false;
        let mut entries: Vec<(String, u32, HashMap<String, String>)> = Vec::new();
        for raw in cfg.lines() {
            let line = raw.split(';').next().unwrap_or("").trim();
            if line.starts_with('[') {
                inside = line.eq_ignore_ascii_case("[FUEL_SYSTEM]");
                continue;
            }
            if !inside {
                continue;
            }
            let Some((k, v)) = line.split_once('=') else { continue };
            let Some((kind, n)) = k.trim().split_once('.') else { continue };
            let Ok(n) = n.trim().parse::<u32>() else { continue };
            entries.push((kind.trim().to_ascii_lowercase(), n, fields(v)));
        }
        if entries.is_empty() {
            return None;
        }
        let mut fs = FuelSystem {
            tanks: Vec::new(),
            valves: Vec::new(),
            pumps: Vec::new(),
            junctions: Vec::new(),
            lines: Vec::new(),
            triggers: Vec::new(),
            nodes: HashMap::new(),
            out: HashMap::new(),
            engines: Vec::new(),
            apu_burn: 0.0,
            store,
            transferred: 0.0,
        };
        let name_of = |f: &HashMap<String, String>| f.get("name").cloned().unwrap_or_default();
        for (kind, n, f) in &entries {
            let name = name_of(f);
            match kind.as_str() {
                "tank" => {
                    fs.nodes.insert(name.clone(), Kind::Tank(fs.tanks.len()));
                    fs.tanks.push(Tank {
                        n: *n,
                        name,
                        capacity: num(f.get("capacity")).unwrap_or(0.0) * GAL,
                        unusable: num(f.get("unusablecapacity")).unwrap_or(0.0) * GAL,
                    });
                }
                "valve" => {
                    fs.nodes.insert(name.clone(), Kind::Valve(fs.valves.len()));
                    fs.valves.push(Valve { n: *n, name, opening_time: num(f.get("openingtime")).unwrap_or(0.0), switch: false, open: 0.0 });
                }
                "pump" => {
                    fs.nodes.insert(name.clone(), Kind::Pump(fs.pumps.len()));
                    fs.pumps.push(Pump {
                        n: *n,
                        index: num(f.get("index")).map_or(*n, |v| v as u32),
                        name,
                        pressure: num(f.get("pressure")).unwrap_or(30.0),
                        tank: None,
                        switch: 0,
                        active: false,
                    });
                }
                "junction" => {
                    fs.nodes.insert(name.clone(), Kind::Junction(fs.junctions.len()));
                    fs.junctions.push(Junction { n: *n, setting: 1 });
                }
                "engine" => {
                    fs.nodes.insert(name.clone(), Kind::Engine);
                    fs.engines.push((num(f.get("index")).map_or(*n, |v| v as u32), name));
                }
                "apu" => {
                    fs.nodes.insert(name.clone(), Kind::Apu);
                    fs.apu_burn = num(f.get("fuelburnrate")).unwrap_or(0.0) * 0.453_592_37 / 3600.0 / DENSITY;
                }
                _ => {}
            }
        }
        for (kind, n, f) in &entries {
            match kind.as_str() {
                "line" => {
                    let src = f.get("source").cloned().unwrap_or_default();
                    let dest = f.get("destination").cloned().unwrap_or_default();
                    fs.out.entry(src).or_default().push(fs.lines.len());
                    fs.lines.push(Line { n: *n, dest, flow: 0.0, pressure: 0.0 });
                }
                "trigger" => fs.triggers.push(Trigger { n: *n, on_true: actions(f.get("effecttrue")), on_false: actions(f.get("effectfalse")), status: false }),
                "pump" => {
                    let tank = f.get("tankfuelrequired").and_then(|t| match fs.nodes.get(t) {
                        Some(Kind::Tank(i)) => Some(*i),
                        _ => None,
                    });
                    if let Some(Kind::Pump(i)) = fs.nodes.get(&name_of(f)) {
                        let i = *i;
                        fs.pumps[i].tank = tank;
                    }
                }
                _ => {}
            }
        }
        // Tanks start full unless the flight file says otherwise (MSFS's default load).
        for t in &fs.tanks {
            if fs.store.get("FUELSYSTEM TANK QUANTITY", t.n).is_none() {
                fs.store.set("FUELSYSTEM TANK QUANTITY", t.n, t.capacity);
            }
        }
        fs.publish();
        Some(fs)
    }

    /// The flight file's [FuelSystem.0]: Valve.n / Pump.n = True|False, Tank.n = level 0..1, Junction.n = setting.
    pub fn apply_flt(&mut self, flt: &str) -> usize {
        let mut inside = false;
        let mut count = 0;
        for raw in flt.lines() {
            let l = raw.trim();
            if l.starts_with('[') {
                inside = l.eq_ignore_ascii_case("[FuelSystem.0]");
                continue;
            }
            if !inside {
                continue;
            }
            let Some((k, v)) = l.split_once('=') else { continue };
            let Some((kind, n)) = k.trim().split_once('.') else { continue };
            let Ok(n) = n.trim().parse::<u32>() else { continue };
            let v = v.trim();
            let on = v.eq_ignore_ascii_case("true") || v == "1";
            match kind.trim().to_ascii_lowercase().as_str() {
                "valve" => {
                    if let Some(x) = self.valves.iter_mut().find(|x| x.n == n) {
                        x.switch = on;
                        x.open = if on { 1.0 } else { 0.0 };
                        count += 1;
                    }
                }
                "pump" => {
                    if let Some(x) = self.pumps.iter_mut().find(|x| x.n == n) {
                        x.switch = on as u8;
                        count += 1;
                    }
                }
                "tank" => {
                    if let (Some(t), Ok(level)) = (self.tanks.iter().find(|t| t.n == n), v.parse::<f64>()) {
                        self.store.set("FUELSYSTEM TANK QUANTITY", t.n, level.clamp(0.0, 1.0) * t.capacity);
                        count += 1;
                    }
                }
                "junction" => {
                    if let (Some(j), Ok(s)) = (self.junctions.iter_mut().find(|j| j.n == n), v.parse::<f64>()) {
                        j.setting = s as u32;
                        count += 1;
                    }
                }
                _ => {}
            }
        }
        self.publish();
        count
    }

    pub fn summary(&self) -> String {
        format!(
            "{} tanks, {} lines, {} junctions, {} valves, {} pumps, {} triggers, {} engines",
            self.tanks.len(),
            self.lines.len(),
            self.junctions.len(),
            self.valves.len(),
            self.pumps.len(),
            self.triggers.len(),
            self.engines.len()
        )
    }

    fn qty(&self, t: usize) -> f64 {
        self.store.get("FUELSYSTEM TANK QUANTITY", self.tanks[t].n).unwrap_or(0.0).max(0.0)
    }

    fn set_qty(&self, t: usize, v: f64) {
        self.store.set("FUELSYSTEM TANK QUANTITY", self.tanks[t].n, v.clamp(0.0, self.tanks[t].capacity.max(0.0)));
    }

    pub fn tank_qty(&self, n: u32) -> f64 {
        self.store.get("FUELSYSTEM TANK QUANTITY", n).unwrap_or(0.0)
    }

    fn valve_by_name(&mut self, name: &str) -> Option<&mut Valve> {
        match self.nodes.get(name) {
            Some(Kind::Valve(i)) => Some(&mut self.valves[*i]),
            _ => None,
        }
    }

    fn pump_by_name(&mut self, name: &str) -> Option<&mut Pump> {
        match self.nodes.get(name) {
            Some(Kind::Pump(i)) => Some(&mut self.pumps[*i]),
            _ => None,
        }
    }

    fn run(&mut self, acts: &[(bool, String, u8, u32)]) {
        for (is_valve, name, on, junction) in acts {
            if *junction != u32::MAX {
                if let Some(Kind::Junction(i)) = self.nodes.get(name).copied() {
                    self.junctions[i].setting = *junction;
                }
            } else if *is_valve {
                if let Some(v) = self.valve_by_name(name) {
                    v.switch = *on != 0;
                }
            } else if let Some(p) = self.pump_by_name(name) {
                p.switch = *on;
            }
        }
    }

    fn set_trigger(&mut self, n: u32, on: bool) {
        let Some(t) = self.triggers.iter_mut().find(|t| t.n == n) else { return };
        t.status = on;
        let acts: Vec<(bool, String, u8, u32)> = (if on { &t.on_true } else { &t.on_false })
            .iter()
            .map(|a| match a {
                Action::Valve(n, o) => (true, n.clone(), *o as u8, u32::MAX),
                Action::Pump(n, o) => (false, n.clone(), *o as u8, u32::MAX),
                Action::Junction(n, s) => (false, n.clone(), 0, *s),
            })
            .collect();
        self.run(&acts);
    }

    /// A FUELSYSTEM_* event; false when it isn't one.
    pub fn event(&mut self, name: &str, data: [u32; 5]) -> bool {
        let n = data[0];
        let up = name.to_ascii_uppercase();
        let Some(rest) = up.strip_prefix("FUELSYSTEM_") else { return false };
        match rest {
            "VALVE_OPEN" | "VALVE_CLOSE" | "VALVE_TOGGLE" | "VALVE_SET" => {
                if let Some(v) = self.valves.iter_mut().find(|v| v.n == n) {
                    v.switch = match rest {
                        "VALVE_OPEN" => true,
                        "VALVE_CLOSE" => false,
                        "VALVE_SET" => data[1] != 0,
                        _ => !v.switch,
                    };
                }
            }
            "PUMP_ON" | "PUMP_OFF" | "PUMP_TOGGLE" | "PUMP_SET" | "PUMP_AUTO" => {
                if let Some(p) = self.pumps.iter_mut().find(|p| p.index == n) {
                    p.switch = match rest {
                        "PUMP_ON" => 1,
                        "PUMP_OFF" => 0,
                        "PUMP_AUTO" => 2,
                        "PUMP_SET" => data[1].min(2) as u8,
                        _ => (p.switch == 0) as u8,
                    };
                }
            }
            "JUNCTION_SET" => {
                if let Some(j) = self.junctions.iter_mut().find(|j| j.n == n) {
                    j.setting = data[1];
                }
            }
            "TRIGGER_ON" => self.set_trigger(n, true),
            "TRIGGER_OFF" => self.set_trigger(n, false),
            "TRIGGER_TOGGLE" => {
                let on = !self.triggers.iter().find(|t| t.n == n).is_some_and(|t| t.status);
                self.set_trigger(n, on);
            }
            _ => return false,
        }
        self.publish();
        true
    }

    /// Tanks a pump's fuel reaches (index, lines on the way), through junctions and open valves.
    fn reach(&self, pump: usize) -> Vec<(usize, Vec<usize>, f64)> {
        let start = self.pumps[pump].name.clone();
        let source = self.pumps[pump].tank;
        let mut out = Vec::new();
        let mut seen: HashMap<String, ()> = HashMap::new();
        let mut q: VecDeque<(String, Vec<usize>, f64)> = VecDeque::new();
        q.push_back((start.clone(), Vec::new(), 1.0));
        seen.insert(start, ());
        while let Some((node, path, open)) = q.pop_front() {
            for &li in self.out.get(&node).map(|v| v.as_slice()).unwrap_or(&[]) {
                let dest = self.lines[li].dest.clone();
                if seen.contains_key(&dest) {
                    continue;
                }
                let mut p = path.clone();
                p.push(li);
                match self.nodes.get(&dest) {
                    Some(Kind::Tank(t)) => {
                        if Some(*t) != source {
                            out.push((*t, p, open));
                        }
                        seen.insert(dest, ());
                    }
                    Some(Kind::Valve(v)) => {
                        let o = self.valves[*v].open;
                        if o > 0.01 {
                            seen.insert(dest.clone(), ());
                            q.push_back((dest, p, open.min(o)));
                        }
                    }
                    Some(Kind::Junction(_)) => {
                        seen.insert(dest.clone(), ());
                        q.push_back((dest, p, open));
                    }
                    // A pump in the way passes fuel only while it runs (e.g. the APU feed pump off Junction 4).
                    Some(Kind::Pump(i)) if self.pumps[*i].active => {
                        seen.insert(dest.clone(), ());
                        q.push_back((dest, p, open));
                    }
                    _ => {}
                }
            }
        }
        out
    }

    /// One frame: valves move, pumps run, fuel flows; the APU burns while `apu_running`.
    pub fn step(&mut self, dt: f64, apu_running: bool) {
        if dt <= 0.0 {
            return;
        }
        for v in &mut self.valves {
            let target = if v.switch { 1.0 } else { 0.0 };
            let rate = if v.opening_time > 0.0 { dt / v.opening_time } else { 1.0 };
            v.open = if v.open < target { (v.open + rate).min(target) } else { (v.open - rate).max(target) };
        }
        for l in &mut self.lines {
            l.flow = 0.0;
            l.pressure = 0.0;
        }
        for i in 0..self.pumps.len() {
            let has_fuel = self.pumps[i].tank.is_none_or(|t| self.qty(t) > self.tanks[t].unusable + 1e-6);
            self.pumps[i].active = self.pumps[i].switch != 0 && has_fuel;
        }
        // Collector tanks (engines, APU) first: small capacity.
        let mut order: Vec<usize> = (0..self.pumps.len()).filter(|&i| self.pumps[i].active).collect();
        order.sort_by_key(|&i| std::cmp::Reverse((self.pumps[i].pressure * 100.0) as i64));
        for p in order {
            let reach = self.reach(p);
            let pressure = self.pumps[p].pressure;
            for (_, path, open) in &reach {
                for &li in path {
                    self.lines[li].pressure = self.lines[li].pressure.max(pressure * open);
                }
            }
            let mut budget = RATE_PER_PSI * pressure * dt;
            if let Some(src) = self.pumps[p].tank {
                budget = budget.min((self.qty(src) - self.tanks[src].unusable).max(0.0));
            }
            // Fill the reachable tanks with room, smallest first (collectors), sharing the rest.
            let mut sinks: Vec<(usize, Vec<usize>, f64)> = reach.into_iter().filter(|(t, _, _)| self.tanks[*t].capacity - self.qty(*t) > 1e-9).collect();
            sinks.sort_by(|a, b| self.tanks[a.0].capacity.total_cmp(&self.tanks[b.0].capacity));
            let mut moved = 0.0;
            let count = sinks.len();
            for (k, (t, path, open)) in sinks.into_iter().enumerate() {
                let share = (budget - moved) / (count - k) as f64 * open;
                let room = self.tanks[t].capacity - self.qty(t);
                let v = share.min(room).max(0.0);
                if v <= 0.0 {
                    continue;
                }
                self.set_qty(t, self.qty(t) + v);
                for li in path {
                    self.lines[li].flow += v;
                }
                moved += v;
            }
            if let Some(src) = self.pumps[p].tank {
                self.set_qty(src, self.qty(src) - moved);
            }
            self.transferred += moved;
        }
        if apu_running && self.apu_burn > 0.0 {
            if let Some(Kind::Tank(t)) = self.out.iter().find_map(|(src, lines)| {
                lines.iter().any(|&li| matches!(self.nodes.get(&self.lines[li].dest), Some(Kind::Apu))).then(|| self.nodes.get(src).copied()).flatten()
            }) {
                let burn = (self.apu_burn * dt).min(self.qty(t));
                self.set_qty(t, self.qty(t) - burn);
                // The line into the collector shows the APU's flow (FlyByWire reads LINE FUEL FLOW:141).
                let name = self.tanks[t].name.clone();
                for l in self.lines.iter_mut().filter(|l| l.dest == name) {
                    l.flow = l.flow.max(burn);
                }
            }
        }
        for l in &mut self.lines {
            l.flow /= dt;
        }
        self.publish();
    }

    /// Everything to the store (simvar names as MSFS).
    fn publish(&self) {
        let s = &self.store;
        for (i, t) in self.tanks.iter().enumerate() {
            let q = self.qty(i);
            s.set("FUELSYSTEM TANK CAPACITY", t.n, t.capacity);
            s.set("FUELSYSTEM TANK LEVEL", t.n, if t.capacity > 0.0 { q / t.capacity } else { 0.0 });
            s.set("FUELSYSTEM TANK WEIGHT", t.n, q * DENSITY);
            s.set("FUELSYSTEM TANK TOTAL QUANTITY", t.n, q);
        }
        for v in &self.valves {
            s.set("FUELSYSTEM VALVE SWITCH", v.n, v.switch as u8 as f64);
            s.set("FUELSYSTEM VALVE OPEN", v.n, v.open);
        }
        for p in &self.pumps {
            s.set("FUELSYSTEM PUMP SWITCH", p.index, p.switch as f64);
            s.set("FUELSYSTEM PUMP ACTIVE", p.index, p.active as u8 as f64);
            s.set("FUELSYSTEM PUMP PRESSURE", p.index, if p.active { p.pressure * PSI } else { 0.0 });
        }
        for j in &self.junctions {
            s.set("FUELSYSTEM JUNCTION SETTING", j.n, j.setting as f64);
        }
        for l in &self.lines {
            s.set("FUELSYSTEM LINE FUEL FLOW", l.n, l.flow);
            s.set("FUELSYSTEM LINE FUEL PRESSURE", l.n, l.pressure * PSI);
        }
        for t in &self.triggers {
            s.set("FUELSYSTEM TRIGGER STATUS", t.n, t.status as u8 as f64);
        }
        for (i, name) in &self.engines {
            // An engine's pressure: the most a line into its collector carries.
            let collector: Option<String> = self.out.iter().find_map(|(src, lines)| lines.iter().any(|&li| &self.lines[li].dest == name).then(|| src.clone()));
            let p = collector.map_or(0.0, |c| self.lines.iter().filter(|l| l.dest == c).map(|l| l.pressure).fold(0.0, f64::max));
            s.set("FUELSYSTEM ENGINE PRESSURE", *i, p * PSI);
        }
        let total: f64 = (0..self.tanks.len()).map(|i| self.qty(i)).sum();
        s.set("FUEL TOTAL QUANTITY", 0, total);
    }

    /// Total in tanks `ns` (m³).
    pub fn sum(&self, ns: &[u32]) -> f64 {
        ns.iter().map(|&n| self.tank_qty(n)).sum()
    }

    /// Move up to `v` m³ from tank `from` to tank `to` (by Tank.n); returns what moved.
    pub fn transfer(&mut self, from: u32, to: u32, v: f64) -> f64 {
        let (Some(a), Some(b)) = (self.tanks.iter().position(|t| t.n == from), self.tanks.iter().position(|t| t.n == to)) else { return 0.0 };
        let v = v.min(self.qty(a) - self.tanks[a].unusable).min(self.tanks[b].capacity - self.qty(b)).max(0.0);
        self.set_qty(a, self.qty(a) - v);
        self.set_qty(b, self.qty(b) + v);
        self.transferred += v;
        v
    }

    pub fn capacity(&self, n: u32) -> f64 {
        self.tanks.iter().find(|t| t.n == n).map_or(0.0, |t| t.capacity)
    }

    pub fn pump_switched(&self, tank_n: u32) -> bool {
        self.pumps.iter().any(|p| p.switch != 0 && p.tank.is_some_and(|t| self.tanks[t].n == tank_n))
    }
}

/// FlyByWire's fuel quantity management (FQMS) runs in its JavaScript, which X-Plane doesn't run: a stand-in that
/// keeps the A380's four feed tanks topped up, by tank name, while the source tank's transfer pumps are switched
/// on. Order (A380 FCOM, simplified): inner, mid, trim, outer. Rate per feed tank ~1 gal/s.
pub fn fqms_stand_in(fs: &mut FuelSystem, dt: f64) -> f64 {
    let by_name = |fs: &FuelSystem, name: &str| fs.tanks.iter().find(|t| t.name.eq_ignore_ascii_case(name)).map(|t| t.n);
    let feeds = [("Feed1", "Left"), ("Feed2", "Left"), ("Feed3", "Right"), ("Feed4", "Right")];
    let mut moved = 0.0;
    for (feed, side) in feeds {
        let Some(f) = by_name(fs, feed) else { continue };
        let cap = fs.capacity(f);
        if cap <= 0.0 || fs.tank_qty(f) > 0.85 * cap {
            continue;
        }
        let want = (0.95 * cap - fs.tank_qty(f)).min(1.0 * GAL * dt);
        for src in [format!("{side}Inner"), format!("{side}Mid"), "Trim".to_string(), format!("{side}Outer")] {
            let Some(s) = by_name(fs, &src) else { continue };
            if fs.tank_qty(s) <= 1e-6 || !fs.pump_switched(s) {
                continue;
            }
            moved += fs.transfer(s, f, want);
            break;
        }
    }
    moved
}

#[cfg(test)]
mod tests {
    use super::*;

    const CFG: &str = "[FUEL_SYSTEM]\nVersion = 5\nEngine.1 = Name:Eng1#Index:1\nTank.1 = Name:Main#Capacity:100\n\
Tank.2 = Name:Extra1#Capacity:1#OutputOnlyLines:Extra1ToEng1\nTank.3 = Name:Aux#Capacity:50\n\
Line.1 = Name:MainToPump#Source:Main#Destination:Pump1\nLine.2 = Name:PumpToValve#Source:Pump1#Destination:LP1\n\
Line.3 = Name:ValveToExtra#Source:LP1#Destination:Extra1\nLine.4 = Name:Extra1ToEng1#Source:Extra1#Destination:Eng1\n\
Line.5 = Name:AuxToPump#Source:Aux#Destination:Pump2\nLine.6 = Name:Pump2ToMain#Source:Pump2#Destination:XferValve\n\
Line.7 = Name:XferToMain#Source:XferValve#Destination:Main\n\
Valve.1 = Name:LP1#OpeningTime:2\nValve.2 = Name:XferValve\n\
Pump.1 = Name:Pump1#Pressure:30#TankFuelRequired:Main#Index:1\nPump.2 = Name:Pump2#Pressure:36.8#TankFuelRequired:Aux#Index:7\n\
Trigger.1 = Name:Xfer#Condition:Manual#EffectTrue:OpenValve.XferValve,StartPump.Pump2#EffectFalse:CloseValve.XferValve,StopPump.Pump2\n";

    #[test]
    fn feeds_the_collector_and_transfers_by_trigger() {
        let store = SimStore::default();
        let mut fs = FuelSystem::parse(CFG, store.clone()).unwrap();
        assert_eq!(fs.summary(), "3 tanks, 7 lines, 0 junctions, 2 valves, 2 pumps, 1 triggers, 1 engines");
        fs.apply_flt("[FuelSystem.0]\nValve.1=False\nPump.1=True\nTank.1=0.5\nTank.2=0\nTank.3=1\n");
        assert!((fs.tank_qty(1) - 50.0 * GAL).abs() < 1e-9);
        // LP valve closed: nothing reaches the collector.
        fs.step(0.1, false);
        assert_eq!(fs.tank_qty(2), 0.0);
        assert_eq!(store.get("FUELSYSTEM PUMP ACTIVE", 1), Some(1.0));
        // Opening over 2 s: fuel arrives, the line shows the flow.
        fs.event("FUELSYSTEM_VALVE_OPEN", [1, 0, 0, 0, 0]);
        for _ in 0..30 {
            fs.step(0.1, false);
        }
        assert!((fs.tank_qty(2) - GAL).abs() < 1e-9, "collector full");
        assert!(store.get("FUELSYSTEM VALVE OPEN", 1).unwrap() > 0.99);
        // The FADEC burns from the collector; the pump refills it from the main tank.
        let before = fs.tank_qty(1);
        store.set("FUELSYSTEM TANK QUANTITY", 2, 0.5 * GAL);
        fs.step(0.1, false);
        // 30 psi: 0.75 gal/s.
        assert!((store.get("FUELSYSTEM LINE FUEL FLOW", 3).unwrap() - 0.75 * GAL).abs() < 1e-9);
        for _ in 0..9 {
            fs.step(0.1, false);
        }
        assert!((fs.tank_qty(2) - GAL).abs() < 1e-9);
        assert!((before - fs.tank_qty(1) - 0.5 * GAL).abs() < 1e-9);
        assert!(store.get("FUELSYSTEM ENGINE PRESSURE", 1).unwrap() > 0.0);
        // Trigger: transfer Aux -> Main through the valve it opens, pump index 7.
        let aux = fs.tank_qty(3);
        fs.event("FUELSYSTEM_TRIGGER_ON", [1, 0, 0, 0, 0]);
        assert_eq!(store.get("FUELSYSTEM PUMP SWITCH", 7), Some(1.0));
        fs.step(1.0, false);
        assert!(fs.tank_qty(3) < aux);
        fs.event("FUELSYSTEM_TRIGGER_OFF", [1, 0, 0, 0, 0]);
        let aux = fs.tank_qty(3);
        fs.step(1.0, false);
        assert_eq!(fs.tank_qty(3), aux);
        // Pump off by event: the collector is no longer fed.
        fs.event("FUELSYSTEM_PUMP_SET", [1, 0, 0, 0, 0]);
        store.set("FUELSYSTEM TANK QUANTITY", 2, 0.0);
        fs.step(0.1, false);
        assert_eq!(fs.tank_qty(2), 0.0);
    }

    #[test]
    fn parses_the_a380() {
        let p = std::path::Path::new("/Volumes/Untitled/flybywire-aircraft-a380-842/SimObjects/AirPlanes/FlyByWire_A380_842");
        let Ok(cfg) = std::fs::read_to_string(p.join("flight_model.cfg")) else { return };
        let store = SimStore::default();
        let mut fs = FuelSystem::parse(&cfg, store.clone()).unwrap();
        assert_eq!(fs.summary(), "16 tanks, 172 lines, 17 junctions, 59 valves, 25 pumps, 46 triggers, 4 engines");
        let flt = std::fs::read_to_string(p.join("runway.FLT")).unwrap();
        assert!(fs.apply_flt(&flt) > 90);
        let feed1 = fs.tank_qty(2);
        // Engine 1 burns 1/10 gal from its collector: the feed pumps refill it from FEED ONE.
        store.set("FUELSYSTEM TANK QUANTITY", 12, 0.9 * GAL);
        fs.step(0.05, false);
        assert!((fs.tank_qty(12) - GAL).abs() < 1e-9, "Extra1 refilled: {}", fs.tank_qty(12) / GAL);
        assert!((feed1 - fs.tank_qty(2) - 0.1 * GAL).abs() < 1e-9);
        assert!(store.get("FUELSYSTEM ENGINE PRESSURE", 1).unwrap() > 0.0);
        // Nothing else moves with the transfer pumps off.
        let total = fs.sum(&(1..=11).collect::<Vec<_>>());
        fs.step(1.0, false);
        assert!((total - fs.sum(&(1..=11).collect::<Vec<_>>())).abs() < 1e-9);
    }
}
