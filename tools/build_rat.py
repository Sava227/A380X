#!/usr/bin/env python3
"""Ram air turbine of the A380X: the 3D objects, their textures and the doors of its bay.

The bay and its two doors are part of the left inboard flap track fairing (objects/exterior/wings/
a380x_wing1.obj); they were exported without a motion. The turbine itself is made here, after the
drawings of the A380 Technical Training Manual (ATA 24, pages 51 and 57): two blades, a long blunt
spinner, a leg that folds FORWARD into the fairing, so the spinner points up into the bay.

    python3 build_rat.py <aircraft folder> <output folder>      writes the four files below <output>
        objects/exterior/wings/a380x_rat.obj        bay fittings, leg, gearbox, hub, blades, jack
        objects/exterior/wings/a380x_rat_blur.obj   the turning disc (blended, drawn as glass)
        objects/exterior/wings/a380x_wing1.obj      the aircraft's own file with hinged doors
        textures/exterior/wings/a380x_rat*.png
    python3 build_rat.py --acf <in.acf> <out.acf>               attaches the two objects

Datarefs (plugin A380XAvionics, docs/RAT.md); all of them are 0 without the plugin = stowed:
    a380x/xp12/elec/rat/stow_ratio   0 stowed .. 1 extended (doors first, then the leg)
    a380x/xp12/elec/rat/rotor_deg    angle shown by the rotor, 0 = blades in line with the leg (and the bay)
    a380x/xp12/elec/rat/pitch_deg    blade pitch above the fine stop
    a380x/xp12/elec/rat/blur_ratio   0 blades .. 1 disc

Object space: x left, y up, z forward (the aircraft attaches it turned by 180 degrees)."""
import math
import os
import re
import sys

import numpy as np

STOW = 'a380x/xp12/elec/rat/stow_ratio'
ROTOR = 'a380x/xp12/elec/rat/rotor_deg'
PITCH = 'a380x/xp12/elec/rat/pitch_deg'
BLUR = 'a380x/xp12/elec/rat/blur_ratio'
WINGS = 'objects/exterior/wings/'
TEX = 'textures/exterior/wings/'

# ------------------------------------------------------------------------------- where things are
PIVOT = np.array([9.658, -0.800, 2.030])   # hinge of the leg, at the aft end of the bay
CANT = 10.0                                 # the bay and the leg lean outboard towards the ground
LEG = 1.203                                 # hinge to the turbine shaft
LEAN = 5.0                                  # the extended leg points this much forward, the shaft stays level
DISC = 0.200                                # the blades turn this far in front of the leg
RADIUS = 0.815                              # 1.63 m diameter
LEG_UP = 93.8                               # degrees from hanging down to folded forward
DOOR_OPEN = 95.0
DOOR_KEYS = (0.0, 0.30)                     # stow_ratio: doors closed .. open
LEG_KEYS = (0.16, 1.0)
PITCH_MAX = 30.0


def smooth(t):
    t = min(1.0, max(0.0, t))
    return t * t * (3 - 2 * t)


def door_angle(s):
    return DOOR_OPEN * smooth((s - DOOR_KEYS[0]) / (DOOR_KEYS[1] - DOOR_KEYS[0]))


def leg_angle(s):
    """rotation about x: -LEG_UP folded, -LEAN extended"""
    return -LEAN - (LEG_UP - LEAN) * (1 - smooth((s - LEG_KEYS[0]) / (LEG_KEYS[1] - LEG_KEYS[0])))


KEYS = sorted({round(k, 4) for k in [0, 1] + [i / 25 for i in range(26)] + list(DOOR_KEYS) + list(LEG_KEYS)})


def rot(axis, deg):
    a = np.asarray(axis, float)
    a = a / np.linalg.norm(a)
    t = math.radians(deg)
    k = np.array([[0, -a[2], a[1]], [a[2], 0, -a[0]], [-a[1], a[0], 0]])
    return np.eye(3) + math.sin(t) * k + (1 - math.cos(t)) * k @ k


# --------------------------------------------------------------------------------------- geometry
class Mesh:
    """Triangles with a texture cell; normals are made at the end (faces within 38 degrees share one)."""

    def __init__(self):
        self.p, self.uv, self.t = [], [], []

    def add(self, points, uv, tris):
        o = len(self.p)
        self.p += [np.asarray(q, float) for q in points]
        self.uv += [tuple(q) for q in uv]
        self.t += [(a + o, b + o, c + o) for a, b, c in tris]
        return self

    def moved(self, m=None, d=(0, 0, 0)):
        o = Mesh()
        m = np.eye(3) if m is None else m
        o.p = [m @ q + np.asarray(d, float) for q in self.p]
        o.uv, o.t = list(self.uv), list(self.t)
        return o

    def join(self, other):
        return self.add(other.p, other.uv, other.t)

    def finish(self, crease=38.0):
        p, t = np.array(self.p), np.array(self.t)
        f = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]])
        area = np.linalg.norm(f, axis=1)
        keep = area > 1e-10
        t, f, area = t[keep], f[keep], area[keep]
        unit = f / area[:, None]
        at = {}
        for n, tri in enumerate(t):
            for i in tri:
                at.setdefault(tuple(np.round(p[i], 5)), []).append(n)
        lim = math.cos(math.radians(crease))
        out, index, seen = [], [], {}
        for n, tri in enumerate(t):
            for i in tri:
                near = at[tuple(np.round(p[i], 5))]
                s = sum((f[k] for k in near if unit[k] @ unit[n] > lim), np.zeros(3))
                s = s / np.linalg.norm(s)
                key = (tuple(np.round(p[i], 5)), tuple(np.round(s, 3)), tuple(np.round(self.uv[i], 5)))
                if key not in seen:
                    seen[key] = len(out)
                    out.append(np.concatenate([p[i], s, self.uv[i]]))
                index.append(seen[key])
        return np.array(out), np.array(index)


