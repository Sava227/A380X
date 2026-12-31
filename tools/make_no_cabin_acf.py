#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes the second aircraft file, A380X-XP12_NoCabin.acf: the same aircraft without a passenger cabin (docs/NO_CABIN.md).

Usage: make_no_cabin_acf.py <aircraft folder> <output folder>   writes the second file and its companions there
       make_no_cabin_acf.py --in-place <aircraft folder>        writes them into the aircraft
       make_no_cabin_acf.py --check <aircraft folder>           writes nothing; exit code 1 when something is missing or old

Nobody edits the second file: change A380X-XP12.acf, run tools/hide_objects.py, then this tool. It leaves out the objects of
the cabin and puts the closed stand-in (tools/cabin_stand_in.py) in their place; the other objects get new numbers, and the
menu shows " - no cabin" behind the name. All the rest is the same. X-Plane and X-Camera look for some files by the name of
the aircraft file: these are copied. Liveries, textures, sounds, plugins and settings belong to the folder and serve both."""
from __future__ import annotations

import sys
from pathlib import Path

import hide_objects as hide

NAME, SECOND = 'A380X-XP12', 'A380X-XP12_NoCabin'       # HIDE_NO_CABIN_FILE in a380x_hide.inc, A3I_SOUND_LIST_NO_CABIN
TITLE = ' - no cabin'
COMPANIONS = ('{}_cockpit.obj', '{}_vrconfig.txt', 'fmod/{}.snd', '{}_icon11.png', '{}_icon11_thumb.png',
              'liveries/*/{}_icon11.png', 'liveries/*/{}_icon11_thumb.png')
CAMERAS = 'X-Camera_{}.csv'                             # the pilot's own list as soon as it is there: never written over
# Not copied: {}_prefs.txt. X-Plane writes one for each aircraft file (hours, last livery).


def convert(text: str) -> str:
    """The second aircraft file, from the main one."""
    if wrong := hide.problems(text):
        raise ValueError(f'{hide.ACF} is not ready: run tools/hide_objects.py first\n' + '\n'.join(wrong[:5]))
    end = '\r\n' if '\r\n' in text else '\n'
    objects, stand_in = [], None
    for _n, values in sorted(hide.read(text).items()):
        path = values[hide.FILE]
        if hide.is_cabin(path) and stand_in is None:
            stand_in = {key: value for key, value in values.items() if key != hide.SWITCH}
            objects.append({**stand_in, hide.FILE: hide.CLOSED, hide.FLAGS: hide.STAND_IN_FLAGS})
        elif not hide.is_cabin(path) and path != hide.STAND_IN:
            objects.append(values)
    rows = sorted(f'P _obja/{n}/{key} {value}' for n, values in enumerate(objects) for key, value in values.items())    # as Plane Maker writes them
    rows.append(f'P _obja/count {len(objects)}')
    lines, names = text.split(end), 0
    first = next(i for i, line in enumerate(lines) if line.startswith('P _obja/'))
    lines = lines[:first] + rows + [line for line in lines[first:] if not line.startswith('P _obja/')]
    for i, line in enumerate(lines):
        if line.startswith('P acf/_name '):
            lines[i], names = line + TITLE, names + 1
    if names != 1:
        raise ValueError(f'{hide.ACF} has {names} lines acf/_name')
    return end.join(lines)


def companions(root: Path, *patterns: str) -> dict[str, Path]:
    """The files that have to exist once more under the second name: new path in the aircraft -> the file to copy"""
    return {source.with_name(source.name.replace(NAME, SECOND)).relative_to(root).as_posix(): source
            for pattern in patterns for source in sorted(root.glob(pattern.format(NAME)))}


def wanted(root: Path) -> dict[str, bytes]:
    """Everything that belongs to the second file: path in the aircraft -> contents"""
    text = convert((root / hide.ACF).read_bytes().decode('latin-1'))
    files = {SECOND + '.acf': text.encode('latin-1'), **{path: source.read_bytes() for path, source in companions(root, *COMPANIONS).items()}}
    files.update({path: source.read_bytes() for path, source in companions(root, CAMERAS).items() if not (root / path).is_file()})
    return files


def alone(root: Path) -> list[str]:
    """Files under the second name whose original is gone"""
    return [f'{path.relative_to(root).as_posix()}: there is no {original} beside it' for pattern in COMPANIONS
            for path in sorted(root.glob(pattern.format(SECOND))) if not (path.with_name(original := path.name.replace(SECOND, NAME))).is_file()]


def problems(root: Path) -> list[str]:
    """What is missing or not of the main file's age; for tools/validate_aircraft.py"""
    try:
        files = wanted(root)
    except ValueError as error:
        return str(error).split('\n')
    return [f'{path} is {"old" if (root / path).is_file() else "missing"}: run tools/make_no_cabin_acf.py' for path, data in files.items()
            if not (root / path).is_file() or (root / path).read_bytes() != data] + alone(root)


def main(argv: list[str]) -> int:
    how, root, target = hide.folders(argv, ('--in-place', '--check'), __doc__)
    if how == '--check':
        wrong = problems(root)
        print(*wrong, 'aircraft without a cabin: ' + (f'{len(wrong)} to correct' if wrong else 'complete'), sep='\n')
        return 1 if wrong else 0
    try:
        if not any((folder / 'objects' / hide.CLOSED).is_file() for folder in (root, target)):
            raise ValueError(f'objects/{hide.CLOSED} is missing: run tools/cabin_stand_in.py first')
        files = wanted(root)
    except ValueError as error:
        sys.exit(f'Nothing written: {error}')
    changed = {path: data for path, data in files.items() if not (target / path).is_file() or (target / path).read_bytes() != data}
    for path, data in changed.items():
        hide.replace(target / path, data)
        print(f'{path}: {len(data)} bytes')
    print(*alone(root), f'{len(changed)} files written to {target}' if changed else 'Nothing to change', sep='\n')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
