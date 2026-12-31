#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""hide_objects.py: finds objects by name, changes nothing twice, takes everything back, and says what is missing."""
import contextlib
import io
import re
import sys
import tempfile
import unittest
from pathlib import Path

import hide_objects as h

AVIONICS = Path(__file__).resolve().parents[1] / 'native/avionics'
# The insides of the cockpit that one sees through its windows from far away
SURFACES = ('cockpit_a380_cockpit_floor_4k', 'cockpit_a380_cockpit_black_floor_panel_4k', 'cockpit_a380_cockpit_backwall_4k',
            'cockpit_a380_cockpit_ceiling01_4k', 'cockpit_a380_cockpit_ceiling02_4k', 'panel_a380_cockpit_sidewall01_4k',
            'panel_a380_cockpit_sidewall02_4k', 'cockpit_a380_cockpit_windshield_frame_4k', 'panel_a380_cockpit_glareshield_4k')
OTHERS = {'exterior/fuselage/a380x_fuse1': 24, 'exterior/fuselage/a380x_pax_windows': 8218, 'interior/cockpit-controls/a380x_cockpit_controls': 2061,
          'interior/cockpit/a380x_cockpit_lights': 9, 'interior/cockpit-panels/a380x_mfd_screens': 13, 'exterior/wings/a380x_rat': 24}


def aircraft_file(end='\n', extra=(), numbers=None):
    """A small aircraft file with every object the tables know, written as Plane Maker and our tools do: 0, 1, 10, 11, ... 2 ..."""
    names = [(name + '.obj', flags) for name, flags in OTHERS.items()]
    names[2:2] = ([(f'interior/cockpit-panels/{name}.obj', 13 if name in h.FLAT else 9)
                   for name in (*SURFACES, *(name for name in h.FLAT if name not in h.FAR_OF), *(name for group in h.FAR for name in group))]
                  + [('interior/cabin/cabin_floor.obj', 9), ('interior/cabin/cabin_stairs.obj', 9)] + [(name, 16393) for name in h.LININGS]
                  + [('interior/cabin-seats/seats_y.obj', 9), ('interior/cargo/holds.obj', 0), (h.SLIDES, 24)])
    names += list(extra)
    blocks = {}
    for n, (name, flags) in enumerate(names):
        z = '115.110000610' if n % 3 else '115.108001709'
        blocks[str(n)] = [f'P _obja/{n}/{key} {value}' for key, value in (
            ('_obj_flags', flags), ('_v10_att_body', -1), ('_v10_att_file_stl', name), ('_v10_att_gear', -1), ('_v10_att_phi_ref', '0.000000000'),
            ('_v10_att_psi_ref', '180.000000000'), ('_v10_att_the_ref', '0.000000000'), ('_v10_att_wing', -1), ('_v10_att_x_acf_prt_ref', '0.000000000'),
            ('_v10_att_y_acf_prt_ref', '0.000000000'), ('_v10_att_z_acf_prt_ref', z), ('_v10_is_internal', 1), ('_v10_steers_with_gear', 0))]
    lines = ['I', '1200 Version', 'ACF', '', 'PROPERTIES_BEGIN', 'P _gear/0/_gear_type 1']
    for n in sorted(blocks):
        lines += blocks[n]
    lines += [f'P _obja/count {len(names)}', 'P _wing/count 48', 'P acf/_cgY 2.799999952', 'P acf/_cgZ 99.108001709', 'P acf/_cgZ_aft 104.608001709',
              'P acf/_name A380X XP12 \xe9', 'PROPERTIES_END', 'PANEL_3D_BEGIN', '  gen_LED', 'PANEL_3D_END', '']
    return end.join(lines)


def attach(text, name, flags=24):
    """What build_rat.py and cockpit_lights.py do: one more object behind the last"""
    n = len(h.read(text))
    end = '\r\n' if '\r\n' in text else '\n'
    place = {'_v10_att_file_stl': name, '_obj_flags': flags, '_v10_att_psi_ref': '180.000000000'}
    rows = end.join(f'P _obja/{n}/{key} {value}' for key, value in sorted(place.items()))
    return text.replace(f'P _obja/count {n}{end}', f'{rows}{end}P _obja/count {n + 1}{end}')


