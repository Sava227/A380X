"""Every input of the warning computer must have a source: a380x_fws_adapter.inc fills it, or it is listed here with the
reason. Ten inputs were declared, used by the rules and never filled until 24 Dec 2026, so their memos and cautions could
not appear."""
import re
import unittest
from pathlib import Path

AVIONICS = Path(__file__).resolve().parents[1] / 'native/avionics'
WITHOUT_SOURCE = {
    'vhf3_voice': 'the radio panels have no data mode of VHF 3 to leave',
    'in_cloud': 'X-Plane does not tell whether the aircraft is inside a cloud; ICE NOT DETECTED then follows the ice itself',
    'sd_fail_page': 'the warning computer writes it itself (a380x_fws.c)',
}


def fields():
    text = (AVIONICS / 'a380x_fws_signals.h').read_text(encoding='utf-8')
    body = re.search(r'typedef struct (?:\w+ )?\{((?:(?!typedef struct).)*?)\} FwsInputs;', text, re.S).group(1)
    names = []
    for statement in re.sub(r'/\*.*?\*/', '', body, flags=re.S).split(';'):
        statement = re.sub(r'^\s*(?:const\s+)?(?:unsigned\s+|signed\s+)?\w+\s+', '', statement, count=1)
        names += [m.group(1) for part in statement.split(',') if (m := re.match(r'\s*\*?(\w+)', part))]
    return names


class FwsInputs(unittest.TestCase):
    def test_every_input_has_a_source(self):
        names = fields()
        self.assertGreater(len(names), 200)
        adapter = (AVIONICS / 'a380x_fws_adapter.inc').read_text(encoding='utf-8')
        missing = [n for n in names if not re.search(r'in->%s\b' % n, adapter)]
        self.assertEqual(sorted(missing), sorted(WITHOUT_SOURCE))

    def test_no_input_is_read_before_it_is_set(self):
        """Every update starts from the defaults: above the line that sets an input, a rule sees only its default."""
        adapter = (AVIONICS / 'a380x_fws_adapter.inc').read_text(encoding='utf-8')
        body = adapter[adapter.index('static void fwsa_read_inputs('):]
        body = re.sub(r'/\*.*?\*/', '', body[:body.index('\n}\n')], flags=re.S)
        is_set, too_early = set(), []
        for m in re.finditer(r'in->(\w+)((?:\[(?:[^\[\]]|\[[^\[\]]*\])*\])*)(\s*=(?!=))?', body):
            if m.group(3):
                is_set.add(m.group(1))
            elif m.group(1) not in is_set and re.search(r'in->%s\b(?:\[[^=;]*\])?\s*=(?!=)' % m.group(1), body[m.end():]):
                too_early.append(m.group(1))
        self.assertGreater(len(is_set), 200)
        self.assertEqual(too_early, [])

    def test_the_names_stand_in_the_order_of_their_list(self):
        """Two lists side by side: an entry lost or doubled in one of them would shift every dataref behind it."""
        adapter = (AVIONICS / 'a380x_fws_adapter.inc').read_text(encoding='utf-8')
        numbers = re.findall(r'\bFR_\w+', re.search(r'enum \{([^}]*?)\bFR_COUNT', adapter).group(1))
        body = re.search(r'fwsa_names\[FR_COUNT\] = \{(.*?)\n\};', adapter, re.S).group(1)
        names = re.findall(r'"([^"]*)"', re.sub(r'/\*.*?\*/', '', body, flags=re.S))
        self.assertEqual(len(numbers), len(names))
        self.assertEqual(len(numbers), len(set(numbers)))
        for number, end in {'FR_PARK_BRAKE': 'parkbrake', 'FR_FUEL_PUMP': 'fuel_pump_on', 'FR_TCAS_ADVISORY': 'tcas_active_advisory',
                            'FR_HYD_1': 'hydraulic_pressure_1', 'FR_DOORS': 'door_open_ratio', 'FR_XPDR_MODE': 'transponder_mode',
                            'FR_PACK_FLOW': 'pack_flow', 'FR_OAT': 'outside_air_temp_degc', 'FR_BRAKE_ENERGY': 'brake_absorbed_rat'}.items():
            if number in numbers:
                self.assertTrue(names[numbers.index(number)].endswith(end), number)

    def test_a_button_let_go_while_the_plugin_was_off_is_not_held(self):
        """X-Plane does not tell a plugin that is off about the end of a command: PARK BRK stayed away for a brake button
        that was "held" for ever."""
        adapter = (AVIONICS / 'a380x_fws_adapter.inc').read_text(encoding='utf-8')
        plugin = (AVIONICS / 'a380x_avionics.c').read_text(encoding='utf-8')
        enable = plugin[plugin.index('int XPluginEnable(void)'):]
        self.assertIn('fwsa_enable();', enable[:enable.index('\n}\n')])
        self.assertRegex(adapter, r'fwsa_enable\(void\) \{ memset\(fwsa\.held, 0, sizeof\(fwsa\.held\)\); \}')


if __name__ == '__main__':
    unittest.main()
