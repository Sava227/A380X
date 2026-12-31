#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes the stand-in for the passenger cabin: what one sees through the windows and doors while the cabin is not drawn.

    python3 cabin_stand_in.py <aircraft folder> <output folder>

    objects/interior/cabin/cabin_a380x_stand_in.obj          for A380X-XP12.acf (tools/hide_objects.py attaches it)
    objects/interior/cabin/cabin_a380x_stand_in_closed.obj   for A380X-XP12_NoCabin.acf (tools/make_no_cabin_acf.py)
    textures/interior/cabin/cabin_a380x_stand_in.png

It is a tube just inside the fuselage skin, and behind the lamps and the gaps around the doors, which are sunk into it. Its picture is taken from the cabin itself: each spot has the average colour of what one
sees behind it from outside, so from far away the windows look the same with the stand-in and with the cabin; the doorways are dark.
Narrow ledges under and over each row of windows, and at its lower edge, end right at the skin: from steeply above or below, and over the
sill of an open door, one would look past the tube, and out on the other side.
A dark room stands behind the cockpit door, with the door's frame, which belongs to the cabin: its edge shows beside the shut door. Two
small covers close the gaps in the cockpit's back wall.
In the first file the tube consists of rings that a380x/xp12/hide/stand_in (0..1, native/avionics/a380x_hide.h) brings in one after
the other; at 0, also when the plugin is missing, only the covers are drawn. The second file is always there, and dark inside.
Run it again when the cabin or the fuselage skin has changed. It takes about a minute and 2 GB of memory."""
import itertools
import os
import re
import sys
import warnings

import numpy as np

FOLDER, NAME = 'interior/cabin/', 'cabin_a380x_stand_in'
PICTURE = 'textures/interior/cabin/' + NAME + '.png'
SKINS = tuple('exterior/fuselage/a380x_fuse%d.obj' % n for n in (1, 2, 3))
SUNK = ('exterior/fuselage/a380x_accessories.obj', 'exterior/fuselage/a380x_pax_windows.obj')
CABIN = ('interior/cabin/', 'interior/cabin-seats/')
RATIO = 'a380x/xp12/hide/stand_in'
DOOR = re.compile(r'sim/flightmodel2/misc/door_open_ratio\[(\d|1[0-5])\]')          # the passenger doors

AFT, FRONT, STEP, AROUND, AXIS = -20.6, 29.6, 0.8, 64, 3.35        # the tube: ends, length of a ring, corners, height of its middle
FLOOR, INSET = 0.99, 0.035                                          # between main deck and ceiling of the holds; how far inside the skin
DEEPEST, BEHIND = 0.09, 0.01                                        # what is sunk into the skin up to there stays that far in front of the tube
UNDER, OVER, GAP = (4, 28, 36, 60), (6, 26, 34, 62), 0.005          # the corners next to the windows of both decks; from ledge to skin
RINGS_AT_ONCE = 2                                                   # so many rings come and go together
WIDTH, HEIGHT, TUBE = 1024, 256, 1008                               # picture: along the fuselage, around it; right of the tube two plain colours
CELL = 0.04                                                         # metres: detail of the views from outside
VIEWS = [(turned, up) for turned in (-35, 0, 35) for up in (-10, 12, 35)]   # degrees from straight abeam and from level
DARK, DARK_AT, FRAME_AT = (9, 9, 11), (1 - 4 / WIDTH, 0.25), (1 - 4 / WIDTH, 0.75)      # and where they are in the picture
# The cockpit's back wall: its door (leaf x 0.32..0.83, y 1.96..3.83, z 30.72; the room begins right behind it and wider, so that steep
# looks end in it too), the gaps over the wall and at the floor, and where the door's frame is in the cabin's objects
DOORWAY, ROOM_END = (0.22, 0.99, 1.86, 4.01, 30.715), (0.10, 1.30, 1.86, 4.01, 29.9)
COVERS = ((-0.35, 0.35, 4.02, 4.25, 30.66), (-2.05, -1.78, 2.05, 2.42, 30.66))
FRAME = ((0.2, 1.9, 30.6), (0.95, 4.1, 30.735))


# ------------------------------------------------------------------------------------------------ objects at rest
def turn(axis, degrees):
    a, m = np.asarray(axis, float), np.eye(4)
    size = np.linalg.norm(a)
    if size and degrees:
        x, y, z = a / size
        k, r = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]]), np.radians(degrees)
        m[:3, :3] = np.eye(3) + np.sin(r) * k + (1 - np.cos(r)) * k @ k
    return m


def shift(d):
    m = np.eye(4)
    m[:3, 3] = d
    return m


def at_zero(keys):
    """Animation table [(value, numbers)] where its dataref is 0; X-Plane keeps the end values outside of the table."""
    keys = sorted(keys)
    x = [k[0] for k in keys]
    return [float(np.interp(0.0, x, [k[1][i] for k in keys])) for i in range(len(keys[0][1]))]


def numbers(text, word, columns):
    """The table of all lines that start with word"""
    lines = b''.join(m[0] for m in re.finditer(rb'(?:^[ \t]*' + word + rb'[ \t][^\n]*\n?)+', text, re.M))
    lines = lines.replace(b'IDX10', b'').translate(None, b'VTIDX')
    with warnings.catch_warnings():
        warnings.simplefilter('ignore', DeprecationWarning)        # np.fromstring: nothing else reads millions of numbers in a second
        return np.fromstring(lines, dtype=float, sep=' ').reshape(-1, columns)


class Surfaces:
    """The triangles of an object that are drawn while all datarefs are 0 (doors shut, shades up)"""

    def __init__(self, path):
        with open(path, 'rb') as f:
            text = f.read().replace(b'\r\n', b'\n')
        points, index = numbers(text, b'VT', 8), numbers(text, b'IDX(?:10)?', 1).ravel().astype(int)
        text = re.sub(rb'^[ \t]*(?:VT|IDX|IDX10)[ \t][^\n]*\n?', b'', text, flags=re.M).decode('latin-1')
        corners, places, both, doors = [np.zeros((0, 3, 3))], [np.zeros((0, 2))], [np.zeros(0, bool)], [np.zeros(0, int)]
        self.texture, cull, draw, stack = '', True, True, []
        m, hidden, door, keys, axis = np.eye(4), False, -1, [], None
        for line in text.split('\n'):
            a = line.split('#')[0].split()
            if not a:
                continue
            word, n = a[0], [float(v) for v in a[1:] if re.fullmatch(r'-?\d*\.?\d+(?:[eE][-+]?\d+)?', v)]
            if word == 'TEXTURE':
                self.texture = os.path.normpath(os.path.join(os.path.dirname(path), a[-1]))
            elif word == 'ANIM_begin':
                stack.append((m, hidden, door))
            elif word == 'ANIM_end':
                m, hidden, door = stack.pop()
            elif word in ('ATTR_cull', 'ATTR_no_cull'):
                cull = word == 'ATTR_cull'
            elif word in ('ATTR_draw_enable', 'ATTR_draw_disable'):
                draw = word == 'ATTR_draw_enable'
            elif word in ('ANIM_hide', 'ANIM_show'):
                hidden = word == 'ANIM_hide' if n[0] <= 0 <= n[1] else hidden
            elif word == 'ANIM_trans':
                m = m @ shift(at_zero([(n[6], n[:3]), (n[7], n[3:6])]) if len(n) >= 8 and n[6] != n[7] else n[:3])
            elif word == 'ANIM_rotate':
                m = m @ turn(n[:3], at_zero([(n[5], n[3:4]), (n[6], n[4:5])])[0] if len(n) >= 7 and n[5] != n[6] else n[3])
            elif word in ('ANIM_trans_begin', 'ANIM_rotate_begin'):
                keys, axis = [], n[:3]
            elif word in ('ANIM_trans_key', 'ANIM_rotate_key'):
                keys.append((n[0], n[1:]))
            elif word == 'ANIM_trans_end' and keys:
                m = m @ shift(at_zero(keys))
            elif word == 'ANIM_rotate_end' and keys:
                m = m @ turn(axis, at_zero(keys)[0])
            elif word == 'TRIS' and draw and not hidden:
                p = points[index[int(n[0]):int(n[0]) + int(n[1])]]
                corners.append((p[:, :3] @ m[:3, :3].T + m[:3, 3]).reshape(-1, 3, 3))
                places.append(p[:, 6:8].reshape(-1, 3, 2).mean(1))
                both.append(np.full(len(corners[-1]), not cull))
                doors.append(np.full(len(corners[-1]), door))
            if word.startswith('ANIM_') and DOOR.fullmatch(a[-1]):
                door = int(DOOR.fullmatch(a[-1])[1])
        self.corners, self.places = np.concatenate(corners).astype(np.float32), np.concatenate(places).astype(np.float32)
        self.both, self.doors = np.concatenate(both), np.concatenate(doors)         # seen from both sides; moves with which door


# ------------------------------------------------------------------------------------------------ the tube
def outline(skin, z, angles):
    """Distance from the middle of the fuselage to its skin in the slice z, for each angle; NaN where there is a hole"""
    t, out = skin[(skin[:, :, 2].min(1) < z) & (skin[:, :, 2].max(1) >= z)], np.full(len(angles), np.nan)
    if not len(t):
        return out
    below = t[:, :, 2] < z
    alone = np.where(below.sum(1) == 1, below.argmax(1), (~below).argmax(1))        # the corner on its own side of the slice
    n, ends = np.arange(len(t)), []
    for k in (1, 2):
        p, q = t[n, alone], t[n, (alone + k) % 3]
        ends.append((p + (q - p) * ((z - p[:, 2]) / (q[:, 2] - p[:, 2]))[:, None])[:, :2] - (0, AXIS))
    (px, py), (qx, qy) = ends[0].T, ends[1].T
    for i, a in enumerate(angles):
        c, s = np.cos(a), np.sin(a)
        u, v = c * py - s * px, c * qy - s * qx                                     # beside the ray: left of it is +
        hit = (u <= 0) != (v <= 0)
        if hit.any():
            w = u[hit] / (u[hit] - v[hit])
            r = ((px[hit] + (qx - px)[hit] * w) * c + (py[hit] + (qy - py)[hit] * w) * s).max()
            out[i] = r if r > 0.3 else np.nan
    return out


def deep(r, z, stays):
    """How far inside the skin (radius r of each corner) the tube has to be to leave what stays, and is seen from outside, in front of it"""
    side = np.cross(stays[:, 2] - stays[:, 0], stays[:, 1] - stays[:, 0])[:, None, :2]      # X-Plane shows the clockwise side
    p = stays[(side * (stays[:, :, :2] - (0, AXIS))).sum(2) > 0]
    p = p[(p[:, 1] > FLOOR) & (p[:, 2] >= z[0]) & (p[:, 2] < z[-1])]
    along, around = (p[:, 2] - z[0]) / STEP, np.arctan2(p[:, 1] - AXIS, p[:, 0]) / (2 * np.pi) % 1 * AROUND
    i, j = np.minimum(along.astype(int), len(z) - 2), around.astype(int) % AROUND
    cell = [(i + m, (j + n) % AROUND, abs(1 - m - along + i) * abs(1 - n - around % AROUND + j)) for m in (0, 1) for n in (0, 1)]
    far = sum(r[ring, corner] * share for ring, corner, share in cell) - np.hypot(p[:, 0], p[:, 1] - AXIS)
    sunk, out = (far > INSET - BEHIND) & (far < DEEPEST), np.full(r.shape, INSET)
    for ring, corner, _ in cell:
        np.maximum.at(out, (ring[sunk], corner[sunk]), far[sunk] + BEHIND)
    return out


def tube(skin, sunk=np.zeros((0, 3, 3))):
    """Corners [ring, corner, 3] of the tube, and right behind the skin, where its ledges end; the first corner of each ring is repeated"""
    z, angles = np.linspace(AFT, FRONT, int(round((FRONT - AFT) / STEP)) + 1), np.arange(AROUND) * 2 * np.pi / AROUND
    beside = np.array([-0.23, 0.0, 0.23])                                           # one of three slices misses the windows, and what sticks out
    cut = np.array([[outline(skin, v + d, angles) for d in beside] for v in z])

    def smallest(cut):
        r = np.where(np.isnan(cut), np.inf, cut).min(1)
        for ring in r:                                                              # a door may take all three: its neighbours know
            hole = np.isinf(ring)
            if hole.any() and not hole.all():
                ring[hole] = np.interp(np.where(hole)[0], np.where(~hole)[0], ring[~hole], period=AROUND)
        return r
    r = smallest(cut)
    if np.isinf(r).any():
        raise SystemExit('no fuselage skin at z %.1f' % z[np.isinf(r).any(1)][0])
    # Nose and tail get narrow, there the smallest is only the one farther out: compare what each slice says about the place of the ring
    near = [itertools.combinations(range(max(0, i - 2), min(len(z), i + 3)), 2) for i in range(len(z))]
    slope = np.array([np.median([(r[b] - r[a]) / (z[b] - z[a]) for a, b in pairs], 0) for pairs in near])
    r = smallest(cut - slope[:, None] * beside[:, None])
    smooth = np.array([np.median(r[max(0, i - 2):i + 3], 0) for i in range(len(z))])
    r = np.minimum(r, smooth * 1.01)

    def rings(r):
        v = np.stack([np.cos(angles) * r, AXIS + np.sin(angles) * r, np.repeat(z[:, None], AROUND, 1)], 2)
        for side in (1, -1):                                                        # cut off at the floor: its edge is close to the skin, too
            above = np.roll(v, side, 1)
            edge = (v[:, :, 1] < FLOOR) & (above[:, :, 1] >= FLOOR)
            v[edge] = above[edge] + (v[edge] - above[edge]) * ((above[edge, 1] - FLOOR) / (above[edge, 1] - v[edge, 1]))[:, None]
            at = edge.argmax(1)
            for ring, corner in zip(v, at):                                         # the same corner in every ring: a straight edge without notches
                first, last = sorted((corner, at.max() if side > 0 else at.min()))
                ring[first:last + 1] = ring[corner]
        v[:, :, 1] = np.maximum(v[:, :, 1], FLOOR)
        return np.concatenate([v, v[:, :1]], 1)
    return rings(r - deep(r, z, np.concatenate([skin, sunk]))), rings(r - GAP)


# ------------------------------------------------------------------------------------------------ its picture
def linear(c):
    c = np.asarray(c, float) / 255
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def coded(c):
    return np.clip(np.where(c <= 0.0031308, c * 12.92, 1.055 * np.maximum(c, 0) ** (1 / 2.4) - 0.055) * 255 + 0.5, 0, 255).astype(np.uint8)


def colours(places, picture):
    h, w = picture.shape[:2]
    return picture[((1 - places[:, 1] % 1) * h).astype(int) % h, (places[:, 0] % 1 * w).astype(int) % w]


def spots(s, picture):
    """The surfaces as spots, CELL/2 apart at most: (places, normals of the visible side, colours, seen from both sides)"""
    corners = s.corners
    side = np.cross(corners[:, 2] - corners[:, 0], corners[:, 1] - corners[:, 0])   # X-Plane shows the clockwise side
    size = np.linalg.norm(side, axis=1)
    count = np.maximum(1, np.ceil(size / 2 / (CELL / 2) ** 2)).astype(int)
    of = np.repeat(np.arange(len(corners)), count)
    k = np.arange(len(of)) - np.repeat(np.cumsum(count) - count, count) + 1.0
    a, b = (k * 0.7548776662) % 1, (k * 0.5698402910) % 1                           # evenly spread, folded at the diagonal
    fold, alone = a + b > 1, count[of] == 1
    a[fold], b[fold] = 1 - a[fold], 1 - b[fold]
    a[alone] = b[alone] = 1 / 3
    c = corners[of]
    p = c[:, 0] + (c[:, 1] - c[:, 0]) * a[:, None] + (c[:, 2] - c[:, 0]) * b[:, None]
    side = side / np.maximum(size, 1e-12)[:, None]
    return p.astype(np.float32), side[of].astype(np.float32), colours(s.places, picture)[of].astype(np.float32), s.both[of]


class Views:
    """The cabin as one sees it from outside without the fuselage skin, from a few directions on each side"""
    COLUMNS, ROWS = int((FRONT - AFT + 14) / CELL), int(12 / CELL)
    MIDDLE = np.array([0, AXIS, (AFT + FRONT) / 2])

    def __init__(self):
        self.views = []
        for left in (1, -1):
            for turned, up in VIEWS:
                t, u = np.radians(turned), np.radians(up)
                back = np.array([left * np.cos(t) * np.cos(u), np.sin(u), np.sin(t) * np.cos(u)])       # towards the eye
                right = np.cross((0, 1, 0), back) / np.hypot(back[0], back[2])
                n = self.ROWS * self.COLUMNS
                self.views.append((left, back, right, np.cross(back, right), np.full(n, -np.inf, np.float32), np.zeros((n, 3), np.float32)))

    def cell(self, p, right, up):
        x, y = ((p - self.MIDDLE) @ right / CELL + self.COLUMNS / 2).astype(int), ((p - self.MIDDLE) @ up / CELL + self.ROWS / 2).astype(int)
        return np.where((x >= 0) & (x < self.COLUMNS) & (y >= 0) & (y < self.ROWS), y * self.COLUMNS + x, -1)

    def add(self, p, normal, colour, both):
        for left, back, right, up, near, seen in self.views:
            at = self.cell(p, right, up)
            ok = (both | (normal @ back > 0)) & (at >= 0)
            at, d, c = at[ok], (p[ok] @ back).astype(np.float32), colour[ok]
            before = near.copy()
            np.maximum.at(near, at, d)
            front = (d == near[at]) & (d > before[at])
            seen[at[front]] = c[front]

    def behind(self, place):
        """Average colour (linear) of what is behind each place [rows, columns, 3] on its side; NaN where nothing is"""
        total, weight = np.zeros(place.shape), np.zeros(place.shape[:2])
        for left, back, right, up, near, seen in self.views:
            at = self.cell(place.reshape(-1, 3), right, up).reshape(weight.shape)
            ok = (at >= 0) & (place[:, :, 0] * left > 0) & np.isfinite(near[at])
            total[ok] += seen[at[ok]]
            weight += ok
        return np.where(weight[:, :, None] > 0, total / np.maximum(weight, 1)[:, :, None], np.nan)


def paint(rings, views, doors, frame):
    """The picture [HEIGHT, WIDTH, 3] in bytes: its first row is angle 0, its first column the aft end of the tube"""
    along, around = (np.arange(WIDTH) + 0.5) / TUBE * (len(rings) - 1), (np.arange(HEIGHT) + 0.5) / HEIGHT * AROUND
    along = np.minimum(along, len(rings) - 1.001)                                   # a few columns more, so that the colours do not mix
    i, j = along.astype(int), around.astype(int)
    fi, fj = (along - i)[None, :, None], (around - j)[:, None, None]
    corner = lambda m, n: rings[i + m][:, j + n].transpose(1, 0, 2)
    place = (corner(0, 0) * (1 - fj) + corner(0, 1) * fj) * (1 - fi) + (corner(1, 0) * (1 - fj) + corner(1, 1) * fj) * fi
    seen = views.behind(place)
    dark = np.isnan(seen).any(2) | (place[:, :, 1] <= FLOOR + 0.01)
    for low, high in doors:                                                         # an open door: a dark doorway, not a painted wall
        dark |= (place[:, :, 0] * (low[0] + high[0]) > 0) & ((place[:, :, 1:] > low[1:]) & (place[:, :, 1:] < high[1:])).all(2)
    out = coded(np.nan_to_num(seen))
    out[dark] = DARK
    out[:HEIGHT // 2, -8:], out[HEIGHT // 2:, -8:] = DARK, coded(frame)
    return out


# ------------------------------------------------------------------------------------------------ the files
def box(b):
    return [[b[0], b[2], b[4]], [b[1], b[2], b[4]], [b[0], b[3], b[4]], [b[1], b[3], b[4]]]


def facing(points, tris, towards):
    """The triangles, each turned so that its visible (clockwise) side looks towards(middle of the triangle)"""
    p, tris = points[tris], tris.copy()
    wrong = (np.cross(p[:, 2] - p[:, 0], p[:, 1] - p[:, 0]) * towards(p.mean(1))).sum(1) < 0
    tris[wrong] = tris[wrong][:, [0, 2, 1]]
    return tris


def model(rings, skin, frame, closed):
    """(points, normals, texture places, [(triangles, hidden up to this ratio or None = always there)])"""
    # Normals point down: the sun must not light up a surface right behind the windows, the cabin lies in the shade as well
    n, down = len(rings), (0, -1, 0)
    points, places = [rings.reshape(-1, 3)], [np.array([(i / (n - 1) * TUBE / WIDTH, j / AROUND) for i in range(n) for j in range(AROUND + 1)])]
    normals = [np.full(points[0].shape, down, float)]
    side = np.array([[(a, a + 1, a + AROUND + 2), (a, a + AROUND + 2, a + AROUND + 1)] for i in range(n - 1)
                     for j in range(AROUND) for a in [i * (AROUND + 1) + j]]).reshape(-1, 3)
    away = lambda c: c * (1, 1, 0) - (0, AXIS, 0)
    side, groups = facing(points[0], side, away), []
    # Each ledge goes from a corner of the tube to the same one at the skin; at the lower edge that is the outermost corner on the floor
    lowest = [np.where(v[:, :, 1] > FLOOR + 1e-6, 0, v[:, :, 0] * way).argmax(1) for v in (rings, skin) for way in (1, -1)]
    fixed = np.tile(UNDER + OVER, (n, 1))
    a = np.concatenate([fixed, np.stack(lowest[:2], 1)], 1) + np.arange(n)[:, None] * (AROUND + 1)
    b = np.concatenate([fixed, np.stack(lowest[2:], 1)], 1) + np.arange(n)[:, None] * (AROUND + 1)
    points.append(skin.reshape(-1, 3)[b.ravel()])
    normals.append(normals[0][a.ravel()])
    places.append(places[0][a.ravel()])                                             # a ledge has the colour of the tube beside it
    b = len(points[0]) + np.arange(a.size).reshape(a.shape)
    ledges = np.stack([a[:-1], a[1:], b[1:], a[:-1], b[1:], b[:-1]], 2).reshape(-1, 3)
    up = np.tile(np.repeat([(0, 1, 0), (0, -1, 0), (0, 1, 0)], [2 * len(UNDER), 2 * len(OVER), 4], 0), (n - 1, 1))
    ledges = facing(np.concatenate(points), ledges, lambda c: up)
    outside = np.concatenate([side.reshape(n - 1, -1, 3), ledges.reshape(n - 1, -1, 3)], 1)
    if closed:
        groups.append((outside.reshape(-1, 3), None))
    else:
        parts = np.array_split(np.arange(n - 1), int(np.ceil((n - 1) / RINGS_AT_ONCE)))
        order = np.argsort(np.argsort([(k * 0.6180339887) % 1 for k in range(len(parts))]))     # neighbours come at different times
        for k, part in enumerate(parts):
            groups.append((outside[part].reshape(-1, 3), order[k] / len(parts)))

    def add(p, tris, towards, ratio, normal=down, place=DARK_AT):
        p, first = np.array(p, float), sum(map(len, points))
        groups.append((facing(p, np.array(tris), towards) + first, ratio))
        points.append(p)
        normals.append(np.broadcast_to(normal, p.shape))
        places.append(np.full((len(p), 2), place))
    fan = [(AROUND, j, (j + 1) % AROUND) for j in range(AROUND)]
    behind, ahead = (lambda c: c * 0 - (0, 0, 1)), (lambda c: c * 0 + (0, 0, 1))
    add([*rings[0][:-1], (0, AXIS, AFT)], fan, behind, None if closed else 0.0)     # its aft end, seen from outside
    if closed:                                                                      # and all of it from inside
        add(rings.reshape(-1, 3), side, lambda c: -away(c), None)
        add([*rings[0][:-1], (0, AXIS, AFT)], fan, ahead, None)
        add([*rings[-1][:-1], (0, AXIS, FRONT)], fan, behind, None)
    room = np.array(box(ROOM_END) + box(DOORWAY), float)
    walls = [t for a, b, c, d in ((0, 1, 3, 2), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)) for t in ((a, b, c), (a, c, d))]
    add(room, walls, lambda c: room.mean(0) - c, None if closed else 0.999)
    if len(frame):
        side = np.cross(frame[:, 2] - frame[:, 0], frame[:, 1] - frame[:, 0])
        side = side / np.maximum(np.linalg.norm(side, axis=1), 1e-12)[:, None]
        add(frame.reshape(-1, 3), np.arange(3 * len(frame)).reshape(-1, 3), lambda c: side, None if closed else 0.999, side.repeat(3, 0), FRAME_AT)
    for c in COVERS:
        add(box(c), [(0, 1, 3), (0, 3, 2)], ahead, None)
    return np.concatenate(points), np.concatenate(normals), np.concatenate(places), groups


def text(points, normals, places, groups):
    index = np.concatenate([g[0].ravel() for g in groups])
    out = ['I', '800', 'OBJ', '', '# Stand-in for the passenger cabin, made by tools/cabin_stand_in.py',
           'TEXTURE ' + os.path.relpath(PICTURE, 'objects/' + FOLDER), 'POINT_COUNTS %d 0 0 %d' % (len(points), len(index)), '']
    out += ['VT %.4f %.4f %.4f %g %g %g %.5f %.5f' % (*p, *n, *t) for p, n, t in zip(points, np.round(normals, 3) + 0.0, places)] + ['']
    whole = len(index) // 10 * 10
    out += ['IDX10 ' + ' '.join(map(str, row)) for row in index[:whole].reshape(-1, 10)] + ['IDX %d' % i for i in index[whole:]]
    out += ['', 'ATTR_no_blend 0', 'ATTR_shiny_rat 0']
    first = 0
    for ratio, together in itertools.groupby(groups, lambda g: g[1]):               # neighbours that come and go together are drawn in one go
        size = sum(tris.size for tris, _ratio in together)
        draw = 'TRIS %d %d' % (first, size)
        out += [draw] if ratio is None else ['ANIM_begin', '\tANIM_hide 0 %.4f %s' % (ratio, RATIO), '\t' + draw, 'ANIM_end']
        first += size
    return '\n'.join(out) + '\n'


def make(aircraft, out):
    from PIL import Image
    Image.MAX_IMAGE_PIXELS = None
    objects = os.path.join(aircraft, 'objects')
    skins, sunk = ([Surfaces(os.path.join(objects, p)) for p in files] for files in (SKINS, SUNK))
    rings, skin = tube(*(np.concatenate([s.corners for s in some]).astype(float) for some in (skins, sunk)))
    doors = {}
    for s in skins:
        for n in set(s.doors.tolist()) - {-1}:
            doors.setdefault(n, []).append(s.corners[s.doors == n].reshape(-1, 3))
    doors = [(np.concatenate(p).min(0) + 0.03, np.concatenate(p).max(0) - 0.03) for p in doors.values()]
    views, pictures, frame, paints = Views(), {}, [np.zeros((0, 3, 3))], [np.zeros((0, 4))]
    for folder in CABIN:
        for name in sorted(os.listdir(os.path.join(objects, folder))):
            if name.endswith('.obj') and not name.startswith(NAME):
                s = Surfaces(os.path.join(objects, folder, name))
                if s.texture not in pictures:
                    with Image.open(s.texture) as im:
                        im = im.convert('RGB')
                        pictures[s.texture] = linear(im.resize((min(im.width, 512), min(im.height, 512)), Image.Resampling.BOX))
                views.add(*spots(s, pictures[s.texture]))
                near = ((s.corners > FRAME[0]) & (s.corners < FRAME[1])).all((1, 2))
                frame.append(t := s.corners[near].astype(float))
                size = np.linalg.norm(np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]), axis=1)
                paints.append(np.c_[colours(s.places[near], pictures[s.texture]), np.ones(len(t))] * size[:, None])
    frame, paints = np.concatenate(frame), np.concatenate(paints).sum(0)
    picture = paint(rings, views, doors, paints[:3] / max(paints[3], 1e-12))
    os.makedirs(os.path.join(out, 'objects', FOLDER), exist_ok=True)
    os.makedirs(os.path.join(out, os.path.dirname(PICTURE)), exist_ok=True)
    Image.fromarray(picture[::-1]).save(os.path.join(out, PICTURE), optimize=True)
    for closed, name in ((False, NAME), (True, NAME + '_closed')):
        points, normals, places, groups = model(rings, skin, frame, closed)
        with open(os.path.join(out, 'objects', FOLDER, name + '.obj'), 'w', encoding='ascii', newline='\n') as f:
            f.write(text(points, normals, places, groups))
        print('%s.obj: %d points, %d triangles' % (name, len(points), sum(len(g[0]) for g in groups)))
    print('%d doorways, %d triangles of the frame of the cockpit door' % (len(doors), len(frame)))


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    make(sys.argv[1], sys.argv[2])
