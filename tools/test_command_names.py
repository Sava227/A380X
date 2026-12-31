# SPDX-License-Identifier: GPL-3.0-or-later
import re
import unittest

import command_names

OBJ = """A
800
OBJ
ATTR_manip_command\thand\ta380x/xp12/elec/bat1_toggle\tBAT 1 - ON / AUTO
ATTR_manip_command\thand\ta380x/xp12/elec/drive1_cover_toggle\tDRIVE 1 guard - click to open/close, or hold and drag down/up to move it
ATTR_manip_command\thand\tsim/lights/nav_lights_toggle\tNAV
ATTR_manip_command_knob\trotate_small\ta380x/xp12/rmp/1/vhf1_knob_up\ta380x/xp12/rmp/1/vhf1_knob_down\tRMP 1 VHF1 - push: reception on / off, turn: volume
ATTR_manip_command\tbutton\ta380x/xp12/rmp/1/vhf1_knob_push\tRMP 1 VHF1 - push: reception on / off, turn: volume
ATTR_manip_command_switch_up_down hand a380x/xp12/wipers/captain_selector_right a380x/xp12/wipers/captain_selector_left CAPT WIPER - OFF / SLOW / FAST
ATTR_manip_none
"""


class CommandNames(unittest.TestCase):
    def test_tooltips_become_names(self):
        names = command_names.names({'first.obj': OBJ, 'old.obj': OBJ.replace('BAT 1 - ON / AUTO', 'an older text')})
        for name, text in {'elec/bat1_toggle': 'BAT 1 - ON / AUTO', 'elec/bat1_on': 'BAT 1: ON', 'elec/bat1_off': 'BAT 1: OFF',
                           'elec/drive1_cover_toggle': 'DRIVE 1 guard - open / close', 'elec/drive1_cover_open': 'DRIVE 1 guard: open the cover',
                           'rmp/1/vhf1_knob_up': 'RMP 1 VHF1 volume: up', 'rmp/1/vhf1_knob_down': 'RMP 1 VHF1 volume: down',
                           'rmp/1/vhf1_knob_push': 'RMP 1 VHF1 - reception on / off', 'wipers/captain_selector_right': 'CAPT WIPER - OFF / SLOW / FAST: right',
                           'wipers/captain_selector_left': 'CAPT WIPER - OFF / SLOW / FAST: left'}.items():
            self.assertEqual(names[name], text)
        self.assertNotIn('sim/lights/nav_lights_toggle', names)
        self.assertNotIn('elec/drive1_cover_on', names)
        self.assertNotIn('wipers/captain_selector_right_on', names)
        self.assertEqual(list(names), sorted(names))

    def test_a_text_that_c_or_x_plane_cannot_take_is_refused(self):
        with self.assertRaises(ValueError):
            command_names.names({'a.obj': OBJ.replace('BAT 1 - ON / AUTO', 'BAT 1 \u2013 ON')})

    def test_header(self):
        self.assertIn('{"a", "say \\"b\\" \\\\"},', command_names.header({'a': 'say "b" \\'}))
        rows = re.findall(r'^    \{"([^"]+)", "(.+)"\},$', command_names.HEADER.read_text(encoding='ascii'), re.M)
        self.assertGreater(len(rows), 700)
        self.assertEqual([n for n, _ in rows], sorted(n for n, _ in rows))
        self.assertEqual([t for _, t in rows if re.search(r'click|drag|\bmouse\b', t)], [])


if __name__ == '__main__':
    unittest.main()
