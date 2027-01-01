#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The glass of the six cockpit windows, which carries rain, ice and reflections (docs/COCKPIT_GLASS.md).

Usage: build_cockpit_glass.py <aircraft folder> <output folder>   writes only the files that change; the aircraft stays as it is
       build_cockpit_glass.py --in-place <aircraft folder>        changes the aircraft itself (keep a copy)
       build_cockpit_glass.py --check <aircraft folder>           writes nothing; exit code 1 when something is missing

Everything is made from the aircraft's own objects: the panes from the openings in the skin of the fuselage and the frames that
hold them, the picture of the wiped area from the key table and the rubber of our wiper blades, the rest by formula. The glass
becomes the last object of the aircraft file; the three heated windows without a supply get one; the PROBE & WINDOW HEAT
pushbutton shows its own position instead of X-Plane's heating; the sounds of the wipers and of the sliding windows follow the
cockpit when the sound pack is an older one. A second run changes nothing, and the order in which other tools add objects does
not matter. X-Plane and Plane Maker must not have the aircraft open."""
from __future__ import annotations

import collections
import hashlib
import io
import math
import os
import re
import sys
from pathlib import Path

ACF = Path('A380X-XP12.acf')
SKIN = Path('objects/exterior/fuselage/a380x_fuse1.obj')
FRAME = Path('objects/interior/cockpit/cockpit_a380_cockpit_windshield_frame_4k.obj')
GLASS = Path('objects/exterior/fuselage/a380x_cockpit_glass.obj')
PICTURES = Path('textures/exterior/fuselage')
COLOUR, WIPED, HEAT = ('a380x_cockpit_glass.png', 'a380x_cockpit_glass_wiper.png', 'a380x_cockpit_glass_heat.png')
SHOWN = 'a380x/xp12/windows/glass_shown'
SWEEP = {1: 'a380x/xp12/wipers/captain_sweep', -1: 'a380x/xp12/wipers/first_officer_sweep'}       # by side: 1 left, -1 right
SLIDES = {1: 'a380x/xp12/cockpit/captain_sliding_window', -1: 'a380x/xp12/cockpit/first_officer_sliding_window'}
VERSION = 1                             # part of the mark in the object: raise it when the tool makes something else

# Object space: x left, y up, z forward, metres. The openings are looked for in this box around the cockpit.
BOX = ((-2.2, 2.4, 31.0), (2.2, 3.7, 33.8))
# How the glass lies. The windshields are screwed under a metal ring on the skin: the pane goes on under the ring to the opening
# and lies this much below the skin. The other panes sit in frames: in the middle of a frame's inner edge, and that far inside.
BELOW_SKIN = .0011
UNDER = {'front': .002, 'side': .013, 'aft': .013}         # edge of the pane to the edge of the opening
FRAME_EDGE = {'side': (.040, .080), 'aft': (.022, .035)}   # the inner edge of the frame, from the edge of the opening
STIFF = .01                             # against bulges: weight of the third derivatives, m to mm
RINGS = (1, .93, .78, .60, .42, .25, .11)                   # the mesh: the outline shrunk towards the middle

UV_PER_METRE, SIZE = .38, 1024          # all panes alike, so that a drop has the same size everywhere
RAIN_SCALE = .48                        # drops as large as on X-Plane's own aircraft: 1.25 x UV_PER_METRE
TINT, DARKER = (14, 24, 21), 10         # glass: colour and how much of the light it takes, of 255 (4 %)
SEAL = (9, 10, 11)                      # the seal between glass and ring, which only shows from inside
HEAT_SECONDS = (45, 45, 60, 60)         # windshields and side windows free of ice after that time
BLADE_WIDTH = .02                       # of the sweep: 10 mm of rubber at the middle of the blade


# ------------------------------------------------------------------------------------------------------------- the aircraft's objects
class Mesh:
    """An OBJ8 file: points, indices and commands. shift: metres to add to z, to stand in the frame of another object."""

    def __init__(self, text: str, shift: float = 0.):
        import numpy as np
        points, index, self.commands = [], [], []
        for line in text.splitlines():
            if line.startswith('VT'):
                points.append(line[2:])
            elif line.startswith('IDX'):
                index.append(line.split(None, 1)[1])
            elif line.strip():
                self.commands.append(line.split())
        self.point = np.array(' '.join(points).split(), float).reshape(-1, 8)[:, :3] + (0, 0, shift)
        self.index = np.array(' '.join(index).split(), int)

    def triangles(self, commands=None):
        import numpy as np
        rows = [self.index[int(q[1]):int(q[1]) + int(q[2])] for q in (self.commands if commands is None else commands) if q[0] == 'TRIS']
        return np.concatenate(rows).reshape(-1, 3)

    def still(self):
        """the TRIS that no animation moves"""
        depth, rows = 0, []
        for q in self.commands:
            depth += (q[0] == 'ANIM_begin') - (q[0] == 'ANIM_end')
            if q[0] == 'TRIS' and not depth:
                rows.append(q)
        return rows

    def moved_by(self, dataref: str):
        """(the animations, the TRIS) of the parts that this value moves, which all move alike"""
        chains, parts, groups = [], [], []
        for q in self.commands:
            if q[0] == 'ANIM_begin':
                groups.append([])
            elif q[0] == 'ANIM_end':
                groups.pop()
            elif q[0] == 'TRIS':
                chain = [c for group in groups for c in group]
                if any(c[-1] == dataref for c in chain):
                    chains.append(chain)
                    parts.append(q)
            elif groups and q[0].startswith('ANIM_'):
                groups[-1].append(q)
        if not chains or any(c != chains[0] for c in chains):
            raise ValueError(f'{FRAME}: what {dataref} moves has changed')
        return chains[0], parts


def openings(skin: Mesh) -> dict[tuple[str, int], object]:
    """The six window openings of the skin: (kind, side) -> their corners in order."""
    import numpy as np
    point, name = np.unique(np.round(skin.point, 4), axis=0, return_inverse=True)      # corners on the same spot are one
    triangle = name.ravel()[skin.triangles(skin.still())]
    inside = ((point > BOX[0]) & (point < BOX[1])).all(1)
    count, way = collections.Counter(), {}
    for a, b, c in triangle[inside[triangle].any(1)]:
        if a != b and b != c and c != a:
            for edge in ((a, b), (b, c), (c, a)):
                count[min(edge), max(edge)] += 1
                way[min(edge), max(edge)] = edge
    follow = {a: b for a, b in (way[k] for k, n in count.items() if n == 1) if inside[a] and inside[b]}
    loops = []
    while follow:
        first = at = min(follow)
        loop = []
        while at in follow:
            loop.append(at)
            at = follow.pop(at)
        if at == first:
            loops.append(point[loop])
    found = {}
    for loop in loops:
        middle, edges = loop.mean(0), np.roll(loop, -1, 0)
        area = np.linalg.norm(np.cross(loop - middle, edges - middle).sum(0)) / 2
        kind = {.689: 'front', .532: 'side', .450: 'aft'}.get(next((a for a in (.689, .532, .450) if abs(area - a) < .02), None))
        if kind:
            found[kind, 1 if middle[0] > 0 else -1] = loop
    if len(found) != 6:
        raise ValueError(f'{SKIN}: {len(found)} of the 6 cockpit window openings found')
    return dict(sorted(found.items(), key=lambda f: (('front', 'side', 'aft').index(f[0][0]), -f[0][1])))


# ---------------------------------------------------------------------------------------------------------------------------- a pane
def terms(uv, du=0, dv=0, degree=4, unit=.5):
    """the powers of a polynomial in u and v, or their derivatives, one column each"""
    import numpy as np
    column = []
    for i in range(degree + 1):
        for j in range(degree + 1 - i):
            k = math.perm(i, du) * math.perm(j, dv) / unit ** (du + dv)
            column.append(k * (uv[:, 0] / unit) ** (i - du) * (uv[:, 1] / unit) ** (j - dv) if k else np.zeros(len(uv)))
    return np.stack(column, 1)


def within(uv, corners):
    import numpy as np
    x, y, hit = uv[:, 0], uv[:, 1], np.zeros(len(uv), bool)
    for (a, b), (c, d) in zip(corners, np.roll(corners, -1, 0)):
        if b != d:
            hit ^= ((b > y) != (d > y)) & (x < (c - a) * (y - b) / (d - b) + a)
    return hit


def to_edge(uv, corners):
    """distance to the line around the corners"""
    import numpy as np
    best = np.full(len(uv), np.inf)
    for a, b in zip(corners, np.roll(corners, -1, 0)):
        t = np.clip((uv - a) @ (b - a) / ((b - a) @ (b - a)), 0, 1)
        best = np.minimum(best, np.linalg.norm(uv - a - t[:, None] * (b - a), axis=1))
    return best


class Pane:
    """One window: a frame on it (right, up along the glass, outward; seen from outside), the shape of the glass over that plane,
    its mesh and its place in the pictures."""

    def __init__(self, kind: str, side: int, corners, frame: Mesh):
        import numpy as np
        self.kind, self.side = kind, side
        self.origin = corners.mean(0)
        self.out = np.linalg.svd(corners - self.origin)[2][2]
        self.out = self.out if self.out @ (side, 1, 1) > 0 else -self.out
        up = np.array((0., 1., 0.)) - self.out * self.out[1]
        self.up = up / np.linalg.norm(up)
        self.right = np.cross(self.up, self.out)
        self.opening, height = self.flat(corners)
        turn = np.roll(self.opening, -1, 0)
        if (self.opening[:, 0] * turn[:, 1] - self.opening[:, 1] * turn[:, 0]).sum() < 0:
            self.opening, height = self.opening[::-1], height[::-1]
        if kind == 'front':
            seat, level = self.opening, height - BELOW_SKIN
        else:
            seat, level = self.frame_edge(frame)
        grid = np.stack(np.meshgrid(*[np.linspace(-.55, .55, 23)] * 2), -1).reshape(-1, 2)
        grid = grid[within(grid, self.opening)]
        stiff = [terms(grid, 3 - k, k) * (STIFF * math.comb(3, k) ** .5 / len(grid) ** .5) for k in range(4)]
        self.shape = np.linalg.lstsq(np.concatenate([terms(seat), *stiff]), np.concatenate([level, np.zeros(4 * len(grid))]), rcond=None)[0]
        self.miss = level - terms(seat) @ self.shape
        self.edge = self.shrunk(UNDER[kind])
        middle = (self.edge.min(0) + self.edge.max(0)) / 2
        self.uv = np.concatenate([middle + r * (self.edge - middle) for r in RINGS] + [middle[None]])
        n, k = len(self.edge), len(RINGS)
        self.face = [t for r in range(k - 1) for i in range(n) for t in ((r * n + i, r * n + n + i, r * n + n + (i + 1) % n),
                                                                        (r * n + i, r * n + n + (i + 1) % n, r * n + (i + 1) % n))]
        self.face += [((k - 1) * n + i, k * n, (k - 1) * n + (i + 1) % n) for i in range(n)]
        # clockwise from outside: X-Plane's front side

    def flat(self, points):
        d = points - self.origin
        import numpy as np
        return np.stack([d @ self.right, d @ self.up], 1), d @ self.out

    def height(self, uv):
        return terms(uv) @ self.shape

    def solid(self, uv):
        import numpy as np
        return self.origin + np.outer(uv[:, 0], self.right) + np.outer(uv[:, 1], self.up) + np.outer(self.height(uv), self.out)

    def normal(self, uv):
        import numpy as np
        n = self.out - np.outer(terms(uv, 1, 0) @ self.shape, self.right) - np.outer(terms(uv, 0, 1) @ self.shape, self.up)
        return n / np.linalg.norm(n, axis=1)[:, None]

    def shrunk(self, by: float):
        """the opening with every edge moved inwards"""
        import numpy as np
        before, after = self.opening - np.roll(self.opening, 1, 0), np.roll(self.opening, -1, 0) - self.opening
        a, b = (np.stack([-d[:, 1], d[:, 0]], 1) / np.linalg.norm(d, axis=1)[:, None] for d in (before, after))
        return self.opening + by * (a + b) / (1 + (a * b).sum(1))[:, None]

    def frame_edge(self, frame: Mesh):
        """the middle between the outer and the inner side of the frame, along its inner edge"""
        import numpy as np
        uv, height = self.flat(np.unique(np.round(frame.point[np.unique(frame.triangles())], 5), axis=0))
        near = (abs(height) < .035) & within(uv, self.opening)
        uv, height = uv[near], height[near]
        away = to_edge(uv, self.opening)
        ring = (away > FRAME_EDGE[self.kind][0]) & (away < FRAME_EDGE[self.kind][1])
        uv, height, seat, level = uv[ring], height[ring], [], []
        while len(uv):
            same = np.linalg.norm(uv - uv[0], axis=1) < .004
            if .002 < np.ptp(height[same]) < .012:          # both sides of the frame are there
                seat.append(uv[same].mean(0))
                level.append((height[same].min() + height[same].max()) / 2)
            uv, height = uv[~same], height[~same]
        if len(seat) < 30:
            raise ValueError(f'{FRAME}: the frame of the {self.kind} window has changed, only {len(seat)} places of its inner edge found')
        return np.array(seat), np.array(level)


def panes(skin: Mesh, frame: Mesh) -> list[Pane]:
    """The six panes, with the lower left corner of each in the pictures: pilot's side left, windshields on top."""
    import numpy as np
    made = [Pane(kind, side, corners, frame) for (kind, side), corners in openings(skin).items()]
    rows = [[p for p in made if p.kind == kind] for kind in ('front', 'side', 'aft')]
    tall = [max(np.ptp(p.edge[:, 1]) for p in row) * UV_PER_METRE for row in rows]
    gap = (1 - sum(tall)) / (len(rows) + 1)
    if gap * SIZE < 8:
        raise ValueError('the panes do not fit into the picture: lower UV_PER_METRE')
    top = 1.
    for row, height in zip(rows, tall):
        top -= gap + height
        lower, upper = (round(SIZE * y) / SIZE for y in (top - gap / 2, top + height + gap / 2))
        for column, p in enumerate(row):
            low, high = p.edge.min(0) * UV_PER_METRE, p.edge.max(0) * UV_PER_METRE
            p.corner = np.array(((column + .5) / 2 - (low[0] + high[0]) / 2, top + (height - high[1] - low[1]) / 2))
            p.cell = (column / 2, lower, (column + 1) / 2, upper)
    return made


