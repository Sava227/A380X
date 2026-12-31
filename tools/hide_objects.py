#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tells X-Plane which objects it may leave out while nobody can see them, and which cast no shadow (docs/NO_CABIN.md).

Usage: hide_objects.py <aircraft folder> <output folder>   writes the changed A380X-XP12.acf there; the aircraft stays as it is
       hide_objects.py --in-place <aircraft folder>        changes the aircraft itself (keep a copy)
       hide_objects.py --undo <aircraft folder>            takes all of it out of the aircraft again
       hide_objects.py --check <aircraft folder>           writes nothing; exit code 1 when something is missing

Every object of the tables below gets a line P _obja/<n>/_obj_hide_dataref with a value of the A380XAvionics plugin
(native/avionics/a380x_hide.h): not 0 means that X-Plane does not draw it. The painted tube that stands in for the cabin
(tools/cabin_stand_in.py) comes right before the first object of the cabin, and the later ones get new numbers: transparent parts,
which other tools attach at the end, have to be drawn after it. Run it after every tool that adds objects or changes their flags:
they are found by their file names, a second run changes nothing. X-Plane and Plane Maker must not have the aircraft open."""
from __future__ import annotations

import collections
import os
import re
import shutil
import sys
from pathlib import Path

ACF = 'A380X-XP12.acf'
HIDE = 'a380x/xp12/hide/'
CABIN = ('interior/cabin/', 'interior/cabin-seats/')
STAND_IN = 'interior/cabin/cabin_a380x_stand_in.obj'            # it switches its own parts: always attached, never hidden
CLOSED = 'interior/cabin/cabin_a380x_stand_in_closed.obj'        # the one of the aircraft without a cabin (tools/make_no_cabin_acf.py)
LININGS = ('interior/cabin/cabin_a380x_pax_doors.obj', 'interior/cabin/cabin_a380x_upper_deck_door_surrounds.obj')
CARGO = 'interior/cargo/'
SLIDES = 'exterior/slides/a380x_slides.obj'

# Parts of the cockpit by the distance from which nobody misses them: far[n] of the plugin, hide_far_m in a380x_hide.h. Placed by
# measurement: when all that is hidden beyond a limit goes at once, no more than about ten pixels of a 1920 x 1080 picture change, from
# any side, by day and in the dark. What is in no group is always drawn. Never put a big surface here (floor, walls, ceiling,
# glareshield): one looks in through the windshield and out on the other side, and it turns bright. Nor a380x_mfd_screens with the
# live displays: nobody says what X-Plane does with a cockpit device whose object it leaves out.
FAR = (
    ('panel_a380_cockpit_aft_misc05_4k', 'panel_a380_cockpit_misc02', 'panel_a380_cockpit_pedestal03_4k',                # 30 m
     'panel_a380_cockpit_pedestal_screws_4k', 'panel_a380_cockpit_pushbuttons01_4k', 'decal_a380x_cockpit_decal_lovis', 'decal_decal_black_noemis'),
    ('cockpit_a380_cockpit_misc02_no_emis', 'cockpit_a380_cockpit_ovhd_screws_4k',                                       # 50 m
     'panel_a380_cockpit_mip_knob01_4k', 'panel_a380_cockpit_ovhd_knobs_fire_4k', 'panel_a380_cockpit_pedestal_knobs02_4k', 'decal_new_decal_noemis'),
    ('panel_a380_cockpit_mip_knobs_02_4k', 'panel_a380_cockpit_ovhd_knobs_emmis_4k',                                     # 80 m
     'panel_a380_cockpit_seatbelt_textile_4k', 'panel_a380_cockpit_sidewall_isolations_4k'),
    ('cockpit_a380_cockpit_pedestal_misc01_4k', 'panel_a380_cockpit_mip04_4k', 'panel_a380_cockpit_misc03_4k',           # 120 m
     'panel_a380_cockpit_ovhd_knobs_4k', 'panel_a380_cockpit_pedestal_knobs01_4k', 'panel_a380_mikes_cables_4k', 'decal_a380_pushbutton_decal'),
    ('cockpit_a380_cockpit_sidewall_misc01_4k', 'panel_a380_cockpit_aft_misc03_4k', 'panel_a380_cockpit_keyboard2',      # 180 m
     'panel_a380_cockpit_mip02_4k', 'panel_a380_cockpit_pedestal04_4k', 'panel_a380_cockpit_seats01_4k', 'panel_a380_cockpit_seats02_4k'),
    ('panel_a380_cockpit_aft_misc01_4k', 'panel_a380_cockpit_fcu_4k', 'panel_a380_cockpit_mip03_4k',                     # 260 m
     'panel_a380_cockpit_misc01_4k', 'panel_a380_cockpit_misc_stuff', 'panel_a380_cockpit_pedestal01_4k', 'panel_a380_cockpit_pedestal02_4k',
     'panel_a380_cockpit_window_structure_4k'),
    ('cockpit_a380_cockpit_rudder_4k', 'cockpit_a380_cockpit_sidewalls_frontshield_4k', 'cockpit_misc',                  # 400 m
     'panel_a380_cockpit_keyboard', 'panel_a380_cockpit_leather01_4k', 'panel_a380_cockpit_leather02_4k', 'panel_a380_cockpit_ovhd02_4k',
     'panel_a380_cockpit_seats03_4k', 'decal_a380_cockpit_sticker_8k', 'decal_a380x_cockpit_decal_emis'),
)
# Lettering lies on its panel, which casts the same shadow: 945 TRIS commands less in every shadow map. Not so the faces of the
# displays: the panels are open behind them, and the sun would shine through onto the floor.
FLAT = ('decal_a380_cockpit_sticker_8k', 'decal_a380_pushbutton_decal', 'decal_a380x_cockpit_decal_emis', 'decal_a380x_cockpit_decal_lovis',
        'decal_decal_black_noemis', 'decal_new_decal_noemis')

SHADOW_INSIDE, COCKPIT_OBJECT = 8, 2048         # _obj_flags: casts a shadow in inside views; the object with the manipulators, never hidden
STAND_IN_FLAGS = '9'                            # lit and casting shadows like the cabin: it keeps the sun out of the cockpit
FILE, FLAGS, SWITCH = '_v10_att_file_stl', '_obj_flags', '_obj_hide_dataref'
# The plugin works in the frame of the objects. They are attached here (feet) ...
PLACE = {'_v10_att_x_acf_prt_ref': 0.0, '_v10_att_y_acf_prt_ref': 0.0, '_v10_att_z_acf_prt_ref': 115.108, '_v10_att_psi_ref': 180.0,
         '_v10_att_phi_ref': 0.0, '_v10_att_the_ref': 0.0, '_v10_att_body': -1.0, '_v10_att_gear': -1.0, '_v10_att_wing': -1.0}
REFERENCE = {'acf/_cgY': 2.8, 'acf/_cgZ': 99.108}       # ... and X-Plane measures from here: hide_to_objects() has 0.853 m and 4.877 m

ROW = re.compile(r'P _obja/(\d+)/(\S+) ?(.*?)(\r?)$')
COUNT = re.compile(r'P _obja/count (\d+)(\r?)$')


def stem(path: str) -> str:
    return path.rsplit('/', 1)[-1].removesuffix('.obj')


FAR_OF = {name: n for n, names in enumerate(FAR) for name in names}


def is_cabin(path: str) -> bool:
    """What only somebody in the cabin or at its windows can see: floors, walls, stairs, seats; not the inner sides of the doors."""
    return path.startswith(CABIN) and path not in (*LININGS, STAND_IN, CLOSED)


def switch(path: str) -> str | None:
    """The value that hides this object, or None: it is always drawn."""
    if is_cabin(path):
        return HIDE + 'cabin'
    if path in LININGS:
        return HIDE + 'door_linings'
    if path.startswith(CARGO):
        return HIDE + 'cargo'
    if path == SLIDES:
        return HIDE + 'slides'
    return f'{HIDE}far[{FAR_OF[stem(path)]}]' if stem(path) in FAR_OF else None


def read(text: str) -> dict[int, dict[str, str]]:
    """The attached objects of an aircraft file: number -> its values. ValueError when their list is not complete."""
    objects, count = {}, None
    for line in text.split('\n'):
        if not line.startswith('P _obja/'):
            continue
        if row := ROW.match(line):
            values = objects.setdefault(int(row[1]), {})
            if row[2] in values:
                raise ValueError(f'object {row[1]} has {row[2]} twice')
            values[row[2]] = row[3]
        elif row := COUNT.match(line):
            count = int(row[1])
    if count is None or sorted(objects) != list(range(count)):
        raise ValueError(f'the objects are not numbered from 0 to their count ({len(objects)} objects, count {count})')
    for n, values in objects.items():
        if not values.get(FILE) or not values.get(FLAGS, '').isdigit():
            raise ValueError(f'object {n} has no file or no flags')
    return objects


def is_ours(values: dict[str, str]) -> bool:
    return values[FILE] == STAND_IN or values.get(SWITCH, '').startswith(HIDE)


def strip(text: str) -> str:
    """The aircraft file without our lines; what comes after the stand-in moves up."""
    objects, out = read(text), []
    gone = [n for n, values in sorted(objects.items()) if values[FILE] == STAND_IN]
    for line in text.split('\n'):
        if row := ROW.match(line):
            n = int(row[1])
            if n in gone or (row[2] == SWITCH and row[3].startswith(HIDE)):
                continue
            if gone and n > gone[0]:
                line = f'P _obja/{n - sum(g < n for g in gone)}/' + line.split('/', 2)[2]
        elif gone and (row := COUNT.match(line)):
            line = f'P _obja/count {len(objects) - len(gone)}{row[2]}'
        out.append(line)
    return '\n'.join(out)


def not_ready(text: str, objects: dict[int, dict[str, str]]) -> list[str]:
    """What makes the tables or the plugin's geometry wrong for this aircraft file"""
    names, wrong = {stem(values[FILE]) for values in objects.values()}, []
    lost = [name for name in (*FAR_OF, *FLAT, *map(stem, LININGS), stem(SLIDES)) if name not in names]
    if lost:
        wrong.append('not attached under this name (renamed? correct the tables of tools/hide_objects.py): ' + ', '.join(sorted(set(lost))))
    for what, there in (('the cabin', any(is_cabin(o[FILE]) for o in objects.values())), (CARGO, any(o[FILE].startswith(CARGO) for o in objects.values()))):
        if not there:
            wrong.append(f'{what} is not attached')
    for key, value in REFERENCE.items():
        found = re.search(rf'^P {key} (\S+)\r?$', text, re.M)
        if not found or abs(float(found[1]) - value) > 0.03:
            wrong.append(f'{key} is {found[1] if found else "missing"}, not {value}: correct hide_to_objects() in a380x_hide.h and REFERENCE here')
    for values in objects.values():
        path = values[FILE]
        if switch(path) is None:
            continue
        if not all(abs(float(values.get(key, 'nan')) - value) < 0.03 for key, value in PLACE.items()):
            wrong.append(f'{path} is attached at another place than the rest of the aircraft')
        if int(values[FLAGS]) & COCKPIT_OBJECT:
            wrong.append(f'{path} is the cockpit object: X-Plane cannot leave it out')
        if not values.get(SWITCH, HIDE).startswith(HIDE):
            wrong.append(f'{path} already has another {SWITCH}: {values[SWITCH]}')
    return wrong


