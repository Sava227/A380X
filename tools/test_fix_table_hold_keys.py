#!/usr/bin/env python3
"""tools/fix_table_hold_keys.py."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import fix_table_hold_keys as fix  # noqa: E402

OBJECTS = ROOT / 'output/A380X-XP12/objects/interior'
STEP = (b'\tANIM_rotate_begin\t1\t0\t0\t%s\r\n\tANIM_rotate_key\t0.5\t0\r\n'
        b'\tANIM_rotate_key\t0.75\t90\r\n\tANIM_rotate_end\r\n')
TABLE = b'a380x/xp12/cockpit/captain_table'


class HoldKeys(unittest.TestCase):
    def test_adds_both_ends_and_keeps_every_line(self):
        fixed, added = fix.fix_data(STEP % TABLE)
        self.assertEqual(added, 2)
        self.assertEqual(fixed.splitlines(keepends=True)[1:5], [
            b'\tANIM_rotate_key\t0\t0\r\n', b'\tANIM_rotate_key\t0.5\t0\r\n',
            b'\tANIM_rotate_key\t0.75\t90\r\n', b'\tANIM_rotate_key\t1\t90\r\n'])

    def test_rerun_is_a_no_op(self):
        fixed, _ = fix.fix_data(STEP % TABLE)
        self.assertEqual(fix.fix_data(fixed), (fixed, 0))

    def test_other_datarefs_are_untouched(self):
        for ref in (b'a380x/xp12/cockpit/first_officer_seat_height', TABLE + b'_x'):
            self.assertEqual(fix.fix_data(STEP % ref), (STEP % ref, 0))

    @unittest.skipUnless(OBJECTS.is_dir(), 'aircraft output not present')
    def test_installed_tables_are_fixed(self):
        for path in OBJECTS.rglob('*.obj'):
            self.assertEqual(fix.fix_data(path.read_bytes())[1], 0, path.name)


if __name__ == '__main__':
    unittest.main()
