# SPDX-License-Identifier: GPL-3.0-or-later
"""The flyPad's frame rate test (docs/FRAME_RATE_TEST.md): what the plugin (native/avionics/a380x_fps_test.*), the flyPad's page
(src/settings/FrameTest.tsx) and its texts (patches/frametest.mjs) have to agree on. How it measures and ends: test_part_fps_test*.c."""
import re
import unittest
from pathlib import Path

AVIONICS = Path(__file__).resolve().parents[1] / 'native/avionics'
FLYPAD = AVIONICS / 'xp-kit-flypad'


def read(path):
    return path.read_text(encoding='utf-8')


RULES, PLUGIN = read(AVIONICS / 'a380x_fps_test.h'), read(AVIONICS / 'a380x_fps_test.inc')
PAGE = read(FLYPAD / 'src/settings/FrameTest.tsx')
TEXTS = dict(re.findall(r"'XP\.FrameTest\.([\w.]+)': '((?:[^'\\]|\\.)*)'", read(FLYPAD / 'patches/frametest.mjs')))


def texts(group):
    return {name.split('.')[1] for name in TEXTS if name.startswith(group + '.')}


def names(array):
    """The texts of a C array of a380x_fps_test.h."""
    return set(re.findall(r'"(\w+)"', re.search(array + r'\[\] = \{([^}]*)\}', RULES).group(1)))


class FrameRateTest(unittest.TestCase):
    def test_every_code_of_the_plugin_has_its_words(self):
        reasons = set(re.findall(r'(?:return |why = |fpst_end\(|wanted \? "" : )"([A-Z]\w+)"', PLUGIN))
        self.assertEqual(len(reasons), 12)
        self.assertEqual(texts('Why'), reasons)
        self.assertEqual(texts('Says'), names('fps_verdicts') - {'number', 'range'} | {'off'})
        self.assertEqual(texts('Limit') - {'card2k', 'processorScreens'}, names('fps_limits'))
        self.assertEqual((texts('Now'), texts('Pair')), ({'0', '1', '2', '3'}, {'0', '1'}))
        for name in TEXTS:
            group = name.split('.')[0]
            self.assertRegex(PAGE, rf"XP\.FrameTest\.{group}(\.\$\{{|')", name)

    def test_the_page_reads_what_the_plugin_sends(self):
        sent = re.findall(r'a380x_efbj_\w+\(j, "(\w+)"', PLUGIN)
        row, test = (re.findall(r'(\w+): ', re.search(rf'interface {name} \{{(.*?)\}}', PAGE).group(1)) for name in ('Row', 'Test'))
        self.assertEqual(sorted(sent), sorted(row + test))

    def test_words(self):
        for name, text in TEXTS.items():
            self.assertTrue(text.isascii() and '!' not in text and len(text) < 260, name)
            if name.split('.')[0] in ('Why', 'Limit', 'What', 'Lead', 'Running'):
                self.assertTrue(text.endswith('.'), name)
            self.assertEqual(name.startswith('Limit'), '{n}' in text and name not in ('Lead', 'Running', 'More', 'Fewer'), name)

    def test_the_settings_are_borrowed_and_never_saved(self):
        for source in (RULES, PLUGIN):
            self.assertNotIn('set_setting', source)
        for key, module, page in (('XP_CABIN', 'a380x_hide.inc', 'Cabin'), ('CONFIG_A380X_DISPLAY_RATE', 'a380x_screen_rate.inc', 'Display')):
            for source in (PLUGIN, read(AVIONICS / module), read(FLYPAD / f'src/settings/{page}.tsx')):
                self.assertRegex(source, f'["\']{key}["\']')

    def test_its_place_in_the_plugin(self):
        unit = read(AVIONICS / 'a380x_avionics.c')
        order = [unit.index(f'#include "a380x_{name}"') for name in ('hide.inc', 'screen_rate.inc', 'terrain_adapter.inc', 'xpkit_adapter.inc', 'fps_test.inc', 'check.inc')]
        self.assertEqual(order, sorted(order))
        # the screens follow in the same frame; every way out of the aircraft ends it
        self.assertLess(unit.index('fpst_update('), unit.index('screen_rate_update()'))
        for call in ('fpst_init();', 'fpst_shutdown();', 'fpst_disable();', 'fpst_new_flight();'):
            self.assertEqual(unit.count(call), 1, call)


if __name__ == '__main__':
    unittest.main()
