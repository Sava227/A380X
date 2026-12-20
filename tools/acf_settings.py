#!/usr/bin/env python3
"""Set the A380X's own values in an aircraft file (.acf). Plane Maker must not have the file open.

Usage: acf_settings.py <in.acf> <out.acf>     writes the result, lists every changed line
       acf_settings.py --check <file.acf>     says which values differ, exit code 1 when any does

Places: feet, x + right, y above and z behind the file's origin (the aircraft's objects: x = -x / 0.3048,
z = 115.108 - z / 0.3048). Door sills: M1L (3.052, 1.001, 28.85) m, M2L (3.579, 1.001, 18.65) m."""
import sys

SETTINGS = {
    # Ground equipment: A380XGround draws ours, at this aircraft's doors (docs/GROUND_EQUIPMENT.md).
    'acf/_no_default_chocks': '1',                         # our chocks instead of X-Plane's
    'acf/_has_bagg_1': '0',                                # X-Plane's own trucks do not come on top of ours
    'acf/_has_crew_1': '0',
    'acf/_has_crew_2': '0',
    'acf/_has_food_1': '0',
    'acf/_has_food_2': '0',
    'acf/_has_fuel_1': '0',
    'acf/_board_1/0': '-10.013000000',                     # jet bridge 1 at the sill of M1L (was 0.61 m too low)
    'acf/_board_1/1': '3.284000000',
    'acf/_board_1/2': '20.446000000',
    'acf/_board_2/0': '-11.742000000',                     # jet bridge 2 at the sill of M2L (was 1.23 m too low)
    'acf/_board_2/1': '3.284000000',
    'acf/_board_2/2': '53.920000000',
    'acf/_dock_door_selection/7': '2',                     # bridge 2 belongs to M2L, not M1R
    # Engines: 15 to 95 % thrust in about 2.8 s instead of 4.6 s, the slow start stays; flat rated above ISA; rolling.
    'acf/_spool_time_compressor_jet': '2.000000000',
    'acf/_starter_torque_rat': '0.045000000',
    'acf/_fuel_intro_time_jet': '50.000000000',
    'acf/_crit_alt_mtr': '1740.731079102',
    'acf/_roll_co': '0.015000000',
    # Outer ailerons fade to 45 % with speed instead of locking (the flight law counts on this much roll).
    'acf/_ailn2_rat2': '0.450000000',
}


def values(text):
    found = {}
    for number, line in enumerate(text.split('\n')):
        if line.startswith('P '):
            key, _, value = line[2:].rstrip('\r').partition(' ')
            if key in SETTINGS:
                assert key not in found, f'{key} stands twice in the file'
                found[key] = (number, value)
    missing = sorted(set(SETTINGS) - set(found))
    assert not missing, f'not in the file: {missing}'
    return found


def read(path):
    return open(path, encoding='utf-8', errors='surrogateescape', newline='').read()


def main(argv):
    if len(argv) != 2:
        sys.exit(__doc__)
    if argv[0] == '--check':
        wrong = [(k, v, SETTINGS[k]) for k, (_, v) in values(read(argv[1])).items() if float(v) != float(SETTINGS[k])]
        for key, is_value, wanted in wrong:
            print(f'{key}: {is_value}, wanted {wanted}')
        print('aircraft file:', f'{len(wrong)} values differ' if wrong else 'all values set')
        return 1 if wrong else 0
    text = read(argv[0])
    lines = text.split('\n')
    changed = 0
    for key, (number, value) in values(text).items():
        if float(value) == float(SETTINGS[key]):
            continue
        print(f'{key}: {value} -> {SETTINGS[key]}')
        lines[number] = f'P {key} {SETTINGS[key]}' + ('\r' if lines[number].endswith('\r') else '')
        changed += 1
    with open(argv[1], 'w', encoding='utf-8', errors='surrogateescape', newline='') as out:
        out.write('\n'.join(lines))
    print(f'{changed} lines changed')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
