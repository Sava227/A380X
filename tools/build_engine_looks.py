#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""How the engines of the A380X look when they run: blurred fan, turning spinner mark, engines that nod on their pylons, vapour.

A fan of 24 blades at 550..2900 rpm cannot be shown by turning its blades: at 20..60 pictures a second they stand still,
jump or run backwards. So the blades are drawn only while the fan is slow; then a veil thickens over them and from 150 rpm
on ONE disc (what the eye sees: the average of the blades) replaces all 71,040 triangles of the blades.

    python3 build_engine_looks.py <aircraft folder> <output folder>      writes below <output>, which may be the aircraft itself
        objects/exterior/wings/a380x_fan_blur.obj          discs, veils, blurred spinners of the four engines (new)
        objects/exterior/wings/a380x_engine_vapour.obj, .pss, .png   mist in the intakes, white vapour at the start (new)
        objects/exterior/wings/a380x_fans.obj              the aircraft's own file: blades and spinner can be hidden, engines nod
        objects/exterior/wings/a380x_eng_*.obj, a380x_pylons.obj     the aircraft's own files: the engines nod
        textures/exterior/wings/a380x_fan_blur*.png        painted here: the paint of the aircraft's own spinner, smeared
        liveries/<name>/textures/exterior/wings/a380x_fan_blur*.png  the same for each livery with its own fan texture
    python3 build_engine_looks.py --liveries <aircraft folder> <output folder>   only the textures: for a livery that comes later with its
                                                             own fan texture
    python3 build_engine_looks.py --acf <in.acf> <out.acf>   attaches the two new objects, puts X-Plane's own exhaust effects
                                                             (heat, smoke, contrails) at the nozzles, glass flag of the RAT disc

Everything is worked out and checked before the first file is written; files that are right already stay as they are. A second run changes
nothing, an aircraft with the looks of an earlier version of this tool gets the new ones. The way back is the six objects and the .acf from
before; the new files then do nothing.

Datarefs (plugin A380XAvionics, docs/ENGINE_LOOKS.md); without the plugin all are 0 = blades and sharp spinner as before:
    a380x/xp12/eng/fan_blur[4]           0 blades only, 1..15 blades behind a thickening veil, 16 disc only
    a380x/xp12/eng/fan_mark_level[4]     0 sharp spinner of a380x_fans.obj, 1..5 mark smeared by 10, 30, 75, 180, 360 degrees
    a380x/xp12/eng/fan_mark_deg[4]       angle shown by the blurred spinner and the disc
    a380x/xp12/eng/intake_mist[4], start_vapour[4]            0..1, how much of the two vapours
    a380x/xp12/eng/wobble_pitch_deg[4], wobble_yaw_deg[4]     nod and sway on the pylon (docs/CONTROL_ANIMATION_NOTES.md)

