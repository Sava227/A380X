//! CPU renderer for the NanoVG backend calls (`fsRender*`).
//!
//! Mirrors `nanovg_gl.h`: paths arrive pre-tessellated by NanoVG inside the
//! WASM, so the backend rasterises triangle fans with nonzero winding (the
//! GL stencil pass), anti-aliased fringe/stroke strips (alpha from the
//! strip's u/v) and textured triangles (text). Paints (solid, gradient,
//! image) are evaluated per pixel, clipped by the scissor and blended with
//! the composite factors in premultiplied 8-bit RGBA.
//!
//! [`ThreadedRaster`] is the backend the host uses: the WASM's draw calls
//! only record commands; each gauge context gets a worker thread that
//! rasterises completed frames and publishes the newest image.

use std::collections::HashMap;
use std::sync::{Arc, Mutex};

use crate::render::{Composite, NVG_TEXTURE_RGBA, Paint, Path, RenderBackend, Scissor};

const IMAGE_REPEATX: i32 = 1 << 1;
const IMAGE_REPEATY: i32 = 1 << 2;
const IMAGE_FLIPY: i32 = 1 << 3;
const IMAGE_PREMULTIPLIED: i32 = 1 << 4;
const IMAGE_NEAREST: i32 = 1 << 5;

struct Texture {
    ty: i32,
    w: i32,
    h: i32,
    flags: i32,
    data: Vec<u8>,
}

/// A finished frame: premultiplied RGBA8, row 0 at the top.
#[derive(Clone)]
pub struct Image {
    pub width: usize,
    pub height: usize,
    pub rgba: Vec<u8>,
    pub frame: u64,
    /// `(base, y0, y1)`: only rows y0..y1 differ from frame `base` of the same
    /// source, so a consumer that holds `base` can upload just those rows.
    /// None: treat every row as changed.
    pub dirty: Option<(u64, usize, usize)>,
}

impl Image {
    pub fn new(width: usize, height: usize, rgba: Vec<u8>, frame: u64) -> Image {
        Image { width, height, rgba, frame, dirty: None }
    }
    /// Composited over black (what the screen shows), RGB8.
    pub fn to_rgb8_on_black(&self) -> Vec<u8> {
        self.rgba.chunks_exact(4).flat_map(|p| [p[0], p[1], p[2]]).collect()
    }
    pub fn lit_pixels(&self) -> usize {
        self.rgba.chunks_exact(4).filter(|p| p[0] as u32 + p[1] as u32 + p[2] as u32 > 5).count()
    }
}

// ---- math ----------------------------------------------------------------------

fn inverse(t: &[f32; 6]) -> [f32; 6] {
    let det = t[0] as f64 * t[3] as f64 - t[2] as f64 * t[1] as f64;
    if det.abs() < 1e-12 {
        return [1.0, 0.0, 0.0, 1.0, 0.0, 0.0];
    }
    let inv = 1.0 / det;
    [
        (t[3] as f64 * inv) as f32,
        (-t[1] as f64 * inv) as f32,
        (-t[2] as f64 * inv) as f32,
        (t[0] as f64 * inv) as f32,
        ((t[2] as f64 * t[5] as f64 - t[3] as f64 * t[4] as f64) * inv) as f32,
        ((t[1] as f64 * t[4] as f64 - t[0] as f64 * t[5] as f64) * inv) as f32,
    ]
}

#[inline]
fn apply(t: &[f32; 6], x: f32, y: f32) -> (f32, f32) {
    (x * t[0] + y * t[2] + t[4], x * t[1] + y * t[3] + t[5])
}

#[inline]
fn lerp4(a: [f32; 4], b: [f32; 4], t: f32) -> [f32; 4] {
    [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t, a[3] + (b[3] - a[3]) * t]
}

#[inline]
fn premul(c: [f32; 4]) -> [f32; 4] {
    [c[0] * c[3], c[1] * c[3], c[2] * c[3], c[3]]
}