# --------------------------------------------------------------------------------------------------------------------- the pictures
def pixels(p: Pane, size: int):
    """rows, columns and the place on the glass of the pixels that belong to a pane"""
    import numpy as np
    s = (np.arange(size) + .5) / size
    column, row = np.nonzero((s > p.cell[0]) & (s < p.cell[2]))[0], np.nonzero((1 - s > p.cell[1]) & (1 - s < p.cell[3]))[0]
    row, column = (a.ravel() for a in np.meshgrid(row, column, indexing='ij'))
    return row, column, (np.stack([s[column], 1 - s[row]], 1) - p.corner) / UV_PER_METRE


def under_ring(p: Pane, frame: Mesh, shape, back: float = .0025, fine: int = 4):
    """0..1 for each pixel of the pane's cell: how much of it lies under the metal ring around the windshield, and at least so far
    under it that nothing shows from outside"""
    import numpy as np
    from PIL import Image, ImageDraw, ImageFilter
    scale = UV_PER_METRE * SIZE * fine
    corner = frame.point[frame.triangles(frame.still())]
    uv, height = p.flat(corner.reshape(-1, 3))
    lifted, uv = (height - p.height(uv)).reshape(-1, 3), uv.reshape(-1, 3, 2)
    over = np.concatenate([uv, lifted[..., None]], 2)
    normal = np.cross(over[:, 1] - over[:, 0], over[:, 2] - over[:, 0])
    lid = ((lifted > -.0005) & (lifted < .009)).all(1) & (normal[:, 2] < -.9 * np.linalg.norm(normal, axis=1) - 1e-9)      # faces out
    lid &= within(uv.mean(1), p.opening)

    def place(uv):
        s = uv * UV_PER_METRE + p.corner
        return np.stack([s[..., 0] - p.cell[0], p.cell[3] - s[..., 1]], -1) * SIZE * fine - .5
    metal = Image.new('L', (shape[1] * fine, shape[0] * fine), 255)
    draw = ImageDraw.Draw(metal)
    draw.polygon([tuple(c) for c in place(p.edge)], fill=0)
    for triangle in place(uv[lid]):
        draw.polygon([tuple(c) for c in triangle], fill=255)
    screws, back = (2 * math.ceil(d * scale) + 1 for d in (.003, back))
    metal = metal.filter(ImageFilter.MaxFilter(screws)).filter(ImageFilter.MinFilter(screws)).filter(ImageFilter.MinFilter(back))
    return np.asarray(metal.reduce(fine), float) / 255