def apply(text: str) -> str:
    """The aircraft file as it should be; the same text when it already is."""
    bare = strip(text)
    objects, out = read(bare), []
    if wrong := not_ready(bare, objects):
        raise ValueError('\n'.join(wrong))
    place = min(n for n, values in objects.items() if is_cabin(values[FILE]))
    stand_in = {**objects[place], FILE: STAND_IN, FLAGS: STAND_IN_FLAGS}
    for line in bare.split('\n'):
        if row := COUNT.match(line):
            line = f'P _obja/count {len(objects) + 1}{row[2]}'
        row = ROW.match(line)
        if not row:
            out.append(line)
            continue
        if int(row[1]) == place:                    # its first line: in front of it, once
            out += [f'P _obja/{place}/{key} {value}{row[4]}' for key, value in sorted(stand_in.items())]
            stand_in = {}
        n, path = int(row[1]) + (int(row[1]) >= place), objects[int(row[1])][FILE]
        if row[2] != FLAGS:
            out.append(f'P _obja/{n}/' + line.split('/', 2)[2])
            continue
        flags = int(row[3]) & ~SHADOW_INSIDE if stem(path) in FLAT else int(row[3])
        out.append(f'P _obja/{n}/{FLAGS} {flags}{row[4]}')
        if name := switch(path):
            out.append(f'P _obja/{n}/{SWITCH} {name}{row[4]}')
    new = '\n'.join(out)
    return text if in_order(read(new)) == in_order(read(text)) else new


