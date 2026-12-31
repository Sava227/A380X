#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The airport map of the NDs: the reader of the Mac against the one of Windows (docs/AIRPORT_MAP_READER.md).

    python3 test_airport_reader.py [A380XDisplayHost [X-Plane-directory how-many]]

On the Mac the display helper finds an airport in C (a380x_airport_block.h) and draws its map in JavaScript (airport-reader.js);
on Windows tools/nd_airport_preview.py does both. Here they get the invented airports of test_data/airports as the scenery packs
of an X-Plane folder of their own, and random ones, and must say the same, value by value. Then the helper runs as in the aircraft:
without Python, with one that cannot start, with one that has buildings, and with a reader that fails. With an X-Plane directory
also so many airports of its own scenery, evenly spread. Without a helper one is built. Nobody is asked for buildings: the only
ones are in a file of this test."""
import ctypes
import importlib.util
import json
import math
import mmap
import os
from pathlib import Path
import random
import re
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
TOOLS, PAGE = HERE.parents[1] / 'tools', HERE / 'xp-kit-nd'
sys.path.insert(0, str(TOOLS))
import nd_airport_preview as reader  # noqa: E402

reader.OVERPASS_URLS = ()   # no request leaves this test
# folder, file of test_data/airports, encoding, end of a row; in the order of scenery_packs.ini
PACKS = (('Custom Scenery/First', 'first.dat', 'utf-8', '\n'), ('Other drive/Old Séries', 'old.dat', 'latin-1', '\r\n'),
         ('Custom Scenery/Off', 'off.dat', 'utf-8', '\n'), ('Global Scenery/Global Airports', 'global.dat', 'utf-8', '\n'),
         ('Custom Scenery/Late', 'late.dat', 'utf-8', '\r'))
# airport -> its name on the map, or why there is none
AIRPORTS = {
    'XT10': 'Testfield Söderström Intl',   # the first pack has its name too, but only vehicles
    'XT20': 'Date Line Island', 'XT21': 'Unpainted Field', 'XT22': 'Polar Station', 'XT23': 'Same Names', 'XT24': 'Broken Rows',
    'XT25': 'New Field',                   # not the closed one that keeps its code
    'XT26': 'Shared Code',                 # not the hospital with this local code
    'XT27': 'In every pack', 'XT28': 'The real XT28', 'XT29': 'After the global file', 'XT32': 'Bare Strip', 'XT36': 'Crowded Apron',
    'XTLOCAL': 'Local code only', 'XT33': 'Aéroport de Testville-Événements', 'XT34': 'Señor Núñez Field ½',
    'XT30': None, 'XT31': None, 'XT35': None, 'ZZZZ': None}
RANDOM = [f'XR{number:02d}' for number in range(60)]
REASONS = {'XT30': 'runway', 'XT31': 'runway', 'XT35': 'missing', 'ZZZZ': 'missing'}


def random_airports():
    """Airports that nobody would build, the same ones in every run: many cases for every rule; in each third one rows are damaged"""
    dice, rows, paints = random.Random(380), [], [1, 1, 1, *range(2, 10), 20, 21, 22, *range(51, 61), *range(100, 110)]
    u, pick, some = dice.uniform, dice.choice, dice.randint
    for number, code in enumerate(RANDOM):
        lat, lon, turn, network, runway = u(-80, 80), u(-180, 180), u(0, 7), [], []

        def at(x, y):
            right, up = x * math.cos(turn) + y * math.sin(turn), y * math.cos(turn) - x * math.sin(turn)
            return f'{lat + math.degrees(up / reader.R):.8f} {lon + math.degrees(right / reader.R / math.cos(math.radians(lat))):.8f}'

        def node(x, y):
            network.append(f'1201 {at(x, y)} both {len(network)} n')
            return len(network) - 1
        airport = [f'1 {some(-50, 4000)} 0 0 {code} Random {number}', f'1302 icao_code {code}']
        for k in range(some(1, 3)):
            across, half, before = k * u(200, 900), pick((u(250, 700), u(700, 2100))), None
            airport.append(f'100 {pick((18, 22.9, 23, 30, 45, 60))} 1 0 0.25 1 3 0 ' + ' '.join(
                f'{name} {at(across, y)} {pick((0, 0, u(0, 400))):.2f} {pick((0, 60))} {some(0, 7)} 0 0 0' for name, y in ((f'{k + 1:02d}L', half), (f'{k + 19}R', -half))))
            for y in sorted(u(-half, half + 60) for _ in range(some(0, 5))):   # taxiways off this runway, with forks
                here, x, way = node(across, y), across, u(0, 6.3)
                if before is not None:
                    runway.append(f'1202 {before} {here} twoway runway 01L/19R')
                before = here
                for _ in range(some(1, 8)):
                    for side in (u(.3, 1.8), 0)[some(0, 2) // 2:]:
                        far, bend = u(8, 90), way + side + u(-.5, .5)
                        there = node(x + far * math.cos(bend), y + far * math.sin(bend))
                        runway.append(f'1202 {here} {there} {pick(("oneway", "twoway"))} taxiway_{pick("ABCDEFg")} {pick(("", "A", "B2", "c", "LINK 22W", "NINE CHAR"))}')
                    here, x, y, way = there, x + far * math.cos(bend), y + far * math.sin(bend), bend
        for kind in dice.choices(('110', '120'), (2, 5), k=some(4, 16)):
            x, y, size, count, closed = u(-500, 500), u(-900, 900), u(10, 250), some(2, 7), kind == '110' or some(0, 4) == 0
            airport.append(pick(('110 1 0.25 0 Taxiway B', '110 1 0.25 0 New Apron', '110 2 0.25 0')) if kind == '110' else '120 Line')
            for ring in (1, .2)[:some(1, 2) if kind == '110' else 1]:   # the smaller one is a hole
                for k in range(count):
                    way, far, bent = 6.28 * k / count, u(.5, 1) * size * ring, some(0, 2) == 0
                    px, py = x + far * math.cos(way), y + far * math.sin(way)
                    end = (113 if closed else 115) if k == count - 1 else 111
                    airport.append(' '.join([str(end + bent), at(px, py), *([at(px + u(-60, 60), py + u(-60, 60))] if bent else []),
                                             *(str(pick(paints)) for _ in range(some(0, 2) if kind == '120' else 0))]))
        for _ in range(some(0, 9)):   # one to three stands close to each other, some with a painted line
            x, y, way = u(-500, 500), u(-900, 900), u(0, 360)
            for k in range(some(1, 3)):
                px, py, heading = x + k * u(-45, 45), y + k * u(-45, 45), way + pick((0, 0, u(-90, 90)))
                airport.append(f'1300 {at(px, py)} {heading + math.degrees(turn):.2f} gate {pick(("heavy", "jets", "props|turboprops", "helos", "all"))} {pick(("", "7", "7A", "7B", "Stand 12", "12L"))}')
                if some(0, 4):
                    airport.append(f'1301 {pick("ABCDEFabf")} 0')
                if not some(0, 2):
                    px, py = px + u(-12, 12), py + u(-12, 12)
                    airport += ['120', f'111 {at(px, py)} 1', f'115 {at(px - 80 * math.sin(math.radians(heading)), py - 80 * math.cos(math.radians(heading)))} 1']
        airport += network + runway
        for _ in range(some(1, 12) if number % 3 == 2 else 0):
            k = dice.randrange(1, len(airport))
            f = airport[k].split(' ')
            n = dice.randrange(len(f))
            airport[k:k + 1] = pick(([], [' '.join(f[:n])], [' '.join(f[:n] + f[n + 1:])], [airport[k], pick(airport)],
                                     [' '.join(f[:n] + [pick(('', 'x', '-', '1e400', 'nan', '999', '-7', '\u0663', '.5.'))] + f[n + 1:])]))
        rows += [*airport, '']
    return rows


def scenery(root):
    """The X-Plane folder of the test"""
    for folder, name, encoding, end in PACKS:
        place = root / folder / 'Earth nav data'
        place.mkdir(parents=True)
        rows = (HERE / 'test_data/airports' / name).read_text(encoding='utf-8').split('\n')
        (place / 'apt.dat').write_bytes(end.join(rows).encode(encoding))
    (root / 'Custom Scenery/scenery_packs.ini').write_text('\n'.join([
        'I', '1000 Version', 'SCENERY', '', 'SCENERY_PACK Custom Scenery/Not there/', 'SCENERY_PACK Custom Scenery/First/',
        'SCENERY_PACK_DISABLED Custom Scenery/Off/', 'SCENERY_PACK Custom Scenery/First/', f'SCENERY_PACK {root}/Other drive/Old Séries/ ',
        'SCENERY_PACK *GLOBAL_AIRPORTS*', 'SCENERY_PACK Custom Scenery/Late/', 'SCENERY_PACK Custom Scenery/Random/', '']), encoding='utf-8')
    place = root / 'Custom Scenery/Random/Earth nav data'
    place.mkdir(parents=True)
    (place / 'apt.dat').write_text('\n'.join(['I', '1200', '', *random_airports(), '99', '']), encoding='utf-8')


def with_python(root, code):
    """What native/avionics/xp-kit-nd/airport_worker.py says, without buildings"""
    try:
        airport = reader.load_airports((code,), root)[code]
    except reader.AirportProblem as problem:
        return {'problem': f'{problem.reason}: {problem}'}
    return {'catalogue': airport['catalogue'], 'metric': reader.amdb(airport, ''), 'xwb': airport['xwb'],
            'wgs84': reader.amdb(airport, 'EPSG:4326', ('aerodromereferencepoint',)), 'around': airport['around'],
            'source': airport['source'], 'source_block_sha256': airport['source_block_sha256'], 'limitations': airport['limitations']}


def with_helper(helper, root, code):
    done = subprocess.run([helper, '--airport', PAGE, root, code], capture_output=True, timeout=60)
    assert done.returncode == 0, (code, done.returncode, done.stderr.decode()[-300:])
    return json.loads(done.stdout)


def difference(a, b, path=''):
    """Where two maps differ first; None: nowhere. Numbers must be the same number, not nearly."""
    if isinstance(a, dict) and isinstance(b, dict) and list(a) == list(b):
        return next((d for d in (difference(a[k], b[k], f'{path}.{k}') for k in a) if d), None)
    if isinstance(a, list) and isinstance(b, list) and len(a) == len(b):
        return next((d for d in (difference(x, y, f'{path}[{i}]') for i, (x, y) in enumerate(zip(a, b))) if d), None)
    return None if a == b and isinstance(a, bool) == isinstance(b, bool) else f'{path or "map"}: Python {str(a)[:90]}, Mac {str(b)[:90]}'


def values(v):
    return sum(map(values, v.values() if isinstance(v, dict) else v)) if isinstance(v, (dict, list)) else 1


def same(helper, root, code):
    """Both readers on one airport; the map"""
    ours, theirs = with_python(root, code), with_helper(helper, root, code)
    found = difference(ours, theirs)
    assert not found, f'{code}{found}'
    return ours


def test_airports(helper, root):
    count = 0
    for code, name in AIRPORTS.items():
        airport = same(helper, root, code)
        if name is None:
            assert airport.get('problem', '').startswith(REASONS[code] + ': '), (code, airport)
        else:
            assert airport['catalogue']['name'] == name, (code, airport['catalogue'])
            count += values(airport)
    maps = [airport for airport in (same(helper, root, code) for code in RANDOM) if 'xwb' in airport]
    assert len(maps) > len(RANDOM) * .8, len(maps)
    count += values(maps)
    # not equal because both are empty: what the large airport must have
    airport = with_python(root, 'XT10')
    layers, xwb = airport['metric'], airport['xwb']
    assert [len(layers[k]['features']) for k in ('runwayelement', 'runwaythreshold', 'apronelement')] == [4, 8, 2], {k: len(v['features']) for k, v in layers.items()}
    assert [(e['properties']['idrwy'], e['properties']['idlin']) for e in layers['runwayexitline']['features']] == [
        ('17L.35R', 'A1'), ('17L.35R', '--'), ('17L.35R', 'C4'), ('17L.35R', 'D'), ('17L.35R', 'B2'), ('17L.35R', 'B'), ('17R.35L', 'B')]
    # apron?, rings: a pavement that is nothing but a hole is none, a hole that does not close neither
    assert [(poly[0], len(poly) - 1) for poly in xwb['polys']] == [(1, 3), (0, 2), (1, 1), (0, 1), (0, 2), (0, 1)], [(poly[0], len(poly) - 1) for poly in xwb['polys']]
    assert all(xwb[k] for k in ('cl', 'dy', 'ws', 'wd', 'hold', 'edges', 'vac', 'stand_areas', 'stand_lbls', 'apron_tw')), {k: len(v) for k, v in xwb.items() if isinstance(v, list)}
    assert '12_12A_12B' in [name for *_, name in xwb['stand_lbls']], xwb['stand_lbls']
    assert with_python(root, 'XT27')['catalogue']['city'] == 'First'
    assert abs(with_python(root, 'XT21')['catalogue']['coordinates']['lat'] - 70) < .1, 'a reference point on the other side of the world'
    return count


def test_tables(helper, root, folder):
    """What an airport shows only by chance: the numbers and tables of both readers, halves, which Python rounds to the even digit, and blanks"""
    script, door = (PAGE / 'airport-reader.js').read_text(encoding='utf-8'), 'globalThis.a380xAirport = '
    names = ['R', *(name for name in re.findall(r'\b([A-Z][A-Z_]+) = ', script) if name not in ('RAD', 'DEG', 'BLANK', 'LIMITATIONS'))]
    numbers = [sign * n / 8 for n in range(3000) for sign in (1, -1)] + [.05, .15, 2.675, 1.005, 20037508.25, 20037508.375, -.04, 1e-9]
    assert script.count(door) == 1 and len(names) > 25, names
    folder.mkdir()
    (folder / 'airport-reader.js').write_text(script.replace(door, f"""
  const plain = (v) => (v instanceof RegExp ? v.source : v instanceof Set ? [...v].sort().map(plain) : v instanceof Map ? [...v].map(plain) : Array.isArray(v) ? v.map(plain) : v);
  globalThis.a380xAirport = () => JSON.stringify([[{', '.join(names)}].map(plain), [0, 1, 2].map((digits) => {numbers}.map((v) => round(v, digits))),
    [...Array(0x3100).keys()].filter((c) => fields(`a${{String.fromCharCode(c)}}b`).length > 1)]);
  const unused = """), encoding='utf-8')
    done = subprocess.run([helper, '--airport', folder, root, 'XT10'], capture_output=True, check=True, timeout=60)

    def plain(v):
        if isinstance(v, re.Pattern):
            return f'^{v.pattern}$'
        if isinstance(v, (set, frozenset)):
            return [plain(x) for x in sorted(v, key=str)]
        return [plain(x) for x in (v.items() if isinstance(v, dict) else v)] if isinstance(v, (dict, tuple, list)) else v
    tables, rounded, blanks = json.loads(done.stdout)
    for name, theirs in zip(names, tables):
        assert plain(getattr(reader, name)) == theirs, (name, plain(getattr(reader, name)), theirs)
    assert rounded == [[round(v, digits) for v in numbers] for digits in (0, 1, 2)]
    assert blanks == [c for c in range(0x3100) if len(f'a{chr(c)}b'.split()) > 1], blanks


def test_list(helper, root):
    """scenery_packs.ini after an editor: other line ends than X-Plane's, a line longer than any path, no end of the last line"""
    file = root / 'Custom Scenery/scenery_packs.ini'
    lines = file.read_bytes().rstrip().split(b'\n')
    for end in (b'\n', b'\r\n', b'\r'):
        file.write_bytes(end.join([*lines[:4], b'SCENERY_PACK ' + b'x' * 5000, *lines[4:]]))
        for code, folder in (('XT27', 'Custom Scenery/First'), ('XT33', 'Other drive/Old Séries'), (RANDOM[0], 'Custom Scenery/Random')):
            assert folder in same(helper, root, code)['source'], (end, code)


