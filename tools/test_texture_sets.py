"""texture_sets.py on a small made-up aircraft: step A, the 2K set, its gate, and the way back."""
import json
import os
import re
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import numpy as np
from PIL import Image

import cockpit_lights
import texture_sets as ts

ROOT = Path(__file__).resolve().parents[1]

# The attached objects of the aircraft on 23 Dec 2026 that were hi-res: with small lettering, and without.
WITH_LETTERING = '''a380x_cockpit_controls a380x_mfd_screens decal_a380_cockpit_sticker_8k decal_a380_pushbutton_decal
decal_a380x_cockpit_decal_emis decal_a380x_cockpit_decal_lovis decal_decal_black_noemis decal_new_decal_noemis
panel_a380_cockpit_fcu_4k panel_a380_cockpit_glareshield_4k panel_a380_cockpit_keyboard panel_a380_cockpit_keyboard2
panel_a380_cockpit_mip01_8k panel_a380_cockpit_mip02_4k panel_a380_cockpit_mip03_4k panel_a380_cockpit_mip04_4k
panel_a380_cockpit_mip_knob01_4k panel_a380_cockpit_mip_knobs_02_4k panel_a380_cockpit_ovhd01_4k panel_a380_cockpit_ovhd02_4k
panel_a380_cockpit_ovhd_knobs_4k panel_a380_cockpit_ovhd_knobs_emmis_4k panel_a380_cockpit_ovhd_knobs_fire_4k
panel_a380_cockpit_pedestal01_4k panel_a380_cockpit_pedestal02_4k panel_a380_cockpit_pedestal03_4k panel_a380_cockpit_pedestal04_4k
panel_a380_cockpit_pedestal_knobs01_4k panel_a380_cockpit_pedestal_knobs02_4k panel_a380_cockpit_pushbuttons01_4k
screen_powered_off_display_faces'''.split()
WITHOUT = '''a380x_cockpit_lights cabin_a380_cockpit_black_floor_panel_4k cabin_a380x_aft_stairs cabin_a380x_main_deck_galley
cabin_a380x_pax_doors cabin_seats_a380x_bc_seats cabin_seats_powered_off_screens cockpit_a380_cockpit_aft_misc04_4k
cockpit_a380_cockpit_misc02_no_emis cockpit_a380_cockpit_ovhd_screws_4k cockpit_a380_cockpit_pedestal_misc01_4k cockpit_misc
panel_a380_cockpit_aft_misc01_4k panel_a380_cockpit_leather01_4k panel_a380_cockpit_misc02 panel_a380_cockpit_misc_stuff
panel_a380_cockpit_pedestal_screws_4k panel_a380_cockpit_seat_textile_4k panel_a380_cockpit_sideboards01_4k
panel_a380_cockpit_sidewall_isolations_4k panel_a380_cockpit_window_structure_4k panel_a380_mikes_cables_4k panel_rudder_cables_4k'''.split()


def obj(*lines):
    return 'I\n800\nOBJ\n\n' + '\n'.join(lines) + '\nVT 0 0 0 0 1 0 0 0\nTEXTURE never.png\nIDX 0\nTRIS 0 3\n'


