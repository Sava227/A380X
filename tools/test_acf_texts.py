# SPDX-License-Identifier: GPL-3.0-or-later
import unittest

import acf_texts

ACF = ('I\n1200\nP acf/_descrip A380X Latest - custom ACF\nP acf/_name A380X XP12 Latest (2026-11-04)\nP acf/_name_x J\xf6rg\n'
       'P acf/_version 0.1-dev\nP acf/_versions 3\n')


class AcfTexts(unittest.TestCase):
    def test_three_lines_change_and_nothing_else(self):
        text, said = acf_texts.patch(ACF, '0.2.0-beta.20261231\n')
        self.assertEqual(len(said), 3)
        self.assertIn('P acf/_name A380X XP12 (2026-12-31)\n', text)
        self.assertIn('P acf/_version 2026-12-31\n', text)
        self.assertEqual([a for a, b in zip(ACF.split('\n'), text.split('\n')) if a == b],
                         ['I', '1200', 'P acf/_name_x J\xf6rg', 'P acf/_versions 3', ''])
        self.assertEqual(acf_texts.patch(text, '0.2.0-beta.20261231'), (text, []))

    def test_windows_line_ends_stay(self):
        text, _ = acf_texts.patch(ACF.replace('\n', '\r\n'), '0.2.0-beta.20261231')
        self.assertEqual(text.replace('\r\n', '\n'), acf_texts.patch(ACF, '0.2.0-beta.20261231')[0])
        self.assertEqual(acf_texts.patch(text, '0.2.0-beta.20261231'), (text, []))

    def test_a_strange_file_is_refused(self):
        with self.assertRaises(ValueError):
            acf_texts.patch(ACF + 'P acf/_name Another\n', '0.2.0-beta.20261231')
        with self.assertRaises(AttributeError):
            acf_texts.patch(ACF, 'soon')

    def test_the_projects_version_has_a_date(self):
        self.assertRegex(acf_texts.texts(acf_texts.VERSION.read_text())['P acf/_version'], r'^20\d\d-\d\d-\d\d$')


if __name__ == '__main__':
    unittest.main()
