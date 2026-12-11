//! The `env.*` MSFS imports (and the MSFS-specific `commit_pages` WASI extra).

use wasmtime::{Caller, Linker, Result, Val, ValType};

use crate::render::{self, bytes_per_pixel};
use crate::simconnect::{self, Datum, E_FAIL, S_OK};
use crate::state::{CommBusListener, HostState, HttpRequest, Pending};

type C<'a> = Caller<'a, HostState>;

// ---- guest memory helpers ---------------------------------------------------

fn mem<'a>(c: &'a C<'_>) -> &'a [u8] {
    match c.data().memory {
        Some(m) => m.data(c),
        None => &[],
    }
}

pub(crate) fn cstr(c: &C<'_>, p: i32) -> String {
    let m = mem(c);
    let p = p as u32 as usize;
    if p == 0 || p >= m.len() {
        return String::new();
    }
    let end = m[p..].iter().take(1 << 16).position(|&b| b == 0).map_or(m.len().min(p + (1 << 16)), |n| p + n);
    String::from_utf8_lossy(&m[p..end]).into_owned()
}

fn bytes(c: &C<'_>, p: i32, n: usize) -> Vec<u8> {
    let m = mem(c);
    let p = p as u32 as usize;
    m.get(p..p.saturating_add(n)).map(<[u8]>::to_vec).unwrap_or_default()
}

fn rd_u32(c: &C<'_>, p: i32) -> u32 {
    let b = bytes(c, p, 4);
    b.try_into().map(u32::from_le_bytes).unwrap_or(0)
}

fn write(c: &mut C<'_>, p: i32, data: &[u8]) {
    if p == 0 {
        return;
    }
    if let Some(m) = c.data().memory {
        let d = m.data_mut(c);
        let p = p as u32 as usize;
        if let Some(dst) = d.get_mut(p..p + data.len()) {
            dst.copy_from_slice(data);
        }
    }
}

fn guest_malloc(c: &mut C<'_>, size: u32) -> Result<u32> {
    let f = c.data().malloc.clone().ok_or_else(|| wasmtime::Error::msg("guest has no malloc export"))?;
    f.call(&mut *c, size)
}

fn hit(c: &mut C<'_>, name: &'static str) {
    c.data_mut().stats.hit(name);
}

/// Call a guest function by table index from inside an import (SimConnect dispatch procs), coercing the
/// arguments to the callee's real parameter types.
fn call_table(c: &mut C<'_>, index: u32, args: &[Val]) -> Result<()> {
    let Some(table) = c.data().table else { return Err(wasmtime::Error::msg("guest has no function table")) };
    let Some(f) = table.get(&mut *c, index as u64).and_then(|r| r.as_func().flatten().copied()) else {
        return Err(wasmtime::Error::msg(format!("no function at table index {index}")));
    };
    let ty = f.ty(&*c);
    let params: Vec<Val> = ty
        .params()
        .zip(args.iter().chain(std::iter::repeat(&Val::I32(0))))
        .map(|(t, v)| match (t, v) {
            (ValType::I64, Val::I32(x)) => Val::I64(*x as i64),
            (ValType::I32, Val::I64(x)) => Val::I32(*x as i32),
            (_, v) => v.clone(),
        })
        .collect();
    let mut results: Vec<Val> = ty.results().map(|_| Val::I32(0)).collect();
    f.call(&mut *c, &params, &mut results)
}

/// execute_calculator_code against the module's variables: L: (shared), A:/E: (the simulator), K: events
/// (to every module that mapped them, and to the simulator), H: events (to the JS instruments).
struct CalcEnv<'a> {
    st: &'a mut HostState,
}

impl crate::rpn::Env for CalcEnv<'_> {
    fn get(&mut self, v: &crate::rpn::Var) -> crate::rpn::Val {
        use crate::rpn::Val as V;
        let (base, index) = (crate::simconnect::simvar_base(&v.name).to_string(), crate::simconnect::simvar_index(&v.name));
        match v.kind {
            'L' => V::N(self.st.lvars.get_by_name(&v.name).unwrap_or(0.0)),
            'A' if v.unit.eq_ignore_ascii_case("string") => V::S(self.st.sim.get_string(&base, index).unwrap_or_default()),
            'A' => V::N(self.st.sim.get(&base, &v.unit, index)),
            'E' => V::N(self.st.sim.get(&format!("E:{base}"), &v.unit, index)),
            _ => V::N(0.0),
        }
    }
    fn set(&mut self, v: &crate::rpn::Var, x: crate::rpn::Val) {
        match v.kind {
            'L' => self.st.lvars.set_by_name(&v.name, x.num()),
            'A' => {
                let (base, index) = (crate::simconnect::simvar_base(&v.name).to_string(), crate::simconnect::simvar_index(&v.name));
                self.st.stats.simvar_writes.insert(format!("{}|{}", v.name, v.unit));
                self.st.sim.set(&base, &v.unit, index, x.num());
            }
            'K' | 'H' | 'B' => self.trigger(v, Some(x.num())),
            _ => {}
        }
    }
    fn trigger(&mut self, v: &crate::rpn::Var, arg: Option<f64>) {
        match v.kind {
            'K' => {
                let data = arg.unwrap_or(0.0) as i64 as u32;
                self.st.stats.sim_events.insert(format!("K:{}", v.name));
                self.st.world.post_event(&v.name, [data, 0, 0, 0, 0], false);
                self.st.sim.sim_event(&v.name, data);
            }
            'H' => {
                self.st.stats.notes.insert(format!("H:{}", v.name));
                self.st.world.post_h_event(&v.name);
            }
            _ => {
                self.st.stats.notes.insert(format!("{}:{} (not routed)", v.kind, v.name));
            }
        }
    }
    fn trigger_takes_arg(&self, v: &crate::rpn::Var) -> bool {
        v.kind == 'K'
    }
}

// ---- linker ----------------------------------------------------------------

pub fn add_to_linker(l: &mut Linker<HostState>) -> Result<()> {
    l.func_wrap("wasi_snapshot_preview1", "commit_pages", |mut c: C<'_>, _addr: i32, _len: i32| -> i32 {
        hit(&mut c, "commit_pages");
        0
    })?;

    add_render(l)?;
    add_vars(l)?;
    add_commbus(l)?;
    add_network(l)?;
    add_io(l)?;
    add_simconnect(l)?;
    add_mapview(l)?;
    Ok(())
}

