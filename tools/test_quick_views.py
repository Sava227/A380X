# SPDX-License-Identifier: GPL-3.0-or-later
"""python3 -m unittest test_quick_views          (in tools)"""
import contextlib
import io
import math
import re
import tempfile
import unittest
from pathlib import Path

import avionics_panel_layout as panel
import quick_views as q

PREFS = "I\n10 Version\n_hobs_time 12.500000\n_livery_req 3\n_track_up_0 0\n"
CAMERA = ("Category Name,Camera Name,View ID,X,Y,Z,heading,pitch,TrackIR Enabled\n"
          "Cockpit,Pilot View,1,-0.530352,2.346960,-27.129639,-1.865973,-3.864802,FALSE\n")

# What each view has to show, in metres in the cockpit objects: x to the left, y up, z forward. The aircraft's centre of
# gravity, from which X-Plane measures its views, is there at (0, 0.85344, 4.8768). Displays: avionics_panel_layout.py.
# The other places were measured in the objects of the panels.
CENTRE = (0.0, 0.85344, 4.8768)


def face(x0, x1, y0, z0, y1, z1):
    return [(x, y, z) for x in (x0, x1) for y, z in ((y0, z0), (y1, z1))]


def slope(front, rear):
    """A part of the overhead panel: metres from its front edge"""
    return face(-.366, .366, 3.325 + .4183 * front, 32.55 - .9083 * front, 3.325 + .4183 * rear, 32.55 - .9083 * rear)


PFD, ND, MFD = ([face(*s) for s in surfaces] for surfaces in (panel.PFD_SCREEN_SURFACES, panel.ND_SCREEN_SURFACES, panel.MFD_SCREEN_SURFACES))
EWD, SD, ISIS, ISIS2 = (face(*s) for s in (panel.EWD_SCREEN_SURFACE, panel.SD_SCREEN_SURFACE, panel.ISIS_SCREEN_SURFACE, panel.ISIS2_SCREEN_SURFACE))
KEYS = [face(s * .077, s * .250, 2.407, 32.425, 2.448, 32.636) for s in (1, -1)]       # keyboard with trackball
FCU = face(-.246, .246, 2.937, 32.733, 3.016, 32.762)                                  # with the two EFIS panels
RADIO = face(-.256, .256, 2.384, 32.115, 2.410, 32.431)                                # with ENG MASTER, speed brakes and flaps
PEDESTAL = face(-.256, .256, 2.395, 31.995, 2.448, 32.640)                             # from the keyboards to the parking brake
GEAR = face(-.260, -.110, 2.590, 32.880, 2.800, 32.960)                                # gear lever, clock, auto brake
SHOWS = {0: PFD[0] + ND[0], 1: PFD[0] + ND[0], 2: PEDESTAL, 3: MFD[0] + KEYS[0], 4: panel.EFB_SCREEN_SURFACES[0], 5: FCU, 6: PFD[1] + ND[1],
         7: sum(PFD + ND + MFD, EWD + SD + ISIS + ISIS2 + FCU), 8: slope(.015, .485), 9: slope(.485, .96), 10: sum(PFD + ND + MFD, EWD + SD),
         11: PFD[1] + ND[1], 12: RADIO, 13: MFD[1] + KEYS[1], 14: panel.EFB_SCREEN_SURFACES[1], 15: ISIS + ISIS2 + EWD + GEAR}
FLYING = (0, 6, 10)                         # the windows are in the middle of these, the displays below


def seen(view, points, field=60.0):
    """left, right, lower, upper edge of what surrounds the points in a 16:9 picture: -1 and 1 are the edges of the picture"""
    _, _, x, y, z, psi, the = view
    psi, the = math.radians(psi), math.radians(the)
    eye = (CENTRE[0] - x, CENTRE[1] + y, CENTRE[2] - z)
    across, up = [], []
    for point in points:
        dx, dy, dz = (a - b for a, b in zip(point, eye))
        right, forward = -dx * math.cos(psi) - dz * math.sin(psi), -dx * math.sin(psi) + dz * math.cos(psi)
        depth = forward * math.cos(the) + dy * math.sin(the)
        assert depth > .1, "behind the eye"
        half = depth * math.tan(math.radians(field / 2))
        across.append(right / half)
        up.append((dy * math.cos(the) - forward * math.sin(the)) / half * 16 / 9)
    return min(across), max(across), min(up), max(up)