fn sample(t: &Texture, mut u: f32, mut v: f32) -> [f32; 4] {
    if t.flags & IMAGE_FLIPY != 0 {
        v = 1.0 - v;
    }
    let wrap = |c: f32, repeat: bool| if repeat { c - c.floor() } else { c.clamp(0.0, 1.0) };
    u = wrap(u, t.flags & IMAGE_REPEATX != 0);
    v = wrap(v, t.flags & IMAGE_REPEATY != 0);
    let (w, h) = (t.w.max(1) as usize, t.h.max(1) as usize);
    let rgba = t.ty == NVG_TEXTURE_RGBA;
    // Fast path: the font atlas (alpha texture, bilinear) behind every glyph.
    if !rgba && t.flags & IMAGE_NEAREST == 0 && t.data.len() >= w * h {
        let fx = (u * w as f32 - 0.5).max(0.0);
        let fy = (v * h as f32 - 0.5).max(0.0);
        let (x0, y0) = ((fx as usize).min(w - 1), (fy as usize).min(h - 1));
        let (x1, y1) = ((x0 + 1).min(w - 1), (y0 + 1).min(h - 1));
        let (ax, ay) = (fx - x0 as f32, fy - y0 as f32);
        let d = &t.data;
        let (r0, r1) = (y0 * w, y1 * w);
        let top = d[r0 + x0] as f32 + (d[r0 + x1] as f32 - d[r0 + x0] as f32) * ax;
        let bot = d[r1 + x0] as f32 + (d[r1 + x1] as f32 - d[r1 + x0] as f32) * ax;
        let a = (top + (bot - top) * ay) * (1.0 / 255.0);
        return [a, a, a, a];
    }
    let pre = t.flags & IMAGE_PREMULTIPLIED != 0;
    // Fast path: bilinear RGBA (rotated / scaled images such as the ND compass rose).
    if rgba && t.flags & IMAGE_NEAREST == 0 && t.data.len() >= w * h * 4 {
        let fx = (u * w as f32 - 0.5).max(0.0);
        let fy = (v * h as f32 - 0.5).max(0.0);
        let (x0, y0) = ((fx as usize).min(w - 1), (fy as usize).min(h - 1));
        let (x1, y1) = ((x0 + 1).min(w - 1), (y0 + 1).min(h - 1));
        let (ax, ay) = (fx - x0 as f32, fy - y0 as f32);
        let d = &t.data;
        let (o00, o10, o01, o11) = ((y0 * w + x0) * 4, (y0 * w + x1) * 4, (y1 * w + x0) * 4, (y1 * w + x1) * 4);
        // Skip the maths for fully transparent neighbourhoods (most of an overlay image).
        if d[o00 + 3] == 0 && d[o10 + 3] == 0 && d[o01 + 3] == 0 && d[o11 + 3] == 0 {
            return [0.0; 4];
        }
        let px = |o: usize| -> [f32; 4] {
            let a = d[o + 3] as f32 * (1.0 / 255.0);
            let k = if pre { 1.0 / 255.0 } else { a * (1.0 / 255.0) };
            [d[o] as f32 * k, d[o + 1] as f32 * k, d[o + 2] as f32 * k, a]
        };
        let top = lerp4(px(o00), px(o10), ax);
        let bot = lerp4(px(o01), px(o11), ax);
        return lerp4(top, bot, ay);
    }
    let texel = |x: usize, y: usize| -> [f32; 4] {
        let (x, y) = (x.min(w - 1), y.min(h - 1));
        if rgba {
            let o = (y * w + x) * 4;
            let Some(p) = t.data.get(o..o + 4) else { return [0.0; 4] };
            let a = p[3] as f32 * (1.0 / 255.0);
            let c = [p[0] as f32 * (1.0 / 255.0), p[1] as f32 * (1.0 / 255.0), p[2] as f32 * (1.0 / 255.0), a];
            if pre { c } else { [c[0] * a, c[1] * a, c[2] * a, a] }
        } else {
            let a = t.data.get(y * w + x).copied().unwrap_or(0) as f32 * (1.0 / 255.0);
            [a, a, a, a]
        }
    };
    if t.flags & IMAGE_NEAREST != 0 {
        return texel((u * w as f32) as usize, (v * h as f32) as usize);
    }
    let fx = (u * w as f32 - 0.5).max(0.0);
    let fy = (v * h as f32 - 0.5).max(0.0);
    let (x0, y0) = (fx as usize, fy as usize);
    let (ax, ay) = (fx - x0 as f32, fy - y0 as f32);
    let top = lerp4(texel(x0, y0), texel(x0 + 1, y0), ax);
    let bot = lerp4(texel(x0, y0 + 1), texel(x0 + 1, y0 + 1), ax);
    lerp4(top, bot, ay)
}

// ---- shading ---------------------------------------------------------------------

enum PaintKind {
    Solid([f32; 4]),
    Gradient,
    Image,
}

struct Shader<'a> {
    kind: PaintKind,
    inv_paint: [f32; 6],
    extent: [f32; 2],
    radius: f32,
    feather: f32,
    inner: [f32; 4],
    outer: [f32; 4],
    tex: Option<&'a Texture>,
    scissor: Option<([f32; 6], [f32; 2], [f32; 2])>,
    stroke_mult: f32,
    blend: [i32; 4],
}

impl<'a> Shader<'a> {
    fn new(p: &Paint, s: &Scissor, op: &Composite, fringe: f32, width: f32, tex: Option<&'a Texture>) -> Self {
        let scissor = if s.extent[0] < -0.5 || s.extent[1] < -0.5 {
            None
        } else {
            let f = fringe.max(1e-3);
            let sx = (s.xform[0] * s.xform[0] + s.xform[2] * s.xform[2]).sqrt() / f;
            let sy = (s.xform[1] * s.xform[1] + s.xform[3] * s.xform[3]).sqrt() / f;
            Some((inverse(&s.xform), s.extent, [sx, sy]))
        };
        let (inner, outer) = (premul(p.inner), premul(p.outer));
        let kind = if tex.is_some() {
            PaintKind::Image
        } else if inner == outer {
            PaintKind::Solid(inner)
        } else {
            PaintKind::Gradient
        };
        Shader {
            kind,
            inv_paint: inverse(&p.xform),
            extent: p.extent,
            radius: p.radius,
            feather: p.feather,
            inner,
            outer,
            tex,
            scissor,
            stroke_mult: (width * 0.5 + fringe * 0.5) / fringe.max(1e-3),
            blend: [op.src_rgb, op.dst_rgb, op.src_alpha, op.dst_alpha],
        }
    }

    #[inline]
    fn scissor(&self, x: f32, y: f32) -> f32 {
        match &self.scissor {
            None => 1.0,
            Some((inv, ext, scale)) => {
                let (sx, sy) = apply(inv, x, y);
                let mx = (0.5 - (sx.abs() - ext[0]) * scale[0]).clamp(0.0, 1.0);
                let my = (0.5 - (sy.abs() - ext[1]) * scale[1]).clamp(0.0, 1.0);
                mx * my
            }
        }
    }

    #[inline]
    fn paint(&self, x: f32, y: f32) -> [f32; 4] {
        match self.kind {
            PaintKind::Solid(c) => c,
            PaintKind::Image => {
                let (px, py) = apply(&self.inv_paint, x, y);
                let c = sample(self.tex.unwrap(), px / self.extent[0].max(1e-6), py / self.extent[1].max(1e-6));
                [c[0] * self.inner[0], c[1] * self.inner[1], c[2] * self.inner[2], c[3] * self.inner[3]]
            }
            PaintKind::Gradient => {
                let (px, py) = apply(&self.inv_paint, x, y);
                let ex = self.extent[0] - self.radius;
                let ey = self.extent[1] - self.radius;
                let dx = px.abs() - ex;
                let dy = py.abs() - ey;
                let d = dx.max(dy).min(0.0) + (dx.max(0.0).powi(2) + dy.max(0.0).powi(2)).sqrt() - self.radius;
                let t = ((d + self.feather * 0.5) / self.feather.max(1e-6)).clamp(0.0, 1.0);
                lerp4(self.inner, self.outer, t)
            }
        }
    }
}