fn add_render(l: &mut Linker<HostState>) -> Result<()> {
    l.func_wrap("env", "fsRenderCreate", |mut c: C<'_>, ctx: i64| -> i32 {
        hit(&mut c, "fsRenderCreate");
        c.data_mut().render.create(ctx as u64) as i32
    })?;
    l.func_wrap("env", "fsRenderCreateTexture", |mut c: C<'_>, ctx: i64, ty: i32, w: i32, h: i32, flags: i32, data: i32, _name: i32| -> i32 {
        hit(&mut c, "fsRenderCreateTexture");
        let n = (w.max(0) as usize) * (h.max(0) as usize) * bytes_per_pixel(ty);
        let pixels = (data != 0).then(|| bytes(&c, data, n));
        let id = c.data_mut().render.create_texture(ctx as u64, ty, w, h, flags, pixels.as_deref());
        c.data_mut().tex_meta.insert(id, (ty, w, h));
        id
    })?;
    l.func_wrap("env", "fsRenderDeleteTexture", |mut c: C<'_>, ctx: i64, image: i32| -> i32 {
        hit(&mut c, "fsRenderDeleteTexture");
        c.data_mut().tex_meta.remove(&image);
        c.data_mut().render.delete_texture(ctx as u64, image) as i32
    })?;
    l.func_wrap("env", "fsRenderUpdateTexture", |mut c: C<'_>, ctx: i64, image: i32, x: i32, y: i32, w: i32, h: i32, data: i32| -> i32 {
        hit(&mut c, "fsRenderUpdateTexture");
        let Some(&(ty, tw, th)) = c.data().tex_meta.get(&image) else { return 0 };
        let pixels = bytes(&c, data, tw.max(0) as usize * th.max(0) as usize * bytes_per_pixel(ty));
        c.data_mut().render.update_texture(ctx as u64, image, x, y, w, h, &pixels) as i32
    })?;
    l.func_wrap("env", "fsRenderGetTextureSize", |mut c: C<'_>, ctx: i64, image: i32, pw: i32, ph: i32| -> i32 {
        hit(&mut c, "fsRenderGetTextureSize");
        match c.data().render.texture_size(ctx as u64, image) {
            Some((w, h)) => {
                write(&mut c, pw, &w.to_le_bytes());
                write(&mut c, ph, &h.to_le_bytes());
                1
            }
            None => 0,
        }
    })?;
    l.func_wrap("env", "fsRenderViewport", |mut c: C<'_>, ctx: i64, w: f32, h: f32, dpr: f32| {
        hit(&mut c, "fsRenderViewport");
        c.data_mut().render.viewport(ctx as u64, w, h, dpr);
    })?;
    l.func_wrap("env", "fsRenderCancel", |mut c: C<'_>, ctx: i64| {
        hit(&mut c, "fsRenderCancel");
        c.data_mut().render.cancel(ctx as u64);
    })?;
    l.func_wrap("env", "fsRenderFlush", |mut c: C<'_>, ctx: i64| {
        hit(&mut c, "fsRenderFlush");
        c.data_mut().render.flush(ctx as u64);
    })?;
    l.func_wrap("env", "fsRenderClearStencil", |mut c: C<'_>, ctx: i64| {
        hit(&mut c, "fsRenderClearStencil");
        clip_trace(&mut c, ctx, "clear", &render::Scissor::default(), &render::Paint::default(), [0.0; 4]);
        c.data_mut().render.clear_stencil(ctx as u64);
    })?;
    l.func_wrap("env", "fsRenderDelete", |mut c: C<'_>, ctx: i64| {
        hit(&mut c, "fsRenderDelete");
        c.data_mut().render.delete(ctx as u64);
    })?;
    l.func_wrap(
        "env",
        "fsRenderFill",
        |mut c: C<'_>, ctx: i64, paint: i32, op: i32, sc: i32, fringe: f32, bounds: i32, paths: i32, npaths: i32| {
            hit(&mut c, "fsRenderFill");
            let m = mem(&c);
            let (p, o, s) = (render::read_paint(m, paint as u32), render::read_composite(m, op as u32), render::read_scissor(m, sc as u32));
            static TRACE_SCISSOR: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
            if *TRACE_SCISSOR.get_or_init(|| std::env::var_os("A350_TRACE_SCISSOR").is_some()) {
                let raw: Vec<u8> = (0..24).map(|i| m.get(sc as usize + 32 + i).copied().unwrap_or(0)).collect();
                let praw: Vec<u8> = (0..16).map(|i| m.get(paint as usize + 76 + i).copied().unwrap_or(0)).collect();
                eprintln!("[scissor] image={} sc+32={raw:?} paint+76={praw:?}", p.image);
            }
            let b = render::read_vertices(m, bounds as u32, 1).first().copied().unwrap_or_default();
            let ps = render::read_paths(m, paths as u32, npaths);
            if s.used || s.set {
                clip_trace(&mut c, ctx, "fill", &s, &p, b);
            }
            fill_trace(&mut c, ctx, &p, &o, &s, b, &ps);
            c.data_mut().render.fill(ctx as u64, &p, &o, &s, fringe, b, &ps);
        },
    )?;
    l.func_wrap(
        "env",
        "fsRenderStroke",
        |mut c: C<'_>, ctx: i64, paint: i32, op: i32, sc: i32, fringe: f32, width: f32, paths: i32, npaths: i32| {
            hit(&mut c, "fsRenderStroke");
            let m = mem(&c);
            let (p, o, s) = (render::read_paint(m, paint as u32), render::read_composite(m, op as u32), render::read_scissor(m, sc as u32));
            let ps = render::read_paths(m, paths as u32, npaths);
            if s.used || s.set {
                clip_trace(&mut c, ctx, "stroke", &s, &p, [0.0; 4]);
            }
            fill_trace(&mut c, ctx, &p, &o, &s, [0.0; 4], &ps);
            c.data_mut().render.stroke(ctx as u64, &p, &o, &s, fringe, width, &ps);
        },
    )?;
    l.func_wrap("env", "fsRenderTriangles", |mut c: C<'_>, ctx: i64, paint: i32, op: i32, sc: i32, verts: i32, nverts: i32| {
        hit(&mut c, "fsRenderTriangles");
        let m = mem(&c);
        let (p, o, s) = (render::read_paint(m, paint as u32), render::read_composite(m, op as u32), render::read_scissor(m, sc as u32));
        let v = render::read_vertices(m, verts as u32, nverts);
        if s.used || s.set {
            clip_trace(&mut c, ctx, "triangles", &s, &p, [0.0; 4]);
        }
        fill_trace(&mut c, ctx, &p, &o, &s, [0.0; 4], &[render::Path { fill: v.clone(), ..Default::default() }]);
        c.data_mut().render.triangles(ctx as u64, &p, &o, &s, &v);
    })?;
    Ok(())
}

