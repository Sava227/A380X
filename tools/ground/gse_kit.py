# SPDX-License-Identifier: GPL-3.0-or-later
"""Small kit for procedural OBJ8 vehicles: one texture atlas, an animated node tree, the usual solids, and the writer.

Frame of a vehicle: metres, origin on the ground in the middle of the rear axle, it looks along -Z, +X is its right side.
Front faces are clockwise (OBJ8): every primitive takes care of that from the outward normal.
"""
import math
import zlib
import numpy as np
from PIL import Image, ImageDraw, ImageFont

REF = 'a380x/xp12/ground/v/'
LIFT, BRIDGE, STEER, WHEEL, LAMPS = (REF + n for n in ('lift', 'bridge', 'steer', 'wheel', 'lamps'))
TIME = 'sim/time/total_running_time_sec'


# ---------------------------------------------------------------- texture atlas
def noise(w, h, cell, seed):
    rng = np.random.default_rng(seed)
    g = rng.random((max(2, h // cell + 2), max(2, w // cell + 2))).astype(np.float32)
    return np.asarray(Image.fromarray(g).resize((w, h), Image.BICUBIC)) - 0.5


class Tile:
    """Colour 0..1, height in texels, metalness, gloss and night colour of one part of the atlas (y downwards)."""
    def __init__(self, w, h, colour, gloss=0.45, metal=0.0, wear=0.05, seed=1):
        self.w, self.h = w, h
        self.col = np.ones((h, w, 3), np.float32) * np.asarray(colour, np.float32) / 255.0
        self.hgt = np.zeros((h, w), np.float32)
        self.met = np.full((h, w), metal, np.float32)
        self.glo = np.full((h, w), gloss, np.float32)
        self.lit = np.zeros((h, w, 3), np.float32)
        n = noise(w, h, 64, seed) * 0.6 + noise(w, h, 16, seed + 1) * 0.3 + noise(w, h, 3, seed + 2) * 0.25
        self.col *= (1 + wear * n * 2)[..., None]
        self.glo = np.clip(self.glo + n * 0.12, 0.02, 1)

    def mask(self, draw):
        im = Image.new('L', (self.w * 2, self.h * 2), 0)
        draw(ImageDraw.Draw(im), 2)
        return np.asarray(im.resize((self.w, self.h), Image.BOX), np.float32) / 255.0

    def paint(self, draw, colour=None, height=0.0, gloss=None, metal=None, lit=None):
        """draw(canvas, scale) marks an area (white); it gets the colour, height, ... given."""
        m = self.mask(draw)
        if colour is not None: self.col = self.col * (1 - m[..., None]) + m[..., None] * np.asarray(colour, np.float32) / 255.0
        self.hgt += m * height
        if gloss is not None: self.glo = self.glo * (1 - m) + m * gloss
        if metal is not None: self.met = self.met * (1 - m) + m * metal
        if lit is not None: self.lit = np.maximum(self.lit, m[..., None] * np.asarray(lit, np.float32) / 255.0)
        return self

    def rect(self, x0, y0, x1, y1, **kw):
        return self.paint(lambda d, s: d.rectangle([x0 * s, y0 * s, x1 * s - 1, y1 * s - 1], fill=255), **kw)

    def disc(self, x, y, r, r_in=0, **kw):
        def draw(d, s):
            d.ellipse([(x - r) * s, (y - r) * s, (x + r) * s, (y + r) * s], fill=255)
            if r_in: d.ellipse([(x - r_in) * s, (y - r_in) * s, (x + r_in) * s, (y + r_in) * s], fill=0)
        return self.paint(draw, **kw)

    def dirt(self, amount=0.35, colour=(70, 62, 52), seed=9):
        """Road dirt that grows towards the lower edge."""
        g = np.linspace(0, 1, self.h, dtype=np.float32)[:, None] ** 3 * (1 + noise(self.w, self.h, 24, seed) * 1.5) * amount
        g = np.clip(g, 0, 1)[..., None]
        self.col = self.col * (1 - g) + g * np.asarray(colour, np.float32) / 255.0
        self.glo *= 1 - 0.6 * g[..., 0]
        return self


class Atlas:
    PAD = 4

    def __init__(self, size=2048):
        self.size, self.at, self.x, self.y, self.row = size, {}, 0, 0, 0
        self.col = np.full((size, size, 3), 0.2, np.float32)
        self.nrm = np.zeros((size, size, 4), np.float32)
        self.nrm[..., :2] = 0.5
        self.lit = np.zeros((size, size, 3), np.float32)

    def add(self, name, tile, metres=None, relief=1.0):
        """metres: width of the tile on a vehicle; None = always the whole tile on the whole face."""
        p = self.PAD
        w, h = tile.w + 2 * p, tile.h + 2 * p
        if self.x + w > self.size: self.x, self.y, self.row = 0, self.y + self.row, 0
        assert self.y + h <= self.size, 'the atlas is full: ' + name
        pad = ((p, p), (p, p))
        hgt = np.pad(tile.hgt, p + 1, mode='edge')
        dx, dy = (hgt[1:-1, 2:] - hgt[1:-1, :-2]) * 0.5 * relief, (hgt[2:, 1:-1] - hgt[:-2, 1:-1]) * 0.5 * relief
        k = 1 / np.sqrt(dx * dx + dy * dy + 1)
        s = (slice(self.y, self.y + h), slice(self.x, self.x + w))
        self.col[s] = np.pad(np.clip(tile.col, 0, 1), (*pad, (0, 0)), mode='edge')
        self.nrm[s] = np.stack([0.5 - dx * k * 0.5, 0.5 + dy * k * 0.5, np.pad(tile.met, p, mode='edge'),
                                np.clip(np.pad(tile.glo, p, mode='edge'), 0, 1)], -1)      # x, y (up), metalness, gloss
        self.lit[s] = np.pad(tile.lit, (*pad, (0, 0)), mode='edge')
        self.at[name] = (self.x + p, self.y + p, tile.w, tile.h, metres)
        self.x += w
        self.row = max(self.row, h)

    def uv(self, name, s, t):
        x, y, w, h, _ = self.at[name]
        return (x + s * w) / self.size, 1 - (y + (1 - t) * h) / self.size

    def save(self, base):
        def out(a, name): Image.fromarray((np.clip(a, 0, 1) * 255 + 0.5).astype(np.uint8)).save(name, optimize=True)      # 3 or 4 colours: RGB or RGBA
        out(self.col, base + '.png')
        out(self.nrm, base + '_nml.png')
        out(self.lit, base + '_lit.png')


def font_tile(text, fg, bg, font, w=512, h=64, gloss=0.5):
    t = Tile(w, h, bg, gloss, seed=zlib.crc32(text.encode()) % 1000)
    size = int(h * 0.8)
    while size > 8:
        f = ImageFont.truetype(font, size * 2)
        if f.getlength(text) < 2 * w * 0.96: break
        size -= 1
    return t.paint(lambda d, s: d.text((w, h), text, font=f, fill=255, anchor='mm'), colour=fg)


# ---------------------------------------------------------------- animated node tree
class Node:
    """Vertices and triangles that move together. anim: OBJ8 lines, ops: the same for the preview."""
    def __init__(self, kit, anim=(), ops=()):
        self.kit, self.anim, self.ops = kit, list(anim), list(ops)
        self.v, self.f, self.kids, self.extra = [], [], [], []
        self.m = np.eye(4)

    # ---- children
    def move(self, ref, keys):
        """keys: [(value, (x, y, z))]"""
        keys = [(v, tuple(float(c) for c in self.m[:3, :3] @ np.asarray(p, float))) for v, p in keys]
        lines = [f'ANIM_trans_begin\t{ref}', *(f'\tANIM_trans_key\t{v:.4f}\t{x:.4f}\t{y:.4f}\t{z:.4f}' for v, (x, y, z) in keys), 'ANIM_trans_end']
        return self._child(lines, [('t', ref, keys)])

    def turn(self, axis, ref, keys, at=(0, 0, 0)):
        """Turn about an axis through the point `at`; right-hand rule. keys: [(value, degrees)]. Geometry keeps the parent's coordinates."""
        axis = tuple(round(float(c), 6) + 0.0 for c in self.m[:3, :3] @ np.asarray(axis, float))
        at = tuple(float(c) for c in (self.m @ np.array([*at, 1.0]))[:3])
        a = '\t'.join(f'{c:g}' for c in axis)
        x, y, z = at
        lines = [] if at == (0.0, 0.0, 0.0) else [f'ANIM_trans\t{x:.4f}\t{y:.4f}\t{z:.4f}\t{x:.4f}\t{y:.4f}\t{z:.4f}\t0\t1\t{ref}']
        lines += [f'ANIM_rotate_begin\t{a}\t{ref}', *(f'\tANIM_rotate_key\t{v:.4f}\t{d:.4f}' for v, d in keys), 'ANIM_rotate_end']
        if at != (0.0, 0.0, 0.0): lines.append(f'ANIM_trans\t{-x:.4f}\t{-y:.4f}\t{-z:.4f}\t{-x:.4f}\t{-y:.4f}\t{-z:.4f}\t0\t1\t{ref}')
        return self._child(lines, [('r', ref, keys, axis, at)])

    def shown(self, ref, lo, hi):
        """Only drawn while the value lies between lo and hi."""
        return self._child([f'ANIM_hide\t-99999\t99999\t{ref}', f'ANIM_show\t{lo:.4f}\t{hi:.4f}\t{ref}'], [('s', ref, lo, hi)])

    def _child(self, anim, ops):
        n = Node(self.kit, anim, ops)
        n.m = self.m.copy()
        self.kids.append(n)
        return n

    def placed(self, x=0, y=0, z=0, rx=0, ry=0, rz=0):
        """A view of this node with its own coordinates (no animation: baked into the vertices)."""
        n = Node.__new__(Node)
        n.__dict__ = dict(self.__dict__)
        m = np.eye(4)
        for ax, d in ((0, rx), (1, ry), (2, rz)):
            c, s = math.cos(math.radians(d)), math.sin(math.radians(d))
            r = np.eye(4); i, j = [(1, 2), (2, 0), (0, 1)][ax]
            r[i, i] = r[j, j] = c; r[i, j] = -s; r[j, i] = s
            m = r @ m
        t = np.eye(4); t[:3, 3] = (x, y, z)
        n.m = self.m @ t @ m
        return n

    def light(self, name, x, y, z):
        p = self.m @ np.array([x, y, z, 1.0])
        self.extra.append(f'LIGHT_NAMED\t{name}\t{p[0]:.3f}\t{p[1]:.3f}\t{p[2]:.3f}')

    # ---- faces
    def _add(self, pts, nrm, uv, tris):
        base = len(self.v)
        m3 = self.m[:3, :3]
        P = (self.m @ np.c_[np.asarray(pts, float), np.ones(len(pts))].T).T[:, :3]
        NN = np.asarray(nrm, float) @ m3.T
        for p, n, (u, v) in zip(P, NN, uv): self.v.append((*p, *n, u, v))
        for a, b, c in tris:
            pa, pb, pc = P[a], P[b], P[c]
            if np.dot(np.cross(pb - pa, pc - pa), NN[a] + NN[b] + NN[c]) > 0: b, c = c, b      # clockwise seen from outside
            self.f.append((base + a, base + b, base + c))

    def quad(self, p0, p1, p2, p3, mat, rep=None, smooth=None):
        """p0 lower left, p1 lower right, p2 upper right, p3 upper left, seen from outside. rep = (columns, rows) of the tile."""
        p = [np.asarray(q, float) for q in (p0, p1, p2, p3)]
        n = np.cross(p[1] - p[0], p[3] - p[0])
        if np.linalg.norm(n) < 1e-9: n = np.cross(p[2] - p[1], p[3] - p[1])
        if np.linalg.norm(n) < 1e-9: return
        n /= np.linalg.norm(n)
        x, y, w, h, metres = self.kit.atlas.at[mat]
        width, height = np.linalg.norm(p[1] - p[0]), np.linalg.norm(p[3] - p[0])
        cols, rows, su, sv = 1, 1, 1.0, 1.0
        if metres:
            tall = metres * h / w
            cols, rows = max(1, round(width / metres)), max(1, round(height / tall))
            if rep is not None: cols, rows = rep
            if cols == 1: su = min(1.0, width / metres)
            if rows == 1: sv = min(1.0, height / tall)
        elif rep is not None: cols, rows = rep
        nn = smooth or [n] * 4
        at = lambda s, t: (p[0] * (1 - s) + p[1] * s) * (1 - t) + (p[3] * (1 - s) + p[2] * s) * t
        for i in range(cols):
            for j in range(rows):
                s0, s1, t0, t1 = i / cols, (i + 1) / cols, j / rows, (j + 1) / rows
                self._add([at(s0, t0), at(s1, t0), at(s1, t1), at(s0, t1)], nn,
                          [self.kit.atlas.uv(mat, a, b) for a, b in ((0, 0), (su, 0), (su, sv), (0, sv))], [(0, 1, 2), (0, 2, 3)])

    def poly(self, pts, normal, mat):
        """A flat convex polygon."""
        P = np.asarray(pts, float); n = np.asarray(normal, float)
        up = np.array([0, 1.0, 0]) if abs(n[1]) < 0.9 else np.array([0, 0, -1.0])
        r = np.cross(up, n); r /= np.linalg.norm(r); u = np.cross(n, r)
        s, t = P @ r, P @ u
        metres = self.kit.atlas.at[mat][4] or max(np.ptp(s), np.ptp(t))
        tall = metres * self.kit.atlas.at[mat][3] / self.kit.atlas.at[mat][2]
        ks, kt = max(metres, np.ptp(s)), max(tall, np.ptp(t))
        self._add(P, [n] * len(P), [self.kit.atlas.uv(mat, (a - s.min()) / ks, (b - t.min()) / kt) for a, b in zip(s, t)],
                  [(0, i, i + 1) for i in range(1, len(P) - 1)])

    def box(self, x0, x1, y0, y1, z0, z1, mat, faces='LRBTFK', **mats):
        """faces: L(-x) R(+x) B(-y) T(+y) F(-z, front) K(+z, back); mats: material of single faces, e.g. T='plate'."""
        q = {'L': ((x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0)), 'R': ((x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1)),
             'B': ((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)), 'T': ((x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0)),
             'F': ((x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0)), 'K': ((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1))}
        for f in faces: self.quad(*q[f], mats.get(f, mat))

    def bevel(self, x0, x1, y0, y1, z0, z1, mat, r=0.04, **mats):
        """A box with chamfered vertical and upper edges: the light catches them."""
        o = [(x0 + r, z0), (x1 - r, z0), (x1, z0 + r), (x1, z1 - r), (x1 - r, z1), (x0 + r, z1), (x0, z1 - r), (x0, z0 + r)]
        key = [mats.get('F', mat), mat, mats.get('R', mat), mat, mats.get('K', mat), mat, mats.get('L', mat), mat]
        yt = y1 - r
        cx, cz = (x0 + x1) / 2, (z0 + z1) / 2
        inner = [(x + (r if x < cx else -r) * (abs(x - cx) > (x1 - x0) / 2 - 1.5 * r), z + (r if z < cz else -r) * (abs(z - cz) > (z1 - z0) / 2 - 1.5 * r)) for x, z in o]
        for i in range(8):
            a, b = o[i], o[(i + 1) % 8]; c, d = inner[i], inner[(i + 1) % 8]
            self.quad((b[0], y0, b[1]), (a[0], y0, a[1]), (a[0], yt, a[1]), (b[0], yt, b[1]), key[i])
            self.quad((b[0], yt, b[1]), (a[0], yt, a[1]), (c[0], y1, c[1]), (d[0], y1, d[1]), mat)
        self.poly([(x, y1, z) for x, z in inner], (0, 1, 0), mats.get('T', mat))

    def prism(self, side, x0, x1, mat, caps=None, edges=None):
        """side: outline [(z, y)] seen from the right side (+x), convex, any direction; extruded along x."""
        c = np.mean(side, axis=0)
        n = len(side)
        for i in range(n):
            (za, ya), (zb, yb) = side[i], side[(i + 1) % n]
            nz, ny = yb - ya, za - zb
            if nz * ((za + zb) / 2 - c[0]) + ny * ((ya + yb) / 2 - c[1]) < 0: nz, ny = -nz, -ny
            lo, hi = ((za, ya), (zb, yb)) if ya <= yb else ((zb, yb), (za, ya))
            m = (edges or {}).get(i, mat)
            if m is None: continue
            s = -1 if np.cross([x1 - x0, 0, 0], [0, hi[1] - lo[1], hi[0] - lo[0]]) @ [0, ny, nz] < 0 else 1
            a, b = (x0, x1) if s > 0 else (x1, x0)
            self.quad((a, lo[1], lo[0]), (b, lo[1], lo[0]), (b, hi[1], hi[0]), (a, hi[1], hi[0]), m)
        for x, s in ((x0, -1), (x1, 1)): self.poly([(x, y, z) for z, y in side], (s, 0, 0), caps or mat)

    def rod(self, a, b, r, mat, seg=6, r2=None, caps=False, smooth=True):
        """Round bar from a to b."""
        a, b = np.asarray(a, float), np.asarray(b, float)
        L = np.linalg.norm(b - a)
        if L < 1e-6: return
        d = (b - a) / L; r2 = r if r2 is None else r2
        u = np.cross(d, [0, 1, 0] if abs(d[1]) < 0.9 else [1, 0, 0]); u /= np.linalg.norm(u); w = np.cross(d, u)
        ring = [u * math.cos(2 * math.pi * i / seg) + w * math.sin(2 * math.pi * i / seg) for i in range(seg + 1)]
        x, y, tw, th, metres = self.kit.atlas.at[mat]
        rep = max(1, round(L / (metres * th / tw))) if metres else 1
        for k in range(rep):
            f0, f1 = k / rep, (k + 1) / rep
            pts, nn, uv = [], [], []
            for i, q in enumerate(ring):
                for f in (f0, f1):
                    pts.append(a + d * L * f + q * (r + (r2 - r) * f)); nn.append(q); uv.append(self.kit.atlas.uv(mat, i / seg, (f - f0) / (f1 - f0)))
            self._add(pts, nn, uv, [t for i in range(seg) for t in ((2 * i, 2 * i + 1, 2 * i + 3), (2 * i, 2 * i + 3, 2 * i + 2))])
        if caps:
            self.poly([b + q * r2 for q in ring[:-1]], d, mat); self.poly([a + q * r for q in ring[:-1]], -d, mat)

    def hose(self, pts, r, mat, seg=8, steps=5):
        """A round hose through the points (Catmull-Rom)."""
        P = [np.asarray(p, float) for p in pts]
        P = [2 * P[0] - P[1], *P, 2 * P[-1] - P[-2]]
        way = []
        for i in range(1, len(P) - 2):
            for k in range(steps):
                t = k / steps
                way.append(0.5 * (2 * P[i] + (P[i + 1] - P[i - 1]) * t + (2 * P[i - 1] - 5 * P[i] + 4 * P[i + 1] - P[i + 2]) * t * t
                                  + (3 * P[i] - P[i - 1] - 3 * P[i + 1] + P[i + 2]) * t ** 3))
        way.append(P[-2])
        low = min(p[1] for p in P[1:-1])
        for p in way: p[1] = max(p[1], low)               # the curve swings below its lowest point: not into the ground
        u = None; rings = []
        for i, p in enumerate(way):
            d = way[min(i + 1, len(way) - 1)] - way[max(i - 1, 0)]; d /= np.linalg.norm(d)
            u = np.cross(d, [0, 1, 0] if abs(d[1]) < 0.95 else [1, 0, 0]) if u is None else u - d * (u @ d)
            u /= np.linalg.norm(u); w = np.cross(d, u)
            rings.append([u * math.cos(2 * math.pi * j / seg) + w * math.sin(2 * math.pi * j / seg) for j in range(seg + 1)])
        for i in range(len(way) - 1):
            pts, nn, uv = [], [], []
            for j in range(seg + 1):
                for e in (0, 1):
                    pts.append(way[i + e] + rings[i + e][j] * r); nn.append(rings[i + e][j]); uv.append(self.kit.atlas.uv(mat, j / seg, e))
            self._add(pts, nn, uv, [t for j in range(seg) for t in ((2 * j, 2 * j + 1, 2 * j + 3), (2 * j, 2 * j + 3, 2 * j + 2))])

    def lathe(self, profile, axis_x, mat, seg=20, at=(0, 0, 0)):
        """profile: [(x, radius, material or None)] turned about the x axis (the material belongs to the strip that begins here)."""
        for k in range(len(profile) - 1):
            (xa, ra, m), (xb, rb, _) = profile[k], profile[k + 1]
            m = m or mat
            nx, nr = -(rb - ra), (xb - xa)
            l = math.hypot(nx, nr) or 1
            for i in range(seg):
                pts, nn, uv = [], [], []
                for j in (i, i + 1):
                    c, s = math.cos(2 * math.pi * j / seg), math.sin(2 * math.pi * j / seg)
                    for e, (x, r) in enumerate(((xa, ra), (xb, rb))):
                        pts.append((at[0] + x, at[1] + r * c, at[2] + r * s)); nn.append((nx / l, nr / l * c, nr / l * s))
                        uv.append(self.kit.atlas.uv(m, (i % 5 + j - i) / 5, e))
                self._add(pts, nn, uv, [(0, 1, 3), (0, 3, 2)])

    def face_disc(self, x, r, side, mat, seg=20, at=(0, 0, 0)):
        """A round face that looks along +x (side 1) or -x (-1) and shows the whole tile."""
        pts = [(at[0] + x, at[1] + r * math.cos(2 * math.pi * i / seg), at[2] + r * math.sin(2 * math.pi * i / seg)) for i in range(seg)]
        uv = [self.kit.atlas.uv(mat, 0.5 + 0.498 * math.sin(2 * math.pi * i / seg), 0.5 + 0.498 * math.cos(2 * math.pi * i / seg)) for i in range(seg)]
        self._add(pts, [(side, 0, 0)] * seg, uv, [(0, i, i + 1) for i in range(1, seg - 1)])

    # ---- things every vehicle has
    def rail(self, pts, h=1.05, r=0.022, mat='yellow', gap=1.1, mid=True, infill=None):
        """Handrail along floor points: posts, hand rail, knee rail."""
        P = [np.asarray(p, float) for p in pts]
        up = np.array([0, h, 0])
        for a, b in zip(P, P[1:]):
            n = max(1, math.ceil(np.linalg.norm(b - a) / gap))
            for i in range(n + 1): self.rod(a + (b - a) * i / n, a + (b - a) * i / n + up, r, mat, 5)
            self.rod(a + up, b + up, r * 1.15, mat, 5)
            if mid: self.rod(a + up * 0.5, b + up * 0.5, r * 0.8, mat, 5)
            if infill: self.quad(a + up * 0.06, b + up * 0.06, b + up * 0.94, a + up * 0.94, infill); self.quad(b + up * 0.06, a + up * 0.06, a + up * 0.94, b + up * 0.94, infill)

    def wheel(self, x, z, r, w, dual=False, steered=False):
        """One wheel (or a dual one) whose outer face looks away from the middle."""
        side = 1 if x > 0 else -1
        n = self
        if steered: n = n.turn((0, 1, 0), STEER, [(-70, 70), (70, -70)], at=(x, r, z))
        n = n.turn((1, 0, 0), WHEEL, [(-360, 360), (360, -360)], at=(x, r, z))
        at = (x, r, z)
        for k in range(2 if dual else 1):
            c = -side * k * (w + 0.05)
            h = w / 2
            n.lathe([(c - h, r * 0.62, 'rubber'), (c - h, r * 0.86, 'rubber'), (c - h * 0.72, r, 'tread'), (c + h * 0.72, r, 'rubber'), (c + h, r * 0.86, 'rubber'), (c + h, r * 0.62, None)], None, 'rubber', 20, at)
        n.face_disc(side * (w / 2 - (0.10 if dual else 0.03)), r * 0.63, side, 'rim_rear' if dual else 'rim_front', 20, at)
        n.face_disc(-side * (w / 2 + (w + 0.05) * dual), r * 0.63, -side, 'dark', 12, at)

    def guard(self, x0, x1, z, r, top, mat='dark', a0=-85, a1=85, seg=8):
        """Mudguard over a wheel at (z, r): an arc of radius `top`."""
        p = [(z + top * math.sin(math.radians(a0 + (a1 - a0) * i / seg)), r + top * math.cos(math.radians(a0 + (a1 - a0) * i / seg))) for i in range(seg + 1)]
        for (za, ya), (zb, yb) in zip(p, p[1:]):
            self.quad((x0, ya, za), (x0, yb, zb), (x1, yb, zb), (x1, ya, za), mat)
            self.quad((x1, ya - 0.02, za), (x1, yb - 0.02, zb), (x0, yb - 0.02, zb), (x0, ya - 0.02, za), mat)

    def beacon(self, x, y, z):
        """Amber beacon: turns and shines while the vehicle works."""
        self.rod((x, y, z), (x, y + 0.05, z), 0.07, 'black', 10, caps=True)
        self.rod((x, y + 0.05, z), (x, y + 0.17, z), 0.055, 'beacon', 10, r2=0.045, caps=True)
        on = self.shown(LAMPS, 0.5, 1.5)
        s = on.turn((0, 1, 0), TIME, [(0, 0), (1, 360)], at=(x, y + 0.11, z))
        s.anim.insert(-2, '\tANIM_keyframe_loop\t1')
        s.ops = []
        s.light('HGV_roto_beacon_fwd', x, y + 0.11, z); s.light('HGV_roto_beacon_aft', x, y + 0.11, z)

    def scissor(self, xs, zc, y0, under, rest, top, stages, length, mat='yellow', keys=9, thick=0.07):
        """Scissor lift from the height y0 to `under` metres below the lifted floor; arms `length` long at each x of xs."""
        for k in range(stages):
            lift = [rest + (top - rest) * i / (keys - 1) for i in range(keys)]
            h = [max(0.0, l - under - y0) / stages for l in lift]
            mid = self.move(LIFT, [(l, (0, y0 + (k + 0.5) * a, zc)) for l, a in zip(lift, h)])
            for s in (1, -1):
                arm = mid.turn((1, 0, 0), LIFT, [(l, s * math.degrees(math.asin(min(0.98, a / length)))) for l, a in zip(lift, h)])
                for x in xs:
                    o = x + s * thick * 0.55 * (1 if x > 0 else -1)
                    arm.box(o - thick / 2, o + thick / 2, -0.075, 0.075, -length / 2, length / 2, mat)
                for e in (-1, 1): arm.rod((xs[0], 0, e * length / 2), (xs[-1], 0, e * length / 2), 0.035, 'steel', 6)
                if s > 0: arm.rod((xs[0], 0, 0), (xs[-1], 0, 0), 0.045, 'steel', 6)

    def strut(self, foot, head, lift, l_out, l_in, r=0.06, mat='steel', cover='dark'):
        """Hydraulic cylinder in the y-z plane from a fixed foot to head(lift) = (y, z)."""
        x, y, z = foot
        ang = [math.degrees(math.atan2(head(l)[1] - z, head(l)[0] - y)) for l in lift]      # from the vertical towards +z
        outer = self.turn((1, 0, 0), LIFT, list(zip(lift, ang)), at=foot)
        outer.rod((x, y, z), (x, y + l_out, z), r, cover, 8, caps=True)
        inner = self.move(LIFT, [(l, (0, head(l)[0], head(l)[1])) for l in lift]).turn((1, 0, 0), LIFT, list(zip(lift, ang)))
        inner.rod((x, -l_in, 0), (x, 0, 0), r * 0.65, mat, 8)


# ---------------------------------------------------------------- one object
class Kit:
    def __init__(self, atlas):
        self.atlas = atlas

    def obj(self):
        return Node(self)


def walk(node, values, m=None):
    """All triangles (n, 3, 8: position, normal, uv) of the tree for the given dataref values."""
    m = np.eye(4) if m is None else m
    for op in node.ops:
        v = values.get(op[1], 0.0)
        if op[0] == 's':
            if not op[2] <= v <= op[3]: return
            continue
        k = op[2]; xs = [a for a, _ in k]
        if op[0] == 't':
            t = np.eye(4); t[:3, 3] = [np.interp(v, xs, [p[i] for _, p in k]) for i in range(3)]; m = m @ t
        else:
            d = math.radians(np.interp(v, xs, [p for _, p in k])); u = np.asarray(op[3], float); at = np.asarray(op[4], float)
            K = np.array([[0, -u[2], u[1]], [u[2], 0, -u[0]], [-u[1], u[0], 0]])
            r = np.eye(4); r[:3, :3] = np.eye(3) + math.sin(d) * K + (1 - math.cos(d)) * K @ K; r[:3, 3] = at - r[:3, :3] @ at; m = m @ r
    if node.f:
        V = np.asarray(node.v); P = V[:, :3] @ m[:3, :3].T + m[:3, 3]; NN = V[:, 3:6] @ m[:3, :3].T
        yield np.c_[P, NN, V[:, 6:]][np.asarray(node.f)]
    for c in node.kids: yield from walk(c, values, m)


def triangles(root, **values):
    parts = list(walk(root, {REF + k: v for k, v in values.items()}))
    return np.concatenate(parts)


def write(root, path, texture, title, lod=600):
    vt, idx, body = [], [], []

    def emit(node, depth):
        pad = '\t' * depth
        if node.anim: body.append(pad + 'ANIM_begin'); body.extend(pad + '\t' + l for l in node.anim); pad += '\t'; depth += 1
        if node.f:
            base = len(vt)
            vt.extend('VT\t%.4f\t%.4f\t%.4f\t%.3f\t%.3f\t%.3f\t%.5f\t%.5f' % tuple(v) for v in node.v)
            start = len(idx)
            idx.extend(base + i for t in node.f for i in t)
            body.append(f'{pad}TRIS\t{start}\t{len(idx) - start}')
        body.extend(pad + l for l in node.extra)
        for c in node.kids: emit(c, depth)
        if node.anim: body.append('\t' * (depth - 1) + 'ANIM_end')
    emit(root, 1)
    head = ['I', '800', 'OBJ', '', f'TEXTURE\t{texture}.png', f'TEXTURE_LIT\t{texture}_lit.png', f'TEXTURE_NORMAL\t{texture}_nml.png',
            'GLOBAL_specular\t1.0', 'NORMAL_METALNESS', f'POINT_COUNTS\t{len(vt)}\t0\t0\t{len(idx)}', '']
    n = len(idx) - len(idx) % 10
    lines = ['IDX10\t' + '\t'.join(map(str, idx[s:s + 10])) for s in range(0, n, 10)] + [f'IDX\t{x}' for x in idx[n:]]
    text = '\n'.join(head + vt + [''] + lines + ['', f'# {title} (tools/ground/make_ground_equipment.py), GPL-3.0-or-later', f'ATTR_LOD\t0\t{lod}',
                                                  f'ATTR_light_level\t0\t1\t{LAMPS}'] + body) + '\n'
    with open(path, 'w', encoding='ascii') as f: f.write(text)
    return len(vt), len(idx) // 3