fn factor(f: i32, src: [f32; 4], dst: [f32; 4], ch: usize) -> f32 {
    match f {
        1 => 0.0,
        2 => 1.0,
        4 => src[ch],
        8 => 1.0 - src[ch],
        16 => dst[ch],
        32 => 1.0 - dst[ch],
        64 => src[3],
        128 => 1.0 - src[3],
        256 => dst[3],
        512 => 1.0 - dst[3],
        1024 => src[3].min(1.0 - dst[3]),
        _ => 1.0,
    }
}

#[inline]
fn blend(px: &mut [u8], src: [f32; 4], b: &[i32; 4]) {
    if b == &[2, 128, 2, 128] {
        // Source-over, premultiplied: d = s + d * (1 - sa).
        let k = 1.0 - src[3];
        for c in 0..4 {
            px[c] = ((src[c] * 255.0 + px[c] as f32 * k) + 0.5).clamp(0.0, 255.0) as u8;
        }
        return;
    }
    let dst = [px[0] as f32 / 255.0, px[1] as f32 / 255.0, px[2] as f32 / 255.0, px[3] as f32 / 255.0];
    for c in 0..4 {
        let (sf, df) = if c < 3 { (b[0], b[1]) } else { (b[2], b[3]) };
        let v = src[c] * factor(sf, src, dst, c) + dst[c] * factor(df, src, dst, c);
        px[c] = (v.clamp(0.0, 1.0) * 255.0 + 0.5) as u8;
    }
}

/// Covered pixel centres of a triangle: f(x, y, w0, w1, w2, sign).
#[inline]
fn raster_tri(w: usize, h: usize, p: [[f32; 2]; 3], mut f: impl FnMut(usize, usize, f32, f32, f32, i16)) {
    let area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
    if area.abs() < 1e-9 || !area.is_finite() {
        return;
    }
    let sign: i16 = if area > 0.0 { 1 } else { -1 };
    let minx = p[0][0].min(p[1][0]).min(p[2][0]).floor().max(0.0) as i64;
    let maxx = (p[0][0].max(p[1][0]).max(p[2][0]).ceil() as i64).min(w as i64 - 1);
    let miny = p[0][1].min(p[1][1]).min(p[2][1]).floor().max(0.0) as i64;
    let maxy = (p[0][1].max(p[1][1]).max(p[2][1]).ceil() as i64).min(h as i64 - 1);
    if minx > maxx || miny > maxy {
        return;
    }
    let inv = 1.0 / area;
    // Edge functions are linear: step them instead of recomputing.
    let e0 = |px: f32, py: f32| ((p[1][0] - px) * (p[2][1] - py) - (p[2][0] - px) * (p[1][1] - py)) * inv;
    let e1 = |px: f32, py: f32| ((p[2][0] - px) * (p[0][1] - py) - (p[0][0] - px) * (p[2][1] - py)) * inv;
    let dw0 = (p[1][1] - p[2][1]) * inv;
    let dw1 = (p[2][1] - p[0][1]) * inv;
    // Top-left rule: a pixel centre on an edge shared by two triangles (glyph
    // quads, strips, fans) belongs to exactly one of them, so it isn't blended twice.
    let g = [(dw0, (p[2][0] - p[1][0]) * inv), (dw1, (p[0][0] - p[2][0]) * inv)];
    let g = [g[0], g[1], (-(g[0].0 + g[1].0), -(g[0].1 + g[1].1))];
    let tl = g.map(|(gx, gy)| gx > 0.0 || (gx == 0.0 && gy > 0.0));
    const EPS: f32 = 1e-6;
    let inside = |w: f32, tl: bool| w > EPS || (tl && w > -EPS);
    for y in miny..=maxy {
        let py = y as f32 + 0.5;
        let x0f = minx as f32 + 0.5;
        let mut w0 = e0(x0f, py);
        let mut w1 = e1(x0f, py);
        for x in minx..=maxx {
            let w2 = 1.0 - w0 - w1;
            if inside(w0, tl[0]) && inside(w1, tl[1]) && inside(w2, tl[2]) {
                f(x as usize, y as usize, w0, w1, w2, sign);
            }
            w0 += dw0;
            w1 += dw1;
        }
    }
}

// ---- single-context rasteriser ------------------------------------------------------

#[derive(Clone)]
pub enum Cmd {
    CreateTexture { id: i32, ty: i32, w: i32, h: i32, flags: i32, data: Option<Vec<u8>> },
    UpdateTexture { id: i32, x: i32, y: i32, w: i32, h: i32, data: Vec<u8> },
    DeleteTexture { id: i32 },
    Viewport { w: f32, h: f32, dpr: f32 },
    Fill { paint: Paint, op: Composite, scissor: Scissor, fringe: f32, bounds: [f32; 4], paths: Vec<Path> },
    Stroke { paint: Paint, op: Composite, scissor: Scissor, fringe: f32, width: f32, paths: Vec<Path> },
    Triangles { paint: Paint, op: Composite, scissor: Scissor, verts: Vec<[f32; 4]> },
    /// nvgResetStencil: empty the MSFS clip mask.
    ClearStencil,
}

#[derive(Default)]
pub struct Rasterizer {
    textures: HashMap<i32, Texture>,
    width: usize,
    height: usize,
    rgba: Vec<u8>,
    winding: Vec<i16>,
    spare: Option<Vec<u8>>,
    /// MSFS clip mask (nvgSetClipped / nvgResetStencil): 255 inside, 0 outside.
    clip: Vec<u8>,
    /// Coverage of the draw currently defining the clip.
    shape: Vec<u8>,
}

