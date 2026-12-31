#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The aircraft's part of the taxi camera (docs/TAXI_CAMERA.md): puts it into an existing aircraft without a rebuild.

Usage: etacs_camera.py <aircraft folder> <output folder>   writes only the files that change; the aircraft stays as it is
       etacs_camera.py --in-place <aircraft folder>        changes the aircraft itself (keep a copy)
       etacs_camera.py --check <aircraft folder>           writes nothing; exit code 1 when something is missing

X-Plane's camera instrument goes into the aircraft file's 3-D panel, with the camera's values; its size and (empty) artwork
into cockpit/EFIS and cockpit_3d/EFIS; the pictures of our own aircraft into the plugin's folder etacs; the tooltips of the
two TAXI keys say what they do. Every change is listed, a second run changes nothing. X-Plane and Plane Maker must not have the aircraft open."""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import struct
import sys
import zlib

from avionics_panel_layout import ETACS_CAMERA_POS, ETACS_CAMERA_RECT

ACF = Path('A380X-XP12.acf')
CONTROLS = Path('objects/interior/cockpit-controls/a380x_cockpit_controls.obj')
CONFIG = Path(__file__).resolve().parents[1] / 'config/cockpit_controls.json'
TAXI_COMMANDS = ('a380x/xp12/efis/captain/taxi_toggle', 'a380x/xp12/efis/first_officer/taxi_toggle')
OTHER_COMMANDS = ('a380x/xp12/efis/captain/wx_toggle', 'a380x/xp12/efis/first_officer/wx_toggle',     # said INOP until the radar came
                  'a380x/xp12/kccu/captain/mailbox', 'a380x/xp12/kccu/first_officer/mailbox')         # had no function before CPDLC
SIZE = ETACS_CAMERA_RECT[2] - ETACS_CAMERA_RECT[0]
EFIS_FOLDERS = ('cockpit/EFIS', 'cockpit_3d/EFIS')     # X-Plane looks in the first for a 2-D panel, in the second for ours
OVERLAYS = Path(__file__).resolve().parents[1] / 'native/avionics/etacs'       # made by tools/etacs_overlay.py
OVERLAY_FOLDER = 'plugins/A380XAvionics/etacs'
OVERLAY_NAMES = ('wings.a3ov', 'fuselage.a3ov', 'nose_gear.a3ov')

# As Plane Maker writes it (the space after DATAREF and the empty line belong to it). The plugin shows the group while a
# display shows the cameras; otherwise, and without the plugin, X-Plane draws no second view. BUS_SRC 1: the bus that lives
# with DC ESS, DC 1 or DC 2.
GROUP_NAME = 'GROUP A380 ETACS CAMERA'
PANEL_GROUP = (
    GROUP_NAME + '\n'
    '  SHOW_EQUAL 1.000000 a380x/xp12/etacs/camera_shown\n'
    '  GROUP_OPEN\n'
    '  EFIS_camera camera.png\n'
    f'    POS {ETACS_CAMERA_POS[0]:.6f} {ETACS_CAMERA_POS[1]:.6f}\n'
    '    DATAREF \n'
    '    LIGHT_MODE MECHANICAL\n'
    '    LIGHT_RHEOSTAT -1\n'
    '    BUS_SRC 1\n'
    '    KEY_FRAME 0.000000 0.000000 1.000000\n'
    '    KEY_FRAME 1.000000 1.000000\n'
    '\n'
    'END_GROUP\n'
)
# The belly camera of a380x_etacs.h in the aircraft file's terms: feet from its origin (x right, y up, z aft), degrees. The
# plugin turns the camera every few frames; these are where it starts.
ACF_VALUES = {
    'acf/_EFIS_camera_xyz/0': 0.0,
    'acf/_EFIS_camera_xyz/1': -5.61,
    'acf/_EFIS_camera_xyz/2': 42.93,
    'acf/_camera_fov_zoom': 79.4,
    'acf/_camera_offset_the': -17.1,
}


def transparent_png(width: int, height: int) -> bytes:
    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', width, height, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(b'\0' * ((width * 4 + 1) * height), 9)) + chunk(b'IEND', b''))


def efis_files() -> dict[str, bytes]:
    """The instrument's own files: how large it is, and artwork that adds nothing to the picture."""
    return {
        'camera.txt': f'A\n750 version\ndx\tdy\t\tsize of display in pixels\n{SIZE}\t{SIZE}'.encode('ascii'),
        'camera.png': transparent_png(SIZE, SIZE),
        'camera-1.png': transparent_png(10, 10),
    }