def paint_colour(made: list[Pane], frame: Mesh):
    """Nearly clear glass; black under the ring, where the skin is open and the sky would show between the ring and the lining."""
    import numpy as np
    picture = np.empty((SIZE, SIZE, 4))
    picture[:] = (*TINT, DARKER)
    for p in made:
        if p.kind == 'front':
            row, column, _uv = pixels(p, SIZE)
            row, column = (slice(i.min(), i.max() + 1) for i in (row, column))
            seal = under_ring(p, frame, picture[row, column].shape)[..., None]
            picture[row, column] = (1 - seal) * (*TINT, DARKER) + seal * (*SEAL, 255)
    return np.round(picture).astype(np.uint8)


class Wiper:
    """One of our blades: its axis, its key table and the rubber that wipes."""

    def __init__(self, frame: Mesh, side: int):
        import numpy as np
        chain, parts = frame.moved_by(SWEEP[side])
        turn = [n for n, q in enumerate(chain) if q[0] == 'ANIM_rotate_begin' and q[-1] == SWEEP[side]]
        there, back = ([np.array(q[1:4], float) for q in part if q[0] == 'ANIM_trans'] for part in (chain[:turn[0]], chain[turn[0]:])) if turn else ([], [])
        keys = [q for q in chain if q[0] == 'ANIM_rotate_key']
        if (len(turn), len(there), len(back)) != (1, 1, 1) or abs(there[0] + back[0]).max() > 1e-4 or len(keys) < 2:      # to the pivot, turn, back
            raise ValueError(f'{FRAME}: the motion by {SWEEP[side]} has changed')
        self.pivot = there[0]
        self.axis = np.array(chain[turn[0]][1:4], float)
        self.axis /= np.linalg.norm(self.axis)
        self.sweep, self.angle = np.array([q[1:3] for q in keys], float).T
        rubber = self.rubber(frame, parts) - self.pivot
        along = rubber.mean(0) - self.axis * (rubber.mean(0) @ self.axis)
        spread = np.linalg.svd(rubber - rubber.mean(0))[2][0]
        self.ahead = spread - self.axis * (spread @ self.axis)
        self.ahead *= math.copysign(1 / np.linalg.norm(self.ahead), along @ self.ahead)
        self.across = np.cross(self.axis, self.ahead)
        self.near, self.far = (rubber @ self.ahead).min(), (rubber @ self.ahead).max()
        side_ways = rubber @ self.across
        self.offset, self.half = (side_ways.max() + side_ways.min()) / 2, np.ptp(side_ways) / 2

    @staticmethod
    def rubber(frame: Mesh, parts):
        """the corners of the blade's strips: the connected pieces that are about 44 cm long (the arm is longer, the rest short)"""
        import numpy as np
        point, name = np.unique(np.round(frame.point, 5), axis=0, return_inverse=True)
        triangle = name.ravel()[frame.triangles(parts)]
        group = np.arange(len(point))
        while True:
            low = group[triangle].min(1)
            before = group.copy()
            for k in range(3):
                np.minimum.at(group, triangle[:, k], low)
            if (before == group).all():
                break
        used = np.unique(triangle)
        pieces = [point[used[group[used] == g]] for g in np.unique(group[used])]
        rubber = [q for q in pieces if .38 < np.linalg.norm(np.ptp(q, 0)) < .60]
        if not rubber:
            raise ValueError(f'{FRAME}: a wiper has no rubber of the known length')
        return np.concatenate(rubber)

    def reaches(self, solid):
        """(sweep 0..1 at which the middle of the rubber stands over these points, whether it gets there at all); half a rubber more at both ends"""
        import numpy as np
        d = solid - self.pivot
        x, y = d @ self.ahead, d @ self.across
        r = np.hypot(x, y)
        along = np.sqrt(np.maximum(r * r - self.offset ** 2, 0))
        angle = np.degrees(np.arctan2(y, x) - np.arcsin(np.clip(self.offset / np.maximum(r, 1e-6), -1, 1)))
        spare = np.degrees(self.half / np.maximum(r, 1e-6))
        hit = (along >= self.near) & (along <= self.far) & (angle >= self.angle[0] - spare) & (angle <= self.angle[-1] + spare)
        return np.interp(angle, self.angle, self.sweep), hit