class Switches(unittest.TestCase):
    def test_every_object_of_the_tables(self):
        text = aircraft_file()
        rows = {o[h.FILE]: o for o in h.read(h.apply(text)).values()}
        self.assertEqual({o.get(h.SWITCH) for o in h.read(text).values()}, {None})
        for n, group in enumerate(h.FAR):
            for name in group:
                self.assertEqual(rows[f'interior/cockpit-panels/{name}.obj'][h.SWITCH], f'a380x/xp12/hide/far[{n}]')
        for path in ('interior/cabin/cabin_floor.obj', 'interior/cabin/cabin_stairs.obj', 'interior/cabin-seats/seats_y.obj'):
            self.assertEqual(rows[path][h.SWITCH], 'a380x/xp12/hide/cabin')
        self.assertEqual({rows[path][h.SWITCH] for path in h.LININGS}, {'a380x/xp12/hide/door_linings'})
        self.assertEqual((rows['interior/cargo/holds.obj'][h.SWITCH], rows[h.SLIDES][h.SWITCH]), ('a380x/xp12/hide/cargo', 'a380x/xp12/hide/slides'))
        for path in (*(name + '.obj' for name in OTHERS), h.STAND_IN):
            self.assertNotIn(h.SWITCH, rows[path])
        old = {o[h.FILE]: int(o[h.FLAGS]) for o in h.read(text).values()}
        for path, flags in old.items():
            self.assertEqual(int(rows[path][h.FLAGS]), flags - 8 if h.stem(path) in h.FLAT else flags, path)

    def test_the_stand_in_comes_right_before_the_cabin_and_is_where_the_cabin_is(self):
        text = aircraft_file()
        objects, names = h.read(done := h.apply(text)), [o[h.FILE] for o in h.in_order(h.read(text))]
        place = next(n for n, name in enumerate(names) if h.is_cabin(name))
        self.assertEqual([o[h.FILE] for o in h.in_order(objects)], [*names[:place], h.STAND_IN, *names[place:]], 'the others keep their order')
        cabin = {k: v for k, v in objects[place + 1].items() if k != h.SWITCH}
        self.assertEqual(objects[place], {**cabin, h.FILE: h.STAND_IN, h.FLAGS: '9'})
        moved = h.in_order(objects)
        moved.append(moved.pop(place))
        rows = [f'P _obja/{n}/{key} {value}' for n, o in enumerate(moved) for key, value in o.items()]
        at_the_end = '\n'.join([line for line in done.split('\n') if not line.startswith('P _obja/')][:6] + rows + [
            line for line in done.split('\n') if not re.match(r'P _obja/\d', line)][6:])
        self.assertEqual(h.problems(at_the_end), [h.STAND_IN + ' does not come right before the cabin, or is attached twice'])
        self.assertEqual(h.in_order(h.read(h.apply(at_the_end))), h.in_order(objects))

    def test_line_after_the_flags_and_nothing_else_changes(self):
        text = aircraft_file()
        lines = h.apply(text).split('\n')
        for i, line in enumerate(lines):
            if h.SWITCH in line:
                self.assertRegex(lines[i - 1], rf'^{line.split("/_obj_hide")[0]}/_obj_flags \d+$')
        rest = [line for line in lines if not line.startswith('P _obja/')]
        self.assertEqual(rest, [line for line in text.split('\n') if not line.startswith('P _obja/')])

    def test_twice_and_back(self):
        for end in ('\n', '\r\n'):
            text = aircraft_file(end)
            done = h.apply(text)
            self.assertNotEqual(done, text)
            self.assertEqual(h.apply(done), done)
            self.assertEqual(h.undo(done), text)
            self.assertEqual(h.undo(text), text, 'nothing to take back: the shadows of flat objects are none of our business then')
            self.assertEqual(done.count('\r'), done.count('\n') if end == '\r\n' else 0)
            self.assertEqual((h.problems(done), len(h.problems(text)) > 60), ([], True))
        self.assertEqual(h.undo(aircraft_file().replace('/_obj_flags 13', '/_obj_flags 5')).count('_obj_flags 13'), 0)

    def test_plane_maker_may_sort_the_rows(self):
        done = h.apply(aircraft_file())
        lines = done.split('\n')
        first = next(i for i, line in enumerate(lines) if line.startswith('P _obja/'))
        last = next(i for i, line in enumerate(lines) if line.startswith('P _obja/count'))
        by_plane_maker = '\n'.join(lines[:first] + sorted(lines[first:last]) + lines[last:])
        self.assertNotEqual(by_plane_maker, done)
        self.assertEqual((h.apply(by_plane_maker), h.problems(by_plane_maker)), (by_plane_maker, []))

    def test_the_order_of_the_tools_does_not_matter(self):
        text = aircraft_file()
        for name, flags in (('exterior/wings/a380x_new.obj', 24), ('interior/cabin/cabin_bar.obj', 9)):
            before = h.apply(attach_at_home(text, name, flags))
            after = h.apply(attach_at_home(h.apply(text), name, flags))
            self.assertEqual(after, before)
            self.assertEqual(h.undo(attach_at_home(h.apply(text), name, flags)), attach_at_home(text, name, flags))
        later = attach(h.apply(text), 'exterior/wings/a380x_blur.obj', 0)
        self.assertEqual(later, h.apply(attach(text, 'exterior/wings/a380x_blur.obj', 0)))
        self.assertEqual((h.apply(later), h.problems(later)), (later, []), 'transparent parts that come later stay at the end')
        self.assertEqual(next(o for o in h.read(before).values() if o[h.FILE].endswith('bar.obj'))[h.SWITCH], 'a380x/xp12/hide/cabin',
                         'a new cabin object goes with the cabin by itself')

    @unittest.skipUnless((Path(__file__).parent / 'etacs_camera.py').is_file(), 'the taxi camera is not in this copy')
    def test_together_with_the_taxi_camera(self):
        import etacs_camera
        text = aircraft_file().replace('P acf/_cgY', ''.join(f'P {key} 0.000000000\n' for key in etacs_camera.ACF_VALUES) + 'P acf/_cgY')
        first = h.apply(etacs_camera.patch_acf(text)[0])
        self.assertEqual(etacs_camera.patch_acf(h.apply(text))[0], first)
        self.assertEqual(h.undo(first), etacs_camera.patch_acf(text)[0])