def write_efis(folder: Path) -> None:
    folder.mkdir(parents=True, exist_ok=True)
    for name, data in efis_files().items():
        (folder / name).write_bytes(data)


def camera_groups(panel: str) -> list[str]:
    """The groups of a 3-D panel that hold a camera instrument, and loose cameras, as text with plain line ends."""
    panel = panel.replace('\r\n', '\n')
    groups = re.findall(r'^GROUP [^\n]*\n.*?^END_GROUP\n?', panel, re.M | re.S)
    loose = re.findall(r'^[^\n]*\bEFIS_camera\b[^\n]*', re.sub(r'^GROUP [^\n]*\n.*?^END_GROUP\n?', '', panel, flags=re.M | re.S), re.M)
    return [group for group in groups if re.search(r'\bEFIS_camera\b', group) or group.startswith(GROUP_NAME)] + loose


def panel_errors(root: Path, panel: str) -> list[str]:
    """What is wrong with the taxi camera of a packaged aircraft. One without a camera is complete: TAXI says so."""
    groups = camera_groups(panel)
    if not groups:
        return []
    if groups != [PANEL_GROUP]:
        return ['The 3-D panel holds a camera instrument that is not the taxi camera of tools/etacs_camera.py']
    wrong = [f'{folder}/{name}' for folder in EFIS_FOLDERS for name, data in efis_files().items()
             if not (root / folder / name).is_file() or (root / folder / name).read_bytes() != data]
    wrong += [f'{OVERLAY_FOLDER}/{name}' for name in OVERLAY_NAMES if not (root / OVERLAY_FOLDER / name).is_file()]
    return [f'Missing or different file of the taxi camera: {name}' for name in wrong]


def patch_acf(text: str) -> tuple[str, list[str]]:
    """The aircraft file with the camera, and a line for every change."""
    notes, lines = [], text.split('\n')
    found = set()
    for number, line in enumerate(lines):
        if not line.startswith('P acf/_'):
            continue
        key, _, value = line[2:].rstrip('\r').partition(' ')
        if key not in ACF_VALUES:
            continue
        if key in found:
            raise ValueError(f'{key} stands twice in the aircraft file')
        found.add(key)
        wanted = ACF_VALUES[key]
        if abs(float(value) - wanted) > 1e-4:          # the simulator writes the nearest 32 bit number
            lines[number] = f'P {key} {wanted:.9f}' + ('\r' if line.endswith('\r') else '')
            notes.append(f'{ACF}:{number + 1}: {key} {value} -> {wanted:.9f}')
    if len(found) != len(ACF_VALUES):
        raise ValueError(f'not in the aircraft file: {sorted(set(ACF_VALUES) - found)}')
    text = '\n'.join(lines)
    match = re.search(r'^PANEL_3D_BEGIN(\r?\n)(.*?)^PANEL_3D_END\r?$', text, re.M | re.S)
    if not match:
        raise ValueError('the aircraft file has no 3-D panel')
    end, panel = match.group(1), match.group(2)
    own = camera_groups(panel)
    if own == [PANEL_GROUP]:
        return text, notes
    if any(not group.startswith(GROUP_NAME + '\n') for group in own):
        raise ValueError('the 3-D panel already holds another camera instrument: ' + own[0].split('\n')[0])
    panel = re.sub(rf'^{re.escape(GROUP_NAME)}\r?\n.*?^END_GROUP\r?\n', '', panel, flags=re.M | re.S)
    first = text[:match.start(2)].count('\n') + panel.count('\n') + 1
    notes.append(f'{ACF}:{first}-{first + PANEL_GROUP.count(chr(10)) - 1}: {"replaced" if own else "new"}: {GROUP_NAME} ... END_GROUP')
    return text[:match.start(2)] + panel + PANEL_GROUP.replace('\n', end) + text[match.end(2):], notes


