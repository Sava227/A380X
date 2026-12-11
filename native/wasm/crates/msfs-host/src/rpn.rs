//! MSFS reverse-polish (RPN) code: the language of model behaviors and gauge
//! calculator code. Code is compiled once into ops with resolved jumps, then
//! run against an [`Env`] that owns the variables.
//!
//! Supported: numbers, 'strings', variables `(L:…)`, `(>L:…)` for every
//! letter kind (resolved by the Env), `if{ … } els{ … }`, labels `:N` and
//! `gN`, `case`, `quit`, registers `sN`/`spN`/`lN`, params `pN`, stack ops,
//! arithmetic/logic/comparison, rounding, trig, and the string ops the
//! A350 uses (`scmi`, `scmp`, `scat`, `F:Format`).

use std::collections::HashMap;

#[derive(Clone, Debug, PartialEq)]
pub enum Val {
    N(f64),
    S(String),
}

impl Val {
    pub fn num(&self) -> f64 {
        match self {
            Val::N(v) => *v,
            Val::S(s) => s.trim().parse().unwrap_or(0.0),
        }
    }
    pub fn text(&self) -> String {
        match self {
            Val::N(v) => {
                if v.fract() == 0.0 && v.abs() < 1e15 {
                    format!("{}", *v as i64)
                } else {
                    format!("{v}")
                }
            }
            Val::S(s) => s.clone(),
        }
    }
}

/// A variable reference: kind letter, name (with any `:index`), unit.
#[derive(Clone, Debug, PartialEq)]
pub struct Var {
    pub kind: char,
    pub name: String,
    pub unit: String,
}

pub trait Env {
    fn get(&mut self, var: &Var) -> Val;
    fn set(&mut self, var: &Var, value: Val);
    /// `(>B:NAME)` / `(>K:NAME)` style triggers that take an optional argument
    /// from the stack. Return true if the trigger consumed one stack value.
    fn trigger(&mut self, var: &Var, arg: Option<f64>);
    /// Whether `(>X:…)` for this kind pops an argument (K: and B: events
    /// with a numeric argument). Default: B/K pop when a number is on top.
    fn trigger_takes_arg(&self, _var: &Var) -> bool {
        true
    }
}

#[derive(Clone, Debug)]
enum Op {
    Num(f64),
    Str(String),
    Get(Var),
    Set(Var),
    /// Pop the condition; jump to target when false.
    IfFalse(usize),
    Jump(usize),
    Goto(u32),
    Label(u32),
    Reg(char, u32), // 's' store keep, 'p' store pop, 'l' load, 'a' param
    Word(String),
}

#[derive(Clone, Debug, Default)]
pub struct Program {
    ops: Vec<Op>,
    labels: HashMap<u32, usize>,
}

fn tokenize(code: &str) -> Vec<String> {
    let mut out = Vec::new();
    let b: Vec<char> = code.chars().collect();
    let mut i = 0;
    while i < b.len() {
        let c = b[i];
        if c.is_whitespace() {
            i += 1;
            continue;
        }
        if c == '(' {
            if b.get(i + 1) == Some(&'*') {
                // (* comment *)
                let mut j = i + 2;
                while j + 1 < b.len() && !(b[j] == '*' && b[j + 1] == ')') {
                    j += 1;
                }
                i = j + 2;
                continue;
            }
            let mut j = i + 1;
            let mut depth = 1;
            let mut quote = false;
            while j < b.len() && depth > 0 {
                match b[j] {
                    '\'' => quote = !quote,
                    '(' if !quote => depth += 1,
                    ')' if !quote => depth -= 1,
                    _ => {}
                }
                j += 1;
            }
            out.push(b[i..j].iter().collect());
            i = j;
            continue;
        }
        if c == '\'' {
            let mut j = i + 1;
            while j < b.len() && b[j] != '\'' {
                j += 1;
            }
            out.push(b[i..(j + 1).min(b.len())].iter().collect());
            i = j + 1;
            continue;
        }
        let mut j = i;
        while j < b.len() && !b[j].is_whitespace() && b[j] != '(' && !(b[j] == '\'' && j > i) {
            j += 1;
        }
        out.push(b[i..j].iter().collect());
        i = j;
    }
    out
}