def attach_at_home(text, name, flags):
    """As attach(), with all the values that a switched object needs"""
    text = attach(text, name, flags)
    n = len(h.read(text)) - 1
    rows = '\n'.join(f'P _obja/{n}/{key} {value}' for key, value in h.PLACE.items() if key != '_v10_att_psi_ref')
    return text.replace(f'P _obja/count {n + 1}', f'{rows}\nP _obja/count {n + 1}')


class Mistakes(unittest.TestCase):
    def refused(self, text, *words):
        with self.assertRaises(ValueError) as caught:
            h.apply(text)
        for word in words:
            self.assertIn(word, str(caught.exception))
        self.assertEqual(h.problems(text), str(caught.exception).split('\n'))

    def test_a_renamed_object(self):
        self.refused(aircraft_file().replace('panel_a380_cockpit_seats02_4k.obj', 'panel_seats02.obj'), 'renamed?', 'panel_a380_cockpit_seats02_4k')
        self.refused(aircraft_file().replace('a380x_slides.obj', 'slides.obj'), 'a380x_slides')
        self.refused(aircraft_file().replace('cabin_a380x_pax_doors', 'doors'), 'cabin_a380x_pax_doors')
        self.refused(aircraft_file().replace('interior/cargo/', 'interior/hold/'), 'interior/cargo/ is not attached')

    def test_no_cabin_at_all(self):
        text = aircraft_file().replace('interior/cabin/cabin_', 'interior/other/cabin_').replace('interior/cabin-seats/', 'interior/other/')
        self.refused(text.replace('interior/other/cabin_a380x', 'interior/cabin/cabin_a380x'), 'the cabin is not attached')

    def test_another_place(self):
        self.refused(aircraft_file().replace('acf/_cgZ 99.108', 'acf/_cgZ 98.108'), 'acf/_cgZ is 98.108001709, not 99.108', 'a380x_hide.h')
        self.refused(aircraft_file().replace('P acf/_cgY 2.799999952\n', ''), 'acf/_cgY is missing')
        number = next(n for n, o in h.read(aircraft_file()).items() if o[h.FILE] == 'interior/cargo/holds.obj')
        for key in h.PLACE:
            self.refused(re.sub(rf'(P _obja/{number}/{key}) \S+', r'\1 12.5', aircraft_file()), 'interior/cargo/holds.obj is attached at another place')
        moved = re.sub(r'(P _obja/0/_v10_att_y_acf_prt_ref) \S+', r'\1 12.5', aircraft_file())
        self.assertEqual(h.problems(h.apply(moved)), [], 'an object without a switch may be anywhere: the nose gear is')

    def test_objects_that_cannot_be_switched(self):
        self.refused(aircraft_file().replace('_obj_flags 24\n', '_obj_flags 2072\n'), 'a380x_slides.obj is the cockpit object')
        n = next(n for n, o in h.read(aircraft_file()).items() if o[h.FILE] == h.SLIDES)
        self.refused(aircraft_file().replace(f'P _obja/{n}/_v10_att_body', f'P _obja/{n}/{h.SWITCH} sim/test/a\nP _obja/{n}/_v10_att_body'), 'already has another', 'sim/test/a')

    def test_a_broken_list(self):
        self.refused(aircraft_file().replace('P _obja/count', 'P _obja/number'), 'not numbered', 'count None')
        self.refused(aircraft_file().replace('P _obja/3/', 'P _obja/300/'), 'not numbered')
        self.refused(aircraft_file().replace('P _obja/3/_v10_att_gear', 'P _obja/3/_v10_att_body'), 'object 3 has _v10_att_body twice')
        self.refused(re.sub(r'P _obja/3/_obj_flags \d+\n', '', aircraft_file()), 'object 3 has no file or no flags')

    def test_every_single_fault_is_named(self):
        done = h.apply(aircraft_file())
        objects = h.read(done)
        for n, o in objects.items():
            path = o[h.FILE]
            if h.SWITCH in o:
                row = f'P _obja/{n}/{h.SWITCH} {o[h.SWITCH]}\n'
                self.assertEqual(h.problems(done.replace(row, '')), [f'{path}: {h.SWITCH} is missing, should be {o[h.SWITCH]}'])
                self.assertEqual(h.problems(done.replace(row, f'P _obja/{n}/{h.SWITCH} a380x/xp12/hide/nothing\n')),
                                 [f'{path}: {h.SWITCH} is a380x/xp12/hide/nothing, should be {o[h.SWITCH]}'])
            if h.stem(path) in h.FLAT:
                self.assertEqual(h.problems(done.replace(f'P _obja/{n}/{h.FLAGS} 5\n', f'P _obja/{n}/{h.FLAGS} 13\n')), [f'{path}: {h.FLAGS} is 13, should be 5'])
        extra = done.replace('P _obja/0/_obj_flags 24\n', f'P _obja/0/_obj_flags 24\nP _obja/0/{h.SWITCH} a380x/xp12/hide/cabin\n')
        self.assertEqual(h.problems(extra), [f'exterior/fuselage/a380x_fuse1.obj: {h.SWITCH} is a380x/xp12/hide/cabin, should be missing'])
        self.assertIn(h.STAND_IN + ' is not attached', h.problems(done.replace(h.STAND_IN, 'interior/cabin/cabin_else.obj')))
        self.assertEqual(h.problems(attach(done, h.STAND_IN)), [h.STAND_IN + ': _obj_flags is 24, should be 9'])
        for text in (extra, attach(done, h.STAND_IN), re.sub(r'(P _obja/7/_obj_hide_dataref) .*', r'\1 a380x/xp12/hide/nothing', done)):
            self.assertEqual(h.apply(text), done, 'the tool repairs it')