def paint_wiped(made: list[Pane], frame: Mesh):
    """Red: the captain's blade, green: the first officer's. 1 at its rest to 255 at the end of its sweep, 0 where it never comes."""
    import numpy as np
    picture = np.zeros((SIZE, SIZE, 4), np.uint8)
    for p in made:
        if p.kind == 'front':
            row, column, uv = pixels(p, SIZE)
            sweep, hit = Wiper(frame, p.side).reaches(p.solid(uv))
            picture[row, column, 0 if p.side > 0 else 1] = np.where(hit, np.round(1 + 254 * sweep), 0)
    return picture


def paint_heat(made: list[Pane], size: int = 256):
    """One heated film for each windshield (red, green) and one for the other windows of a side (blue, alpha). The film ends before the
    edge of the pane, so the ice goes last there; a gentle unevenness lets it break up in patches instead of all at once."""
    import numpy as np
    picture = np.zeros((size, size, 4), np.uint8)
    for p in made:
        row, column, uv = pixels(p, size)
        inner = np.clip(to_edge(uv, p.edge) / .11, 0, 1) * within(uv, p.edge)
        u, v = uv.T
        waves = (np.sin(21 * u + 9 * v) + np.sin(-15 * u + 26 * v + 1.3) + np.sin(37 * u - 17 * v + 4)) / 3
        heat = (.32 + .68 * inner * inner * (3 - 2 * inner)) * (.9 + .1 * waves)
        channel = (0 if p.side > 0 else 1) + (0 if p.kind == 'front' else 2)
        picture[row, column, channel] = np.round(255 * heat)
    return picture


