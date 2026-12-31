#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""One version for everything: the text of the file VERSION, which every build script gives to its compilers
(native/a380x_version.h). By hand: does every plugin of a finished aircraft carry the same one? The pilot of an aircraft
where they differ is told that its files are mixed, so this has to be true before an aircraft is given away. Nor may it hold a
display helper's log, which is about the computer it was written on.

    python3 tools/aircraft_version.py <aircraft folder>
    python3 tools/aircraft_version.py --flag              the compiler's flag, for the build scripts that are no Python
"""
from pathlib import Path
import re
import sys

PROJECT = Path(__file__).resolve().parents[1]
MARK = b'A380X version: '        # A380X_VERSION_MARK
# The files that must agree. A380XWasm (FlyByWire's modules) has a version of its own.
PLUGINS = ('A380XAFS', 'A380XAileronDatarefs', 'A380XAvionics', 'A380XDoors', 'A380XGround', 'A380XOIT', 'A380XTrim')
HELPERS = ('A380XAvionics/mac_x64/A380XDisplayHost', 'A380XAvionics/win_x64/A380XDisplayHost.exe')


def version(project: Path = PROJECT) -> str:
    """Empty when there is no such file, or something else in it: the build then says "unknown" and works."""
    try:
        text = (project / 'VERSION').read_text(encoding='utf-8').strip()
    except (OSError, UnicodeDecodeError):
        return ''
    return text if re.fullmatch(r'[0-9A-Za-z][0-9A-Za-z.+-]{0,38}', text) else ''


def flags(project: Path = PROJECT) -> list[str]:
    """What a build script adds to the compiler's flags."""
    text = version(project)
    return [f'-DA380X_VERSION="{text}"'] if text else []


def versions_in(binary: bytes) -> set[str]:
    """Every version a program file carries: one for each architecture in it, all the same in a sound build."""
    return {found.decode() for found in re.findall(re.escape(MARK) + rb'([0-9A-Za-z][0-9A-Za-z.+-]*)', binary)}


def check(aircraft: Path) -> tuple[list[str], bool]:
    """The version of every file of ours, and whether all of them have the same one."""
    lines, seen = [], set()
    files = [aircraft / 'plugins' / name / system / f'{name}.xpl' for name in PLUGINS for system in ('mac_x64', 'win_x64')]
    for path in [*files, *(aircraft / 'plugins' / name for name in HELPERS)]:
        found = versions_in(path.read_bytes()) if path.is_file() else None
        seen.add('missing' if found is None else ' and '.join(sorted(found)) or 'none')
        lines.append(f'{path.relative_to(aircraft / "plugins")}: '
                     + ('missing' if found is None else ' and '.join(sorted(found)) or 'no version (an older build)'))
    return lines, len(seen) == 1 and not seen & {'missing', 'none', 'unknown'}


def mixed(aircraft: Path) -> list[str]:
    """What differs among the files that are there; empty when they agree, also when all of them are from before the versions."""
    lines = [line for line in check(aircraft)[0] if not line.endswith(': missing')]
    return lines if len({line.split(': ', 1)[1] for line in lines}) > 1 else []


def logs(aircraft: Path) -> list[str]:
    """What the display helpers have written beside themselves, on this computer and for nobody else."""
    names = [f'plugins/{Path(helper).parent}/display-host.log' for helper in HELPERS]
    return [name for name in names if (aircraft / name).is_file()]


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    if sys.argv[1] == '--flag':
        print(*flags())
        sys.exit()
    said, same = check(Path(sys.argv[1]))
    print('\n'.join(said))
    wrong = [] if same else ['These files do not have one version: build every plugin and both display helpers again from the same source']
    if private := logs(Path(sys.argv[1])):
        wrong.append('Logs of this computer, not for others; delete them in the aircraft that is given away: ' + ', '.join(private))
    if wrong:
        sys.exit('\n'.join(wrong))
