#!/usr/bin/env python3
"""cockpit_panel_fixes: baked ZOOM squares, RTO ARM and ACCUS REINFLATE click faces, RMP pointers, legend split, tooltips."""
import unittest

import numpy as np

import cockpit_panel_fixes as p


def obj(vt, idx, body, texture="TEXTURE a.png"):
    return "\n".join(["I", "800", "OBJ", "", texture, f"POINT_COUNTS\t{len(vt)}\t0\t0\t{len(idx)}",
                      *("VT\t" + "\t".join(map(str, v)) for v in vt), *(f"IDX\t{i}" for i in idx), *body, ""])


def quad(c, uv=(0, 0)):
    return [(c[0] + a, c[1] + b, c[2], 0, 0, -1, *uv) for a, b in ((0, 0), (.001, 0), (.001, .001), (0, .001))]


FACE = [0, 2, 1, 0, 3, 2]


def draws(text):
    """(light level, light ref, vertices) of every TRIS."""
    lines = text.split("\n"); vt, idx = p.arrays(lines); ref, out = None, []
    for l in lines:
        w = l.split()
        if w[:1] == ["ATTR_light_level"]: ref = w[3]
        if w[:1] == ["TRIS"]: out.append((ref, vt[idx[int(w[1]):int(w[1]) + int(w[2])]]))
    return out


class PanelFixes(unittest.TestCase):
    def test_legends(self):
        zoom = (0.644, 0.149)
        vt = quad((.16, 2.94, 32.73), zoom) + quad((-.14, 2.94, 32.73), zoom) + quad((.2, 2.95, 32.73)) + quad((0, 2.4, 32.1)) \
            + quad((0, 3.6, 31.9))
        idx = [4 * k + i for k in range(5) for i in FACE]
        text = obj(vt, idx, [f"ATTR_light_level 0 1 {p.OLD_REF}", *(f"\tTRIS\t{6 * k} 6" for k in range(5))])
        new = p.split_integral(p.drop_baked_zoom(text))
        self.assertEqual([d[0] for d in draws(new)], [p.GLARE_REF, p.PANEL_REF, p.PANEL_REF])   # glareshield, pedestal, overhead
        self.assertNotIn(p.OLD_REF, new)
        self.assertEqual(p.split_integral(p.drop_baked_zoom(new)), new)

    def test_a_legend_across_two_panels_is_refused(self):
        text = obj(quad((0, 2.95, 32.73)) + quad((0, 2.4, 32.1)), FACE + [4 + i for i in FACE],
                   [f"ATTR_light_level 0 1 {p.OLD_REF}", "TRIS\t0 12"])
        with self.assertRaises(ValueError): p.split_integral(text)

    def test_click_faces(self):
        text = obj(quad((0, 0, 0)), FACE, ["ATTR_draw_disable", "ATTR_manip_command\tbutton\ta380x/xp12/center_right/rto_toggle\tRTO",
                                           "TRIS\t0\t6", "ATTR_manip_none", "ATTR_draw_enable"])
        new = p.accus_click_face(p.rto_click_face(text))
        faces = [v for _ref, v in draws(new)]
        self.assertEqual(len(faces), 3)
        for v, normal, centre in ((faces[1], p.NORMAL, p.RTO_CENTRE), (faces[2], p.ACCU_NORMAL, p.ACCU_CENTRE)):
            for t in v[:, :3].reshape(-1, 3, 3):                     # clockwise seen from the crew
                self.assertLess(np.cross(t[1] - t[0], t[2] - t[0]) @ normal, 0)
            np.testing.assert_allclose(v[:, :3].mean(0), centre, atol=.004)
        self.assertLess(new.index("accus_reinflate"), new.index("ATTR_draw_enable"))
        self.assertIn("POINT_COUNTS\t12\t0\t0\t18", new)
        self.assertEqual(p.accus_click_face(p.rto_click_face(new)), new)

    def test_rmp_pointers(self):
        body = [l for n in (1, 2, 3) for k in range(12) for l in
                (f"\t# A380X FEEDBACK V1 rmp{n}_ch{k}_knob KNOB_RMP_{n}_CH{k}_SEQ1", "\tANIM_begin", "\t\tTRIS\t0 6", "\tANIM_end")]
        new = p.light_rmp_pointers(obj(quad((0, 0, 0)), FACE, body))
        self.assertIn(f"TEXTURE a.png\nTEXTURE_LIT {p.KNOB_LIT}", new)
        self.assertEqual(draws(new)[13][0], "a380x/xp12/rmp/2/lamp/ch1_rx")
        self.assertEqual(new.count("ATTR_light_level_reset"), 36)
        self.assertEqual(p.light_rmp_pointers(new), new)


if __name__ == "__main__":
    unittest.main()