fn parse_var(tok: &str) -> Option<(bool, Var)> {
    let inner = tok.strip_prefix('(')?.strip_suffix(')')?.trim();
    let (set, inner) = match inner.strip_prefix('>') {
        Some(r) => (true, r.trim_start()),
        None => (false, inner),
    };
    let mut chars = inner.chars();
    let kind = chars.next()?.to_ascii_uppercase();
    if chars.next() != Some(':') {
        return None;
    }
    let rest = &inner[2..];
    // "NAME, unit" — unit after the last comma that isn't inside quotes.
    let (name, unit) = match rest.rfind(',') {
        Some(k) if !rest[k..].contains('\'') => (rest[..k].trim(), rest[k + 1..].trim()),
        _ => (rest.trim(), ""),
    };
    Some((set, Var { kind, name: name.to_string(), unit: unit.to_string() }))
}

pub fn compile(code: &str) -> Program {
    let toks = tokenize(code);
    let mut ops: Vec<Op> = Vec::with_capacity(toks.len());
    // Stack of open blocks: (index of IfFalse op, Some(index of Jump op) once in els).
    let mut blocks: Vec<(usize, Option<usize>)> = Vec::new();
    let mut i = 0;
    while i < toks.len() {
        let t = toks[i].as_str();
        i += 1;
        if let Some((set, v)) = t.starts_with('(').then(|| parse_var(t)).flatten() {
            ops.push(if set { Op::Set(v) } else { Op::Get(v) });
            continue;
        }
        if t.starts_with('\'') {
            ops.push(Op::Str(t.trim_matches('\'').to_string()));
            continue;
        }
        if let Ok(v) = t.parse::<f64>() {
            ops.push(Op::Num(v));
            continue;
        }
        match t {
            "if{" => {
                blocks.push((ops.len(), None));
                ops.push(Op::IfFalse(usize::MAX));
            }
            "}" => {
                let Some((if_at, jump_at)) = blocks.pop() else { continue };
                match jump_at {
                    // closing the else branch: the if-branch's jump lands here
                    Some(j) => ops[j] = Op::Jump(ops.len()),
                    None => {
                        if toks.get(i).map(String::as_str) == Some("els{") {
                            // if-branch ends: jump over the else branch (patched at its close)
                            let j = ops.len();
                            ops.push(Op::Jump(usize::MAX));
                            ops[if_at] = Op::IfFalse(ops.len());
                            blocks.push((if_at, Some(j)));
                            i += 1; // consume els{
                        } else {
                            ops[if_at] = Op::IfFalse(ops.len());
                        }
                    }
                }
            }
            "els{" => {} // only meaningful right after "}" (handled there)
            _ if t.starts_with(':') && t[1..].parse::<u32>().is_ok() => ops.push(Op::Label(t[1..].parse().unwrap_or(0))),
            _ if t.starts_with('g') && t.len() > 1 && t[1..].parse::<u32>().is_ok() => ops.push(Op::Goto(t[1..].parse().unwrap_or(0))),
            _ if t.starts_with("sp") && t[2..].parse::<u32>().is_ok() => ops.push(Op::Reg('p', t[2..].parse().unwrap_or(0))),
            _ if t.starts_with('s') && t.len() > 1 && t[1..].parse::<u32>().is_ok() => ops.push(Op::Reg('s', t[1..].parse().unwrap_or(0))),
            _ if t.starts_with('l') && t.len() > 1 && t[1..].parse::<u32>().is_ok() => ops.push(Op::Reg('l', t[1..].parse().unwrap_or(0))),
            _ if t.starts_with('p') && t.len() > 1 && t[1..].parse::<u32>().is_ok() => ops.push(Op::Reg('a', t[1..].parse().unwrap_or(0))),
            w => ops.push(Op::Word(w.to_string())),
        }
    }
    // Unclosed ifs: jump to the end.
    let end = ops.len();
    for (if_at, j) in blocks {
        if let Op::IfFalse(t) = &mut ops[if_at] {
            if *t == usize::MAX {
                *t = end;
            }
        }
        if let Some(j) = j {
            ops[j] = Op::Jump(end);
        }
    }
    let labels = ops.iter().enumerate().filter_map(|(k, o)| if let Op::Label(n) = o { Some((*n, k)) } else { None }).collect();
    Program { ops, labels }
}

