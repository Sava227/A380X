#!/usr/bin/env python3
"""sign_switches: SEAT BELTS / NO MOBILE / STROBE on 0 / 1 / 2, EVAC in two positions, no overhead lever past its stop,
click areas on the levers. A380X_AIRCRAFT=<aircraft> also checks the installed objects."""
import contextlib
import io
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import light_switch_animations
import sign_switches as S

LIVE = Path(os.environ.get("A380X_AIRCRAFT", ""))
# every overhead toggle: its dataref and the values that can occur (a380x/... are clamped by the plugin)
CP = "a380x/xp12/cockpit/"
REACH = {S.SEAT: (0, 1, 2), S.MOBILE: (0, 1, 2), S.STROBE: (0, 1, 2), S.BEACON: (0, 1), S.NAV: (0, 1), S.LAND: (0, 1),
         S.NOSE: (0, 1, 2), CP + "logo_lt": (0, 1, 2), CP + "wing_lt": (0, 1), CP + "rwy_turn_off": (0, 1),
         CP + "storm_lt": (0, 1), CP + "stby_compass_lt": (0, 1, 2), CP + "emer_exit_lt": (0, 1, 2), S.EVAC: (0, 1),
         CP + "elt": (0, 1, 2)}


def block(ref, *keys):
    return "\n".join([f"\t\tANIM_rotate_begin\t1\t-0.00000003\t-0.00000015\t{ref}",
                      *(f"\t\tANIM_rotate_key\t{v}\t{a}" for v, a in keys), "\t\tANIM_rotate_end"])


LOGO = block(CP + "logo_lt", ("0", "0"), ("1", "22.46805"), ("2", "45.2971"))
EVAC = block(S.EVAC, ("0", "51.9872200087"), ("1", "25.958610992"), ("2", "-0.0000016639"))
PANEL = "\n".join(["I", "800", "OBJ", "", "POINT_COUNTS\t0\t0\t0\t0",
                   block(S.SEAT, ("0", "22.467996"), ("0.5", "0"), ("1", "-22.828982")),
                   block(S.MOBILE, ("0", "22.467996"), ("0.5", "0"), ("1", "-22.828982")),
                   block(S.STROBE_XP, ("0", "25.999971"), ("0.5", "0"), ("1", "-25.999971")),
                   block(S.BEACON, ("0", "23.451531"), ("1", "-25.631591")), EVAC, LOGO, ""])
# the manipulators as exported before 2026-12-23, and as the exporter writes them since (config/cockpit_controls.json)
OLD = {name: f"ATTR_manip_command\thand\t{row[0][0]}\tx" for name, row in S.CLICK.items()}
NEW = {**OLD, **{name: S.CLICK[name][1] for name in ("seat_belts", "no_mobile", "strobe")}}


def clicks(manipulators):
    return "\n".join(["ATTR_draw_disable", *(f"{line}\nTRIS\t{i * 3}\t3\nATTR_manip_none" for i, line in enumerate(manipulators.values())),
                      EVAC.replace("\t\t", ""), "ATTR_draw_enable", ""])


def tables(text):
    """dataref -> [(value, angle)] of its rotation key table"""
    out, lines = {}, text.split("\n")
    for i, line in enumerate(lines):
        f = line.split()
        if f[:1] == ["ANIM_rotate_begin"]:
            keys, j = [], i + 1
            while lines[j].split()[:1] == ["ANIM_rotate_key"]:
                keys.append(tuple(map(float, lines[j].split()[1:3])))
                j += 1
            out[f[-1]] = keys
    return out


def angle(keys, v):
    """X-Plane: linear between keys, extrapolated from the outer pair (OBJ8 spec)"""
    i = 0
    while i < len(keys) - 2 and v > keys[i + 1][0]:
        i += 1
    (a, p), (b, q) = keys[i], keys[i + 1]
    return round(p + (q - p) * (v - a) / (b - a), 6)