def png(picture) -> bytes:
    from PIL import Image
    data = io.BytesIO()
    Image.fromarray(picture).save(data, 'PNG', optimize=True)
    return data.getvalue()


# ----------------------------------------------------------------------------------------------------------------------- the files
def number(value: float) -> str:
    text = f'{value:.6f}'.rstrip('0').rstrip('.')      # never an exponent: X-Plane reads 4.7e-07 as 4.7
    return '0' if text in ('-0', '') else text


def write_object(made: list[Pane], frame: Mesh, mark: str) -> str:
    import numpy as np
    up = os.path.relpath(PICTURES, GLASS.parent).replace(os.sep, '/')
    points, index, parts = [], [], []
    for p in made:
        first, start = sum(map(len, points)), sum(map(len, index))
        points.append(np.concatenate([p.solid(p.uv), p.normal(p.uv), p.uv * UV_PER_METRE + p.corner], 1))
        index.append(np.array(p.face).ravel() + first)
        parts.append((p, start, len(index[-1])))
    points, index = np.concatenate(points), np.concatenate(index)
    out = ['I', '800', 'OBJ', '', 'GLOBAL_cockpit_lit', f'TEXTURE {up}/{COLOUR}', f'RAIN_scale {RAIN_SCALE}',
           f'THERMAL_texture {up}/{HEAT}', f'WIPER_texture {up}/{WIPED}']
    out += [f'THERMAL_source2 {n} {seconds} sim/cockpit2/ice/ice_window_heat_on_window[{n}]' for n, seconds in enumerate(HEAT_SECONDS)]
    out += [f'WIPER_param {SWEEP[side]} 0.0 1.0 {BLADE_WIDTH}' for side in (1, -1)]
    out += ['BLEND_GLASS', 'GLOBAL_specular 1.0', f'POINT_COUNTS {len(points)} 0 0 {len(index)}', '', mark, '']
    out += ['VT ' + ' '.join(map(number, q)) for q in points]
    full = len(index) // 10 * 10
    out += ['IDX10 ' + ' '.join(map(str, index[i:i + 10])) for i in range(0, full, 10)] + [f'IDX {i}' for i in index[full:]]
    # Without the plugin the value is 0 and there is no glass: nobody has to look through something that nothing controls.
    out += ['', 'ANIM_begin', f'ANIM_hide -1000000 0.5 {SHOWN}']
    for n, (p, start, count) in enumerate(parts):
        out += ['TRIS_break'] * bool(n) + [f'# {p.kind}, {"left" if p.side > 0 else "right"}']      # a drop stays on its window
        if p.kind == 'side':                                                                        # the window that opens takes its glass along
            chain, _parts = frame.moved_by(SLIDES[p.side])
            out += ['ANIM_begin', *('\t'.join(q) for q in chain), f'TRIS {start} {count}', 'ANIM_end']
        else:
            out += [f'TRIS {start} {count}']
    return '\n'.join([*out, 'ANIM_end', ''])