impl Rasterizer {
    pub fn run(&mut self, cmd: &Cmd) {
        match cmd {
            Cmd::CreateTexture { id, ty, w, h, flags, data } => {
                let n = (w.max(&0) * h.max(&0)) as usize * if *ty == NVG_TEXTURE_RGBA { 4 } else { 1 };
                let mut buf = vec![0u8; n];
                if let Some(d) = data {
                    let k = d.len().min(n);
                    buf[..k].copy_from_slice(&d[..k]);
                }
                self.textures.insert(*id, Texture { ty: *ty, w: *w, h: *h, flags: *flags, data: buf });
            }
            Cmd::UpdateTexture { id, x, y, w, h, data } => {
                if let Some(t) = self.textures.get_mut(id) {
                    let bpp = if t.ty == NVG_TEXTURE_RGBA { 4 } else { 1 };
                    let tw = t.w.max(0) as usize;
                    for row in (*y).max(0)..(y + h).min(t.h) {
                        let o = (row as usize * tw + (*x).max(0) as usize) * bpp;
                        let n = ((*w).max(0) as usize).min(tw.saturating_sub((*x).max(0) as usize)) * bpp;
                        if let (Some(src), true) = (data.get(o..o + n), o + n <= t.data.len()) {
                            t.data[o..o + n].copy_from_slice(src);
                        }
                    }
                }
            }
            Cmd::DeleteTexture { id } => {
                self.textures.remove(id);
            }
            Cmd::Viewport { w, h, dpr } => {
                let (w, h) = (((w * dpr.max(1.0)) as usize).max(1), ((h * dpr.max(1.0)) as usize).max(1));
                if (w, h) != (self.width, self.height) {
                    self.width = w;
                    self.height = h;
                    self.rgba = vec![0; w * h * 4];
                    self.winding = vec![0; w * h];
                    self.clip = vec![0; w * h];
                    self.shape = vec![0; w * h];
                } else {
                    self.rgba.fill(0);
                    self.clip.fill(0);
                }
            }
            Cmd::ClearStencil => self.clip.fill(0),
            Cmd::Fill { paint, op, scissor, fringe, bounds, paths } => self.fill(paint, op, scissor, *fringe, *bounds, paths),
            Cmd::Stroke { paint, op, scissor, fringe, width, paths } => self.stroke(paint, op, scissor, *fringe, *width, paths),
            Cmd::Triangles { paint, op, scissor, verts } => self.triangles(paint, op, scissor, verts),
        }
    }

    pub fn image(&self, frame: u64) -> Image {
        Image::new(self.width, self.height, self.rgba.clone(), frame)
    }

    /// Hand the finished frame over without copying; the rasteriser continues
    /// in `recycled` (same size) or a fresh buffer. The next Viewport clears it.
    fn take_frame(&mut self, frame: u64, recycled: Option<Vec<u8>>) -> Image {
        let n = self.width * self.height * 4;
        let next = recycled.or_else(|| self.spare.take()).filter(|b| b.len() == n).unwrap_or_else(|| vec![0; n]);
        Image::new(self.width, self.height, std::mem::replace(&mut self.rgba, next), frame)
    }

    /// Keep a spare frame buffer for the next `take_frame`.
    fn recycle(&mut self, buf: Vec<u8>) {
        if buf.len() == self.width * self.height * 4 {
            self.spare = Some(buf);
        }
    }

    fn strip(t: &mut Targets, w: usize, h: usize, sh: &Shader, verts: &[[f32; 4]]) {
        for i in 0..verts.len().saturating_sub(2) {
            let (a, b, c) = (verts[i], verts[i + 1], verts[i + 2]);
            raster_tri(w, h, [[a[0], a[1]], [b[0], b[1]], [c[0], c[1]]], |x, y, w0, w1, w2, _| {
                let u = a[2] * w0 + b[2] * w1 + c[2] * w2;
                let v = a[3] * w0 + b[3] * w1 + c[3] * w2;
                let alpha = (((1.0 - (u * 2.0 - 1.0).abs()) * sh.stroke_mult).min(1.0) * v.min(1.0)).clamp(0.0, 1.0);
                t.put(y * w + x, sh, x as f32 + 0.5, y as f32 + 0.5, alpha);
            });
        }
    }

    /// Fold the coverage of a clip-defining draw into the clip mask.
    fn apply_clip(clip: &mut [u8], shape: &[u8], mode: i32) {
        match mode {
            1 => clip.iter_mut().zip(shape).for_each(|(c, s)| *c = (*c).min(*s)),            // intersect
            2 => clip.iter_mut().zip(shape).for_each(|(c, s)| *c = (*c).max(*s)),            // union
            3 => clip.iter_mut().zip(shape).for_each(|(c, s)| *c = (*c as i16 - *s as i16).unsigned_abs() as u8), // xor
            4 => clip.iter_mut().zip(shape).for_each(|(c, s)| *c = (*c).min(255 - *s)),      // exclude
            5 => clip.iter_mut().zip(shape).for_each(|(c, s)| *c = (*s).min(255 - *c)),      // complement
            _ => clip.copy_from_slice(shape),                                                 // replace
        }
    }

