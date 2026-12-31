#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Readable names for our commands in X-Plane's keyboard and joystick settings.

Most commands were made with their own path as the text beside them. The cockpit objects say in words what the same commands do:
their tooltips. This tool collects them for native/avionics/a380x_command_names.h; a380x_commands.h looks a command up there when
it comes without a text. What has no tooltip is written below; for anything newer the plugin makes a text from the path.

    python3 tools/command_names.py <aircraft folder>            writes the header
    python3 tools/command_names.py <aircraft folder> --check    says whether it is up to date
"""
import re
import sys
from pathlib import Path

ROOT = 'a380x/xp12/'
HEADER = Path(__file__).resolve().parents[1] / 'native/avionics/a380x_command_names.h'
LONGEST = 110
# manipulators with one command, and with two: the first turns up or right, the second down or left
ONE, TWO = {'ATTR_manip_command'}, {'ATTR_manip_command_knob', 'ATTR_manip_command_switch_up_down', 'ATTR_manip_command_switch_left_right'}
FIRST = 'interior/cockpit-controls/a380x_cockpit_controls.obj'     # its texts go before those of older objects

BY_HAND = {
    'adirs/align_now': 'ADIRS - align now, without the waiting time',
    'adirs/captain_ir_toggle': "ATT HDG for the captain - own IR / IR 3",
    'adirs/captain_adr_toggle': "AIR DATA for the captain - own ADR / ADR 3",
    'adirs/first_officer_ir_toggle': "ATT HDG for the first officer - own IR / IR 3",
    'adirs/first_officer_adr_toggle': "AIR DATA for the first officer - own ADR / ADR 3",
    'apu/start': 'APU START - pushbutton',
    'ecam/sd/cruise': 'ECAM CRUISE page',
    'ecam/sd/next_page': 'ECAM - next page',
    'ecam/sd/popup': 'ECAM SD - open or close its window',
    'elec/ac_ess_feed_on': 'AC ESS FEED: NORM', 'elec/ac_ess_feed_off': 'AC ESS FEED: ALTN',
    'elec/drive_reset_all': 'DRIVE 1 to 4 - connect again (maintenance on the ground)',
    'elec/gpu_connect_toggle': 'Ground power - connect / disconnect',
    'elec/rat_stow': 'RAT - put it back in (maintenance on the ground)',
    'elec/preset/1': 'Cockpit preset 1 - cold and dark', 'elec/preset/2': 'Cockpit preset 2 - powered',
    'elec/preset/3': 'Cockpit preset 3 - ready for pushback', 'elec/preset/4': 'Cockpit preset 4 - ready for taxi',
    'elec/preset/5': 'Cockpit preset 5 - ready for take-off', 'elec/preset/cancel': 'Cockpit preset - stop',
    'elec/preset/expedite_toggle': 'Cockpit presets - quick / normal pace',
    'fcu/ap_disconnect': 'Autopilot - instinctive disconnect', 'fcu/athr_disconnect': 'Autothrust - instinctive disconnect',
    'glareshield/atc_receive_normal': 'ATC MSG light and tone - test, normal message',
    'glareshield/atc_receive_urgent': 'ATC MSG light and tone - test, urgent message',
    'ovhd/pb/emer_exit_lt_off': 'EMER EXIT LT OFF light',
}
BY_HAND.update({'clock/set_field_next': 'CLOCK SET - next field', 'clock/set_up': 'CLOCK SET - increase', 'clock/set_down': 'CLOCK SET - decrease',
                'fcu/ls_captain_toggle': 'CAPT LS - landing system scales on / off',
                'fcu/ls_first_officer_toggle': 'FO LS - landing system scales on / off',
                'cockpit/captain_side_handle_toggle': 'CPT side handle - fold / unfold',
                'cockpit/first_officer_side_handle_toggle': 'FO side handle - fold / unfold'})
BY_HAND.update({f'elec/drive{n}_reset': f'DRIVE {n} - connect again (maintenance on the ground)' for n in range(1, 5)})
# what a tooltip says about the mouse, and what is left of it for a key
MOUSE = {'click to open/close, or hold and drag down/up to move it': 'open / close', ' (point at the MFD to move the cursor)': '',
         ' (click at MFD cursor)': '', 'FIRST_OFFICER ': 'FO '}
# electrical commands without a tooltip that belong to one that has it: <name>_toggle
STATES = {'_on': 'ON', '_off': 'OFF', '_cover_open': 'open the cover', '_cover_close': 'close the cover'}


def manipulators(text: str):
    """(command, tooltip, direction) of every manipulator that sends commands."""
    for line in text.splitlines():
        word = line.split()
        if word and word[0] in ONE:
            yield word[2], ' '.join(word[3:]), ''
        elif word and word[0] in TWO:
            up = 2
            yield word[up], ' '.join(word[up + 2:]), ': up'
            yield word[up + 1], ' '.join(word[up + 2:]), ': down'


def names(objects: dict[str, str]) -> dict[str, str]:
    """Command (without ROOT) -> text. objects: path -> text of the .obj files, the most important first."""
    found: dict[str, str] = {}
    for text in objects.values():
        for command, tip, way in manipulators(text):
            name = command.removeprefix(ROOT)
            if command == name or not tip or name in found:
                continue
            for mouse, key in MOUSE.items():
                tip = tip.replace(mouse, key)
            if tip == 'pushbutton - pushbutton':
                continue
            end = name.rsplit('_', 1)[-1].rsplit('/', 1)[-1]
            if ' - push: reception on / off, turn: volume' in tip:
                found[name] = tip.split(' - ')[0] + (' volume' + way if way else ' - reception on / off')
            else:
                found[name] = tip + ({'left': ': left', 'right': ': right'}.get(end, way) if way else '')
    result = dict(found)
    for name, tip in found.items():
        if name.startswith('elec/') and name.endswith('_toggle'):
            stem = name.removesuffix('_toggle').removesuffix('_cover')
            for state, says in STATES.items():
                if name.endswith('_cover_toggle') == state.startswith('_cover'):
                    result.setdefault(stem + state, f'{tip.split(" - ")[0]}: {says}')
    result.update(BY_HAND)
    for name, text in result.items():
        if not re.fullmatch(r'[a-z0-9_/]+', name) or not text.isascii() or not text.isprintable() or len(text) > LONGEST:
            raise ValueError(f'{name}: "{text}" cannot be used')
    return dict(sorted(result.items()))


def header(table: dict[str, str]) -> str:
    rows = ''.join('    {"%s", "%s"},\n' % (n, t.replace('\\', '\\\\').replace('"', '\\"')) for n, t in table.items())
    return ('/* SPDX-License-Identifier: GPL-3.0-or-later\n'
            ' * Made by tools/command_names.py from the tooltips of the cockpit objects: do not change it by hand.\n'
            f' * Command without "{ROOT}", its text in X-Plane\'s keyboard and joystick settings; sorted for a binary search. */\n'
            'static const struct { const char *name, *text; } a380x_command_names[] = {\n' + rows + '};\n')


def of_aircraft(aircraft: Path) -> dict[str, str]:
    paths = sorted((aircraft / 'objects').rglob('*.obj'), key=lambda p: (not p.as_posix().endswith(FIRST), p.as_posix()))
    if not paths or not paths[0].as_posix().endswith(FIRST):
        raise SystemExit(f'{aircraft} has no objects/{FIRST}')
    return names({p.as_posix(): p.read_text(encoding='latin-1') for p in paths})


if __name__ == '__main__':
    table = of_aircraft(Path(sys.argv[1]))
    text = header(table)
    same = HEADER.is_file() and HEADER.read_text(encoding='ascii') == text
    if '--check' in sys.argv[2:]:
        print('up to date' if same else 'OLD: run it without --check')
        sys.exit(not same)
    if not same:
        HEADER.write_text(text, encoding='ascii')
    print(f'{len(table)} names, the longest has {max(map(len, table.values()))} letters' + ('' if same else ', written'))
