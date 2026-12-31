#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Upper deck bridge for door U1L of the A380 (OBJ8), drawn as one XPLM instance.

Own shapes; the pictures on them are X-Plane's own jetway textures (jetway_1_* white, jetway_2_* dark), so the bridge looks like the airport's.
Frame: metres, origin on the ground at the airport bridge's tower axis, the tunnel runs along -z, x + right of the tunnel, y up.
"""
import math
import os
import sys
sys.dont_write_bytecode = True
KIT = os.environ.get('GSE_KIT') or os.path.dirname(os.path.abspath(__file__))          # where gse_kit.py lies: beside this file in tools/ground
sys.path.insert(0, KIT)
import numpy as np                                                                     # noqa: E402
from gse_kit import Kit, Node                                                          # noqa: E402

REF = 'a380x/xp12/ground/j/'
FLOOR, PITCH, LEN, CAB, LEGS, STEER, WHEEL_L, WHEEL_R, STAIRS, CANOPY, LAMPS = (REF + n for n in (
    'floor', 'pitch', 'length', 'cab', 'legs', 'steer', 'wheel_l', 'wheel_r', 'stairs', 'canopy', 'lamps'))
TIME = 'sim/time/total_running_time_sec'

# ---- the numbers the plugin must share
AXIS = 1.30            # the tunnel's pitch axis lies this far ahead of the tower's axis
REACH = 2.75           # cab pivot to the front edge of the cab's floor
ASIDE = 0.30           # the pivot stands this far behind (aft of) the middle of the door opening: more room beside the bridge at M2L
LEG = 1.85             # the legs stand this far behind the cab's pivot
SECTION = {'s': 10.5, 'l': 15.9}                                    # length of one tunnel section
OVERLAP = 1.6
RANGE = {k: (v + 2.6, 3 * v - 2 * OVERLAP + 2.5) for k, v in SECTION.items()}        # shortest and longest `length`
STAIR = (1.90, -0.02, 0.50, 11.90)                                  # hinge x, y, z behind the cab's pivot; length to the axle of its rollers
STAIR_R = 0.12
WHEEL_R_M, WHEEL_X = 0.46, 0.62                                      # drive wheels: radius, distance from the middle
TRAVEL = 0.60                                                       # way of the canopy
# outline of the A380's upper deck at U1L: height above the cab's floor (sill - 0.10 m) -> how far the skin lies behind the floor's front edge
SKIN = ((-0.20, -0.003), (-0.10, 0.023), (0.00, 0.048), (0.10, 0.076), (0.25, 0.121), (0.50, 0.202), (0.75, 0.294), (1.00, 0.420), (1.25, 0.550), (1.50, 0.703), (1.70, 0.850), (1.85, 0.971), (2.00, 1.100), (2.10, 1.218), (2.20, 1.343), (2.30, 1.455), (2.40, 1.601))
SOFT = 0.045                                                         # middle of the 0.12 m thick cushion before the skin: it is pressed on by 15 mm


class JetwayTexture:
    """Areas of X-Plane's jetway_1/2 pictures (1024 x 1024, y down): x, y, width, height, metres the width stands for (None: the whole area on the whole face)."""
    size = 1024
    at = {
        'wall': (1, 897, 592, 126, 10.64), 'roof': (1, 131, 593, 100, 10.64), 'under': (1, 236, 380, 64, 10.64), 'ceiling': (494, 236, 383, 64, 10.64), 'carpet': (514, 304, 364, 64, 10.64),
        'trim': (1, 304, 510, 6, None), 'beam_hi': (1, 311, 510, 14, None), 'beam_lo': (1, 359, 510, 14, None), 'beam_in': (1, 336, 510, 12, None), 'shade': (1, 351, 510, 6, None), 'skirt': (1, 379, 510, 10, None),
        'pane': (2, 1, 590, 127, 10.64), 'post': (451, 644, 212, 22, None), 'post_in': (451, 680, 212, 14, None), 'post_side': (451, 697, 212, 8, None),
        'tray': (1, 407, 338, 34, None), 'tray_side': (1, 390, 338, 16, None),
        'sleeve': (22, 481, 19, 336, None), 'sleeve_f': (45, 481, 19, 336, None), 'sleeve_in': (68, 481, 19, 336, None), 'column': (2, 481, 15, 316, None), 'mast': (804, 952, 218, 70, None),
        'shutter': (562, 480, 32, 160, None), 'shutter2': (578, 480, 32, 160, None), 'portal': (651, 479, 122, 162, None), 'portal_in': (775, 484, 122, 157, None),
        'white': (850, 6, 30, 190, None), 'panel': (765, 4, 78, 112, None), 'panel_low': (765, 138, 78, 70, None), 'seam': (129, 480, 22, 136, None), 'patch': (190, 764, 78, 34, None),
        'cabdoor': (190, 480, 78, 161, None), 'cabside': (154, 480, 34, 161, None), 'opcab': (270, 480, 43, 161, None), 'opcab_m': (312, 480, -41, 161, None), 'window': (396, 532, 34, 54, None), 'front': (316, 480, 126, 161, None),
        'ribs': (446, 480, 80, 160, None), 'rib': (486, 480, 9, 160, None), 'rib2': (496, 480, 9, 160, None), 'black': (100, 556, 24, 60, None),
        'plate': (425, 393, 76, 34, None), 'grid': (343, 393, 76, 34, None), 'deck': (315, 643, 128, 25, None), 'deck_under': (315, 671, 128, 26, None),
        'disc_top': (666, 644, 176, 176, None), 'disc_under': (846, 644, 176, 160, None), 'beam_f': (826, 847, 196, 19, None), 'beam_t': (826, 824, 196, 19, None), 'beam_u': (826, 870, 196, 19, None),
        'axle': (418, 708, 142, 34, None), 'axle_f': (454, 746, 70, 34, None), 'tyre': (91, 629, 54, 54, None), 'tread': (91, 688, 28, 126, None), 'hazard': (857, 808, 163, 10, None),
        'rail': (404, 828, 340, 6, None), 'stringer': (2, 846, 750, 10, None), 'stringer_in': (2, 868, 750, 10, None), 'stringer_t': (2, 838, 750, 5, None), 'box': (528, 374, 64, 84, None), 'steel': (479, 784, 28, 36, None),
        'motor': (190, 764, 78, 34, None), 'lamp': (758, 864, 44, 24, None), 'flange': (903, 893, 56, 56, None), 'foot': (967, 893, 56, 56, None), 'warn': (416, 784, 58, 38, None)}

    def uv(self, name, s, t):
        x, y, w, h, _ = self.at[name]
        return (x + 0.5 + s * (w - 1)) / self.size, 1 - (y + 0.5 + (1 - t) * (h - 1)) / self.size