class QuickViews(unittest.TestCase):
    def test_what_they_show(self):
        for view in q.VIEWS:
            left, right, low, high = seen(view, SHOWS[view[0]])
            with self.subTest(view[1], left=left, right=right, low=low, high=high):
                self.assertTrue(-1 <= left and right <= 1 and -1.04 <= low and high <= 1, "all of it in the picture, also with 60 degrees")
                self.assertGreater(max(right - left, high - low), .5 if view[0] in FLYING else .75, "large enough to read")
                self.assertLess(abs(left + right) / 2, .15 if view[0] else .2, "in the middle")
                if view[0] not in FLYING:
                    self.assertLess(abs(low + high) / 2, .15, "in the middle")
        for n in (0, 6):                                                        # the horizon in level flight: in the window, not above it
            self.assertLess(math.tan(math.radians(-q.VIEWS[n][6])) / math.tan(math.radians(30)) * 16 / 9, 1)

    def test_both_seats(self):
        for left, right in ((0, 6), (1, 11), (3, 13), (4, 14)):
            a, b = q.VIEWS[left], q.VIEWS[right]
            self.assertEqual((a[1].replace("Captain", "First officer"), -a[2], a[3], a[4], -a[5], a[6]), b[1:])

    def test_form(self):
        self.assertEqual([view[0] for view in q.VIEWS], list(range(16)))
        for view in q.VIEWS:
            self.assertNotIn(",", view[1])
            self.assertEqual(len(q.block(view).splitlines()), 12)
            for line in q.block(view).splitlines():
                self.assertRegex(line, rf"^_iql_[a-z_]+_{view[0]} (v_3dc|-?\d+\.\d{{6}})$")

    def test_prefs(self):
        new = q.add_to_prefs(PREFS)
        self.assertTrue(new.startswith("I\n10 Version\n_hobs_time 12.500000\n_iql_view_type_0 v_3dc\n_iql_pe_x_0 -0.530352\n"))
        self.assertTrue(new.endswith("_iql_pscroll_y_pix_15 0.000000\n_livery_req 3\n_track_up_0 0\n"))
        self.assertEqual(new.replace("".join(map(q.block, q.VIEWS)), ""), PREFS)        # nothing else changes
        self.assertEqual(q.add_to_prefs(new), new)                                     # once only
        self.assertEqual(q.add_to_prefs(PREFS.replace("\n", "\r\n")), new.replace("\n", "\r\n"))
        self.assertEqual(q.add_to_prefs("I\n10 Version\n_hobs_time 1.0"), "I\n10 Version\n_hobs_time 1.0\n" + "".join(map(q.block, q.VIEWS)))
        for text in ("", "I\n", "I\n10 Version", "something else\nentirely\n"):
            self.assertEqual(q.add_to_prefs(text), text)

    def test_views_of_the_pilot_stay(self):
        mine = "".join(q.block((n, "", 1.0, 2.0, 3.0, 4.0, 5.0)) for n in (4, 11, 17))
        own = PREFS.replace("_livery_req", mine + "_livery_req")
        new = q.add_to_prefs(own)
        self.assertIn(mine + "_livery_req 3\n", new)
        self.assertEqual(sorted(int(n) for n in re.findall(r"_iql_view_type_(\d+) ", new)), list(range(16)) + [17])
        self.assertEqual(new.replace("".join(q.block(v) for v in q.VIEWS if v[0] not in (4, 11)), ""), own)
        full = q.add_to_prefs(PREFS).replace(" 2.", " 3.")                              # all sixteen numbers are his own
        self.assertEqual(q.add_to_prefs(full), full)

    def test_camera(self):
        new = q.add_to_camera(CAMERA).splitlines()
        self.assertEqual(new[0], CAMERA.splitlines()[0])
        self.assertEqual(new[5], "Cockpit,Captain flyPad,5,-0.740000,2.130000,-27.380000,-52.000000,-29.000000,FALSE")
        self.assertEqual(len(new), 1 + len(q.VIEWS))
        self.assertEqual({row.count(",") for row in new}, {8})
        for mine in ("\n".join(new) + "\n", CAMERA + "Cockpit,Mine,2,0,2,-27,0,0,FALSE\n", CAMERA.replace("Pilot View", "Mine"), ""):
            self.assertEqual(q.add_to_camera(mine), mine)

    def test_header(self):
        views = re.search(r"\{\n(.*)\};\n$", q.header(), re.S)[1].split(",\n")
        self.assertEqual([re.sub(r'^    "(.*)\\n"$', r"\1", v, flags=re.M) + "\n" for v in views], [q.block(v) for v in q.VIEWS])
        installer = Path(__file__).resolve().parents[1] / "installer/core/a3i_views.h"
        self.assertEqual(installer.read_text(), q.header(), "run: quick_views.py --header installer/core/a3i_views.h")

    def test_files(self):
        def run(*args):
            with contextlib.redirect_stdout(io.StringIO()) as out:
                return q.main([str(a) for a in args]), out.getvalue()
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                q.main([d])                                                     # not the aircraft
            for name in ("A380X-XP12", "A380X-XP12_NoCabin"):
                (folder / f"{name}.acf").write_text("")
            (folder / "A380X-XP12_prefs.txt").write_text(PREFS)
            (folder / "X-Camera_A380X-XP12.csv").write_text(CAMERA)
            before = sorted(p.name for p in folder.iterdir())
            self.assertEqual(run(d, "--check")[0], 1)
            self.assertEqual(sorted(p.name for p in folder.iterdir()), before)
            self.assertEqual(run(d)[0], 0)
            self.assertEqual((folder / "A380X-XP12_prefs.txt").read_text(), q.add_to_prefs(PREFS))
            self.assertEqual((folder / "A380X-XP12_NoCabin_prefs.txt").read_text(), "I\n10 Version\n" + "".join(map(q.block, q.VIEWS)))
            self.assertEqual((folder / "X-Camera_A380X-XP12.csv").read_text(), q.add_to_camera(CAMERA))
            self.assertEqual(sorted(p.name for p in folder.iterdir()), sorted(before + ["A380X-XP12_NoCabin_prefs.txt"]))
            self.assertEqual(run(d, "--check"), (0, "A380X-XP12_prefs.txt: nothing to add\nX-Camera_A380X-XP12.csv: nothing to add\n"
                                                    "A380X-XP12_NoCabin_prefs.txt: nothing to add\n"))


if __name__ == "__main__":
    unittest.main()
