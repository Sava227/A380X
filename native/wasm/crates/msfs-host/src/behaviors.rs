//! Runtime for MSFS compiled model behaviors (from `behaviors.json`, written
//! by `a350-convert behaviors`): runs the cockpit's RPN code against the
//! WASM module's variables.
//!
//! - animations: target = code result (frames 0..Length), smoothed by Lag
//! - lights: emissive factor per material component
//! - visibility: per component
//! - update codes: on their frequency (or once)
//! - mouse rects: `click(rect, event, rel_x, rel_y)` runs the callback with
//!   `M:Event`/`M:RelativeX`/`M:RelativeY` set
//! - input events: `(>B:ID_Set|Inc|Dec)` and their aliases (`_TOGGLE`,
//!   `_PUSH`, …) run the event's code with p0; `(B:ID)` reads its value
//!
//! `O:` variables are per component; reads fall back to ancestors, writes go
//! to the nearest component that already has the variable (else the owner).

use std::collections::HashMap;
use std::rc::Rc;

use serde_json::Value;

use crate::module::MsfsModule;
use crate::rpn::{self, Env, Program, Val, Var};

struct EventRt {
    owner: usize,
    value: Option<Rc<Program>>,
    init: Option<Rc<Program>>,
    inc: Option<Rc<Program>>,
    dec: Option<Rc<Program>>,
    set: Option<Rc<Program>>,
    watch: Option<String>,
}

struct AliasRt {
    event: usize,
    kind: char, // 'S' set, 'I' inc, 'D' dec
    param: Option<Rc<Program>>,
}

pub struct AnimRt {
    pub owner: usize,
    pub name: String,
    pub length: f64,
    lag: f64,
    code: Rc<Program>,
    pub value: f64,
    started: bool,
}

pub struct Behaviors {
    parents: Vec<Option<usize>>,
    pub anims: Vec<AnimRt>,
    lits: Vec<(usize, Rc<Program>)>,
    /// Light code has no O: vars, so equal codes give equal values.
    lit_shared: Vec<bool>,
    next_slow: f64,
    vis: Vec<(usize, Rc<Program>)>,
    updates: Vec<(usize, Rc<Program>, f64, bool, f64)>,
    rects: Vec<(usize, Rc<Program>)>,
    /// Mouse events each rect receives (MSFS only calls the callback for these).
    rect_events: Vec<Vec<String>>,
    events: Vec<EventRt>,
    event_by_id: HashMap<String, usize>,
    aliases: HashMap<String, AliasRt>,
    ovars: Vec<HashMap<String, Val>>,
    mouse: (String, f64, f64),
    pub lit_values: Vec<f32>,
    pub vis_values: Vec<f32>,
    initialised: bool,
    time: f64,
    pub errors: u64,
}

fn code(v: &Value, cache: &mut rpn::Cache) -> Option<Rc<Program>> {
    v.as_str().filter(|s| !s.trim().is_empty()).map(|s| cache.get(s))
}

