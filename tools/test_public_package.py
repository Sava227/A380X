# SPDX-License-Identifier: GPL-3.0-or-later
"""tools/public_package.py on a small made-up aircraft: what goes in, what stays out, and that nothing private gets through."""
import contextlib
import io
import json
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import aircraft_version
import avionics_provider
import public_package as package
import public_sounds
import quick_views

ACF = 'I\n1200 Version\nP _obja/0/_v10_att_file_stl {}.obj\nP _obja/0/_obj_flags 0\nP _wing/0/_afl_file_1 A380xR.afl\n'
OBJ = 'A\n800\nOBJ\n\nTEXTURE ../textures/exterior/{0}.png\nTEXTURE_LIT ../textures/exterior/{0}_lit.png\nPOINT_COUNTS 1 0 0 1\nVT 0 0 0\nIDX 0\n'
FAT = b'\xca\xfe\xba\xbe' + struct.pack('>I', 2) + b''.join(struct.pack('>5I', kind, 3, 0, 0, 14) for kind in (0x01000007, 0x0100000c))
PE = b'MZ' + b'\0' * 58 + struct.pack('<I', 64) + b'PE\0\0\x64\x86'
LIVERY = package.LIVERIES[0]


def png(*texts: tuple[bytes, bytes], samples: bytes = b'\0\0') -> bytes:
    parts = [(b'IHDR', struct.pack('>2I5B', 1, 1, 8, 0, 0, 0, 0)), *texts, (b'IDAT', zlib.compress(samples)), (b'IEND', b'')]
    return b'\x89PNG\r\n\x1a\n' + b''.join(struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d)) for k, d in parts)


class Folder(unittest.TestCase):
    """An aircraft with every file that has to be there, and some that must not go out"""
    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix='public package ')
        self.addCleanup(folder.cleanup)
        self.top = Path(folder.name)
        self.root, self.new = self.top / 'assembled', self.top / 'out' / package.NAME
        mark = aircraft_version.MARK + aircraft_version.version().encode()
        for name in package.required():
            self.put(name, (FAT if '/mac_x64/' in name else PE) + mark if package.PROGRAM.search(name) else b'text of ' + name.encode())
        for acf, body in zip(package.ACF, ('body', 'body_closed')):
            self.put(acf, ACF.format(body))
            self.put(f'X-Camera_{acf[:-4]}.csv', 'Category,Name\n' + ''.join(f'Cockpit,{view[1]},1\n' for view in quick_views.VIEWS))
            self.put(f'objects/{body}.obj', OBJ.format('image'))
        self.put('airfoils/A380xR.afl', 'I')
        self.put('objects/ground/a380x_gse_tug.obj', OBJ.format('tug').replace('../textures/exterior', '..').replace('_lit', ''))
        self.put('objects/tug.png', png())
        for name in ('image', 'image_lit', 'wings/image-011'):
            self.put(f'textures/exterior/{name}.png', png())
        report = package.AVIONICS + 'build-report.json'
        self.put(report, '{"run": ["/var/folders/ab/xyz0/T/tmp123"]}')
        self.put(str(avionics_provider.MANIFEST), json.dumps({'files': [{'path': report, 'sha256': 'old'}]}))
        for system in ('mac_x64', 'win_x64'):
            self.put(f'{package.AVIONICS}{system}/xp-kit/mfd.html', '  // ../../Users/somebody/Downloads/kit-12/xp-kit/src/Widget.ts\n<html>')
        for livery in (*package.LIVERIES, 'A private one'):
            self.put(f'liveries/{livery}/textures/exterior/image.png', png())
            self.put(f'liveries/{livery}/records.json', '{"from": "/Users/somebody/x"}')
        self.put(f'liveries/{LIVERY}/textures/exterior/wings/image-011.png', png())
        for name in ('A380X-XP12_prefs.txt', 'fmod/Master Bank.bank', 'plugins/A380XWasm/mac_x64/A380XWasm.xpl', 'objects/.DS_Store',
                     package.AVIONICS + 'mac_x64/display-host.log', package.AVIONICS + 'sounds/fbw/one.wav', 'build-manifest.json',
                     'objects/ground/jetway_1_ALB.dds', 'fcu-calibration.ini', 'README.txt', 'plugins/A380XAFS/gains.ini'):
            self.put(name, 'the owner\'s own')
        self.patch(package.validate_aircraft, 'validate', lambda root: {'errors': []})
        self.patch(public_sounds, 'problems', lambda root, source: [])
        self.patch(package, 'of_this_computer', lambda near: {b'somebody': 'a name'})
        run = subprocess.run
        self.patch(package.subprocess, 'run', lambda args, **more: run(['/usr/bin/true'] if 'codesign' in args[0] else args, **more))

    def patch(self, *what):
        patcher = mock.patch.object(*what)
        patcher.start()
        self.addCleanup(patcher.stop)

    def put(self, name, data, root=None):
        path = (root or self.root) / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes) else data.encode())
        return path

    def quiet(self, call, *args, **more):
        self.said = io.StringIO()
        with contextlib.redirect_stdout(self.said):
            return call(*args, **more)

    def make(self, **more):
        self.new.parent.mkdir(exist_ok=True)
        return self.quiet(package.make, self.root, self.new, **more)

    def check(self):
        return self.quiet(package.problems, self.new)