Run it BEFORE tools/share_obj_animations.py: objects this has simplified are refused, unless they have the looks already; then they stay as
they are. Object space: x left, y up, z forward (attached turned by 180 degrees)."""
import io
import math
import os
import re
import sys

import numpy as np

import share_obj_animations as share

WINGS = 'objects/exterior/wings/'
TEX = 'textures/exterior/wings/'
SPIN = 'sim/flightmodel2/engines/prop_rotation_angle_deg'
BLUR = 'a380x/xp12/eng/fan_blur'
LEVEL = 'a380x/xp12/eng/fan_mark_level'
MARK = 'a380x/xp12/eng/fan_mark_deg'
PITCH = 'a380x/xp12/eng/wobble_pitch_deg'
YAW = 'a380x/xp12/eng/wobble_yaw_deg'
MIST = 'a380x/xp12/eng/intake_mist'
VAPOUR = 'a380x/xp12/eng/start_vapour'

# ------------------------------------------------------------------------------- the fan, metres
# All shapes are given in the frame of an INBOARD fan as a380x_fans.obj stores it: y = shaft, minus = forward.
OUTBOARD_Y = -0.807          # the outboard fans are stored this much further forward
# The disc: radius, place on the shaft (5 cm behind the foremost edges of the blades), opacity, mean direction it faces (radial, against the
# turn, along the shaft), brightness compared with STEEL, metal, gloss. Fitted until the picture came closest to the average of 24 positions
# of the real fan, from 14 directions in 6 lights (docs/ENGINE_LOOKS.md). From .9 m on the blades hide what is behind them for a watcher in
# front, and 3 % of the bright, standing guide vanes already show as spokes: there the disc is as good as opaque.
FAN = [(0.515, -1.802, 0.600, +0.82, +0.56, -0.13, 1.20, 0.49, 0.40), (0.600, -1.850, 0.740, +0.58, +0.80, -0.16, 1.03, 0.87, 0.29),
       (0.700, -1.877, 0.840, +0.29, +0.91, -0.29, 1.03, 1.00, 0.31), (0.800, -1.889, 0.930, +0.21, +0.60, -0.77, 1.00, 1.00, 0.43),
       (0.900, -1.886, 0.980, +0.13, +0.59, -0.79, 0.93, 1.00, 0.43), (1.050, -1.852, 0.995, +0.09, +0.58, -0.81, 0.92, 0.94, 0.43),
       (1.200, -1.793, 0.998, +0.10, +0.50, -0.86, 0.87, 0.77, 0.51), (1.380, -1.726, 0.998, +0.03, +0.42, -0.91, 0.86, 0.60, 0.52),
       (1.543, -1.690, 0.930, -0.12, +0.41, -0.90, 0.88, 0.42, 0.50)]
# spinner (all of it carries paint) and hub ring, outside surface of the real ones within 3 mm: y, radius
CONE = [(-2.838, .000), (-2.640, .114), (-2.500, .194), (-2.380, .258), (-2.250, .319), (-2.110, .381), (-2.000, .425), (-1.861, .478)]
RING = [(-1.861, .478), (-1.722, .546), (-1.607, .587), (-1.500, .618), (-1.420, .626)]
RIM = [(-1.420, .630), (-1.352, .646), (-1.352, .560)]
CONE_ROWS, SHAFT_ROWS = 256, 372     # rows of the unrolled paint: tip to the end of CONE, tip to the end of RING
# the fan's colours, metal and gloss in textures/exterior/wings: five liveries bring their own colours, one its own metal and gloss too
PAINT, METAL = 'image-034.png', 'a380x_fan_material_gloss.png'
SMEAR = (10, 30, 75, 180, 360)      # degrees the mark is smeared by at level 1..5

# colours of the original material (sRGB 0..255; metal, gloss 0..255)
STEEL = (101, 100, 101)             # the metal of the blades
DARK, DARK_MG = (3, 5, 3), (152, 143)       # the edge behind the ring
VEILS = 4                           # veil k covers with weight 1, 2, 4, 8 of 15
VEIL_END = .94                      # all veils together hide this much of what the finished disc will hide

# atlas, 512 x 1024: rows of each strip (top, bottom)
W, H = 512, 1024
ROWS = {'mark1': (0, 144), 'mark2': (144, 288), 'mark3': (288, 432), 'mark4': (432, 576), 'mark5': (576, 720), 'disc': (720, 816),
        'veil0': (816, 840), 'veil1': (840, 864), 'veil2': (864, 888), 'veil3': (888, 912), 'dark': (912, 936), 'light': (936, 960), 'back': (960, 1024)}
MARGIN = 6


def v_of(strip, t):
    """texture v of the relative position t (0 top .. 1 bottom) in a strip, inside its margin"""
    a, b = ROWS[strip]
    return 1 - (a + MARGIN + t * (b - a - 2 * MARGIN)) / H


# ------------------------------------------------------------------------------------ OBJ8
class Obj:
    def __init__(self):
        self.vt, self.ix, self.cmd = [], [], []

    def add(self, verts):
        o = len(self.vt)
        self.vt += verts
        return o

    def tris(self, index):
        self.cmd.append('TRIS\t%d\t%d' % (len(self.ix), len(index)))
        self.ix += index

    def text(self, head):
        o = ['I', '800', 'OBJ', ''] + head + ['POINT_COUNTS\t%d\t0\t0\t%d' % (len(self.vt), len(self.ix)), '']
        o += ['VT\t' + '\t'.join('%.4f' % x for x in v[:6]) + '\t%.5f\t%.5f' % (v[6], v[7]) for v in self.vt]
        n = len(self.ix) // 10 * 10
        o += ['IDX10\t' + '\t'.join(map(str, self.ix[i:i + 10])) for i in range(0, n, 10)] + ['IDX\t%d' % k for k in self.ix[n:]]
        return '\n'.join(o + [''] + self.cmd) + '\n'


def ring_vertices(rings, seg):
    """rings: (radius, y, normal radial, normal against the turn, normal along y, v); seam vertices are doubled for the texture"""
    out = []
    for r, y, nr, nt, ny, v in rings:
        n = math.sqrt(nr * nr + nt * nt + ny * ny) or 1
        for s in range(seg + 1):
            a = 2 * math.pi * s / seg
            c, d = math.cos(a), math.sin(a)
            out.append((r * c, y, r * d, (nr * c - nt * d) / n, ny / n, (nr * d + nt * c) / n, s / seg, v))
    return out


def ring_faces(first, count, seg, front=True):
    """index list; front = seen from the nose (from -y). OBJ8 draws triangles that are clockwise for the watcher."""
    out = []
    for i in range(count - 1):
        for s in range(seg):
            a, b = first + i * (seg + 1) + s, first + i * (seg + 1) + s + 1
            c, d = a + seg + 1, b + seg + 1
            out += [a, b, c, b, d, c] if front else [a, c, b, b, c, d]
    return out


def profile(points, strip, seg, t0=0., t1=1.):
    """surface of revolution: smooth normals from the slope; v runs along the shaft"""
    p = np.array(points, float)
    y0, y1 = p[0, 0], p[-1, 0]
    rings = []
    for i, (y, r) in enumerate(points):
        a, b = p[max(i - 1, 0)], p[min(i + 1, len(p) - 1)]
        dy, dr = b - a
        t = (y - y0) / (y1 - y0) if y1 != y0 else 0
        rings.append((r, y, dy, 0, -dr, v_of(strip, t0 + t * (t1 - t0))))
    return ring_vertices(rings, seg), len(rings)


# ------------------------------------------------------------------------------------ pictures
def linear(c):
    return (np.asarray(c, float) / 255) ** 2.2


def unroll(lines, width=W, height=SHAFT_ROWS):
    """where the texture of spinner and ring is found for each direction (columns) and place on the shaft (rows, tip to the end of
    RING), and the texture coordinates of the blades; read from the inboard fan of a380x_fans.obj"""
    vt = np.array([l.split()[1:9] for l in lines if l.startswith('VT')], float)
    ix = np.array([k for l in lines if l.startswith('IDX') for k in l.split()[1:]], int)
    chain, first = [''], {}
    for l in lines:
        q = l.split()
        if q[:1] == ['ANIM_begin']:
            chain.append('')
        elif q[:1] == ['ANIM_end']:
            chain.pop()
        elif q[:1] == ['TRIS'] and SPIN + '[1]' in ' '.join(chain):
            first[q[2]] = int(q[1])
        elif 'ANIM_' in l:
            chain[-1] += l + ' '
    f = vt[ix[first['21000']:first['21000'] + 21000]].reshape(-1, 3, 8)
    c = f.mean(1)
    out = c[:, 0] * c[:, 3] + c[:, 2] * c[:, 5] > .3 * np.hypot(c[:, 0], c[:, 2])
    f = f[(out | (c[:, 4] < -.6)) & (c[:, 4] < .2)]                                                         # its outside, the round tip too
    uv, top = np.zeros((height, width, 2)), np.zeros((height, width))
    y0, y1 = CONE[0][0], RING[-1][0]
    for q in f:
        a, r, y = np.degrees(np.arctan2(q[:, 2], q[:, 0])), np.hypot(q[:, 0], q[:, 2]), (q[:, 1] - y0) / (y1 - y0) * height
        if np.ptp(a[r >= 1e-4]) > 180:
            a = np.where(a < 0, a + 360, a)
        a = np.where(r < 1e-4, a[r >= 1e-4].mean(), a)                                                      # the tip has no direction
        for turn in (0, 360):
            x = (a + turn) / 360 * width
            xa, xb, ya, yb = max(int(x.min()), 0), min(int(x.max()) + 1, width), max(int(y.min()), 0), min(int(y.max()) + 1, height)
            area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])
            if xb <= xa or yb <= ya or abs(area) < 1e-9:
                continue
            gx, gy = np.meshgrid(np.arange(xa, xb) + .5, np.arange(ya, yb) + .5)
            b = ((gx - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (gy - y[0])) / area
            c = ((x[1] - x[0]) * (gy - y[0]) - (gx - x[0]) * (y[1] - y[0])) / area
            r3 = r[0] + b * (r[1] - r[0]) + c * (r[2] - r[0])
            m = (b > -.01) & (c > -.01) & (b + c < 1.01) & (r3 > top[ya:yb, xa:xb])
            top[ya:yb, xa:xb][m] = r3[m]
            uv[ya:yb, xa:xb][m] = (q[0, 6:] + b[..., None] * (q[1, 6:] - q[0, 6:]) + c[..., None] * (q[2, 6:] - q[0, 6:]))[m]
    if (top[16:CONE_ROWS] == 0).mean() > .02:               # the ring has gaps where the roots of the blades stand
        raise SystemExit('a380x_fans.obj: the outside of the spinner has holes, not the fans this was made for')
    for row, hit in zip(uv, top > 0):                       # gaps take the nearest paint of their row
        at = np.nonzero(hit)[0]
        row[~hit] = row[at[np.abs(np.subtract.outer(np.nonzero(~hit)[0], at)).argmin(1)]] if len(at) else uv[top > 0].mean(0)
    return uv, vt[ix[first['53280']:first['53280'] + 53280], 6:8]


def pixels(path, uv):
    """the colours 0..255 of a picture at texture coordinates"""
    from PIL import Image
    with Image.open(path) as im:
        a = np.asarray(im.convert('RGB').reduce(max(1, im.width // 2048)))
    return a[((1 - uv[..., 1]) % 1 * a.shape[0]).astype(int), (uv[..., 0] % 1 * a.shape[1]).astype(int)]


def smear(m, degrees):
    """box filter around the shaft: what stays of a picture that turns this far while the eye collects light"""
    n = max(1, int(round(degrees / 360 * m.shape[1])))
    c = np.cumsum(np.concatenate([np.zeros_like(m[:, :1]), m, m], 1), 1)
    out = (c[:, n:n + m.shape[1]] - c[:, :m.shape[1]]) / n
    return np.roll(out, n // 2, 1)


def png(picture):
    from PIL import Image
    out = io.BytesIO()
    Image.fromarray(picture).save(out, 'PNG', optimize=True)
    return out.getvalue()


def paint(colour, metal_gloss, blades):
    """the colours and the metal and gloss of the atlas. colour, metal_gloss: those of spinner and ring, unrolled; blades: colour of the blades
    compared with the standard livery"""
    # Metal shows little of its colour, paint all of it, and the mark is paint on a dark metal: what is averaged is the light that comes back,
    # not the picture. So the smeared mark is as bright as the sharp one
    metal, gloss = metal_gloss[..., :1] / 255, metal_gloss[..., 1:2] / 255.
    skin = np.concatenate([linear(colour) * (1 - metal), metal, gloss], 2)
    spinner, ring = skin[:CONE_ROWS], skin[CONE_ROWS + 6:-6].mean(1, keepdims=True)                 # the ring without its dark edges
    rgb, alpha = np.zeros((H, W, 3)), np.ones((H, W))
    mg = np.zeros((H, W // 2, 3), np.uint8)

    def rows(strip):
        """slice of the strip and, for each of its rows, the relative position on the surface (margins repeat the edge)"""
        a, b = ROWS[strip]
        t = np.clip((np.arange(b - a) + .5 - MARGIN) / (b - a - 2 * MARGIN), 0, 1)
        return slice(a, b), t

    def matter(strip, value):
        mg[slice(*ROWS[strip]), :, :2] = np.round(255 * np.asarray(value))

    def surface(strip, m):
        s, t = rows(strip)
        m = m[np.clip((t * (len(m) - 1)).round().astype(int), 0, len(m) - 1)]
        rgb[s] = m[..., :3] / (1 - m[..., 3:4])
        matter(strip, m[:, ::2, 3:] if m.shape[1] > 1 else m[..., 3:])

    a = 2 * np.pi * (np.arange(W) + .5) / W
    for k, degrees in enumerate(SMEAR):
        surface('mark%d' % (k + 1), smear(spinner, degrees))
    surface('light', ring)
    # the blades are not perfectly alike: a faint shade that turns with the disc keeps it alive. At most three waves around: the
    # plugin turns the disc by up to 50 degrees a picture, more waves would seem to run backwards
    shade = 1 + .030 * np.cos(a - .4) + .020 * np.cos(2 * a + 1.1) + .015 * np.cos(3 * a + 2)
    r, cover, light, metal, gloss = (np.array([f[k] for f in FAN]) for k in (0, 2, 6, 7, 8))
    whole = -math.log(1 - VEIL_END) / 15
    for strip, weight in [('disc', None), ('back', None)] + [('veil%d' % k, 2 ** k) for k in range(VEILS)]:
        s, t = rows(strip)
        c, bright, m, g = (np.interp(r[0] + t * (r[-1] - r[0]), r, k)[:, None] for k in (cover, light, metal, gloss))
        rgb[s] = linear(STEEL) * blades * shade[None, :, None] * bright[..., None]
        alpha[s] = c if weight is None else c * (1 - math.exp(-whole * weight))
        matter(strip, np.stack([m, g], 2))
    rgb[rows('dark')[0]] = linear(DARK)
    matter('dark', np.array(DARK_MG) / 255)
    rgba = np.concatenate([np.clip(rgb, 0, 1) ** (1 / 2.2), alpha[..., None]], 2)
    dither = np.random.default_rng(3).uniform(-.5, .5, rgba.shape)      # dark, smooth shades would show steps
    dither[..., 3] = 0
    return png(np.clip(np.round(rgba * 255 + dither), 0, 255).astype(np.uint8)), png(mg)


def paint_all(aircraft, lines):
    """{path: content} of the standard livery and each livery that has its own fan texture"""
    for name in (PAINT, METAL):
        if not os.path.isfile(os.path.join(aircraft, TEX, name)):
            raise SystemExit('%s%s is missing: this is not the aircraft these looks were made for. Nothing was written.' % (TEX, name))
    (uv, blade_uv), out, folder = unroll(lines), {}, os.path.join(aircraft, 'liveries')

    def look(at):
        """colours, metal and gloss of the spinner and the mean colour of the blades with the paint in this folder, the standard one where it has none"""
        colour, metal = (os.path.join(aircraft, at if os.path.isfile(os.path.join(aircraft, at, name)) else TEX, name) for name in (PAINT, METAL))
        return pixels(colour, uv), pixels(metal, uv), linear(pixels(colour, blade_uv)).mean(0)
    spinner, metal, steel = look(TEX)
    out[TEX + 'a380x_fan_blur.png'], out[TEX + 'a380x_fan_blur_material_gloss.png'] = paint(spinner, metal, 1)
    out[TEX + 'a380x_fan_blur_normal.png'] = png(np.full((8, 8, 3), 128, np.uint8))
    for name in sorted(os.listdir(folder)) if os.path.isdir(folder) else ():
        at = 'liveries/%s/%s' % (name, TEX)
        own = [os.path.isfile(os.path.join(aircraft, at, k)) for k in (PAINT, METAL)]
        if any(own):
            spinner, metal, blades = look(at)
            for made, file, wanted in zip(paint(spinner, metal, blades / steel), ('a380x_fan_blur.png', 'a380x_fan_blur_material_gloss.png'), (True, own[1])):
                if wanted:
                    out[at + file] = made
    return out


def simplified(content, old):
    """old is this object as share_obj_animations.py leaves it, which may have gone over it since; comments do not count: they come from the fan, which may be simplified too"""
    bare = lambda lines: [line for line in lines if not line.lstrip().startswith('#')]
    return bare(share.improve(share.split_lines(content.decode()))[0]) == bare(share.split_lines(old.decode()))


def save(output, files):
    """writes what is not there yet, each file at once or not at all"""
    changed = 0
    for name, content in files.items():
        path = os.path.join(output, name)
        if os.path.isfile(path):
            with open(path, 'rb') as f:
                old = f.read()
            if old == content or os.path.basename(name) in NEW and simplified(content, old):
                continue
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path + '.new', 'wb') as f:
            f.write(content)
        os.replace(path + '.new', path)
        changed += 1
    print('%d files written, %d were right already' % (changed, len(files) - changed))


# ------------------------------------------------------------------------------------ the engines' own objects
NODDING = ('a380x_fans.obj', 'a380x_eng_lh.obj', 'a380x_eng_rh.obj', 'a380x_eng_cores_lh.obj', 'a380x_eng_cores_rh.obj', 'a380x_pylons.obj')
# Every engine part leaves the bones of the wing with one of these moves (back to the axes of the aircraft); the nod goes right behind it.
# engine -> that move, the point of the pylon at the front spar about which it nods (x left, y up, z forward)
LEAVE = {0: ((-24.8672079, -2.1765856, 4.7489531), (25.8, 1.70, -2.80)), 1: ((-14.822514, -1.6580253, -1.1629606), (14.9, 1.40, 5.20)),
         2: ((14.822514, -1.6580253, -1.1629606), (-14.9, 1.40, 5.20)), 3: ((24.8672079, -2.1765856, 4.7489531), (-25.8, 1.70, -2.80))}
PARTS = {'a380x_fans.obj': 8, 'a380x_eng_lh.obj': 51, 'a380x_eng_rh.obj': 50, 'a380x_eng_cores_lh.obj': 102, 'a380x_eng_cores_rh.obj': 103, 'a380x_pylons.obj': 4}
# A pylon reaches up to 7 m behind that point: nodding as a whole its end would dive into the wing or hang free below it, by 18 cm at 1.5 degrees.
# So it is cut there: the part ahead nods with the engine, the part behind stays with the wing.
AHEAD = '# ahead of the front spar: nods with the engine (tools/build_engine_looks.py)'
SLEEVE, INSIDE = .10, .004          # the part ahead goes on this far behind the cut and dives this deep below the skin there: no gap opens


def number(x):
    return ('%.7f' % x).rstrip('0').rstrip('.') if x else '0'


def move(d):
    return 'ANIM_trans\t' + '\t'.join(number(float(x)) for x in tuple(d) + tuple(d))


def nod(engine):
    """+ pitch lifts the intake, + yaw swings it to the right (-x)"""
    p = LEAVE[engine][1]
    return [move(p), 'ANIM_rotate\t-1\t0\t0\t-1.5\t1.5\t-1.5\t1.5\t%s[%d]' % (PITCH, engine),
            'ANIM_rotate\t0\t-1\t0\t-1.5\t1.5\t-1.5\t1.5\t%s[%d]' % (YAW, engine), move([-x for x in p])]


def engine_of(line):
    """the engine whose parts leave the wing with this command, or None"""
    q = line.split()
    if len(q) >= 4 and q[0] == 'ANIM_trans':
        d = np.array(q[1:4], float)
        for e, (leave, _) in LEAVE.items():
            if np.abs(d - leave).max() < 2e-6:
                return e
    return None


class Refused(Exception):
    """not an object this was made for"""


def bare(lines):
    """the object without what this tool has put in: a second run starts from the same lines as the first"""
    out, i = [], 0
    while i < len(lines):
        if i + 3 < len(lines) and PITCH in lines[i + 1] and YAW in lines[i + 2]:
            i += 4                                          # to the pylon, nod, sway, back
        elif lines[i].split()[:1] == ['ANIM_hide'] and (BLUR in lines[i] or LEVEL in lines[i]):
            i += 1
        else:
            out.append(lines[i])
            i += 1
    return out


def nodding(name, lines):
    out, depth, parts = [], [], 0
    for l in lines:
        q = l.split()
        if q[:1] == ['ANIM_begin']:
            depth.append(0)
        elif q[:1] == ['ANIM_end']:
            depth.pop()
        elif q[:1] == ['TRIS']:
            parts += 1
            if sum(depth) != 1:
                raise Refused('TRIS %s does not hang on a pylon' % ' '.join(q[1:]))
        out.append(l)
        e = engine_of(l)
        if e is not None:
            tab = l[:len(l) - len(l.lstrip())]
            out += [tab + c for c in nod(e)]
            depth[-1] += 1
    if parts != PARTS[name]:
        raise Refused('%d of %d parts found' % (parts, PARTS[name]))
    return out


def cut(vt, triangles, z):
    """(ahead of z, behind it): triangles that cross z are cut there, new vertices are added to vt, once for each edge"""
    side = vt.array()[triangles, 2] > z
    ahead, behind, made = [triangles[side.all(1)]], [triangles[~side.any(1)]], {}
    for t, s in zip(triangles[side.any(1) & ~side.all(1)].tolist(), side[side.any(1) & ~side.all(1)].tolist()):
        halves = {True: [], False: []}
        for k in range(3):
            a, b, sa, sb = t[k], t[(k + 1) % 3], s[k], s[(k + 1) % 3]
            halves[sa].append(a)
            if sa != sb:
                edge = (min(a, b), max(a, b))
                if edge not in made:
                    p, q = vt.row(edge[0]), vt.row(edge[1])
                    made[edge] = vt.add(p + (q - p) * (z - p[2]) / (q[2] - p[2]))
                halves[True].append(made[edge])
                halves[False].append(made[edge])
        for part, out in ((halves[True], ahead), (halves[False], behind)):
            out.append(np.array([(part[0], part[k], part[k + 1]) for k in range(1, len(part) - 1)]))
    return np.concatenate(ahead), np.concatenate(behind)


class Vertices:
    """the VT lines of an object: the old ones stay as they are"""
    def __init__(self, lines):
        self.lines, self.rows = lines, [np.array(l.split()[1:9], float) for l in lines]

    def array(self):
        return np.array(self.rows)

    def row(self, k):
        return self.rows[k]

    def add(self, row):
        row = np.array(row, float)
        row[3:6] /= np.linalg.norm(row[3:6]) or 1
        self.rows.append(row)
        self.lines.append('VT\t' + '\t'.join(number(x) for x in row))
        return len(self.rows) - 1


def pylons(lines):
    """a380x_pylons.obj: cut at the front spar, only the part ahead of it nods"""
    vt = Vertices([l for l in lines if l.startswith('VT')])
    ix = np.array([k for l in lines if l.startswith('IDX') for k in l.split()[1:]], int)
    whole = AHEAD not in (l.strip() for l in lines)
    body, index, engine, parts, at = [], [], None, [], None
    for l in lines:
        q, tab = l.split(), l[:len(l) - len(l.lstrip())]
        if q[:1] in (['VT'], ['IDX'], ['IDX10']):
            at = len(body) if at is None else at            # here the corners go again
            continue
        if q[:1] == ['ANIM_begin'] and body and body[-1].strip() == AHEAD:
            if engine is None:
                raise Refused('a part ahead of the front spar hangs on no engine')
            body += [l] + [tab + '\t' + c for c in nod(engine)]
            continue
        if q[:1] == ['TRIS']:
            parts.append(engine)
            if whole and engine is not None:
                t, z = ix[int(q[1]):int(q[1]) + int(q[2])].reshape(-1, 3), LEAVE[engine][1][2]
                ahead, behind = cut(vt, t, z)
                sleeve, _ = cut(vt, behind, z - SLEEVE)
                inner = {k: vt.add(np.concatenate([vt.row(k)[:3] - INSIDE * (z - vt.row(k)[2]) / SLEEVE * vt.row(k)[3:6], vt.row(k)[3:]]))
                         for k in np.unique(sleeve).tolist()}
                ahead = np.concatenate([ahead, np.vectorize(inner.get)(sleeve)])
                first = sum(map(len, index))
                index += [ahead.ravel(), behind.ravel()]
                body += [tab + AHEAD, tab + 'ANIM_begin'] + [tab + '\t' + c for c in nod(engine)]
                body += [tab + '\tTRIS\t%d\t%d' % (first, ahead.size), tab + 'ANIM_end', tab + 'TRIS\t%d\t%d' % (first + ahead.size, behind.size)]
                continue
        engine = engine_of(l) if engine_of(l) is not None else None if not tab and q[:1] == ['ANIM_end'] else engine
        body.append(l)
    if sorted(map(str, parts)) != sorted(map(str, list(LEAVE) * (1 if whole else 2))):
        raise Refused('the pylons of four engines expected, found parts at %s' % parts)
    table = vt.lines
    if whole:                                               # without the corners only the cut for the sleeve has used
        used, ix = np.unique(np.concatenate(index), return_inverse=True)
        table = [table[k] for k in used]
    vertices, n = len(table), len(ix) // 10 * 10
    table = table + ['IDX10\t' + '\t'.join(map(str, r)) for r in ix[:n].reshape(-1, 10)] + ['IDX\t%d' % k for k in ix[n:]]
    head = ['POINT_COUNTS\t%d\t0\t0\t%d' % (vertices, len(ix)) if l.startswith('POINT_COUNTS') else l for l in body[:at]]
    return head + table + body[at:]


def nods(lines):
    """does every part of this object, simplified or not, nod with exactly one engine, as this version of the tool has it?"""
    want = {e: [c.split() for c in nod(e)] for e in LEAVE}
    chain, parts = [[]], 0
    for l in lines:
        q = l.split()
        if q[:1] == ['ANIM_begin']:
            chain.append(list(chain[-1]))
        elif q[:1] == ['ANIM_end']:
            chain.pop()
        elif q and q[0].startswith('ANIM_'):
            chain[-1].append(q)
        elif q[:1] == ['TRIS']:
            leaves = [(k, engine_of(' '.join(c))) for k, c in enumerate(chain[-1]) if engine_of(' '.join(c)) is not None]
            if len(leaves) != 1 or chain[-1][leaves[0][0] + 1:leaves[0][0] + 5] != want[leaves[0][1]]:
                return False
            parts += 1
    return parts > 0


def hideable(lines):
    """a380x_fans.obj: the blades vanish behind the finished disc, the sharp spinner when its mark is smeared"""
    out, levels, chains, parts = [], [], {}, []
    for l in lines:
        q = l.split()
        if q[:1] == ['ANIM_begin']:
            levels.append([])
        elif q[:1] == ['ANIM_end']:
            levels.pop()
        elif q[:1] == ['TRIS']:
            chain = sum(levels, [])                         # of all groups it stands in: share_obj_animations.py nests them
            m = re.search(re.escape(SPIN) + r'\[(\d)\]', ' '.join(chain))
            if not m or q[2] not in ('53280', '21000'):
                raise Refused('TRIS %s is neither blades nor spinner' % ' '.join(q[1:]))
            e, blades = int(m.group(1)), q[2] == '53280'
            tab = l[:len(l) - len(l.lstrip())]
            out.append(tab + ('ANIM_hide\t15.5\t99\t%s[%d]' % (BLUR, e) if blades else 'ANIM_hide\t0.5\t99\t%s[%d]' % (LEVEL, e)))
            parts.append((e, blades))
            if blades:
                chains[e] = chain
        elif levels:
            levels[-1].append(l.strip())
        out.append(l)
    if sorted(parts) != [(e, b) for e in range(4) for b in (False, True)]:
        raise Refused('blades and spinners of four engines expected, found %s' % parts)
    return out, chains


def engine_objects(aircraft):
    """({path: content} of the aircraft's own six objects, the way to each fan, the lines of a380x_fans.obj as they came)"""
    out, chains, source = {}, None, None
    for name in NODDING:
        try:
            with open(os.path.join(aircraft, WINGS, name), encoding='latin-1', newline='') as f:
                text = f.read()
        except OSError as e:
            raise SystemExit('%s: %s. Nothing was written.' % (name, e.strerror))
        end = '\r\n' if '\r\n' in text else '\n'
        try:
            lines = bare(text.split(end))
            made = pylons(lines) if name == 'a380x_pylons.obj' else nodding(name, lines)
            if name == 'a380x_fans.obj':
                source = lines
                made, chains = hideable(made)
            text = end.join(made)
        except Refused as e:
            if name == 'a380x_fans.obj' or not nods(text.split(end)):
                raise SystemExit('%s: %s. Simplified by share_obj_animations.py? Then take the file from before that, run this tool, then that one '
                                 'again. Otherwise it is a new export this tool does not know. Nothing was written.' % (name, e))
            print('%s: simplified since, with everything in it; stays' % name)
        out[WINGS + name] = text.encode('latin-1')
    return out, chains, source


def fan_blur(chains):
    o, seg = Obj(), 48
    # spinner: the painted part five times (one per smear), the ring behind it once
    rest = []
    for points, strip in ((RING, 'light'), (RIM, 'dark')):
        v, n = profile(points, strip, seg)
        rest += ring_faces(o.add(v), n, seg)
    cones = []
    for k in range(len(SMEAR)):
        v, n = profile(CONE, 'mark%d' % (k + 1), seg)
        cones.append(ring_faces(o.add(v), n, seg) + rest)
    # front of the disc, veils just ahead of the blades, and the back a watcher behind the engine sees between the vanes
    r0, r1 = FAN[0][0], FAN[-1][0]

    def sheet(strip, shift, around, back=False):
        k = -1 if back else 1
        v = ring_vertices([(r, y + shift, k * nr, k * nt, k * ny, v_of(strip, (r - r0) / (r1 - r0))) for r, y, _, nr, nt, ny, *_ in FAN[::2 if back else 1]], around)
        return ring_faces(o.add(v), 5 if back else len(FAN), around, not back)
    disc = sheet('disc', 0, 64) + sheet('back', .100, 32, True)
    veils = [sheet('veil%d' % k, -.060 - .004 * k, 48) for k in range(VEILS)]

    def shown(ref, engine, ranges, index):
        o.cmd += ['\tANIM_begin', '\t\tANIM_hide\t-1\t99\t%s[%d]' % (ref, engine)]
        o.cmd += ['\t\tANIM_show\t%g\t%g\t%s[%d]' % (a - .5, b + .5, ref, engine) for a, b in ranges]
        o.cmd.append('\t\t' + index)
        o.cmd.append('\tANIM_end')
    start = {}
    for name, index in [('cone%d' % k, c) for k, c in enumerate(cones)] + [('disc', disc)] + [('veil%d' % k, v) for k, v in enumerate(veils)]:
        start[name] = 'TRIS\t%d\t%d' % (len(o.ix), len(index))
        o.ix += index
    for e in range(4):
        o.cmd.append('ANIM_begin')
        for l in chains[e]:
            o.cmd.append('\t' + l.replace(SPIN, MARK))
        if e in (0, 3):
            o.cmd.append('\t' + move((0, OUTBOARD_Y, 0)))
        for k in range(len(SMEAR)):
            shown(LEVEL, e, [(k + 1, k + 1)], start['cone%d' % k])
        for k in range(VEILS):
            bit = 2 ** k
            shown(BLUR, e, [(n, n + bit - 1) for n in range(bit, 16, 2 * bit)], start['veil%d' % k])
        shown(BLUR, e, [(16, 16)], start['disc'])
        o.cmd.append('ANIM_end')
    return o


# ------------------------------------------------------------------------------------ vapour
# engine -> middle of the intake 0.95 m behind its lip, middle of the core nozzle (x left, y up, z forward)
INTAKE = {0: (25.84, -.26, 3.85), 1: (14.90, -1.09, 11.85), 2: (-14.90, -1.09, 11.85), 3: (-25.84, -.26, 3.85)}
NOZZLE = {0: (25.84, -.42, -1.90), 1: (14.90, -1.10, 6.05), 2: (-14.90, -1.10, 6.05), 3: (-25.84, -.42, -1.90)}


def curve(key, *parts):
    """one table of a .pss: rows (x, value) or (x, lowest, highest); (slot, rows) = driven by that line of the DREF list, from 0"""
    out = [key]
    for q in parts:
        if isinstance(q, tuple):
            out.append('SLOT %d' % q[0])
            q = q[1]
        out.append('INTERP_MODE LINEAR')
        out += [''.join('\t%.6f' % x for x in row) for row in q]
    return out + ['END_KEYFRAME_TABLE']


def flat(*v):
    return [(0,) + v, (1,) + v]


def particle(name, most, cell, size, alpha, tint, gravity, turbulence, drag, spin):
    """two pictures of the sheet from <cell> on, each particle keeps one of them; keys in the order X-Plane writes them"""
    out = ['PARTICLE', ' NAME ' + name, ' MAX_PARTICLES %d' % most, ' BILLBOARD_MODE BILLBOARD', ' BLEND_MODE BLEND', ' TEX_CELLS_X 2', ' TEX_CELLS_Y 2',
           ' ANIM_CELL_START %d' % cell, ' ANIM_CELL_COUNT 2', ' ANIM_CELL_REPEAT 1', ' ANIM_CELL_RANDOM 1']
    for key, rows in (('ANIM_CELL_KF', flat(0)), ('SIZE_CURVE', size), ('ALPHA_CURVE', alpha), ('LENGTH_CURVE', flat(0)), ('INTENSITY_CURVE', flat(0))):
        out += curve(key, rows)
    out += [' DIFFUSE 0.800000', ' AMBIENT 1.000000']
    for key, rows in (('EMISSIVE', flat(0)), ('TINT', flat(*tint)), ('GRAVITY_CURVE', flat(gravity)), ('TURBULENCE', turbulence), ('DRAG_CURVE', drag),
                      ('SPIN_CURVE', flat(spin)), ('ELASTICITY', flat(0))):
        out += curve(key, rows)
    return out + [' COLLISION_MODE NONE', 'END_PARTICLE']


def emitter(name, kind, ref, rate, speed, cone, spread, size, life):
    """a stream that follows the plugin's value 0..1: none below .02, then more and denser; aft = straight ahead of the emitter"""
    follows = (1, [(0, 0, 0), (.02, 0, 0), (.05, .30, .30), (1, 1, 1)])
    out = ['EMITTER', ' NAME ' + name, ' EMIT_MODE STREAM', 'SUB_EMITTER', ' PARTICLE_TYPE %d' % kind]
    for key, parts in (('EMIT_RATE', [flat(*rate), follows]), ('INITIAL_SPEED', [flat(*speed)]), ('ROTATION_SPEED', [flat(-1, 1)]),
                       ('INITIAL_HEADING', [flat(-cone, cone)]), ('INITIAL_PITCH', [flat(-cone, cone)]), ('DX', [flat(-spread, spread)]), ('DY', [flat(-spread, spread)]),
                       ('DZ', [flat(0, 0)]), ('DLON', [flat(0, 0)]), ('DLAT', [flat(0, 0)]), ('DRAD', [flat(0, 0)]), ('INITIAL_ROTATION', [flat(-90, 90)]),
                       ('INITIAL_SIZE', [flat(*size)]), ('INITIAL_ALPHA', [flat(.5, 1), (1, [(0, .25, .25), (1, 1, 1)])]), ('TIME_TO_LIVE', [flat(*life)])):
        out += curve(key, *parts)
    return out + [' HIDE_UNTIL_COLLIDE 0', ' RANDOMIZE_ROLL 1', ' THINNING 0.000000', 'END_SUB_EMITTER', 'DATAREFS 2', 'DREF ', 'DREF %s[*]' % ref, 'END_EMITTER']


def clouds():
    """2 x 2 pictures of 128: thin mist that is denser towards the lip of the intake (above), round puffs (below)"""
    n = 128
    rng = np.random.default_rng(12)
    f = np.hypot(*np.meshgrid(np.fft.fftfreq(n) * n, np.fft.fftfreq(n) * n))
    y, x = (np.mgrid[0:n, 0:n] + .5) / n * 2 - 1
    r = np.hypot(x, y)
    out = np.zeros((2 * n, 2 * n, 4), np.uint8)
    out[..., :3] = 255
    for k in range(4):
        soft = np.real(np.fft.ifft2(np.fft.fft2(rng.standard_normal((n, n))) / (1 + (f / 3.5) ** 2) ** 1.1))
        soft = np.clip(.5 + soft / soft.std() * .26, 0, 1)
        body = np.clip((.92 - r) / .22, 0, 1) * (.40 + .60 * np.clip(r / .75, 0, 1) ** 2) if k < 2 else np.clip(1 - (r / .92) ** 2, 0, 1) ** 1.2
        body = body * body * (3 - 2 * body) if k < 2 else body
        a = body * (.20 + .80 * soft)
        out[k // 2 * n:(k // 2 + 1) * n, k % 2 * n:(k % 2 + 1) * n, 3] = np.round(255 * a / a.max())
    return png(out)


def vapour(chains):
    """{path: content}: emitters that ride on the engines. Both are ruled by the plugin; X-Plane itself draws heat, smoke, contrails, spray and
    the mist on the wings"""
    system = ['A', '1200', 'PARTICLE_SYSTEM', '', ' TEXTURE a380x_engine_vapour.png']
    # mist wavers in the intake and moves with the aircraft (no drag); about 7 pictures of 3 m at a time and engine, each comes and goes softly
    system += particle('intake_mist', 80, 0, flat(1), [(0, 0), (.35, .24), (1, 0)], (.94, .96, .98), 0, flat(0), flat(0), .2)
    # white vapour of the first fuel: leaves the nozzle, slows down, grows, rises a little and goes with the wind. Little drag: whatever X-Plane's
    # unit of it is (not documented), it streams away and is no ball that hangs at the nozzle
    system += particle('start_vapour', 400, 2, [(0, 1), (.25, 2.2), (1, 4.6)], [(0, .05), (.10, .28), (.45, .12), (1, 0)], (.93, .94, .95), -.03, [(0, 0), (1, .05)],
                       [(0, .15), (1, .45)], .2)
    system += emitter('intake_mist', 0, MIST, (22, 28), (0, 0), 0, .15, (2.8, 3.2), (.18, .36))
    system += emitter('start_vapour', 1, VAPOUR, (34, 42), (9, 15), 5, .45, (.9, 1.3), (1.8, 2.8))
    system += [' TEX_CELLS_X 2', ' TEX_CELLS_Y 2', 'DATAREFS 1', 'DREF ', 'END_PARTICLE_SYSTEM']
    lines = ['I', '800', 'OBJ', '', 'PARTICLE_SYSTEM\ta380x_engine_vapour.pss', 'POINT_COUNTS\t0\t0\t0\t0', '']
    for e in range(4):
        chain = chains[e]
        ride = chain[:max(i for i, l in enumerate(chain) if YAW in l) + 2]       # wing and nod, without the way to the fan
        lines += ['ANIM_begin'] + ['\t' + l for l in ride]
        for name, place in (('intake_mist', INTAKE), ('start_vapour', NOZZLE)):
            lines.append('\tEMITTER %s %s 0 0 0 %d' % (name, ' '.join(number(x) for x in place[e]), e))
        lines.append('ANIM_end')
    name = WINGS + 'a380x_engine_vapour'
    return {name + '.obj': ('\n'.join(lines) + '\n').encode(), name + '.pss': ('\n'.join(system) + '\n').encode(), name + '.png': clouds()}


def build(aircraft, output):
    files, chains, source = engine_objects(aircraft)
    o = fan_blur(chains)
    rel = '../../../' + TEX + 'a380x_fan_blur'
    # no glass: glass is lit without the shadow of the nacelle and would glow in the intake
    files[WINGS + 'a380x_fan_blur.obj'] = o.text(['TEXTURE %s.png' % rel, 'TEXTURE_MAP normal %s_normal.png' % rel, 'TEXTURE_MAP material_gloss %s_material_gloss.png' % rel,
                                                  'NORMAL_METALNESS', 'GLOBAL_specular 1', 'GLOBAL_no_shadow']).encode()
    files.update(vapour(chains))
    paints = paint_all(aircraft, source)
    print('fan texture painted for the standard livery and %d liveries' % (sum(name.endswith('/a380x_fan_blur.png') for name in paints) - 1))
    files.update(paints)
    save(output, files)
    return o


# ---------------------------------------------------------------------------------------- the acf
# Heat, smoke and contrails of X-Plane start at the engine points (assumed for jets); outboard these stand 1.3 m above the nozzles.
# engine -> way from the engine point to the middle of the nozzle, feet: up, aft
EXHAUST = {0: (-4.3, 6.0), 1: (-1.0, 5.9), 2: (-1.0, 5.9), 3: (-4.3, 6.0)}


NEW = ('a380x_fan_blur.obj', 'a380x_engine_vapour.obj')


def attach(src, dst):
    with open(src, encoding='latin-1', newline='') as f:
        text = f.read()
    nl = '\r\n' if '\r\n' in text else '\n'
    count = re.search(r'^P _obja/count (\d+)', text, re.M)
    fans = re.search(r'^P _obja/(\d+)/_v10_att_file_stl exterior/wings/a380x_fans\.obj\r?$', text, re.M)
    if not count or not fans:
        raise SystemExit('%s: no exterior/wings/a380x_fans.obj attached. Nothing was written.' % src)
    n, missing = int(count.group(1)), [name for name in NEW if '/_v10_att_file_stl exterior/wings/' + name not in text]
    # behind all others, as X-Plane's own fan discs: what they cover must be drawn before. Flags 0: outside, no shadow of their own
    pattern = re.search(r'(?:^P _obja/%s/[^\r\n]*\r?\n)+' % fans.group(1), text, re.M).group(0)
    pattern = re.sub(r'(/_obj_flags )\d+', r'\g<1>0', pattern)
    added = ''.join(pattern.replace('_obja/%s/' % fans.group(1), '_obja/%d/' % (n + i)).replace('a380x_fans.obj', name) for i, name in enumerate(missing))
    if missing:
        text = re.sub(r'^P _obja/count \d+', lambda m: added.rstrip('\r\n') + nl + 'P _obja/count %d' % (n + len(missing)), text, count=1, flags=re.M)
    moved = 0
    for e, way in EXHAUST.items():
        for axis, feet in zip((1, 2), way):                     # only where nobody has set it yet
            text, k = re.subn(r'^(P _engn/%d/_exhaust_os_xyz/%d) 0\.0+(\r?)$' % (e, axis), lambda m: '%s %.9f%s' % (m.group(1), feet, m.group(2)), text, flags=re.M)
            moved += k
    rat = re.search(r'^P _obja/(\d+)/_v10_att_file_stl exterior/wings/a380x_rat_blur\.obj\r?$', text, re.M)
    glass = 0
    if rat:                                                     # Log.txt: "uses blend glass but is not set to glass lighting"
        text, glass = re.subn(r'^(P _obja/%s/_obj_flags) 24(\r?)$' % rat.group(1), r'\1 2\2', text, flags=re.M)
    new = os.fspath(dst) + '.new'
    with open(new, 'w', encoding='latin-1', newline='') as f:
        f.write(text)
    os.replace(new, dst)
    print('%s; %d of 8 exhaust offsets set; glass flag of the RAT disc %s'
          % (' and '.join('object %d attached' % (n + i) for i in range(len(missing))) or 'both objects are attached already', moved, 'set' if glass else 'as it was'))


if __name__ == '__main__':
    if len(sys.argv) == 4 and sys.argv[1] == '--acf':
        attach(sys.argv[2], sys.argv[3])
    elif len(sys.argv) == 4 and sys.argv[1] == '--liveries':
        with open(os.path.join(sys.argv[2], WINGS, 'a380x_fans.obj'), encoding='latin-1') as f:
            save(sys.argv[3], paint_all(sys.argv[2], f.read().split('\n')))
    elif len(sys.argv) == 3:
        made = build(sys.argv[1], sys.argv[2])
        print('a380x_fan_blur.obj: %d vertices, %d triangles stored' % (len(made.vt), len(made.ix) // 3))
    else:
        raise SystemExit(__doc__)