fn format_printf(fmt: &str, v: &Val) -> String {
    // Single-conversion printf: %d %i %f %.Nf %s %%.
    let mut out = String::new();
    let mut it = fmt.chars().peekable();
    while let Some(c) = it.next() {
        if c != '%' {
            out.push(c);
            continue;
        }
        let mut spec = String::new();
        while let Some(&n) = it.peek() {
            spec.push(n);
            it.next();
            if n.is_ascii_alphabetic() || n == '%' {
                break;
            }
        }
        let conv = spec.chars().last().unwrap_or('f');
        let prec: Option<usize> = spec.split('.').nth(1).and_then(|p| p.trim_end_matches(|c: char| c.is_ascii_alphabetic()).parse().ok());
        match conv {
            '%' => out.push('%'),
            'd' | 'i' => out.push_str(&format!("{}", v.num().round() as i64)),
            's' => out.push_str(&v.text()),
            _ => out.push_str(&format!("{:.*}", prec.unwrap_or(6), v.num())),
        }
    }
    out
}

/// Run `prog` with parameters `params` (p0, p1, …). Returns the top of the
/// stack (or None when empty). Registers persist only within one run.
pub fn run(prog: &Program, env: &mut dyn Env, params: &[f64]) -> Option<Val> {
    run_regs(prog, env, params, &[])
}

