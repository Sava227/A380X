#!/usr/bin/env python3
"""fbw_switch_clicks: one click per lever and step, no second one from a command or from X-Plane's own sound engine, everything
else in the pack as it was. With A380X_AIRCRAFT=<aircraft> also what that aircraft's two sound lists make of every lever."""
import contextlib
import io
import os
import re
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import fbw_switch_clicks as F

HEAD = ["A380X-FBW-SOUND 2", "CLIP clips/a.wav 1 48000 0", "EVENT fcubutton control cockpit_controls", "LAYER 0 0 0 1 1 1 4 1",
        "CTRL press cmd a380x/xp12/fcu/ap1 0.01 2.1 -27.8", "END", "EVENT lswitch control cockpit_controls", "LAYER 0 -14 0 1 1 1 4 1",
        "ATT 2 0 0 9 4 -1 0", "CTRL press cmd a380x/xp12/center_right/antiskid_toggle 0.2345 1.8375 -28.0335"]
OLD = [f"CTRL {edge} cmd {name} 0.036 2.474 -27.6518" for name in ("sim/lights/nav_lights_toggle", "sim/lights/strobe_lights_toggle",
                                                                   "sim/systems/seatbelt_sign_toggle") for edge in ("press", "release")]
TAIL = ["CTRL press cmd a380x/xp12/ovhd/ann_lt_up 0.0941 2.4939 -27.6071", "CTRL press cmd sim/lights/landing_lights_on -0.0707 2.4697 -27.635", "END",
        "EVENT pb1on control cockpit_controls", "LAYER 0 -15 0 1 1 1 3 1", "CTRL press cmd a380x/xp12/adirs/ir1_toggle -0.3 2.1 -27.8", "END", ""]
PACK = "\n".join(HEAD + OLD + TAIL)
FILL = "".join(f"BEGIN_SOUND_ATTACHMENT\n\tEVENT_NAME /a330/x\n\tVEH_XYZ 0 2 -27\n\tEVENT_POLYPHONIC\n\t{line}\nEND_SOUND_ATTACHMENT\n" for line in (
    "EVENT_CMND_DOWN a380x/xp12/cockpit/logo_lt_down", "EVENT_CMND_DOWN a380x/xp12/cockpit/logo_lt_up",
    "EVENT_CMND_DOWN a380x/xp12/elec/lights/nose_down", "EVENT_CMND_DOWN a380x/xp12/elec/lights/nose_up",
    "EVENT_CMND_HOLD_CUE a380x/xp12/cockpit/cargo_smoke_test", "EVENT_START_COND sim/cockpit2/switches/beacon_on > 0"))