fn add_vars(l: &mut Linker<HostState>) -> Result<()> {
    fn read_simvar(c: &mut C<'_>, simvar: i32, unit: i32, index: u32) -> f64 {
        let st = c.data_mut();
        let name = st.simvar_ids.name(simvar).to_string();
        let unit = st.unit_ids.name(unit).to_string();
        *st.stats.simvars.entry(format!("{name}|{unit}")).or_default() += 1;
        st.sim.get(&name, &unit, index)
    }

    l.func_wrap("env", "get_aircraft_var_enum", |mut c: C<'_>, name: i32| -> i32 {
        hit(&mut c, "get_aircraft_var_enum");
        let n = cstr(&c, name);
        c.data_mut().simvar_ids.intern(&n)
    })?;
    l.func_wrap("env", "fsVarsGetAircraftVarId", |mut c: C<'_>, name: i32| -> i32 {
        hit(&mut c, "fsVarsGetAircraftVarId");
        let n = cstr(&c, name);
        c.data_mut().simvar_ids.intern(&n)
    })?;
    l.func_wrap("env", "get_units_enum", |mut c: C<'_>, name: i32| -> i32 {
        hit(&mut c, "get_units_enum");
        let n = cstr(&c, name);
        c.data_mut().unit_ids.intern(&n)
    })?;
    l.func_wrap("env", "fsVarsGetUnitId", |mut c: C<'_>, name: i32| -> i32 {
        hit(&mut c, "fsVarsGetUnitId");
        let n = cstr(&c, name);
        c.data_mut().unit_ids.intern(&n)
    })?;
    l.func_wrap("env", "aircraft_varget", |mut c: C<'_>, simvar: i32, unit: i32, index: i32| -> f64 {
        hit(&mut c, "aircraft_varget");
        let v = read_simvar(&mut c, simvar, unit, index as u32);
        let n = c.data().simvar_ids.name(simvar).to_string();
        trace_read(&mut c, "A", &format!("{n}:{index}"), v);
        v
    })?;
    // FsVarError fsVarsAircraftVarGet(FsSimVarId, FsUnitId, FsVarParamArray, double* result)
    // The param array arrives by pointer: {u32 size; FsVarParamVariant* array}.
    l.func_wrap("env", "fsVarsAircraftVarGet", |mut c: C<'_>, simvar: i32, unit: i32, params: i32, result: i32| -> i32 {
        hit(&mut c, "fsVarsAircraftVarGet");
        let size = rd_u32(&c, params);
        let index = if size > 0 {
            let arr = rd_u32(&c, params + 4) as i32;
            // FsVarParamVariant {u32 type; union{u32 int; char* str; u64 crc}} — value at +8 (8-aligned union).
            rd_u32(&c, arr + 8)
        } else {
            0
        };
        let v = read_simvar(&mut c, simvar, unit, index);
        write(&mut c, result, &v.to_le_bytes());
        0
    })?;

    l.func_wrap("env", "register_named_variable", |mut c: C<'_>, name: i32| -> i32 {
        hit(&mut c, "register_named_variable");
        let n = cstr(&c, name);
        c.data_mut().lvars.register(&n)
    })?;
    l.func_wrap("env", "fsVarsRegisterNamedVar", |mut c: C<'_>, name: i32| -> i32 {
        hit(&mut c, "fsVarsRegisterNamedVar");
        let n = cstr(&c, name);
        c.data_mut().lvars.register(&n)
    })?;
    l.func_wrap("env", "check_named_variable", |mut c: C<'_>, name: i32| -> i32 {
        hit(&mut c, "check_named_variable");
        let n = cstr(&c, name);
        c.data().lvars.lookup(&n).unwrap_or(-1)
    })?;
    l.func_wrap("env", "fsVarsGetRegisteredNamedVarId", |mut c: C<'_>, name: i32| -> i32 {
        hit(&mut c, "fsVarsGetRegisteredNamedVarId");
        let n = cstr(&c, name);
        c.data().lvars.lookup(&n).unwrap_or(-1)
    })?;
    l.func_wrap("env", "get_named_variable_value", |mut c: C<'_>, id: i32| -> f64 {
        hit(&mut c, "get_named_variable_value");
        let v = c.data().lvars.get(id);
        let n = c.data().lvars.name(id);
        trace_read(&mut c, "L", &n, v);
        v
    })?;
    l.func_wrap("env", "set_named_variable_value", |mut c: C<'_>, id: i32, v: f64| {
        hit(&mut c, "set_named_variable_value");
        trace_lvar(&mut c, id, v);
        c.data_mut().lvars.set(id, v);
    })?;
    l.func_wrap("env", "fsVarsNamedVarGet", |mut c: C<'_>, id: i32, _unit: i32, result: i32| {
        hit(&mut c, "fsVarsNamedVarGet");
        let v = c.data().lvars.get(id);
        write(&mut c, result, &v.to_le_bytes());
    })?;
    l.func_wrap("env", "fsVarsNamedVarSet", |mut c: C<'_>, id: i32, _unit: i32, v: f64| {
        hit(&mut c, "fsVarsNamedVarSet");
        trace_lvar(&mut c, id, v);
        c.data_mut().lvars.set(id, v);
    })?;

    l.func_wrap("env", "trigger_key_event", |mut c: C<'_>, id: i32, value: i32| -> i32 {
        hit(&mut c, "trigger_key_event");
        let st = c.data_mut();
        *st.stats.key_events.entry(id as u32).or_default() += 1;
        st.sim.key_event(id as u32, [value as u32, 0, 0, 0, 0]);
        st.world.post_key(id as u32, [value as u32, 0, 0, 0, 0]);
        1
    })?;
    l.func_wrap("env", "trigger_key_event_EX1", |mut c: C<'_>, id: i32, a: i32, b: i32, cc: i32, d: i32, e: i32| -> i32 {
        hit(&mut c, "trigger_key_event_EX1");
        let st = c.data_mut();
        *st.stats.key_events.entry(id as u32).or_default() += 1;
        st.sim.key_event(id as u32, [a as u32, b as u32, cc as u32, d as u32, e as u32]);
        st.world.post_key(id as u32, [a as u32, b as u32, cc as u32, d as u32, e as u32]);
        1
    })?;
    // void register_key_event_handler_EX1(GAUGE_KEY_EVENT_HANDLER_EX1 handler, PVOID userdata): the handler is
    // called for every key event any module or the simulator triggers.
    l.func_wrap("env", "register_key_event_handler_EX1", |mut c: C<'_>, handler: i32, userdata: i32| {
        hit(&mut c, "register_key_event_handler_EX1");
        let h = (handler as u32, userdata as u32);
        let st = c.data_mut();
        if !st.key_handlers.contains(&h) {
            st.key_handlers.push(h);
        }
    })?;
    l.func_wrap("env", "unregister_key_event_handler_EX1", |mut c: C<'_>, handler: i32, userdata: i32| {
        hit(&mut c, "unregister_key_event_handler_EX1");
        c.data_mut().key_handlers.retain(|h| *h != (handler as u32, userdata as u32));
    })?;
    // L:vars with a unit: MSFS converts from / to the unit; the A380X uses "number"-like units here.
    l.func_wrap("env", "get_named_variable_typed_value", |mut c: C<'_>, id: i32, _unit: i32| -> f64 {
        hit(&mut c, "get_named_variable_typed_value");
        c.data().lvars.get(id)
    })?;
    l.func_wrap("env", "set_named_variable_typed_value", |mut c: C<'_>, id: i32, v: f64, _unit: i32| {
        hit(&mut c, "set_named_variable_typed_value");
        trace_lvar(&mut c, id, v);
        c.data().lvars.set(id, v);
    })?;
    l.func_wrap("env", "unregister_all_named_vars", |mut c: C<'_>| {
        hit(&mut c, "unregister_all_named_vars");
    })?;
    // BOOL execute_calculator_code(PCSTRINGZ code, FLOAT64* f, SINT32* i, PCSTRINGZ* s): the whole MSFS RPN
    // language (rpn.rs), reads and writes (L:, A:, E:), K: events and H: events.
    l.func_wrap("env", "execute_calculator_code", |mut c: C<'_>, code: i32, f: i32, i: i32, s: i32| -> Result<i32> {
        hit(&mut c, "execute_calculator_code");
        let src = cstr(&c, code);
        let result = {
            let st = c.data_mut();
            *st.stats.calc_code.entry(src.clone()).or_default() += 1;
            let prog = match st.calc_cache.get(&src) {
                Some(p) => p.clone(),
                None => {
                    let p = std::sync::Arc::new(crate::rpn::compile(&src));
                    if st.calc_cache.len() < 4096 {
                        st.calc_cache.insert(src.clone(), p.clone());
                    }
                    p
                }
            };
            crate::rpn::run(&prog, &mut CalcEnv { st }, &[])
        };
        let num = result.as_ref().map_or(0.0, |v| v.num());
        write(&mut c, f, &num.to_le_bytes());
        write(&mut c, i, &(num as i32).to_le_bytes());
        let sp = match result {
            Some(crate::rpn::Val::S(t)) if s != 0 => {
                let p = guest_malloc(&mut c, t.len() as u32 + 1)?;
                let mut b = t.into_bytes();
                b.push(0);
                write(&mut c, p as i32, &b);
                p
            }
            _ => 0,
        };
        write(&mut c, s, &sp.to_le_bytes());
        Ok(1)
    })?;
    Ok(())
}