# texture cells: u0, v0, u1, v1 (v up), see paint()
CELL = {'leg': (0.00, 0.50, 0.50, 1.00), 'cast': (0.50, 0.75, 1.00, 1.00), 'spinner': (0.50, 0.50, 1.00, 0.75),
        'blade': (0.00, 0.00, 0.25, 0.50), 'steel': (0.25, 0.25, 0.50, 0.50), 'dark': (0.50, 0.25, 0.75, 0.50),
        'bracket': (0.75, 0.25, 1.00, 0.50), 'plate': (0.25, 0.00, 0.75, 0.25), 'line': (0.75, 0.00, 1.00, 0.25)}


def cell(name, u, v, inset=0.012):
    a, b, c, d = CELL[name]
    return (a + inset + (c - a - 2 * inset) * u, b + inset + (d - b - 2 * inset) * v)


def loft(rings, name, caps=(True, True), v_of=None):
    """rings: list of equally long closed point lists, counter-clockwise seen from the end they run to"""
    m, n, k = Mesh(), len(rings[0]), len(rings)
    r = [np.array(q, float) for q in rings]
    length = [0.0]
    for a, b in zip(r, r[1:]):
        length.append(length[-1] + float(np.linalg.norm(a.mean(0) - b.mean(0))) + 1e-6)
    pts, uv = [], []
    for j in range(k):
        for i in range(n + 1):
            pts.append(r[j][i % n])
            uv.append(cell(name, i / n, length[j] / length[-1]))
    tris = []
    for j in range(k - 1):
        for i in range(n):
            a, b = j * (n + 1) + i, (j + 1) * (n + 1) + i
            tris += [(a, a + 1, b + 1), (a, b + 1, b)]
    m.add(pts, uv, tris)
    for end, ring in ((0, r[0]), (1, r[-1])):
        if not caps[end]:
            continue
        c = ring.mean(0)
        q = [c] + list(ring)
        w = [cell(name, .5, .5)] + [cell(name, .5 + .3 * math.cos(2 * math.pi * i / n), .5 + .3 * math.sin(2 * math.pi * i / n)) for i in range(n)]
        f = [(0, 1 + (i + 1) % n, 1 + i) if end == 0 else (0, 1 + i, 1 + (i + 1) % n) for i in range(n)]
        m.add(q, w, f)
    return m


def frame(d):
    d = np.asarray(d, float)
    d = d / np.linalg.norm(d)
    a = np.cross(d, (0, 0, 1) if abs(d[2]) < .9 else (1, 0, 0))
    a /= np.linalg.norm(a)
    return d, a, np.cross(d, a)


def tube(p0, p1, r0, r1=None, name='steel', n=16, caps=(True, True), steps=None):
    """round bar; steps = [(fraction, radius)] for shoulders"""
    p0, p1 = np.asarray(p0, float), np.asarray(p1, float)
    _, a, b = frame(p1 - p0)
    steps = steps or [(0, r0), (1, r0 if r1 is None else r1)]
    rings = [[p0 + (p1 - p0) * f + r * (math.cos(2 * math.pi * i / n) * a + math.sin(2 * math.pi * i / n) * b) for i in range(n)]
             for f, r in steps]
    return loft(rings, name, caps)


def hose(points, r, name='dark', n=8):
    points = [np.asarray(q, float) for q in points]
    rings, a = [], None
    for i, q in enumerate(points):
        d = points[min(i + 1, len(points) - 1)] - points[max(i - 1, 0)]
        d = d / np.linalg.norm(d)
        a = frame(d)[1] if a is None else a - d * (a @ d)
        a = a / np.linalg.norm(a)
        b = np.cross(d, a)
        rings.append([q + r * (math.cos(2 * math.pi * k / n) * a + math.sin(2 * math.pi * k / n) * b) for k in range(n)])
    return loft(rings, name)


def block(sections, name, n=28):
    """sections along -y: (y, z centre, half depth z, half width x, squareness)"""
    rings = []
    for y, zc, hz, hx, e in sections:
        ring = []
        for i in range(n):
            t = 2 * math.pi * i / n
            c, s = math.cos(t), math.sin(t)
            ring.append((hx * math.copysign(abs(c) ** (2 / e), c), y, zc + hz * math.copysign(abs(s) ** (2 / e), s)))
        rings.append(ring)
    return loft(rings, name)


