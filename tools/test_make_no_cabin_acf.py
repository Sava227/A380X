#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""make_no_cabin_acf.py: the same aircraft without its cabin, and every file that is looked for by the aircraft file's name."""
import contextlib
import io
import re
import tempfile
import unittest
import unittest.mock
from pathlib import Path

import hide_objects as hide
import make_no_cabin_acf as second
from test_hide_objects import aircraft_file

ROOT = Path(__file__).resolve().parents[1]


class SecondFile(unittest.TestCase):
    def test_only_the_cabin_and_the_name_differ(self):
        for end in ('\n', '\r\n'):
            main = hide.apply(aircraft_file(end))
            text = second.convert(main)
            old, new = hide.in_order(hide.read(main)), hide.in_order(hide.read(text))
            cabin = [o for o in old if hide.is_cabin(o[hide.FILE])]
            self.assertEqual([o[hide.FILE] for o in cabin], ['interior/cabin/cabin_floor.obj', 'interior/cabin/cabin_stairs.obj', 'interior/cabin-seats/seats_y.obj'])
            place = next(i for i, o in enumerate(new) if o[hide.FILE] == hide.CLOSED)
            self.assertEqual(old[place][hide.FILE], hide.STAND_IN, 'in the same place')
            self.assertEqual(new[place], {**{k: v for k, v in cabin[0].items() if k != hide.SWITCH}, hide.FILE: hide.CLOSED, hide.FLAGS: '9'})
            self.assertEqual(new[:place] + new[place + 1:], [o for o in old if o not in cabin and o[hide.FILE] != hide.STAND_IN])
            self.assertEqual([o.get(hide.SWITCH) for o in new if o[hide.FILE] in hide.LININGS], ['a380x/xp12/hide/door_linings'] * 2)
            rest = [[line for line in t.split(end) if not line.startswith('P _obja/')] for t in (main, text)]
            self.assertEqual([(a, b) for a, b in zip(*rest) if a != b], [('P acf/_name A380X XP12 \xe9', 'P acf/_name A380X XP12 \xe9 - no cabin')])
            self.assertEqual(len(rest[0]), len(rest[1]))
            rows = [line for line in text.split(end) if line.startswith('P _obja/')]
            self.assertEqual(rows[:-1], sorted(rows[:-1]))
            self.assertEqual(rows[-1], f'P _obja/count {len(new)}')
            self.assertEqual(text.count('\r'), text.count('\n') if end == '\r\n' else 0)
            self.assertEqual(text.split(end).index(rows[0]), main.split(end).index(next(line for line in main.split(end) if line.startswith('P _obja/'))))

    def test_the_main_file_must_be_ready(self):
        for text in (aircraft_file(), hide.apply(aircraft_file()).replace('/_obj_hide_dataref a380x/xp12/hide/cargo', '/_obj_hide_dataref a380x/xp12/hide/x')):
            with self.assertRaisesRegex(ValueError, 'hide_objects.py first'):
                second.convert(text)
        for names in ('', 'P acf/_name A\nP acf/_name B\n'):
            with self.assertRaisesRegex(ValueError, f'has {names.count("P")} lines acf/_name'):
                second.convert(re.sub(r'P acf/_name .*\n', names, hide.apply(aircraft_file())))

    def test_the_plugins_and_the_installer_know_the_name(self):
        """Everything of this project that looks at the aircraft file's name"""
        for path, text in (('native/avionics/a380x_hide.inc', f'"{second.SECOND}.acf"'), ('native/trim/plugin.c', f'"{second.SECOND}.acf"'),
                           ('installer/core/a3i.h', f'"{second.SECOND}.snd"')):
            self.assertTrue(text in (ROOT / path).read_text(encoding="utf-8"), f"{path} does not know {text}")


    def test_no_tool_takes_the_second_file_for_the_first(self):
        for path in sorted((ROOT / 'tools').glob('*.py')):
            self.assertIsNone(re.search(r'next\([^\n]*glob\([^\n]*\*\.acf|glob\([^\n]*\*\.acf[^\n]*\)\[0\]', path.read_text(encoding='utf-8')), path.name)
        import cockpit_lights
        with tempfile.TemporaryDirectory() as folder, contextlib.redirect_stdout(io.StringIO()):
            root = Path(folder)
            for name in (second.SECOND, second.NAME):
                (root / f'{name}.acf').write_text('P _obja/count 0\n')
            with unittest.mock.patch('sys.argv', ['cockpit_lights.py', '--aircraft', folder]):
                cockpit_lights.main()
            self.assertEqual([(root / f'{name}.acf').read_text().count('_obj_flags') for name in (second.NAME, second.SECOND)], [1, 0])


