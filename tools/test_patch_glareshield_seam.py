"""Run with: python3 -m unittest discover -s tools -p test_patch_glareshield_seam.py"""
import unittest

import patch_glareshield_seam as p

OBJ = """I
800
OBJ
POINT_COUNTS\t3\t0\t0\t3
VT\t0\t0\t0\t0\t1\t0\t0\t0
VT\t1\t0\t0\t0\t1\t0\t1\t0
VT\t0\t0\t1\t0\t1\t0\t0\t1
IDX\t0
IDX\t1
IDX\t2
TRIS\t0\t3
"""


class SeamTests(unittest.TestCase):
    def test_appends_valid_strip_once(self):
        new, tris = p.patch(OBJ)
        rows = [r.split() for r in new.split('\n') if r]
        vts = [r for r in rows if r[0] == 'VT']
        idx = [int(r[1]) for r in rows if r[0] in ('IDX', 'IDX10')]
        counts = next(r for r in rows if r[0] == 'POINT_COUNTS')
        self.assertEqual((int(counts[1]), int(counts[4])), (len(vts), len(idx)))
        self.assertEqual(tris * 3, len(idx) - 3)
        self.assertTrue(all(0 <= i < len(vts) for i in idx))
        self.assertEqual(rows[-1], ['TRIS', '3', str(tris * 3)])
        self.assertNotIn('e', ''.join(v for r in vts for v in r[1:]))  # OBJ8 has no exponent notation
        self.assertEqual(p.patch(new), (new, 0))


if __name__ == '__main__':
    unittest.main()