def in_order(objects: dict[int, dict[str, str]]) -> list[dict[str, str]]:
    return [values for _n, values in sorted(objects.items())]


def undo(text: str) -> str:
    """The aircraft file without the switches and the stand-in, and with the shadows of the flat objects"""
    if not any(map(is_ours, read(text).values())):
        return text
    objects = read(bare := strip(text))

    def shadow(row):
        path = objects[int(row[1])][FILE]
        return f'P _obja/{row[1]}/{FLAGS} {int(row[2]) | SHADOW_INSIDE if stem(path) in FLAT else int(row[2])}'
    return re.sub(rf'^P _obja/(\d+)/{FLAGS} (\d+)', shadow, bare, flags=re.M)


def problems(text: str) -> list[str]:
    """What is not as this tool leaves it, object by object; for tools/validate_aircraft.py"""
    try:
        new, old = in_order(read(apply(text))), in_order(read(text))
    except ValueError as error:
        return str(error).split('\n')
    if new == old:
        return []
    old_by, out = collections.defaultdict(list), []
    for values in old:
        old_by[values[FILE]].append(values)
    for values in new:
        path, there = values[FILE], old_by[values[FILE]]
        if not there:
            out.append(f'{path} is not attached')
        for key in (FLAGS, SWITCH):
            out += [f'{path}: {key} is {o.get(key, "missing")}, should be {values.get(key, "missing")}' for o in there if o.get(key) != values.get(key)]
    return out or [f'{STAND_IN} does not come right before the cabin, or is attached twice']