impl Behaviors {
    pub fn from_json(j: &Value) -> Self {
        let mut cache = rpn::Cache::default();
        let arr = |k: &str| j[k].as_array().cloned().unwrap_or_default();
        let parents: Vec<Option<usize>> = arr("components").iter().map(|c| c["parent"].as_u64().map(|p| p as usize)).collect();
        let owner = |v: &Value| v["owner"].as_u64().unwrap_or(0) as usize;
        let anims = arr("animations")
            .iter()
            .filter_map(|a| {
                Some(AnimRt {
                    owner: owner(a),
                    name: a["name"].as_str().unwrap_or("").to_string(),
                    length: a["length"].as_f64().unwrap_or(100.0),
                    lag: a["lag"].as_f64().unwrap_or(0.0),
                    code: code(&a["code"], &mut cache)?,
                    value: 0.0,
                    started: false,
                })
            })
            .collect();
        let pairs = |k: &str, cache: &mut rpn::Cache| -> Vec<(usize, Rc<Program>)> { arr(k).iter().filter_map(|x| Some((owner(x), code(&x["code"], cache)?))).collect() };
        let lits = pairs("materials", &mut cache);
        let lit_shared = arr("materials").iter().map(|x| !x["code"].as_str().unwrap_or("").contains("O:")).collect();
        let vis = pairs("visibility", &mut cache);
        let rects = arr("mouserects").iter().map(|m| (owner(m), code(&m["code"], &mut cache).unwrap_or_default())).collect();
        let rect_events = arr("mouserects").iter().map(|m| m["events"].as_array().into_iter().flatten().filter_map(|e| e.as_str().map(str::to_string)).collect()).collect();
        let updates = arr("updates")
            .iter()
            .filter_map(|u| {
                let freq = u["freq"].as_f64().unwrap_or(0.0);
                Some((owner(u), code(&u["code"], &mut cache)?, if freq > 0.0 { 1.0 / freq } else { 0.0 }, u["once"].as_bool().unwrap_or(false), 0.0))
            })
            .collect();
        let mut event_by_id = HashMap::new();
        let events: Vec<EventRt> = arr("input_events")
            .iter()
            .enumerate()
            .map(|(i, e)| {
                event_by_id.insert(e["id"].as_str().unwrap_or("").to_ascii_uppercase(), i);
                EventRt {
                    owner: owner(e),
                    value: code(&e["value"], &mut cache),
                    init: code(&e["init"], &mut cache),
                    inc: code(&e["inc"], &mut cache),
                    dec: code(&e["dec"], &mut cache),
                    set: code(&e["set"], &mut cache),
                    watch: e["watch"][0].as_str().map(str::to_string),
                }
            })
            .collect();
        let mut aliases = HashMap::new();
        for a in arr("aliases").iter().chain(arr("key_bindings").iter()) {
            let kind = match a["kind"].as_str().unwrap_or("Set") {
                "Inc" => 'I',
                "Dec" => 'D',
                _ => 'S',
            };
            aliases.insert(
                a["id"].as_str().unwrap_or("").to_ascii_uppercase(),
                AliasRt { event: a["event"].as_u64().unwrap_or(0) as usize, kind, param: code(&a["param"], &mut cache) },
            );
        }
        let n = parents.len();
        let (nl, nv) = (lits.len(), vis.len());
        Behaviors {
            parents,
            anims,
            lits,
            lit_shared,
            next_slow: 0.0,
            vis,
            updates,
            rects,
            rect_events,
            events,
            event_by_id,
            aliases,
            ovars: vec![HashMap::new(); n],
            mouse: (String::new(), 0.0, 0.0),
            lit_values: vec![0.0; nl],
            vis_values: vec![1.0; nv],
            initialised: false,
            time: 0.0,
            errors: 0,
        }
    }

    pub fn rect_count(&self) -> usize {
        self.rects.len()
    }

    fn run(&mut self, m: &mut MsfsModule, prog: &Rc<Program>, owner: usize, params: &[f64], l0: Option<f64>) -> Option<Val> {
        let prog = prog.clone();
        let mut ctx = Ctx { b: self, m, owner, depth: 0 };
        match l0 {
            Some(v) => rpn::run_regs(&prog, &mut ctx, params, &[(0, v)]),
            None => rpn::run(&prog, &mut ctx, params),
        }
    }

    /// Re-run every input event's Init with l0 = its watched L: var.
    fn init_events(&mut self, m: &mut MsfsModule) {
        for i in 0..self.events.len() {
            self.init_event(m, i);
        }
    }

    fn init_event(&mut self, m: &mut MsfsModule, i: usize) {
        let (Some(init), owner) = (self.events[i].init.clone(), self.events[i].owner) else { return };
        let l0 = self.events[i].watch.as_deref().and_then(|w| m.lvar(w)).unwrap_or(0.0);
        self.run(m, &init, owner, &[], Some(l0));
    }