def slab(outline, x0, x1, name):
    """flat part in the y-z plane between two x"""
    a = [(x0, y, z) for y, z in outline]
    b = [(x1, y, z) for y, z in outline]
    area = sum(p[0] * q[1] - q[0] * p[1] for p, q in zip(outline, outline[1:] + outline[:1]))
    if (area > 0) != (x1 > x0):
        a.reverse()
        b.reverse()
    return loft([a, b], name)


def circle(r, y=0.0, z=0.0, n=20, start=0, end=360):
    return [(y + r * math.cos(math.radians(start + (end - start) * i / n)), z + r * math.sin(math.radians(start + (end - start) * i / n)))
            for i in range(n + (0 if end - start == 360 else 1))]


# ------------------------------------------------------------------------------------- the turbine
LEG_RINGS = [(.112, 0, .052, .050, 2.2), (.092, 0, .090, .084, 2.3), (.040, 0, .106, .102, 2.4), (-.060, 0, .112, .108, 2.5),   # generator
             (-.110, 0, .112, .108, 2.5), (-.116, 0, .118, .114, 2.5), (-.134, 0, .118, .114, 2.5), (-.140, 0, .112, .108, 2.5),
             (-.260, 0, .110, .106, 2.5), (-.266, 0, .117, .113, 2.5), (-.284, 0, .117, .113, 2.5), (-.290, 0, .108, .104, 2.5),
             (-.350, 0, .101, .097, 2.4), (-.420, 0, .090, .084, 2.3), (-.500, 0, .070, .065, 2.2), (-.600, 0, .058, .054, 2.1),       # strut
             (-.740, 0, .052, .049, 2.1), (-.890, 0, .051, .048, 2.1), (-.985, 0, .053, .050, 2.1), (-.991, 0, .072, .069, 2.2),
             (-1.023, 0, .072, .069, 2.2), (-1.029, 0, .058, .056, 2.2), (-1.090, .004, .066, .062, 2.4), (-1.155, .006, .078, .074, 2.6),   # gearbox
             (-1.215, .006, .084, .080, 2.8), (-1.273, .006, .078, .072, 2.6), (-1.303, .006, .058, .052, 2.4), (-1.315, .006, .030, .028, 2.2)]


def leg():
    m = block(LEG_RINGS, 'leg')
    m.join(tube((-.150, 0, 0), (.150, 0, 0), .070, name='cast', n=24))                                    # hinge barrel
    m.join(tube((-.128, -.300, -.008), (-.040, -.300, -.008), .034, name='cast')).join(tube((-.166, -.300, -.008), (-.120, -.300, -.008), .012, name='steel', n=12))                         # jack lug
    for y in (-.125, -.275):                                                                                # bolted flanges of the generator
        for i in range(10):
            a = 2 * math.pi * (i + .5) / 10
            x, z = .108 * math.cos(a), .112 * math.sin(a)
            m.join(tube((x, y + .014, z), (x, y - .014, z), .0065, name='steel', n=6))
    for i in range(8):                                                                                      # flange above the gearbox
        a = 2 * math.pi * (i + .5) / 8
        x, z = .064 * math.cos(a), .067 * math.sin(a)
        m.join(tube((x, -.983, z), (x, -1.031, z), .0055, name='steel', n=6))
    m.join(tube((0, 0, .040), (0, 0, DISC - .062), .070, name='cast', n=32, steps=[(0, .070), (.35, .082), (.60, .108), (.80, .130), (1, .134)])
           .moved(rot((1, 0, 0), LEAN), (0, -LEG, 0)))
    m.join(hose([(.070, .05, -.100), (.072, -.06, -.106), (.070, -.20, -.106), (.066, -.34, -.099), (.050, -.45, -.082), (.036, -.58, -.060), (.032, -.80, -.054),
                 (.032, -.90, -.053), (.034, -.965, -.056), (.042, -1.005, -.078), (.040, -1.075, -.070), (.038, -1.145, -.074)], .009, 'steel'))
    m.join(hose([(-.052, .05, -.108), (-.054, -.06, -.113), (-.052, -.20, -.113), (-.048, -.34, -.105), (-.034, -.45, -.088), (-.022, -.58, -.066), (-.018, -.80, -.058),
                 (-.018, -.90, -.057), (-.020, -.965, -.060)], .011))
    for y in (-.60, -.75, -.90):                                                                            # pipe clamps
        m.join(block([(y + .009, -.006, .064, .054, 2.1), (y - .009, -.006, .064, .054, 2.1)], 'steel', 24))
    m.join(block([(-.635, 0, .030, .0075, 5), (-.725, 0, .030, .0075, 5)], 'cast', 16).moved(d=(.052, 0, 0)))   # cover of the blade lock
    for side in (-1, 1):                                                                                    # data plate on the generator
        x = side * .1095
        q = [(x, -.160, .050), (x, -.160, -.050), (x, -.222, -.050), (x, -.222, .050)]
        w = [cell('plate', 0, 1), cell('plate', 1, 1), cell('plate', 1, 0), cell('plate', 0, 0)]
        m.add(q, w if side > 0 else [w[1], w[0], w[3], w[2]], [(0, 2, 1), (0, 3, 2)] if side > 0 else [(0, 1, 2), (0, 2, 3)])
    return m


