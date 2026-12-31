# SPDX-License-Identifier: GPL-3.0-or-later
"""The upper deck bridge as an object against the C code that plans and moves it (native/ground). Needs a C compiler (cc).
Run with: python3 -m unittest discover -s tools/ground -p 'test_*.py'"""
import contextlib
import ctypes as C
import io
import math
import os
import random
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import numpy as np

import make_upper_bridge as made
from obj8 import Obj8

GROUND = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../native/ground')
D = C.c_double


class Pose(C.Structure): _fields_ = [(n, D) for n in ('x', 'z', 'h', 'len', 'cab', 'floor_t', 'floor_c')] + [('size', C.c_int), ('stairs', C.c_int)]
class Moves(C.Structure): _fields_ = [(n, D) for n in ('floor', 'pitch', 'length', 'cab', 'legs', 'stairs', 'foot')]
class Shape(C.Structure): _fields_ = [('n', C.c_int), ('tag', C.c_int), ('x', D * 8), ('z', D * 8), ('r', D), ('y0', D), ('y1', D), ('bx', D), ('bz', D), ('br', D)]


def number(text, name): return float(re.search(r'#define %s (-?[\d.]+)' % name, text).group(1))


class UpperBridge(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        with contextlib.redirect_stdout(io.StringIO()): made.main(cls.folder.name)
        cls.names = [f'a380x_upper_bridge_{size}{style}.obj' for size in 'sl' for style in range(4)]
        cls.objects = {n: Obj8(os.path.join(cls.folder.name, n)) for n in cls.names}
        cls.header, cls.plugin = (Path(GROUND, n).read_text(encoding='utf-8') for n in ('upper_bridge.h', 'a380x_upper_bridge.inc'))
        c = os.path.join(cls.folder.name, 'view.c'); lib = os.path.join(cls.folder.name, 'view.so')
        with open(c, 'w', encoding='ascii') as f:
            f.write('#include "upper_bridge.h"\nvoid moves(const UbPose *q, double f, double s, double down, UbObject *v) { ub_object(q, f, s, down, v); }\n'
                    'int shapes(const UbPose *q, UbShape *o) { return ub_up_shapes(q, o); }\nint sizes(int i) { return i ? (int)sizeof(UbShape) : (int)sizeof(UbPose); }\n')
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O1', '-shared', '-fPIC', '-I', GROUND, c, '-o', lib, '-lm'], check=True)
        cls.c = C.CDLL(lib)
        assert cls.c.sizes(0) == C.sizeof(Pose) and cls.c.sizes(1) == C.sizeof(Shape)

    @classmethod
    def tearDownClass(cls): cls.folder.cleanup()

    def values(self, q, ground=0.0, foot=0.0, down=1.0, canopy=0.0, **more):
        v = Moves(); self.c.moves(C.byref(q), D(ground), D(foot), D(down), C.byref(v))
        out = {made.REF + n: getattr(v, n) for n in ('floor', 'pitch', 'length', 'cab', 'legs', 'stairs')}
        out.update({made.STEER: 0.0, made.WHEEL_L: 0.0, made.WHEEL_R: 0.0, made.CANOPY: canopy, made.LAMPS: 0.0, made.TIME: 0.0}); out.update(more)
        return out, v

    def poses(self, count, seed=1):
        """The tower at 0, 0 and the tunnel straight ahead: then the plan is the object seen from above, turned by half a turn."""
        r = random.Random(seed)
        for i in range(count):
            size = i % 2; lo, hi = made.RANGE['sl'[size]]; ln = r.uniform(lo, hi); floor = r.uniform(8.6, 10.2)
            yield Pose(0, 0, 0, ln, r.uniform(-85, 20), floor, max(r.uniform(7.9, 8.6), floor - (ln - made.AXIS) / 12), size, i % 3), r

    def test_files_are_whole_and_light(self):
        for n, o in self.objects.items():
            with self.subTest(n):
                self.assertEqual(o.faults(), [])
                self.assertEqual(o.levels(), [(0, 400), (400, 2500)])                                    # as X-Plane's own bridge
                near, far = (sum(int(p[2]) // 3 for p in part if p[0] == 'TRIS') for part in self.halves(o))
                self.assertLess(len(o.vertices), 9000); self.assertLess(near, 3700); self.assertLess(far, 900)
                self.assertLess(sum(p[0] == 'TRIS' for p in o.commands), 36)
                self.assertLess(os.path.getsize(os.path.join(self.folder.name, n)), 650000)

    @staticmethod
    def halves(o):
        cut = [i for i, p in enumerate(o.commands) if p[0] == 'ATTR_LOD'][1]
        return o.commands[:cut], o.commands[cut:]

    def test_wears_the_texture_of_its_style(self):
        for n, o in self.objects.items():
            colour = 1 + int(n[-5]) // 2
            self.assertEqual([o.head[k] for k in ('TEXTURE', 'TEXTURE_LIT', 'TEXTURE_NORMAL')], [[f'jetway_{colour}_{k}.png'] for k in ('ALB', 'LIT', 'NML')])
            self.assertEqual(o.lights(), {'HGV_roto_beacon_fwd', 'HGV_roto_beacon_aft'})                # X-Plane's own, our other vehicles have them too

    def test_plugin_gives_every_value_the_object_asks_for(self):
        listed = re.findall(r'"(a380x/xp12/ground/j/\w+)"', self.plugin)
        for o in self.objects.values(): self.assertEqual(o.refs() - {made.TIME}, set(listed))
        self.assertEqual(len(listed), 11)

    def test_both_sides_have_the_same_numbers(self):
        h = self.header
        for name, value in (('UB_AXIS', made.AXIS), ('UB_REACH', made.REACH), ('UB_LEG', made.LEG), ('UB_STAIRS', made.STAIR[3]), ('UB_STAIRS_SIDE', made.STAIR[0]),
                            ('UB_ROLLER', made.STAIR_R), ('UB_WHEEL', made.WHEEL_R_M), ('UB_TRACK', made.WHEEL_X)): self.assertEqual(number(h, name), value, name)
        sizes = re.search(r'ub_sizes\[2\] = \{\{([\d., ]+)\}, \{([\d., ]+)\}\}', h).groups()
        for key, row in zip('sl', sizes): self.assertEqual([round(float(x), 6) for x in row.split(',')], [made.SECTION[key]] + [round(x, 6) for x in made.RANGE[key]])

    def test_wheels_and_stairs_stand_on_the_ground(self):
        for q, r in self.poses(60):
            ground, foot = r.uniform(-.3, .3), r.uniform(-.3, .3); values, v = self.values(q, ground, foot)
            parts = self.objects[self.names[q.size * 4 + 1]].draw(values)
            wheels = np.concatenate([t.reshape(-1, 3) for t, refs in parts if made.WHEEL_L in refs or made.WHEEL_R in refs])
            stairs = np.concatenate([t.reshape(-1, 3) for t, refs in parts if made.STAIRS in refs])
            self.assertAlmostEqual(wheels[:, 1].min(), ground, delta=0.012)                              # a tyre of 18 flats
            self.assertAlmostEqual(-(wheels[:, 2].min() + wheels[:, 2].max()) / 2, v.foot - made.WHEEL_R_M * math.sin(math.radians(v.pitch)), delta=0.004)      # they lean with the tunnel
            self.assertAlmostEqual(stairs[:, 1].min(), foot, delta=0.012)

    def test_cab_stands_level_at_the_door(self):
        for q, _ in self.poses(60, 2):
            values, _ = self.values(q); parts = self.objects[self.names[q.size * 4]].draw(values)
            floor = np.concatenate([t.reshape(-1, 3) for t, refs in parts if made.CAB in refs and made.CANOPY not in refs])
            a = math.radians(q.cab); ahead = floor[:, 0] * math.sin(a) - (floor[:, 2] + q.len) * math.cos(a)      # metres before the cab's pivot
            edge = floor[ahead > ahead.max() - 0.001]
            self.assertAlmostEqual(ahead.max(), made.REACH, delta=0.002)
            self.assertAlmostEqual(edge[:, 1].min(), q.floor_c, delta=0.002); self.assertAlmostEqual(edge[:, 1].max(), q.floor_c, delta=0.002)

    def test_canopy_meets_the_skin(self):
        """The skin at U1L is known as heights above the floor and metres behind its edge: the cushion is pressed on a little, all the way up."""
        q = Pose(0, 0, 0, 25, 0, 8.6, 8.2, 0, 1); edge = q.len + made.REACH
        for canopy, near, far in ((1.0, 0.0, 0.08), (0.0, -0.75, -0.50)):
            values, _ = self.values(q, canopy=canopy); t = np.concatenate([t for t, refs in self.objects[self.names[0]].draw(values) if made.CANOPY in refs])
            for y, behind in made.SKIN[2:-3]:
                cut = []
                for i in range(3):
                    a, b = t[:, i], t[:, (i + 1) % 3]; u = (q.floor_c + y - a[:, 1]) / np.where(a[:, 1] == b[:, 1], np.nan, b[:, 1] - a[:, 1]); k = (u >= 0) & (u <= 1)
                    cut.append((a[:, 2] + (b[:, 2] - a[:, 2]) * u)[k])
                self.assertTrue(near < -np.concatenate(cut).min() - edge - behind < far, (canopy, y, behind, -np.concatenate(cut).min() - edge))

    def test_shapes_of_the_planner_enclose_the_object(self):
        """What the planner keeps clear of everything is the whole bridge: no part of it sticks out by more than 0.12 m (steepest tunnel, its roof at the drum)."""
        for q, _ in self.poses(24, 3):
            values, _ = self.values(q, down=0.0 if q.stairs == 0 else 1.0); o = (Shape * 40)(); n = self.c.shapes(C.byref(q), o)
            for level, most in ((10.0, 0.13), (1000.0, 0.33)):                                             # far away the hood is one piece
                t = np.concatenate([t for t, _ in self.objects[self.names[q.size * 4 + 1]].draw(values, level)])
                t = t[np.linalg.norm(np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]), axis=1) > 1e-6]            # without the empty ones that only give its size
                p = np.concatenate([t.reshape(-1, 3), t.mean(axis=1), (t[:, 0] + t[:, 1]) / 2, (t[:, 1] + t[:, 2]) / 2, (t[:, 2] + t[:, 0]) / 2]); p = p[p[:, 1] > 0.0]
                p = p[np.hypot(p[:, 0], p[:, 2]) > 1.5]                                                       # its mast stands round the airport's
                out = np.min([self.outside(s, p) for s in o[:n]], axis=0); worst = p[out.argmax()]
                self.assertLess(out.max(), most, (q.size, q.len, q.cab, q.stairs, worst))

    @staticmethod
    def outside(s, p):
        """Metres by which points of the object lie outside of a prism; plan x = - object x, plan z = - object z."""
        x, z, y = -p[:, 0], -p[:, 2], p[:, 1]; flat = np.full(len(p), 1e9); inside = np.full(len(p), s.n > 2)
        turn = np.sign(sum(s.x[i] * s.z[(i + 1) % s.n] - s.x[(i + 1) % s.n] * s.z[i] for i in range(s.n)))
        for i in range(s.n):
            ax, az, bx, bz = s.x[i], s.z[i], s.x[(i + 1) % s.n], s.z[(i + 1) % s.n]; dx, dz = bx - ax, bz - az; ll = dx * dx + dz * dz
            u = np.clip(((x - ax) * dx + (z - az) * dz) / ll, 0, 1) if ll > 0 else np.zeros(len(p))
            flat = np.minimum(flat, np.hypot(x - ax - u * dx, z - az - u * dz)); inside &= turn * (dx * (z - az) - dz * (x - ax)) >= 0
        flat = np.maximum(np.where(inside, 0.0, flat) - s.r, 0.0)
        return np.hypot(flat, np.maximum(np.maximum(s.y0 - y, y - s.y1), 0.0))


if __name__ == '__main__':
    unittest.main()