class OneTruth(unittest.TestCase):
    """The tables here, the values of the plugin and the list of the provider belong together"""
    header = (AVIONICS / 'a380x_hide.h').read_text(encoding='utf-8')

    def test_tables(self):
        names = [name for group in h.FAR for name in group]
        self.assertEqual(len(names), len(set(names)))
        self.assertFalse(set(SURFACES) & set(names), 'without them one looks in through the windshield and out on the other side')
        self.assertFalse(set(h.FLAT) & {'screen_powered_off_display_faces', 'a380x_mfd_screens'}, 'only they keep the sun out of the panels')
        self.assertEqual([h.switch(path) for path in (h.STAND_IN, h.CLOSED, *h.LININGS)], [None, None, *[h.HIDE + 'door_linings'] * 2])
        self.assertIsNone(h.switch('interior/cockpit-panels/a380x_mfd_screens.obj'), 'the live displays are always drawn')

    def test_names_of_the_plugin(self):
        from avionics_provider import AVIONICS_DATAREFS
        ours = {name for name in AVIONICS_DATAREFS if name.startswith(h.HIDE)}
        in_c = set(re.findall(r'"(a380x/xp12/hide/\w+)"', self.header + (AVIONICS / 'a380x_hide.inc').read_text(encoding='utf-8')))
        used = {re.sub(r'\[\d+\]$', '', o[h.SWITCH]) for o in h.read(h.apply(aircraft_file())).values() if h.SWITCH in o}
        self.assertEqual((ours, used | {h.HIDE + 'stand_in'}), (in_c, in_c))

    def test_distances(self):
        metres = re.search(r'hide_far_m\[HIDE_FAR\] = \{([^}]+)\}', self.header)[1].split(', ')
        self.assertEqual(len(metres), len(h.FAR))
        table = Path(h.__file__).read_text(encoding='utf-8').split('\nFAR = (')[1].split('\n)\n')[0]
        self.assertEqual(re.findall(r'# (\d+) m\n', table), metres)

    def test_frame(self):
        up, aft = (float(x) for x in re.search(r'\+ cf \* up \+ ([\d.]+);\s+p\[2\] = ([\d.]+) - aft', self.header).groups())
        self.assertAlmostEqual(up, (h.REFERENCE['acf/_cgY'] - h.PLACE['_v10_att_y_acf_prt_ref']) * 0.3048, delta=0.001)
        self.assertAlmostEqual(aft, (h.PLACE['_v10_att_z_acf_prt_ref'] - h.REFERENCE['acf/_cgZ']) * 0.3048, delta=0.001)