class Folder(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.root = Path(self.folder.name) / 'aircraft'
        self.put('A380X-XP12.acf', hide.apply(aircraft_file()))
        self.put('objects/' + hide.STAND_IN)
        self.put('objects/' + hide.CLOSED)
        for name in ('A380X-XP12_cockpit.obj', 'A380X-XP12_vrconfig.txt', 'A380X-XP12_prefs.txt', 'X-Camera_A380X-XP12.csv', 'fmod/A380X-XP12.snd', 'fmod/Master Bank.bank',
                     'liveries/Blue One/A380X-XP12_icon11.png', 'liveries/Blue One/A380X-XP12_icon11_thumb.png', 'liveries/Red/objects/a.png'):
            self.put(name)

    def put(self, name, text=None):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes((name if text is None else text).encode('latin-1'))
        return path

    def run_tool(self, *args):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            try:
                return second.main([str(arg) for arg in args]), out.getvalue()
            except SystemExit as stop:
                return stop.code, out.getvalue()

    def names(self, root=None):
        return sorted(p.relative_to(root or self.root).as_posix() for p in (root or self.root).rglob('*NoCabin*'))

    def test_the_files(self):
        new = ['A380X-XP12_NoCabin.acf', 'A380X-XP12_NoCabin_cockpit.obj', 'A380X-XP12_NoCabin_vrconfig.txt', 'X-Camera_A380X-XP12_NoCabin.csv',
               'fmod/A380X-XP12_NoCabin.snd', 'liveries/Blue One/A380X-XP12_NoCabin_icon11.png', 'liveries/Blue One/A380X-XP12_NoCabin_icon11_thumb.png']
        self.assertEqual((self.run_tool('--check', self.root)[0], len(second.problems(self.root))), (1, 7))
        out = Path(self.folder.name) / 'out'
        self.assertEqual(self.run_tool(self.root, out)[0], 0)
        self.assertEqual((self.names(), self.names(out)), ([], new))
        self.assertEqual(self.run_tool('--in-place', self.root)[0], 0)
        self.assertEqual(self.names(), new)
        for name in new[1:]:
            self.assertEqual((self.root / name).read_text(), name.replace('_NoCabin', ''))
        self.assertEqual(self.run_tool('--check', self.root), (0, 'aircraft without a cabin: complete\n'))
        self.assertIn('Nothing to change', self.run_tool('--in-place', self.root)[1])

    def test_what_is_old_is_found_and_made_new(self):
        self.run_tool('--in-place', self.root)
        self.put('fmod/A380X-XP12.snd', 'louder')
        self.put('A380X-XP12.acf', hide.apply(aircraft_file()).replace('_gear_type 1', '_gear_type 2'))
        (self.root / 'liveries/Blue One/A380X-XP12_icon11.png').unlink()
        self.assertEqual(second.problems(self.root), ['A380X-XP12_NoCabin.acf is old: run tools/make_no_cabin_acf.py', 'fmod/A380X-XP12_NoCabin.snd is old: run tools/make_no_cabin_acf.py',
                                                      'liveries/Blue One/A380X-XP12_NoCabin_icon11.png: there is no A380X-XP12_icon11.png beside it'])
        said = self.run_tool('--in-place', self.root)[1]
        self.assertIn('2 files written', said)
        self.assertIn('there is no A380X-XP12_icon11.png', said)
        self.assertIn('_gear_type 2', (self.root / 'A380X-XP12_NoCabin.acf').read_text('latin-1'))

    def test_the_pilots_own_cameras_stay(self):
        self.run_tool('--in-place', self.root)
        mine = self.put('X-Camera_A380X-XP12_NoCabin.csv', 'my views')
        self.assertEqual((second.problems(self.root), self.run_tool('--in-place', self.root)[0], mine.read_text()), ([], 0, 'my views'))
        mine.unlink()
        self.assertEqual(second.problems(self.root), ['X-Camera_A380X-XP12_NoCabin.csv is missing: run tools/make_no_cabin_acf.py'])

    def test_what_is_missing_is_said(self):
        (self.root / 'objects' / hide.CLOSED).unlink()
        self.assertIn('cabin_stand_in.py first', self.run_tool('--in-place', self.root)[0])
        self.put('objects/' + hide.CLOSED)
        self.put('A380X-XP12.acf', aircraft_file())
        self.assertIn('hide_objects.py first', self.run_tool('--in-place', self.root)[0])
        self.assertIn('hide_objects.py first', second.problems(self.root)[0])
        self.assertEqual(self.names(), [])


if __name__ == '__main__':
    unittest.main()
