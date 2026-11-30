#!/usr/bin/env python3
"""tools/glareshield_lens_backing.py."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import cockpit_feedback as cf  # noqa: E402
import glareshield_lens_backing as lb  # noqa: E402
from obj8_numbers import has_exponent  # noqa: E402

AIRCRAFT = ROOT / 'output/A380X-XP12'


@unittest.skipUnless(cf.DEFAULT_SOURCE.is_file(), 'FBW cockpit glTF not available')
class Backing(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = cf.Source(cf.DEFAULT_SOURCE)

    def test_quad_behind_the_legend_facing_the_crew(self):
        for short in ('CS', 'FO'):
            for key in lb.KEYS:
                node = f'PUSH_GLARESHIELD_{short}_{key}'
                corners, normal = lb.lens_quad(self.source, node)
                centre = tuple(sum(c[a] for c in corners) / 4 for a in range(3))
                self.assertGreater(cf._dot(normal, cf._sub(cf.EYE, centre)), 0, node)
                face = [p for seq in ('_SEQ1', '_SEQ2') if node + seq in self.source.names
                        for _m, ts, _c in self.source.primitives(self.source.names[node + seq]) for t in ts for p in t]
                behind = [cf._dot(cf._sub(p, centre), normal) for p in face]
                self.assertTrue(all(b > lb.BACK * 0.5 for b in behind), node)     # every legend point in front
                vt, order = lb.quad_lines(corners, normal)
                a, b, c = (corners[i] for i in order[:3])
                self.assertLess(cf._dot(cf._cross(cf._sub(b, a), cf._sub(c, a)), normal), 0, node)   # OBJ8 front
                self.assertFalse(any(has_exponent(line) for line in vt))

    @unittest.skipUnless((AIRCRAFT / lb.OBJ).is_file(), 'aircraft not present')
    def test_patch_counts_and_idempotent(self):
        text = (AIRCRAFT / lb.OBJ).read_bytes().decode('latin-1')
        if lb.MARKER in text:
            self.assertEqual(lb.patch(text, self.source), (text, []))
            return
        out, done = lb.patch(text, self.source)
        self.assertEqual(len(done), 10)
        counts = list(map(int, next(l for l in out.split('\n') if l.startswith('POINT_COUNTS')).split()[1:]))
        self.assertEqual(sum(l.startswith('VT') for l in out.split('\n')), counts[0])
        self.assertEqual(out.count(lb.MARKER), 10)
        self.assertEqual(out.count('ANIM_begin'), out.count('ANIM_end'))
        self.assertEqual(lb.patch(out, self.source), (out, []))


if __name__ == '__main__':
    unittest.main()