class Case(unittest.TestCase):
    def setUp(self):
        limits = mock.patch.multiple(ts, COLOUR_MAX=64, MAPS_MAX=32)        # small pictures, same rules
        limits.start()
        self.addCleanup(limits.stop)
        self.tmp = Path(tempfile.mkdtemp(dir=os.environ.get('TS_TMP')))
        self.addCleanup(shutil.rmtree, self.tmp)
        self.a, self.b, self.s = self.tmp / 'plane', self.tmp / 'backup', self.tmp / 'set'
        rng = np.random.default_rng(3)
        o, t, one = self.a / 'objects/i', self.a / 'textures', self.a / 'liveries/One/textures'
        o.mkdir(parents=True)

        def noise(size, channels):
            return rng.integers(0, 256, (size, size, channels), dtype=np.uint8)

        def png(path, pixels):
            path.parent.mkdir(parents=True, exist_ok=True)
            Image.fromarray(pixels).save(path)
        nearly = noise(128, 4); nearly[..., 3] = 251                        # blended, but opaque: alpha goes
        ignored = noise(128, 4); ignored[..., 3] = ignored[..., 3] | 1      # drawn with ATTR_no_blend 0: alpha goes
        holes = noise(128, 4); holes[:32, :, 3] = 0                         # the same, but a quarter fully transparent: stays
        decal = noise(128, 4); decal[..., 3] = 0; decal[40:90, 40:90, 3] = 255
        flat = np.zeros((512, 512, 3), np.uint8); flat[...] = (9, 200, 0)   # says the same at 16 px
        blue = noise(512, 3); blue[..., :2] = (9, 200)                      # the third channel says something
        for name, pixels in {'seat': nearly, 'wall': ignored, 'wall2': ignored, 'net': holes, 'decal': decal, 'lit': noise(128, 4),
                             'gloss': noise(128, 3), 'flat': flat, 'blue': blue, 'shared': ignored}.items():
            png(t / f'{name}.png', pixels)
        png(one / 'wall.png', ignored[::-1]); png(one / 'other.png', noise(128, 4))
        png(self.a / 'liveries/Two/textures/seat.png', nearly[::-1])
        tex = '../../textures/'
        (o / 'cabin_seat.obj').write_text(obj(f'TEXTURE {tex}seat.png', f'TEXTURE_MAP material_gloss {tex}flat.png'))
        (o / 'wall.obj').write_text(obj(f'TEXTURE\t{tex}wall.png', f'TEXTURE_MAP normal\t{tex}gloss.png', 'ATTR_no_blend 0'))
        (o / 'wall2.obj').write_text(obj(f'TEXTURE {tex}wall2.png', f'TEXTURE_MAP normal {tex}blue.png', '\tATTR_no_blend\t0.0'))
        (o / 'net.obj').write_text(obj(f'TEXTURE {tex}net.png', 'ATTR_no_blend 0'))
        (o / 'shared.obj').write_text(obj(f'TEXTURE {tex}shared.png', 'ATTR_no_blend 0'))
        (o / 'decal_a.obj').write_text(obj(f'TEXTURE {tex}decal.png', f'TEXTURE_LIT {tex}lit.png', 'ATTR_no_blend 0.5'))
        (o / 'by_plugin.obj').write_text(obj(f'TEXTURE {tex}shared.png'))   # not attached, drawn blended by a plugin
        rows = [('i/cabin_seat.obj', 13), ('i/wall.obj', 16397), ('i/decal_a.obj', 13), ('i/controls.obj', 2061), ('i/wall2.obj', 24),
                ('i/net.obj', 24), ('i/shared.obj', 24)]
        (o / 'controls.obj').write_text(obj())
        (self.a / 'A380X-XP12.acf').write_bytes(b'I\r\n1200\r\n' + b''.join(
            b'P _obja/%d/_obj_flags %d\r\nP _obja/%d/_v10_att_file_stl %s\r\n' % (i, flags, i, name.encode())
            for i, (name, flags) in enumerate(rows)))
        known = {f'textures/{name}.png': ts.sha256(t / f'{name}.png') for name in ('seat', 'gloss', 'wall2')}
        self.known = known | {'textures/wall.png': 'f' * 64}                # wall was changed after that tool had finished it
        (self.a / 'halved-cabin.json').write_text(json.dumps(self.known, indent=2) + '\n')
        (self.a / 'normal-map-manifest.json').write_text(json.dumps({'textures/flat.png': {
            'original_sha256': ts.sha256(t / 'flat.png'), 'halved_sha256': ts.sha256(t / 'flat.png')}}, indent=2) + '\n')
        self.before = self.snap()

    def snap(self, folder=None):
        folder = folder or self.a
        return {p.relative_to(folder).as_posix(): ts.sha256(p) for p in folder.rglob('*') if p.is_file()}

    def picture(self, path, folder=None):
        with Image.open((folder or self.a) / path) as image:
            return image.mode, image.width


