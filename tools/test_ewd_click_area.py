# SPDX-License-Identifier: GPL-3.0-or-later
"""A click on the E/WD in the cockpit: the tool for an existing object writes what the generator writes into a new one."""
import contextlib
import io
from pathlib import Path
import tempfile
import unittest

import test_cockpit_controls as cockpit
from avionics_provider import AVIONICS_COMMANDS
from build_cockpit_controls import EWD_MANIPULATOR, Control, build_obj
from ewd_click_area import CONTROLS, face, main, patch


class EwdClickArea(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as folder:
            source = cockpit.CockpitControlTests('make_gltf').make_gltf(Path(folder))
            cls.new, _ = build_obj(source, [Control('PUSH_TEST', 'sim/test/button', 'TEST')], {'sim/test/button'}, fcu_overlay=True)
        lines = cls.new.split('\n')
        at = face(lines)
        cls.draw = lines[at]
        cls.old = '\n'.join(lines[:at - 1] + [lines[at]] + lines[at + 2:])        # as in the aircraft before

    def test_generator_and_tool_agree(self):
        self.assertEqual(self.new.count(EWD_MANIPULATOR), 1)
        self.assertIn(f'{EWD_MANIPULATOR}\n{self.draw}\nATTR_manip_none\n', self.new)
        self.assertNotIn('/ewd/', self.old)
        self.assertEqual(patch(self.old), self.new)
        self.assertEqual(patch(self.new), self.new)

    def test_line_ends_stay(self):
        self.assertEqual(patch(self.old.replace('\n', '\r\n')), self.new.replace('\n', '\r\n'))
        self.assertEqual(patch(self.new.replace('\n', '\r\n')), self.new.replace('\n', '\r\n'))

    def test_the_plugin_has_the_command_and_the_text_is_for_keys_too(self):
        word = EWD_MANIPULATOR.split('\t')
        self.assertEqual(word[:2], ['ATTR_manip_command', 'hand'])
        self.assertIn(word[2], AVIONICS_COMMANDS)
        plugin = (Path(__file__).resolve().parents[1] / 'native/avionics/a380x_ewd_window.inc').read_text(encoding='utf-8')
        self.assertIn(f'XPLMCreateCommand("{word[2]}", "{word[3]}")', plugin)

    def test_no_face_or_two_are_refused(self):
        for text in (self.old.replace(self.draw, ''), self.old.replace(self.draw, self.draw + '\n' + self.draw)):
            with self.assertRaises(ValueError):
                patch(text)

    def run_tool(self, *options):
        with contextlib.redirect_stdout(io.StringIO()) as said:
            code = main([str(option) for option in options])
        return code, said.getvalue()

    def test_aircraft_folder(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / CONTROLS
            path.parent.mkdir(parents=True)
            path.write_text(self.old, encoding='latin-1', newline='')
            self.assertEqual(self.run_tool(folder, '--check')[0], 1)
            self.assertEqual(path.read_text(encoding='latin-1'), self.old)
            self.assertEqual(self.run_tool(folder)[0], 0)
            self.assertEqual(path.read_text(encoding='latin-1'), self.new)
            self.assertIn('already', self.run_tool(folder)[1])
            self.assertEqual(self.run_tool(folder, '--check')[0], 0)
            self.assertEqual([p.name for p in path.parent.iterdir()], [path.name])


if __name__ == '__main__':
    unittest.main()