/// "(A:LIGHT POTENTIOMETER:17, Percent over 100)" → ('A', "LIGHT POTENTIOMETER:17", "Percent over 100")

/// A350_TRACE_LVARS=NAME1,NAME2: log value changes of these L:vars with the
/// WASM call stack, to find which system computes them.
fn trace_lvar(c: &mut C<'_>, id: i32, v: f64) {
    static NAMES: std::sync::OnceLock<Vec<String>> = std::sync::OnceLock::new();
    let names = NAMES.get_or_init(|| std::env::var("A350_TRACE_LVARS").map(|s| s.split(',').map(|x| x.trim().to_ascii_uppercase()).collect()).unwrap_or_default());
    if names.is_empty() {
        return;
    }
    let name = c.data().lvars.name(id).to_string();
    if !names.iter().any(|n| *n == name) {
        return;
    }
    let old = c.data().lvars.get(id);
    if (old - v).abs() < 1e-9 && c.data().lvars_traced.contains(&id) {
        return;
    }
    c.data_mut().lvars_traced.insert(id);
    let bt = wasmtime::WasmBacktrace::capture(&*c);
    let frames: Vec<String> = bt.frames().iter().take(6).map(|f| f.func_name().map(|n| n.to_string()).unwrap_or_else(|| format!("func#{}", f.func_index()))).collect();
    eprintln!("[lvar] {name}: {old} -> {v}  via {}", frames.join(" < "));
}


/// A350_TRACE_FN=ELEC::Update: log (once per variable) every L:var/simvar
/// read made while that function is on the WASM stack, with its value.
fn trace_read(c: &mut C<'_>, kind: &str, name: &str, v: f64) {
    static FN: std::sync::OnceLock<Option<String>> = std::sync::OnceLock::new();
    let Some(f) = FN.get_or_init(|| std::env::var("A350_TRACE_FN").ok()) else { return };
    let key = format!("{kind}:{name}");
    if c.data().reads_traced.contains(&key) {
        return;
    }
    let bt = wasmtime::WasmBacktrace::capture(&*c);
    let Some(depth) = bt.frames().iter().position(|fr| fr.func_name().is_some_and(|n| n.contains(f.as_str()))) else { return };
    let caller = bt.frames().first().and_then(|fr| fr.func_name()).unwrap_or("?").chars().take(70).collect::<String>();
    c.data_mut().reads_traced.insert(key.clone());
    eprintln!("[read] {key} = {v}   (depth {depth}, in {caller})");
}

pub(crate) fn parse_var_ref(code: &str) -> Option<(char, String, String)> {
    let inner = code.trim().strip_prefix('(')?.strip_suffix(')')?;
    if inner.contains('(') {
        return None;
    }
    let (var, unit) = inner.split_once(',').unwrap_or((inner, ""));
    let (kind, name) = var.trim().split_once(':')?;
    let kind = kind.trim().chars().next()?.to_ascii_uppercase();
    if !matches!(kind, 'A' | 'E' | 'L') || kind.to_string().len() != 1 {
        return None;
    }
    Some((kind, name.trim().to_string(), unit.trim().to_string()))
}

fn add_commbus(l: &mut Linker<HostState>) -> Result<()> {
    l.func_wrap("env", "fsCommBusRegister", |mut c: C<'_>, name: i32, callback: i32, ctx: i32| -> i32 {
        hit(&mut c, "fsCommBusRegister");
        let event = cstr(&c, name);
        let st = c.data_mut();
        st.stats.commbus_registered.insert(event.clone());
        st.commbus.push(CommBusListener { event, callback: callback as u32, ctx: ctx as u32 });
        1
    })?;
    l.func_wrap("env", "fsCommBusUnregister", |mut c: C<'_>, name: i32, callback: i32| -> i32 {
        hit(&mut c, "fsCommBusUnregister");
        let event = cstr(&c, name);
        let st = c.data_mut();
        let before = st.commbus.len();
        st.commbus.retain(|x| !(x.event == event && (callback == 0 || x.callback == callback as u32)));
        (before - st.commbus.len()) as i32
    })?;
    l.func_wrap("env", "fsCommBusUnregisterAll", |mut c: C<'_>| -> i32 {
        hit(&mut c, "fsCommBusUnregisterAll");
        let n = c.data().commbus.len();
        c.data_mut().commbus.clear();
        n as i32
    })?;
    // bool fsCommBusCall(const char* event, const char* buf, unsigned size, FsCommBusBroadcastFlags)
    // FsCommBusBroadcastFlags: JS=1, Wasm=2, WasmSelfCall=4, SimConnect=8 (Default=11).
    l.func_wrap("env", "fsCommBusCall", |mut c: C<'_>, name: i32, buf: i32, size: i32, flags: i32| -> i32 {
        hit(&mut c, "fsCommBusCall");
        let event = cstr(&c, name);
        let data = bytes(&c, buf, size.max(0) as usize);
        let st = c.data_mut();
        *st.stats.commbus_called.entry(event.clone()).or_default() += 1;
        if flags & 4 != 0 {
            let targets: Vec<(u32, u32)> = st.commbus.iter().filter(|l| l.event == event).map(|l| (l.callback, l.ctx)).collect();
            for (callback, ctx) in targets {
                st.pending.push(Pending::CommBus { callback, ctx, args: data.clone() });
            }
        }
        // Other modules (through the shared world), JS and SimConnect listeners.
        if flags & (1 | 2 | 8) != 0 {
            st.world.post_commbus(crate::world::CommBusMessage {
                event: event.clone(),
                data: data.clone(),
                from: st.instance,
                self_call: flags & 4 != 0,
                to_wasm: flags & 2 != 0,
                to_js: flags & 1 != 0,
            });
            st.commbus_outbox.push((event, data));
        }
        1
    })?;
    l.func_wrap("env", "fsFlowRegister", |mut c: C<'_>, _callback: i32, _ctx: i32| -> i32 {
        hit(&mut c, "fsFlowRegister");
        1
    })?;
    Ok(())
}