# ---------------------------------------------------------------- small helpers on the kit's nodes
def bar(n, a, b, w, h, mat, up=(0, 1, 0), faces='LRBT', ends=None, mats=None):
    """A box from a to b (w across, h along `up`); the picture runs along it. faces: L R (across), B T (up), as seen looking from a to b."""
    a, b = np.asarray(a, float), np.asarray(b, float); d = b - a; L = np.linalg.norm(d); d = d / L
    u = np.asarray(up, float); u = u - d * (u @ d); u /= np.linalg.norm(u); r = np.cross(d, u); mats = mats or {}
    for f in faces:
        m, k, q = {'L': (-r, w, h), 'R': (r, w, h), 'B': (-u, h, w), 'T': (u, h, w)}[f]
        q = np.cross(m, d) * q / 2; c = m * k / 2
        n.quad(a + c - q, b + c - q, b + c + q, a + c + q, mats.get(f, mat))
    if ends:
        for p, s in ((a, -1), (b, 1)):
            q = [p + r * w / 2 * i * s + u * h / 2 * j for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))]; n.quad(*q, ends)


def drum(n, r, y0, y1, seg, mats, r1=None, at=(0, 0), rows=1, a0=0.0, a1=360.0, along=False):
    """An upright cylinder; each facet shows the whole picture (mats take turns). along: the picture's length runs upwards."""
    r1 = r if r1 is None else r1; mats = [mats] if isinstance(mats, str) else mats
    for i in range(seg):
        a, b = (math.radians(a0 + (a1 - a0) * (i + k) / seg) for k in (0, 1))
        p = lambda t, q, y: (at[0] + q * math.sin(t), y, at[1] - q * math.cos(t)); nn = lambda t: (math.sin(t), 0.0, -math.cos(t))
        if along: n.quad(p(a, r, y0), p(a, r1, y1), p(b, r1, y1), p(b, r, y0), mats[i % len(mats)], rep=(1, 1), smooth=[nn(a), nn(a), nn(b), nn(b)])
        else: n.quad(p(b, r, y0), p(a, r, y0), p(a, r1, y1), p(b, r1, y1), mats[i % len(mats)], rep=(1, rows), smooth=[nn(b), nn(a), nn(a), nn(b)])


def disc(n, r, y, up, mat, seg=16, at=(0, 0), r0=0.0, half=0.49):
    """A flat ring or disc that shows a round picture."""
    x, yy, w, h, _ = n.kit.atlas.at[mat]; ps = [2 * math.pi * i / seg for i in range(seg + 1)]
    uv = lambda t, q: n.kit.atlas.uv(mat, 0.5 + half * q / r * math.sin(t), 0.5 + half * q / r * math.cos(t) * (w / h if h < w else 1.0) * (h / w if h < w else 1.0))
    P = lambda t, q: (at[0] + q * math.sin(t), y, at[1] - q * math.cos(t))
    if r0 <= 0: n._add([P(t, r) for t in ps[:-1]], [(0, up, 0)] * seg, [uv(t, r) for t in ps[:-1]], [(0, i, i + 1) for i in range(1, seg - 1)])
    else:
        for a, b in zip(ps, ps[1:]): n._add([P(a, r0), P(b, r0), P(b, r), P(a, r)], [(0, up, 0)] * 4, [uv(a, r0), uv(b, r0), uv(b, r), uv(a, r)], [(0, 1, 2), (0, 2, 3)])