def hub():
    """origin = centre of the blade plane, spinner towards +z"""
    prof = [(-.058, .000), (-.058, .140), (-.050, .148), (.052, .150), (.060, .146), (.068, .146), (.076, .150), (.160, .147), (.260, .139), (.330, .130),
            (.352, .122), (.366, .106), (.372, .080), (.374, .000)]
    n = 36
    rings = [[(max(r, 1e-4) * math.cos(2 * math.pi * i / n), max(r, 1e-4) * math.sin(2 * math.pi * i / n), z) for i in range(n)] for z, r in prof]
    m = loft(rings, 'spinner', (False, False))
    for i in range(8):                                                                                    # screws that hold the spinner
        a = 2 * math.pi * (i + .5) / 8
        c, s = math.cos(a), math.sin(a)
        m.join(tube((.146 * c, .146 * s, .092), (.1515 * c, .1515 * s, .092), .007, name='steel', n=8))
    return m


def blade():
    """points towards +y, origin = shaft; the turbine turns positive about +z"""
    def wing(t):
        """x from the nose, half thickness of a NACA 4-digit section"""
        return 5 * (.2969 * math.sqrt(t) - .1260 * t - .3516 * t * t + .2843 * t ** 3 - .1036 * t ** 4)
    span = [(.196, .060, .62), (.206, .118, .34), (.222, .146, .26), (.270, .160, .205), (.350, .167, .165), (.450, .167, .143), (.550, .160, .126),
            (.640, .145, .114), (.720, .123, .104), (.780, .099, .097), (.806, .084, .094), (RADIUS, .060, .088)]
    m, n = Mesh(), 12
    rings = []
    for r, c, th in span:
        beta = math.atan2(100.0, 435.0 * r) - math.radians(4)
        e = np.array([-math.cos(beta), 0, math.sin(beta)])           # towards the leading edge
        up = np.array([-math.sin(beta), 0, -math.cos(beta)])         # the suction side faces aft
        ring = []
        ts = [(1 - math.cos(math.pi * i / n)) / 2 for i in range(n + 1)]
        for side, seq in ((1, ts), (-1, ts[-2:0:-1])):
            for t in seq:
                camber = .030 * 4 * t * (1 - t)
                ring.append(np.array([0, r, 0]) + (.34 - t) * c * e + c * (camber + side * th * wing(t)) * up)
        rings.append(ring[::-1])
    m.join(loft(rings, 'blade', (True, True)))
    m.join(tube((0, .118, 0), (0, .212, 0), .040, name='steel', steps=[(0, .046), (.35, .046), (.45, .040), (1, .034)]))
    return m


def fixed():
    """fittings that stay in the bay, leg coordinates with the hinge at the origin"""
    m = Mesh()
    for x in (-.176, .152):
        o = circle(.112, n=14, start=90, end=270)                    # around the hinge, then up to the roof
        o = [(y, z) for y, z in o] + [(.10, -.112), (.43, -.140), (.455, -.140), (.455, .200), (.43, .200), (.10, .112)]
        m.join(slab(o, x, x + .024, 'bracket'))
    m.join(tube((-.186, 0, 0), (-.170, 0, 0), .052, name='steel', n=20)).join(tube((.170, 0, 0), (.186, 0, 0), .052, name='steel', n=20))
    m.join(slab([(.30, -.150), (.33, -.150), (.33, .150), (.30, .150)], -.152, .152, 'bracket'))           # cross beam
    m.join(slab([(JACK[1] + .13, JACK[2] - .06), (JACK[1] + .13, JACK[2] + .06), (JACK[1] - .035, JACK[2] + .035), (JACK[1] - .035, JACK[2] - .035)],
                JACK[0] - .036, JACK[0] - .026, 'bracket'))
    m.join(slab([(JACK[1] + .13, JACK[2] - .06), (JACK[1] + .13, JACK[2] + .06), (JACK[1] - .035, JACK[2] + .035), (JACK[1] - .035, JACK[2] - .035)],
                JACK[0] + .026, JACK[0] + .036, 'bracket'))
    m.join(tube((JACK[0] - .040, JACK[1], JACK[2]), (JACK[0] + .040, JACK[1], JACK[2]), .012, name='steel', n=12))
    m.join(hose([(.12, .42, -.05), (.10, .27, -.12), (.080, .15, -.125), (.070, .06, -.104)], .011))
    return m


JACK = np.array([-.150, .330, .740])        # upper end of the jack
JACK_LEG = np.array([-.150, -.300, -.008])  # its end on the leg