    fn fill(&mut self, paint: &Paint, op: &Composite, scissor: &Scissor, fringe: f32, bounds: [f32; 4], paths: &[Path]) {
        let _ = bounds;
        let Rasterizer { textures, width, height, rgba, winding, clip, shape, .. } = self;
        if rgba.is_empty() {
            return;
        }
        let (w, h) = (*width, *height);
        let tex = (paint.image != 0).then(|| textures.get(&paint.image)).flatten();
        let sh = Shader::new(paint, scissor, op, fringe, fringe, tex);
        let mode = Mode::of(scissor);
        if mode == Mode::SetClip {
            shape.fill(0);
        }
        {
            let mut t = Targets { rgba, clip, shape, mode };
            if paths.len() == 1 && paths[0].convex {
                // Convex: scanline spans, no winding pass. Opaque solid paint is a row copy.
                let solid = match sh.kind {
                    PaintKind::Solid(c) if mode == Mode::Draw && sh.scissor.is_none() && sh.blend == [2, 128, 2, 128] => Some(c),
                    _ => None,
                };
                let grid = sh.grid_image();
                convex_spans(&paths[0].fill, w, h, |y, x0, x1| match solid {
                    Some(c) => fill_span_solid(&mut t.rgba[(y * w + x0) * 4..(y * w + x1) * 4], c),
                    None if grid.is_some() => t.image_span(&sh, grid.as_ref().unwrap(), w, y, x0, x1),
                    None => {
                        for x in x0..x1 {
                            t.put(y * w + x, &sh, x as f32 + 0.5, y as f32 + 0.5, 1.0);
                        }
                    }
                });
            } else {
                let (mut bx0, mut by0, mut bx1, mut by1) = (w, h, 0usize, 0usize);
                for p in paths {
                    for i in 1..p.fill.len().saturating_sub(1) {
                        let (a, b, c) = (p.fill[0], p.fill[i], p.fill[i + 1]);
                        raster_tri(w, h, [[a[0], a[1]], [b[0], b[1]], [c[0], c[1]]], |x, y, _, _, _, s| {
                            let k = y * w + x;
                            winding[k] = winding[k].saturating_add(s);
                            bx0 = bx0.min(x);
                            by0 = by0.min(y);
                            bx1 = bx1.max(x + 1);
                            by1 = by1.max(y + 1);
                        });
                    }
                }
                for y in by0..by1 {
                    for x in bx0..bx1 {
                        let k = y * w + x;
                        if winding[k] != 0 {
                            winding[k] = 0;
                            t.put(k, &sh, x as f32 + 0.5, y as f32 + 0.5, 1.0);
                        }
                    }
                }
            }
            for p in paths {
                Self::strip(&mut t, w, h, &sh, &p.stroke);
            }
        }
        if mode == Mode::SetClip {
            Self::apply_clip(clip, shape, scissor.mode);
        }
    }

    fn stroke(&mut self, paint: &Paint, op: &Composite, scissor: &Scissor, fringe: f32, width: f32, paths: &[Path]) {
        let Rasterizer { textures, width: w, height: h, rgba, clip, shape, .. } = self;
        if rgba.is_empty() {
            return;
        }
        let (w, h) = (*w, *h);
        let tex = (paint.image != 0).then(|| textures.get(&paint.image)).flatten();
        let sh = Shader::new(paint, scissor, op, fringe, width, tex);
        let mode = Mode::of(scissor);
        if mode == Mode::SetClip {
            shape.fill(0);
        }
        {
            let mut t = Targets { rgba, clip, shape, mode };
            for p in paths {
                Self::strip(&mut t, w, h, &sh, &p.stroke);
            }
        }
        if mode == Mode::SetClip {
            Self::apply_clip(clip, shape, scissor.mode);
        }
    }

    fn triangles(&mut self, paint: &Paint, op: &Composite, scissor: &Scissor, verts: &[[f32; 4]]) {
        let Rasterizer { textures, width, height, rgba, clip, shape, .. } = self;
        if rgba.is_empty() {
            return;
        }
        let (w, h) = (*width, *height);
        let tex = (paint.image != 0).then(|| textures.get(&paint.image)).flatten();
        let sh = Shader::new(paint, scissor, op, 1.0, 1.0, None);
        let mode = Mode::of(scissor);
        if mode == Mode::SetClip {
            shape.fill(0);
        }
        {
            let t = Targets { rgba, clip, shape, mode };
            let (rgba, clip, shape) = (t.rgba, t.clip, t.shape);
            for tr in verts.chunks_exact(3) {
                raster_tri(w, h, [[tr[0][0], tr[0][1]], [tr[1][0], tr[1][1]], [tr[2][0], tr[2][1]]], |x, y, w0, w1, w2, _| {
                    let (fx, fy) = (x as f32 + 0.5, y as f32 + 0.5);
                    let k = y * w + x;
                    let mut sc = sh.scissor(fx, fy);
                    if mode == Mode::DrawClipped {
                        sc *= clip[k] as f32 * (1.0 / 255.0);
                    }
                    if sc <= 0.0 {
                        return;
                    }
                    let base = match tex {
                        Some(tx) => sample(tx, tr[0][2] * w0 + tr[1][2] * w1 + tr[2][2] * w2, tr[0][3] * w0 + tr[1][3] * w1 + tr[2][3] * w2),
                        None => [1.0; 4],
                    };
                    if base[3] <= 0.0 {
                        return;
                    }
                    if mode == Mode::SetClip {
                        let v = (base[3] * sh.inner[3] * sc * 255.0 + 0.5) as u8;
                        shape[k] = shape[k].max(v);
                        return;
                    }
                    let c = [base[0] * sh.inner[0] * sc, base[1] * sh.inner[1] * sc, base[2] * sh.inner[2] * sc, base[3] * sh.inner[3] * sc];
                    blend(&mut rgba[k * 4..k * 4 + 4], c, &sh.blend);
                });
            }
        }
        if mode == Mode::SetClip {
            Self::apply_clip(clip, shape, scissor.mode);
        }
    }
}

/// What a draw does with the MSFS clip mask.
#[derive(Clone, Copy, PartialEq, Eq)]
enum Mode {
    /// Paint normally.
    Draw,
    /// Paint, multiplied by the clip mask (scissor.used).
    DrawClipped,
    /// Don't paint: write coverage × paint alpha into the clip (scissor.set).
    SetClip,
}

impl Mode {
    fn of(s: &Scissor) -> Mode {
        if s.set {
            Mode::SetClip
        } else if s.used {
            Mode::DrawClipped
        } else {
            Mode::Draw
        }
    }
}

/// Buffers a draw writes to.
struct Targets<'a> {
    rgba: &'a mut [u8],
    clip: &'a mut [u8],
    shape: &'a mut [u8],
    mode: Mode,
}