class CommandLine(unittest.TestCase):
    def run_tool(self, *args):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            try:
                code = h.main([str(arg) for arg in args])
            except SystemExit as stop:
                return stop.code, out.getvalue()
        return code, out.getvalue()

    def test_everything(self):
        with tempfile.TemporaryDirectory() as folder:
            root, out = Path(folder) / 'aircraft', Path(folder) / 'out'
            (root / 'objects/interior/cabin').mkdir(parents=True)
            text = aircraft_file().encode('latin-1')
            (root / h.ACF).write_bytes(text)
            (root / h.ACF).chmod(0o755)
            self.assertIn('cabin_stand_in.py', self.run_tool('--in-place', root)[0], 'the object must be there before it is attached')
            (out / 'objects/interior/cabin').mkdir(parents=True)
            (out / 'objects' / h.STAND_IN).write_text('')
            self.assertEqual(self.run_tool(root, out)[0], 0)
            done = (out / h.ACF).read_bytes()
            self.assertEqual(((root / h.ACF).read_bytes(), h.problems(done.decode('latin-1'))), (text, []))
            (root / 'objects' / h.STAND_IN).write_text('')
            self.assertEqual(self.run_tool('--check', root)[0], 1)
            code, said = self.run_tool('--in-place', root)
            self.assertEqual((code, (root / h.ACF).read_bytes(), (root / h.ACF).stat().st_mode & 0o777), (0, done, 0o755))
            self.assertIn('Changed: ', said)
            self.assertIn('Nothing to change: ', self.run_tool('--in-place', root)[1])
            self.assertEqual(self.run_tool('--check', root), (0, 'hide switches: complete\n'))
            self.assertEqual((self.run_tool('--undo', root)[0], (root / h.ACF).read_bytes()), (0, text))
            self.assertIn('inside the aircraft', self.run_tool(root, root / 'x')[0])
            self.assertIn('no A380X-XP12.acf here', self.run_tool('--check', out / 'objects')[0])
            self.assertIn('Usage', self.run_tool()[0])
            self.assertEqual(sorted(p.name for p in root.iterdir()), [h.ACF, 'objects'], 'nothing is left lying about')


if __name__ == '__main__':
    unittest.main(argv=sys.argv)