# ------------------------------------------------------------------------------------ obj writing
class Obj:
    def __init__(self, textures, flags=()):
        self.vt, self.ix, self.cmd, self.head, self.flags = [], [], [], textures, flags

    def tris(self, mesh):
        v, i = mesh if isinstance(mesh, tuple) else mesh.finish()
        o = len(self.vt)
        self.vt += list(v)
        self.cmd.append('TRIS\t%d\t%d' % (len(self.ix), len(i)))
        self.ix += [int(i[k + j]) + o for k in range(0, len(i), 3) for j in (0, 2, 1)]     # OBJ8: the front is clockwise

    def line(self, *a):
        self.cmd.append('\t'.join(x if isinstance(x, str) else ('%.7f' % x).rstrip('0').rstrip('.') if x else '0' for x in a))

    def begin(self):
        self.cmd.append('ANIM_begin')

    def end(self):
        self.cmd.append('ANIM_end')

    def move(self, d):
        self.line('ANIM_trans', *[float(x) for x in d], *[float(x) for x in d])

    def turn(self, axis, deg):
        self.line('ANIM_rotate', *[float(x) for x in axis], float(deg), float(deg))

    def turn_keys(self, axis, keys, ref):
        self.line('ANIM_rotate_begin', *[float(x) for x in axis], ref)
        for k, v in keys:
            self.line('ANIM_rotate_key', float(k), float(v))
        self.line('ANIM_rotate_end')

    def move_keys(self, keys, ref):
        self.line('ANIM_trans_begin', ref)
        for k, v in keys:
            self.line('ANIM_trans_key', float(k), *[float(x) for x in v])
        self.line('ANIM_trans_end')

    def write(self, path):
        o = ['I', '800', 'OBJ', ''] + self.head + list(self.flags) + ['POINT_COUNTS\t%d\t0\t0\t%d' % (len(self.vt), len(self.ix)), '']
        o += ['VT\t' + '\t'.join('%.4f' % x for x in v[:6]) + '\t%.5f\t%.5f' % (v[6], v[7]) for v in self.vt]
        i = 0
        while i + 10 <= len(self.ix):
            o.append('IDX10\t' + '\t'.join(map(str, self.ix[i:i + 10])))
            i += 10
        o += ['IDX\t%d' % k for k in self.ix[i:]]
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write('\n'.join(o + [''] + self.cmd) + '\n')


def wing_flex(wing_lines):
    """the commands that move the forward part of the fairing with the wing (copied from a380x_wing1.obj)"""
    start = None
    for i, l in enumerate(wing_lines):
        q = l.split()
        if not q:
            continue
        if q[0] == 'ANIM_begin':
            start = i
        elif q[0] == 'TRIS' and q[1:] == ['285102', '4224']:
            return [x.strip() for x in wing_lines[start + 1:i]]
    raise SystemExit('a380x_wing1.obj: the forward fairing is not where it was (TRIS 285102 4224)')


# ------------------------------------------------------------------------------------------ doors
# TRIS commands of a380x_wing1.obj: the two doors, each in two parts that follow two wing sections
DOORS = {'out': (('306864', '1530'), ('308394', '1584')), 'in': (('309978', '1746'), ('311724', '1449'))}
HINGE = {}


def read_obj(path):
    vt, ix, lines = [], [], open(path).read().split('\n')
    for l in lines:
        if l.startswith('VT'):
            vt.append(l.split()[1:9])
        elif l.startswith('IDX'):
            ix += l.split()[1:]
    return np.array(vt, float), np.array(ix, int), lines


def find_hinges(vt, ix):
    for name, side in (('out', 1), ('in', -1)):
        p = np.concatenate([vt[ix[int(a):int(a) + int(n)], :3] for a, n in DOORS[name]])
        ends = []
        for z0, z1 in ((1.85, 2.30), (3.75, 4.00)):
            q = p[(p[:, 2] >= z0) & (p[:, 2] <= z1)]
            ends.append(q[np.argsort(-side * q[:, 0] - .25 * q[:, 1])[:6]].mean(0))
        a, b = ends
        axis = (b - a) / np.linalg.norm(b - a)
        # the outboard door opens to the left (+x), the inboard one to the right
        HINGE[name] = (a, axis, side)


def door_keys(side):
    return [(k, side * door_angle(k)) for k in KEYS if k <= DOOR_KEYS[1]] + [(1, side * DOOR_OPEN)]


def hinge_doors(lines):
    out, pending, done = [], None, 0
    want = {t: name for name, v in DOORS.items() for t in v}
    for l in lines:
        q = l.split()
        key = tuple(q[1:3]) if q[:1] == ['TRIS'] else None
        if key in want:
            a, axis, side = HINGE[want[key]]
            o = Obj([])
            o.move(a)
            o.turn_keys(axis, door_keys(side), STOW)
            o.move(-a)
            out += ['\t' + c for c in o.cmd]
            done += 1
        out.append(l)
    if done != 4:
        raise SystemExit('a380x_wing1.obj: %d of 4 door parts found (already hinged, or a new export?)' % done)
    return out