class Package(Folder):
    def test_only_what_belongs_in(self):
        self.assertEqual(self.make(), [])
        names = package.files(self.new)
        self.assertEqual(set(package.required()) - set(names), set())
        for part in ('Wasm', 'fmod', 'DS_Store', '.log', '/fbw/', 'private', 'jetway', 'build-manifest', 'gains', 'image-011', 'records'):
            self.assertEqual([name for name in names if part in name], [], part)
        for name in ('objects/body.obj', 'textures/exterior/image_lit.png', 'objects/tug.png', f'liveries/{LIVERY}/textures/exterior/image.png'):
            self.assertIn(name, names)
        self.assertNotIn(b'own', (self.new / 'fcu-calibration.ini').read_bytes().split(b'\n')[0])
        self.assertEqual((self.new / 'README.txt').read_bytes(), (package.SOURCE / 'docs/aircraft/README.txt').read_bytes())
        self.assertIn(b'WrighterLights', (self.new / 'liveries/Thai Airways HS-TUA/README.txt').read_bytes())
        self.assertEqual(os.listdir(self.new.parent), [package.NAME])                   # no half-made folder beside it
        self.assertIn('the owner\'s own', (self.root / 'README.txt').read_text())       # the assembled aircraft stays as it was

    def test_preferences_hold_the_views_and_nothing_else(self):
        self.make()
        for name in package.PREFS:
            text = (self.new / name).read_text()
            self.assertEqual(quick_views.missing(text), [])
            self.assertEqual(re.sub(r'(?m)^_iql_\S+ \S+\n', '', text), quick_views.EMPTY)

    def test_the_version_stands_in_the_licence_text(self):
        self.make()
        text = (self.new / 'licenses/ATTRIBUTION.md').read_text(encoding='utf-8')
        self.assertIn(f'This is version {aircraft_version.version()}.', text)
        self.assertNotIn('@', text)

    def test_an_unknown_file_stops_the_tool(self):
        self.put('plugins/A380XAvionics/new_thing.dll', 'x')
        self.put('textures/exterior/never_seen.png', png())
        self.put(f'liveries/{LIVERY}/textures/exterior/mistyped.png', png())
        said = self.make()
        self.assertEqual(len(said), 3)
        self.assertIn('plugins/A380XAvionics/new_thing.dll: nobody has decided', '\n'.join(said))
        self.assertEqual(os.listdir(self.new.parent), [])

    def test_missing_files_are_named(self):
        for name in ('textures/exterior/image_lit.png', package.AVIONICS + 'mac_x64/xp-kit/pfd.html', 'objects/body_closed.obj', 'airfoils/A380xR.afl'):
            (self.root / name).unlink()
        said = '\n'.join(self.make())
        for text in ('image_lit.png: is missing, but objects/body.obj needs it', 'pfd.html: is missing', 'body_closed.obj: is missing, but',
                     'A380xR.afl: is missing, but A380X-XP12.acf'):
            self.assertIn(text, said)
        self.assertFalse(self.new.exists())

    def test_a_dds_file_serves_for_a_png(self):
        (self.root / 'textures/exterior/image.png').rename(self.root / 'textures/exterior/image.dds')
        self.assertEqual(self.make(), [])
        self.assertTrue((self.new / 'textures/exterior/image.dds').is_file())

    def test_pictures_of_the_players_own_x_plane_may_be_missing(self):
        self.put('objects/ground/a380x_upper_bridge_s0.obj', 'A\n800\nOBJ\n\nTEXTURE jetway_1_ALB.png\nTEXTURE_NORMAL 1 jetway_2_NML.png\n')
        self.assertEqual(self.make(), [])

    def test_extra_pictures_of_the_liveries(self):
        extra = self.top / 'extra'
        for name in ('Preview.png', 'README.txt', 'records.json'):
            self.put(f'liveries/{LIVERY}/{name}', png() if name[0] == 'P' else 'old text', extra)
        self.assertEqual(self.make(extra=extra), [])
        there = os.listdir(self.new / 'liveries' / LIVERY)
        self.assertIn('Preview.png', there)
        self.assertNotIn('records.json', there)
        self.assertIn('Painter:', (self.new / 'liveries' / LIVERY / 'README.txt').read_text())

    def test_a_livery_without_the_painters_name_is_refused(self):
        self.make()
        (self.new / 'liveries' / LIVERY / 'README.txt').unlink()
        self.assertIn(f'files: liveries/{LIVERY}/README.txt: is missing', self.check())

    def test_after_a_flight_with_the_public_folder(self):
        self.make()
        self.put(package.PREFS[0], 'I\n10 Version\n_hobs_time 3\n', self.new)
        self.put(package.AVIONICS + 'mac_x64/display-host.log', 'started', self.new)
        said = '\n'.join(self.check())
        self.assertIn('_prefs.txt: another text', said)
        self.assertIn('display-host.log: does not belong in', said)

    def test_paths_of_the_build_are_cut_out(self):
        self.make()
        for system in ('mac_x64', 'win_x64'):
            self.assertEqual((self.new / package.AVIONICS / system / 'xp-kit/mfd.html').read_text(), '  // xp-kit/src/Widget.ts\n<html>')
        report = package.AVIONICS + 'build-report.json'
        self.assertNotIn('folders', (self.new / report).read_text())
        rows = json.loads((self.new / avionics_provider.MANIFEST).read_text())['files']
        self.assertEqual([row['sha256'] for row in rows if row['path'] == report], [avionics_provider.digest(self.new / report)])

    def test_links_write_protection_and_the_marks_of_a_download(self):
        page = self.root / package.AVIONICS / 'mac_x64/xp-kit/pfd.html'
        page.chmod(0o444)
        program = self.root / package.AVIONICS / 'mac_x64/A380XDisplayHost'
        program.chmod(0o644)
        if sys.platform == 'darwin':
            subprocess.run(['/usr/bin/xattr', '-w', 'com.apple.quarantine', '0081;0;x;', str(program)], check=True)
        self.assertEqual(self.make(), [])
        self.assertTrue((self.new / program.relative_to(self.root)).stat().st_mode & 0o111)
        if sys.platform == 'darwin':
            subprocess.run(['/usr/bin/xattr', '-w', 'com.apple.quarantine', '0081;0;x;', str(self.new / 'README.txt')], check=True)
            self.assertIn('attributes: README.txt: has the attribute com.apple.quarantine', self.check())
        (self.root / 'textures/exterior/image.png').unlink()
        (self.root / 'textures/exterior/image.png').symlink_to('image_lit.png')
        shutil.rmtree(self.new)
        self.assertEqual(self.make(), ['textures/exterior/image.png: a link, not a file'])

    def test_programs(self):
        self.make()
        place = package.AVIONICS + 'mac_x64/A380XAvionics.xpl'
        mark = aircraft_version.MARK + aircraft_version.version().encode()
        self.put(place, FAT[:28] + b'\0' * 20 + mark, self.new)
        self.put('plugins/A380XOIT/win_x64/A380XOIT.xpl', mark, self.new)
        self.put('plugins/A380XTrim/win_x64/A380XTrim.xpl', PE + aircraft_version.MARK + b'9.9', self.new)
        said = '\n'.join(self.check())
        for text in ('A380XAvionics.xpl: not for both kinds of Mac', 'A380XOIT.xpl: not a program for 64-bit Windows', 'do not have one version'):
            self.assertIn(text, said)

    def test_programs_of_another_source_tree(self):
        self.make()
        for path in self.new.rglob('*'):
            if path.is_file() and package.PROGRAM.search(path.as_posix()):
                path.write_bytes((FAT if '/mac_x64/' in path.as_posix() else PE) + aircraft_version.MARK + b'0.1')
        self.assertIn('version 0.1, the source tree is', '\n'.join(self.check()))

    def test_differences_from_a_list(self):
        self.make()
        lines = package.compare(['output/A380X-XP12/README.txt', 'output/A380X-XP12/fmod/Master Bank.bank', 'output/A380X-XP12/airfoils/old.afl'], self.new)
        self.assertIn('- fmod/Master Bank.bank\tLaminar\'s sound bank; the installer copies it from the player\'s own X-Plane', lines)
        self.assertIn('- airfoils/old.afl\tnot in the assembled aircraft', lines)
        self.assertIn('+ objects/body.obj\tshown by A380X-XP12.acf', lines)
        self.assertFalse([line for line in lines if 'README.txt' in line and 'liveries' not in line])

    def test_command_line(self):
        self.assertEqual(self.quiet(package.main, [str(self.root), str(self.new)]), 0)
        self.assertRegex(self.said.getvalue(), r'A380X-XP12: \d+ files, \d+ MB; the zip will have about \d+ MB(?s:.*)zip -r -X -q A380X-XP12\.zip')
        self.assertEqual(self.quiet(package.main, ['--check', str(self.new)]), 0)
        for wrong in ([str(self.root), str(self.new)], [str(self.root), str(self.top / 'A380')], [str(self.top), str(self.new)]):
            with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                package.main(wrong)