fn add_network(l: &mut Linker<HostState>) -> Result<()> {
    fn request(c: &mut C<'_>, kind: &'static str, url: i32, callback: i32, ctx: i32) -> i64 {
        hit(c, kind);
        let url = cstr(c, url);
        let st = c.data_mut();
        st.stats.http_urls.insert(format!("{kind} {url}"));
        st.next_http += 1;
        let id = st.next_http;
        let allowed = st.net_policy.allows(&url);
        st.http.insert(id, HttpRequest { url, data: None, guest_ptr: 0, done: !allowed });
        if !allowed {
            // Network is off (or the host isn't on the allow-list): fail the request.
            st.pending.push(Pending::Http { callback: callback as u32, ctx: ctx as u32, id, error: -1 });
        }
        id as i64
    }
    l.func_wrap("env", "fsNetworkHttpRequestGet", |mut c: C<'_>, url: i32, _param: i32, cb: i32, ctx: i32| -> i64 {
        request(&mut c, "fsNetworkHttpRequestGet", url, cb, ctx)
    })?;
    l.func_wrap("env", "fsNetworkHttpRequestPost", |mut c: C<'_>, url: i32, _param: i32, cb: i32, ctx: i32| -> i64 {
        request(&mut c, "fsNetworkHttpRequestPost", url, cb, ctx)
    })?;
    l.func_wrap("env", "fsNetworkHttpRequestGetDataSize", |mut c: C<'_>, id: i64| -> i32 {
        hit(&mut c, "fsNetworkHttpRequestGetDataSize");
        c.data().http.get(&(id as u64)).and_then(|r| r.data.as_ref()).map_or(0, |d| d.len() as i32)
    })?;
    l.func_wrap("env", "fsNetworkHttpRequestGetData", |mut c: C<'_>, id: i64| -> Result<i32> {
        hit(&mut c, "fsNetworkHttpRequestGetData");
        let Some(data) = c.data().http.get(&(id as u64)).and_then(|r| r.data.clone()) else { return Ok(0) };
        let p = guest_malloc(&mut c, data.len() as u32 + 1)?;
        write(&mut c, p as i32, &data);
        write(&mut c, p as i32 + data.len() as i32, &[0]);
        if let Some(r) = c.data_mut().http.get_mut(&(id as u64)) {
            r.guest_ptr = p;
        }
        Ok(p as i32)
    })?;
    l.func_wrap("env", "fsNetworkHttpCancelRequest", |mut c: C<'_>, id: i64| -> i32 {
        hit(&mut c, "fsNetworkHttpCancelRequest");
        c.data_mut().http.remove(&(id as u64)).is_some() as i32
    })?;
    Ok(())
}

fn add_io(l: &mut Linker<HostState>) -> Result<()> {
    // FsIOFile fsIOOpenRead(const char* path, FsIOOpenFlags, int byteOffset, int byteToRead,
    //                       FsIOFileReadCallback, void* pUserData)
    // The sim owns the read buffer; we allocate it in guest memory and pass it
    // to the callback, as MSFS does. byteToRead == -1 reads the whole file.
    fn read_into_guest(c: &mut C<'_>, file: u64, offset: i32, to_read: i32, out: Option<u32>, callback: i32, ctx: i32) -> Result<u32> {
        let Some(path) = c.data().io_files.get(&file).map(|f| f.path.clone()) else { return Ok(4) };
        let data = match std::fs::read(&path) {
            Ok(d) => d,
            Err(_) => {
                if let Some(f) = c.data_mut().io_files.get_mut(&file) {
                    f.error = 2;
                }
                return Ok(2);
            }
        };
        let start = (offset.max(0) as usize).min(data.len());
        let end = if to_read < 0 { data.len() } else { (start + to_read as usize).min(data.len()) };
        let chunk = &data[start..end];
        let buf = match out {
            Some(p) if p != 0 => p,
            _ => guest_malloc(c, chunk.len() as u32 + 1)?,
        };
        write(c, buf as i32, chunk);
        c.data_mut().pending.push(Pending::IoRead { callback: callback as u32, ctx: ctx as u32, file, buffer: buf, offset, read: chunk.len() as i32 });
        Ok(0)
    }
    l.func_wrap("env", "fsIOOpenRead", |mut c: C<'_>, path: i32, _flags: i32, offset: i32, to_read: i32, callback: i32, ctx: i32| -> Result<i64> {
        hit(&mut c, "fsIOOpenRead");
        let raw = cstr(&c, path);
        let Some((host, _)) = c.data().wasi.resolve_path(&raw) else {
            c.data_mut().stats.io_paths.insert(format!("fsIOOpenRead {raw}  -> not found"));
            return Ok(0);
        };
        if !host.is_file() {
            c.data_mut().stats.io_paths.insert(format!("fsIOOpenRead {raw}  -> not found"));
            return Ok(0);
        }
        c.data_mut().stats.io_paths.insert(format!("fsIOOpenRead {raw}"));
        let st = c.data_mut();
        st.next_io += 1;
        let id = st.next_io;
        st.io_files.insert(id, crate::state::IoFile { path: host, error: 0 });
        read_into_guest(&mut c, id, offset, to_read, None, callback, ctx)?;
        Ok(id as i64)
    })?;
    // FsIOErr fsIORead(FsIOFile, char* outBuffer, int byteOffset, int byteToRead, callback, void* pUserData)
    l.func_wrap("env", "fsIORead", |mut c: C<'_>, file: i64, out: i32, offset: i32, to_read: i32, callback: i32, ctx: i32| -> Result<i32> {
        hit(&mut c, "fsIORead");
        Ok(read_into_guest(&mut c, file as u64, offset, to_read, Some(out as u32), callback, ctx)? as i32)
    })?;
    l.func_wrap("env", "fsIOClose", |mut c: C<'_>, file: i64| -> i32 {
        hit(&mut c, "fsIOClose");
        if c.data_mut().io_files.remove(&(file as u64)).is_some() { 0 } else { 4 }
    })?;
    l.func_wrap("env", "fsIOGetLastError", |mut c: C<'_>, file: i64| -> i32 {
        hit(&mut c, "fsIOGetLastError");
        c.data().io_files.get(&(file as u64)).map_or(4, |f| f.error as i32)
    })?;
    l.func_wrap("env", "fsIOHasError", |mut c: C<'_>, file: i64| -> i32 {
        hit(&mut c, "fsIOHasError");
        c.data().io_files.get(&(file as u64)).is_none_or(|f| f.error != 0) as i32
    })?;
    Ok(())
}