# ------------------------------------------------------------------------------------- the object
def telescope(o, upper, lower_of, keep, r, name_a, name_b):
    """two bars between a fixed point and a moving one: a cylinder at `upper`, a rod at lower_of(s).
    Both look along -y first; two turns (about x, then about z) point them at each other."""
    ux, uz, low, longest, shortest = [], [], [], 0, 9
    for s in KEYS:
        d = lower_of(s) - upper
        n = float(np.linalg.norm(d))
        longest, shortest = max(longest, n), min(shortest, n)
        # -y turned about x by a, then about z by b: (sin b cos a, -cos b cos a, -sin a)
        a = math.degrees(math.asin(max(-1, min(1, -d[2] / n))))
        b = math.degrees(math.atan2(d[0], -d[1]))
        if uz and b - uz[-1][1] > 180:
            b -= 360
        if uz and b - uz[-1][1] < -180:
            b += 360
        ux.append((s, a))
        uz.append((s, b))
        low.append((s, lower_of(s)))
    body = min(keep, shortest - .030)
    if body + body < longest - .02:
        raise SystemExit('a telescopic bar is too short: %.3f .. %.3f' % (shortest, longest))
    o.begin()
    o.move(upper)
    o.turn_keys((0, 0, 1), uz, STOW)
    o.turn_keys((1, 0, 0), ux, STOW)
    m = tube((0, .020, 0), (0, -body, 0), r, name=name_a, steps=[(0, r * .9), (.04, r), (.90, r), (.91, r * 1.12), (1, r * 1.12)])
    m.join(tube((-r, 0, 0), (r, 0, 0), r * 1.05, name='steel', n=12))
    o.tris(m)
    o.end()
    o.begin()
    o.move_keys(low, STOW)
    o.turn_keys((0, 0, 1), uz, STOW)
    o.turn_keys((1, 0, 0), ux, STOW)
    m = tube((0, 0, 0), (0, body, 0), r * .58, name=name_b, n=12)
    m.join(tube((-r * .8, 0, 0), (r * .8, 0, 0), r * .95, name='steel', n=12))
    o.tris(m)
    o.end()


def arms(name, vt, ix):
    """three goose-neck hinges on the inside of a door (door closed)"""
    a, axis, side = HINGE[name]
    p = np.concatenate([vt[ix[int(x):int(x) + int(n)], :3] for x, n in DOORS[name]])
    m = Mesh()
    for z in (2.35, 2.90, 3.70):            # further aft the fairing is too flat for an arm
        h = a + axis * ((z - a[2]) / axis[2])
        near = p[np.abs(p[:, 2] - z) < .16]
        near = near + np.outer((z - near[:, 2]) / axis[2], axis)          # slide the points along the hinge into this section
        far = near[np.argmax(side * (h[0] - near[:, 0]))]
        c = far - h
        wide = float(np.linalg.norm(c))
        c = c / wide
        n = np.cross(axis, c)
        n = n if n[1] > 0 else -n                                           # into the bay
        inner = max(float(((near - h) @ n).max()), 0)
        line = [(-.004, -.002), (.004, inner + .030), (.030, inner + .040), (.30 * wide, inner + .022), (.72 * wide, inner + .008), (.72 * wide, inner - .010), (.02, inner - .006)]
        rings = [[h + c * u + n * v + axis * w for u, v in line] for w in (-.006, .006)]
        area = sum(q[0] * t[1] - t[0] * q[1] for q, t in zip(line, line[1:] + line[:1]))
        if (np.cross(c, n) @ axis > 0) != (area > 0):
            rings = [g[::-1] for g in rings]
        m.join(loft(rings, 'bracket'))
    return m


def build(aircraft, output):
    vt, ix, lines = read_obj(os.path.join(aircraft, WINGS + 'a380x_wing1.obj'))
    flex = wing_flex(lines)
    find_hinges(vt, ix)
    rel = '../../../' + TEX
    o = Obj(['TEXTURE %sa380x_rat.png' % rel, 'TEXTURE_MAP normal %sa380x_rat_normal.png' % rel, 'TEXTURE_MAP material_gloss %sa380x_rat_material_gloss.png' % rel],
            ['NORMAL_METALNESS', 'GLOBAL_specular 1'])
    o.begin()
    o.cmd += flex
    for name in DOORS:
        a, axis, side = HINGE[name]
        o.begin()
        o.move(a)
        o.turn_keys(axis, door_keys(side), STOW)
        o.move(-a)
        o.tris(arms(name, vt, ix))
        o.end()
    o.begin()
    o.move(PIVOT)
    o.turn((0, 0, 1), CANT)
    o.tris(fixed())
    telescope(o, JACK, lambda s: rot((1, 0, 0), leg_angle(s)) @ JACK_LEG, .52, .024, 'cast', 'steel')
    o.begin()
    o.turn_keys((1, 0, 0), [(s, leg_angle(s)) for s in KEYS], STOW)
    o.tris(leg())
    o.begin()
    o.move((0, -LEG, 0))
    o.turn((1, 0, 0), LEAN)
    o.move((0, 0, DISC))
    o.line('ANIM_rotate', 0, 0, 1, 0, 360.0, 0, 360.0, ROTOR)
    o.tris(hub())
    one = blade().finish()
    for side in (0, 180):
        o.begin()
        o.line('ANIM_hide', .60, 10.0, BLUR)
        if side:
            o.turn((0, 0, 1), side)
        o.line('ANIM_rotate', 0, 1, 0, 0, PITCH_MAX, 0, PITCH_MAX, PITCH)
        o.tris(one)
        o.end()
    for _ in range(4):
        o.end()
    o.write(os.path.join(output, WINGS + 'a380x_rat.obj'))

    b = Obj(['TEXTURE %sa380x_rat_blur.png' % rel], ['BLEND_GLASS', 'GLOBAL_specular 0'])
    b.begin()
    b.cmd += flex
    b.move(PIVOT)
    b.turn((0, 0, 1), CANT)
    b.turn_keys((1, 0, 0), [(s, leg_angle(s)) for s in KEYS], STOW)
    b.move((0, -LEG, 0))
    b.turn((1, 0, 0), LEAN)
    b.move((0, 0, DISC))
    b.line('ANIM_rotate', 0, 0, 1, 0, 360.0, 0, 360.0, ROTOR)
    for k, (lo, hi) in enumerate(((.15, .60), (.60, .85), (.85, 10.0))):
        b.begin()
        b.line('ANIM_hide', -1.0, 10.0, BLUR)
        b.line('ANIM_show', lo, hi - .0001, BLUR)
        b.tris(disc(k))
        b.end()
    b.end()
    b.write(os.path.join(output, WINGS + 'a380x_rat_blur.obj'))

    path = os.path.join(output, WINGS + 'a380x_wing1.obj')
    with open(path, 'w') as f:
        f.write('\n'.join(hinge_doors(lines)))
    paint(os.path.join(output, TEX))
    return o, b


