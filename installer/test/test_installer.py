"""The installer engine against a GitHub made of files (mock_http.c): no network. build.sh compiles and runs it:
    python3 test_installer.py <command line tool built with the mock>        TS_TMP: where the test folders go
"""
import contextlib
import hashlib
import io
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
import make_release_packs as mrp                                     # the packs of these tests are made by the real tool

EXE = Path(sys.argv.pop(1)).resolve()
FULL, SMALL = 'output/A380X-XP12', 'output/A380X-XP12-2K'
REPO = 'Sava227/A380X'
LFS = ('textures/', 'liveries/', 'plugins/', 'objects/')
FCU, DOORS = 'fcu-calibration.ini', 'plugins/A380XDoors/door_timing.ini'
PREFS, SECOND, CAMERAS = 'A380X-XP12_prefs.txt', 'A380X-XP12_NoCabin_prefs.txt', 'X-Camera_A380X-XP12.csv'
FBW, SCRIPT = 'plugins/A380XAvionics/sounds/fbw/events.txt', 'sounds/extra/A380X_fbw_sounds.lua'
RUN = 9000                                                             # A3I_RUN of this build: the longest request for several files of a pack


def blob(data):
    return hashlib.sha1(b'blob %d\0' % len(data) + data).hexdigest()


def pointer(data):
    return f'version https://git-lfs.github.com/spec/v1\noid sha256:{hashlib.sha256(data).hexdigest()}\nsize {len(data)}\n'.encode()