class StepA(Case):
    def test_everyone(self):
        dry = ts.everyone(self.a, None, dry=True)
        self.assertEqual(self.snap(), self.before, 'a dry run writes nothing')
        done = ts.everyone(self.a, self.b)
        self.assertEqual(done, dry, 'the dry run tells what will happen')
        acf = (self.a / 'A380X-XP12.acf').read_bytes()
        self.assertEqual({name: flags for name, flags in ts.attached(acf).items() if flags != [24]},
                         {'i/cabin_seat.obj': [9], 'i/wall.obj': [16393], 'i/decal_a.obj': [13], 'i/controls.obj': [2061]})
        self.assertEqual((acf.count(b'\r\n'), acf.count(b'\n')), (16, 16), 'the line endings stay')
        for name, want in {'seat': ('RGB', 128), 'wall': ('RGB', 128), 'wall2': ('RGB', 128), 'net': ('RGBA', 128),
                           'shared': ('RGBA', 128), 'decal': ('RGBA', 128), 'lit': ('RGBA', 128), 'gloss': ('RGB', 128),
                           'flat': ('RGB', 16), 'blue': ('RGB', 512)}.items():
            self.assertEqual(self.picture(f'textures/{name}.png'), want, name)
        self.assertEqual(self.picture('liveries/One/textures/wall.png'), ('RGB', 128))
        self.assertEqual(self.picture('liveries/One/textures/other.png'), ('RGBA', 128), 'no object shows it')
        after = self.snap()
        again = ts.everyone(self.a, self.b)
        self.assertEqual((self.snap(), again['alpha'], again['maps'], again['hires']), (after, [], [], []), 'a second run changes nothing')
        self.assertEqual(list(self.a.rglob('*.part')), [])
        self.assertEqual(ts.undo(self.a, self.b), 4 + 1 + 1 + 3)
        self.assertEqual((self.snap(), self.snap(self.b)), (self.before, {}))

    def test_older_tools_still_know_their_files(self):
        ts.everyone(self.a, self.b)
        state = json.loads((self.a / 'halved-cabin.json').read_text())
        self.assertEqual(state, {name: ts.sha256(self.a / name) for name in self.known} | {'textures/wall.png': 'f' * 64},
                         'a file that tool had not finished is not called finished')
        self.assertTrue((self.a / 'halved-cabin.json').read_text().endswith('"\n}\n'))
        entry = json.loads((self.a / 'normal-map-manifest.json').read_text())['textures/flat.png']
        self.assertEqual(entry, {'original_sha256': self.before['textures/flat.png'], 'halved_sha256': ts.sha256(self.a / 'textures/flat.png')})

    def test_the_backup_takes_no_space_and_is_never_overwritten(self):
        inode = (self.a / 'textures/seat.png').stat().st_ino
        ts.everyone(self.a, self.b)
        self.assertEqual((self.b / 'textures/seat.png').stat().st_ino, inode)
        with Image.open(self.a / 'textures/seat.png') as image:             # somebody paints a new RGBA seat
            new = image.convert('RGBA')
        new.save(self.a / 'textures/seat.png')
        now = self.snap()
        with self.assertRaisesRegex(SystemExit, 'another version of textures/seat.png.*Nothing was changed'):
            ts.everyone(self.a, self.b)
        with self.assertRaisesRegex(SystemExit, 'inside the aircraft'):
            ts.everyone(self.a, self.a / 'backup')
        with mock.patch.object(ts.shutil, 'disk_usage', return_value=mock.Mock(free=0)), self.assertRaisesRegex(SystemExit, 'free space'):
            ts.everyone(self.a, self.tmp / 'backup2')
        self.assertEqual(self.snap(), now)

    def test_undo_with_a_wrong_folder_moves_nothing(self):
        ts.everyone(self.a, self.b)
        other = self.tmp / "another tool's backup"
        for rel in ('A380X-XP12.acf', 'objects/i/wall.obj'):
            (other / rel).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(self.a / rel, other / rel)
        wrong = [self.a, self.a / 'textures', self.tmp, other, self.tmp / 'typing mistake']     # the aircraft, a part of it, the folder above
        if (self.tmp / 'PLANE').exists():                                   # a disk that does not tell upper from lower case
            wrong.append(self.tmp / 'PLANE')
        now = self.snap(self.tmp)
        for folder in wrong:
            with self.assertRaisesRegex(SystemExit, 'inside the aircraft|Nothing was changed'):
                ts.undo(self.a, folder)
            self.assertEqual(self.snap(self.tmp), now, folder)
        ts.undo(self.a, self.b)
        self.assertEqual(self.snap(), self.before)
        ts.everyone(self.a, self.b)
        shutil.rmtree(self.a / 'liveries/One')                              # deleted since: undo shall not bring back a part of it
        with self.assertRaisesRegex(SystemExit, 'liveries/One/textures/wall.png: .* any more. Nothing was changed'):
            ts.undo(self.a, self.b)

    def test_a_backup_folder_with_other_files_is_refused_at_once(self):
        (self.b / 'textures').mkdir(parents=True)
        (self.b / 'textures/letter.png').write_text('mine')                 # undo would refuse this folder, or move the letter
        now = self.snap(self.tmp)
        with self.assertRaisesRegex(SystemExit, 'letter.png.*choose a new backup folder. Nothing was changed'):
            ts.everyone(self.a, self.b)
        self.assertEqual(self.snap(self.tmp), now)

    def test_only_some_liveries(self):
        done = ts.everyone(self.a, self.b, ['Two'])
        self.assertEqual({row[0] for row in done['alpha'] if row[0].startswith('liveries')}, {'liveries/Two/textures/seat.png'})
        self.assertEqual(self.picture('liveries/One/textures/wall.png'), ('RGBA', 128))
        done = ts.everyone(self.a, self.b)                                  # the rest later, with the same backup folder
        self.assertEqual((done['hires'], done['maps'], [row[0] for row in done['alpha']]), ([], [], ['liveries/One/textures/wall.png']))
        ts.undo(self.a, self.b)
        self.assertEqual(self.snap(), self.before)

    def test_a_run_that_was_cut_off_is_finished_by_the_next(self):
        replace, left = os.replace, [3]

        def cut_off(part, path):
            left[0] -= 1
            if left[0] < 0:
                raise OSError('no space left on device')
            replace(part, path)
        with mock.patch.object(os, 'replace', cut_off), self.assertRaises(OSError):
            ts.everyone(self.a, self.b)
        self.assertNotEqual(self.snap(), self.before)
        self.assertEqual(self.snap().keys(), self.before.keys(), 'nothing half finished is left behind')
        ts.everyone(self.a, self.b)
        whole = self.snap()
        ts.undo(self.a, self.b)
        self.assertEqual(self.snap(), self.before)
        ts.everyone(self.a, self.b)
        self.assertEqual(self.snap(), whole)

    def test_which_objects_keep_hi_res(self):
        self.assertEqual([name for name in WITH_LETTERING if not ts.may_be_hires(f'interior/x/{name}.obj')], [])
        self.assertEqual([name for name in WITHOUT if ts.may_be_hires(f'interior/x/{name}.obj')], [])
        self.assertTrue(ts.may_be_hires('interior/cockpit-controls/any.obj', 2061), 'the object with the manipulators')
        self.assertEqual(ts.clear_hires(cockpit_lights.add_to_acf('P _obja/count 0\n').encode())[1], [], 'the spill lights have no texture')
        self.assertFalse(ts.may_be_hires('interior/decal_folder/seat.obj'), 'only the file name counts')