class SwitchClicks(unittest.TestCase):
    def test_every_lever_once(self):
        out, controls = F.patch(PACK)
        lines = out.split("\n")
        self.assertEqual(F.patch(out), (out, controls))
        self.assertEqual(controls, 4 + len(F.LEVERS))
        self.assertEqual(len(F.LEVERS), 15)
        for lever, where in F.LEVERS.items():
            self.assertEqual([l for l in lines if lever in l.split()], [f"CTRL change dref {lever} -1 {where}"])
        self.assertFalse(F.COMMANDS & {w for l in lines for w in l.split()})          # no second click from a command
        self.assertEqual([l for l in lines if not l.startswith("CTRL change")], HEAD + TAIL[:1] + TAIL[2:])
        event = lines[lines.index("EVENT lswitch control cockpit_controls"):]
        self.assertEqual(sum(l.startswith("CTRL change") for l in event[:event.index("END")]), len(F.LEVERS))

    def test_pack_without_lever_lines_and_rebuilt_pack(self):
        """tools/fbw_sound_pack.py binds what config/cockpit_controls.json says: up commands, or the dataref"""
        bare = F.patch("\n".join(HEAD + TAIL[:1] + TAIL[2:]))[0]
        self.assertEqual(sorted(bare.split("\n")), sorted(F.patch(PACK)[0].split("\n")))
        rebuilt = [f"CTRL press cmd {F.LIGHTS}strobe_up -0.13 2.49 -27.61", f"CTRL press cmd {F.COCKPIT}logo_lt_up -0.03 2.49 -27.61",
                   f"CTRL change dref {F.SW}fasten_seat_belts -1 0.036 2.474 -27.65"]
        self.assertEqual(F.patch("\n".join(HEAD + rebuilt + TAIL)), F.patch(PACK))

    def test_other_packs_are_refused(self):
        for text in ("", "\n".join(HEAD[:6]), PACK.replace("END", "FIN"), PACK + PACK):
            with self.assertRaises(ValueError):
                F.patch(text)

    def test_lever_with_a_click_in_xplanes_engine_gets_no_second_one(self):
        """fmod/A380X-XP12.snd (docs/A330_SOUND_FILL.md) clicks on the lever's commands"""
        self.assertEqual(F.filled(FILL), {F.COCKPIT + "logo_lt", F.LIGHTS + "nose_switch"})
        out, controls = F.patch(PACK, F.filled(FILL))
        self.assertEqual(controls, 4 + 13)
        self.assertNotIn("logo_lt", out)
        self.assertNotIn("nose_", out)
        for lever in F.LEVERS.keys() - F.filled(FILL):
            self.assertEqual(out.count(f"CTRL change dref {lever} -1 "), 1)
        self.assertEqual(F.patch(out, F.filled(FILL)), (out, controls))
        self.assertEqual(F.patch(F.patch(PACK)[0], F.filled(FILL)), (out, controls))     # the list came later
        self.assertEqual(F.patch(out), F.patch(PACK))                                      # and went again

    def run_tool(self, aircraft: Path, *more: str) -> str:
        said = io.StringIO()
        with mock.patch.object(sys, "argv", ["fbw_switch_clicks.py", "--aircraft", str(aircraft), *more]), contextlib.redirect_stdout(said):
            F.main()
        return said.getvalue()

    def test_command_line(self):
        with tempfile.TemporaryDirectory() as folder:
            aircraft = Path(folder)
            self.assertIn("nothing to do", self.run_tool(aircraft))
            pack, snd, bank = aircraft / F.PACK, aircraft / F.FILL, aircraft / "fmod/Master Bank.bank"
            pack.parent.mkdir(parents=True)
            snd.parent.mkdir()
            pack.write_text(PACK)
            snd.write_text(FILL)
            self.run_tool(aircraft, "--dry-run")
            self.assertEqual(pack.read_text(), PACK)
            self.run_tool(aircraft)                                                        # a list without its bank plays nothing
            self.assertEqual(pack.read_text(), F.patch(PACK)[0])
            bank.write_bytes(b"RIFF")
            self.assertIn("logo_lt", self.run_tool(aircraft))
            self.assertEqual(pack.read_text(), F.patch(PACK, F.filled(FILL))[0])
            self.assertIn("nothing to change", self.run_tool(aircraft))
            snd.unlink()
            self.assertIn("15 levers", self.run_tool(aircraft))
            full = PACK.replace("END", "\n".join([f"CTRL press cmd x/{i} 0 0 0" for i in range(F.LIMIT)] + ["END"]), 1)
            pack.write_text(full)
            with self.assertRaises(SystemExit):
                self.run_tool(aircraft)
            self.assertEqual(pack.read_text(), full)
            self.assertEqual([p.name for p in pack.parent.iterdir()], [pack.name])

    @unittest.skipUnless(os.environ.get("A380X_AIRCRAFT"), "A380X_AIRCRAFT not set")
    def test_aircraft(self):
        aircraft = Path(os.environ["A380X_AIRCRAFT"])
        if not (aircraft / F.PACK).is_file():
            self.skipTest("no FlyByWire sound pack")
        names = {w for line in (aircraft / F.PACK).read_text().split("\n") if line.startswith("CTRL ") for w in line.split()[3:4]}
        snd = aircraft / F.FILL
        fill = set(re.findall(r"EVENT_CMND_\w+\s+(\S+)", snd.read_text(errors="replace"))) if snd.is_file() else set()
        for lever in F.LEVERS:
            self.assertEqual((lever in names) + bool(F.own_commands(lever) & fill), 1, lever)


if __name__ == "__main__":
    unittest.main()