class Case(unittest.TestCase):
    def setUp(self):
        self.t = Path(tempfile.mkdtemp(dir=os.environ.get('TS_TMP')))
        self.addCleanup(shutil.rmtree, self.t)
        self.web, self.xp = self.t / 'web', self.t / 'X-Plane 12'
        self.a = self.xp / 'Aircraft/A380X-XP12'
        (self.xp / 'Aircraft').mkdir(parents=True)
        (self.xp / 'Resources').mkdir()
        self.full = {'A380X-XP12.acf': b'acf', FCU: b'idle=0.01\n', DOORS: b'main_deck = 8\n', 'plugins/p.xpl': b'P' * 50,
                     'textures/a.png': b'A' * 4000, 'textures/b.png': b'B' * 100,
                     'liveries/One/textures/a.png': b'O' * 4000, 'liveries/Two two/textures/a.png': b'T' * 4000}
        self.small = {'textures/a.png': b'a' * 900, 'liveries/One/textures/a.png': b'o' * 900,
                      'liveries/Two two/textures/a.png': b't' * 900, 'textures/ghost.png': b'g', 'sources.json': b'{}'}
        self.env = dict(os.environ, A3I_MOCK=str(self.web), A3I_MOCK_LOG=str(self.t / 'log'), A3I_MOCK_CACHE=str(self.t / 'cache'))
        self.executable, self.index = set(), self.t / 'packs.txt'
        self.publish('1' * 40)

    def put(self, address, data):
        path = self.web / address
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def publish(self, commit, small=True):
        self.commit = commit
        self.put(f'github.com/{REPO}.git/info/refs', b'001e# service\n0000003f' + commit.encode() + b' refs/heads/main\n0000')
        for folder, files in ((FULL, self.full), (SMALL, self.small if small else {})):
            tree = []
            for name, data in files.items():
                git = data
                if name.startswith(LFS):
                    git = pointer(data)
                    self.put(self.media(name, folder), data)
                self.put(self.raw(name, folder), git)
                tree.append({'path': name, 'mode': '100755' if name in self.executable else '100644', 'type': 'blob', 'sha': blob(git), 'size': len(git)})
            if files:
                self.put(self.tree(folder), json.dumps({'sha': 'x', 'tree': tree, 'truncated': False}).encode())
        if self.index.exists():
            self.put(self.raw('packs.txt', 'installer'), self.index.read_bytes())

    def media(self, name, folder=FULL):
        return f'media.githubusercontent.com/media/{REPO}/{self.commit}/{folder}/{name}'

    def raw(self, name, folder=FULL):
        return f'raw.githubusercontent.com/{REPO}/{self.commit}/{folder}/{name}'

    def answer(self, address, *lines):
        """What the server does instead of giving the file (mock_http.c), request by request; none: the file again"""
        script = self.web / (address + '.answers')
        script.unlink(missing_ok=True)
        if lines:
            self.put(address + '.answers', '\n'.join(lines).encode())

    def pack(self, number=1, tag='v1'):
        return f'github.com/{REPO}/releases/download/{tag}/a380x-files-{number}.pack'

    def release(self, tag='v1', *args, but=()):
        """The packs of the present files, made by the maintainer's tool; publish() puts its list into the repository."""
        folders = self.t / 'public', self.t / 'public-2k'
        for folder, files in zip(folders, (self.full, self.small)):
            shutil.rmtree(folder, ignore_errors=True)
            for name, data in files.items():
                if name in self.full and name not in but:
                    (folder / name).parent.mkdir(parents=True, exist_ok=True)
                    (folder / name).write_bytes(data)
        out = self.web / f'github.com/{REPO}/releases/download/{tag}'
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(mrp.main(['make', '--aircraft', str(folders[0]), '--small', str(folders[1]), '--index', str(self.index), '--tag', tag,
                                       '--out', str(out), *args]), 0)

    def tree(self, folder):
        return f'api.github.com/repos/{REPO}/git/trees/{self.commit}:{folder}'

    def install(self, *args, mode='update', fails=False, cancel_at=None):
        """self.got: what was downloaded from Git LFS, self.packed: the bytes asked for in each pack, self.asked: every address,
        self.paused: seconds; returns the log. cancel_at: presses Cancel when this is in the log of the requests."""
        log = self.t / 'log'
        log.write_text('')
        run = subprocess.Popen([EXE, '--install', self.xp, '--mode', mode, *args], env=self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        while cancel_at and cancel_at not in log.read_text() and run.poll() is None:
            time.sleep(0.002)
        if cancel_at:
            run.send_signal(signal.SIGINT)
        said = run.communicate()[0]
        self.assertEqual(run.returncode != 0, fails, said)
        self.assertEqual([p for p in self.a.rglob('*.a380x-part')] + [p for p in self.a.rglob('*.part')], [], 'no half files')
        lines = log.read_text().splitlines()
        self.asked = [a for a in lines if not a.startswith(('pause', 'stalled'))]
        self.paused = sum(int(a[6:]) for a in lines if a.startswith('pause')) / 1000
        self.got = sorted(a.split(f'/{self.commit}/')[1] for a in self.asked if a.startswith('media.'))
        self.packed = {}
        for a in self.asked:
            if '/releases/download/' in a:
                address, part = a.split(' ')
                self.packed.setdefault(address.split('/releases/download/')[1], []).append(tuple(map(int, part.split('-'))))
        return said

    def check(self):
        """what the window shows when the installer is opened"""
        return subprocess.run([EXE, '--check', self.xp], env=self.env, capture_output=True, text=True).stdout

    def marker(self):
        return (self.a / 'A380X-installer.txt').read_text()

    def has(self, small, without='-'):
        for name, data in self.full.items():
            if name.startswith(without):
                self.assertFalse((self.a / name).exists(), name)
            else:
                self.assertEqual((self.a / name).read_bytes(), self.small.get(name, data) if small else data, name)
        for name in ('textures/ghost.png', 'sources.json'):
            self.assertFalse((self.a / name).exists(), name)
        self.assertEqual('\ntextures 2k\n' in self.marker(), small)

    # ---- the texture choice
    def test_switching(self):
        self.install()
        self.has(small=False)
        self.assertFalse([a for a in self.asked if SMALL in a], 'full size never asks for the 2K folder')
        self.install('--textures', '2k')
        self.has(small=True)
        self.assertEqual(len(self.got), 3)
        self.install()
        self.has(small=True)
        self.assertEqual(self.got, [], 'the choice stays, nothing is downloaded again')
        self.assertIn(' textures 2k\n', self.check())
        self.install(mode='repair')
        self.has(small=True)
        self.assertEqual(self.got, [])
        (self.a / 'textures/a.png').write_bytes(b'broken')
        self.install(mode='repair')
        self.has(small=True)
        self.assertEqual(self.got, [SMALL + '/textures/a.png'])
        self.install('--textures', 'full')
        self.has(small=False)
        self.assertEqual(len(self.got), 3)

    def test_new_install_and_update(self):
        self.install('--textures', '2k')
        self.has(small=True)
        self.assertNotIn(FULL + '/textures/a.png', self.got, 'the full file is never downloaded')
        self.full['textures/a.png'], self.small['textures/a.png'] = b'N' * 4100, b'n' * 910
        self.publish('2' * 40)
        self.install()
        self.has(small=True)
        self.assertEqual(self.got, [SMALL + '/textures/a.png'])

    def test_liveries_and_uninstall(self):
        self.install('--textures', '2k', '--exclude', 'Two two')
        self.has(small=True, without='liveries/Two two')
        self.install(mode='uninstall')
        self.assertFalse(self.a.exists())

    def test_version_without_a_2k_folder(self):
        self.install('--textures', '2k')
        self.publish('2' * 40, small=False)
        self.assertIn('This version has no 2K textures: full size is installed', self.install())
        self.assertEqual((self.a / 'textures/a.png').read_bytes(), self.full['textures/a.png'])
        self.assertIn('\ntextures 2k\n', self.marker(), 'the wish is kept')
        self.publish('3' * 40)
        self.install()
        self.has(small=True)

    def test_the_2k_list_cannot_be_read(self):
        self.install()
        for status, text in (('500', 'Cannot read the list of 2K textures from GitHub: HTTP 500.'), ('403', 'Try again in an hour.')):
            self.answer(self.tree(SMALL), f'*status {status}')
            self.assertIn(text, self.install('--textures', '2k', fails=True))
            self.has(small=False)

    def lose(self, name):
        """The download breaks off at this 2K file. Returns the way back."""
        lost = self.web / self.media(name, SMALL)
        data = lost.read_bytes()
        lost.unlink()
        return lambda: lost.write_bytes(data)

    def test_a_first_install_that_breaks_off_goes_on_with_the_same_choices(self):
        found = self.lose('textures/a.png')
        self.install('--textures', '2k', '--exclude', 'Two two', fails=True)
        self.assertRegex(self.check(), r'^state 1 .* complete 0 .* textures 2k\n')
        found()
        self.install()
        self.has(small=True, without='liveries/Two two')
        self.assertFalse([a for a in self.got if a.startswith(FULL + '/textures/a.png')])
        self.assertFalse([a for a in self.asked if a.startswith('raw.') and not a.endswith('/packs.txt')], 'and asks for nothing it knows already')

    def test_a_first_install_that_never_began_leaves_nothing(self):
        for address in (self.tree(SMALL), self.tree(FULL), f'github.com/{REPO}.git/info/refs', self.raw('plugins/p.xpl')):
            self.answer(address, '*status 403')
            shutil.rmtree(self.t / 'cache', ignore_errors=True)
            self.install('--textures', '2k', fails=True)
            self.assertFalse(self.a.exists(), address)
            self.assertTrue(self.check().startswith('state 0 '), 'the window asks for the textures again')
            self.answer(address)

    def test_a_switch_that_fails_halfway(self):
        self.install()
        found = self.lose('liveries/Two two/textures/a.png')

        def exchanged():
            return sum((self.a / name).read_bytes() == small for name, small in self.small.items() if name in self.full)
        self.install('--textures', '2k', fails=True)
        self.assertRegex(self.check(), r' complete 0 .* textures 2k\n', 'not up to date')
        self.assertEqual((self.a / 'liveries/Two two/textures/a.png').read_bytes(), self.full['liveries/Two two/textures/a.png'],
                         'a failed file leaves the old one')
        done = exchanged()
        self.install('--textures', 'full')
        self.has(small=False)
        self.assertEqual(len(self.got), done, 'back to full size: only what was exchanged')
        self.install('--textures', '2k', fails=True)
        done = exchanged()
        found()
        self.install()
        self.has(small=True)
        self.assertEqual(len(self.got), 3 - done, 'going on: only what is missing')

    # ---- settings the user has edited
    def edit(self, fcu=b'idle=0.02\n', doors=b'main_deck = 12 \n'):
        self.mine = {FCU: fcu, DOORS: doors}
        for name, data in self.mine.items():
            (self.a / name).write_bytes(data)

    def kept(self, *args, **options):
        out = self.install(*args, **options)
        for name, data in self.mine.items():
            self.assertEqual((self.a / name).read_bytes(), data, name)
            self.assertIn(f'Kept your {name} (delete it and press Update to get the original)', out)
        return out

    def test_edited_settings_stay(self):
        self.install()
        self.edit()
        self.kept()
        self.kept(mode='repair')
        self.kept('--textures', '2k')
        self.full[FCU], self.full[DOORS] = b'idle=0.03\nnew=1\n', b'main_deck = 9\n'
        self.publish('2' * 40)
        self.kept()
        self.assertIn(blob(self.full[FCU]), self.marker(), 'the marker holds what GitHub delivers, not what the user wrote')
        self.assertIn(hashlib.sha256(self.full[DOORS]).hexdigest(), self.marker())
        self.kept()
        self.full[DOORS] = b'main_deck = 10\n'
        self.publish('3' * 40)
        self.kept()
        for name in self.mine:
            (self.a / name).unlink()
        self.assertNotIn('Kept', self.install())
        self.has(small=True)

    def test_settings_that_were_not_edited_are_updated(self):
        self.install()
        self.full[FCU], self.full[DOORS] = b'idle=0.03\n', b'main_deck = 9\n'       # the same sizes
        self.publish('2' * 40)
        self.assertNotIn('Kept', self.install())
        self.has(small=False)
        for mode in ('repair', 'update'):
            self.assertNotIn('Kept', self.install(mode=mode))

    def test_reinstall_brings_the_original_settings(self):
        self.install()
        self.edit()
        self.assertNotIn('Kept', self.install(mode='reinstall'))
        self.has(small=False)

    def test_an_empty_setting_is_a_damaged_one(self):
        self.install()
        self.edit(b'', b'')
        self.assertNotIn('Kept', self.install(mode='repair'))
        self.has(small=False)

    def test_settings_of_an_aircraft_installed_by_hand(self):
        for name, data in self.full.items():
            (self.a / name).parent.mkdir(parents=True, exist_ok=True)
            (self.a / name).write_bytes(data)
        self.edit(doors=self.full[DOORS])
        out = self.install()
        self.assertEqual((self.a / FCU).read_bytes(), self.mine[FCU])
        self.assertIn('Kept your ' + FCU, out)
        self.assertNotIn('Kept your ' + DOORS, out, 'as on GitHub')
        self.assertIn('Kept your ' + FCU, self.install(mode='repair'))

    def test_cameras_of_the_pilot_stay(self):
        self.full[CAMERAS] = b'one view'
        self.publish('2' * 40)
        self.install()
        self.full[CAMERAS] = b'sixteen views'
        self.publish('3' * 40)
        self.assertNotIn('Kept', self.install())
        self.has(small=False)
        (self.a / CAMERAS).write_bytes(b'views of the pilot')
        self.full[CAMERAS] = b'seventeen views'
        self.publish('4' * 40)
        self.assertIn('Kept your ' + CAMERAS, self.install())
        self.assertEqual((self.a / CAMERAS).read_bytes(), b'views of the pilot')

    # ---- the ready cockpit views, in X-Plane's own file
    FLOWN = b'I\n10 Version\n_hobs_time 99.0\n%s_livery_req 5\n'

    def views(self, name, before):
        """the numbers of the views in the file; everything that was in it before has to be there still"""
        now, blocks = (self.a / name).read_bytes(), {}
        self.assertEqual(now.count(b'\r\n'), now.count(b'\n') if b'\r\n' in before else 0, 'one kind of line end')
        for line in re.findall(rb'_iql_\w+?_\d+ [^\r\n]*\r?\n', now):
            blocks.setdefault(int(re.match(rb'_iql_\w+?_(\d+) ', line)[1]), []).append(line)
        for lines in blocks.values():
            self.assertEqual(len(lines), 12)
            if b''.join(lines) not in before:
                now = now.replace(b''.join(lines), b'')
        self.assertEqual(now, before)
        return sorted(blocks)

    def test_views_are_added_once(self):
        self.full[PREFS] = self.full[SECOND] = self.FLOWN % b''
        self.publish('2' * 40)
        self.assertIn('Added 16 cockpit views (number pad 0 to 9). Views of your own stay.', self.install())
        mine = (self.FLOWN % b'').replace(b'99.0', b'123.5')                    # X-Plane has written it since
        for name, data in ((PREFS, mine), (SECOND, mine.replace(b'\n', b'\r\n'))):
            (self.a / name).write_bytes(data)
        self.full[PREFS] = self.full[SECOND] = b'I\n10 Version\n_hobs_time 0.0\n'
        self.publish('3' * 40)
        self.assertIn('Added 16 cockpit views', self.install())
        self.assertEqual(self.views(PREFS, mine), list(range(16)))
        self.assertEqual(self.views(SECOND, mine.replace(b'\n', b'\r\n')), list(range(16)))
        done = (self.a / PREFS).read_bytes()
        for mode in ('update', 'repair', 'reinstall'):
            self.assertNotIn('cockpit views', self.install(mode=mode))
            self.assertEqual((self.a / PREFS).read_bytes(), done)
        self.assertEqual(sorted(p.name for p in self.a.glob('*_prefs*')), [SECOND, PREFS])
        self.install(mode='uninstall')
        self.assertFalse(self.a.exists())

    def test_views_of_the_pilot_stay(self):
        def own(*numbers):
            return b''.join(b'_iql_view_type_%d v_3dc\n' % n + b'_iql_pe_x_%d 7.5\n' % n * 11 for n in numbers)
        self.install()
        for numbers, message in (((3, 10, 17), 'Added 14 cockpit views'), (range(1, 16), 'Added 1 cockpit view ('), (range(16), None), (range(20), None)):
            mine = self.FLOWN % own(*numbers)
            (self.a / PREFS).write_bytes(mine)
            out = self.install()
            self.assertEqual(self.views(PREFS, mine), sorted({*range(16), *numbers}))
            self.assertIn(message, out) if message else self.assertNotIn('cockpit view', out)
        for other in (b'', b'no file\nof X-Plane\n', b'I\n10 Version'):
            (self.a / PREFS).write_bytes(other)
            self.assertNotIn('cockpit views', self.install())
            self.assertEqual((self.a / PREFS).read_bytes(), other)

    # ---- the packs of the releases
    def requests(self, tag='v1', number=1):
        return sorted(self.packed.get(f'{tag}/a380x-files-{number}.pack', []))

    def test_everything_from_packs(self):
        self.full['textures/twin.png'] = self.full['liveries/Two two/textures/b.png'] = self.full['textures/a.png']       # equal files: once in the pack
        self.release()
        self.publish('2' * 40)
        out = self.install()
        self.has(small=False)
        self.assertEqual(self.got, [], 'nothing from Git LFS')
        self.assertFalse([a for a in self.asked if a.startswith('raw.') and any(f'/{FULL}/{folder}' in a for folder in LFS)], 'no pointer either')
        self.assertIn('Large files: 12 KB from the release packs, 0 bytes from Git LFS', out)
        self.assertRegex(out, r'Done: 10 files downloaded \(20 KB\)')
        requests = self.requests()
        self.assertTrue(all(first <= last and last - first < RUN for first, last in requests))
        self.assertTrue(all(a[1] < b[0] for a, b in zip(requests, requests[1:])), 'no byte twice')
        self.assertEqual(sum(last - first + 1 for first, last in requests), 12164, 'and only what is needed')
        self.assertLess(len(requests), 4, 'neighbours come together')
        self.install()
        self.assertFalse(self.packed or [a for a in self.asked if a.startswith('raw.')], 'up to date: neither packs nor their list')
        self.install('--textures', '2k')
        self.has(small=True)
        self.assertEqual((self.got, sum(last - first + 1 for first, last in self.requests())), ([], 2700))
        for name in ('textures/a.png', 'textures/twin.png', 'plugins/p.xpl'):
            (self.a / name).write_bytes(b'broken')
        self.install(mode='repair')
        self.has(small=True)
        self.assertEqual((self.got, sum(last - first + 1 for first, last in self.requests())), ([], 900 + 4000 + 50))

    def test_first_install_with_2k_textures(self):
        self.release()
        self.publish('2' * 40)
        self.install('--textures', '2k', '--exclude', 'Two two')
        self.has(small=True, without='liveries/Two two')
        self.assertEqual((self.got, sum(last - first + 1 for first, last in self.requests())), ([], 900 + 900 + 14 + 50 + 100))

    def test_half_in_packs(self):
        self.release(but=('textures/a.png', 'liveries/One/textures/a.png'))
        self.publish('2' * 40)
        self.assertIn('Large files: 4 KB from the release packs, 8 KB from Git LFS', self.install())
        self.has(small=False)
        self.assertEqual(self.got, [FULL + '/liveries/One/textures/a.png', FULL + '/textures/a.png'])
        sources = [a.split('.')[0] for a in self.asked if '/releases/' in a or a.startswith('media.')]
        self.assertEqual(sources, sorted(sources), 'Git LFS comes last')

    def test_several_releases(self):
        self.release('v1', '--size', '4100')
        self.full['textures/a.png'], self.full['textures/new.png'] = b'N' * 4050, b'n' * 40
        self.release('v2')
        self.publish('2' * 40)
        self.install()
        self.has(small=False)
        self.assertEqual(self.got, [])
        self.assertEqual({name.split('/')[0] for name in self.packed}, {'v1', 'v2'})
        self.assertEqual(sum(last - first + 1 for name, parts in self.packed.items() if name.startswith('v2/') for first, last in parts), 4090)

    def test_update_without_a_new_pack(self):
        self.release()
        self.publish('2' * 40)
        self.install()
        self.full['textures/b.png'], self.full['textures/late.png'] = b'N' * 120, b'L' * 60
        self.publish('3' * 40)
        self.install()
        self.has(small=False)
        self.assertEqual(self.got, [FULL + '/textures/b.png', FULL + '/textures/late.png'])
        self.assertEqual(self.packed, {})

    def gone(self, *lines, size='4 KB'):
        """The pack cannot be had: everything that has not come from it comes from Git LFS, and one line of the log says why."""
        self.release()
        self.publish('2' * 40)
        self.answer(self.pack(), *lines)
        out = self.install()
        self.has(small=False)
        said = [line for line in out.splitlines() if 'from Git LFS' in line and 'Large files' not in line]
        self.assertEqual(len(said), 1, out)
        shutil.rmtree(self.a)
        return said[0].split('log: ')[1]

    def test_a_pack_that_cannot_be_had(self):
        for answer, why, tries in (('*status 404', 'HTTP 404', 2), ('*status 403 0 Forbidden', 'HTTP 403', 2), ('*status 503', 'HTTP 503', 5),
                                   ('*whole', 'HTTP 200, not the part that was asked for', 1), ('*total 99999', 'HTTP 206, not the part that was asked for', 1),
                                   ('*status 416', 'HTTP 416', 2), ('*status 429 301', 'HTTP 429', 1)):
            with self.subTest(answer):
                self.assertEqual(self.gone(answer), f'a380x-files-1.pack cannot be used ({why}): its files come from Git LFS')
                self.assertEqual(len(self.got), 6)
                self.assertLessEqual(len(self.requests()), 4 * tries)                 # by each of the 4 workers at most
                self.assertGreaterEqual(len(self.requests()), tries)

    def test_nothing_reaches_the_server_of_the_packs(self):
        self.release('v0', '--size', '4100')
        packs = len(mrp.read_index(self.index).packs)
        self.assertGreater(packs, 2)
        self.publish('2' * 40)
        for number in range(1, packs + 1):
            self.answer(self.pack(number, 'v0'), '*cut 0')
        out = self.install()
        self.has(small=False)
        self.assertEqual(out.count('The release packs cannot be used (connection lost): large files come from Git LFS'), 1)
        self.assertLessEqual(sum(map(len, self.packed.values())), 4 * 5, 'the other packs are not tried')

    def test_one_missing_pack_is_not_all(self):
        self.release('v1', '--size', '4100')
        self.publish('2' * 40)
        places = mrp.read_index(self.index).places
        inside = {name: places[blob(pointer(data))].pack for name, data in self.full.items() if name.startswith(LFS)}
        lost = inside['textures/a.png']
        (self.web / self.pack(lost)).unlink()
        self.install()
        self.has(small=False)
        self.assertEqual(self.got, sorted(f'{FULL}/{name}' for name, number in inside.items() if number == lost))
        self.assertLess(len(self.got), 6)

    def test_a_pack_with_wrong_bytes(self):
        self.release()
        self.publish('2' * 40)
        file = self.web / self.pack()
        file.write_bytes(file.read_bytes().replace(b'T' * 4000, b'T' * 3999 + b'?'))
        out = self.install()
        self.has(small=False)
        self.assertIn('a380x-files-1.pack cannot be used (checksum mismatch): its files come from Git LFS', out)
        self.assertIn(FULL + '/liveries/Two two/textures/a.png', self.got)
        self.assertNotIn(FULL + '/liveries/One/textures/a.png', self.got, 'what was right is not asked for again')

    def test_a_list_with_a_wrong_place(self):
        """A mistake that the maintainer's tool would find: the installer must not take one file for the other."""
        self.release()
        places = mrp.read_index(self.index).places
        a, b = (blob(pointer(self.full[name])) for name in ('textures/a.png', 'textures/b.png'))
        self.assertEqual((places[a].size, places[b].size), (4000, 100))
        line = next(line for line in self.index.read_text().splitlines() if line.startswith(b))
        self.index.write_text(self.index.read_text().replace(line, line.removesuffix(str(places[b].offset)) + str(places[a].offset)))
        self.publish('2' * 40)
        self.install()
        self.has(small=False)

    def test_a_redirect_keeps_the_range(self):
        self.release()
        self.publish('2' * 40)
        data = (self.web / self.pack()).read_bytes()
        self.put('objects.example/some/1.pack', data)
        (self.web / self.pack()).unlink()
        self.answer(self.pack(), '*to https://objects.example/some/1.pack?signature=1&expires=2')
        self.install()
        self.has(small=False)
        self.assertEqual(self.got, [])
        there = [tuple(map(int, a.split(' ')[1].split('-'))) for a in self.asked if a.startswith('objects.example/')]
        self.assertEqual(sorted(there), self.requests())

    def test_a_list_that_cannot_be_used(self):
        self.release()
        good = self.index.read_text()
        line = good.splitlines()[-1]
        last = len(good.splitlines())
        for text, why in ((good.replace('packs 1', 'packs 2', 1), 'line 1 is wrong'), ('', 'line 1 is wrong'), (pointer(b'list').decode(), 'line 1 is wrong'),
                          (good.replace(line, line[:-5] + '99999'), f'line {last} is wrong'), (good.replace(line, line.replace(line[:3], 'fff', 1)), f'line {last} is wrong'),
                          (good.replace(line, line + ' 1'), f'line {last} is wrong'), (good.replace(line, '\n' + line), f'line {last} is wrong'),
                          (good.replace('.pack ', '.pack/../ ', 1), 'line 3 is wrong'), (good.replace('release v1', 'release v 1'), 'line 2 is wrong')):
            with self.subTest(why, text=text[-60:]):
                self.index.write_text(text)
                self.publish('2' * 40)
                self.assertIn(f'The list of release packs cannot be used ({why}): large files come from Git LFS', self.install())
                self.has(small=False)
                self.assertEqual((len(self.got), self.packed), (6, {}))
                shutil.rmtree(self.a)
        self.index.write_text(good.replace('\n', '\r\n'))
        self.publish('2' * 40)
        self.install()
        self.assertEqual(self.got, [], 'the line ends of Windows are fine')
        shutil.rmtree(self.a)
        self.answer(self.raw('packs.txt', 'installer'), '*status 503')
        self.assertIn('The list of release packs cannot be used (HTTP 503)', self.install())
        self.has(small=False)

    # ---- patience
    def test_pauses_grow(self):
        self.answer(self.raw('A380X-XP12.acf'), *['status 503'] * 4)
        self.assertIn('GitHub: HTTP 503. Next try in 8 s', self.install())
        self.assertEqual(self.paused, 1 + 2 + 4 + 8)
        self.has(small=False)

    def test_retry_after(self):
        self.release()
        self.publish('2' * 40)
        for address in (self.raw('A380X-XP12.acf'), self.raw('packs.txt', 'installer'), self.pack(), f'github.com/{REPO}.git/info/refs'):
            self.answer(address, 'status 429 45')
            self.assertIn('GitHub: HTTP 429. Next try in 45 s', self.install())
            self.assertEqual(self.paused, 45, address)
            self.assertEqual(self.got, [])
            self.has(small=False)
            shutil.rmtree(self.a)

    def test_a_pause_nobody_waits_for(self):
        self.answer(self.raw('A380X-XP12.acf'), '*status 429 3541')
        self.assertIn('GitHub asks for a pause of about 60 minutes before it sends more to your network. The files you have so far are kept. '
                      'Press Update again after that.', self.install(fails=True))
        self.assertEqual(self.paused, 0)
        shutil.rmtree(self.a)
        self.answer(self.raw('textures/a.png'), '*status 429')                                       # a pointer, while the files are checked
        self.assertIn('GitHub asks for a pause of about 10 minutes before it sends more to your network.', self.install(fails=True))
        self.assertEqual(self.paused, 1 + 2 + 4 + 8 + 16 + 30)

    def test_a_server_that_stays_broken(self):
        self.answer(self.media('textures/a.png'), '*status 502')
        self.assertIn('Download failed: textures/a.png: HTTP 502. Run the installer again to retry.', self.install(fails=True))
        self.assertEqual(self.paused, 1 + 2 + 4 + 8 + 16 + 30)

    def test_offline(self):
        for address in (f'github.com/{REPO}.git/info/refs', f'api.github.com/repos/{REPO}/commits/main'):
            self.put(address, b'x')
            self.answer(address, '*cut 0')
        self.assertIn('Cannot reach GitHub: connection lost. Check the internet connection.', self.install(fails=True))
        self.assertEqual(self.paused, 2 * (1 + 2), 'who is offline knows it soon')
        self.assertTrue(self.check().startswith('state 0 online 0 '))
        self.assertEqual((self.t / 'log').read_text().count('pause'), 60, 'the window does not wait when it opens')

    def test_a_broken_connection_goes_on_where_it_was(self):
        self.release()
        self.publish('2' * 40)
        self.answer(self.pack(), 'cut 1000', 'cut 500', 'cut 0')
        self.install('--only', 'plugins/')
        self.assertEqual((self.got, sum(last - first + 1 for first, last in self.requests())), ([], 64))
        self.answer(self.pack(), 'cut 1000', 'cut 500', 'cut 0')
        self.install()
        self.has(small=False)
        self.assertEqual(self.got, [])
        index = mrp.read_index(self.index)
        whole = sum(p.size for p in index.places.values()) - 2700 - 64
        ends = {}
        for first, last in self.requests():
            ends[last] = min(first, ends.get(last, first))
        self.assertEqual(sum(last - first + 1 for last, first in ends.items()), whole, 'the same ends, later beginnings')
        self.assertEqual(len(self.requests()) - len(ends), 3)

    def test_an_lfs_file_goes_on_where_it_was(self):
        name = 'textures/a.png'
        self.answer(self.media(name), 'cut 1000', 'cut 500')
        self.answer(self.raw('A380X-XP12.acf'), 'cut 1')
        self.assertNotIn('packs', self.install(), 'there are none, and nobody has to know')
        self.has(small=False)
        self.assertEqual([a.split('/')[-1] for a in self.asked if a.startswith('media.') and f'{FULL}/{name}' in a], ['a.png', 'a.png 1000-3999', 'a.png 1500-3999'])
        self.assertEqual([a.split('/')[-1] for a in self.asked if a.startswith('raw.') and '.acf' in a], ['A380X-XP12.acf', 'A380X-XP12.acf 1-2'])
        shutil.rmtree(self.a)
        self.answer(self.media(name), 'cut 1000', 'whole')
        self.install()
        self.has(small=False)                                          # a server that knows no Range sends it from the beginning

    def test_a_bad_line_does_not_use_up_git_lfs(self):
        self.release()
        self.publish('2' * 40)
        self.answer(self.pack(), 'cut 1000', *['cut 0'] * 40)
        self.assertIn('connection lost. Run the installer again to retry.', self.install(fails=True))
        self.assertEqual(self.got, [])
        self.answer(self.pack())
        self.install()
        self.has(small=False)
        self.assertEqual(self.got, [])

    def test_a_file_that_is_not_what_the_list_says(self):
        self.put(self.media('textures/a.png'), b'?' * 4000)
        self.assertIn('Download failed: textures/a.png: checksum mismatch.', self.install(fails=True))
        self.assertEqual(self.got.count(FULL + '/textures/a.png'), 3)
        self.answer(self.media('textures/a.png'), '*short 77')
        self.assertIn('Download failed: textures/a.png: 77 of 4000 bytes.', self.install(fails=True))

    def test_an_empty_file(self):
        self.full['licenses/none.txt'] = b''
        self.publish('2' * 40)
        self.install()
        self.has(small=False)

    # ---- the monthly traffic of Git LFS is used up
    USED_UP = "GitHub's monthly download limit for the A380X is used up. The files you have so far are kept. Get the complete zip from the forum post, or press Update again later"
    REFUSED = 'GitHub refuses the large files, most likely because its monthly download limit for the A380X is used up. The files you have so far are kept.'

    def test_git_lfs_is_used_up(self):
        self.release(but=('textures/a.png', 'textures/b.png'))
        self.publish('2' * 40)
        names = ('textures/a.png', 'textures/b.png')
        for answer, text in (('*status 403 0 This repository exceeded its LFS budget. The account responsible for the budget should increase it to restore access.', self.USED_UP),
                             ('*status 429 0 {"message": "This repository is over its data quota."}', self.USED_UP), ('*status 509', self.USED_UP),
                             ('*status 403', self.REFUSED)):
            with self.subTest(answer):
                for name in names:
                    self.answer(self.media(name), answer)
                out = self.install(fails=True)
                self.assertIn(text, out)
                self.assertNotIn('Download failed', out)
                self.assertEqual(self.paused, 0, 'asking again does not help')
                for name, data in self.full.items():
                    self.assertEqual((self.a / name).exists(), name not in names, name)
                self.assertRegex(self.check(), r' complete 0 ')
                for name in names:
                    self.answer(self.media(name))
                self.install()
                self.has(small=False)
                self.assertEqual((self.got, self.packed), ([FULL + '/' + name for name in names], {}), 'only the rest')
                shutil.rmtree(self.a)

    def test_a_pointer_instead_of_the_file(self):
        self.put(self.media('textures/a.png'), pointer(self.full['textures/a.png']))
        self.assertIn(self.REFUSED, self.install(fails=True))

    def test_a_rate_limit_is_not_the_monthly_limit(self):
        self.answer(self.media('textures/a.png'), 'status 403 0 You have triggered a rate limit.')
        self.install()
        self.has(small=False)

    # ---- Cancel
    def test_cancel_in_the_middle_and_go_on(self):
        self.release()
        self.publish('2' * 40)
        self.answer(self.pack(), '*stall 4500')                        # longer than one of the two requests
        self.assertIn('Cancelled. Run the installer again to continue.', self.install(fails=True, cancel_at='stalled'))
        have = {name for name, data in self.full.items() if name.startswith(LFS) and (self.a / name).exists()}
        for name in have:
            self.assertEqual((self.a / name).read_bytes(), self.full[name])
        self.assertTrue(have)
        self.answer(self.pack())
        self.install()
        self.has(small=False)
        rest = sum(len(data) for name, data in self.full.items() if name.startswith(LFS) and name not in have)
        self.assertEqual((self.got, sum(last - first + 1 for first, last in self.requests())), ([], rest))

    def test_cancel_in_a_pause(self):
        self.answer(self.raw('A380X-XP12.acf'), '*status 503 300')
        self.assertIn('Cancelled. Run the installer again to continue.', self.install(fails=True, cancel_at='pause'))
        self.assertLess(self.paused, 100)
        self.answer(self.raw('A380X-XP12.acf'))
        self.answer(f'github.com/{REPO}.git/info/refs', '*status 503 300')
        self.assertIn('Cancelled.', self.install(fails=True, cancel_at='pause'))
        self.assertLess(self.paused, 100)

    def test_a_failure_ends_the_pauses_of_the_others(self):
        for name in ('liveries/One/textures/a.png', 'textures/b.png'):
            self.answer(self.media(name), '*status 503 300')
        self.answer(self.media('textures/a.png'), 'status 503 5', '*status 509')
        self.assertIn(self.USED_UP, self.install(fails=True))
        self.assertLess(self.paused, 100)

    # ---- an aircraft that came as a zip
    def unzip(self, but=(), more=()):
        for name, data in (self.full | dict(more)).items():
            if name not in but:
                (self.a / name).parent.mkdir(parents=True, exist_ok=True)
                (self.a / name).write_bytes(data)

    def test_a_folder_from_the_zip_is_taken_over(self):
        self.executable.add('plugins/p.xpl')
        for packs in (False, True):
            if packs:
                self.release()
            self.publish('2' * 40)
            self.unzip()
            plugin = self.a / 'plugins/p.xpl'
            subprocess.run(['xattr', '-w', 'com.apple.quarantine', '0083;0;Safari;', plugin], check=True)
            self.assertTrue(self.check().startswith('state 2 '), 'the window asks first')
            out = self.install()
            self.has(small=False)
            self.assertIn('The A380X is installed and up to date', out)
            self.assertEqual((self.got, self.packed), ([], {}), 'nothing is downloaded that is there')
            self.assertEqual(len([a for a in self.asked if a.startswith('raw.')]), 1 if packs else 1 + 6, 'the list of packs, or the pointers')
            marks = subprocess.run(['xattr', plugin], capture_output=True, text=True, check=True).stdout.split()
            self.assertNotIn('com.apple.quarantine', marks, 'macOS would not load it')
            self.assertTrue(os.access(plugin, os.X_OK))
            self.assertRegex(self.check(), r'^state 1 .* complete 1 ')
            self.install()
            self.assertEqual((self.got, self.packed, len(self.asked)), ([], {}, 1), 'from now on like any other')
            shutil.rmtree(self.a)

    def test_a_zip_with_other_files_than_github(self):
        self.release()
        self.publish('2' * 40)
        mine = {'plugins/A380XOld/old.xpl': b'old', 'liveries/My own/textures/a.png': b'my own', 'notes.txt': b'mine', 'textures/later.png': b'zip only'}
        self.unzip(but=('textures/b.png', 'liveries/One/textures/a.png', 'A380X-XP12.acf'), more=mine)
        (self.a / 'textures/a.png').write_bytes(b'z' * 4000)                                          # of another day
        self.install()
        self.has(small=False)
        self.assertEqual(sum(last - first + 1 for first, last in self.requests()), 100 + 4000 + 4000, 'missing or different, no more')
        for name, data in mine.items():
            self.assertEqual((self.a / name).read_bytes(), data, name)
            self.assertNotIn(name, self.marker())
        self.install(mode='uninstall')
        self.assertEqual({p.relative_to(self.a).as_posix() for p in self.a.rglob('*') if p.is_file()}, set(mine), 'they are not the installer\'s')

    # ---- an aircraft that is newer than GitHub's
    PLUGIN, OTHER = (f'plugins/A380XAvionics/{system}_x64/A380XAvionics.xpl' for system in ('win', 'mac'))
    OLD, NEW = '0.1.0-alpha.20261029', '0.2.0-beta.20261231'

    def plugin(self, version, more=b''):
        """as the compiler leaves it, between other things; A380XAvionics also has the mark alone, to find it in other files"""
        return b'\xcf\xfa\0A380X version: \0code' + (b'A380X version: ' + version.encode() + b'\0' if version else b'') + more + b'\0end'

    def on_github(self, version, commit='2' * 40, plugin=None):
        self.full |= {self.PLUGIN: self.plugin(plugin or version), self.OTHER: self.plugin(plugin or version, b'mac')}
        self.publish(commit)
        self.address = f'raw.githubusercontent.com/{REPO}/{commit}/VERSION'
        self.put(self.address, version.encode() + b'\n')

    def everything(self):
        return {p.relative_to(self.a).as_posix(): p.read_bytes() for p in self.a.rglob('*') if p.is_file()}

    def test_a_newer_folder_from_the_zip_stays(self):
        self.on_github(self.OLD)
        self.unzip(more={'textures/a.png': b'N' * 4000, self.PLUGIN: self.plugin(self.NEW), self.OTHER: self.plugin(self.NEW, b'mac')})
        (self.a / 'textures/b.png').unlink()
        before = self.everything()
        text = f'The A380X in this X-Plane ({self.NEW}) is newer than the one on GitHub ({self.OLD}). Nothing was changed.'
        for mode in ('update', 'repair', 'reinstall'):
            self.assertIn(f'RESULT 7 checked 0 needed 0 done 0: {text}', self.install('--textures', '2k', mode=mode, fails=True))
            self.assertEqual(self.everything(), before)
            self.assertFalse([a for a in self.asked if a.startswith(('api.', 'media.'))], 'not even the list of files')
        said = self.check()
        self.assertTrue(said.startswith('state 2 '))
        self.assertIn(f'version {self.NEW}, on GitHub {self.OLD}, newer 1\n', said)
        self.on_github(self.NEW, '3' * 40)                                                           # now it is published
        self.assertIn('newer 0\n', self.check())
        self.install()
        self.has(small=False)
        self.assertEqual(self.got, [FULL + '/textures/a.png', FULL + '/textures/b.png'], 'taken over')

    def test_going_back_is_complete(self):
        """also over a folder of ours, where files of the same size count as unchanged, and when it is cut off"""
        self.on_github(self.OLD)
        for ours in (False, True):
            if ours:
                self.install()
            self.unzip(more={'textures/a.png': b'N' * 4000, 'liveries/One/textures/a.png': b'n' * 4000, self.PLUGIN: self.plugin(self.NEW),
                             self.OTHER: self.plugin(self.NEW, b'mac')})
            self.assertIn('is newer than the one on GitHub', self.install(fails=True))
            self.assertIn('newer 1\n', self.check())
            self.answer(self.media('textures/a.png'), '*status 404')
            self.install('--allow-older', fails=True)
            self.assertRegex(self.check(), r'^state 1 .* complete 0 ')
            self.assertEqual((self.a / 'textures/a.png').read_bytes(), b'N' * 4000)
            self.answer(self.media('textures/a.png'))
            self.install('--allow-older')
            self.has(small=False)
            self.assertIn('newer 0\n', self.check())
            self.install()
            self.assertEqual((self.got, len(self.asked)), ([], 2), 'GitHub is asked for its commit and its version')
            shutil.rmtree(self.a)

    def test_versions(self):
        self.on_github('0.2.0-beta.20261231')
        self.install()
        for here, newer in (('0.2.0-beta.20270101', 1), ('0.2.0', 1), ('0.10.0-alpha.1', 1), ('0.2.0-beta.20261231.1', 1), ('0.2.0-rc.1', 1), ('0.2.1-alpha', 1),
                            ('0.2.0-beta.20261231', 0), ('0.2.0-beta.9999', 0), ('0.2.0-alpha.20270101', 0), ('0.1.9', 0)):
            with self.subTest(here):
                (self.a / self.PLUGIN).write_bytes(self.plugin(here))
                self.assertIn(f'version {here if newer else "0.2.0-beta.20261231"}, on GitHub 0.2.0-beta.20261231, newer {newer}\n', self.check(),
                              'the newer one of the two systems\' files')
        for here in ('unknown', '', '7' * 40):                                                       # no version: as before
            for name in (self.PLUGIN, self.OTHER):
                (self.a / name).write_bytes(self.plugin(here))
            self.assertNotIn('version', self.check())
            self.install(mode='repair')
            self.has(small=False)
            self.assertNotIn(self.address, self.asked)

    def test_the_version_on_github_cannot_be_read(self):
        self.on_github(self.NEW)
        self.install()
        self.answer(self.address, '*status 503')
        self.assertIn('Cannot read the version of the A380X on GitHub: HTTP 503.', self.install(fails=True))
        self.answer(self.address)
        (self.web / self.address).unlink()                                                           # it has none: no question, as before
        self.assertIn(f'Version in this X-Plane: {self.NEW}, on GitHub: not known', self.install())
        self.has(small=False)

    # ---- the sounds leave GitHub
    def test_sounds_that_are_no_longer_on_github(self):
        bank = self.xp / 'Aircraft/Laminar Research/Airbus A330-300/fmod'
        scripts = self.xp / 'Resources/plugins/FlyWithLua/Scripts'
        scripts.mkdir(parents=True)
        bank.mkdir(parents=True)
        (bank / 'Master Bank.bank').write_bytes(b'bank of this X-Plane')
        (bank / 'GUIDS.txt').write_bytes(b'{1} event:/a330/rain\n')
        (scripts / 'other.lua').write_bytes(b'other')
        self.full |= {'sounds/extra/A380X-XP12.snd': b'\tEVENT_NAME /a330/rain\n', SCRIPT: b'lua'}
        now = dict(self.full)
        self.full |= {'fmod/Master Bank.bank': b'bank', 'fmod/GUIDS.txt': b'guids', 'fmod/A380X-XP12.snd': b'list', FBW: b'events',
                      'plugins/A380XAvionics/sounds/fbw/a.wav': b'wav'}
        self.publish('2' * 40)
        self.install()
        self.has(small=False)
        self.assertEqual((scripts / 'A380X_fbw_sounds.lua').read_bytes(), b'lua')
        mine = {'liveries/My own/textures/a.png': b'my own', 'fmod/my.bank': b'mine'}
        for name, data in mine.items():
            (self.a / name).parent.mkdir(parents=True, exist_ok=True)
            (self.a / name).write_bytes(data)
        self.full = now
        self.release()
        self.publish('3' * 40)
        out = self.install()
        self.assertIn('Added the A330 sounds from this X-Plane', out)
        self.assertIn('Removed A380X_fbw_sounds.lua from FlyWithLua: the sounds it helps are gone', out)
        self.has(small=False)
        self.assertEqual((self.got, self.packed), ([], {}), 'nothing is downloaded for it')
        sounds = {'fmod/Master Bank.bank': b'bank of this X-Plane', 'fmod/GUIDS.txt': b'{1} event:/a330/rain\n',
                  'fmod/A380X-XP12.snd': b'\tEVENT_NAME /a330/rain\n', 'fmod/A380X-XP12_NoCabin.snd': b'\tEVENT_NAME /a330/rain\n'}
        self.assertEqual({p.relative_to(self.a).as_posix() for p in self.a.rglob('*') if p.is_file()}, {*now, *mine, *sounds, 'A380X-installer.txt'})
        for name, data in (mine | sounds).items():
            self.assertEqual((self.a / name).read_bytes(), data, name)
        self.assertEqual([p.name for p in scripts.iterdir()], ['other.lua'], 'the helper script would mute the plugin\'s own warnings')
        self.install(mode='uninstall')
        self.assertEqual({p.relative_to(self.a).as_posix() for p in self.a.rglob('*') if p.is_file()}, set(mine))


if __name__ == '__main__':
    unittest.main()
