#!/usr/bin/env python3
"""fbw_sound_switches: every value it names is one the plugin gives, the rest of the pack stays as it was. With
A380X_AIRCRAFT=<aircraft> also that aircraft's own list."""
import os
import re
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import fbw_sound_switches as F

NATIVE = Path(__file__).resolve().parent.parent / "native/avionics"
OLD = [f"SRC {name} dref {F.NOTHING} {104 + n} {2 if name.startswith('SEAT') else 1}" for n, name in enumerate(F.SOURCES)]
PACK = "\n".join(["A380X-FBW-SOUND 2", "SRC TAS dref sim/flightmodel/position/true_airspeed -1 1.94384",
                  f"SRC WIPER_CPT dref {F.NOTHING} 102 2", *OLD, "SRC SEAT_FA_D deriv SEAT_FA 0.1", "CLIP clips/a.wav 1 48000 0",
                  "EVENT mechhorn while systems", "COND CALL_MECH ge 0.5", "END", ""])


class SoundSwitches(unittest.TestCase):
    def test_every_dead_source_once_and_nothing_else(self):
        out, heard = F.patch(PACK)
        self.assertEqual(heard, list(F.SOURCES))
        self.assertEqual(F.patch(out), (out, []))
        kept = [line for line in PACK.split("\n") if line not in OLD]
        self.assertEqual([line for line in out.split("\n") if line in kept], kept)
        self.assertNotIn(F.NOTHING + " 104", out)
        self.assertIn(f"SRC WIPER_CPT dref {F.NOTHING} 102 2", out)                       # tools/build_cockpit_glass.py's
        self.assertEqual(F.patch(PACK.replace("\n", "\r\n"))[0], out.replace("\n", "\r\n"))

    def test_helpers_come_first(self):
        seen = set()
        for line in F.patch(PACK)[0].split("\n"):
            words = line.split()
            if words[:1] != ["SRC"]:
                continue
            if words[2] in ("sum", "max"):
                self.assertLessEqual(set(words[4:] if words[2] == "sum" else words[3:]), seen)
                self.assertLessEqual(len(words), 10)                                      # FS_MAX_IN is 6
            seen.add(words[1])

    def test_the_plugin_has_every_value(self):
        plugin = "\n".join(p.read_text(encoding="utf-8", errors="replace") for p in (*NATIVE.glob("a380x_*.inc"), *NATIVE.glob("a380x_*.h")))
        for lines in F.SOURCES.values():
            for _name, what in lines:
                words = what.split()
                if words[0] != "dref":
                    continue
                known = words[1] in plugin or words[1].startswith(F.SURV) and f'SURVR("{words[1].removeprefix(F.SURV)}"' in plugin \
                    or words[1].startswith("a380x/xp12/ovhd/pb/") and f'{{"{words[1].rsplit("/", 1)[1]}",' in plugin
                self.assertTrue(known, words[1])

    def test_too_many_or_twice(self):
        with self.assertRaises(ValueError):
            F.patch(PACK + "\n".join(f"SRC X{n} setting interior_volume 0" for n in range(F.LIMIT)))
        with self.assertRaises(ValueError):
            F.patch(PACK.replace("SRC TAS ", "SRC CALL_PURS "))
        limit = re.search(r"FS_MAX_SRC = (\d+)", (NATIVE / "a380x_fbw_sound.h").read_text())
        self.assertEqual(F.LIMIT, int(limit[1]))

    def test_files(self):
        with tempfile.TemporaryDirectory() as folder, mock.patch("builtins.print") as said:
            with mock.patch.object(sys, "argv", ["x", "--aircraft", folder]):
                F.main()                                                                  # no pack: no error
            path = Path(folder) / F.PACK
            path.parent.mkdir(parents=True)
            path.write_text(PACK)
            for extra, result in ((["--dry-run"], PACK), ([], F.patch(PACK)[0]), ([], F.patch(PACK)[0])):
                with mock.patch.object(sys, "argv", ["x", "--aircraft", folder, *extra]):
                    F.main()
                self.assertEqual(path.read_text(), result)
            self.assertEqual([p.name for p in path.parent.iterdir()], ["events.txt"])
            self.assertIn("nothing to change", said.call_args[0][0])

    @unittest.skipUnless(os.environ.get("A380X_AIRCRAFT"), "A380X_AIRCRAFT")
    def test_the_aircraft(self):
        path = Path(os.environ["A380X_AIRCRAFT"]) / F.PACK
        if not path.is_file():
            self.skipTest("no pack")
        out, _heard = F.patch(path.read_text())
        used = {line.split()[1] for line in out.split("\n") if line.startswith("COND ")}
        for name in used:
            if f"SRC {name} dref {F.NOTHING}" in out:
                self.assertIn(name, ("WIN_CPT", "WIN_FO", "WIPER_CPT", "WIPER_FO"))        # the glass tool's


if __name__ == "__main__":
    unittest.main()