class StepB(Case):
    def test_two_k(self):
        ts.everyone(self.a, self.b)
        start = self.snap()
        dry = ts.make2k(self.a, self.s, dry=True)
        self.assertFalse(self.s.exists())
        self.assertEqual(ts.make2k(self.a, self.s)['made'], dry['made'])
        self.assertEqual(self.snap(), start, 'the aircraft is only read')
        names = {f'textures/{name}.png' for name in 'seat wall wall2 net shared decal lit gloss blue'.split()}
        self.assertEqual(ts.set_files(self.s), names | {'liveries/One/textures/wall.png', 'liveries/Two/textures/seat.png'})
        self.assertEqual(ts.check(self.a, self.s), [])
        self.assertEqual(self.picture('textures/decal.png', self.s), ('RGBA', 64))
        self.assertEqual(self.picture('textures/gloss.png', self.s), ('RGB', 32))
        ts.apply(self.a, self.s, self.b / '2k')
        self.assertEqual(self.picture('textures/decal.png'), ('RGBA', 64))
        self.assertEqual(ts.apply(self.a, self.s, self.b / '2k'), 0, 'all there already')
        ts.undo(self.a, self.b / '2k')
        self.assertEqual(self.snap(), start)

    def test_only_what_changed_is_made_again(self):
        ts.everyone(self.a, self.b)
        ts.make2k(self.a, self.s)
        stamp = {p: p.stat().st_mtime_ns for p in self.s.rglob('*.png')}
        noise = Image.effect_noise((128, 128), 40).convert('RGB')
        noise.save(self.a / 'textures/wall.png')
        (self.a / 'textures/lit.png').unlink()
        done = ts.make2k(self.a, self.s)
        self.assertEqual(([row[0] for row in done['made']], done['removed'], done['kept']), (['textures/wall.png'], ['textures/lit.png'], 9))
        self.assertEqual([p.name for p, t in stamp.items() if p.exists() and p.stat().st_mtime_ns != t], ['wall.png'])
        self.assertEqual(ts.check(self.a, self.s), [])

    def test_only_published_liveries(self):
        ts.everyone(self.a, self.b)
        ts.make2k(self.a, self.s)
        self.assertEqual(ts.check(self.a, self.s, ['Two']), ['in the 2K set but not needed: liveries/One/textures/wall.png'])
        self.assertEqual(ts.make2k(self.a, self.s, ['Two'])['removed'], ['liveries/One/textures/wall.png'])
        self.assertEqual((ts.check(self.a, self.s, ['Two']), (self.s / 'liveries/One').exists()), ([], False))
        with self.assertRaisesRegex(SystemExit, 'no livery named Three'):
            ts.make2k(self.a, self.s, ['Two', 'Three'])

    def test_a_folder_it_did_not_make_is_never_touched(self):
        for folder in (self.a / 'textures', self.a):
            with self.assertRaises(SystemExit):
                ts.make2k(self.a, folder)
        self.s.mkdir()
        (self.s / 'letter.txt').write_text('mine')
        with self.assertRaisesRegex(SystemExit, 'not a 2K set made by this tool'):
            ts.make2k(self.a, self.s)
        self.assertEqual((self.snap(), list(self.snap(self.s))), (self.before, ['letter.txt']))

    def test_mistakes_are_found(self):
        def say():
            return ' | '.join(ts.check(self.a, self.s))
        ts.make2k(self.a, self.s)
        found = [text.split(':')[0] for text in ts.check(self.a, self.s)]
        self.assertEqual(found, ['i/cabin_seat.obj', 'i/wall.obj'] + ['needs more video memory than it shows, run everyone'] * 6, 'step A first')
        ts.everyone(self.a, self.b)
        ts.make2k(self.a, self.s)
        Image.effect_noise((128, 128), 40).convert('RGB').save(self.a / 'textures/wall.png')
        self.assertEqual(say(), 'stale, made from another version: textures/wall.png')
        with self.assertRaisesRegex(SystemExit, 'textures/wall.png: run make2k again. Nothing was changed'):
            ts.apply(self.a, self.s, self.b / '2k')
        ts.make2k(self.a, self.s)
        shutil.copy(self.s / 'textures/seat.png', self.s / 'textures/unknown.png')
        (self.s / 'textures/seat.png').unlink()
        self.assertEqual(say(), 'missing in the 2K set: textures/seat.png | in the 2K set but not needed: textures/unknown.png')
        ts.make2k(self.a, self.s)
        Image.new('RGBA', (64, 64)).save(self.s / 'textures/seat.png')
        self.assertEqual(say(), 'changed after it was made: textures/seat.png')
        sources = json.loads((self.s / 'sources.json').read_text())
        sources['textures/seat.png']['small'] = ts.sha256(self.s / 'textures/seat.png')
        (self.s / 'sources.json').write_text(json.dumps(sources))
        self.assertEqual(say(), 'not the reduced picture: textures/seat.png')
        self.assertEqual(ts.check(self.a, self.s, fast=True), [], 'fast trusts the checksums')
        (self.a / 'textures/wall.dds').write_bytes(b'DDS ')
        self.assertIn('a DDS hides the PNG beside it: textures/wall.dds', say())

    def test_command_line(self):
        run = [['report'], ['report', '--livery', 'One'], ['everyone', '--backup', self.b], ['make2k', '--out', self.s, '--liveries', 'One'],
               ['check', '--set', self.s, '--liveries', 'One'], ['apply', '--set', self.s, '--backup', self.b / '2k'],
               ['undo', '--backup', self.b / '2k'], ['undo', '--backup', self.b]]
        with mock.patch('builtins.print') as said:
            self.assertEqual([ts.main([what, '--aircraft', str(self.a), *map(str, rest)]) for what, *rest in run], [0] * len(run))
            self.assertEqual(ts.main(['check', '--aircraft', str(self.a), '--set', str(self.s)]), 1)    # step A was undone: stale
        self.assertEqual(self.snap(), self.before)
        self.assertIn('2 objects no longer hi-res, 5 files without alpha, 1 smaller maps', ' '.join(str(c.args[0]) for c in said.call_args_list))

    def test_a_wrong_command_changes_nothing(self):
        for what, *rest in (['everyone'], ['undo', '--backup', self.b, '--dry-run'], ['apply', '--set', self.s, '--backup', self.b, '--dry-run'],
                            ['make2k', '--backup', self.b], ['report', '--livery', 'Three'], ['all', '--backup', self.b]):
            with mock.patch('sys.stderr'), self.assertRaises(SystemExit) as end:
                ts.main([what, '--aircraft', str(self.a), *map(str, rest)])
            self.assertEqual(end.exception.code, 2, what)
        self.assertEqual((self.snap(), self.b.exists()), (self.before, False))