    /// Advance animations, lights, visibility and update codes.
    pub fn tick(&mut self, m: &mut MsfsModule, dt: f64) {
        self.time += dt;
        if !self.initialised {
            self.initialised = true;
            self.init_events(m);
            for k in 0..self.updates.len() {
                let (o, p, _, once, _) = self.updates[k].clone();
                if once {
                    self.run(m, &p, o, &[], None);
                }
            }
        }
        for k in 0..self.updates.len() {
            let (o, p, period, once, due) = self.updates[k].clone();
            if once || period <= 0.0 || self.time < due {
                continue;
            }
            self.updates[k].4 = self.time + period;
            self.run(m, &p, o, &[], None);
        }
        for k in 0..self.anims.len() {
            let (o, p) = (self.anims[k].owner, self.anims[k].code.clone());
            let target = self.run(m, &p, o, &[], None).map(|v| v.num()).unwrap_or(0.0);
            let a = &mut self.anims[k];
            let target = target.clamp(0.0, a.length.max(0.0));
            let diff = target - a.value;
            if !a.started || a.lag <= 0.0 || diff.abs() > a.length * 0.5 {
                a.value = target;
                a.started = true;
            } else {
                let step = a.lag * dt;
                a.value += diff.clamp(-step, step);
            }
        }
        // Lights and visibility change slowly: ~8 Hz, and each distinct light
        // code (most legends share one) is evaluated once.
        if self.time >= self.next_slow {
            self.next_slow = self.time + 0.125;
            let mut done: HashMap<*const Program, f32> = HashMap::new();
            for k in 0..self.lits.len() {
                let (o, p) = self.lits[k].clone();
                let key = Rc::as_ptr(&p);
                let shared = self.lit_shared[k];
                if shared {
                    if let Some(v) = done.get(&key) {
                        self.lit_values[k] = *v;
                        continue;
                    }
                }
                let v = self.run(m, &p, o, &[], None).map(|v| v.num()).unwrap_or(0.0) as f32;
                self.lit_values[k] = v;
                if shared {
                    done.insert(key, v);
                }
            }
            for k in 0..self.vis.len() {
                let (o, p) = self.vis[k].clone();
                self.vis_values[k] = if self.run(m, &p, o, &[], None).map(|v| v.num()).unwrap_or(1.0) != 0.0 { 1.0 } else { 0.0 };
            }
        }
    }

    /// A mouse event on rect `r` (`rel_x`/`rel_y` in -1..1, y down).
    pub fn click(&mut self, m: &mut MsfsModule, r: usize, event: &str, rel_x: f64, rel_y: f64) {
        let Some((o, p)) = self.rects.get(r).cloned() else { return };
        if !self.rect_events.get(r).is_some_and(|ev| ev.iter().any(|e| e == event)) {
            return;
        }
        self.mouse = (event.to_string(), rel_x, rel_y);
        self.run(m, &p, o, &[], None);
        self.mouse = (String::new(), 0.0, 0.0);
    }
}

struct Ctx<'a> {
    b: &'a mut Behaviors,
    m: &'a mut MsfsModule,
    owner: usize,
    depth: u32,
}

