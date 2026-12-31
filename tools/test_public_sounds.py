# SPDX-License-Identifier: GPL-3.0-or-later
"""tools/public_sounds.py on a small made-up aircraft: what is private goes, our own set comes, and what is left over is named."""
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import public_sounds as public

SOUNDS = public.PLUGIN


def wav(*values: int) -> bytes:
    data = struct.pack(f"<{len(values)}h", *values)
    return b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, 22050, 44100, 2, 16) + b"data" + struct.pack("<I", len(data)) + data


class PublicSounds(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix="public sounds ")
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name) / "A380X-XP12"
        self.private = wav(9, 8, 7, 6)
        patch = mock.patch.dict(public.KNOWN, {public.fingerprint(self.private): "somebody's"})
        patch.start()
        self.addCleanup(patch.stop)
        self.put("A380X-XP12.acf", b"I\n")
        self.put(SOUNDS + "fbw/events.txt", b"A380X-FBW-SOUND 2\n")
        self.put(SOUNDS + "fbw/clips/a.wav", wav(1, 2, 3))
        self.put("fmod/Master Bank.bank", b"RIFF....FEV ")
        self.put("fmod/A380X-XP12.snd", b"A\n1000\nACF_SOUNDS\n")
        self.put(SOUNDS + "own/clips/of_an_older_set.wav", wav(5, 5))
        self.put(SOUNDS + "announcements/pa_diversion.wav", self.private)

    def put(self, name: str, data: bytes) -> Path:
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def test_converted_and_nothing_private_left(self):
        self.assertIn(SOUNDS + "own/events.txt is missing", public.problems(self.root))
        gone, new = public.convert(self.root)
        self.assertGreaterEqual(gone, 6)
        self.assertGreater(new, 100)
        self.assertEqual(public.problems(self.root), [])
        self.assertEqual(public.convert(self.root), (0, 0))   # a second run changes nothing
        for name in ("fmod", SOUNDS + "fbw", SOUNDS + "own/clips/of_an_older_set.wav"):
            self.assertFalse((self.root / name).exists(), name)
        source = public.SOURCE / "native/avionics/sounds/own"
        for path in source.rglob("*.wav"):
            self.assertEqual((self.root / SOUNDS / "own" / path.relative_to(source)).read_bytes(), path.read_bytes())
        origin = (self.root / public.ORIGIN).read_text(encoding="utf-8")
        self.assertIn(f"{SOUNDS}own, {len(list(source.rglob('*.wav')))} files\n    controls and systems, computed by tools/build_own_sounds.py", origin)
        self.assertEqual((self.root / public.SOUND_LIST).read_bytes(), b"A\n1000\nACF_SOUNDS\n")

    def test_our_set_is_demanded(self):
        public.convert(self.root)
        (self.root / SOUNDS / "own/events.txt").unlink()
        self.assertEqual(public.problems(self.root), [SOUNDS + "own/events.txt is missing"])

    def test_a_private_or_unknown_sound_is_named(self):
        public.convert(self.root)
        self.put("sounds/renamed.dat", self.private)
        self.put("objects/new.wav", wav(4, 4, 4))
        self.assertEqual(public.problems(self.root), ["objects/new.wav: not known here, so nobody has said that it may be published",
                                                      "sounds/renamed.dat: somebody's"])

    def test_without_the_voices(self):
        public.convert(self.root, voices=False)
        self.assertEqual(public.problems(self.root), [])
        cockpit = self.root / SOUNDS / "cockpit"
        self.assertEqual(sorted(path.name for path in cockpit.glob("*.wav") if not public.is_silent(path.read_bytes(), path.name)), sorted(public.OURS_IN_COCKPIT))

    def test_a_shared_file_keeps_its_content_elsewhere(self):
        there = self.put(SOUNDS + "elec_guard_open.pcm", b"\1\0\2\0")
        other = self.root.parent / "elsewhere.pcm"
        os.link(there, other)
        public.convert(self.root)
        self.assertEqual(other.read_bytes(), b"\1\0\2\0")
        self.assertNotEqual(there.read_bytes(), b"\1\0\2\0")

    def test_the_installed_aircraft_is_refused(self):
        (self.root.parent / "Resources/plugins").mkdir(parents=True)
        flown = self.root.parent / "Aircraft" / "A380X-XP12"
        flown.parent.mkdir()
        self.root.rename(flown)
        with mock.patch.object(sys, "argv", ["public_sounds.py", str(flown)]), self.assertRaises(SystemExit):
            public.main()
        self.assertTrue((flown / "fmod/Master Bank.bank").is_file())


if __name__ == "__main__":
    unittest.main()