def disc(k):
    """flat ring in the blade plane, seen from both sides; quarter k of the blur texture"""
    cx, cy = (.25, .75, .25)[k], (.75, .75, .25)[k]
    n, r0 = 48, .150
    v, i = [], []
    for side in (1, -1):
        o = len(v)
        for j in range(n + 1):
            a = 2 * math.pi * j / n
            for r in (r0, RADIUS):
                v.append([r * math.cos(a), r * math.sin(a), .004 * side, 0, 0, side, cx + .245 * r / RADIUS * math.cos(a), cy + .245 * r / RADIUS * math.sin(a)])
        for j in range(n):
            a = o + 2 * j
            q = [(a, a + 1, a + 3), (a, a + 3, a + 2)]
            i += [x for t in q for x in (t if side > 0 else t[::-1])]
    return np.array(v, float), np.array(i)


# --------------------------------------------------------------------------------------- textures
def noise(shape, scale, seed):
    from PIL import Image
    g = np.random.default_rng(seed).normal(0, 1, (max(2, shape[0] // scale[0]), max(2, shape[1] // scale[1])))
    return np.asarray(Image.fromarray(g.astype(np.float32)).resize((shape[1], shape[0]), Image.BICUBIC))


def paint(folder, size=1024):
    from PIL import Image, ImageDraw, ImageFont
    os.makedirs(folder, exist_ok=True)
    rgb = np.zeros((size, size, 3), np.float32)
    metal, gloss, height = (np.zeros((size, size), np.float32) for _ in range(3))

    def area(name):
        a, b, c, d = CELL[name]
        return slice(int(round((1 - d) * size)), int(round((1 - b) * size))), slice(int(round(a * size)), int(round(c * size)))

    def fill(name, colour, m, g, grain, seed, brush=(2, 2)):
        s = area(name)
        h, w = rgb[s].shape[:2]
        k = noise((h, w), brush, seed) * grain + noise((h, w), (64, 64), seed + 50) * grain * 1.6
        rgb[s] = np.array(colour, np.float32) + k[..., None]
        metal[s], gloss[s] = m, g - k * 1.2
        return s, h, w

    s, h, w = fill('leg', (122, 125, 128), 175, 138, 3.0, 1)                  # bare forged and cast metal
    run = [0.0]
    for a, b in zip(LEG_RINGS, LEG_RINGS[1:]):
        run.append(run[-1] + abs(a[0] - b[0]))

    def row(y):
        """picture line of the height y on the leg (see loft and cell)"""
        v = np.interp(-y, [-r[0] for r in LEG_RINGS], run) / run[-1]
        return int(round(h * (1 - (.012 + (CELL['leg'][3] - CELL['leg'][1] - .024) * v) / (CELL['leg'][3] - CELL['leg'][1]))))
    yy, xx = np.mgrid[:h, :w]
    vent = (yy > row(-.300)) | (yy < row(-.395))
    hole = ((yy + (xx // 7 % 2) * 3) % 7 < 4) & (xx % 7 < 5) & ~vent & ((xx * 10 // w * 1.0 - xx * 10 / w) < -.12)
    rgb[s][hole] = (16, 17, 18)                                               # cooling grilles of the generator
    metal[s][hole], gloss[s][hole] = 0, 40
    for y in (-.125, -.275, -1.007):                                          # joints
        r = row(y)
        rgb[s][r - 1:r + 1] *= .55
        height[s][r - 2:r + 2] -= 1.2
    for y0, y1, k in ((-.40, -.52, .80), (-1.03, -1.09, .82), (-1.27, -1.31, .78)):     # dirt in the corners
        rgb[s][min(row(y0), row(y1)):max(row(y0), row(y1))] *= k
    fill('cast', (139, 141, 142), 190, 140, 3.2, 3)
    s, h, w = fill('spinner', (150, 153, 156), 190, 168, 1.8, 5, (1, 64))    # spun aluminium
    for y in (.30, .47):
        r = int(h * (1 - y))
        rgb[s][r - 1:r + 1] *= .72
        height[s][r - 1:r + 2] -= .8
    s, h, w = fill('blade', (58, 60, 63), 20, 150, 2.0, 7, (32, 2))           # dark painted blades with a worn metal nose
    u = np.linspace(0, 1, w)[None, :]
    nose = np.exp(-((np.minimum(u, 1 - u)) / .045) ** 2)
    rgb[s] += nose[..., None] * 74
    metal[s] += nose * 190
    fill('steel', (176, 178, 181), 225, 205, 1.6, 9)
    fill('dark', (30, 31, 33), 0, 70, 1.6, 11)
    fill('bracket', (134, 137, 118), 40, 96, 2.6, 13)                         # green-grey primer inside the bay
    fill('line', (120, 124, 130), 210, 190, 1.4, 15)
    s = area('plate')
    h, w = rgb[s].shape[:2]
    im = Image.new('RGB', (w, h), (176, 178, 180))
    d = ImageDraw.Draw(im)
    d.rectangle((10, 10, w - 11, h - 11), outline=(40, 42, 44), width=4)
    d.rectangle((10, 10, w - 11, 80), fill=(150, 28, 24))

    def text(xy, t, px, fill):
        try:
            f = ImageFont.truetype('/System/Library/Fonts/Helvetica.ttc', px)
        except OSError:
            f = ImageFont.load_default()
        d.text(xy, t, font=f, fill=fill, anchor='mm')
    text((w / 2, 45), 'WARNING', 46, (240, 240, 240))
    text((w / 2, 118), 'RAM AIR TURBINE', 40, (30, 32, 34))
    text((w / 2, 166), 'KEEP CLEAR OF TURBINE AND DOORS', 22, (30, 32, 34))
    text((w / 2, 206), 'FIT SAFETY PIN BEFORE SERVICING', 22, (30, 32, 34))
    rgb[s] = np.asarray(im, np.float32)
    metal[s], gloss[s] = 60, 120
    Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8)).save(os.path.join(folder, 'a380x_rat.png'), optimize=True)
    mg = np.stack([metal, gloss, np.zeros_like(metal), np.full_like(metal, 255)], -1)
    Image.fromarray(np.clip(mg, 0, 255).astype(np.uint8), 'RGBA').save(os.path.join(folder, 'a380x_rat_material_gloss.png'), optimize=True)
    gy, gx = np.gradient(height)
    nm = np.stack([128 - gx * 26, 128 + gy * 26, np.full_like(gx, 128)], -1)
    Image.fromarray(np.clip(nm, 0, 255).astype(np.uint8)).save(os.path.join(folder, 'a380x_rat_normal.png'), optimize=True)

    # three discs: the two blades smear out more and more; the rest of the ring is a thin haze
    n = 512
    out = np.zeros((2 * n, 2 * n, 4), np.float32)
    y, x = np.mgrid[0:n, 0:n]
    px, py = (x + .5 - n / 2) / (n * .49), (n / 2 - y - .5) / (n * .49)
    r, a = np.hypot(px, py), np.arctan2(py, px)
    off = np.abs((np.degrees(a) % 180) - 90)                                  # 0 on a blade (blades point up and down)
    for k, (sigma, lobe, haze) in enumerate(((9, .34, .05), (24, .26, .11), (46, .12, .17))):
        chord = np.interp(r, (.18, .30, .55, .78, .94, 1.0), (.6, .95, 1, .85, .5, .15))
        alpha = chord * (haze + lobe * np.exp(-(off / sigma) ** 2))
        alpha *= np.clip((1.0 - r) / .012, 0, 1) * np.clip((r - .17) / .02, 0, 1)
        c = np.empty((n, n, 3), np.float32)
        c[:] = (66, 68, 71)
        row, col = (0, 0, 1)[k], (0, 1, 0)[k]
        out[row * n:(row + 1) * n, col * n:(col + 1) * n] = np.dstack([c, alpha * 255])
    Image.fromarray(np.clip(out, 0, 255).astype(np.uint8), 'RGBA').save(os.path.join(folder, 'a380x_rat_blur.png'), optimize=True)


# ---------------------------------------------------------------------------------------- the acf
def attach(src, dst):
    text = open(src, encoding='latin-1', newline='').read()
    nl = '\r\n' if '\r\n' in text else '\n'
    if 'a380x_rat.obj' in text:
        raise SystemExit('the ram air turbine is attached already')
    n = int(re.search(r'^P _obja/count (\d+)', text, re.M).group(1))
    pattern = re.search(r'(?:^P _obja/15/[^\r\n]*\r?\n)+', text, re.M).group(0)
    if 'exterior/wings/a380x_wing1.obj' not in pattern:
        raise SystemExit('object 15 is not the left wing')
    new = ''
    for i, name in enumerate(('a380x_rat.obj', 'a380x_rat_blur.obj')):
        new += pattern.replace('_obja/15/', '_obja/%d/' % (n + i)).replace('a380x_wing1.obj', name)
    text = re.sub(r'^P _obja/count \d+', lambda m: new.rstrip('\r\n') + nl + 'P _obja/count %d' % (n + 2), text, count=1, flags=re.M)
    with open(dst, 'w', encoding='latin-1', newline='') as f:
        f.write(text)
    print('objects %d and %d attached' % (n, n + 1))


if __name__ == '__main__':
    if len(sys.argv) == 4 and sys.argv[1] == '--acf':
        attach(sys.argv[2], sys.argv[3])
    elif len(sys.argv) == 3:
        a, b = build(sys.argv[1], sys.argv[2])
        print('a380x_rat.obj: %d triangles, a380x_rat_blur.obj: %d' % (len(a.ix) // 3, len(b.ix) // 3))
    else:
        raise SystemExit(__doc__)