class SignSwitches(unittest.TestCase):
    def test_positions_and_stops(self):
        out, n = S.patch_levers(PANEL)
        self.assertEqual(n, 5)
        t = tables(out)
        for ref in (S.SEAT, S.MOBILE):
            self.assertEqual([angle(t[ref], v) for v in (-1, 0, 1, 2, 3, 9)],
                             [22.467996, 22.467996, 0, -22.828982, -22.828982, -22.828982])
        self.assertNotIn(S.STROBE_XP, t)
        self.assertEqual([angle(t[S.STROBE], v) for v in (-1, 0, 1, 2, 3)], [25.999971, 25.999971, 0, -25.999971, -25.999971])
        self.assertEqual([angle(t[S.BEACON], v) for v in (-1, 0, 1, 2)], [23.451531, 23.451531, -25.631591, -25.631591])
        self.assertEqual([angle(t[S.EVAC], v) for v in (0, 1, 2)], [51.98722, -0.000002, -0.000002])   # 2: an older plugin's top position
        self.assertIn(LOGO, out)
        self.assertEqual(S.patch_levers(out), (out, 0))

    def test_unexpected_input_stops_the_tool(self):
        for keys in ((("0", "22"), ("0.4", "0"), ("1", "-22")), (("0", "22"), ("1", "-22")), (("1", "0"),)):
            with self.assertRaises(ValueError):
                S.patch_levers(block(S.SEAT, *keys))
        with self.assertRaises(ValueError):
            S.patch_clicks(clicks(OLD).replace("sim/lights/nav_lights_toggle", "sim/none"))
        with self.assertRaises(ValueError):
            S.patch_clicks(clicks({**OLD, "again": OLD["nose"]}))

    def test_clicks(self):
        before = clicks(OLD)
        out, n = S.patch_clicks(before)
        self.assertEqual(n, len(S.CLICK) + 1)                                                # and EVAC's keys
        self.assertEqual(out.count("ANIM_begin"), out.count("ANIM_end"))
        self.assertEqual([l for l in out.split("\n") if l.startswith("TRIS")], [l for l in before.split("\n") if l.startswith("TRIS")])
        for ref in (S.SEAT, S.MOBILE):
            self.assertEqual(sum(l.startswith("ATTR_manip_axis_switch_up_down\tup_down\t0\t2\t1\t0\t" + ref + "\t") for l in out.split("\n")), 1)
        self.assertIn(S.LIGHTS + "strobe_up\t" + S.LIGHTS + "strobe_down\t", out)
        self.assertNotIn("_toggle\tx\nTRIS\t0", out)
        self.assertNotIn("sign_toggle", out)
        self.assertNotIn("strobe_lights_toggle", out)
        self.assertEqual(S.patch_clicks(out), (out, 0))
        self.assertEqual(S.patch_clicks(clicks(NEW))[0], out)                                # a new export ends the same
        self.assertEqual(light_switch_animations.patch(out), (out, 0))                       # run again after this one: LAND is right

    def test_both_files_or_none(self):
        """a file without its levers (cut off, another version) stops the tool before the other one is written"""
        whole = PANEL + block(S.NAV, ("0", "23.451531"), ("1", "-25.631591")) + "\n" + block(S.LAND, ("0", "25.7"), ("1", "-25.7")) + "\n"
        lever = block(S.NAV, ("0", "23.451531"), ("1", "-25.631591"))
        good = {S.PANEL: whole, S.CLICKS: clicks(OLD)}
        with tempfile.TemporaryDirectory() as folder:
            def run(files, *more):
                for name, text in files.items():
                    path = Path(folder, name)
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_text(text)
                with mock.patch.object(sys, "argv", ["sign_switches.py", "--aircraft", folder, *more]), contextlib.redirect_stdout(io.StringIO()):
                    S.main()
            def on_disk():
                return {str(p.relative_to(folder)): p.read_text() for p in Path(folder).rglob("*") if p.is_file()}
            for bad in ({S.PANEL: ""}, {S.PANEL: whole.replace(lever + "\n", "")}, {S.CLICKS: ""}, {S.CLICKS: clicks(OLD).replace(EVAC.replace("\t\t", ""), "")}):
                with self.assertRaises((SystemExit, ValueError)):
                    run({**good, **bad})
                self.assertEqual(on_disk(), {**good, **bad})
            run(good, "--dry-run")
            self.assertEqual(on_disk(), good)
            run(good)
            done = on_disk()
            self.assertEqual(done, {S.PANEL: S.patch_levers(whole)[0], S.CLICKS: S.patch_clicks(clicks(OLD))[0]})
            run(done)
            self.assertEqual(on_disk(), done)

    def test_click_turn_equals_lever_turn(self):
        """from the first to the last position the click area turns as far as the lever, the same way"""
        lever = tables(S.patch_levers(PANEL)[0])
        for name, (_words, _line, ref, _pivot, turns) in S.CLICK.items():
            if ref in lever:
                for v, a in turns:
                    self.assertAlmostEqual(a - turns[0][1], angle(lever[ref], 0) - angle(lever[ref], v), 5, f"{name} {v}")

    @unittest.skipUnless((LIVE / S.PANEL).is_file(), "set A380X_AIRCRAFT")
    def test_installed_levers_stay_off_the_panel(self):
        levers = tables((LIVE / S.PANEL).read_text(encoding="latin-1"))
        areas = tables((LIVE / S.CLICKS).read_text(encoding="latin-1"))
        self.assertFalse(set(REACH) - set(levers), "levers without their dataref")
        self.assertFalse(set(REACH) - set(areas), "click areas that do not move")
        for ref, values in REACH.items():
            for v in values:
                turn, area = (abs(angle(t[ref], v) - angle(t[ref], values[0])) for t in (levers, areas))
                self.assertLess(turn, 55, f"{ref} = {v}")            # degrees from the lowest position; the authored ends are 43 to 52
                self.assertAlmostEqual(turn, area, 3, f"{ref} = {v}: lever and click area")


if __name__ == "__main__":
    unittest.main()
