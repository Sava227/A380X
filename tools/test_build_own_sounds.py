# SPDX-License-Identifier: GPL-3.0-or-later
"""tools/build_own_sounds.py: the packaged set is what the tool makes, on every run; its text fits the player; the levels hold."""
import os
import re
import subprocess
import sys
import unittest
from pathlib import Path

import numpy as np

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import build_own_sounds as own

HEADER = (own.SOUNDS.parent / "a380x_fbw_sound.h").read_text(encoding="utf-8")


def xplane(name: str) -> set[str] | None:
    """The names in X-Plane's own list, when these sources lie inside an X-Plane folder."""
    for parent in TOOLS.parents:
        path = parent / "Resources/plugins" / name
        if path.is_file():
            return {line.split()[0].split("[")[0] for line in path.read_text(encoding="utf-8", errors="replace").splitlines() if line.startswith("sim/")}
    return None


class OwnSounds(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = own.files()
        cls.rows = [line.split() for line in cls.files["own/events.txt"].decode().splitlines()]

    def rows_of(self, *kinds):
        return [row for row in self.rows if row and row[0] in kinds]

    def test_the_packaged_files_are_these(self):
        # another process with other hash seeds: nothing may hang on the order of a set
        said = subprocess.run([sys.executable, "-B", str(TOOLS / "build_own_sounds.py"), "--check"], capture_output=True, text=True,
                              env={**os.environ, "PYTHONHASHSEED": "7"})
        self.assertEqual(said.returncode, 0, said.stdout + said.stderr)
        self.assertEqual(self.files, own.files())

    def test_a_changed_and_a_left_over_file_are_found(self):
        self.assertFalse(own.same(b"RIFF" + b"\0" * 60, b"RIFF" + b"\0" * 58 + b"\5\0", False))
        self.assertTrue(own.same(b"RIFF" + b"\0" * 60, b"RIFF" + b"\0" * 58 + b"\1\0", False))   # a last digit
        self.assertFalse(own.same(b"a", b"b", True))

    def test_no_clip_clips_and_no_loop_knocks(self):
        loops = {row[1] for row in self.rows_of("CLIP") if row[4] == "1"}
        self.assertGreater(len(loops), 8)
        for name, data in self.files.items():
            if name.endswith(".txt"):
                continue
            x = np.frombuffer(data[44:] if data[:4] == b"RIFF" else data, "<i2").astype(int)
            self.assertLess(np.abs(x).max(), 32767, name)
            self.assertGreater(np.abs(x).max(), 300, name)
            if name.removeprefix("own/") in loops:
                self.assertLessEqual(abs(x[0] - x[-1]), np.abs(np.diff(x)).max(), name)
            else:
                self.assertLess(max(abs(x[0]), abs(x[-1])), np.abs(x).max() / 20 + 2, name)

    def test_the_player_has_room_and_knows_every_word(self):
        room = dict(re.findall(r"(FS_MAX_[A-Z]+) = (\d+)", HEADER))
        points = sum(int(row[1 if row[0] == "ATT" else 3]) for row in self.rows_of("ATT", "CURVE"))
        for kind, limit in (("SRC", "SRC"), ("CLIP", "CLIP"), ("EVENT", "EVENT"), ("LAYER", "LAYER"), ("COND", "COND"), ("CTRL", "CTRL")):
            self.assertLessEqual(len(self.rows_of(kind)), int(room[f"FS_MAX_{limit}"]), kind)
        self.assertLessEqual(points, int(room["FS_MAX_CURVE"]) * 8)
        for row in self.rows_of("CTRL"):
            self.assertIn(row[1], ("press", "release", "change", "rise", "fall", "top", "bottom"))
            self.assertTrue(row[2] == "cmd" or row[2] == "dref", row)
        for row in self.rows[3:]:
            self.assertTrue(not row or f'"{row[0]}"' in HEADER or row[0] == "END", row)

    def test_every_control_has_its_sound(self):
        said = {(row[2], row[3]) for row in self.rows_of("CTRL")}
        listed = [line.split() for line in own.CONTROLS.read_text(encoding="utf-8").splitlines() if not line.startswith("#")]
        self.assertGreater(len(listed), 1000)
        for kind, fill, how, name, *_ in listed:
            self.assertIn((how, name), said, kind)
            self.assertIn(fill, ("fill", "-"))
        used = {row[1] for row in self.rows_of("LAYER")}
        self.assertEqual(used, {str(i) for i in range(len(self.rows_of("CLIP")))})

    def test_xplane_knows_the_names(self):
        values, commands = xplane("DataRefs.txt"), xplane("Commands.txt")
        if not values or not commands:
            self.skipTest("not inside an X-Plane folder")
        asked = {(row[2], row[3]) for row in self.rows_of("CTRL")} | {("dref", row[3]) for row in self.rows_of("SRC") if row[2] == "dref"}
        self.assertEqual([name for how, name in sorted(asked) if name.startswith("sim/") and name not in (commands if how == "cmd" else values)], [])


if __name__ == "__main__":
    unittest.main()
