//! MSFS `fsRender*` imports. NanoVG itself is compiled into the WASM; these
//! are its `NVGparams` backend callbacks (renderFill, renderStroke, ...), so
//! a backend is essentially a port of `nanovg_gl.h`.
//!
//! Struct layouts are upstream NanoVG compiled for wasm32 (4-byte pointers).

use std::collections::HashMap;

pub const NVG_TEXTURE_ALPHA: i32 = 0x01;
pub const NVG_TEXTURE_RGBA: i32 = 0x02;

#[derive(Clone, Copy, Debug, Default)]
pub struct Paint {
    pub xform: [f32; 6],
    pub extent: [f32; 2],
    pub radius: f32,
    pub feather: f32,
    pub inner: [f32; 4],
    pub outer: [f32; 4],
    pub image: i32,
}

/// FsScissor = NVGscissor + MSFS clip extras {bool use; bool set; FsClipMode mode}.
#[derive(Clone, Copy, Debug, Default)]
pub struct Scissor {
    pub xform: [f32; 6],
    pub extent: [f32; 2],
    pub used: bool,
    pub set: bool,
    /// REPLACE=0, INTERSECT=1, UNION=2, XOR=3, EXCLUDE=4, COMPLEMENT=5
    pub mode: i32,
}

/// NVGcompositeOperationState: glBlendFuncSeparate factors as NVGblendFactor bits.
#[derive(Clone, Copy, Debug, Default)]
pub struct Composite {
    pub src_rgb: i32,
    pub dst_rgb: i32,
    pub src_alpha: i32,
    pub dst_alpha: i32,
}

/// One NVGpath with its vertex arrays copied out of guest memory.
/// Vertices are NVGvertex {x, y, u, v}.
#[derive(Clone, Debug, Default)]
pub struct Path {
    pub fill: Vec<[f32; 4]>,
    pub stroke: Vec<[f32; 4]>,
    pub closed: bool,
    pub convex: bool,
    pub winding: i32,
}

pub trait RenderBackend: Send {
    fn create(&mut self, ctx: u64) -> bool;
    fn create_texture(&mut self, ctx: u64, ty: i32, w: i32, h: i32, flags: i32, data: Option<&[u8]>) -> i32;
    fn delete_texture(&mut self, ctx: u64, image: i32) -> bool;
    /// `data` is the whole image (NanoVG passes the full buffer, not the sub-rect).
    fn update_texture(&mut self, ctx: u64, image: i32, x: i32, y: i32, w: i32, h: i32, data: &[u8]) -> bool;
    fn texture_size(&self, ctx: u64, image: i32) -> Option<(i32, i32)>;
    fn viewport(&mut self, ctx: u64, width: f32, height: f32, device_pixel_ratio: f32);
    fn cancel(&mut self, ctx: u64);
    fn flush(&mut self, ctx: u64);
    #[allow(clippy::too_many_arguments)]
    fn fill(&mut self, ctx: u64, paint: &Paint, op: &Composite, scissor: &Scissor, fringe: f32, bounds: [f32; 4], paths: &[Path]);
    #[allow(clippy::too_many_arguments)]
    fn stroke(&mut self, ctx: u64, paint: &Paint, op: &Composite, scissor: &Scissor, fringe: f32, width: f32, paths: &[Path]);
    fn triangles(&mut self, ctx: u64, paint: &Paint, op: &Composite, scissor: &Scissor, verts: &[[f32; 4]]);
    fn clear_stencil(&mut self, ctx: u64);
    fn delete(&mut self, ctx: u64);
}

pub fn bytes_per_pixel(ty: i32) -> usize {
    if ty == NVG_TEXTURE_RGBA { 4 } else { 1 }
}

/// Keeps texture bookkeeping and counts draw calls; draws nothing.
#[derive(Default)]
pub struct NullRender {
    next_tex: i32,
    textures: HashMap<i32, (i32, i32, i32)>,
    pub fills: u64,
    pub strokes: u64,
    pub triangles: u64,
    pub vertices: u64,
    pub flushes: u64,
}