ROW = re.compile(r'P _obja/(\d+)/(\S+) (.*?)\r?$', re.M)
SUPPLY = {'acf/_esys_amperage/rel_dice_window_heat': '4.000000000', 'acf/_esys_bus_bit_add/rel_dice_window_heat': '1'}


def attached(text: str) -> dict[int, dict[str, str]]:
    rows = collections.defaultdict(dict)
    for number_, key, value in ROW.findall(text):
        rows[int(number_)][key] = value
    count = re.search(r'^P _obja/count (\d+)', text, re.M)
    if not count or sorted(rows) != list(range(int(count[1]))):
        raise ValueError(f'{ACF}: the objects are not numbered from 0 to their count')
    return rows


def row_of(rows, path: Path) -> int | None:
    name = path.relative_to('objects').as_posix()
    return next((n for n, row in rows.items() if row.get('_v10_att_file_stl') == name), None)


def shift(text: str) -> float:
    """what turns a z of the skin into one of the frame: both objects are attached turned by 180 degrees"""
    rows = attached(text)
    skin, frame = (rows.get(row_of(rows, path)) for path in (SKIN, FRAME))
    if not skin or not frame:
        raise ValueError(f'{ACF}: {SKIN if not skin else FRAME} is not attached')
    for key in ('_v10_att_x_acf_prt_ref', '_v10_att_y_acf_prt_ref', '_v10_att_psi_ref', '_v10_att_phi_ref', '_v10_att_the_ref'):
        if abs(float(skin[key]) - float(frame[key])) > 1e-4 or key == '_v10_att_psi_ref' and abs(float(skin[key]) - 180) > 1e-4:
            raise ValueError(f'{ACF}: {SKIN} and {FRAME} are not attached alike: {key}')
    return (float(frame['_v10_att_z_acf_prt_ref']) - float(skin['_v10_att_z_acf_prt_ref'])) * .3048