fn add_simconnect(l: &mut Linker<HostState>) -> Result<()> {
    l.func_wrap("env", "SimConnect_Open", |mut c: C<'_>, ph: i32, name: i32, _hwnd: i32, _ue: i32, _ev: i64, _cfg: i32| -> i32 {
        hit(&mut c, "SimConnect_Open");
        let n = cstr(&c, name);
        write(&mut c, ph, &1u64.to_le_bytes());
        c.data_mut().simconnect.on_open(&n);
        c.data_mut().logf(format!("SimConnect_Open(\"{n}\")"));
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_Close", |mut c: C<'_>, _h: i64| -> i32 {
        hit(&mut c, "SimConnect_Close");
        c.data_mut().simconnect.open = false;
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_GetNextDispatch", |mut c: C<'_>, _h: i64, pp_data: i32, pcb: i32| -> Result<i32> {
        hit(&mut c, "SimConnect_GetNextDispatch");
        let Some(msg) = c.data_mut().simconnect.queue.pop_front() else { return Ok(E_FAIL) };
        let (mut ptr, cap) = c.data().simconnect.dispatch_buf;
        if cap < msg.len() as u32 {
            let size = (msg.len() as u32).max(4096).next_power_of_two();
            ptr = guest_malloc(&mut c, size)?;
            c.data_mut().simconnect.dispatch_buf = (ptr, size);
        }
        write(&mut c, ptr as i32, &msg);
        write(&mut c, pp_data, &ptr.to_le_bytes());
        write(&mut c, pcb, &(msg.len() as u32).to_le_bytes());
        Ok(S_OK)
    })?;
    l.func_wrap(
        "env",
        "SimConnect_AddToDataDefinition",
        |mut c: C<'_>, _h: i64, def: i32, name: i32, unit: i32, ty: i32, eps: f32, datum: i32| -> i32 {
            hit(&mut c, "SimConnect_AddToDataDefinition");
            let (name, unit) = (cstr(&c, name), cstr(&c, unit));
            let st = c.data_mut();
            st.stats.data_defs.insert(format!("{name}|{unit}|type{ty}"));
            let datum_id = if datum == -1 { st.simconnect.defs.get(&(def as u32)).map_or(0, |v| v.len() as u32) } else { datum as u32 };
            st.simconnect.add_datum(def as u32, Datum { name, unit, ty: ty as u32, epsilon: eps, datum_id });
            S_OK
        },
    )?;
    l.func_wrap(
        "env",
        "SimConnect_RequestDataOnSimObject",
        |mut c: C<'_>, _h: i64, req: i32, def: i32, obj: i32, period: i32, flags: i32, origin: i32, interval: i32, _limit: i32| -> i32 {
            hit(&mut c, "SimConnect_RequestDataOnSimObject");
            c.data_mut().simconnect.request_data(req as u32, def as u32, obj as u32, period as u32, flags as u32, origin as u32, interval as u32);
            S_OK
        },
    )?;
    l.func_wrap("env", "SimConnect_RequestDataOnSimObjectType", |mut c: C<'_>, _h: i64, req: i32, def: i32, _radius: i32, _ty: i32| -> i32 {
        hit(&mut c, "SimConnect_RequestDataOnSimObjectType");
        c.data_mut().simconnect.request_data(req as u32, def as u32, 0, 1, 0, 0, 0);
        S_OK
    })?;
    l.func_wrap(
        "env",
        "SimConnect_SetDataOnSimObject",
        |mut c: C<'_>, _h: i64, def: i32, _obj: i32, flags: i32, count: i32, unit_size: i32, data: i32| -> i32 {
            hit(&mut c, "SimConnect_SetDataOnSimObject");
            let Some(fields) = c.data().simconnect.defs.get(&(def as u32)).cloned() else { return E_FAIL };
            let tagged = flags & 2 != 0;
            let total = if count > 0 && unit_size > 0 { (count * unit_size) as usize } else { fields.iter().map(|d| d.size() + 4).sum() };
            let buf = bytes(&c, data, total);
            let mut off = 0usize;
            let mut writes = Vec::new();
            for (i, d) in fields.iter().enumerate() {
                let datum = if tagged {
                    let id = buf.get(off..off + 4).map(|b| u32::from_le_bytes(b.try_into().unwrap())).unwrap_or(0);
                    off += 4;
                    fields.iter().find(|f| f.datum_id == id).unwrap_or(d)
                } else {
                    d
                };
                if let Some(v) = buf.get(off..).and_then(|b| simconnect::decode_value(datum, b)) {
                    writes.push((datum.clone(), v));
                }
                off += datum.size();
                if tagged && off >= buf.len() || i > 4096 {
                    break;
                }
            }
            let st = c.data_mut();
            for (d, v) in writes {
                st.stats.simvar_writes.insert(format!("{}|{}", d.name, d.unit));
                if let Some(l) = d.name.strip_prefix("L:") {
                    st.lvars.set_by_name(l, v);
                    continue;
                }
                let base = simconnect::simvar_base(&d.name).to_string();
                st.sim.set(&base, &d.unit, simconnect::simvar_index(&d.name), v);
            }
            S_OK
        },
    )?;
    l.func_wrap("env", "SimConnect_MapClientEventToSimEvent", |mut c: C<'_>, _h: i64, id: i32, name: i32| -> i32 {
        hit(&mut c, "SimConnect_MapClientEventToSimEvent");
        let n = cstr(&c, name);
        let st = c.data_mut();
        st.stats.sim_events.insert(n.clone());
        if st.simconnect.masked_ids.contains(&(id as u32)) {
            st.world.add_mask(&n);
        }
        st.simconnect.client_events.insert(id as u32, n);
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_AddClientEventToNotificationGroup", |mut c: C<'_>, _h: i64, group: i32, id: i32, mask: i32| -> i32 {
        hit(&mut c, "SimConnect_AddClientEventToNotificationGroup");
        let st = c.data_mut();
        st.simconnect.event_groups.insert(id as u32, group as u32);
        if mask != 0 {
            st.simconnect.masked_ids.insert(id as u32);
            if let Some(n) = st.simconnect.client_events.get(&(id as u32)) {
                st.world.add_mask(n);
            }
        }
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_SetNotificationGroupPriority", |mut c: C<'_>, _h: i64, _g: i32, _p: i32| -> i32 {
        hit(&mut c, "SimConnect_SetNotificationGroupPriority");
        S_OK
    })?;
    l.func_wrap(
        "env",
        "SimConnect_MapInputEventToClientEvent_EX1",
        |mut c: C<'_>, _h: i64, _g: i32, def: i32, down: i32, _dv: i32, _up: i32, _uv: i32, _mask: i32| -> i32 {
            hit(&mut c, "SimConnect_MapInputEventToClientEvent_EX1");
            let d = cstr(&c, def);
            c.data_mut().stats.notes.insert(format!("input mapping '{d}' -> client event {down}"));
            S_OK
        },
    )?;
    l.func_wrap("env", "SimConnect_SetInputGroupState", |mut c: C<'_>, _h: i64, _g: i32, _s: i32| -> i32 {
        hit(&mut c, "SimConnect_SetInputGroupState");
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_SetInputGroupPriority", |mut c: C<'_>, _h: i64, _g: i32, _p: i32| -> i32 {
        hit(&mut c, "SimConnect_SetInputGroupPriority");
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_SubscribeToSystemEvent", |mut c: C<'_>, _h: i64, id: i32, name: i32| -> i32 {
        hit(&mut c, "SimConnect_SubscribeToSystemEvent");
        let n = cstr(&c, name);
        let st = c.data_mut();
        st.stats.system_events.insert(n.clone());
        st.simconnect.system_events.insert(id as u32, n);
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_UnsubscribeFromSystemEvent", |mut c: C<'_>, _h: i64, id: i32| -> i32 {
        hit(&mut c, "SimConnect_UnsubscribeFromSystemEvent");
        c.data_mut().simconnect.system_events.remove(&(id as u32));
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_CreateClientData", |mut c: C<'_>, _h: i64, id: i32, size: i32, _flags: i32| -> i32 {
        hit(&mut c, "SimConnect_CreateClientData");
        let st = c.data_mut();
        st.simconnect.client_data_sizes.insert(id as u32, size as u32);
        match st.simconnect.client_area(id as u32) {
            Some(name) => {
                st.world.create_area(&name, size.max(0) as usize);
                S_OK
            }
            None => E_FAIL,
        }
    })?;
    // SimConnect_AddToClientDataDefinition(h, DefineID, dwOffset, dwSizeOrType, fEpsilon, DatumID)
    // dwSizeOrType < 0: SIMCONNECT_CLIENTDATATYPE_INT8 (-1) .. FLOAT64 (-6); dwOffset -1: right after the previous.
    l.func_wrap("env", "SimConnect_AddToClientDataDefinition", |mut c: C<'_>, _h: i64, def: i32, off: i32, size: i32, _eps: f32, _id: i32| -> i32 {
        hit(&mut c, "SimConnect_AddToClientDataDefinition");
        let size = if size >= 0 { size as usize } else { [1usize, 2, 4, 8, 4, 8].get((-size - 1) as usize).copied().unwrap_or(8) };
        let entries = c.data_mut().simconnect.client_defs.entry(def as u32).or_default();
        let offset = if off < 0 { entries.last().map_or(0, |(o, s)| o + s) } else { off as usize };
        entries.push((offset, size));
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_ClearClientDataDefinition", |mut c: C<'_>, _h: i64, def: i32| -> i32 {
        hit(&mut c, "SimConnect_ClearClientDataDefinition");
        c.data_mut().simconnect.client_defs.remove(&(def as u32));
        S_OK
    })?;
    // SimConnect_RequestClientData(h, ClientDataID, RequestID, DefineID, Period, Flags, origin, interval, limit)
    l.func_wrap(
        "env",
        "SimConnect_RequestClientData",
        |mut c: C<'_>, _h: i64, cd: i32, req: i32, def: i32, period: i32, flags: i32, _origin: i32, interval: i32, _limit: i32| -> i32 {
            hit(&mut c, "SimConnect_RequestClientData");
            let st = c.data_mut();
            let Some(area) = st.simconnect.client_area(cd as u32) else { return E_FAIL };
            st.stats.client_data.insert(format!("{area} (requested)"));
            st.simconnect.request_client_data(area, req as u32, def as u32, period as u32, flags as u32, interval.max(0) as u32);
            S_OK
        },
    )?;
    // SimConnect_SetClientData(h, ClientDataID, DefineID, Flags, dwReserved, cbUnitSize, pDataSet)
    l.func_wrap(
        "env",
        "SimConnect_SetClientData",
        |mut c: C<'_>, _h: i64, cd: i32, def: i32, _flags: i32, _reserved: i32, size: i32, data: i32| -> i32 {
            hit(&mut c, "SimConnect_SetClientData");
            let buf = bytes(&c, data, size.max(0) as usize);
            let st = c.data_mut();
            let Some(area) = st.simconnect.client_area(cd as u32) else { return E_FAIL };
            let layout = st.simconnect.client_layout(def as u32);
            if layout.is_empty() {
                st.world.write_area(&area, 0, &buf);
            } else {
                let mut pos = 0usize;
                for (off, sz) in layout {
                    let end = (pos + sz).min(buf.len());
                    if pos >= end {
                        break;
                    }
                    st.world.write_area(&area, off, &buf[pos..end]);
                    pos = end;
                }
            }
            S_OK
        },
    )?;
    // SimConnect_TransmitClientEvent(h, ObjectID, EventID, dwData, GroupID, Flags): every module that mapped
    // the event's name receives it, and the simulator acts on sim events.
    l.func_wrap("env", "SimConnect_TransmitClientEvent", |mut c: C<'_>, _h: i64, _obj: i32, id: i32, data: i32, _group: i32, _flags: i32| -> i32 {
        hit(&mut c, "SimConnect_TransmitClientEvent");
        let st = c.data_mut();
        let Some(name) = st.simconnect.client_events.get(&(id as u32)).cloned() else { return E_FAIL };
        st.world.post_event_from(&name, [data as u32, 0, 0, 0, 0], false, st.instance);
        st.sim.sim_event(&name, data as u32);
        S_OK
    })?;
    l.func_wrap(
        "env",
        "SimConnect_TransmitClientEvent_EX1",
        |mut c: C<'_>, _h: i64, _obj: i32, id: i32, _group: i32, _flags: i32, d0: i32, d1: i32, d2: i32, d3: i32, d4: i32| -> i32 {
            hit(&mut c, "SimConnect_TransmitClientEvent_EX1");
            let st = c.data_mut();
            let Some(name) = st.simconnect.client_events.get(&(id as u32)).cloned() else { return E_FAIL };
            st.world.post_event_from(&name, [d0 as u32, d1 as u32, d2 as u32, d3 as u32, d4 as u32], true, st.instance);
            st.sim.sim_event_ex1(&name, [d0 as u32, d1 as u32, d2 as u32, d3 as u32, d4 as u32]);
            S_OK
        },
    )?;
    // SimConnect_CallDispatch(h, DispatchProc, pContext): every queued message through the module's
    // DispatchProc(SIMCONNECT_RECV* pData, DWORD cbData, void* pContext).
    l.func_wrap("env", "SimConnect_CallDispatch", |mut c: C<'_>, _h: i64, proc_: i32, ctx: i32| -> Result<i32> {
        hit(&mut c, "SimConnect_CallDispatch");
        let first = c.data().simconnect.dispatch_proc != Some((proc_ as u32, ctx as u32));
        c.data_mut().simconnect.dispatch_proc = Some((proc_ as u32, ctx as u32));
        // Registering (the first call, often from inside the guest's own executor) dispatches nothing: the
        // messages arrive with the next frame, as in MSFS. Later calls (modules that poll) get them at once.
        if first || c.data().simconnect.dispatching {
            return Ok(S_OK);
        }
        c.data_mut().simconnect.dispatching = true;
        let r = dispatch_all(&mut c, proc_, ctx);
        c.data_mut().simconnect.dispatching = false;
        r?;
        Ok(S_OK)
    })?;
    fn dispatch_all(c: &mut C<'_>, proc_: i32, ctx: i32) -> Result<()> {

        for _ in 0..4096 {
            let Some(msg) = c.data_mut().simconnect.queue.pop_front() else { break };
            let ptr = guest_malloc(c, msg.len() as u32)?;
            write(c, ptr as i32, &msg);
            let r = call_table(c, proc_ as u32, &[Val::I32(ptr as i32), Val::I32(msg.len() as i32), Val::I32(ctx)]);
            if let Some(free) = c.get_export("free").and_then(|e| e.into_func()) {
                let mut out = [];
                let _ = free.call(&mut *c, &[Val::I32(ptr as i32)], &mut out);
            }
            r?;
        }
        Ok(())
    }
    l.func_wrap("env", "SimConnect_MapClientDataNameToID", |mut c: C<'_>, _h: i64, name: i32, id: i32| -> i32 {
        hit(&mut c, "SimConnect_MapClientDataNameToID");
        let n = cstr(&c, name);
        let st = c.data_mut();
        st.stats.client_data.insert(n.clone());
        st.simconnect.client_data_ids.insert(n, id as u32);
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_RequestFacilitiesList_EX1", |mut c: C<'_>, _h: i64, ty: i32, req: i32| -> i32 {
        hit(&mut c, "SimConnect_RequestFacilitiesList_EX1");
        c.data_mut().stats.notes.insert(format!("facilities list type {ty} (request {req})"));
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_AddToFacilityDefinition", |mut c: C<'_>, _h: i64, def: i32, field: i32| -> i32 {
        hit(&mut c, "SimConnect_AddToFacilityDefinition");
        let f = cstr(&c, field);
        c.data_mut().simconnect.facility_defs.entry(def as u32).or_default().push(f);
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_RequestFacilityData", |mut c: C<'_>, _h: i64, def: i32, req: i32, icao: i32, region: i32| -> i32 {
        hit(&mut c, "SimConnect_RequestFacilityData");
        let (i, r) = (cstr(&c, icao), cstr(&c, region));
        c.data_mut().stats.notes.insert(format!("facility data def {def} req {req} '{i}' '{r}'"));
        S_OK
    })?;
    l.func_wrap(
        "env",
        "SimConnect_RequestFacilityData_EX1",
        |mut c: C<'_>, _h: i64, def: i32, req: i32, icao: i32, region: i32, ty: i32| -> i32 {
            hit(&mut c, "SimConnect_RequestFacilityData_EX1");
            let (i, r) = (cstr(&c, icao), cstr(&c, region));
            c.data_mut().stats.notes.insert(format!("facility data EX1 def {def} req {req} '{i}' '{r}' type {ty}"));
            S_OK
        },
    )?;
    l.func_wrap("env", "SimConnect_UnsubscribeToFacilities", |mut c: C<'_>, _h: i64, _ty: i32| -> i32 {
        hit(&mut c, "SimConnect_UnsubscribeToFacilities");
        S_OK
    })?;
    l.func_wrap("env", "SimConnect_GetLastSentPacketID", |mut c: C<'_>, _h: i64, p: i32| -> i32 {
        hit(&mut c, "SimConnect_GetLastSentPacketID");
        let st = c.data_mut();
        st.simconnect.packet_id += 1;
        let id = st.simconnect.packet_id;
        write(&mut c, p, &id.to_le_bytes());
        S_OK
    })?;
    Ok(())
}