impl Targets<'_> {
    /// Shade pixel `k` (centre fx, fy) with coverage `cov`.
    #[inline]
    fn put(&mut self, k: usize, sh: &Shader, fx: f32, fy: f32, cov: f32) {
        let mut sc = cov * sh.scissor(fx, fy);
        if self.mode == Mode::DrawClipped {
            sc *= self.clip[k] as f32 * (1.0 / 255.0);
        }
        if sc <= 0.0 {
            return;
        }
        let c = sh.paint(fx, fy);
        if self.mode == Mode::SetClip {
            let v = (c[3] * sc * 255.0 + 0.5) as u8;
            if v > self.shape[k] {
                self.shape[k] = v;
            }
            return;
        }
        blend(&mut self.rgba[k * 4..k * 4 + 4], [c[0] * sc, c[1] * sc, c[2] * sc, c[3] * sc], &sh.blend);
    }
}

/// An RGBA image drawn untransformed at native size on whole-pixel offsets:
/// pixel (x, y) shows texel (x + dx, y + dy) exactly, no filtering needed.
struct GridImage<'a> {
    tex: &'a Texture,
    dx: i64,
    dy: i64,
    tint: [u32; 4],
    white: bool,
}

impl Shader<'_> {
    fn grid_image(&self) -> Option<GridImage<'_>> {
        let t = self.tex?;
        let ip = &self.inv_paint;
        let int = |v: f32| (v - v.round()).abs() < 1e-3;
        if !matches!(self.kind, PaintKind::Image)
            || t.ty != NVG_TEXTURE_RGBA
            || t.flags & (IMAGE_REPEATX | IMAGE_REPEATY | IMAGE_FLIPY) != 0
            || (ip[0] - 1.0).abs() > 1e-5
            || ip[1].abs() > 1e-5
            || ip[2].abs() > 1e-5
            || (ip[3] - 1.0).abs() > 1e-5
            || (self.extent[0] - t.w as f32).abs() > 1e-3
            || (self.extent[1] - t.h as f32).abs() > 1e-3
            || !int(ip[4])
            || !int(ip[5])
            || self.blend != [2, 128, 2, 128]
            || t.data.len() < (t.w.max(0) * t.h.max(0) * 4) as usize
        {
            return None;
        }
        let tint = self.inner.map(|c| (c.clamp(0.0, 1.0) * 255.0 + 0.5) as u32);
        Some(GridImage { tex: t, dx: ip[4].round() as i64, dy: ip[5].round() as i64, tint, white: tint == [255; 4] })
    }
}

impl Targets<'_> {
    /// Pixels x0..x1 of row y from a grid-aligned image.
    fn image_span(&mut self, sh: &Shader, g: &GridImage, w: usize, y: usize, x0: usize, x1: usize) {
        let (tw, th) = (g.tex.w.max(1) as i64, g.tex.h.max(1) as i64);
        let ty = (y as i64 + g.dy).clamp(0, th - 1) as usize;
        let row = &g.tex.data[ty * tw as usize * 4..(ty + 1) * tw as usize * 4];
        let pre = g.tex.flags & IMAGE_PREMULTIPLIED != 0;
        let scissored = sh.scissor.is_some();
        for x in x0..x1 {
            let tx = (x as i64 + g.dx).clamp(0, tw - 1) as usize;
            let t = &row[tx * 4..tx * 4 + 4];
            let a = t[3] as u32;
            if a == 0 {
                continue;
            }
            // premultiplied texel × tint, 0..255
            let mut c = if pre { [t[0] as u32, t[1] as u32, t[2] as u32, a] } else { [(t[0] as u32 * a + 127) / 255, (t[1] as u32 * a + 127) / 255, (t[2] as u32 * a + 127) / 255, a] };
            if !g.white {
                for i in 0..4 {
                    c[i] = (c[i] * g.tint[i] + 127) / 255;
                }
            }
            // coverage: scissor edge × clip mask
            let k = y * w + x;
            let mut cov = 255u32;
            if scissored {
                cov = (sh.scissor(x as f32 + 0.5, y as f32 + 0.5) * 255.0 + 0.5) as u32;
            }
            match self.mode {
                Mode::DrawClipped => cov = cov * self.clip[k] as u32 / 255,
                Mode::SetClip => {
                    let v = (c[3] * cov / 255) as u8;
                    if v > self.shape[k] {
                        self.shape[k] = v;
                    }
                    continue;
                }
                Mode::Draw => {}
            }
            if cov == 0 {
                continue;
            }
            if cov < 255 {
                for v in c.iter_mut() {
                    *v = *v * cov / 255;
                }
            }
            let px = &mut self.rgba[k * 4..k * 4 + 4];
            let inv = 255 - c[3];
            for i in 0..4 {
                px[i] = (c[i] + (px[i] as u32 * inv + 127) / 255).min(255) as u8;
            }
        }
    }
}

/// Solid premultiplied colour over a run of pixels (source-over).
#[inline]
fn fill_span_solid(px: &mut [u8], c: [f32; 4]) {
    let s = [(c[0] * 255.0 + 0.5) as u8, (c[1] * 255.0 + 0.5) as u8, (c[2] * 255.0 + 0.5) as u8, (c[3] * 255.0 + 0.5) as u8];
    if s[3] == 255 {
        for p in px.chunks_exact_mut(4) {
            p.copy_from_slice(&s);
        }
    } else if s[3] > 0 || s[..3].iter().any(|v| *v > 0) {
        let inv = 255 - s[3] as u32;
        for p in px.chunks_exact_mut(4) {
            for i in 0..4 {
                p[i] = (s[i] as u32 + (p[i] as u32 * inv + 127) / 255).min(255) as u8;
            }
        }
    }
}