def patch_controls(text: str) -> tuple[str, list[str]]:
    """The cockpit's click targets with the tooltips that config/cockpit_controls.json gives the TAXI, WX and MAILBOX keys."""
    labels = {row['command']: row['label'] for row in json.loads(CONFIG.read_text(encoding='utf-8'))
              if row.get('command') in TAXI_COMMANDS + OTHER_COMMANDS}
    notes, lines, seen = [], text.split('\n'), set()
    for number, line in enumerate(lines):
        words = line.split('\t')
        if words[0] != 'ATTR_manip_command' or len(words) != 4 or words[2] not in labels:
            continue
        seen.add(words[2])
        wanted = labels[words[2]] + ('\r' if line.endswith('\r') else '')
        if words[3] != wanted:
            notes.append(f'{CONTROLS}:{number + 1}: {words[3].strip()} -> {labels[words[2]]}')
            lines[number] = '\t'.join((*words[:3], wanted))
    if not seen >= set(TAXI_COMMANDS):
        raise ValueError(f'{CONTROLS}: no click target for {sorted(set(TAXI_COMMANDS) - seen)}')
    return '\n'.join(lines), notes


def changes(root: Path) -> tuple[dict[Path, bytes], list[str]]:
    """Every file of the aircraft that is to change, with its new contents, and what changes."""
    result, notes = {}, []
    for name, patch in ((ACF, patch_acf), (CONTROLS, patch_controls)):
        # Latin-1 keeps every byte as it is, also in names that are not plain ASCII.
        text, said = patch((root / name).read_bytes().decode('latin-1'))
        if said:
            result[name] = text.encode('latin-1')
            notes += said
    files = {Path(folder) / name: data for folder in EFIS_FOLDERS for name, data in efis_files().items()}
    files.update({Path(OVERLAY_FOLDER) / name: (OVERLAYS / name).read_bytes() for name in OVERLAY_NAMES})
    for path, data in files.items():
        there = (root / path).is_file()
        if not there or (root / path).read_bytes() != data:
            result[path] = data
            notes.append(f'{path}: {"replaced" if there else "new"}, {len(data)} bytes')
    return result, notes


def main(argv: list[str]) -> int:
    how = argv.pop(0) if argv[:1] in (['--check'], ['--in-place']) else None
    if len(argv) != (1 if how else 2):
        sys.exit(__doc__)
    root = Path(argv[0]).resolve()
    if not (root / ACF).is_file():
        sys.exit(f'{root}: no {ACF} here')
    target = root if how else Path(argv[1]).resolve()
    if not how and (target == root or root in target.parents):
        sys.exit('The output folder lies inside the aircraft; use --in-place to change the aircraft itself')
    try:
        result, notes = changes(root)
    except (OSError, ValueError) as error:
        sys.exit(f'Nothing written: {error}')
    print(*notes, sep='\n', end='\n' if notes else '')
    if how == '--check':
        print('taxi camera:', f'{len(result)} files to change' if result else 'complete')
        return 1 if result else 0
    for name, data in result.items():
        path = target / name
        path.parent.mkdir(parents=True, exist_ok=True)
        part = path.with_name(path.name + '.part')     # never half an aircraft file
        part.write_bytes(data)
        os.replace(part, path)
    print(f'{len(result)} files written to {target}' if result else 'Nothing to change')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