def shell(n, glass, half, y0, y1, zt, L, detail, panes):
    """One tunnel section: tail at zt (towards the tower), front at zt - L."""
    zf = zt - L; c = 0.08
    if not glass:
        n.box(-half, half, y0 + c, y1 - c, zf, zt, 'wall', faces='LR')
    else:
        lo, hi = y0 + 0.25, y1 - 0.18; k = max(3, round(L / 1.5)); step = L / k
        for s in (-1, 1):
            n.quad(*[(s * half, y, z) for y, z in (((y0 + c, zf), (y0 + c, zt), (lo, zt), (lo, zf)) if s < 0 else ((y0 + c, zt), (y0 + c, zf), (lo, zf), (lo, zt)))], 'beam_lo', rep=(1, 1))
            n.quad(*[(s * half, y, z) for y, z in (((hi, zf), (hi, zt), (y1 - c, zt), (y1 - c, zf)) if s < 0 else ((hi, zt), (hi, zf), (y1 - c, zf), (y1 - c, zt)))], 'beam_hi', rep=(1, 1))
            panes.append((n, s, half - 0.03, lo, hi, zf, zt))
            for i in range(k + 1):
                z = min(max(zt - i * step, zf + 0.07), zt - 0.07)
                bar(n, (s * (half - 0.02), lo, z), (s * (half - 0.02), hi, z), 0.14, 0.04, 'post', up=(s, 0, 0), faces='LRBT' if detail else 'T', mats={'L': 'post_side', 'R': 'post_side', 'B': 'post_in'})
                if detail and i < k:
                    zb = z - step; a, b = ((lo, z), (hi, zb)) if i % 2 else ((hi, z), (lo, zb))
                    bar(n, (s * (half - 0.02), *a), (s * (half - 0.02), *b), 0.045, 0.035, 'post', up=(s, 0, 0), faces='LRBT', mats={'L': 'post_side', 'R': 'post_side', 'B': 'post_in'})       # as X-Plane's: only the inner sides shine at night
        if detail:
            n.quad((-half + .1, y0 + 0.2, zt), (half - .1, y0 + 0.2, zt), (half - .1, y0 + 0.2, zf), (-half + .1, y0 + 0.2, zf), 'carpet', rep=(1, 1))
            n.quad((-half + .1, y1 - 0.12, zf), (half - .1, y1 - 0.12, zf), (half - .1, y1 - 0.12, zt), (-half + .1, y1 - 0.12, zt), 'ceiling', rep=(1, 1))
    m = 2 if L > 13 else 1
    long = lambda a, b, mat, rep: n.quad((a[0], a[1], zt), (a[0], a[1], zf), (b[0], b[1], zf), (b[0], b[1], zt), mat, rep=rep)       # right side: along the tunnel, from low to high
    for s in (-1, 1):
        for a, b, mat in (((half, y1 - c), (half - c, y1), 'trim'), ((half - c, y0), (half, y0 + c), 'shade')):
            if s > 0: long(a, b, mat, (1, 1))
            else: n.quad((-a[0], a[1], zf), (-a[0], a[1], zt), (-b[0], b[1], zt), (-b[0], b[1], zf), mat, rep=(1, 1))
    # roof and floor: the picture's length runs along the tunnel
    w = half - c
    for i in range(m):
        z0, z1 = zt - L * i / m, zt - L * (i + 1) / m
        n.quad((w, y1, z0), (w, y1, z1), (-w, y1, z1), (-w, y1, z0), 'roof', rep=(1, 1))
        n.quad((-w, y0, z0), (-w, y0, z1), (w, y0, z1), (w, y0, z0), 'under', rep=(1, 1))
    if not detail: n.quad((-half, y0, zt), (half, y0, zt), (half, y1, zt), (-half, y1, zt), 'black')


def rim(n, half, y0, y1, z, inner, detail):
    """The thick end frame at the tail of a section and its rubber seal round the smaller section (inner = half, y0, y1)."""
    e = 0.05; h, a, b = half + e, y0 - e, y1 + e; hi, ai, bi = inner; z0, z1 = z - 0.16, z + 0.02
    for x0, x1, p, q in ((-h, -hi - .01, a, b), (hi + .01, h, a, b), (-hi - .01, hi + .01, a, ai - .01), (-hi - .01, hi + .01, bi + .01, b)):
        n.quad((x0, p, z1), (x1, p, z1), (x1, q, z1), (x0, q, z1), 'black')
    n.box(-h, h, a, b, z0, z1, 'seam', faces='LRBT' if detail else 'LRT', B='shade')
    if detail: n.box(-h, h, a, b, z0, z1, 'seam', faces='F')


def rails(n, pts, h=1.10, posts=1.2, mat='rail', t=0.035, low=0.55):
    P = [np.asarray(p, float) for p in pts]; up = np.array([0, h, 0])
    for a, b in zip(P, P[1:]):
        k = max(1, round(np.linalg.norm(b - a) / posts)); d = (b - a) / np.linalg.norm(b - a); side = (0, 1, 0) if abs(d[1]) < 0.95 else (1, 0, 0)
        bar(n, a + up, b + up, t, t, mat, side); bar(n, a + up * low, b + up * low, t * .8, t * .8, mat, side)
        for i in range(k + 1): q = a + (b - a) * i / k; bar(n, q, q + up, t, t, mat, (0, 0, 1))