def patch_acf(text: str) -> tuple[str, list[str]]:
    """The aircraft file with the glass as an object of X-Plane's kind 'glass, outside, with rain', and a supply for all four heated windows."""
    notes, end = [], '\r\n' if '\r\n' in text else '\n'
    rows = attached(text)
    model, there = rows[row_of(rows, FRAME)], row_of(rows, GLASS)
    # No _obj_hide_dataref: X-Plane does not allow one on glass with rain outside. It ignores the line and stops at a warning whenever
    # the aircraft is loaded. The object switches itself (ANIM_hide in write_object). A line of an older version is taken out.
    want = {'_obj_flags': '8194',
            **{key: value for key, value in model.items() if key.startswith('_v10_att_')},
            '_v10_att_file_stl': GLASS.relative_to('objects').as_posix(), '_v10_is_internal': '0', '_v10_steers_with_gear': '0'}
    n = len(rows) if there is None else there
    if there is None or rows[there] != want:
        block = ''.join(f'P _obja/{n}/{key} {want[key]}{end}' for key in sorted(want))
        if there is None:
            text = re.sub(r'^P _obja/count \d+', lambda _m: block + f'P _obja/count {n + 1}', text, count=1, flags=re.M)
        else:
            text = re.sub(rf'(?:^P _obja/{n}/[^\n]*\n)+', lambda _m: block, text, count=1, flags=re.M)
        notes.append(f'{ACF}: object {n} {"attached" if there is None else "corrected"}: {GLASS.name}')
    for key, value in SUPPLY.items():
        for window in ('1', '2', '3'):
            row = re.search(rf'^P {key}{window} (\S+)', text, re.M)
            if row and float(row[1]) == 0:              # what somebody has set stays
                text = text[:row.start(1)] + value + text[row.end(1):]
                notes.append(f'{ACF}: {key}{window} 0 -> {value}')
    return text, notes


# The cap of PROBE & WINDOW HEAT, its legend and the lamp in it moved with X-Plane's window heat, which is on by itself now whenever
# an engine runs. They show the pushbutton. The click stays X-Plane's command: the plugin turns the pushbutton with it, and the
# click sounds know it.
SWITCHED, PUSHBUTTON = 'sim/cockpit2/ice/ice_window_heat_on', 'a380x/xp12/ovhd/pb/probes_window_heat'
CLICKED, TOOLTIP = 'sim/ice/window_heat_tog', 'PROBE & WINDOW HEAT - AUTO / ON'
BUTTON = (Path('objects/interior/cockpit-controls/a380x_cockpit_controls.obj'),
          Path('objects/interior/cockpit-panels/decal_a380_pushbutton_decal.obj'),
          Path('objects/interior/cockpit-panels/panel_a380_cockpit_ovhd_knobs_4k.obj'))


def patch_button(text: str) -> tuple[str, int]:
    text, moves = re.subn(rf'^([ \t]*ANIM_\w+[^\n]*[ \t]){re.escape(SWITCHED)}(?=[ \t]*\r?$)', rf'\g<1>{PUSHBUTTON}', text, flags=re.M)
    text, names = re.subn(rf'^([ \t]*ATTR_manip_command[ \t]+\S+[ \t]+{re.escape(CLICKED)}[ \t]+)(?!{re.escape(TOOLTIP)}[ \t]*\r?$)[^\r\n]*',
                          rf'\g<1>{TOOLTIP}', text, flags=re.M)
    return text, moves + names


# A sound pack made before these selectors and windows had datarefs listens to switches of X-Plane that nothing moves here, so wipers and
# windows were silent. The sources are those of tools/fbw_sound_pack.py. An aircraft without the pack stays without.
SOUNDS = Path('plugins/A380XAvionics/sounds/fbw/events.txt')
HEARD = {'WIPER_CPT': 'a380x/xp12/wipers/captain_selector', 'WIPER_FO': 'a380x/xp12/wipers/first_officer_selector',
         'WIN_CPT': SLIDES[1], 'WIN_FO': SLIDES[-1]}


