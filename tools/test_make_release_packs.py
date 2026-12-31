# SPDX-License-Identifier: GPL-3.0-or-later
"""make_release_packs.py on a small made-up aircraft. That the installer reads the same list is tested in installer/test/test_installer.py."""
import contextlib
import hashlib
import io
import os
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import make_release_packs as mrp

FULL, SMALL = mrp.AIRCRAFT, mrp.SMALL


def sha(data):
    return hashlib.sha256(data).hexdigest()


def pointer(data):
    return mrp.pointer_id(sha(data), len(data))


class Case(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(dir=os.environ.get('TS_TMP')))
        self.addCleanup(shutil.rmtree, self.tmp)
        self.a, self.s, self.out, self.index = (self.tmp / name for name in ('plane', 'small', 'packs', 'packs.txt'))
        self.files = {'textures/a.png': b'A' * 500, 'textures/b.png': b'B' * 300, 'objects/x.obj': b'X' * 400, 'liveries/One/textures/a.png': b'O' * 200,
                      'plugins/p/mac_x64/p.xpl': b'P' * 100, 'plugins/p/win_x64/p.dat': b'A' * 500}
        self.put(self.a, self.files | {'A380X-XP12.acf': b'acf', 'A380X-XP12_prefs.txt': b'mine', 'textures/.DS_Store': b'x', 'textures/._a.png': b'x',
                                       'textures/empty.txt': b''})
        self.put(self.s, {'textures/a.png': b'a' * 50, 'liveries/One/textures/a.png': b'o' * 20, 'sources.json': b'{}'})

    def put(self, folder, files):
        for name, data in files.items():
            (folder / name).parent.mkdir(parents=True, exist_ok=True)
            (folder / name).write_bytes(data)

    def run_tool(self, *args, fails=None):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = mrp.main([args[0], '--index', str(self.index), *map(str, args[1:])])
        if fails is None:
            self.assertEqual((code, err.getvalue()), (0, ''))
            return out.getvalue()
        self.assertEqual(code, 1)
        self.assertIn(fails, err.getvalue())
        return None

    def make(self, *args, tag='v1', **options):
        return self.run_tool('make', '--aircraft', self.a, '--small', self.s, '--tag', tag, '--out', self.out, *args, **options)

    def packed(self):
        """What the list says, read from the packs themselves: content by pointer"""
        index = mrp.read_index(self.index)
        packs = {n: (self.out / p.name).read_bytes() for n, p in enumerate(index.packs, 1)}
        for n, pack in enumerate(index.packs, 1):
            self.assertEqual((len(packs[n]), sha(packs[n])), (pack.size, pack.sha256))
        return {k: packs[p.pack][p.offset:p.offset + p.size] for k, p in index.places.items()}

    # ---- packs
    def test_every_large_file_once_and_nothing_else(self):
        self.make()
        contents = [*self.files.values(), b'a' * 50, b'o' * 20]
        self.assertEqual(self.packed(), {pointer(data): data for data in contents})
        self.assertEqual([p.name for p in self.out.iterdir()], ['a380x-files-1.pack'])
        whole = (self.out / 'a380x-files-1.pack').read_bytes()
        self.assertEqual(whole, b'o' * 20 + b'a' * 50 + b'O' * 200 + b'X' * 400 + b'P' * 100 + b'A' * 500 + b'B' * 300, 'by path, equal files once')

    def test_the_list(self):
        self.make('--size', 900)
        lines = self.index.read_text().splitlines()
        packs = [(self.out / f'a380x-files-{n}.pack').read_bytes() for n in (1, 2)]
        self.assertEqual(lines[:4], ['A380X packs 1', 'release v1', *(f'pack a380x-files-{n}.pack {len(p)} {sha(p)}' for n, p in enumerate(packs, 1))])
        self.assertIn(f'{pointer(b"P" * 100)} {sha(b"P" * 100)} 100 1 670', lines)
        self.assertIn(f'{pointer(b"A" * 500)} {sha(b"A" * 500)} 500 2 0', lines)
        self.assertEqual(len(lines), 4 + 7)

    def test_the_pointer_is_what_git_lfs_writes(self):
        """liveries/Emirates A6-EUI/A380X-XP12_icon11.png as it is on GitHub: size and checksum of the file, and the id in GitHub's list"""
        self.assertEqual(mrp.pointer_id('84eeea4b694976bc431f2e03e16d3cb14235e6f61ddfcc4217aeb16699808b06', 196985), 'a4f1ba49fb74aeaf7d4e1314fd709351941c4e8a')

    def test_one_pack_at_a_time(self):
        self.make('--size', 900)
        whole, both = self.index.read_text(), {p.name: p.read_bytes() for p in self.out.iterdir()}
        self.index.unlink()
        for number, name in enumerate(sorted(both), 1):
            shutil.rmtree(self.out)
            self.assertEqual(self.make('--size', 900, '--only', number).count('(not written)'), 1)
            self.assertEqual({p.name: p.read_bytes() for p in self.out.iterdir()}, {name: both[name]})
            self.assertEqual(self.index.read_text(), whole)
        self.make('--size', 900, '--only', 3, fails='there is no pack 3 to make: this release has 1 to 2')

    def test_a_later_release_has_only_what_is_new(self):
        self.make('--size', 900)
        self.put(self.a, {'textures/b.png': b'N' * 310, 'textures/new.png': b'n' * 10})
        said = self.make(tag='v2')
        self.assertIn('a380x-files-3.pack', said)
        self.assertIn('6 of them in earlier releases', said)
        self.assertEqual((self.out / 'a380x-files-3.pack').read_bytes(), b'N' * 310 + b'n' * 10)
        packed = self.packed()
        self.assertNotIn(pointer(b'B' * 300), packed, 'no version needs it any more')
        self.assertEqual(packed[pointer(b'N' * 310)], b'N' * 310)
        self.assertEqual(len(packed), 8)
        self.assertEqual([line for line in self.index.read_text().splitlines() if line.startswith('release')], ['release v1', 'release v2'])
        before = self.index.read_text()
        self.assertIn('Nothing is new: this version needs no release.', self.make(tag='v3'))
        self.assertEqual(self.index.read_text(), before)
        self.make(tag='v1', fails='v1 is not the last release')

    def test_a_pack_nobody_needs_keeps_its_number(self):
        self.make('--size', 900)
        for name in ('textures/a.png', 'textures/b.png', 'plugins/p/win_x64/p.dat'):
            (self.a / name).unlink()
        (self.s / 'textures/a.png').unlink()
        self.put(self.a, {'textures/c.png': b'C' * 30})
        self.assertIn('a380x-files-2.pack of v1 holds nothing that this version needs.', self.make(tag='v2'))
        index = mrp.read_index(self.index)
        self.assertEqual(index.places[pointer(b'C' * 30)].pack, 3)
        self.assertEqual(self.packed()[pointer(b'C' * 30)], b'C' * 30)

    def test_a_release_does_not_change(self):
        self.make()
        self.make()                                             # the same again is fine
        self.put(self.a, {'textures/b.png': b'N' * 300})        # the same size
        before = self.index.read_text(), (self.out / 'a380x-files-1.pack').read_bytes()
        self.make(fails='A published release never changes')
        self.assertEqual((self.index.read_text(), (self.out / 'a380x-files-1.pack').read_bytes()), before)
        self.make('--again')
        self.assertEqual(self.packed()[pointer(b'N' * 300)], b'N' * 300)

    # ---- what must never be published
    def test_refused(self):
        for name, text in (('plugins/A380XWasm/mac_x64/A380XWasm.xpl', 'private, never in a pack'), ('plugins/A380XAvionics/sounds/fbw/events.txt', 'private, never in a pack'),
                           ('plugins/A380XAvionics/mac_x64/display-host.log', 'private, never in a pack')):
            self.put(self.a, {name: b'secret'})
            self.make(fails=text)
            (self.a / name).unlink()
        self.put(self.s, {'liveries/Secret/textures/a.png': b's'})
        self.make(fails='an unpublished livery? output/A380X-XP12-2K/liveries/Secret/textures/a.png (1 files)')
        shutil.rmtree(self.s / 'liveries/Secret')
        self.put(self.a, {'textures/pointer.png': f'version https://git-lfs.github.com/spec/v1\noid sha256:{sha(b"x")}\nsize 1\n'.encode()})
        self.make(fails='only the Git LFS pointer, not the file')
        (self.a / 'textures/pointer.png').unlink()
        (self.a / 'textures/link.png').symlink_to(self.a / 'textures/a.png')
        self.make(fails='a link, not a file')
        (self.a / 'textures/link.png').unlink()
        self.make('--size', 499, fails='is larger than a pack: 500 bytes')
        self.make('--size', 2 << 30, fails='smaller than 2 GiB')
        self.make(tag='v 1', fails='letters, digits')
        self.assertFalse(self.index.exists())
        self.assertFalse(self.out.exists())

    def test_no_room(self):
        with mock.patch.object(mrp.shutil, 'disk_usage', return_value=mock.Mock(free=(100 << 20) + 1569)):
            self.make(fails='no room for a380x-files-1.pack')
        self.assertEqual(list(self.out.iterdir()), [])
        self.assertFalse(self.index.exists())

    def test_a_file_that_changes_meanwhile(self):
        collected = mrp.collect

        def then_changed(args):
            files = collected(args)
            self.put(self.a, {'textures/b.png': b'N' * 300})
            return files
        with mock.patch.object(mrp, 'collect', then_changed):
            self.make(fails='output/A380X-XP12/textures/b.png was changed while it was packed')
        self.assertEqual(list(self.out.iterdir()), [])

    # ---- a commit says what is public
    def commit(self, files):
        rows = ''.join(f'100644 blob {i}\t{path}\0' for path, i in files.items())
        return mock.patch.object(mrp.subprocess, 'run', return_value=mock.Mock(returncode=0, stdout=rows.encode()))

    def test_the_list_of_a_commit(self):
        public = {FULL + name: pointer(data) for name, data in self.files.items() if not name.startswith('liveries')}
        public |= {FULL + 'A380X-XP12.acf': '0' * 40, SMALL + 'textures/a.png': pointer(b'a' * 50)}
        with self.commit(public) as git:
            self.make('--repo', self.tmp, '--commit', 'main')
            self.assertEqual(git.call_args.args[0][:3], ['git', '-C', str(self.tmp)])
            self.assertEqual(git.call_args.kwargs['env']['GIT_NO_LAZY_FETCH'], '1', 'a clone without its files stays without them')
            self.assertNotIn(pointer(b'O' * 200), self.packed(), 'a livery that is not committed is not published')
            said = self.run_tool('check', '--repo', self.tmp, '--commit', 'main')
            self.assertIn('main: 6 of 6 large files are in a pack\n', said)
        public[FULL + 'textures/later.png'] = '1' * 40
        with self.commit(public):
            self.assertIn('main: 6 of 7 large files are in a pack\n  from Git LFS: output/A380X-XP12/textures/later.png\n',
                          self.run_tool('check', '--repo', self.tmp, '--commit', 'main'))
            self.make('--repo', self.tmp, '--commit', 'main', tag='v2', fails='output/A380X-XP12/textures/later.png (1 files)')
        with self.commit({FULL + 'textures/a.png': pointer(b'other')}):
            self.make('--repo', self.tmp, '--commit', 'main', tag='v2', fails='do not hold what the commit lists')
        with self.commit({FULL + 'plugins/A380XWasm/a': pointer(b'secret')}):
            self.make('--repo', self.tmp, '--commit', 'main', tag='v2', fails='private, never in a pack')

    # ---- the check
    def test_check_finds_damage(self):
        self.make('--size', 900)
        self.assertEqual(self.run_tool('check', '--packs', self.out).count('is right'), 2)
        pack = self.out / 'a380x-files-1.pack'
        good = pack.read_bytes()
        for bad, text in ((good[:-1] + b'x', 'the file at 670'), (good[:-1], 'has 769 bytes, the list says 770')):
            pack.write_bytes(bad)
            self.run_tool('check', '--packs', self.out, fails=text)
        pack.unlink()
        self.assertIn('a380x-files-1.pack  is not in', self.run_tool('check', '--packs', self.out))
        pack.write_bytes(good)
        good = self.index.read_text()
        first = next(line for line in good.splitlines() if line.endswith(' 1 0'))
        for old, new, text in (('packs 1', 'packs 2', 'does not begin with'), ('release v1', 'release v/1', 'line 2 is wrong'),
                               ('a380x-files-2.pack', '../2.pack', 'line 4 is wrong'), (first, first[1:] + first[0], 'is wrong'),
                               (first, first.replace(' 1 0', ' 3 0'), 'is wrong'), (first, first.replace(' 1 0', ' 1 751'), 'is wrong'),
                               (first, first.replace(' 1 0', ' 1 1'), 'lies over another file'), (first, first + '\n' + first, 'is wrong'),
                               (first, '', 'is wrong')):
            self.index.write_text(good.replace(old, new, 1))
            self.run_tool('check', fails=text)


if __name__ == '__main__':
    unittest.main()