# ---------------------------------------------------------------- the bridge
def bridge(kit, size, glass, detail=True):
    root = kit.obj(); panes = []; L = SECTION[size]; P0, P1 = -30.0, 30.0
    # empty triangles at the far corners: whatever measures the object's size without its animations sees the longest bridge
    for x, y, z in ((-4, 0, 3), (4, 14, 3), (-4, 0, -RANGE[size][1] - 4), (4, 14, -RANGE[size][1] - 4)): root._add([(x, y, z)] * 3, [(0, 1, 0)] * 3, [(0.5, 0.5)] * 3, [(0, 1, 2)])
    # ---- tower: its own mast (thicker than the airport's, so it hides that one), a stair tower on the airport's drum, the upper drum and the portal
    drum(root, 0.47, 0.05, 6.4, 12 if detail else 6, 'mast_v', along=True)
    if detail: disc(root, 0.66, 0.10, 1, 'foot', 12, half=0.45); drum(root, 0.66, 0.0, 0.10, 12, 'white')
    t = root.move(FLOOR, [(0, (0, 0, 0)), (20, (0, 20, 0))]); seg = 16 if detail else 8
    drum(t, 1.12, -3.90, 0.42, seg, ['panel_low', 'white', 'panel', 'white'] if detail else 'white', rows=2)
    drum(t, 1.34, 0.42, 3.26, seg, ['shutter', 'shutter2']); disc(t, 1.34, 0.42, -1, 'disc_under', seg)
    drum(t, 1.42, 3.26, 3.40, seg, 'seam'); disc(t, 1.42, 3.40, 1, 'disc_top', seg); disc(t, 1.42, 3.26, -1, 'white', seg, r0=1.30)
    t.box(-1.22, 1.22, 0.36, 3.34, -1.42, -0.80, 'seam', faces='LRBT', B='shade')
    for x0, x1, y0, y1 in ((-1.22, -0.86, 0.36, 3.34), (0.86, 1.22, 0.36, 3.34), (-0.86, 0.86, 2.98, 3.34), (-0.86, 0.86, 0.36, 0.56)): t.quad((x1, y0, -1.42), (x0, y0, -1.42), (x0, y1, -1.42), (x1, y1, -1.42), 'white')
    t.quad((-1.22, 0.36, -0.80), (1.22, 0.36, -0.80), (1.22, 3.34, -0.80), (-1.22, 3.34, -0.80), 'white')
    if detail:
        for s in (-1, 1): t.quad(*[(x, y, -1.425) for x, y in ((s * 1.04 + .06, .5), (s * 1.04 - .06, .5), (s * 1.04 - .06, 3.0), (s * 1.04 + .06, 3.0))], 'steel')
        t.box(-0.45, 0.45, 0.05, 0.36, -1.20, 0.2, 'steel', faces='LRBF')
    # ---- tunnel
    p = t.placed(0, 0, 0).turn((1, 0, 0), PITCH, [(P0, P0), (P1, P1)], at=(0, 0, -AXIS))
    E0, E1 = RANGE[size][0] - AXIS, RANGE[size][1] - AXIS; o = p.placed(0, 0, -AXIS)
    A = (0.83, 0.60, 2.95); M = (0.93, 0.45, 3.10); O = (1.03, 0.30, 3.25)
    shell(o, glass, *A, -0.25, L, detail, panes)
    if detail:
        for s in (0, 1): o.quad(*[(x, y, z) for x, y, z in (((-.86, .5, -.45), (-.86, .5, .42), (-.86, 3.0, .42), (-.86, 3.0, -.45)) if s else ((.86, .5, .42), (.86, .5, -.45), (.86, 3.0, -.45), (.86, 3.0, .42)))], 'ribs')
        o.quad((-.86, 3.0, .42), (.86, 3.0, .42), (.86, 3.0, -.45), (-.86, 3.0, -.45), 'rib'); o.quad((.86, .5, .42), (-.86, .5, .42), (-.86, .5, -.45), (.86, .5, -.45), 'rib')
        bar(o, (0.45, 3.02, -0.4), (0.45, 3.02, -L), 0.22, 0.12, 'tray', faces='LRT', mats={'L': 'tray_side', 'R': 'tray_side'})
    mid = o.move(LEN, [(RANGE[size][k], (0, 0, -(E - 0.70) / 2)) for k, E in ((0, E0), (1, E1))])                                  # its middle stays half way
    shell(mid, glass, *M, L / 2, L, detail, panes); rim(mid, *M, L / 2, A, detail)
    c = o.move(LEN, [(RANGE[size][k], (0, 0, -E)) for k, E in ((0, E0), (1, E1))])                                                 # frame of the cab's pivot
    shell(c, glass, *O, 0.95 + L, L, detail, panes); rim(c, *O, 0.95 + L, M, detail)
    if detail: bar(c, (0.45, 3.31, 0.95 + L), (0.45, 3.31, 1.6), 0.22, 0.12, 'tray', faces='LRT', ends='steel', mats={'L': 'tray_side', 'R': 'tray_side'})
    # ---- fixed back of the cab: a drum, its roof, the side door with the landing
    drum(c, 1.48, -0.12, 3.42, seg, ['shutter', 'shutter2']); drum(c, 1.55, 3.42, 3.54, seg, 'seam'); disc(c, 1.55, 3.54, 1, 'disc_top', seg); disc(c, 1.48, -0.12, -1, 'disc_under', seg)
    c.box(0.95, 1.62, -0.10, 3.05, -0.72, 0.72, 'cabside', faces='FKTB', T='panel_low', B='grid'); c.quad((1.62, -0.10, 0.72), (1.62, -0.10, -0.72), (1.62, 3.05, -0.72), (1.62, 3.05, 0.72), 'cabdoor')
    c.box(1.55, 2.32, -0.16, -0.02, -0.62, 0.52, 'steel', faces='LRBFK', B='grid'); c.quad((1.55, -0.02, 0.52), (2.32, -0.02, 0.52), (2.32, -0.02, -0.62), (1.55, -0.02, -0.62), 'plate')
    if detail:
        rails(c, [(1.64, -0.02, -0.60), (2.28, -0.02, -0.60), (2.28, -0.02, 0.50)]); c.box(1.63, 1.70, 2.62, 2.74, -0.10, 0.10, 'lamp')
        for z in (-0.45, 0.35): bar(c, (1.10, -0.22, z), (2.28, -0.22, z), 0.08, 0.13, 'steel', ends='steel')
    # ---- legs: sleeves and motors on the outer tunnel, a portal round it, dark columns that slide in them
    for s in (-1, 1):
        x0, x1 = sorted((s * 1.07, s * 1.37)); z0, z1 = LEG - 0.15, LEG + 0.15
        c.box(x0, x1, -1.40, 3.20, z0, z1, 'sleeve_f', faces='LRFK', **{'L' if s < 0 else 'R': 'sleeve', 'R' if s < 0 else 'L': 'sleeve_in'})
        c.box(x0 - .03, x1 + .03, -1.46, -1.34, z0 - .03, z1 + .03, 'steel'); c.box(x0 - .03, x1 + .03, 3.20, 3.56, z0 - .03, z1 + .03, 'panel_low', faces='LRFKT')
        if detail: c.box(s * 1.22 - .10, s * 1.22 + .10, 3.56, 3.72, LEG - .10, LEG + .10, 'steel', faces='LRFKT')
    bar(c, (-1.07, 0.16, LEG), (1.07, 0.16, LEG), 0.30, 0.24, 'beam_f', mats={'T': 'beam_t', 'B': 'beam_u'}); bar(c, (-1.07, 3.39, LEG), (1.07, 3.39, LEG), 0.26, 0.20, 'beam_f', mats={'T': 'beam_t', 'B': 'beam_u'})
    g = c.move(LEGS, [(0, (0, 0, 0)), (20, (0, -20, 0))]).placed(0, 0, LEG)                                                        # ground at y 0
    for s in (-1, 1): g.box(s * 1.22 - 0.115, s * 1.22 + 0.115, 1.22, 8.95, -0.115, 0.115, 'column', faces='LRFK')
    bar(g, (-1.42, 1.08, 0), (1.42, 1.08, 0), 0.34, 0.30, 'beam_f', ends='steel', mats={'T': 'beam_t', 'B': 'beam_u'})
    for y in (3.05, 4.90): bar(g, (-1.11, y, 0), (1.11, y, 0), 0.12, 0.14, 'post', faces='LRBT')
    if detail:
        for a, b in ((1.30, 3.0), (3.12, 4.83), (4.97, 6.55)):
            for s in (-1, 1): bar(g, (s * 1.08, a, s * 0.03), (-s * 1.08, b, s * 0.03), 0.045, 0.045, 'post')
        bar(g, (-1.11, 6.60, 0), (1.11, 6.60, 0), 0.10, 0.12, 'post'); g.box(-0.30, 0.42, 1.23, 1.66, -0.28, 0.28, 'motor', faces='LRFKT'); g.box(0.62, 0.98, 1.23, 1.72, -0.20, 0.20, 'box', faces='LRFKT')
        g.box(-1.36, -1.30, 1.30, 1.50, -0.18, 0.18, 'warn', faces='LR')
    b = g.turn((0, 1, 0), STEER, [(-180, 180), (180, -180)])
    if detail: drum(b, 0.24, 0.62, 0.94, 10, 'steel')
    bar(b, (-0.42, 0.60, 0), (0.42, 0.60, 0), 0.62, 0.24, 'axle_f', ends='axle_f', mats={'T': 'axle', 'B': 'axle'}); bar(b, (-0.44, 0.46, 0), (0.44, 0.46, 0), 0.16, 0.16, 'steel')
    if detail:                                                                                                                  # guard before and behind the wheels
        for s in (-1, 1):
            bar(b, (-0.86, 0.30, s * 0.64), (0.86, 0.30, s * 0.64), 0.05, 0.14, 'hazard', ends='steel', mats={'T': 'steel', 'B': 'steel'})
            for x in (-0.30, 0.30): bar(b, (x, 0.52, s * 0.28), (x, 0.32, s * 0.63), 0.07, 0.07, 'steel')
    for s, ref in ((-1, WHEEL_L), (1, WHEEL_R)):
        w = b.turn((1, 0, 0), ref, [(-360, 360), (360, -360)], at=(0, WHEEL_R_M, 0)); q = 18 if detail else 8; r = WHEEL_R_M; a0, a1 = sorted((s * (WHEEL_X - 0.17), s * (WHEEL_X + 0.17)))
        for i in range(q):
            ta, tb = (2 * math.pi * (i + k) / q for k in (0, 1)); pt = lambda T, x, f=1.0: (x, r + f * r * math.cos(T), f * r * math.sin(T)); nn = lambda T: (0, math.cos(T), math.sin(T))
            w.quad(pt(ta, a0), pt(ta, a1), pt(tb, a1), pt(tb, a0), 'tread', smooth=[nn(ta), nn(ta), nn(tb), nn(tb)])
        w.face_disc(a1 if s > 0 else a0, r, s, 'tyre', q, (0, r, 0)); w.face_disc(a0 if s > 0 else a1, r, -s, 'tyre', q, (0, r, 0))
    # ---- service stairs down to the ground
    hx, hy, hz, ls = STAIR; st = c.turn((1, 0, 0), STAIRS, [(-90, -90), (90, 90)], at=(0, hy, hz)).placed(hx, hy, hz); a0 = math.radians(43.5)
    for s in (-1, 1):
        bar(st, (s * 0.35, -0.04, 0), (s * 0.35, -0.04, ls), 0.05, 0.22, 'stringer', mats={'L': 'stringer_in', 'R': 'stringer_in', 'T': 'stringer_t', 'B': 'stringer_t'} if s > 0 else {'T': 'stringer_t', 'B': 'stringer_t'})
        if detail:
            k = 9; up = np.array([0, math.cos(a0), -math.sin(a0)])                                                                  # posts stand upright when the stairs hang at 43.5 deg
            f = lambda z, h: np.array([s * 0.35, 0.06, z]) + up * h
            for i in range(k + 1): z = 0.80 + (ls - 1.0) * i / k; bar(st, f(z, 0), f(z, 1.05), 0.032, 0.032, 'rail', (1, 0, 0))
            bar(st, f(0.72, 1.05), f(ls - 0.12, 1.05), 0.042, 0.042, 'rail', (1, 0, 0)); bar(st, f(0.72, 0.55), f(ls - 0.12, 0.55), 0.03, 0.03, 'rail', (1, 0, 0))
        w = st.placed(s * 0.45, 0, ls)
        for i in range(8 if detail else 5):
            q = 8 if detail else 5; ta, tb = (2 * math.pi * (i + k) / q for k in (0, 1)); pt = lambda T, x: (x, STAIR_R * math.cos(T), STAIR_R * math.sin(T)); w.quad(pt(ta, -.04), pt(ta, .04), pt(tb, .04), pt(tb, -.04), 'black')
        w.face_disc(0.04, STAIR_R, 1, 'black', 8); w.face_disc(-0.04, STAIR_R, -1, 'black', 8)
    if detail:
        k = 42; d, u = np.array([0, math.sin(a0), math.cos(a0)]) * -0.13, np.array([0, math.cos(a0), -math.sin(a0)])               # half a tread's depth, level at 43.5 deg
        for i in range(1, k):
            m = np.array([0, -0.02, ls * i / k]); x = np.array([0.325, 0, 0])
            f, r = m - d, m + d                                                                                                   # front edge (towards the foot), rear edge
            st.quad(f - x, f + x, r + x, r - x, 'plate') if np.cross(2 * x, r - f)[1] > 0 else st.quad(f + x, f - x, r - x, r + x, 'plate')
            e = u * 0.035; st.quad(r - x - e, r + x - e, f + x - e, f - x - e, 'steel'); st.quad(f - x - e, f + x - e, f + x, f - x, 'steel')
    else: st.quad((-.33, 0, ls), (.33, 0, ls), (.33, 0, 0), (-.33, 0, 0), 'plate'); st.quad((-.33, -.1, 0), (.33, -.1, 0), (.33, -.1, ls), (-.33, -.1, ls), 'steel')
    # ---- turning front: always level (the tunnel's pitch is taken out), a cab whose left half reaches over the open door leaf
    f = c.turn((1, 0, 0), PITCH, [(P0, -P0), (P1, -P1)]).turn((0, 1, 0), CAB, [(-180, 180), (180, -180)])
    XL, XR, ZB, ZF = -1.52, 1.12, -1.22, -1.95; WL, WR, BAY = -2.10 - ASIDE, 1.02 - ASIDE, 0.25
    f.box(XL, XR, -0.10, 3.22, ZF, ZB, 'opcab', faces='LRFKTB', L='opcab_m', F='front', K='portal_in', T='roof_cab', B='deck_under')
    f.box(XL - .05, XR + .05, 3.22, 3.34, ZF - .05, ZB + .05, 'seam', faces='LRFKTB')
    if detail:
        f.box(XL + .25, XL + .95, 3.34, 3.62, ZF + .1, ZB - .12, 'box'); f.box(XR - .7, XR - .2, 3.34, 3.50, ZF + .15, ZB - .2, 'steel')
    #      frame that holds the canopy
    for x0, x1, y0, y1 in ((WL - .06, WL + .08, -0.12, 3.06), (WR - .08, WR + .06, -0.12, 3.06), (WL + .08, WR - .08, 2.90, 3.06)): f.box(x0, x1, y0, y1, ZF - .14, ZF + .03, 'white')
    #      the part left of the cab closes with a bay, from its corner to the frame: the operator looks at the open door through its window
    at = lambda q, y, off=0.0: (XL + (WL - XL) * q - .25 * off, y, ZF + BAY * (1 - q) + off); XP = XL + .06
    for a, b, m in ((-0.10, 1.06, 'panel_low'), (1.06, 2.98, 'panel')): f.quad(at(1, a), at(0, a), at(0, b), at(1, b), m)
    f.poly([at(1, 2.98), at(0, 2.98), (XL, 2.98, ZF)], (0, 1, 0), 'white'); f.poly([at(0, -.10), at(1, -.10), (XL, -.10, ZF)], (0, -1, 0), 'steel')
    f.quad(at(.80, 1.16, .012), at(.22, 1.16, .012), at(.22, 2.12, .012), at(.80, 2.12, .012), 'window')
    f.quad((XP, -0.05, ZF - .04), (WL, -0.05, ZF - .04), (WL, 2.95, ZF - .04), (XP, 2.95, ZF - .04), 'white')
    #      floor in front of the cab
    f.quad((WL, 0, ZF), (WR, 0, ZF), (WR, 0, -REACH), (WL, 0, -REACH), 'deck'); f.quad((WR, -0.09, ZF), (WL, -0.09, ZF), (WL, -0.09, -REACH + .04), (WR, -0.09, -REACH + .04), 'deck_under')
    f.quad((WR, -0.09, -REACH + .04), (WL, -0.09, -REACH + .04), (WL, 0, -REACH), (WR, 0, -REACH), 'hazard')
    for x, s in ((WL, -1), (WR, 1)): f.quad(*[(x + s * o, y, z) for o, y, z in (((.1, -.09, -REACH + .04), (.1, -.09, ZF), (0, 0, ZF), (0, 0, -REACH)) if s < 0 else ((.1, -.09, ZF), (.1, -.09, -REACH + .04), (0, 0, -REACH), (0, 0, ZF)))], 'hazard')      # its sides lean out under the canopy: no gap to see the ground through
    if detail:
        f.rod((WL + .03, -0.14, -REACH + .12), (WR - .03, -0.14, -REACH + .12), 0.055, 'black', 8, caps=True)
        for x in (-2.0, -1.1, -0.2, 0.5): bar(f, (x, -0.13, ZF), (x, -0.13, -REACH + .16), 0.08, 0.08, 'steel')
        for x in (XL + .15, XR - .15): f.box(x - .09, x + .09, 3.36, 3.48, ZF - .05, ZF + .08, 'lamp')
    canopy(f, WL, WR, ZF - .10, detail)
    # ---- amber beacons while it moves
    on = f.shown(LAMPS, 0.5, 1.5)
    for x, y, z in ((XL + .1, 3.70, ZB - .3), (XR - .1, 3.60, ZB - .3)):
        if detail: f.rod((x, 3.34, z), (x, y - .02, z), 0.03, 'steel', 6); f.rod((x, y - .06, z), (x, y + .08, z), 0.055, 'lamp', 8, caps=True)
        r = on.turn((0, 1, 0), TIME, [(0, 0), (1, 360)], at=(x, y, z)); r.anim.insert(-2, '\tANIM_keyframe_loop\t1'); r.ops = []; r.light('HGV_roto_beacon_fwd', x, y, z); r.light('HGV_roto_beacon_aft', x, y, z)
    glazed = []
    for n, s, x, y0, y1, zf, zt in panes: glazed.append((n, [(-x, y0, zf), (-x, y0, zt), (-x, y1, zt), (-x, y1, zf)] if s < 0 else [(x, y0, zt), (x, y0, zf), (x, y1, zf), (x, y1, zt)]))
    return root, glazed