/// As [`run`], with registers pre-loaded (`(index, value)`; Init code reads l0).
pub fn run_regs(prog: &Program, env: &mut dyn Env, params: &[f64], init: &[(usize, f64)]) -> Option<Val> {
    let mut st: Vec<Val> = Vec::with_capacity(16);
    let mut regs = [0.0f64; 50];
    for &(i, v) in init {
        if i < 50 {
            regs[i] = v;
        }
    }
    let mut pc = 0;
    let mut steps = 0u32;
    let pop = |st: &mut Vec<Val>| st.pop().unwrap_or(Val::N(0.0));
    let popn = |st: &mut Vec<Val>| st.pop().map(|v| v.num()).unwrap_or(0.0);
    while pc < prog.ops.len() {
        steps += 1;
        if steps > 200_000 {
            break; // runaway loop guard
        }
        let op = &prog.ops[pc];
        pc += 1;
        match op {
            Op::Num(v) => st.push(Val::N(*v)),
            Op::Str(s) => st.push(Val::S(s.clone())),
            Op::Get(v) => {
                if v.kind == 'F' && v.name.eq_ignore_ascii_case("Format") {
                    let fmt = pop(&mut st).text();
                    let val = pop(&mut st);
                    st.push(Val::S(format_printf(&fmt, &val)));
                } else {
                    let x = env.get(v);
                    st.push(x);
                }
            }
            Op::Set(v) => match v.kind {
                'B' | 'K' | 'H' | 'F' => {
                    let arg = if env.trigger_takes_arg(v) && matches!(st.last(), Some(Val::N(_))) { Some(popn(&mut st)) } else { None };
                    env.trigger(v, arg);
                }
                _ => {
                    let x = pop(&mut st);
                    env.set(v, x);
                }
            },
            Op::IfFalse(t) => {
                if popn(&mut st) == 0.0 {
                    pc = *t;
                }
            }
            Op::Jump(t) => pc = *t,
            Op::Goto(n) => {
                if let Some(&t) = prog.labels.get(n) {
                    pc = t + 1;
                }
            }
            Op::Label(_) => {}
            Op::Reg(k, n) => {
                let n = (*n as usize).min(49);
                match k {
                    's' => regs[n] = st.last().map(Val::num).unwrap_or(0.0),
                    'p' => regs[n] = popn(&mut st),
                    'l' => st.push(Val::N(regs[n])),
                    _ => st.push(Val::N(params.get(n).copied().unwrap_or(0.0))),
                }
            }
            Op::Word(w) => {
                let b2 = |st: &mut Vec<Val>, f: &dyn Fn(f64, f64) -> f64| {
                    let b = popn(st);
                    let a = popn(st);
                    st.push(Val::N(f(a, b)));
                };
                let u = |st: &mut Vec<Val>, f: &dyn Fn(f64) -> f64| {
                    let a = popn(st);
                    st.push(Val::N(f(a)));
                };
                let bool_ = |x: bool| if x { 1.0 } else { 0.0 };
                match w.as_str() {
                    "+" => b2(&mut st, &|a, b| a + b),
                    "-" => b2(&mut st, &|a, b| a - b),
                    "*" => b2(&mut st, &|a, b| a * b),
                    "/" => b2(&mut st, &|a, b| if b == 0.0 { 0.0 } else { a / b }),
                    "%" => b2(&mut st, &|a, b| if b == 0.0 { 0.0 } else { a % b }),
                    "min" => b2(&mut st, &f64::min),
                    "max" => b2(&mut st, &f64::max),
                    "pow" => b2(&mut st, &f64::powf),
                    "atg2" | "atan2" => b2(&mut st, &f64::atan2),
                    "==" | "eq" => b2(&mut st, &|a, b| bool_((a - b).abs() < 1e-9)),
                    "!=" | "ne" => b2(&mut st, &|a, b| bool_((a - b).abs() >= 1e-9)),
                    "<" | "lt" => b2(&mut st, &|a, b| bool_(a < b)),
                    ">" | "gt" => b2(&mut st, &|a, b| bool_(a > b)),
                    "<=" | "le" => b2(&mut st, &|a, b| bool_(a <= b)),
                    ">=" | "ge" => b2(&mut st, &|a, b| bool_(a >= b)),
                    "and" | "&&" => b2(&mut st, &|a, b| bool_(a != 0.0 && b != 0.0)),
                    "or" | "||" => b2(&mut st, &|a, b| bool_(a != 0.0 || b != 0.0)),
                    "&" => b2(&mut st, &|a, b| ((a as i64) & (b as i64)) as f64),
                    "|" => b2(&mut st, &|a, b| ((a as i64) | (b as i64)) as f64),
                    "^" => b2(&mut st, &|a, b| ((a as i64) ^ (b as i64)) as f64),
                    "<<" => b2(&mut st, &|a, b| ((a as i64) << (b as i64 & 63)) as f64),
                    ">>" => b2(&mut st, &|a, b| ((a as i64) >> (b as i64 & 63)) as f64),
                    "!" | "not" => u(&mut st, &|a| bool_(a == 0.0)),
                    "~" => u(&mut st, &|a| !(a as i64) as f64),
                    "neg" => u(&mut st, &|a| -a),
                    "abs" => u(&mut st, &f64::abs),
                    "flr" => u(&mut st, &f64::floor),
                    "ceil" => u(&mut st, &f64::ceil),
                    "near" => u(&mut st, &f64::round),
                    "int" => u(&mut st, &f64::trunc),
                    "sqr" => u(&mut st, &|a| a * a),
                    "sqrt" => u(&mut st, &|a| a.max(0.0).sqrt()),
                    "exp" => u(&mut st, &f64::exp),
                    "log" | "lg" => u(&mut st, &|a| a.max(1e-300).log10()),
                    "ln" => u(&mut st, &|a| a.max(1e-300).ln()),
                    "sin" => u(&mut st, &f64::sin),
                    "cos" => u(&mut st, &f64::cos),
                    "tan" | "tg" => u(&mut st, &f64::tan),
                    "asin" => u(&mut st, &f64::asin),
                    "acos" => u(&mut st, &f64::acos),
                    "atan" | "atg" => u(&mut st, &f64::atan),
                    "sign" | "sgn" => u(&mut st, &|a| if a > 0.0 { 1.0 } else if a < 0.0 { -1.0 } else { 0.0 }),
                    "++" => u(&mut st, &|a| a + 1.0),
                    "--" => u(&mut st, &|a| a - 1.0),
                    "dnor" => u(&mut st, &|a| a.rem_euclid(360.0)),
                    "rnor" => u(&mut st, &|a| a.rem_euclid(std::f64::consts::TAU)),
                    "d360" => u(&mut st, &|a| a.rem_euclid(360.0)),
                    "pi" => st.push(Val::N(std::f64::consts::PI)),
                    "rddg" => u(&mut st, &f64::to_degrees),
                    "dgrd" => u(&mut st, &f64::to_radians),
                    "rng" => {
                        let hi = popn(&mut st);
                        let lo = popn(&mut st);
                        let x = popn(&mut st);
                        st.push(Val::N(bool_(x >= lo && x <= hi)));
                    }
                    "?" => {
                        let c = popn(&mut st);
                        let b = pop(&mut st);
                        let a = pop(&mut st);
                        st.push(if c != 0.0 { a } else { b });
                    }
                    "case" => {
                        let idx = popn(&mut st) as i64;
                        let n = popn(&mut st).max(0.0) as usize;
                        let k = st.len().saturating_sub(n);
                        let vals: Vec<Val> = st.split_off(k);
                        // values were pushed v(n-1) … v0
                        let pick = (n as i64 - 1 - idx).clamp(0, n as i64 - 1) as usize;
                        st.push(vals.get(pick).cloned().unwrap_or(Val::N(0.0)));
                    }
                    "d" => {
                        let t = st.last().cloned().unwrap_or(Val::N(0.0));
                        st.push(t);
                    }
                    "p" => {
                        st.pop();
                    }
                    "r" => {
                        let n = st.len();
                        if n >= 2 {
                            st.swap(n - 1, n - 2);
                        }
                    }
                    "c" => st.clear(),
                    "quit" => break,
                    "scmi" | "scmp" => {
                        let b = pop(&mut st).text();
                        let a = pop(&mut st).text();
                        let eq = if w == "scmi" { a.eq_ignore_ascii_case(&b) } else { a == b };
                        st.push(Val::N(if eq { 0.0 } else if a < b { -1.0 } else { 1.0 }));
                    }
                    "scat" => {
                        let b = pop(&mut st).text();
                        let a = pop(&mut st).text();
                        st.push(Val::S(a + &b));
                    }
                    "slen" => {
                        let a = pop(&mut st).text();
                        st.push(Val::N(a.chars().count() as f64));
                    }
                    "dec" => {} // BCD/decimal conversion: identity for our use
                    _ => {}     // unknown word: ignore (tooltip/localisation helpers)
                }
            }
        }
    }
    st.pop()
}