impl RenderBackend for NullRender {
    fn create(&mut self, _: u64) -> bool {
        true
    }
    fn create_texture(&mut self, _: u64, ty: i32, w: i32, h: i32, _: i32, _: Option<&[u8]>) -> i32 {
        self.next_tex += 1;
        self.textures.insert(self.next_tex, (ty, w, h));
        self.next_tex
    }
    fn delete_texture(&mut self, _: u64, image: i32) -> bool {
        self.textures.remove(&image).is_some()
    }
    fn update_texture(&mut self, _: u64, image: i32, _: i32, _: i32, _: i32, _: i32, _: &[u8]) -> bool {
        self.textures.contains_key(&image)
    }
    fn texture_size(&self, _: u64, image: i32) -> Option<(i32, i32)> {
        self.textures.get(&image).map(|&(_, w, h)| (w, h))
    }
    fn viewport(&mut self, _: u64, _: f32, _: f32, _: f32) {}
    fn cancel(&mut self, _: u64) {}
    fn flush(&mut self, _: u64) {
        self.flushes += 1;
    }
    fn fill(&mut self, _: u64, _: &Paint, _: &Composite, _: &Scissor, _: f32, _: [f32; 4], paths: &[Path]) {
        self.fills += 1;
        self.vertices += paths.iter().map(|p| (p.fill.len() + p.stroke.len()) as u64).sum::<u64>();
    }
    fn stroke(&mut self, _: u64, _: &Paint, _: &Composite, _: &Scissor, _: f32, _: f32, paths: &[Path]) {
        self.strokes += 1;
        self.vertices += paths.iter().map(|p| p.stroke.len() as u64).sum::<u64>();
    }
    fn triangles(&mut self, _: u64, _: &Paint, _: &Composite, _: &Scissor, verts: &[[f32; 4]]) {
        self.triangles += 1;
        self.vertices += verts.len() as u64;
    }
    fn clear_stencil(&mut self, _: u64) {}
    fn delete(&mut self, _: u64) {}
}

// ---- guest memory decoding -------------------------------------------------

fn f32_at(m: &[u8], off: usize) -> f32 {
    m.get(off..off + 4).map(|b| f32::from_le_bytes(b.try_into().unwrap())).unwrap_or(0.0)
}
fn i32_at(m: &[u8], off: usize) -> i32 {
    m.get(off..off + 4).map(|b| i32::from_le_bytes(b.try_into().unwrap())).unwrap_or(0)
}

pub fn read_paint(m: &[u8], p: u32) -> Paint {
    let p = p as usize;
    let mut out = Paint::default();
    for i in 0..6 {
        out.xform[i] = f32_at(m, p + i * 4);
    }
    out.extent = [f32_at(m, p + 24), f32_at(m, p + 28)];
    out.radius = f32_at(m, p + 32);
    out.feather = f32_at(m, p + 36);
    for i in 0..4 {
        out.inner[i] = f32_at(m, p + 40 + i * 4);
        out.outer[i] = f32_at(m, p + 56 + i * 4);
    }
    out.image = i32_at(m, p + 72);
    out
}

pub fn read_scissor(m: &[u8], p: u32) -> Scissor {
    let p = p as usize;
    let mut out = Scissor::default();
    for i in 0..6 {
        out.xform[i] = f32_at(m, p + i * 4);
    }
    out.extent = [f32_at(m, p + 24), f32_at(m, p + 28)];
    out.used = m.get(p + 32).copied().unwrap_or(0) != 0;
    out.set = m.get(p + 33).copied().unwrap_or(0) != 0;
    out.mode = i32_at(m, p + 36);
    out
}

pub fn read_composite(m: &[u8], p: u32) -> Composite {
    let p = p as usize;
    Composite { src_rgb: i32_at(m, p), dst_rgb: i32_at(m, p + 4), src_alpha: i32_at(m, p + 8), dst_alpha: i32_at(m, p + 12) }
}

pub fn read_vertices(m: &[u8], p: u32, n: i32) -> Vec<[f32; 4]> {
    let n = n.clamp(0, 1 << 22) as usize;
    let p = p as usize;
    if p == 0 || p + n * 16 > m.len() {
        return Vec::new();
    }
    (0..n)
        .map(|i| {
            let o = p + i * 16;
            [f32_at(m, o), f32_at(m, o + 4), f32_at(m, o + 8), f32_at(m, o + 12)]
        })
        .collect()
}

/// NVGpath (wasm32): first, count, closed(u8+pad), nbevel, fill*, nfill,
/// stroke*, nstroke, winding, convex = 40 bytes.
pub fn read_paths(m: &[u8], p: u32, n: i32) -> Vec<Path> {
    let n = n.clamp(0, 1 << 16) as usize;
    (0..n)
        .map(|i| {
            let o = p as usize + i * 40;
            Path {
                closed: m.get(o + 8).copied().unwrap_or(0) != 0,
                fill: read_vertices(m, i32_at(m, o + 16) as u32, i32_at(m, o + 20)),
                stroke: read_vertices(m, i32_at(m, o + 24) as u32, i32_at(m, o + 28)),
                winding: i32_at(m, o + 32),
                convex: i32_at(m, o + 36) != 0,
            }
        })
        .collect()
}