/// Pixel-centre spans of a convex polygon: f(y, x0, x1) for x in x0..x1.
fn convex_spans(poly: &[[f32; 4]], w: usize, h: usize, mut f: impl FnMut(usize, usize, usize)) {
    let n = poly.len();
    if n < 3 || w == 0 || h == 0 {
        return;
    }
    let (mut miny, mut maxy) = (f32::MAX, f32::MIN);
    for p in poly {
        miny = miny.min(p[1]);
        maxy = maxy.max(p[1]);
    }
    if !miny.is_finite() || !maxy.is_finite() {
        return;
    }
    let y0 = (miny - 0.5).ceil().max(0.0) as usize;
    let y1 = ((maxy - 0.5).ceil() as i64).min(h as i64);
    for y in y0..y1.max(0) as usize {
        let cy = y as f32 + 0.5;
        let (mut xl, mut xr) = (f32::MAX, f32::MIN);
        for i in 0..n {
            let (a, b) = (poly[i], poly[(i + 1) % n]);
            if (a[1] <= cy && b[1] > cy) || (b[1] <= cy && a[1] > cy) {
                let x = a[0] + (cy - a[1]) / (b[1] - a[1]) * (b[0] - a[0]);
                xl = xl.min(x);
                xr = xr.max(x);
            }
        }
        if xl >= xr {
            continue;
        }
        // centres x + 0.5 in [xl, xr)
        let xa = (xl - 0.5).ceil().max(0.0) as usize;
        let xb = ((xr - 0.5).ceil().max(0.0) as usize).min(w);
        if xa < xb {
            f(y, xa, xb);
        }
    }
}

/// A350_TRACE_TEX: log texture creation and updates (read once).
fn trace_tex() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| std::env::var_os("A350_TRACE_TEX").is_some())
}

// ---- threaded backend ---------------------------------------------------------------

fn is_texture_cmd(c: &Cmd) -> bool {
    matches!(c, Cmd::CreateTexture { .. } | Cmd::UpdateTexture { .. } | Cmd::DeleteTexture { .. })
}

/// Latest-frame mailbox between the sim thread and a gauge's worker. Gauges
/// redraw only when their content changes, so no frame may be lost: a frame
/// the worker hasn't started is replaced by a newer one, and the replaced
/// frame's texture work is carried forward in order.
#[derive(Default)]
struct Mailbox {
    carry: Vec<Cmd>,
    frame: Option<(Vec<Cmd>, u64)>,
    stop: bool,
    working: bool,
}

struct Worker {
    mail: Arc<(Mutex<Mailbox>, std::sync::Condvar)>,
    latest: Arc<Mutex<Option<Arc<Image>>>>,
    pending: Vec<Cmd>,
    frame: u64,
    tex_sizes: HashMap<i32, (i32, i32)>,
}

impl Worker {
    fn busy(&self) -> bool {
        self.mail.0.lock().map(|m| m.working || m.frame.is_some() || !m.carry.is_empty()).unwrap_or(false)
    }
}

/// Rows y0..y1 that differ between two equally sized frames; None if identical.
fn dirty_rows(a: &[u8], b: &[u8], stride: usize) -> Option<(usize, usize)> {
    if stride == 0 || a.len() != b.len() {
        return Some((0, a.len().max(b.len()) / stride.max(1)));
    }
    let rows = a.len() / stride;
    let row = |buf: &'_ [u8], y: usize| -> std::ops::Range<usize> { let _ = buf; y * stride..(y + 1) * stride };
    let first = (0..rows).find(|&y| a[row(a, y)] != b[row(b, y)])?;
    let last = (first..rows).rev().find(|&y| a[row(a, y)] != b[row(b, y)]).unwrap_or(first);
    Some((first, last + 1))
}

fn spawn_worker(ctx: u64) -> Worker {
    let mail: Arc<(Mutex<Mailbox>, std::sync::Condvar)> = Arc::default();
    let latest: Arc<Mutex<Option<Arc<Image>>>> = Arc::new(Mutex::new(None));
    let (m, l) = (mail.clone(), latest.clone());
    let _ = std::thread::Builder::new().name(format!("nvg-raster-{ctx:x}")).spawn(move || {
        let mut r = Rasterizer::default();
        loop {
            let (carry, frame) = {
                let (lock, cv) = &*m;
                let Ok(mut g) = lock.lock() else { return };
                while g.frame.is_none() && g.carry.is_empty() && !g.stop {
                    g = match cv.wait(g) {
                        Ok(g) => g,
                        Err(_) => return,
                    };
                }
                if g.stop {
                    return;
                }
                g.working = true;
                (std::mem::take(&mut g.carry), g.frame.take())
            };
            for c in &carry {
                r.run(c);
            }
            if let Some((cmds, n)) = frame {
                for c in &cmds {
                    r.run(c);
                }
                if cmds.iter().any(|c| matches!(c, Cmd::Viewport { .. })) {
                    // Publish only frames that changed, with the changed rows.
                    let prev = l.lock().ok().and_then(|s| s.clone());
                    let dirty = match prev.as_deref() {
                        Some(p) if p.width == r.width && p.height == r.height => match dirty_rows(&p.rgba, &r.rgba, r.width * 4) {
                            None => None,                               // identical: nothing to publish
                            Some((y0, y1)) => Some(Some((p.frame, y0, y1))),
                        },
                        _ => Some(None), // first frame or new size: everything
                    };
                    drop(prev);
                    if let Some(dirty) = dirty {
                        let mut img = r.take_frame(n, None);
                        img.dirty = dirty;
                        let old = l.lock().ok().and_then(|mut slot| slot.replace(Arc::new(img)));
                        // Reuse the previous buffer once the screen has let go of it.
                        if let Some(buf) = old.and_then(|o| Arc::try_unwrap(o).ok()).map(|i| i.rgba) {
                            r.recycle(buf);
                        }
                    }
                }
            }
            if let Ok(mut g) = m.0.lock() {
                g.working = false;
            }
        }
    });
    Worker { mail, latest, pending: Vec::new(), frame: 0, tex_sizes: HashMap::new() }
}

/// Recording backend with one rasteriser thread per gauge context.
#[derive(Clone, Default)]
pub struct ThreadedRaster {
    inner: Arc<Mutex<ThreadedInner>>,
}

#[derive(Default)]
struct ThreadedInner {
    workers: HashMap<u64, Worker>,
    next_tex: i32,
    tex_owner: HashMap<i32, u64>,
}