fn add_mapview(l: &mut Linker<HostState>) -> Result<()> {
    l.func_wrap("env", "fsMapViewCreate", |mut c: C<'_>, _ctx: i64, _w: i32, _h: i32, _flags: i32| -> i32 {
        hit(&mut c, "fsMapViewCreate");
        // MapView renders terrain/weather radar images; not emulated yet, so
        // hand out an id the module can keep using.
        1
    })?;
    macro_rules! ok3 {
        ($($name:literal),*) => {$(
            l.func_wrap("env", $name, |mut c: C<'_>, _ctx: i64, _id: i32, _v: i32| -> i32 { hit(&mut c, $name); 1 })?;
        )*};
    }
    ok3!(
        "fsMapViewSetVisibility",
        "fsMapViewSetViewMode",
        "fsMapViewSet3D",
        "fsMapViewSet2DViewFollowMode",
        "fsMapViewSetWeatherRadarVisibility",
        "fsMapViewSetBackgroundColor",
        "fsMapViewSetWeatherRadarMode",
        "fsMapViewSet3DViewOrientation"
    );
    l.func_wrap("env", "fsMapViewDelete", |mut c: C<'_>, _ctx: i64, _id: i32| -> i32 {
        hit(&mut c, "fsMapViewDelete");
        1
    })?;
    l.func_wrap("env", "fsMapViewSet2DViewRadiusInMeters", |mut c: C<'_>, _ctx: i64, _id: i32, _r: f32| -> i32 {
        hit(&mut c, "fsMapViewSet2DViewRadiusInMeters");
        1
    })?;
    l.func_wrap("env", "fsMapViewSetWeatherRadarConeAngleInRadians", |mut c: C<'_>, _ctx: i64, _id: i32, _a: f32| -> i32 {
        hit(&mut c, "fsMapViewSetWeatherRadarConeAngleInRadians");
        1
    })?;
    l.func_wrap("env", "fsMapViewSetWeatherRadarRainColors", |mut c: C<'_>, _ctx: i64, _id: i32, _a: i32, _b: i32| -> i32 {
        hit(&mut c, "fsMapViewSetWeatherRadarRainColors");
        1
    })?;
    l.func_wrap("env", "fsMapViewSetAltitudeColorList", |mut c: C<'_>, _ctx: i64, _id: i32, _a: i32, _b: i32| -> i32 {
        hit(&mut c, "fsMapViewSetAltitudeColorList");
        1
    })?;
    l.func_wrap("env", "fsMapViewSetAltitudeRangeInFeet", |mut c: C<'_>, _ctx: i64, _id: i32, _lo: f64, _hi: f64| -> i32 {
        hit(&mut c, "fsMapViewSetAltitudeRangeInFeet");
        1
    })?;
    Ok(())
}

