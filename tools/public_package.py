#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Make the aircraft folder for everybody, the one that is zipped and posted (docs/PUBLIC_RELEASE.md).

The owner's aircraft holds things that nobody may pass on or that are nobody else's business: FlyByWire's modules and
recordings, Laminar's sound bank, private liveries, preferences, logs. So nothing is taken away from it: a new folder is made,
and only what the list IN names goes in. A file that no list knows stops the tool until somebody has decided about it.

    python3 public_package.py <assembled aircraft> <new folder>/A380X-XP12 [--extra DIR] [--without-voices]
    python3 public_package.py --check <public aircraft>            all checks again: after unpacking the zip, before an upload
    python3 public_package.py --compare NAMES <public aircraft>    every difference from a list of file names, with the reason

<assembled aircraft>: complete, with the plugins of this source tree in it; it is only read. --extra: a folder with
liveries/<name>/Preview.png, for liveries that have lost theirs. --without-voices: see public_sounds.py.
On a Mac the new files are clones, which need no disk space. The folder gets its name only when every check is content.
"""
from __future__ import annotations

import argparse
import collections
import ctypes
import functools
import getpass
import io
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import aircraft_version  # noqa: E402
import avionics_provider  # noqa: E402
import public_sounds  # noqa: E402
import quick_views  # noqa: E402
import validate_aircraft  # noqa: E402
from texture_sets import attached  # noqa: E402

NAME, SOURCE = 'A380X-XP12', Path(__file__).resolve().parents[1]         # the installer and the plugins look for this name
ACF = (NAME + '.acf', NAME + '_NoCabin.acf')
# The owner has their painters' permission. All others stay on his computer.
LIVERIES = ('Emirates A6-EUI', 'Lufthansa D-AIMM Old Livery', 'Malaysia Airlines 9M-MNA', 'Thai Airways HS-TUA')
AVIONICS, KIT = 'plugins/A380XAvionics/', 'plugins/A380XAvionics/{mac,win}_x64/xp-kit/'
READER, PYTHON = 'the airport map', 'Python for the airport map on Windows, complete as python.org gives it out'

# What goes in, and who needs it. {a,b}: one of them; *: anything in one folder; **: in folders below as well. A name
# without a star must be there. Objects and pictures are not listed: used_files() asks the two aircraft files for them.
IN = (
    (NAME + '{,_NoCabin}.acf', 'the aircraft, and the same one without a cabin'),
    (NAME + '{,_NoCabin}_{cockpit.obj,vrconfig.txt}', 'X-Plane: cockpit, seats for VR'),
    ('X-Camera_' + NAME + '{,_NoCabin}.csv', 'the ready views, for the plugin X-Camera'),
    ('airfoils/*.afl', 'the flight model'),
    ('cockpit{,_3d}/-PANELS-/Panel.png', 'X-Plane: the panel'),
    ('cockpit{,_3d}/EFIS/camera{.txt,.png,-1.png}', 'the taxi camera'),
    ('{animation-providers/aileron-dance,avionics-providers/fbw-avionics}-v1.json', 'validate_aircraft.py: checksums'),
    *((f'plugins/{name}/{{mac,win}}_x64/{name}.xpl', 'a plugin') for name in aircraft_version.PLUGINS),
    ('plugins/A380X{Avionics,Trim}/build-report.json', 'validate_aircraft.py: what the plugin was made from'),
    ('plugins/FlyWithLua/Modules/a380x_{aileron_dance,hydraulic_surfaces}.lua', 'validate_aircraft.py: the plugin does the same'),
    ('plugins/FlyWithLua/Scripts (required)/A380X_XP12_{Ailerons,Hydraulics}.lua', 'validate_aircraft.py: the plugin does the same'),
    (AVIONICS + 'mac_x64/A380XDisplayHost', 'the displays on a Mac'),
    (AVIONICS + 'win_x64/{A380XDisplayHost.exe,WebView2Loader.dll,WebView2-LICENSE.txt}', 'the displays on Windows'),
    (AVIONICS + 'etacs/{fuselage,nose_gear,wings}.a3ov', 'the taxi camera'),
    (KIT + '{pfd,nd,mfd,sd,efb}.html', 'the displays'),
    (KIT + '{airport-reader.js,airport_worker.py,nd_airport_preview.py}', READER),
    (KIT + '{LICENSE,flypad-licenses.txt,flypad-notice.txt,Fonts/efb/OFL.txt}', 'licences of the displays'),
    (KIT + 'Fonts/fbw-a380x/{FBW-Display-EIS-A380,FBW-Display-EIS-A380-SlashedZero,NDChrono}.ttf', 'the displays'),
    (KIT + 'Fonts/efb/{AirbusRMP,JetBrainsMono-Regular,Inter-{Regular,SemiBold},Manrope-{Light,Regular,Medium,SemiBold,Bold}}.ttf',
     'the flyPad'),
    (KIT + 'Images/fbw-a380x/{Engine-Hyd-Bleed-Dithered,HYD_8-7_TRIMMED,SD_COND,SD_ELEC_AC_ENG,SD_FCTL_TAIL,SD_FCTL_WING,'
     'SD_FUEL_BG,SD_FUEL_BG_TRIM,SD_FUEL_ENG_L,SD_FUEL_ENG_R,oans/oans-cross,oans/oans-flag,Common/fbw-tail}.png', 'the displays'),
    (KIT + 'Images/fbw-a380x/Common/thalesTest.svg', 'the displays'),
    (AVIONICS + 'win_x64/python/{python.exe,pythonw.exe,python.cat,python3.dll,python314.dll,python314.zip,python314._pth,'
     'LICENSE.txt,sqlite3.dll,libcrypto-3.dll,libssl-3.dll,libffi-8.dll,libtommath.dll,vcruntime140.dll,vcruntime140_1.dll}', PYTHON),
    (AVIONICS + 'win_x64/python/*.pyd', PYTHON),
    ('sounds/extra/' + NAME + '.snd', 'the installer: which of X-Plane\'s own A330 sounds play when'),
    ('sounds/extra/A380X_fbw_sounds.lua', 'the installer: for a computer that has FlyByWire\'s sounds'),
    *((f'liveries/{name}/{NAME}{{,_NoCabin}}_icon11*.png', 'pictures for X-Plane\'s list of liveries') for name in LIVERIES),
)
# What the tool writes itself, so that nothing of the owner's comes in: where in the source tree it lies.
FROM_SOURCE = {
    'README.txt': 'docs/aircraft/README.txt', 'changelog.txt': 'docs/aircraft/changelog.txt',
    'fcu-calibration.ini': 'config/fcu-calibration.ini', 'plugins/A380XDoors/door_timing.ini': 'native/doors/door_timing.ini',
    **{f'licenses/{name}': f'docs/aircraft/licenses/{name}' for name in
       ('ATTRIBUTION.md', 'THIRD-PARTY-NOTICES.txt', 'GPL-3.0.txt', 'mSparks-747-400-CC-BY-NC-SA-4.0.txt')},
}
PREFS = tuple(f'{name[:-4]}_prefs.txt' for name in ACF)
# What is known to lie about in the owner's aircraft and stays there, and why.
JUNK = (('{**/,}{.DS_Store,._*,Thumbs.db,desktop.ini}', 'left behind by Finder or Windows'),
        ('**.{bak,orig,rej,tmp,part,new,pyc}', 'left behind by a tool'), ('**/__pycache__/**', 'left behind by a tool'))
OUT = (
    (PREFS[0], 'the owner\'s preferences; a new file with nothing but the ready views takes their place'),
    (PREFS[1], 'the owner\'s preferences; a new file with nothing but the ready views takes their place'),
    ('A380X-installer.txt', 'the installer\'s list of this computer'),
    ('fmod/**', 'Laminar\'s sound bank; the installer copies it from the player\'s own X-Plane'),
    ('plugins/A380XWasm/**', 'FlyByWire\'s modules: no permission, and a home folder in the programs'),
    (AVIONICS + 'sounds/**', 'FlyByWire\'s and private recordings; public_sounds.py writes the public set'),
    ('sounds/{ORIGIN.txt,alert/*,engine/*,systems/*}', 'public_sounds.py writes them'),
    ('{**/display-host.log,plugins/A380XAFS/gains.ini}', 'written by a plugin on this computer'),
    ('objects/ground/jetway_*', 'Laminar\'s pictures; the plugin copies them from the player\'s own X-Plane'),
    ('{build-manifest,cleaned-paint,halved-cabin,smoothed-maps,large-assets-animation-inventory,runtime-smoke-test,'
     'source-animation-inventory}.json', 'a record for the developers\' tools'),
    ('plugins/A380XAvionics/{mac,win}_x64/{xp-kit-build-report,windows-build-report,windows-display-build}.json',
     'a record for the developers\' tools'),
    (KIT + '{,source-,nd-source-,sd-source-,mfd-source-}manifest.json', 'a record for the developers\' tools'),
    ('plugins/A380X{AFS,Trim}/{README.md,README.txt,build-report.json}', 'a note for developers'),
    ('INSTALL_AILERON_VISUALS.txt', 'a note for developers'),
    ('plugins/FlyWithLua/Scripts (optional)/*.lua', 'a former control law; the plugin A380XAvionics has its own'),
    *((f'liveries/{name}/*.json', 'records of the tool that converted the livery') for name in LIVERIES),
    *((f'textures/{folder}/image-{{{numbers.replace(" ", ",")}}}.png', 'an old picture that no object shows') for folder, numbers in (
        ('exterior/fuselage', '001 007 010 017 020 023 029 041'), ('exterior/gear-body-{lh,rh}', '001 004'),
        ('exterior/gear-nose', '001 007 011'), ('exterior/gear-wing-{lh,rh}', '001 004 007'),
        ('exterior/wings', '001 011 014 016 018 019 022 032 033 036 042 044 045 047 048'))),
    ('textures/interior/cockpit-material-fix/a380{_cockpit_{fcu_4k,glareshield_4k,mip01_8k,mip02_4k,mip04_4k},'
     'x_cockpit_decal_emis}_{albedo,lit,material_gloss,normal}.png', 'an old picture that no object shows'),
)
GROUND = 'objects/ground/a380x_{gse,upper_bridge}_*.obj'                 # A380XGround loads them by name
FROM_XPLANE = re.compile(r'objects/ground/jetway_[12]_(?:ALB|LIT|NML)\.png')   # it copies these from the player's X-Plane
OF_XPLANE = ('Flat Plate (very thin).afl',)                             # every X-Plane 12 has it in its folder Airfoils
PICTURE = re.compile(rb'(?i)\S+\.(?:png|dds|pss)$')
PROGRAM = re.compile(r'\.(?:xpl|exe)$|/A380XDisplayHost$')
LONGEST = 200                    # Windows allows 260 characters with the drive and X-Plane's own folders before the aircraft's


# ---------------------------------------------------------------- what goes in

def expand(pattern: str) -> list[str]:
    """{a,b} written out"""
    group = re.search(r'\{([^{}]*)\}', pattern)
    return [pattern] if not group else [text for part in group[1].split(',')
                                        for text in expand(pattern[:group.start()] + part + pattern[group.end():])]


@functools.lru_cache(maxsize=None)
def matcher(pattern: str):
    return re.compile('|'.join(re.escape(text).replace(r'\*\*', '.*').replace(r'\*', '[^/]*') for text in expand(pattern))).fullmatch


def find(name: str, table):
    """What the first fitting line of a table says about a file"""
    return next((why for pattern, why in table if matcher(pattern)(name)), None)


def required() -> list[str]:
    return [name for pattern, _ in IN if '*' not in pattern for name in expand(pattern)]


def files(root: Path) -> list[str]:
    """All files and links below a folder, sorted; a folder that is only a link counts as one."""
    found = []
    for top, folders, names in os.walk(root):
        found += [Path(top, name).relative_to(root).as_posix() for name in names + [f for f in folders if Path(top, f).is_symlink()]]
    return sorted(found)


def pictures(root: Path, name: str) -> set[str]:
    """What an object or a particle file names: paths in the aircraft"""
    data = (root / name).read_bytes()
    first, last = data.find(b'\nVT'), data.rfind(b'\nIDX')              # millions of numbers in between
    lines = (data if first < 0 or last < first else data[:first] + data[last:]).splitlines()
    return {os.path.normpath(os.path.join(os.path.dirname(name), word.decode('latin-1'))).replace(os.sep, '/')
            for line in lines for word in line.split() if PICTURE.match(word)}


def used_files(root: Path) -> dict[str, str]:
    """Every object of the two aircraft files and of A380XGround, and every picture these show: path -> who needs it"""
    used = {}
    for acf in ACF:
        if (root / acf).is_file():
            used.update({f'objects/{name}': acf for name in attached((root / acf).read_bytes())})
    used.update({path.relative_to(root).as_posix(): 'A380XGround' for pattern in expand(GROUND) for path in root.glob(pattern)})
    ask = [name for name in used if (root / name).is_file()]
    for name in ask:                                                    # grows: particle files name pictures too
        for picture in sorted(pictures(root, name)):
            if picture not in used:
                used[picture] = name
                if picture.endswith('.pss') and (root / picture).is_file():
                    ask.append(picture)
    return used


def there(root: Path, name: str) -> str | None:
    """The file itself, or the one that X-Plane takes instead of it"""
    return next((other for other in (name, name[:-4] + '.dds', name[:-4] + '.png') if (root / other).is_file()), None) \
        if name[-4:] in ('.png', '.dds') else name if (root / name).is_file() else None


def decide(name: str, used: dict[str, str]) -> tuple[bool, str] | None:
    """Does this file go in, and why (not)? None: nobody has decided about it yet."""
    if why := find(name, JUNK):
        return False, why
    if name in used or name[-4:] == '.dds' and name[:-4] + '.png' in used:
        return True, f'shown by {used.get(name) or used[name[:-4] + ".png"]}'
    if livery := re.fullmatch(r'liveries/([^/]+)/(.+)', name):
        if livery[1] not in LIVERIES:
            return False, 'a livery that is not public'
        if livery[2] in used:
            return True, 'the livery\'s own picture'
        if livery[2] in ('README.txt', 'Preview.png'):
            return True, 'the painter\'s name, the installer\'s picture of the livery'
        if livery[2].startswith('textures/') and find(livery[2], OUT):
            return False, 'replaces an old picture that no object shows'
    if name in FROM_SOURCE:
        return False, 'comes from the source tree'
    if why := find(name, IN):
        return True, why
    return (False, why) if (why := find(name, OUT)) else None


# ---------------------------------------------------------------- the new folder

def copy(source: Path, target: Path) -> bool:
    """A clone where the disk can do that (it shares the blocks), else a normal copy; says which"""
    target.parent.mkdir(parents=True, exist_ok=True)
    if sys.platform == 'darwin' and not ctypes.CDLL(None).clonefile(os.fsencode(source), os.fsencode(target), 0):
        return True
    shutil.copyfile(source, target)
    return False


def own_texts(source: Path) -> dict[str, bytes]:
    """The files that are the same in every public aircraft of this source tree"""
    texts = {name: (source / path).read_bytes() for name, path in FROM_SOURCE.items()}
    texts['licenses/ATTRIBUTION.md'] = texts['licenses/ATTRIBUTION.md'].replace(b'@VERSION@', aircraft_version.version(source).encode())
    for livery in LIVERIES:
        texts[f'liveries/{livery}/README.txt'] = (source / 'docs/aircraft/liveries' / f'{livery}.txt').read_bytes()
    return {**texts, **{name: quick_views.add_to_prefs(quick_views.EMPTY).encode() for name in PREFS}}


def sound_names(source: Path) -> set[str]:
    return {*public_sounds.public_files(source), *public_sounds.silent_replacements(), public_sounds.ORIGIN}


def cut(path: Path, pattern: bytes, instead: bytes) -> bool:
    """Shortens a text file; says whether there was anything to shorten"""
    text = path.read_bytes() if path.is_file() else b''
    shorter = re.sub(pattern, instead, text)
    if shorter != text:
        path.write_bytes(shorter)
    return shorter != text


def clean(root: Path) -> None:
    """Takes out what only this computer needs: attributes, write protection, folders of the build in a page and in a report"""
    for top, _, names in os.walk(root):
        os.chmod(top, 0o755)
        for name in names:
            path = Path(top, name)
            os.chmod(path, 0o755 if PROGRAM.search(path.as_posix()) else 0o644)
    for system in ('mac_x64', 'win_x64'):                               # esbuild notes where each part of the page lay
        cut(root / AVIONICS / system / 'xp-kit/mfd.html', rb'(?m)^(\s*// )(?:\.\./)*Users/\S*?/(xp-kit/src/\S+)$', rb'\1\2')
    report, manifest = AVIONICS + 'build-report.json', root / avionics_provider.MANIFEST
    if cut(root / report, rb'/(?:private/)?var/folders/[^"\s]*', b'<temporary folder>') and manifest.is_file():
        document = json.loads(manifest.read_text(encoding='utf-8'))
        for row in document['files']:
            if row['path'] == report:
                row['sha256'] = avionics_provider.digest(root / report)
        manifest.write_text(json.dumps(document, indent=2) + '\n', encoding='utf-8')
    if sys.platform == 'darwin':
        subprocess.run(['/usr/bin/xattr', '-cr', str(root)], check=True)


def make(aircraft: Path, target: Path, extra: Path | None = None, voices: bool = True, source: Path = SOURCE) -> list[str]:
    """Returns why it was not made; nothing when it was."""
    used = used_files(aircraft)
    decided = {name: decide(name, used) for name in files(aircraft)}
    if unknown := [name for name, answer in decided.items() if answer is None]:
        return [f'{name}: nobody has decided about this file. Put it into IN or OUT of tools/public_package.py' for name in unknown]
    going = [name for name, answer in decided.items() if answer[0]]
    if links := [name for name in going if (aircraft / name).is_symlink()]:
        return [f'{name}: a link, not a file' for name in links]
    work = Path(tempfile.mkdtemp(prefix=NAME + '.part-', dir=target.parent)) / NAME
    try:
        clones = sum(copy(aircraft / name, work / name) for name in going)
        for livery in LIVERIES if extra else ():
            if (picture := extra / 'liveries' / livery / 'Preview.png').is_file():
                copy(picture, work / 'liveries' / livery / 'Preview.png')
        for name, data in own_texts(source).items():
            public_sounds.put(work / name, data)
        public_sounds.convert(work, source, voices)
        clean(work)
        print(f'{len(going)} files taken, {clones} of them as clones')
        if wrong := problems(work, source):
            return wrong
        os.rename(work, target)
    finally:
        shutil.rmtree(work.parent)
    left = collections.Counter(answer[1] for answer in decided.values() if not answer[0])
    print(*(f'left out: {count:>4}  {why}' for why, count in left.most_common()), sep='\n')
    return []


# ---------------------------------------------------------------- the checks

def contents(root: Path, source: Path) -> list[str]:
    """Nothing too much, nothing missing, nothing that points to a file which is not there"""
    names, used, sounds, texts = files(root), used_files(root), sound_names(source), own_texts(source)
    wrong = []
    for name in names:
        if name not in sounds and name not in texts and not (answer := decide(name, used) or (False, 'no list knows it'))[0]:
            wrong.append(f'{name}: does not belong in: {answer[1]}')
    wrong += [f'{name}: is missing' for name in sorted({*required(), *texts, *sounds} - set(names))]
    wrong += [f'{name}: another text than in the source tree' for name in texts if (root / name).is_file()
              and (root / name).read_bytes() != texts[name]]
    wrong += [f'{name}: is missing, but {who} needs it' for name, who in sorted(used.items())
              if not there(root, name) and not FROM_XPLANE.fullmatch(name)]
    for acf in ACF:
        profiles = re.findall(rb'^P \S+/_afl_file_\d+ ([^\r\n]+)', (root / acf).read_bytes(), re.M) if (root / acf).is_file() else ()
        wrong += [f'airfoils/{name}: is missing, but {acf} needs it' for name in sorted({p.decode('latin-1') for p in profiles})
                  if name not in OF_XPLANE and not (root / 'airfoils' / name).is_file()]
    for name in (f'X-Camera_{acf[:-4]}.csv' for acf in ACF):
        rows = (root / name).read_text(encoding='utf-8', errors='replace').splitlines()[1:] if (root / name).is_file() else ()
        if rows and [row.split(',')[1:2] for row in rows] != [[view[1]] for view in quick_views.VIEWS]:
            wrong.append(f'{name}: holds other views than the ready ones of tools/quick_views.py')
    return wrong


RESERVED = re.compile(r'(?i)(?:con|prn|aux|nul|com\d|lpt\d)(?:\..*)?')


def bad_names(names: list[str]) -> list[str]:
    """What Windows, or a zip program there, cannot write"""
    wrong, seen = [], {}
    for name in names:
        if len(f'{NAME}/{name}') >= LONGEST:
            wrong.append(f'{name}: longer than {LONGEST} characters')
        for end in [i for i, letter in enumerate(name) if letter == '/'] + [len(name)]:
            path = name[:end]
            other = seen.setdefault(path.lower(), path)
            if other != path:
                wrong.append(f'{path}: differs from {other} only in capital letters')
                seen[path.lower()] = path
            part = path.rsplit('/', 1)[-1]
            if not re.fullmatch(r'[ -~]+', part) or re.search(r'[<>:"|?*\\]', part) or part[-1] in ' .' or RESERVED.fullmatch(part):
                wrong.append(f'{path}: Windows does not take this name')
    return list(dict.fromkeys(wrong))


def attributes(root: Path) -> list[str]:
    """Links, write protection, the notes of Finder and Safari. com.apple.provenance: macOS puts it back at once, zip leaves it out"""
    wrong = [f'{name}: a link' for name in files(root) if (root / name).is_symlink()]
    for name in files(root):
        mode = (root / name).lstat().st_mode
        if not mode & 0o200:
            wrong.append(f'{name}: write-protected')
        if os.name == 'posix' and PROGRAM.search(name) and not mode & 0o111:
            wrong.append(f'{name}: a program without the right to run')
    if sys.platform == 'darwin':
        for line in subprocess.run(['/usr/bin/xattr', '-r', str(root)], capture_output=True, text=True, check=True).stdout.splitlines():
            path, _, attribute = line.rpartition(': ')
            if attribute != 'com.apple.provenance':
                wrong.append(f'{path.removeprefix(str(root) + "/")}: has the attribute {attribute}')
    return wrong


def programs(root: Path, source: Path) -> list[str]:
    """For Intel and Apple Macs with a sound signature, for 64-bit Windows, and all of the version of this source tree"""
    wrong = []
    for name in filter(PROGRAM.search, files(root)):
        data = (root / name).read_bytes()
        if '/mac_x64/' in name:
            count = struct.unpack('>I', data[4:8])[0] if data[:4] == b'\xca\xfe\xba\xbe' else 0
            if {data[8 + 20 * i:12 + 20 * i] for i in range(min(count, 8))} != {b'\x01\x00\x00\x07', b'\x01\x00\x00\x0c'}:
                wrong.append(f'{name}: not for both kinds of Mac, Intel and Apple')
            elif sys.platform == 'darwin' and subprocess.run(['/usr/bin/codesign', '--verify', '--strict', str(root / name)],
                                                             capture_output=True).returncode:
                wrong.append(f'{name}: its signature is not valid, a Mac with an Apple processor will not load it')
        else:
            at = struct.unpack('<I', data[60:64])[0] if data[:2] == b'MZ' else 0
            if not at or data[at:at + 6] != b'PE\0\0\x64\x86':
                wrong.append(f'{name}: not a program for 64-bit Windows')
    said, same = aircraft_version.check(root)
    if not same:
        return wrong + ['The programs do not have one version: ' + '; '.join(said)]
    if (found := said[0].rsplit(': ', 1)[1]) != (mine := aircraft_version.version(source)):
        wrong.append(f'The programs are version {found}, the source tree is {mine}: build and assemble from this tree')
    return wrong


# ---------------------------------------------------------------- private things

NOBODY = r'(?!Shared\b|Public\b|Default\b|All Users\b)'
HOME = re.compile(rf'/Users/{NOBODY}[\w.][^/\x00-\x1f"\'<>|]{{0,60}}|[A-Za-z]:\\{{1,4}}[Uu]sers\\{{1,4}}{NOBODY}[\w.][^\\/\x00-\x1f"\'<>|]{{0,60}}|'
                  r'/home/[a-z_][\w.-]{0,40}/|/var/folders/\w\w/\w+|/Volumes/[\w.][^/\x00-\x1f"\'<>|]{0,60}'.encode(), re.A)
MAIL = re.compile(rb'(?<![\w.%+-])[A-Za-z0-9][\w.%+-]{1,63}@(?:[A-Za-z0-9][A-Za-z0-9-]{1,62}\.)+[a-z]{2,6}\b', re.A)
CODE = re.compile(rb'(?i)simbrief[\w .:=,"\'{}/&?-]{0,40}?(?<!\w)\d{5,8}(?!\w)|\b(?:code_(?:hoppie|sai)|pilot_id)[ =:"\']{1,4}[\w.-]{4,}|\blogon=[\w.-]{4,}', re.A)
KEY = re.compile(rb'-----BEGIN [A-Z ]*PRIVATE KEY-----\s|\bgh[pousr]_\w{30,}|\bgithub_pat_\w{30,}|\beyJ[\w-]{15,}\.[\w-]{15,}\.[\w-]{10,}', re.A)
# what is looked for; letters that every such place has, because looking for these is fast; how it looks
LOOK = (('a home folder or disk of somebody\'s computer', (b'/Users/', b'sers\\', b'/home/', b'/var/folders/', b'/Volumes/'), HOME),
        ('a mail address', (b'@',), MAIL),
        ('a SimBrief number or logon code', (b'imbrief', b'IMBRIEF', b'imBrief', b'code_', b'pilot_id', b'logon='), CODE),
        ('a secret key', (b'PRIVATE KEY', b'gh', b'eyJ'), KEY))
# Other people's work, passed on as it is: licences and libraries give their authors' addresses, Python's texts have examples.
MAY_HAVE = (('licenses/*', (MAIL,)), (KIT + '{LICENSE,flypad-licenses.txt,Fonts/**}', (MAIL,)), (AVIONICS + 'win_x64/python/*', (MAIL, HOME)))
COMMON = {'user', 'users', 'admin', 'administrator', 'root', 'guest', 'owner', 'home', 'work', 'test', 'build', 'builder', 'runner', 'pilot',
          'captain', 'airbus', 'default', 'public', 'shared', 'desktop', 'laptop', 'computer', 'macbook', 'imac', 'localhost', 'windows', 'xplane'}


def of_this_computer(near: Path) -> dict[bytes, str]:
    """What names the person who runs this, and the codes in the aircraft's settings of the X-Plane folder around `near`.
    They are looked for and never shown."""
    names = {getpass.getuser(), Path.home().name, socket.gethostname().split('.')[0]}
    try:
        import pwd
        names.add(pwd.getpwuid(os.getuid()).pw_gecos.split(',')[0])
    except (ImportError, KeyError, AttributeError):                     # Windows
        pass
    found = {form.encode(): 'a name of this computer or of its user' for name in names if len(name) > 3 and name.lower() not in COMMON
             for form in (name, name.lower(), name.upper(), name.capitalize())}
    root = next((folder for folder in near.resolve().parents if (folder / 'Resources/plugins').is_dir()), None)
    for file in (root / 'Output/preferences' / f'{NAME}_{part}.prf' for part in ('simbrief', 'acars', 'flypad')) if root else ():
        text = file.read_text(encoding='utf-8', errors='replace') if file.is_file() else ''
        for code in re.findall(r'(?m)^(?:pilot_id|code_\w+|\w*(?:USERID|LOGON|TOKEN)\w*)[ =](\S{4,})\s*$', text):
            found[code.encode()] = 'a code from the settings of this computer'
    return found


def texts_in(data: bytes, name: str):
    """The parts of a file that can hold words. Samples and picture data are left out: among so many of them every short
    word turns up by chance."""
    if data[:8] == b'\x89PNG\r\n\x1a\n':
        at = 8
        while at + 8 <= len(data):
            size, kind = struct.unpack('>I4s', data[at:at + 8])
            body = data[at + 8:at + 8 + size]
            if kind != b'IDAT':
                yield body
            if kind in (b'zTXt', b'iTXt', b'iCCP'):                     # packed text: behind a zero byte or two
                for start in (i for i in range(len(body)) if body[i:i + 1] == b'\x78'):
                    try:
                        yield zlib.decompress(body[start:])
                        break
                    except zlib.error:
                        continue
            at += 12 + size
        return
    if data[:4] == b'RIFF' and data[8:12] == b'WAVE':
        at = 12
        while at + 8 <= len(data):
            size = struct.unpack('<I', data[at + 4:at + 8])[0]
            if data[at:at + 4] != b'data':
                yield data[at:at + 8 + size]
            at += 8 + size + (size & 1)
        return
    if name.endswith('.pcm'):
        return
    if name.endswith('.zip') and zipfile.is_zipfile(io.BytesIO(data)):
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            for entry in archive.infolist():
                yield entry.filename.encode()
                yield archive.read(entry)
        return
    yield data
    if b'\0' in data:                                                   # Windows programs and fonts: two bytes for each letter
        yield b'\n'.join(run.replace(b'\0', b'') for run in re.findall(rb'(?:[\x20-\x7e]\0){6,}', data))


def private(root: Path, words: dict[bytes, str]) -> list[str]:
    """Names of files and what is in them. The private word itself is not shown, so that the list can be passed on."""
    wrong = []
    whole = {word: re.compile(rb'(?<![A-Za-z0-9])' + re.escape(word) + rb'(?![A-Za-z0-9])') for word in words}
    for name in files(root):
        found, may_have = collections.Counter(), find(name, MAY_HAVE) or ()
        for text in (name.encode(), *texts_in((root / name).read_bytes(), name)):
            for what, signs, looks in LOOK:
                if looks not in may_have and any(sign in text for sign in signs):
                    found[what] += sum(1 for _ in looks.finditer(text))
            for word, what in words.items():
                if word in text:
                    found[what] += sum(1 for _ in whole[word].finditer(text))
        wrong += [f'{name}: {what}' + (f', {count} times' if count > 1 else '') for what, count in found.items() if count]
    return wrong


def problems(root: Path, source: Path = SOURCE) -> list[str]:
    """Every reason not to publish this folder"""
    wrong = []
    for what, check in (('files', lambda: contents(root, source)), ('names', lambda: bad_names(files(root))),
                        ('attributes', lambda: attributes(root)), ('programs', lambda: programs(root, source)),
                        ('sounds', lambda: public_sounds.problems(root, source)),
                        ('private things', lambda: private(root, of_this_computer(root))),
                        ('validate_aircraft.py', lambda: validate_aircraft.validate(root)['errors'])):
        found = check()
        print(f'{what}: ' + (f'{len(found)} to repair' if found else 'all right'), flush=True)
        wrong += [f'{what}: {text}' for text in found]
    return wrong


# ---------------------------------------------------------------- what it has become

def zip_size(root: Path, names: list[str]) -> int:
    """About how large the zip will be: three pieces out of up to sixteen files of each kind are packed"""
    kinds, total = collections.defaultdict(list), 0
    for name in names:
        kinds[Path(name).suffix].append(root / name)
    for paths in kinds.values():
        raw = packed = 0
        for path in paths[::max(1, len(paths) // 16)]:
            with path.open('rb') as file:
                size = path.stat().st_size
                for start in sorted({0, max(0, size // 2 - (1 << 17)), max(0, size - (1 << 18))}):
                    file.seek(start)
                    piece = file.read(1 << 18)
                    raw, packed = raw + len(piece), packed + min(len(piece), len(zlib.compress(piece, 6)))
        total += int(sum(path.stat().st_size for path in paths) * packed / max(raw, 1))
    return total


def compare(listed: list[str], root: Path) -> list[str]:
    """- <name> <why it is not in the package>, + <name> <why it is new>"""
    here, used = set(files(root)), used_files(root)
    texts, sounds = own_texts(SOURCE), sound_names(SOURCE)
    listed = {name.strip().removeprefix(f'output/{NAME}/') for name in listed} - {''}
    lines = []
    for name in sorted(listed ^ here):
        answer = decide(name, used)
        why = 'written by this tool' if name in texts else 'written by public_sounds.py' if name in sounds else answer[1] if answer else 'no list knows it'
        if name in listed and (name in texts or name in sounds or answer and answer[0]):
            why = 'not in the assembled aircraft'
        lines.append(f'{"-" if name in listed else "+"} {name}\t{why}')
    return lines


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('aircraft', type=Path)
    parser.add_argument('target', type=Path, nargs='?')
    parser.add_argument('--extra', type=Path, help='folder with liveries/<name>/Preview.png')
    parser.add_argument('--without-voices', action='store_true', help='silent call-outs, see public_sounds.py')
    how = parser.add_mutually_exclusive_group()
    how.add_argument('--check', action='store_true', help='only look at a public aircraft')
    how.add_argument('--compare', type=Path, metavar='NAMES', help='text file with one name in each line, as git ls-tree writes them')
    args = parser.parse_args(argv)
    root = args.aircraft
    if not (root / ACF[0]).is_file():
        parser.error(f'no {ACF[0]} in {root}')
    if args.compare:
        lines = compare(args.compare.read_text(encoding='utf-8').splitlines(), root)
        print(*lines, '', sep='\n')
        for (sign, why), count in collections.Counter((line[0], line.split('\t')[1]) for line in lines).most_common():
            print(f'{sign} {count:>4}  {why}')
        return 0
    if args.check:
        wrong = problems(root)
    else:
        if not args.target or args.target.name != NAME:
            parser.error(f'the new folder has to be called {NAME}: the installer and the plugins look for this name')
        if args.target.exists():
            parser.error(f'move it away first: {args.target}')
        args.target.parent.mkdir(parents=True, exist_ok=True)
        wrong = make(root, args.target, args.extra, not args.without_voices)
        root = args.target
    if wrong:
        print(*wrong, f'{len(wrong)} reasons not to publish this aircraft' + ('' if args.check else '. Nothing was made'), sep='\n')
        return 1
    names = files(root)
    print(f'{root.name}: {len(names)} files, {sum((root / name).stat().st_size for name in names) / 1e6:.0f} MB; '
          f'the zip will have about {zip_size(root, names) / 1e6:.0f} MB. Make it with\n'
          f'    cd "{root.parent}" && zip -r -X -q {NAME}.zip {NAME}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