class Private(unittest.TestCase):
    """The search for names, folders and codes, file by file"""
    def look(self, name, data, words=None):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, name)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data if isinstance(data, bytes) else data.encode())
            return package.private(Path(folder), words or {})

    def test_home_folders(self):
        for text in ('/Users/anna/x', '../../Users/anna/x', r'C:\Users\Anna\x', r'"C:\\Users\\Anna\\x"', 'c:/Users/anna', '/home/anna/x',
                     '/var/folders/ab/xyz12/T/x', '/Volumes/Annas Disk/x'):
            self.assertEqual(len(self.look('a.txt', text)), 1, text)
            self.assertEqual(len(self.look('a.exe', b'\1\2' + text.encode('utf-16-le') + b'\3')), 1, text)
        for text in ('/Users/Shared/x', r'C:\Users\Public\x', '/api/users/12', '/Volumes/%s', 'the Users/groups page', '/home/%s/'):
            self.assertEqual(self.look('a.txt', text), [], text)

    def test_inside_pictures_recordings_and_archives(self):
        self.assertEqual(len(self.look('a.png', png((b'tEXt', b'Source\0/Users/anna/a.psd')))), 1)
        self.assertEqual(len(self.look('a.png', png((b'zTXt', b'Source\0\0' + zlib.compress(b'/Users/anna/a.psd'))))), 1)
        wav = b'RIFF\0\0\0\0WAVEdata' + struct.pack('<I', 14) + b'/Users/anna/x ' + b'LIST' + struct.pack('<I', 12)
        self.assertEqual(self.look('a.wav', wav + b'INFOIART....'), [])
        self.assertEqual(len(self.look('a.wav', wav + b'/Users/anna/')), 1)
        archive = io.BytesIO()
        with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as file:
            file.writestr('part.pyc', b'\0' * 99 + b'/Users/anna/part.py')
        self.assertEqual(len(self.look('a.zip', archive.getvalue())), 1)

    def test_names_of_the_computer(self):
        words = {b'anna': 'a name'}
        self.assertEqual(self.look('a.txt', 'made by anna.', words), ['a.txt: a name'])
        self.assertEqual(self.look('anna/a.txt', 'nothing', words), ['anna/a.txt: a name'])
        self.assertEqual(self.look('a.txt', 'github.com/anna227 Susanna annas', words), [])

    def test_mail_addresses(self):
        self.assertEqual(self.look('a.txt', 'anna.b@example.org or anna@mail.example.com'), ['a.txt: a mail address, 2 times'])
        self.assertEqual(self.look('a.html', '@media (x) { a@b } @scope/part@1.2.3'), [])
        self.assertEqual(self.look('licenses/a.txt', 'anna@example.org'), [])

    def test_numbers_and_codes(self):
        for text in ('SimBrief ID: 123456', '{"simbriefId":"1234567"}', 'https://www.simbrief.com/api/xml.fetcher.php?userid=123456',
                     'code_hoppie Ab12Cd34Ef', 'pilot_id 12345', 'connect.html?logon=Ab12Cd34'):
            self.assertEqual(self.look('a.txt', text), ['a.txt: a SimBrief number or logon code'], text)
        for text in ('SimBrief number', 'code_hoppie %s', 'No logon code is saved', 'logon=%s', 'simbrief #00FF00'):
            self.assertEqual(self.look('a.txt', text), [], text)
        self.assertEqual(self.look('a.txt', '-----BEGIN RSA PRIVATE KEY-----\nMII'), ['a.txt: a secret key'])

    def test_picture_data_is_not_taken_for_words(self):
        self.assertEqual(self.look('a.png', png(samples=random.Random(1).randbytes(1 << 20)), {b'xy': 'a name'}), [])

    def test_codes_of_this_computer(self):
        with tempfile.TemporaryDirectory() as folder:
            settings = Path(folder, 'Output/preferences')
            settings.mkdir(parents=True)
            Path(folder, 'Resources/plugins').mkdir(parents=True)
            (settings / 'A380X-XP12_simbrief.prf').write_text('pilot_id 7654321\n')
            (settings / 'A380X-XP12_acars.prf').write_text('provider hoppie\ncode_hoppie Qw12Er34\n')
            (settings / 'A380X-XP12_flypad.prf').write_text('# flyPad\nCONFIG_OVERRIDE_SIMBRIEF_USERID 7654322\nCONFIG_BRIGHT 80000\n')
            found = package.of_this_computer(Path(folder, 'Output/x/y'))
        codes = {word for word, what in found.items() if 'settings' in what}
        self.assertEqual(codes, {b'7654321', b'Qw12Er34', b'7654322'})


