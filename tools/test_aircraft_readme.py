# SPDX-License-Identifier: GPL-3.0-or-later
"""docs/aircraft/README.txt, the first text a pilot reads: everything it names is there."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TEXT = (ROOT / 'docs/aircraft/README.txt').read_text(encoding='ascii')
REPORTING = (ROOT / 'docs/REPORTING.md').read_text(encoding='ascii')


def sources():
    for folder, patterns in (('native', ('*.c', '*.h', '*.inc')), ('tools', ('*.py',)), ('config', ('*.json',))):
        for pattern in patterns:
            for path in (ROOT / folder).rglob(pattern):
                if path != Path(__file__).resolve() and 'node_modules' not in path.parts and 'dist' not in path.parts:
                    yield path.read_text(encoding='utf-8', errors='replace')


class AircraftReadme(unittest.TestCase):
    def test_short_lines(self):
        self.assertLessEqual(max(map(len, TEXT.splitlines())), 125)

    def test_commands_exist(self):
        names = set(re.findall(r'a380x/xp12/[a-z0-9_/]+', TEXT))
        self.assertTrue(names)
        missing = {n: n.removeprefix('a380x/xp12/').rsplit('/', 1) for n in names}
        for text in sources():
            for name in list(missing):
                # written out, or put together from its folder and its last part
                if name in text or '/'.join(missing[name]) in text or ('/' in name and f'"{missing[name][-1]}"' in text):
                    del missing[name]
            if not missing:
                break
        self.assertEqual(missing, {})

    def test_documents_exist(self):
        for name in re.findall(r'docs/[A-Z_]+\.md', TEXT):
            self.assertTrue((ROOT / name).is_file(), name)

    def test_settings_have_their_names(self):
        pages = '\n'.join(p.read_text(encoding='utf-8') for p in (ROOT / 'native/avionics/xp-kit-flypad').rglob('*')
                          if p.suffix in ('.tsx', '.ts', '.mjs') and 'dist' not in p.parts)
        for name in re.findall(r'^- ([A-Z][A-Za-z ]+?)(?: and ([A-Z][A-Za-z ]+?))?: ', TEXT.split('X-Plane Options:')[1].split('\n\n')[0], re.M):
            for label in filter(None, name):
                self.assertTrue(f"'{label}" in pages, label)

    def test_a_fault_is_reported_the_same_way_everywhere(self):
        page = (ROOT / 'native/avionics/xp-kit-flypad/patches/check.mjs').read_text(encoding='utf-8')
        plugin = (ROOT / 'native/avionics/a380x_check.inc').read_text(encoding='utf-8')
        trouble = TEXT.split('IF SOMETHING IS WRONG')[1]
        for text in (trouble, REPORTING):
            for name, source in (('Settings, About, Aircraft Check', None), ('Aircraft Check', page), ('Write Report', page), ('Look here', page),
                                 ('Write Fault Report', plugin), ('Output/A380X-XP12_report.txt', plugin), ('Log.txt', plugin),
                                 ('no names, codes or folders', page), ('github.com/Sava227/A380X, Issues', None)):
                self.assertIn(name, text)
                if source:
                    self.assertIn(name, source)
        self.assertIn('a380x/xp12/check/report', plugin)
        self.assertIn('a380x/xp12/check/report', REPORTING)
        self.assertEqual(re.findall(r'^(\d+)\. ', REPORTING, re.M), [str(n) for n in range(1, 11)])   # ten lines, as promised
        self.assertRegex(plugin.split('static void chk_write(void)')[1], r'(?s)^.*?chk_put\("A380X-XP12, .*?chk_put\("Send it .*?chk_put\("%s", ""\);\s+chk_put\("Aircraft  ')
        self.assertIn("report's fourth line", REPORTING)

    def test_no_foreign_plugin_is_required(self):
        self.assertIn('FlyWithLua is not needed', TEXT)

    def test_a_folder_unpacked_by_hand(self):
        steps = TEXT.split('INSTALLING BY HAND')[1].split('WHAT YOU NEED')[0]
        for text in ('Unblock', 'X-Plane 12/Aircraft', 'the name A380X-XP12', 'xattr -cr', 'never Move to', 'A380X-XP12_prefs.txt',
                     'installer/download', 'press Update'):
            self.assertIn(text, ' '.join(steps.split()))
        self.assertIn('installed by hand', ' '.join((ROOT / 'installer/README.md').read_text(encoding='utf-8').split()))

    def test_short_enough_to_be_read(self):
        self.assertLessEqual(len(TEXT.splitlines()), 90)

    def test_says_what_is_not_there_and_what_it_may_be_used_for(self):
        for text in ('beta', 'may not be sold', 'CC BY-NC 4.0', 'GPL-3.0', 'CC BY-NC-SA 4.0', 'not in this folder', 'display-host.log'):
            self.assertIn(text, TEXT)


if __name__ == '__main__':
    unittest.main()
