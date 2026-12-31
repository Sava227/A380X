# SPDX-License-Identifier: GPL-3.0-or-later
"""The ground vehicles as objects against the C table that drives them (native/ground/a380x_ground_model.h). Needs a C compiler (cc).
Run with: python3 -m unittest discover -s tools/ground -p 'test_*.py'"""
import contextlib
import ctypes as C
import io
import math
import os
import subprocess
import tempfile
import unittest

import numpy as np

import make_ground_equipment as made
from obj8 import Obj8

GROUND = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../native/ground')
V = 'a380x/xp12/ground/v/'
VIEW = '''#include "a380x_ground_model.h"
int types(void) { return GV_TYPES; }
int rows(void) { return GS_VEHICLES; }
const char *type(int i, double *v)
{
    const GsType *t = gs_types + i;
    const double out[7] = {t->left, t->right, t->front, t->rear, t->high, t->rest, t->wheelbase};
    int k;
    for (k = 0; k < 7; ++k) v[k] = out[k];
    return t->object;
}
/* at the aircraft: type, service, rear axle x, z, heading, hose, place */
void row(int i, double *v)
{
    GsView w;
    gs_view(gs_vehicles + i, 1.0, 0.0, &w);
    v[0] = gs_vehicles[i].type; v[1] = gs_vehicles[i].service; v[2] = w.pose.x; v[3] = w.pose.z; v[4] = w.pose.a; v[5] = gs_hook(gs_vehicles + i); v[6] = gs_vehicles[i].place;
}
'''


class GroundEquipment(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory(); out = cls.folder.name
        with contextlib.redirect_stdout(io.StringIO()): made.main(out)
        c, lib = os.path.join(out, 'view.c'), os.path.join(out, 'view.so')
        with open(c, 'w', encoding='ascii') as f: f.write(VIEW)
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O1', '-shared', '-fPIC', '-I', GROUND, c, '-o', lib, '-lm'], check=True)
        cls.c = C.CDLL(lib); cls.c.type.restype = C.c_char_p; cls.types, cls.rows = [], []
        for i in range(cls.c.types()): v = (C.c_double * 7)(); name = cls.c.type(i, v).decode(); cls.types.append((name, *v))
        for i in range(cls.c.rows()): v = (C.c_double * 7)(); cls.c.row(i, v); cls.rows.append(list(v))
        cls.objects = {t[0]: Obj8(os.path.join(out, f'a380x_gse_{t[0]}.obj')) for t in cls.types}

    @classmethod
    def tearDownClass(cls): cls.folder.cleanup()

    @staticmethod
    def values(**given): return {V + n: given.get(n, 0.0) for n in ('lift', 'bridge', 'steer', 'wheel', 'lamps')} | {'sim/time/total_running_time_sec': 0.0}

    def test_files_are_whole(self):
        for name, o in self.objects.items():
            with self.subTest(name): self.assertEqual(o.faults(), []); self.assertLess(len(o.vertices), 11000)

    def test_outlines_of_the_table_are_those_of_the_objects(self):
        """bridge_room.h keeps these outlines clear of the jet bridges; only mirrors and beacons may stick out of them."""
        ends = {'belt_loader': 5.2, 'dolly': 2.3}                                                        # a narrow belt and a tow bar reach farther
        for name, left, right, front, rear, high, rest, _ in self.types:
            if not left: continue
            with self.subTest(name):
                p = np.concatenate([t.reshape(-1, 3) for t, _ in self.objects[name].draw(self.values(lift=rest))]); p = p[-p[:, 2] <= ends.get(name, 99.0)]
                body = p[(p[:, 1] < 1.3) | (p[:, 1] > high - 0.3)]                                       # mirrors hang between the two
                self.assertAlmostEqual(-p[:, 2].min(), front, delta=0.03 if name not in ends else 0.6); self.assertAlmostEqual(p[:, 2].max(), rear, delta=0.03)
                self.assertLess(p[:, 1].max(), high + 0.15)
                self.assertAlmostEqual(-body[:, 0].min(), left, delta=0.06); self.assertAlmostEqual(body[:, 0].max(), right, delta=0.06)
                self.assertLess(np.abs(p[:, 0]).max(), max(left, right) + 0.26)

    def test_hoses_reach_the_same_couplings_from_both_places(self):
        """Heights of the belly fairing's underside above the ground, by metres along the fuselage, where the air couplings are."""
        belly = lambda z: np.interp(z, (12.0, 13.0, 14.0, 15.0), (2.33, 2.39, 2.47, 2.57))
        ends = {}
        for kind, service, x, z, a, hook, _ in self.rows:
            name = self.types[int(kind)][0]
            if name not in ('asu', 'acu'): continue
            shown, hidden = (self.objects[name].draw(self.values(bridge=b)) for b in (hook, 0.0)); hose = [t.reshape(-1, 3) for t, refs in shown][len(hidden):] if len(shown) > len(hidden) else []
            self.assertTrue(hose, name); p = np.concatenate(hose); self.assertGreater(p[:, 1].min(), -0.01)
            s, c = math.sin(math.radians(a)), math.cos(math.radians(a)); px, pz = x + p[:, 2] * s - p[:, 0] * c, z - p[:, 2] * c - p[:, 0] * s
            top = p[:, 1] > p[:, 1].max() - 0.005; at = np.unique(np.round(np.c_[px, pz][top], 1), axis=0)
            self.assertLess(abs(p[:, 1].max() - belly(pz[top].mean())), 0.12, name); self.assertLess(np.abs(px[top]).max(), 2.0)
            end = p[(p[:, 1] < p[:, 1].max() - 0.05) & (p[:, 1] > p[:, 1].max() - 0.2)]                  # between the two ends of a coupling: that is the hose in it
            for q in p[top]: self.assertLess(np.hypot(end[:, 0] - q[0], end[:, 2] - q[2]).min(), 0.25, name)
            ends.setdefault(name, []).append((at.min(0), at.max(0)))
        for name, (one, two) in ends.items(): self.assertLess(np.abs(np.array(one) - np.array(two)).max(), 0.11, name)


if __name__ == '__main__':
    unittest.main()