class Names(unittest.TestCase):
    def test_names_for_windows(self):
        for name in ('a/con.txt', 'NUL', 'com1.obj', 'a./b', 'a /b', 'b ', 'x:y', 'what?.png', 'caf\u00e9.txt', 'a/' + 'x' * 190):
            self.assertEqual(len(package.bad_names([name])), 1, name)
        self.assertEqual(package.bad_names(['cockpit/-PANELS-/Panel.png', 'a (b)/NACA 0009 (x).afl', 'console.txt', '.hidden']), [])
        self.assertIn('only in capital letters', package.bad_names(['a/B.png', 'a/b.png'])[0])
        self.assertIn('only in capital letters', package.bad_names(['A/b.png', 'a/c.png'])[0])

    def test_patterns(self):
        self.assertEqual(package.expand('a{1,2{x,y}}b'), ['a1b', 'a2xb', 'a1b', 'a2yb'])
        self.assertTrue(package.matcher('a/*.c')('a/b.c') and package.matcher('a/**')('a/b/c') and package.matcher('**/x')('a/b/x'))
        self.assertFalse(package.matcher('a/*.c')('a/b/c.c'))

    def test_the_tables_fit_together(self):
        for name in package.required():
            self.assertTrue(package.decide(name, {})[0], name)
        for name in (*package.FROM_SOURCE, *package.PREFS):
            self.assertFalse(package.decide(name, {})[0], name)
        for name in package.FROM_SOURCE.values():
            self.assertTrue((package.SOURCE / name).is_file(), name)

    @unittest.skipUnless(sys.platform == 'darwin' and shutil.which('clang'), 'needs a Mac')
    def test_a_broken_signature_is_found(self):
        with tempfile.TemporaryDirectory() as folder:
            place = Path(folder, 'plugins/x/mac_x64/x.xpl')
            place.parent.mkdir(parents=True)
            subprocess.run(['clang', '-arch', 'x86_64', '-arch', 'arm64', '-dynamiclib', '-x', 'c', '-', '-o', str(place)], input=b'int one(void){return 1;}', check=True)
            subprocess.run(['codesign', '-f', '-s', '-', str(place)], check=True, capture_output=True)
            find = lambda: [text for text in package.programs(Path(folder), package.SOURCE) if 'signature' in text]
            self.assertEqual(find(), [])
            data = bytearray(place.read_bytes())
            data[struct.unpack('>I', data[16:20])[0] + 600] ^= 1
            place.write_bytes(data)
            self.assertEqual(len(find()), 1)


if __name__ == '__main__':
    unittest.main()