def contour(y):
    """Middle of the cushion behind the floor's front edge at the height y: SOFT square to the skin."""
    d = lambda h: float(np.interp(h, [a for a, _ in SKIN], [b for _, b in SKIN])); s = (d(y + .1) - d(y - .1)) / .2
    return d(y) - SOFT * math.sqrt(1 + s * s)


def canopy(f, xl, xr, zb, detail):
    """Folding hood whose front edge follows the skin of the upper deck. Four pieces slide into each other (CANOPY 0 folded, 1 at the skin)."""
    TOP = 2.22; top = lambda t: 2.86 + (TOP - 2.86) * t; lev = [-0.05, 0.40, 0.80, 1.15, 1.45, 1.70, 1.90, 2.06, TOP] if detail else [-0.05, 1.0, 1.7, TOP]; steps = 8 if detail else 1; parts = 4 if detail else 1
    def hoop(t, k):
        fold = 0.0 if k % 2 == 0 else 0.07; s = top(t) / TOP; out = []
        for side, x in ((-1, xl), (1, xr)):
            row = [np.array([x + side * (0.02 + fold), y * s if y > 0 else y, zb + (-REACH - contour(y) - zb) * t]) for y in lev]; out.append(row)
        lift = np.array([0, fold, 0]); out[0][-1] = out[0][-1] + lift; out[1][-1] = out[1][-1] + lift
        return out
    for q in range(parts):
        n = f.move(CANOPY, [(0, (0, 0, TRAVEL * (q + 1) / parts)), (1, (0, 0, 0))])
        for k in range(q * steps // parts, (q + 1) * steps // parts):
            a, b = hoop(k / steps, k), hoop((k + 1) / steps, k + 1); m = 'rib' if k % 2 else 'rib2'
            for side in (0, 1):
                for j in range(len(lev) - 1):
                    p = [a[side][j], b[side][j], b[side][j + 1], a[side][j + 1]]; p = p if side else [p[1], p[0], p[3], p[2]]
                    i = np.array([0.01 if side == 0 else -0.01, 0, 0]); n.quad(*p, m); n.quad(p[1] + i, p[0] + i, p[3] + i, p[2] + i, m)
            p = [b[0][-1], a[0][-1], a[1][-1], b[1][-1]]; p = p if np.cross(p[1] - p[0], p[3] - p[0])[1] > 0 else p[::-1]
            i = np.array([0, -0.01, 0]); n.quad(*p, m); n.quad(p[1] + i, p[0] + i, p[3] + i, p[2] + i, m)
        if q == parts - 1:
            e = hoop(1.0, 0); w = 0.12
            for side in (0, 1):
                s = 1 if side else -1
                for a, b in zip(e[side], e[side][1:]):
                    d = (b - a) / np.linalg.norm(b - a); bar(n, a - d * .02, b + d * .02, w, 0.10, 'black', (s, 0, 0))
            a, b = e[0][-1], e[1][-1]; tilt = np.array([0, 0.79, 0.61]); bar(n, a - [.05, 0, 0], b + [.05, 0, 0], w, 0.10, 'black', tilt)


JetwayTexture.at['mast_v'] = (804, 952, 218, 12, None); JetwayTexture.at['roof_cab'] = (290, 742, 124, 38, None)


# ---------------------------------------------------------------- writer (as the kit's, with two levels of detail and the panes last)
def write(path, texture, title, levels):
    """levels: [(near, far, root, panes)]"""
    vt, idx, body = [], [], []
    def tris(v, f, pad):
        base, start = len(vt), len(idx); vt.extend('VT\t%.4f\t%.4f\t%.4f\t%.3f\t%.3f\t%.3f\t%.5f\t%.5f' % tuple(q) for q in v); idx.extend(base + i for t in f for i in t); body.append(f'{pad}TRIS\t{start}\t{len(idx) - start}')
    def emit(node, depth, glass):
        mark = len(body); pad = '\t' * depth
        if node.anim: body.append(pad + 'ANIM_begin'); body.extend(pad + '\t' + l for l in node.anim); pad += '\t'; depth += 1
        head = len(body); v, f = (node.v, node.f) if glass is None else glass.get(id(node.v), ([], []))
        if f: tris(v, f, pad)
        if glass is None: body.extend(pad + l for l in node.extra)
        for c in node.kids: emit(c, depth, glass)
        if len(body) == head: del body[mark:]; return
        if node.anim: body.append('\t' * (depth - 1) + 'ANIM_end')
    n0 = 0; counts = []
    for near, far, root, panes in levels:
        body.append(f'ATTR_LOD\t{near}\t{far}')
        emit(root, 1, None); glass = {}
        for n, q in panes:
            tmp = Node(n.kit); tmp.m = n.m; tmp.quad(*q, 'pane'); v, f = glass.setdefault(id(n.v), ([], [])); base = len(v); v.extend(tmp.v); f.extend((a + base, b + base, c + base) for a, b, c in tmp.f)
        if glass: emit(root, 1, glass)
        counts.append((len(idx) - n0) // 3); n0 = len(idx)
    head = ['I', '800', 'OBJ', '', f'TEXTURE\t{texture}_ALB.png', f'TEXTURE_LIT\t{texture}_LIT.png', f'TEXTURE_NORMAL\t{texture}_NML.png', 'NORMAL_METALNESS', 'GLOBAL_specular\t1.0', f'POINT_COUNTS\t{len(vt)}\t0\t0\t{len(idx)}', '']
    k = len(idx) - len(idx) % 10
    lines = ['IDX10\t' + '\t'.join(map(str, idx[s:s + 10])) for s in range(0, k, 10)] + [f'IDX\t{x}' for x in idx[k:]]
    with open(path, 'w', encoding='ascii') as f: f.write('\n'.join(head + vt + [''] + lines + ['', f'# {title} (tools/ground/make_upper_bridge.py), GPL-3.0-or-later'] + body) + '\n')
    return len(vt), counts


def main(out, texdir=''):
    os.makedirs(out, exist_ok=True); kit = Kit(JetwayTexture())
    for size in SECTION:
        for style, (colour, glass) in {'0': (1, False), '1': (1, True), '2': (2, False), '3': (2, True)}.items():
            a, b = bridge(kit, size, glass, True), bridge(kit, size, glass, False)
            v, t = write(os.path.join(out, f'a380x_upper_bridge_{size}{style}.obj'), f'{texdir}jetway_{colour}', 'A380 upper deck bridge', [(0, 400, *a), (400, 2500, *b)])
            print(size, style, v, 'vertices, triangles near/far', t, 'length %.1f .. %.1f m' % RANGE[size], os.path.getsize(os.path.join(out, f'a380x_upper_bridge_{size}{style}.obj')) // 1024, 'KB')


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else 'out', sys.argv[2] if len(sys.argv) > 2 else '')
