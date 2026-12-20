#!/usr/bin/env python3
"""exterior_light_looks: the thrown light is untouched, nothing seen goes dark at the horizon, lit lenses only when on."""
import unittest

import numpy as np

import exterior_light_looks as x

LUMA = np.array([0.2126, 0.7152, 0.0722])


def light(kind, what, rgb, index, cd, d, width):
    return "LIGHT_PARAM\tairplane_" + f"{kind}_{what} 1 2 3 " + " ".join(map(str, [*rgb, index, f"{cd}cd", *d, width]))


def pair(*a): return [light(a[0], "bb", *a[1:]), light(a[0], "pm", *a[1:])]


TEXT = "\n".join(["I", "800", "OBJ", "", "POINT_COUNTS\t0\t0\t0\t0", "", "# exterior lights: tools/exterior_lights.py",
                  *pair("beacon", (1, 0, 0), 0, 40000, (0, 1, 0), 0.0436), *pair("landing", (.76, .66, .58), 0, 765000, (0, 0, -1), .976),
                  "ANIM_begin", "\tANIM_trans\t1\t0\t0\t1\t0\t0", *pair("nav", (1, 0, 0), 0, 3000, (-.8, 0, -.6), .57),
                  *pair("strobe", (1, 1, 1), 0, 100000, (-1, 0, 0), .0436), "ANIM_end",
                  "ANIM_begin", "\tANIM_trans\t-1\t0\t0\t-1\t0\t0", *pair("nav", (.02, .74, .36), 0, 3000, (.8, 0, -.6), .57), "ANIM_end",
                  "ANIM_begin", "\tANIM_hide\t0\t0.99\tsim/flightmodel2/gear/deploy_ratio[0]",
                  *pair("taxi", (.76, .66, .58), 0, 300000, (0, 0, -1), .906), "ANIM_end", ""])


class Looks(unittest.TestCase):
    def setUp(self):
        self.new = x.rework(TEXT); self.lines = [l.strip() for l in self.new.split("\n")]

    def bb(self, kind):
        return [list(map(float, l.replace("cd", "").split()[2:])) for l in self.lines if l.startswith(f"LIGHT_PARAM\tairplane_{kind}_bb")]

    def test_thrown_light_is_untouched(self):
        pm = lambda t: [l.strip() for l in t if "_pm " in l]
        self.assertEqual(pm(self.lines), pm(TEXT.split("\n")))

    def test_what_is_seen(self):
        for kind in ("beacon", "nav", "strobe"):
            for b in self.bb(kind): self.assertGreater(LUMA @ b[3:6], 0.99)      # the eye gets the candela written
        self.assertEqual(self.bb("beacon")[0][8:], [0, 0, 0, 1])                 # seen from every side
        self.assertEqual(self.bb("strobe")[0][8:], [0, 0, 0, 1])
        for kind in ("landing", "taxi"): self.assertEqual(len(self.bb(kind)), 2)  # the beam and a wide, weak one

    def test_lenses(self):
        n = len(x.PAIRS) * 2 + len(x.SINGLES)
        self.assertEqual(sum(l.startswith("TRIS") for l in self.lines), n)
        self.assertEqual(self.lines.count("ANIM_begin"), self.lines.count("ANIM_end"))
        for i, l in enumerate(self.lines):
            if l.startswith("ATTR_light_level\t"):
                self.assertEqual(self.lines[i - 1], f"ANIM_hide\t-1\t0.004\t{l.split()[3]}")    # off: the lens is not drawn
        count = next(l for l in self.lines if l.startswith("POINT_COUNTS")).split()
        self.assertEqual(int(count[1]), sum(l.startswith("VT") for l in self.lines))
        self.assertEqual(int(count[4]), sum(len(l.split()) - 1 for l in self.lines if l.startswith("IDX")))
        self.assertNotRegex(self.new, r"\de-")                                    # OBJ8 reads no exponent notation

    def test_faces_look_outward(self):
        for _group, _cell, _ref, _nits, (pts, tri) in x.lenses():
            for t in tri:
                a, b, c = (pts[i][0] for i in t)
                self.assertGreater(np.cross(b - a, c - a) @ sum(pts[i][1] for i in t), 0)       # written reversed: clockwise

    def test_once(self): self.assertEqual(x.rework(self.new), self.new)


if __name__ == "__main__":
    unittest.main()
