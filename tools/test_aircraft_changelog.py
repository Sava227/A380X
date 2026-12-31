# SPDX-License-Identifier: GPL-3.0-or-later
"""The aircraft's changelog.txt says what docs/WHATS_NEW.md says, and every document that is named exists."""
import re
import unittest

import aircraft_changelog as changelog


class AircraftChangelog(unittest.TestCase):
    def test_plain_text(self):
        self.assertEqual(changelog.plain('# What\'s new\n\n## 24 December 2026\n\n**Read:** one\ntwo.\n\n### Flying\n\n- **Law:** `a.txt` at 300 °C,\n  see [LAW.md](LAW.md)\n'
                                         '- *Detect Axis* first\n\n| New | Where |\n| --- | --- |\n| Bridges | flyPad |\n'),
                         '24 December 2026\n\nRead: one two.\n\nFlying\n\n- Law: a.txt at 300 deg C, see docs/LAW.md\n- Detect Axis first\n\n- Bridges: flyPad\n')

    def test_long_lines_hang(self):
        lines = changelog.plain('- ' + 'word ' * 60).splitlines()
        self.assertGreater(len(lines), 2)
        self.assertTrue(all(line.startswith('  ') for line in lines[1:]) and max(map(len, lines)) <= changelog.WIDTH)

    def test_up_to_date(self):
        self.assertEqual(changelog.TARGET.read_text(encoding='ascii'), changelog.text())

    def test_documents_exist(self):
        for name in re.findall(r'docs/([A-Z_0-9]+\.md)', changelog.text()):
            self.assertTrue((changelog.ROOT / 'docs' / name).is_file(), name)


if __name__ == '__main__':
    unittest.main()