impl Ctx<'_> {
    fn ovar_scope(&self, name: &str) -> Option<usize> {
        let mut c = Some(self.owner);
        while let Some(i) = c {
            if self.b.ovars.get(i).is_some_and(|m| m.contains_key(name)) {
                return Some(i);
            }
            c = self.b.parents.get(i).copied().flatten();
        }
        None
    }

    fn sub(&mut self, prog: &Rc<Program>, owner: usize, params: &[f64]) -> Option<Val> {
        if self.depth > 16 {
            return None;
        }
        let prog = prog.clone();
        let mut ctx = Ctx { b: &mut *self.b, m: &mut *self.m, owner, depth: self.depth + 1 };
        rpn::run(&prog, &mut ctx, params)
    }

    /// `(>B:NAME)`: alias, or ID with _Set/_Inc/_Dec suffix.
    fn input_event(&mut self, name: &str, arg: Option<f64>) {
        let up = name.to_ascii_uppercase();
        if let Some(a) = self.b.aliases.get(&up) {
            let (ev, kind, param) = (a.event, a.kind, a.param.clone());
            let owner = self.b.events.get(ev).map_or(self.owner, |e| e.owner);
            let p0 = match (&param, arg) {
                (Some(pp), _) => self.sub(pp, owner, &[arg.unwrap_or(0.0)]).map(|v| v.num()).unwrap_or(0.0),
                (None, Some(v)) => v,
                (None, None) => 1.0,
            };
            self.fire(ev, kind, p0);
            return;
        }
        for (suffix, kind) in [("_SET", 'S'), ("_INC", 'I'), ("_DEC", 'D')] {
            if let Some(id) = up.strip_suffix(suffix) {
                if let Some(&ev) = self.b.event_by_id.get(id) {
                    self.fire(ev, kind, arg.unwrap_or(if kind == 'S' { 0.0 } else { 1.0 }));
                    return;
                }
            }
        }
    }

    fn fire(&mut self, ev: usize, kind: char, p0: f64) {
        let Some(e) = self.b.events.get(ev) else { return };
        let prog = match kind {
            'I' => e.inc.clone(),
            'D' => e.dec.clone(),
            _ => e.set.clone(),
        };
        let owner = e.owner;
        if let Some(p) = prog {
            self.sub(&p, owner, &[p0]);
        }
    }

    fn event_value(&mut self, name: &str) -> f64 {
        let up = name.to_ascii_uppercase();
        let Some(&ev) = self.b.event_by_id.get(&up) else { return 0.0 };
        let (Some(p), owner) = (self.b.events[ev].value.clone(), self.b.events[ev].owner) else { return 0.0 };
        self.sub(&p, owner, &[]).map(|v| v.num()).unwrap_or(0.0)
    }
}

fn split_index(name: &str) -> (&str, u32) {
    match name.rsplit_once(':') {
        Some((n, i)) if i.trim().parse::<u32>().is_ok() => (n.trim(), i.trim().parse().unwrap_or(0)),
        _ => (name.trim(), 0),
    }
}

impl Env for Ctx<'_> {
    fn get(&mut self, v: &Var) -> Val {
        match v.kind {
            'L' => Val::N(self.m.lvar(&v.name).unwrap_or(0.0)),
            'O' => {
                let s = self.ovar_scope(&v.name);
                s.and_then(|i| self.b.ovars[i].get(&v.name).cloned()).unwrap_or(Val::N(0.0))
            }
            'M' => match v.name.as_str() {
                "Event" => Val::S(self.b.mouse.0.clone()),
                "RelativeX" => Val::N(self.b.mouse.1),
                "RelativeY" => Val::N(self.b.mouse.2),
                _ => Val::N(0.0),
            },
            'B' => Val::N(self.event_value(&v.name)),
            'E' => Val::N(self.m.state().sim.get(&format!("E:{}", v.name.to_ascii_uppercase()), &v.unit, 0)),
            'A' => {
                let (n, i) = split_index(&v.name);
                Val::N(self.m.state().sim.get(n, &v.unit, i))
            }
            'R' => Val::S(String::new()),
            _ => Val::N(0.0),
        }
    }

    fn set(&mut self, v: &Var, x: Val) {
        match v.kind {
            'L' => self.m.set_lvar(&v.name, x.num()),
            'O' => {
                let scope = self.ovar_scope(&v.name).unwrap_or(self.owner);
                if let Some(m) = self.b.ovars.get_mut(scope) {
                    m.insert(v.name.clone(), x);
                }
            }
            'A' => {
                let (n, i) = split_index(&v.name);
                self.m.state().sim.set(n, &v.unit, i, x.num());
            }
            _ => {}
        }
    }

    fn trigger(&mut self, v: &Var, arg: Option<f64>) {
        match v.kind {
            'B' => self.input_event(&v.name, arg),
            'K' => self.m.state().sim.sim_event(&v.name, arg.unwrap_or(0.0) as u32),
            _ => {}
        }
    }
}