/// Compile-and-run cache keyed by source text.
#[derive(Default)]
pub struct Cache {
    progs: HashMap<String, std::rc::Rc<Program>>,
}

impl Cache {
    pub fn get(&mut self, code: &str) -> std::rc::Rc<Program> {
        if let Some(p) = self.progs.get(code) {
            return p.clone();
        }
        let p = std::rc::Rc::new(compile(code));
        self.progs.insert(code.to_string(), p.clone());
        p
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[derive(Default)]
    struct T {
        vars: HashMap<String, Val>,
        fired: Vec<(String, Option<f64>)>,
    }
    impl Env for T {
        fn get(&mut self, v: &Var) -> Val {
            self.vars.get(&format!("{}:{}", v.kind, v.name)).cloned().unwrap_or(Val::N(0.0))
        }
        fn set(&mut self, v: &Var, x: Val) {
            self.vars.insert(format!("{}:{}", v.kind, v.name), x);
        }
        fn trigger(&mut self, v: &Var, a: Option<f64>) {
            self.fired.push((v.name.clone(), a));
        }
    }

    #[test]
    fn arithmetic_and_ifs() {
        let mut e = T::default();
        assert_eq!(run(&compile("1 2 + 3 *"), &mut e, &[]), Some(Val::N(9.0)));
        assert_eq!(run(&compile("1 if{ 5 } els{ 6 }"), &mut e, &[]), Some(Val::N(5.0)));
        assert_eq!(run(&compile("0 if{ 5 } els{ 6 }"), &mut e, &[]), Some(Val::N(6.0)));
        assert_eq!(run(&compile("0 if{ 5 } 7"), &mut e, &[]), Some(Val::N(7.0)));
        assert_eq!(run(&compile("1 if{ 0 if{ 1 } els{ 2 } } els{ 3 }"), &mut e, &[]), Some(Val::N(2.0)));
        assert_eq!(run(&compile("10 20 1 ?"), &mut e, &[]), Some(Val::N(10.0)));
        assert_eq!(run(&compile("0.008 0.00025 0.001 3 0 case"), &mut e, &[]), Some(Val::N(0.001)));
        assert_eq!(run(&compile("'WheelUp' 'wheelup' scmi 0 =="), &mut e, &[]), Some(Val::N(1.0)));
    }

    #[test]
    fn vars_registers_params_and_triggers() {
        let mut e = T::default();
        run(&compile("p0 1 min 0 max (>O:Pos) (L:SW, Bool) ! (>L:SW, Bool) (>B:EV_Toggle) 1 (>B:EV_Inc)"), &mut e, &[0.7]);
        assert_eq!(e.vars["O:Pos"], Val::N(0.7));
        assert_eq!(e.vars["L:SW"], Val::N(1.0));
        assert_eq!(e.fired, vec![("EV_Toggle".to_string(), None), ("EV_Inc".to_string(), Some(1.0))]);
        assert_eq!(run(&compile("5 s0 p l0 l0 +"), &mut e, &[]), Some(Val::N(10.0)));
        // loop: count down from 3 with goto
        assert_eq!(run(&compile("3 sp0 :1 l0 0 > if{ l0 1 - sp0 g1 } l0"), &mut e, &[]), Some(Val::N(0.0)));
        assert_eq!(run(&compile("(* comment *) 12.34 '%.1f%%' (F:Format)"), &mut e, &[]), Some(Val::S("12.3%".into())));
    }
}