class Rules(unittest.TestCase):
    def test_mip_rules(self):
        def halved(a, b, kind):
            return np.asarray(ts.halve(Image.fromarray(np.array([[a, b], [b, a]], np.uint8)), kind))[0, 0].tolist()
        self.assertEqual(halved((0, 0, 0), (255, 255, 255), 'colour'), [188, 188, 188], 'linear light')
        self.assertEqual(halved((0, 0, 0, 0), (255, 255, 255, 255), 'colour'), [188, 188, 188, 128], 'alpha is a number')
        self.assertEqual(halved((0, 0, 0), (255, 255, 255), 'gloss'), [128, 128, 128], 'numbers')
        self.assertEqual(halved((255, 128, 128), (128, 128, 128), 'normal')[0], 218, 'a unit vector 45 degrees off')
        with self.assertRaises(ValueError):
            ts.halve(Image.new('RGB', (3, 4)), 'colour')

    def test_memory_model(self):
        self.assertEqual(ts.memory(4096, 4096, True), 22369648)
        self.assertEqual(ts.memory(2048, 2048, False), 2796216)
        self.assertEqual(ts.memory(4, 1, False), 24)

    def test_palette_and_grey_files(self):
        with tempfile.TemporaryDirectory(dir=os.environ.get('TS_TMP')) as folder:
            path = Path(folder) / 'a.png'
            for mode, extra, want in (('P', {}, 'RGB'), ('P', {'transparency': 0}, 'RGBA'), ('L', {}, 'RGB'), ('LA', {}, 'RGBA')):
                Image.new(mode, (4, 4)).save(path, **extra)
                self.assertEqual(ts.open_png(path).mode, want)

    def test_the_plugin_reads_a_texture_that_differs_in_both_sets(self):
        header = (ROOT / 'native/avionics/a380x_textures.h').read_text()
        probe = re.search(r'#define TEXSET_PROBE "(.+)"', header)[1]
        self.assertRegex(probe, r'^textures/interior/cockpit-panels/a380_cockpit_\w+_albedo\.png$')
        use = ts.Use()
        use.roles = {'colour'}
        full, small = (int(re.search(rf'#define TEXSET_{name} (\d+)', header)[1]) for name in ('FULL_WIDTH', 'SMALL_WIDTH'))
        self.assertEqual(use.small(full, full), (small, small))


if __name__ == '__main__':
    unittest.main()
