#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The check of build_windows_display_host.py: a finished program names no folder of the computer it was built on."""
from pathlib import Path
import unittest

from build_windows_display_host import ROOT, home_paths


class HomePaths(unittest.TestCase):
    def test_clean(self):
        self.assertEqual(home_paths(b''), [])
        self.assertEqual(home_paths(b'MZ\0https://a380x.invalid/' + 'C:\\Windows\\System32'.encode('utf-16-le') + b'./a380x_xpkit_host_win.cpp'), [])

    def test_one_and_two_bytes(self):
        for name in (str(Path.home()), str(ROOT), '/Users/somebody', '/home/somebody', 'D:\\Users\\somebody'):
            for code in ('utf-8', 'utf-16-le'):
                for before in (b'', b'x'):                       # at an odd place too
                    self.assertTrue(home_paths(before + name.encode(code) + b'\0\0'), (name, code))


if __name__ == '__main__':
    unittest.main()