/// A350_TRACE_CLIP=N: print the first N clip-related render calls (MSFS clip extension).
fn clip_trace(c: &mut C<'_>, ctx: i64, what: &str, s: &render::Scissor, p: &render::Paint, b: [f32; 4]) {
    static LEFT: std::sync::atomic::AtomicI64 = std::sync::atomic::AtomicI64::new(-1);
    if LEFT.load(std::sync::atomic::Ordering::Relaxed) == -1 {
        let n = std::env::var("A350_TRACE_CLIP").ok().and_then(|v| v.parse().ok()).unwrap_or(0);
        LEFT.store(n, std::sync::atomic::Ordering::Relaxed);
    }
    if LEFT.fetch_sub(1, std::sync::atomic::Ordering::Relaxed) <= 0 {
        return;
    }
    let name = c.data().gauge_names.get(&(ctx as u64)).cloned().unwrap_or_default();
    eprintln!("[clip] {name} {what} used={} set={} mode={} color={:?} image={} bounds={:?} ext={:?}", s.used, s.set, s.mode, p.inner, p.image, b, s.extent);
}

/// A350_TRACE_FILL=GAUGE: print fills of that gauge covering > 50k px (paint, blend, scissor).
fn fill_trace(c: &mut C<'_>, ctx: i64, p: &render::Paint, o: &render::Composite, s: &render::Scissor, b: [f32; 4], ps: &[render::Path]) {
    static WANT: std::sync::OnceLock<Option<String>> = std::sync::OnceLock::new();
    let Some(want) = WANT.get_or_init(|| std::env::var("A350_TRACE_FILL").ok()) else { return };
    let name = c.data().gauge_names.get(&(ctx as u64)).cloned().unwrap_or_default();
    let (mut x0, mut y0, mut x1, mut y1) = (f32::MAX, f32::MAX, f32::MIN, f32::MIN);
    for v in ps.iter().flat_map(|x| x.fill.iter().chain(x.stroke.iter())) {
        x0 = x0.min(v[0]);
        y0 = y0.min(v[1]);
        x1 = x1.max(v[0]);
        y1 = y1.max(v[1]);
    }
    let _ = b;
    let b = [x0, y0, x1, y1];
    let min_area: f32 = std::env::var("A350_TRACE_FILL_MIN").ok().and_then(|v| v.parse().ok()).unwrap_or(50_000.0);
    if !name.contains(want.as_str()) || (x1 - x0) * (y1 - y0) < min_area {
        return;
    }
    eprintln!(
        "[fill] {name} bounds={:?} inner={:?} outer={:?} image={} op=[{},{},{},{}] scissor_ext={:?} paths={} convex={} fillverts={}",
        b.map(|v| v.round()), p.inner, p.outer, p.image, o.src_rgb, o.dst_rgb, o.src_alpha, o.dst_alpha, s.extent, ps.len(), ps.iter().all(|x| x.convex), ps.iter().map(|x| x.fill.len()).sum::<usize>()
    );
}
