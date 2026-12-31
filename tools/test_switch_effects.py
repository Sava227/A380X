#!/usr/bin/env python3
"""switch_effects: red light in the five FIRE caps, printed names on the knobs, nothing else touched, a second run idle.
A380X_AIRCRAFT=<aircraft> also tries it on copies of the installed files."""
import contextlib
import io
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import numpy as np
from PIL import Image

import cockpit_feedback_contract
import switch_effects as S

LIVE = Path(os.environ.get("A380X_AIRCRAFT", ""))
PICTURE = "../../../textures/interior/cockpit-panels/image-176.png"


def cap(unit, first):
    return f"\t\t# A380X FEEDBACK V1 fire_{unit}_pb PUSH_OVHD_FIRE\n\t\tANIM_begin\n\t\tANIM_trans_begin\ta380x/xp12/fire/{unit}_pb\n" \
           f"\t\tANIM_trans_key\t0\t0\t0\t0\n\t\tANIM_trans_end\n\t\tTRIS\t{first}\t6\n\t\tANIM_end\n"


def caps_object():
    vt, idx = [], []
    for k in range(5):                                      # one quad per cap, 1/8 of the picture wide, side by side
        n, u, v = len(vt), k / 8, 0.5
        vt += [f"VT\t0\t0\t0\t0\t1\t0\t{a}\t{b}" for a, b in ((u, v), (u + .1, v), (u + .1, v + .1), (u, v + .1))]
        idx += [n, n + 1, n + 2, n, n + 2, n + 3]
    return "\n".join(["I", "800", "OBJ", "", f"TEXTURE {PICTURE}", f"POINT_COUNTS\t{len(vt)}\t0\t0\t{len(idx)}", *vt,
                      *(f"IDX\t{i}" for i in idx), ""]) + "".join(cap(u, 6 * k) for k, u in enumerate(S.UNITS))


def controls_object(names):
    return "\n".join(["I", "800", "OBJ", "VT\t1\t2\t3\t0\t1\t0\t0\t0", *(f"ATTR_manip_command_knob\trotate_small\tup\tdown\t{n}" for n in names),
                      "# MAN V/S CTL", "ATTR_manip_command\tbutton\tx\tPACK 1 - toggle", ""])


def picture():
    a = np.zeros((1024, 1024, 3), np.uint8)
    a[...] = (90, 88, 86)                                   # grey neighbours
    a[400:520, :520] = (52, 0, 0)                           # clear plastic, all five caps
    a[440:460, :520] = (3, 1, 1)                            # letters
    return Image.fromarray(a)


