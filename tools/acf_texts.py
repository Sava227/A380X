#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The texts by which X-Plane's aircraft menu knows the aircraft: its name with the date of this version, a description, the
version. The date is the one in VERSION, so a pilot can say which A380X is installed. Exactly these three lines of the .acf
change; a second run changes nothing.

    python3 tools/acf_texts.py <aircraft folder>
"""
import re
import sys
from pathlib import Path

ACF = 'A380X-XP12.acf'
VERSION = Path(__file__).resolve().parents[1] / 'VERSION'


def texts(version: str) -> dict[str, str]:
    year, month, day = re.fullmatch(r'\d+\.\d+\.\d+(?:-\w+)?\.(\d{4})(\d{2})(\d{2})', version.strip()).groups()
    date = f'{year}-{month}-{day}'
    return {'P acf/_name': f'A380X XP12 ({date})', 'P acf/_descrip': "Airbus A380-842, based on FlyByWire's A380X", 'P acf/_version': date}


def patch(acf: str, version: str) -> tuple[str, list[str]]:
    said = []
    for key, value in texts(version).items():
        found = re.findall(rf'^{re.escape(key)} .*$', acf, re.M)
        if len(found) != 1:
            raise ValueError(f'{ACF} has {len(found)} lines {key}')
        old, new = found[0].rstrip('\r'), f'{key} {value}'
        if old != new:
            acf = acf.replace(found[0], found[0].replace(old, new))
            said.append(f'{old} -> {value}')
    return acf, said


if __name__ == '__main__':
    path = Path(sys.argv[1]) / ACF
    # Latin-1 keeps every byte as it is, also in names that are not plain ASCII.
    text, changed = patch(path.read_bytes().decode('latin-1'), VERSION.read_text(encoding='utf-8'))
    if changed:
        temporary = path.with_name(path.name + '.new')
        temporary.write_bytes(text.encode('latin-1'))
        temporary.chmod(path.stat().st_mode)
        temporary.replace(path)
    print('\n'.join(changed) or 'already there')