def replace(path: Path, data: bytes) -> None:
    """Never half a file, and with the rights it had"""
    path.parent.mkdir(parents=True, exist_ok=True)
    part = path.with_name(path.name + '.part')
    part.write_bytes(data)
    if path.exists():
        shutil.copymode(path, part)
    os.replace(part, path)


def folders(argv: list[str], options: tuple[str, ...], usage: str) -> tuple[str | None, Path, Path]:
    """The command line of this tool and of make_no_cabin_acf.py: option, aircraft folder, folder to write to"""
    how = argv.pop(0) if argv[:1] and argv[0] in options else None
    if len(argv) != (1 if how else 2):
        sys.exit(usage)
    root = Path(argv[0]).resolve()
    target = root if how else Path(argv[1]).resolve()
    if not (root / ACF).is_file():
        sys.exit(f'{root}: no {ACF} here')
    if not how and (target == root or root in target.parents):
        sys.exit('The output folder lies inside the aircraft; use --in-place to change the aircraft itself')
    return how, root, target


def main(argv: list[str]) -> int:
    how, root, target = folders(argv, ('--in-place', '--undo', '--check'), __doc__)
    text = (root / ACF).read_bytes().decode('latin-1')          # Latin-1 keeps every byte as it is
    if how == '--check':
        wrong = problems(text)
        print(*wrong, 'hide switches: ' + (f'{len(wrong)} to correct' if wrong else 'complete'), sep='\n')
        return 1 if wrong else 0
    try:
        if how != '--undo' and not any((folder / 'objects' / STAND_IN).is_file() for folder in (root, target)):
            raise ValueError(f'objects/{STAND_IN} is missing: run tools/cabin_stand_in.py first')
        new = undo(text) if how == '--undo' else apply(text)
        objects = read(new)
    except ValueError as error:
        sys.exit(f'Nothing written: {error}')
    if new != text or target != root:
        replace(target / ACF, new.encode('latin-1'))
    counts = collections.Counter(values.get(SWITCH, 'always drawn') for values in objects.values())
    for name, n in sorted(counts.items()):
        print(f'{n:4} objects  {name}')
    print(('Changed: ' if new != text else 'Nothing to change: ') + str(target / ACF))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