def test_pieces(helper, folder):
    """X-Plane's file passes by in pieces of 1 MB: the airport lies across an edge, at every place of its rows"""
    rows = (HERE / 'test_data/airports/global.dat').read_text(encoding='utf-8').encode()
    begin = rows.index(b'17 5 0 0 XT26HOSP')
    wanted, place = rows[begin:rows.index(b'1 33 0 0 XT25OLD')], folder / 'Global Scenery/Global Airports/Earth nav data'
    place.mkdir(parents=True)
    one = None
    for k, back in enumerate((0, 1, 2, 17, 34, 35, 60, 61, 120, 151, 152, 153, 165, 166, 200, 206, 207, 250, 330, 420, len(wanted) - 1, len(wanted))):
        fill = (1 << 20) - back - 3   # "I\n" and the end of the fill are before the airport
        filling = b'#' * fill if k % 2 else (b'# ' + b'x' * 97 + b'\n') * (fill // 100) + b'#' * (fill % 100)
        (place / 'apt.dat').write_bytes(b'I\n' + filling + b'\n' + wanted + b'99')
        airport = same(helper, folder, 'XT26')
        assert airport['catalogue']['name'] == 'Shared Code' and one in (None, airport['source_block_sha256']), back
        one = airport['source_block_sha256']
    (place / 'apt.dat').write_bytes(b'I\n#' + b'x' * (5 << 19) + b'\n' + wanted)   # a row of 2.5 pieces, no end of the file
    assert same(helper, folder, 'XT26')['source_block_sha256'] == one
    for blank in b'\t\v\f\x1c\x1d\x1e\x1f\x85\xa0':   # before and after the number of a row: all that Python takes for a blank
        rows = b'\n'.join(b'%c%b' % (blank, row.replace(b' ', b'%c' % blank, 1)) for row in wanted.split(b'\n'))
        (place / 'apt.dat').write_bytes(b'I\n' + rows + b'99')
        assert same(helper, folder, 'XT26')['catalogue']['name'] == 'Shared Code', blank
    (place / 'apt.dat').write_bytes(b'I\n' + wanted + b'# much too much\n' * (1 << 20) + b'99\n')
    assert with_helper(helper, folder, 'XT26') == {'problem': 'large: more than 16 MB of rows'}
    (place / 'apt.dat').chmod(0)
    if os.geteuid():   # who may read everything reads this too
        assert same(helper, folder, 'XT26') == {'problem': 'broken: the scenery cannot be read'}
    (place / 'apt.dat').chmod(0o600)
    (place / 'apt.dat').write_bytes(b'')
    assert same(helper, folder, 'XT26') == {'problem': 'missing: in no scenery pack'}


SEARCH = r"""
#include "a380x_airport_block.h"
static int disk(void *from, char *to, int size)   /* fails where its file ends */
{
    const size_t got = fread(to, 1, (size_t)size, (FILE *)from);
    if (!got) errno = EIO;
    return got ? (int)got : -1;
}
int main(int argc, char **argv)   /* X-Plane-directory codes: what is said of each; file codes: whether it was read, and the rank */
{
    for (int i = 2; i < argc; ++i) {
        char file[ABK_PATH], *rows = NULL, *buffer = (char *)malloc(ABK_PIECE);
        size_t size;
        FILE *f = fopen(argv[1], "rb"), *failing = funopen(f, disk, NULL, NULL, NULL);
        AbkSearch s = {.code = argv[i], .code_size = strlen(argv[i])};
        if (!fread(buffer, 1, 1, f) && errno == EISDIR) printf("%d ", a380x_airport_block(argv[1], argv[i], &rows, &size, file));
        else { rewind(f); printf("%d", abk_search(&s, failing, buffer)); printf("%d ", s.best); }
        fclose(failing); fclose(f); free(rows); free(buffer);
    }
}
"""


def test_search(root, folder):
    """The search alone with the compiler's own checks for memory and arithmetic, and on a disk that fails: no airport without its end"""
    folder.mkdir()
    subprocess.run(['clang', '-std=c11', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{HERE}',
                    '-x', 'c', '-', '-o', folder / 'search'], input=SEARCH.encode(), check=True)
    said = subprocess.run([folder / 'search', root, *AIRPORTS, *RANDOM], capture_output=True, check=True, text=True).stdout.split()
    reasons = {'missing': '1', 'runway': '2'}
    assert said[:len(AIRPORTS)] == [reasons[REASONS[code]] if code in REASONS else '0' for code in AIRPORTS] and len(said) == len(AIRPORTS) + len(RANDOM), said
    rows = '1 5 0 0 {0} Name\n1302 icao_code {0}\n100 45 1 0 0.25 1 3 0 09 10 20 0 0 3 0 0 0 27 10.02 20 0 0 3 0 0 0\n'
    (folder / 'apt.dat').write_text(rows.format('XT01') + rows.format('XT02'))
    said = subprocess.run([folder / 'search', folder / 'apt.dat', 'XT01', 'XT02'], capture_output=True, check=True, text=True).stdout.split()
    assert said == ['05', '00'], said


def test_replaced(helper, folder):
    """An update puts a new file in the place of the old one while the airport is looked for: it still comes out of the old one"""
    first, gate = (folder / pack / 'Earth nav data/apt.dat' for pack in ('Custom Scenery/First', 'Global Scenery/Global Airports'))
    for file in (first, gate):
        file.parent.mkdir(parents=True)
    (folder / 'Custom Scenery/scenery_packs.ini').write_text('SCENERY_PACK Custom Scenery/First/\n')
    rows = '1 5 0 0 XT01 {}\n1302 local_code XT02\n100 45 1 0 0.25 1 3 0 09 10 20 0 0 3 0 0 0 27 10.02 20 0 0 3 0 0 0\n'
    first.write_text(rows.format('Old'))
    os.mkfifo(gate)   # the reader knows the airport of the first pack now and waits here for the next one
    process, end = subprocess.Popen([helper, '--airport', PAGE, folder, 'XT02'], stdout=subprocess.PIPE), time.monotonic() + 60
    while True:
        try:
            door = os.open(gate, os.O_WRONLY | os.O_NONBLOCK)
            break
        except OSError:
            assert process.poll() is None and time.monotonic() < end, process.returncode
            time.sleep(.01)
    (folder / 'new').write_text('# more rows\n' * 9 + rows.format('New'))
    (folder / 'new').replace(first)
    os.close(door)
    airport = json.loads(process.communicate(timeout=60)[0])
    assert airport.get('catalogue', airport).get('name') == 'Old', airport


ND_PAGE = """<!doctype html><script>
const post = (data) => webkit.messageHandlers.a380.postMessage(data), airport = (id, icao) => post({ type: 'a380x-airport', id, icao });
const said = {}, wanted = 6, say = (key, value) => { said[key] = value;
  if (Object.keys(said).length === wanted) post({ type: 'a380x-error', text: 'DONE ' + JSON.stringify(said) }); };
window.__a380Nd = {
  airportResult(id, why, map) {
    say(id, why || [map.catalogue.idarpt, map.xwb.rwys.length]);
    if (id === 1) { const where = [map.catalogue.coordinates.lat, map.catalogue.coordinates.lon, ...map.around];
      for (const bad of ['XT10; ls', 7, undefined]) post({ type: 'a380x-airport-buildings', icao: bad, where });
      for (const bad of [undefined, [1, 2], ['a', 1, 2, 3, 4, 5], [1, 2, 3, 4, 5, 1e9], [1, 2, 3, 4, 5, NaN]]) post({ type: 'a380x-airport-buildings', icao: 'XT10', where: bad });
      post({ type: 'a380x-airport-buildings', icao: 'XT10', where }); }
  },
  airportBuildings(icao, list) { say('buildings', list && [icao, ...list.map((f) => [f.properties, f.geometry.coordinates[0].length])]); } };
if (location.search.includes('index=1')) { airport(9, '../XT10'); airport('x', 'XT10');
  airport(1, 'XT10'); airport(2, 'XT30'); airport(3, 'ZZZZ'); airport(4, 'XT33'); airport(5, 'XT10'); }
</script>"""

# both NDs ask at the same time, and DISPLAY AIRPORT asks again; a reader that always fails and says another number each time
TWICE_PAGE = """<!doctype html><script>
const post = (data) => webkit.messageHandlers.a380.postMessage(data), airport = (id) => post({ type: 'a380x-airport', id, icao: 'XT10' }), said = {};
window.__a380Nd = { airportResult(id, why) { said[id] = why; if (id === 2) airport(3); if (id === 3) post({ type: 'a380x-error', text: 'DONE ' + JSON.stringify(said) }); } };
if (location.search.includes('index=1')) { airport(1); airport(2); }
</script>"""
FAILS = "globalThis.a380xAirport = () => { const end = Date.now() + 500; while (Date.now() < end); throw new Error('try ' + Math.random()); };"


def test_helper(helper, root, folder, python, page=ND_PAGE, script=None):
    """The helper with an ND page that asks as the real one does; python: what A380X_PYTHON says; script: instead of the reader"""
    spec = importlib.util.spec_from_file_location('xp_kit_transport', TOOLS / 'xp_kit_transport.py')
    transport = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(transport)
    kit = folder / 'xp-kit'
    kit.mkdir(parents=True)
    for name in ('pfd', 'nd', 'mfd', 'sd', 'efb'):
        (kit / f'{name}.html').write_text(page if name == 'nd' else '<!doctype html>')
    for source in (PAGE / 'airport-reader.js', PAGE / 'airport_worker.py', TOOLS / 'nd_airport_preview.py'):
        (kit / source.name).write_bytes(source.read_bytes())
    if script:
        (kit / 'airport-reader.js').write_text(script)
    with (folder / 'shared').open('wb+') as file:
        file.truncate(ctypes.sizeof(transport.Shared))
        memory = mmap.mmap(file.fileno(), 0)
    shared = transport.Shared.from_buffer(memory)
    shared.magic, shared.version = 0x58333830, transport.VERSION
    nowhere = {name: 'http://127.0.0.1:9' for name in ('http_proxy', 'https_proxy')}
    process = subprocess.Popen([helper, folder / 'shared', kit, f'{root}/'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                               env={**os.environ, **nowhere, 'A380X_PYTHON': str(python)})
    try:
        end, text = time.monotonic() + 60, ''
        while not text.startswith('DONE ') and time.monotonic() < end and process.poll() is None:
            time.sleep(.05)
            text = shared.error.decode('utf-8', 'replace')
    finally:
        process.terminate()
        process.wait(10)
    assert text.startswith('DONE '), (process.returncode, text)
    assert not list(kit.rglob('*.pyc')), 'nothing is written into the aircraft'
    return json.loads(text[5:])


def test_in_the_aircraft(helper, root, folder):
    maps = {'1': ['XT10', 4], '2': 'runway: no runway in the scenery', '3': 'missing: in no scenery pack', '4': ['XT33', 1], '5': ['XT10', 4]}
    said = test_helper(helper, root, folder / 'without', '/nothing/python3')
    assert said == {**maps, 'buildings': None}, said
    said = test_helper(helper, root, folder / 'fails', '/nothing/python3', TWICE_PAGE, FAILS)
    assert said['1'].startswith('failed: Error: try 0.') and said['1'] == said['2'] != said['3'], said   # one try for both NDs
    python = folder / 'python3'
    python.write_text('no program')   # there, but it cannot be started: the map is not worse for it
    python.chmod(0o755)
    said = test_helper(helper, root, folder / 'broken', python)
    assert said == {**maps, 'buildings': ['XT10']}, said
    python.write_text('#!/bin/sh\nprintf \'[{"properties":"%s","geometry":{"coordinates":[[]]}}]\' "$SSL_CERT_FILE"')   # what it gets for its request
    certificates = os.environ.get('SSL_CERT_FILE', '/etc/ssl/cert.pem')
    said = test_helper(helper, root, folder / 'certificates', python)
    assert said == {**maps, 'buildings': ['XT10', [certificates, 0]]}, said
    lat, lon = with_python(root, 'XT10')['catalogue']['coordinates'].values()
    house = [[lat, lon], [lat + .001, lon], [lat + .001, lon + .001], [lat, lon + .001], [lat, lon]]
    kept = root / 'Output/caches/A380X OANS buildings/XT10.json'
    kept.parent.mkdir(parents=True)
    kept.write_text(json.dumps({'buildings': [{'terminal': True, 'ring': house}, {'terminal': False, 'ring': house}]}))
    said = test_helper(helper, root, folder / 'with', sys.executable)
    assert said == {**maps, 'buildings': ['XT10', *([{'feattype': 27, 'id': n, 'plysttyp': kind}, 5] for n, kind in ((1, 1), (2, 4)))]}, said


def test_installed(helper, root, count):
    """Airports of the installed X-Plane, evenly spread over its file, and those of all custom sceneries"""
    codes = []
    for source in reader.scenery_sources(root):
        if source.is_file():
            heads = [head[4] for head, _codes, _block in reader.airports_in(source)]
            codes += heads if 'Custom Scenery' in source.parts else heads[::max(1, len(heads) // count)]
    total, maps = 0, 0
    for code in dict.fromkeys(codes):
        airport = same(helper, root, code)
        maps += 'xwb' in airport
        total += values(airport)
    return f'; X-Plane: {len(set(codes))} airports, {maps} maps, {total} values the same'


def main():
    with tempfile.TemporaryDirectory(prefix='a380x-airports-') as name:
        folder = Path(name).resolve()
        if len(sys.argv) > 1:
            helper = Path(sys.argv[1]).resolve()
        else:
            helper = folder / 'A380XDisplayHost'
            subprocess.run(['clang', '-std=c11', '-O2', '-fobjc-arc', HERE / 'a380x_xpkit_host.m', *(word for framework in (
                'Cocoa', 'WebKit', 'CoreGraphics', 'Accelerate', 'IOSurface', 'JavaScriptCore') for word in ('-framework', framework)), '-o', helper], check=True)
        root = folder / 'X-Plane'
        scenery(root)
        count = test_airports(helper, root)
        test_tables(helper, root, folder / 'tables')
        test_search(root, folder / 'search')
        test_list(helper, root)
        test_pieces(helper, folder / 'pieces')
        test_replaced(helper, folder / 'replaced')
        test_in_the_aircraft(helper, root, folder)
        more = test_installed(helper, Path(sys.argv[2]), int(sys.argv[3])) if len(sys.argv) > 3 else ''
        print(f'airport reader: ok, {len(AIRPORTS)} invented and {len(RANDOM)} random airports, {count} values the same with and without Python{more}')


if __name__ == '__main__':
    main()