class SwitchEffects(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        for relative, text in ((S.CAPS, caps_object()), (S.CONTROLS, controls_object(S.NAMES))):
            (self.tmp / relative).parent.mkdir(parents=True, exist_ok=True)
            (self.tmp / relative).write_text(text, encoding="latin-1")
        self.lit = self.tmp / "textures/interior/cockpit-panels" / S.LIT_NAME
        self.lit.parent.mkdir(parents=True)
        picture().save(self.lit.with_name("image-176.png"))

    def run_tool(self, *extra):
        said = io.StringIO()
        with mock.patch.object(sys, "argv", ["switch_effects.py", "--aircraft", str(self.tmp), *extra]), contextlib.redirect_stdout(said):
            S.main()
        return said.getvalue()

    def files(self):
        return {p.relative_to(self.tmp): p.read_bytes() for p in sorted(self.tmp.rglob("*")) if p.is_file()}

    def test_each_cap_follows_its_own_lamp(self):
        self.run_tool()
        lines = (self.tmp / S.CAPS).read_text().split("\n")
        self.assertEqual(lines[4:6], [f"TEXTURE {PICTURE}", f"TEXTURE_LIT {PICTURE.replace('image-176.png', S.LIT_NAME)}"])
        for k, unit in enumerate(S.UNITS):
            i = lines.index(f"\t\tTRIS\t{6 * k}\t6")
            self.assertEqual((lines[i - 1], lines[i + 1], lines[i + 2]),
                             (f"\t\tATTR_light_level\t0\t1\ta380x/xp12/fire/lamp/{unit}", "\t\tATTR_light_level_reset", "\t\tANIM_end"))
        self.assertEqual(S.payload("\n".join(lines)), S.payload(caps_object()))

    def test_only_the_clear_plastic_of_the_caps_glows(self):
        self.run_tool()
        a = np.asarray(Image.open(self.lit).convert("RGB")).astype(int)
        self.assertEqual(a.shape, (1024, 1024, 3))
        inside = a[420:500, 10:90]                                          # the first cap: rows 409..512, columns 0..102
        self.assertLess(inside[25:35].max(), 6, "letters stay dark")        # rows 445..455
        self.assertEqual(inside[:15].reshape(-1, 3).min(0).tolist(), list(S.RED))
        self.assertEqual(a[420:500, 110:120].max(), 0, "red paint between the caps is no light")
        self.assertEqual(a[530:].max(), 0)
        self.assertEqual(a[:395].max(), 0)

    def test_knob_names(self):
        self.run_tool()
        text = (self.tmp / S.CONTROLS).read_text()
        self.assertEqual([l.split("\t")[-1] for l in text.split("\n") if l.startswith("ATTR_manip_command_knob")], list(S.NAMES.values()))
        self.assertIn("\n# MAN V/S CTL\n", text)                            # only tooltips
        self.assertIn("\tPACK 1 - toggle\n", text)

    def test_the_names_are_those_of_an_export(self):
        labels = {c.label for c in cockpit_feedback_contract.CONTROLS}
        self.assertLessEqual(set(S.NAMES.values()), labels)
        self.assertFalse(set(S.NAMES) & labels)

    def test_a_second_run_and_a_dry_run_change_nothing(self):
        before = self.files()
        self.assertEqual(self.run_tool("--dry-run").count("changed"), 2)
        self.assertEqual(self.files(), before)
        self.run_tool()
        after = self.files()
        self.assertNotEqual(after, before)
        self.assertNotIn("changed", self.run_tool())
        self.assertEqual(self.files(), after)

    def test_a_different_object_is_left_alone(self):
        good = {r: (self.tmp / r).read_text() for r in (S.CAPS, S.CONTROLS)}
        for relative, text in ((S.CAPS, good[S.CAPS].replace("fire_eng3_pb", "fire_eng5_pb")),
                               (S.CAPS, good[S.CAPS].replace("\t\tTRIS\t6\t", "\t\tATTR_light_level\t0\t1\tother\n\t\tTRIS\t6\t")),
                               (S.CAPS, good[S.CAPS].replace("POINT_COUNTS", "TEXTURE_LIT other.png\nPOINT_COUNTS")),
                               (S.CONTROLS, good[S.CONTROLS].replace("MAN V/S CTL\nATTR", "something else\nATTR"))):
            for r, t in good.items():
                (self.tmp / r).write_text(text if r == relative else t)
            before = self.files()
            with self.assertRaises(SystemExit) as end:
                self.run_tool()
            self.assertIn("nothing written", str(end.exception))
            self.assertEqual(self.files(), before)

    @unittest.skipUnless((LIVE / S.CAPS).is_file(), "A380X_AIRCRAFT=<aircraft>")
    def test_the_aircraft(self):
        for relative in (S.CAPS, S.CONTROLS):
            shutil.copyfile(LIVE / relative, self.tmp / relative)
        shutil.copyfile(LIVE / self.lit.with_name("image-176.png").relative_to(self.tmp), self.lit.with_name("image-176.png"))
        self.run_tool()
        self.assertNotIn("changed", self.run_tool())
        a = np.asarray(Image.open(self.lit).convert("RGB")).astype(int)
        self.assertGreater((a[..., 0] > 200).mean(), 0.01)                  # five bright faces
        self.assertLess((a[..., 0] > 0).mean(), 0.06)                       # and nothing else
        self.assertLess(self.lit.stat().st_size, 100_000)


if __name__ == "__main__":
    unittest.main()
