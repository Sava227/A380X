"""Hardware panels: the C tables against the packaged command list, the cockpit's own controls and X-Plane's command list."""
import re
import unittest
from pathlib import Path

from avionics_provider import AVIONICS_COMMANDS, AVIONICS_DATAREFS, HARDWARE_COMMANDS
from cockpit_feedback_contract import COMMANDS as COCKPIT_COMMANDS, DATAREFS as COCKPIT_DATAREFS
from ovhd_lamps_contract import COMMANDS as LAMP_COMMANDS

PROJECT = Path(__file__).resolve().parents[1]
AVIONICS = PROJECT / 'native/avionics'
XPLANE = next((up / 'Resources/plugins' for up in PROJECT.parents if (up / 'Resources/plugins/Commands.txt').is_file()), None)


def table() -> str:
    """a380x_hardware.h with its shorthand written out."""
    text = re.sub(r'/\*.*?\*/', '', (AVIONICS / 'a380x_hardware.h').read_text(encoding='utf-8'), flags=re.S)
    text = re.sub(r'^#define (?:[^\n]*\\\n)*[^\n]*\n', '', text, flags=re.M)
    text = re.sub(r'HW_ADIRS\("(\d)"\)', lambda m: '{"adirs/ir%s_mode_", "IR", "off nav att", "", A380X_HW_TURN, 0, '
                  'HW_X "adirs/ir%s_mode", HW_X "adirs/ir%s_mode_down", HW_X "adirs/ir%s_mode_up"}' % ((m[1],) * 4), text)
    text = re.sub(r'HW_MASTER\((\d)\)', r'{"eng_master/\1_", "ENG", "off on", "", A380X_HW_MASTER, 0, 0, 0, 0}', text)
    for macro, steps in (('HW_LR', ('_left', '_right')), ('HW_UD', ('_down', '_up'))):
        text = re.sub(macro + r'\("([^"]+)"\)', lambda m, s=steps: f'HW_X "{m[1]}", HW_X "{m[1]}{s[0]}", HW_X "{m[1]}{s[1]}"', text)
    return re.sub(r'HW_X "', '"a380x/xp12/', re.sub(r'HW_FCU\("([^"]+)"\)', r'"a380x/xp12/fcu/\1"', text))


def commands_of_xplane() -> list[str]:
    text = table()
    return (['sim/autopilot/' + name for name in re.findall(r'HW_AP2?\("([^"]+)"', text)]
            + re.findall(r'\{"(sim/[^"]+)", A380X_HW_', text))


class HardwareContractTests(unittest.TestCase):
    def test_direct_positions_match_the_packaged_list(self):
        rows = re.findall(r'\{"([a-z_0-9/]+_)", "[^"]+", "([^"]+)"', table())
        self.assertEqual(sorted(path + key for path, keys in rows for key in keys.split()),
                         sorted(name.removeprefix('a380x/xp12/') for name in HARDWARE_COMMANDS))
        self.assertEqual(len(HARDWARE_COMMANDS), 113)

    def test_no_name_belongs_to_two_features(self):
        self.assertEqual(len(set(HARDWARE_COMMANDS)), len(HARDWARE_COMMANDS))
        for name in HARDWARE_COMMANDS:
            self.assertEqual(AVIONICS_COMMANDS.count(name), 1, name)
        self.assertFalse(set(HARDWARE_COMMANDS) & {*COCKPIT_COMMANDS, *LAMP_COMMANDS})

    def test_every_control_of_ours_exists(self):
        known = {*AVIONICS_COMMANDS, *AVIONICS_DATAREFS, *COCKPIT_COMMANDS, *COCKPIT_DATAREFS, *LAMP_COMMANDS}
        used = set(re.findall(r'"(a380x/xp12/[a-z_0-9/]+)"', table()))
        self.assertGreater(len(used), 90)
        self.assertEqual(sorted(used - known), [])

    @unittest.skipIf(XPLANE is None, 'X-Plane is not around this project')
    def test_every_command_and_dataref_of_xplane_exists(self):
        commands = {line.split()[0] for line in (XPLANE / 'Commands.txt').read_text(encoding='utf-8').splitlines() if line.strip()}
        datarefs = {line.split()[0] for line in (XPLANE / 'DataRefs.txt').read_text(encoding='utf-8').splitlines() if line.strip()}
        stock = commands_of_xplane()
        self.assertEqual(len(stock), 80)
        self.assertEqual(sorted(set(stock) - commands), [])
        source = (AVIONICS / 'a380x_hardware.inc').read_text(encoding='utf-8') + table()
        self.assertEqual([name for name in re.findall(r'"(sim/(?:cockpit2?|flightmodel2?|joystick|operation|time|aircraft)/[^"]+)"', source)
                          if name not in datarefs], [])

    def test_the_document_names_what_exists(self):
        text = (PROJECT / 'docs/HARDWARE.md').read_text(encoding='utf-8')
        known = {*AVIONICS_COMMANDS, *AVIONICS_DATAREFS, *COCKPIT_COMMANDS, *COCKPIT_DATAREFS, *LAMP_COMMANDS}
        for name in re.findall(r'`(a380x/xp12/[a-z_0-9/]+)`', text):
            self.assertIn(name, known)
        documented = [path + position for row in re.findall(r'^\| (`[a-z_0-9/]+_`.*)$', text, flags=re.M)
                      for path in re.findall(r'`([^`]+)`', row.split('|')[0]) for position in re.findall(r'`([^`]+)`', row.split('|')[1])]
        self.assertEqual(sorted('a380x/xp12/' + name for name in documented), sorted(HARDWARE_COMMANDS))
        # the standard commands of the other tables; "_down" stands for the name before it with that ending, "gpss" for its neighbour
        taken = {*commands_of_xplane(), *re.findall(r'"(sim/autopilot/[a-z_0-9]+)"', (PROJECT / 'native/afs/afs_config.h').read_text()
                                                    + (AVIONICS / 'a380x_fcu_authority.inc').read_text()),
                 *re.findall(r'\{"(sim/[a-z_0-9/]+)", HWK_', (AVIONICS / 'a380x_hw_keys.h').read_text(encoding='utf-8')),     # engine switches and brake key
                 'sim/starters/shut_down'}      # X-Plane's own does the right thing here
        count = 0
        for cell in re.findall(r'^\| (`sim/[^|]+)\|', text, flags=re.M):
            last = ''
            for word in re.findall(r'`([^`]+)`', cell):
                last = word if word.startswith('sim/') else re.sub(r'_[a-z]+$', word, last) if word[0] == '_' else last.rpartition('/')[0] + '/' + word
                self.assertIn(last, taken)
                count += 1
        self.assertGreater(count, 50)


if __name__ == '__main__':
    unittest.main()
