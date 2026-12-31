#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes the E/WD in the cockpit clickable: a click opens or closes its window, as on the PFD and the ISIS.

    python3 tools/ewd_click_area.py <aircraft folder>            puts it in; a second run changes nothing
    python3 tools/ewd_click_area.py <aircraft folder> --check    writes nothing; exit code 1 when it is missing

The other screens are cockpit devices that take a click themselves. The E/WD is a piece of the panel texture, so its face in
a380x_cockpit_controls.obj gets a manipulator with the plugin's command (docs/EWD_DEVELOPMENT.md). The face is found by its
place in the panel texture. build_cockpit_controls.py writes the same two lines into a new object. X-Plane must be closed."""
import argparse
import os
from pathlib import Path

from avionics_panel_layout import EWD_PANEL_RECT, PANEL_SIZE
from build_cockpit_controls import EWD_MANIPULATOR

CONTROLS = Path('objects/interior/cockpit-controls/a380x_cockpit_controls.obj')


def face(lines: list[str]) -> int:
    """The line that draws the E/WD: six indices of the panel texture that span exactly its rectangle."""
    places, indices, draws, panel = [], [], [], False
    for number, line in enumerate(lines):
        word = line.split()
        if not word:
            continue
        if word[0] == 'VT':
            places.append((float(word[7]) * PANEL_SIZE[0], float(word[8]) * PANEL_SIZE[1]))
        elif word[0] in ('IDX', 'IDX10'):
            indices += map(int, word[1:])
        elif word[0] in ('ATTR_cockpit', 'ATTR_cockpit_region'):
            panel = True
        elif word[0] in ('ATTR_no_cockpit', 'ATTR_cockpit_device'):
            panel = False
        elif word[0] == 'TRIS' and panel and word[2] == '6':
            draws.append((number, int(word[1])))
    left, bottom, right, top = EWD_PANEL_RECT
    found = []
    for number, start in draws:
        across, up = zip(*(places[i] for i in indices[start:start + 6]))
        if max(abs(min(across) - left), abs(max(across) - right), abs(min(up) - bottom), abs(max(up) - top)) < 0.2:
            found.append(number)
    if len(found) != 1:
        raise ValueError(f'{len(found)} faces show the E/WD in {CONTROLS}, expected one')
    return found[0]


def patch(text: str) -> str:
    """The object with the manipulator; the same text when it has it."""
    lines = text.split('\n')
    at = face(lines)
    end = '\r' if lines[at].endswith('\r') else ''
    if lines[at - 1].rstrip('\r') == EWD_MANIPULATOR:
        return text
    lines[at:at + 1] = [EWD_MANIPULATOR + end, lines[at], 'ATTR_manip_none' + end]
    return '\n'.join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('aircraft', type=Path)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args(argv)
    path = args.aircraft / CONTROLS
    before = path.read_bytes()
    after = patch(before.decode('latin-1')).encode('latin-1')
    if after == before:
        print('The E/WD in the cockpit is clickable already.')
        return 0
    if args.check:
        print('The E/WD in the cockpit is not clickable yet: run this without --check.')
        return 1
    new = path.with_name(path.name + '.new')
    new.write_bytes(after)
    os.replace(new, path)
    print(f'{CONTROLS}: a click on the E/WD opens or closes its window now.')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