impl ThreadedRaster {
    /// Newest finished image of a gauge context.
    pub fn latest(&self, ctx: u64) -> Option<Arc<Image>> {
        let g = self.inner.lock().ok()?;
        let w = g.workers.get(&ctx)?;
        w.latest.lock().ok()?.clone()
    }

    /// Block until every worker has finished its queued frame (probe/tests).
    pub fn wait_idle(&self) {
        loop {
            let busy = self.inner.lock().map(|g| g.workers.values().any(Worker::busy)).unwrap_or(false);
            if !busy {
                return;
            }
            std::thread::sleep(std::time::Duration::from_millis(1));
        }
    }

    fn with<R>(&self, ctx: u64, f: impl FnOnce(&mut Worker) -> R) -> Option<R> {
        let mut g = self.inner.lock().ok()?;
        let w = g.workers.entry(ctx).or_insert_with(|| spawn_worker(ctx));
        Some(f(w))
    }
}

fn stop_worker(w: &Worker) {
    if let Ok(mut g) = w.mail.0.lock() {
        g.stop = true;
    }
    w.mail.1.notify_all();
}

impl Drop for ThreadedInner {
    fn drop(&mut self) {
        for w in self.workers.values() {
            stop_worker(w);
        }
    }
}

impl RenderBackend for ThreadedRaster {
    fn create(&mut self, _ctx: u64) -> bool {
        true
    }
    fn create_texture(&mut self, ctx: u64, ty: i32, w: i32, h: i32, flags: i32, data: Option<&[u8]>) -> i32 {
        let id = {
            let Ok(mut g) = self.inner.lock() else { return 0 };
            g.next_tex += 1;
            let id = g.next_tex;
            g.tex_owner.insert(id, ctx);
            id
        };
        if trace_tex() {
            eprintln!("[tex] create ctx={ctx:#x} id={id} ty={ty} {w}x{h} flags={flags:#x} data={}", data.is_some());
        }
        if let (Some(dir), Some(d)) = (std::env::var_os("A350_DUMP_TEX"), data) {
            let _ = std::fs::write(std::path::Path::new(&dir).join(format!("tex_{ctx:x}_{id}_{w}x{h}_t{ty}.raw")), d);
        }
        self.with(ctx, |wk| {
            wk.tex_sizes.insert(id, (w, h));
            wk.pending.push(Cmd::CreateTexture { id, ty, w, h, flags, data: data.map(<[u8]>::to_vec) });
        });
        id
    }
    fn delete_texture(&mut self, ctx: u64, image: i32) -> bool {
        self.with(ctx, |wk| {
            wk.tex_sizes.remove(&image);
            wk.pending.push(Cmd::DeleteTexture { id: image });
        })
        .is_some()
    }
    fn update_texture(&mut self, ctx: u64, image: i32, x: i32, y: i32, w: i32, h: i32, data: &[u8]) -> bool {
        if trace_tex() {
            let size = self.inner.lock().ok().and_then(|g| g.workers.get(&ctx).and_then(|wk| wk.tex_sizes.get(&image).copied()));
            eprintln!("[tex] update ctx={ctx:#x} id={image} rect=({x},{y},{w},{h}) data={} tex={size:?}", data.len());
        }
        self.with(ctx, |wk| wk.pending.push(Cmd::UpdateTexture { id: image, x, y, w, h, data: data.to_vec() })).is_some()
    }
    fn texture_size(&self, ctx: u64, image: i32) -> Option<(i32, i32)> {
        let g = self.inner.lock().ok()?;
        let owner = g.tex_owner.get(&image).copied().unwrap_or(ctx);
        g.workers.get(&owner)?.tex_sizes.get(&image).copied()
    }
    fn viewport(&mut self, ctx: u64, w: f32, h: f32, dpr: f32) {
        self.with(ctx, |wk| wk.pending.push(Cmd::Viewport { w, h, dpr }));
    }
    fn cancel(&mut self, ctx: u64) {
        // Keep texture work, drop the frame's drawing.
        self.with(ctx, |wk| wk.pending.retain(is_texture_cmd));
    }
    fn flush(&mut self, ctx: u64) {
        self.with(ctx, |wk| {
            let cmds = std::mem::take(&mut wk.pending);
            if cmds.is_empty() {
                return;
            }
            wk.frame += 1;
            let (lock, cv) = &*wk.mail;
            if let Ok(mut g) = lock.lock() {
                if let Some((old, _)) = g.frame.take() {
                    // Superseded before the worker started it: keep its texture work.
                    let tex: Vec<Cmd> = old.into_iter().filter(is_texture_cmd).collect();
                    g.carry.extend(tex);
                }
                g.frame = Some((cmds, wk.frame));
            }
            cv.notify_one();
        });
    }
    fn fill(&mut self, ctx: u64, p: &Paint, op: &Composite, s: &Scissor, fringe: f32, b: [f32; 4], paths: &[Path]) {
        self.with(ctx, |wk| wk.pending.push(Cmd::Fill { paint: *p, op: *op, scissor: *s, fringe, bounds: b, paths: paths.to_vec() }));
    }
    fn stroke(&mut self, ctx: u64, p: &Paint, op: &Composite, s: &Scissor, fringe: f32, width: f32, paths: &[Path]) {
        self.with(ctx, |wk| wk.pending.push(Cmd::Stroke { paint: *p, op: *op, scissor: *s, fringe, width, paths: paths.to_vec() }));
    }
    fn triangles(&mut self, ctx: u64, p: &Paint, op: &Composite, s: &Scissor, v: &[[f32; 4]]) {
        self.with(ctx, |wk| wk.pending.push(Cmd::Triangles { paint: *p, op: *op, scissor: *s, verts: v.to_vec() }));
    }
    fn clear_stencil(&mut self, ctx: u64) {
        self.with(ctx, |wk| wk.pending.push(Cmd::ClearStencil));
    }
    fn delete(&mut self, ctx: u64) {
        if let Ok(mut g) = self.inner.lock() {
            if let Some(w) = g.workers.remove(&ctx) {
                stop_worker(&w);
            }
        }
    }
}