def patch_sounds(text: str) -> tuple[str, int]:
    changed = 0
    for source, dataref in HEARD.items():
        text, count = re.subn(rf'^SRC {source} dref sim/cockpit2/switches/generic_lights_switch [^\r\n]*', f'SRC {source} dref {dataref} -1 1', text, flags=re.M)
        changed += count
    return text, changed


def mark_of(skin: Mesh, frame: Mesh) -> str:
    """The first line after the header: what the glass is made from, so that --check need not make it again. Other changes of these
    objects do not count."""
    import numpy as np
    made_from = hashlib.sha256()
    for corners in (*openings(skin).values(), frame.point[frame.triangles(frame.still())]):
        made_from.update((np.round(corners, 4) + 0.).tobytes())
    for dataref in (*SWEEP.values(), *SLIDES.values()):
        chain, parts = frame.moved_by(dataref)
        made_from.update(repr(chain).encode() + (np.round(frame.point[frame.triangles(parts)], 4) + 0.).tobytes())
    return f'# A380X COCKPIT GLASS V{VERSION} {made_from.hexdigest()[:16]}: tools/build_cockpit_glass.py'


def complete(root: Path, mark: str) -> bool:
    if not all((root / PICTURES / name).is_file() for name in (COLOUR, WIPED, HEAT)) or not (root / GLASS).is_file():
        return False
    with open(root / GLASS, encoding='latin-1') as source:
        return any(line.rstrip() == mark for _n, line in zip(range(40), source))


def changes(root: Path) -> tuple[dict[Path, bytes], list[str]]:
    """Every file of the aircraft that is to change, with its new contents, and what changes."""
    def read(path):
        return (root / path).read_bytes().decode('latin-1')        # keeps every byte as it is
    result, notes = {}, []
    acf = read(ACF)
    move = shift(acf)
    text, said = patch_acf(acf)
    if said:
        result[ACF] = text.encode('latin-1')
        notes += said
    skin, frame = Mesh(read(SKIN), move), Mesh(read(FRAME))
    mark = mark_of(skin, frame)
    if not complete(root, mark):
        made = panes(skin, frame)
        files = {GLASS: write_object(made, frame, mark).encode('ascii'), PICTURES / COLOUR: png(paint_colour(made, frame)),
                 PICTURES / WIPED: png(paint_wiped(made, frame)), PICTURES / HEAT: png(paint_heat(made))}
        for path, data in files.items():
            notes.append(f'{path}: {"replaced" if (root / path).is_file() else "new"}, {len(data)} bytes')
            result[path] = data
    for path in BUTTON:
        text, count = patch_button(read(path))
        if count:
            result[path] = text.encode('latin-1')
            notes.append(f'{path}: PROBE & WINDOW HEAT shows its own position ({count} places)')
    if (root / SOUNDS).is_file():
        text, count = patch_sounds(read(SOUNDS))
        if count:
            result[SOUNDS] = text.encode('latin-1')
            notes.append(f'{SOUNDS}: wipers and sliding windows are heard ({count} sources)')
    return result, notes


def main(argv: list[str]) -> int:
    how = argv.pop(0) if argv[:1] in (['--check'], ['--in-place']) else None
    if len(argv) != (1 if how else 2):
        sys.exit(__doc__)
    root = Path(argv[0]).resolve()
    if not (root / ACF).is_file():
        sys.exit(f'{root}: no {ACF} here')
    target = root if how else Path(argv[1]).resolve()
    if not how and (target == root or root in target.parents):
        sys.exit('The output folder lies inside the aircraft; use --in-place to change the aircraft itself')
    try:
        result, notes = changes(root)
    except (OSError, ValueError) as error:
        sys.exit(f'Nothing written: {error}')
    print(*notes, sep='\n', end='\n' if notes else '')
    if how == '--check':
        print('cockpit glass:', f'{len(result)} files to change' if result else 'complete')
        return 1 if result else 0
    parts, said = {}, 'Nothing written'
    try:
        for name, data in result.items():
            path = target / name
            path.parent.mkdir(parents=True, exist_ok=True)
            part = path.with_name(path.name + '.part')     # never half a file, and no change at all when the disk is full
            parts[part] = path
            part.write_bytes(data)
        said = 'Not finished, run this again'
        for part, path in sorted(parts.items(), key=lambda pair: pair[1].name == ACF.name):      # the aircraft file names the glass: last
            os.replace(part, path)
    except OSError as error:
        for part in parts:
            part.unlink(missing_ok=True)
        sys.exit(f'{said}: {error}')
    print(f'{len(result)} files written to {target}' if result else 'Nothing to change')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
