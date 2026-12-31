"""Read-only X-Plane apt.dat geometry for the ND/OANS airport map (docs/AIRPORT_MAP_READER.md).

This is NOT a licensed AMDB or a source of declared operational distances.
Coordinates and pavement outlines are real scenery data; runway lengths are
geometric. No buildings, taxi clearances or BTV stopping predictions are invented.

Two readers make the same map: this one on Windows (with the Python that comes with the aircraft) and
native/avionics/xp-kit-nd/airport-reader.js on the Mac. WHAT CHANGES HERE CHANGES THERE: the build compares both, value by
value (native/avionics/test_airport_reader.py). So only operations that give the same bits everywhere: no math.dist,
math.hypot, ** or sum() of fractions, which differ between Python versions.

Record definitions: https://developer.x-plane.com/article/airport-data-apt-dat-12-00-file-format-specification/
"""
import contextlib
import hashlib
import math
import os
import re
from pathlib import Path

XP = Path.home() / 'Library/Application Support/Steam/steamapps/common/X-Plane 12'
R = 6371000
# In projected airport metres, rather than a fixed count that facets long curves
# and oversamples short ones. Even a malformed source span has a bounded cost.
CURVE_TOLERANCE_M = .20
CURVE_MAX_DEPTH = 10
VERTEX_EPSILON_M = .001
# Painted line classes as Project XWB 2.18.0 (MIT) reads them: yellow centrelines (incl. stand lead-ins),
# dashed yellow lanes and hold lines. Roadway, edge, light-only and unknown styles are not drawn.
LINE_LAYERS = (({1, 7, 51, 57, 60}, 'taxiwayguidanceline', 16),
               ({2, 8, 9, 52, 58, 59}, 'taxiwayintersectionmarking', 17),
               ({4, 5, 6, 54, 55, 56}, 'taxiwayholdingposition', 18))
APRON_WORDS = ('apron', 'ramp', 'gate', 'stand', 'park', 'cargo')   # XWB: a pavement named so is apron
LANE_WIDTH_M = {'a': 7.5, 'b': 10.5, 'c': 15, 'd': 18, 'e': 23, 'f': 25}   # XWB, by ICAO class of the ATC edge
# Outside of these limits a row has a wrong number in it. X-Plane 12.4: runways up to 11.9 km, 2.8 km wide (a dirt field).
RUNWAY_LENGTH_M, RUNWAY_WIDTH_M, BLAST_PAD_M = (10, 20000), 3000, 400
DATUM_MAX_M = 5000   # 195 airports of X-Plane 12.4 give a reference point up to half the world away from their runways
AROUND_MAX_M = 25000   # a parking place with a wrong number is no reason to ask for the buildings of half the world
BLANKS = ' \t\r\n\v\f'
NUMBER = re.compile(r'[+-]?(?:[0-9]+\.?[0-9]*|\.[0-9]+)(?:[eE][+-]?[0-9]+)?')
RECORD = re.compile(r'[0-9]{1,4}')
NODES, CURVES, CLOSING, ENDING = (frozenset(c.split()) for c in ('111 112 113 114 115 116', '112 114 116', '113 114', '115 116'))
# The first two characters of the rows that tell which airport comes: only these are looked at while X-Plane's 380 MB pass by.
# str.split takes more than BLANKS for a blank.
HEADS = frozenset(['1', '16', '17', '99', '13', '10'] + [a for b in map(chr, range(256)) if b.isspace() for a in ('1' + b, *(b + chr(c) for c in range(256)))])


class AirportProblem(Exception):
    """Why there is no map; reason: 'missing' (no scenery has the airport), 'runway' (a heliport or a seaplane base) or 'broken'."""
    def __init__(self, reason, text):
        super().__init__(text)
        self.reason = reason


def number(text):
    """A number of the scenery; None for anything else: one broken row must not take the whole map away."""
    value = float(text) if NUMBER.fullmatch(text) else math.inf
    return value if math.isfinite(value) else None


def place(fields):
    """(lat, lon) of two fields, None when they are not a place on the earth. Behind the date line X-Plane goes on to 180.01."""
    values = [number(f) for f in fields]
    return tuple(values) if len(values) == 2 and None not in values and abs(values[0]) <= 90 and abs(values[1]) <= 360 else None


def distance(a, b):
    dx, dy = a[0] - b[0], a[1] - b[1]
    return math.sqrt(dx * dx + dy * dy)


def runway(f):
    """What the map needs of a row 100; None when it cannot be a runway."""
    a, b, width = place(f[9:11]), place(f[18:20]), number(f[1]) if len(f) > 1 else None
    if not a or not b or not width or not 0 < width <= RUNWAY_WIDTH_M:
        return None
    length = distance(project(*b, a), (0, 0))
    if not RUNWAY_LENGTH_M[0] <= length <= RUNWAY_LENGTH_M[1]:
        return None
    more = lambda k: (number(f[k]) if len(f) > k else None) or 0.0
    return {'width': width, 'ends': [{'id': f[k], 'at': at, 'displaced': more(k+3) if 0 <= more(k+3) < length else 0.0,
                                      'blast': max(0.0, min(more(k+4), BLAST_PAD_M)), 'marking': int(more(k+5))} for k, at in ((8, a), (17, b))]}


def inside(point, ring):
    x, y, result = point[0], point[1], False
    for (x1, y1), (x2, y2) in zip(ring, ring[1:] + ring[:1]):
        if (y1 > y) != (y2 > y) and x < (x2 - x1) * (y - y1) / (y2 - y1) + x1:
            result = not result
    return result


def inside_any(point, areas):
    """areas: [(box, ring)]; the box first, because an airport has thousands of taxiway pieces and large aprons."""
    return any(b[0] <= point[0] <= b[2] and b[1] <= point[1] <= b[3] and inside(point, ring) for b, ring in areas)


def boxed(ring):
    xs, ys = [p[0] for p in ring], [p[1] for p in ring]
    return (min(xs), min(ys), max(xs), max(ys)), ring


def runway_markings(a, b, width, ends):
    """White runway paint (AMDB runwaymarking polygons) from the row 100 marking codes, ICAO/EASA layout:
    side stripes, centreline dashes, threshold bars, aiming points and touchdown-zone bars.
    shortcut: no designator numbers or displaced-threshold arrows, the OANS labels name the runway ends."""
    length = distance(a, b)
    u = [(b[0]-a[0])/length, (b[1]-a[1])/length]
    n = [-u[1], u[0]]

    def rect(s0, s1, d0, d1):
        return [[a[0]+u[0]*s+n[0]*d, a[1]+u[1]*s+n[1]*d] for s, d in ((s0,d0),(s1,d0),(s1,d1),(s0,d1),(s0,d0))]

    codes = [code for _, code in ends]
    if max(codes) < 1:
        return []
    half, out = width/2, []
    if max(codes) >= 2:
        out += [rect(0, length, half-1.8, half-.9), rect(0, length, -half+.9, -half+1.8)]
    first, last = ends[0][0]+80, length-ends[1][0]-80
    s = first
    while s + 30 <= last:
        out.append(rect(s, s+30, -.45, .45)); s += 50
    bars = 16 if width >= 60 else 12 if width >= 45 else 8 if width >= 30 else 6 if width >= 23 else 4
    for (displaced, code), sign, base in ((ends[0], 1, 0), (ends[1], -1, length)):
        if code < 2:
            continue
        along = lambda s0, s1: (base+sign*s0, base+sign*s1) if sign > 0 else (base+sign*s1, base+sign*s0)
        t = displaced
        step = (half-6)/(bars//2-1)
        for k in range(bars//2):
            c = half-3-k*step
            out += [rect(*along(t+6, t+36), c-.9, c+.9), rect(*along(t+6, t+36), -c-.9, -c+.9)]
        aim = 400 if length-displaced >= 2400 else 300
        if length-displaced >= 1200:
            out += [rect(*along(t+aim, t+aim+50), 10, 19), rect(*along(t+aim, t+aim+50), -19, -10)]
        if code in (3, 5, 7):
            for offset, count in ((150, 3), (450, 2), (600, 2), (750, 1), (900, 1)):
                if t+offset+22.5 > (length-displaced)/2+t:
                    break
                for k in range(count):
                    c = 11+k*3.3
                    out += [rect(*along(t+offset, t+offset+22.5), c-.9, c+.9),
                            rect(*along(t+offset, t+offset+22.5), -c-.9, -c+.9)]
    return out


def project(lat, lon, origin):
    lat, lon, lat0, lon0 = map(math.radians, (lat, lon, *origin))
    delta = lon - lon0
    dot = min(1, max(-1, math.sin(lat0) * math.sin(lat) + math.cos(lat0) * math.cos(lat) * math.cos(delta)))
    c = math.acos(dot)
    k = c / math.sin(c) if c > 1e-10 else 1
    return [R * k * math.cos(lat) * math.sin(delta),
            R * k * (math.cos(lat0) * math.sin(lat) - math.sin(lat0) * math.cos(lat) * math.cos(delta))]


def unproject(x, y, origin):
    lat0, lon0 = map(math.radians, origin)
    rho = math.sqrt(x * x + y * y)
    if rho < 1e-8:
        return [origin[1], origin[0]]
    c = rho / R
    lat = math.asin(min(1, max(-1, math.cos(c) * math.sin(lat0) + y * math.sin(c) * math.cos(lat0) / rho)))
    lon = lon0 + math.atan2(x * math.sin(c), rho * math.cos(lat0) * math.cos(c) - y * math.sin(lat0) * math.sin(c))
    return [math.degrees(lon), math.degrees(lat)]


# ---- the scenery: native/avionics/a380x_airport_block.h does the same for the Mac ----------------------------------
def decoded(raw):
    """Text of the scenery: UTF-8, or Latin-1 as older files have it. Line by line, some files have both."""
    try:
        return raw.decode('utf-8')
    except UnicodeDecodeError:
        return raw.decode('latin-1')


def scenery_sources(root=XP):
    """Where every scenery pack that is switched on would have its apt.dat, in X-Plane's order; the last one is X-Plane's own."""
    try:
        packs = [line[13:].strip(BLANKS) for line in map(decoded, (root / 'Custom Scenery/scenery_packs.ini').read_bytes().splitlines())
                 if line.startswith('SCENERY_PACK ')]
    except OSError:
        packs = []
    sources = []
    for pack in packs + ['*GLOBAL_AIRPORTS*']:
        source = root / ('Global Scenery/Global Airports' if pack == '*GLOBAL_AIRPORTS*' else pack) / 'Earth nav data/apt.dat'
        if source not in sources:
            sources.append(source)
    return sources


def airports_in(path):
    """Every airport of an apt.dat, one after the other: (fields of its first row, codes of its rows 1302, its rows as read).
    A file of 380 MB passes by and is never held."""
    head, codes, block = None, {}, []
    with path.open(encoding='latin-1') as file:   # every byte is a character here, what needs it is decoded() later
        for line in file:
            if line[:2] in HEADS and (f := line.split()):
                if f[0] in ('1', '16', '17', '99'):
                    if head:
                        yield head, codes, block
                    head, codes, block = f if len(f) > 4 and f[0] != '99' else None, {}, []
                elif f[0] == '1302' and len(f) > 2:
                    codes.setdefault(f[1], f[2])
            if head:
                block.append(line)
    if head:
        yield head, codes, block


def rank(code, head, codes):
    """How well an airport fits a code, 5 best, 0 not at all. In X-Plane 12.4 two airports share 54 codes: a Dutch heliport has the
    local code YPAD and comes before Adelaide, and a closed airport often keeps the ICAO code of the new one."""
    if codes.get('icao_code') == code:
        return 3 if len(head) > 5 and head[5].startswith('[X]') else 5 if head[4] == code else 4
    return 2 if head[4] == code else int(codes.get('local_code') == code)


def find_airport(code, sources):
    """(its rows, its file) from the first scenery pack that has the airport with a runway. A pack that only shares a local code
    comes after all others; a pack with the airport's name and no runway (a heliport, a set of vehicles) is passed over."""
    second, known, unread = None, False, False
    for path in sources:
        best, found = 0, None
        try:
            for head, codes, block in airports_in(path):
                fits = rank(code, head, codes)
                known = known or fits > 0
                if fits > best and any(f[:1] == ['100'] and runway(f) for f in map(str.split, block)):
                    best, found = fits, (block, path)
                    if best == 5:
                        break
        except (FileNotFoundError, NotADirectoryError, IsADirectoryError, ValueError):   # most packs have no airports
            pass
        except OSError:
            unread = True
        if best > 1:
            return clean(found[0]), path
        second = second or found
    if second:
        return clean(second[0]), second[1]
    if known:
        raise AirportProblem('runway', 'no runway in the scenery')
    raise AirportProblem('broken' if unread else 'missing', 'the scenery cannot be read' if unread else 'in no scenery pack')


def clean(block):
    """The rows without comments, empty ones and blanks at their ends."""
    rows = [line.strip(BLANKS) for line in block]
    return [line if line.isascii() else decoded(line.encode('latin-1')) for line in rows if line and line[0] != '#']


# ---- curves ---------------------------------------------------------------------------------------------------------
def _distance_to_segment_squared(point, first, last):
    dx, dy = last[0] - first[0], last[1] - first[1]
    length_squared = dx * dx + dy * dy
    t = (max(0, min(1, ((point[0] - first[0]) * dx + (point[1] - first[1]) * dy) / length_squared))
         if length_squared else 0)
    ex, ey = point[0] - first[0] - t * dx, point[1] - first[1] - t * dy
    return ex * ex + ey * ey


def _curve_endpoints(first, control1, control2, last, tolerance_m, max_depth):
    """Yield adaptively flattened cubic endpoints in source order.

    A Bezier lies in its control hull. Requiring both handles to lie within the
    chord's tolerance capsule bounds the whole span's geometric chord error,
    including collinear handles that overshoot either endpoint. The depth cap
    bounds pathological scenery input to 2**max_depth segments per source span.
    """
    stack = [(first, control1, control2, last, 0)]
    tolerance_squared = tolerance_m * tolerance_m
    while stack:
        a, b, c, d, depth = stack.pop()
        if (depth >= max_depth or
                max(_distance_to_segment_squared(b, a, d), _distance_to_segment_squared(c, a, d)) <= tolerance_squared):
            yield d
            continue
        ab, bc, cd = ([(p[j] + q[j]) * .5 for j in (0, 1)] for p, q in ((a, b), (b, c), (c, d)))
        abc, bcd = ([(p[j] + q[j]) * .5 for j in (0, 1)] for p, q in ((ab, bc), (bc, cd)))
        middle = [(abc[j] + bcd[j]) * .5 for j in (0, 1)]
        stack.append((middle, bcd, cd, d, depth + 1))
        stack.append((a, ab, abc, middle, depth + 1))


def flatten(nodes, origin, closed, *, tolerance_m=CURVE_TOLERANCE_M, max_depth=CURVE_MAX_DEPTH):
    """Project apt.dat nodes, preserving endpoints, ring closure and split handles."""
    if not nodes:
        return []
    if tolerance_m <= 0 or not math.isfinite(tolerance_m) or not 0 <= max_depth <= CURVE_MAX_DEPTH:
        raise ValueError('Invalid airport curve tolerance or subdivision bound')
    result = []
    projected = [project(*node[:2], origin) for node in nodes]
    controls = [project(*node[2:], origin) if len(node) == 4 else point for node, point in zip(nodes, projected)]

    def append(point):
        if not result or distance(result[-1], point) >= VERTEX_EPSILON_M:
            result.append(point)

    limit = len(nodes) if closed else len(nodes) - 1
    for i in range(limit):
        next_i = (i + 1) % len(nodes)
        first, last = nodes[i], nodes[next_i]
        a, b = projected[i], projected[next_i]
        # WED encodes split handles as colocated nodes. A span with only
        # one curved endpoint is a zero-length connector, not a real loop.
        if distance(a, b) < VERTEX_EPSILON_M and (len(first) != 4 or len(last) != 4):
            continue
        append(a)
        if len(first) == 4 or len(last) == 4:
            c2 = [2 * b[j] - controls[next_i][j] for j in (0, 1)]
            for point in _curve_endpoints(a, controls[i], c2, b, tolerance_m, max_depth):
                append(point)
        else:
            append(b)
    if result and closed:
        if distance(result[-1], result[0]) < VERTEX_EPSILON_M:
            result[-1] = result[0]
        else:
            result.append(result[0])
    elif result:
        # Retain the exact source endpoint, including sub-millimetre duplicates.
        result[-1] = projected[-1]
    return result


def shapes(rows, origin):
    """(pavements, paint) of the rows 110 and 120 with their nodes: [(name, rings in metres)] and [(name, nodes, line and light
    types of each node, closed)]. A node without a place is left out, but its row still ends the ring; a pavement whose outline is
    nothing goes away with its holes, or the first hole would become pavement."""
    pavements, paint, kind, name, nodes, codes, rings = [], [], None, '', [], [], []
    for f in rows + [['99']]:
        if f[0] not in NODES:
            if kind == '110' and rings and len(rings[0]) >= 4:
                pavements.append((name, [ring for ring in rings if len(ring) >= 4]))
            kind, name = f[0] if f[0] in ('110', '120') else None, ' '.join(f[4 if f[0] == '110' else 1:])
            nodes, codes, rings = [], [], []
        elif kind:
            curved, at = f[0] in CURVES, place(f[1:3])
            if at:
                nodes.append(at + ((place(f[3:5]) or ()) if curved else ()))
                codes.append([int(v) for v in f[5 if curved else 3:] if RECORD.fullmatch(v)])
            if f[0] in CLOSING or f[0] in ENDING:
                if kind == '110' and f[0] in CLOSING:
                    rings.append(flatten(nodes, origin, True))
                elif kind == '120' and len(nodes) >= 2:
                    paint.append((name, nodes, codes, f[0] in CLOSING))
                nodes, codes = [], []
                if kind == '120' and f[0] in ENDING:   # what follows an open line belongs to none
                    kind = None
    return pavements, paint


def chains(nodes, closed, kinds, origin, pieces):
    """The pieces of a painted line that have the same kind after each other, joined: [(kind, points)]. pieces: the pieces in
    metres, kept for the second map."""
    result, last = [], None
    for i in range(len(nodes) if closed else len(nodes) - 1):
        if kinds[i]:
            if i not in pieces:
                pieces[i] = flatten([nodes[i], nodes[(i + 1) % len(nodes)]], origin, False)
            if kinds[i] != last:
                result.append((kinds[i], []))
            points = result[-1][1]
            points.extend(pieces[i][1:] if points else pieces[i])
        last = kinds[i]
    return [chain for chain in result if len(chain[1]) >= 2]


def stands_of(rows, origin):
    """The parking places, rows 1300 with the size and airlines of their row 1301."""
    stands, last = [], None
    for f in rows:
        if f[0] == '1300':
            at, heading = place(f[1:3]), number(f[3]) if len(f) > 3 else None
            last = None
            if at and heading is not None:
                x, y = project(*at, origin)
                last = {'name': ' '.join(f[6:]), 'lat': at[0], 'lon': at[1], 'heading': heading, 'x': x, 'y': y,
                        'cls': f[5] if len(f) > 5 else '', 'cat': None}
                stands.append(last)
        elif f[0] == '1301' and last and len(f) >= 2 and f[1][0].isalpha():
            last['cat'] = f[1][0].upper()
    return stands


# ---- the two maps ---------------------------------------------------------------------------------------------------
def convert(code, lines, source):
    """Both maps of one airport out of its rows: FlyByWire's AMDB features and Project XWB's drawing data."""
    rows = [f for line in lines if (f := line.split()) and RECORD.fullmatch(f[0])]
    about = {f[1]: ' '.join(f[2:]) for f in rows if f[0] == '1302' and len(f) > 2}
    runways = [r for f in rows if f[0] == '100' and (r := runway(f))]
    if not runways:
        raise AirportProblem('runway', 'no runway in the scenery')
    ends = [end for r in runways for end in r['ends']]
    origin = place((about.get('datum_lat', ''), about.get('datum_lon', '')))
    if not origin or all(distance(project(*end['at'], origin), (0, 0)) > DATUM_MAX_M for end in ends):
        origin = ends[0]['at']
    for end in ends:
        end['xy'] = project(*end['at'], origin)
    catalogue = {'idarpt': code, 'iata': about.get('iata_code'), 'name': ' '.join(rows[0][5:]) or code,
                 'coordinates': {'lat': origin[0], 'lon': origin[1]}, 'elev': (number(''.join(rows[0][1:2])) or 0) * .3048,
                 'city': about.get('city')}
    features, identifier = {}, 0

    def add(layer, kind, geometry, **properties):
        nonlocal identifier
        identifier += 1
        features.setdefault(layer, {'type': 'FeatureCollection', 'features': []})['features'].append({
            'type': 'Feature', 'properties': {'feattype': kind, 'id': identifier, **properties}, 'geometry': geometry})

    add('aerodromereferencepoint', 26, {'type': 'Point', 'coordinates': [0, 0]},
        ident=code, name=catalogue['name'], iata=catalogue['iata'] or '')
    for r in runways:
        (one, two), width = r['ends'], r['width']
        a, b = one['xy'], two['xy']
        length = distance(a, b)
        nx, ny = -(b[1]-a[1])/length*width/2, (b[0]-a[0])/length*width/2
        ring = [[a[0]+nx,a[1]+ny], [b[0]+nx,b[1]+ny], [b[0]-nx,b[1]-ny], [a[0]-nx,a[1]-ny]]
        heading = math.degrees(math.atan2(b[0]-a[0], b[1]-a[1])) % 360
        r['pair'] = pair = one['id']+'.'+two['id']
        add('runwayelement', 0, {'type':'Polygon','coordinates':[ring+[ring[0]]]}, idrwy=pair)
        add('taxiwayshoulder', 15, {'type':'Polygon','coordinates':[ring+[ring[0]]]})   # drawn as the brown edge
        for marking in runway_markings(a, b, width, ((one['displaced'], one['marking']), (two['displaced'], two['marking']))):
            add('runwaymarking', 3, {'type':'Polygon','coordinates':[marking]}, idrwy=pair)
        add('paintedcenterline', 4, {'type':'LineString','coordinates':[a,b]}, idrwy=pair,
            midpoint={'type':'Point','coordinates':[(a[0]+b[0])/2,(a[1]+b[1])/2]})
        for end, bearing, direction in ((one, heading, 1), (two, (heading+180)%360, -1)):
            threshold = [end['xy'][i] + direction*(b[i]-a[i])/length*end['displaced'] for i in (0,1)]
            add('runwaythreshold', 2, {'type':'Point','coordinates':threshold}, idthr=end['id'], lda=round(length-end['displaced']),
                tora=round(length), brngtrue=bearing, brngmag=bearing)
    pavements, paint = shapes(rows, origin)
    pieces = [{} for _ in paint]
    for (name, nodes, codes, closed), kept in zip(paint, pieces):
        # Only the LINE_LAYERS paint codes; a chain keeps one class and one code set.
        kinds = [next(((k, tuple(sorted(set(c) & layer[0]))) for k, layer in enumerate(LINE_LAYERS) if layer[0].intersection(c)), None) for c in codes]
        for (layer, line_codes), points in chains(nodes, closed, kinds, origin, kept):
            add(LINE_LAYERS[layer][1], LINE_LAYERS[layer][2], {'type':'LineString','coordinates':points},
                source_kind='xplane_painted_centerline', source_line_codes=list(line_codes), source_name=name)
    stands = stands_of(rows, origin)
    for s in stands:
        if s['name']:
            add('parkingstandlocation', 23, {'type':'Point','coordinates':[s['x'],s['y']]}, idstd=s['name'])
    # XWB, as the A350 OANS: apron dark, taxiways light with a brown shoulder. Apron = a pavement whose name says
    # so or that holds a parking stand.
    areas = []   # (name, rings, is it an apron)
    for name, rings in pavements:
        outer = [boxed(rings[0])]
        areas.append((name, rings, any(word in name.lower() for word in APRON_WORDS) or any(inside_any((s['x'], s['y']), outer) for s in stands)))
        if areas[-1][2]:
            add('apronelement', 21, {'type':'Polygon','coordinates':rings}, source_name=name)
        else:
            add('taxiwayelement', 14, {'type':'Polygon','coordinates':rings}, source_name=name)
            add('taxiwayshoulder', 15, {'type':'Polygon','coordinates':rings})   # drawn as the brown edge under all pavement
    aprons = [boxed(rings[0]) for _, rings, apron in areas if apron]
    # Scenery ATC taxi-edge geometry is useful where painted centrelines are
    # absent or use unknown styles. It is background geometry, NOT a clearance
    # or an assertion that a taxiway is suitable for the A380's wingspan.
    # With painted centrelines the edges only carry the taxiway names (a line taxiway element has no fill).
    painted = 'taxiwayguidanceline' in features
    taxi_nodes = {f[4]: project(*at, origin) for f in rows if f[0] == '1201' and len(f) >= 5 and (at := place(f[1:3]))}
    edges = [{'a': f[1], 'b': f[2], 'p': taxi_nodes[f[1]], 'q': taxi_nodes[f[2]], 'kind': f[4], 'name': ' '.join(f[5:]),
              'w': LANE_WIDTH_M.get(f[4][8:9].lower(), 18)}
             for f in rows if f[0] == '1202' and len(f) >= 5 and f[1] in taxi_nodes and f[2] in taxi_nodes]
    taxiways = [e for e in edges if e['kind'].startswith('taxiway')]
    for e in taxiways:
        p, q = e['p'], e['q']
        add(*(('taxiwayelement',14) if painted else ('taxiwayguidanceline',16)),{'type':'LineString','coordinates':[p,q]},
            idlin=e['name'], source_kind='xplane_atc_taxi_edge')
        length = distance(p, q)
        if length > .1 and inside_any(((p[0]+q[0])/2, (p[1]+q[1])/2), aprons):
            # XWB: taxi lanes over the dark apron in the light taxiway grey, extended by half a width at each end
            half = e['w']/2
            ux, uy = (q[0]-p[0])/length*half, (q[1]-p[1])/length*half
            lane = [[p[0]-ux-uy, p[1]-uy+ux], [q[0]+ux-uy, q[1]+uy+ux], [q[0]+ux+uy, q[1]+uy-ux], [p[0]-ux+uy, p[1]-uy-ux]]
            add('taxiwayelement', 14, {'type':'Polygon','coordinates':[lane+[lane[0]]]}, source_kind='xplane_apron_taxi_lane')
    for name, coordinates, pair in runway_exits(taxiways, taxi_nodes, runways):
        add('runwayexitline', 19, {'type':'LineString','coordinates':coordinates}, idlin=name, idrwy=pair,
            source_kind='xplane_atc_taxi_network')
    # The surroundings (south, west, north, east) in which add_buildings asks for buildings.
    corners = [unproject(*p, origin) for layer in ('aerodromereferencepoint', 'runwaythreshold', 'parkingstandlocation', 'runwayelement')
               for f in features.get(layer, {'features': []})['features'] for p in
               (f['geometry']['coordinates'][0] if layer == 'runwayelement' else [f['geometry']['coordinates']])
               if distance(p, (0, 0)) <= AROUND_MAX_M]
    return {'catalogue': catalogue, 'origin': origin, 'features': features,
            'runways': [{'name': r['ends'][0]['id']+'/'+r['ends'][1]['id'], 'length_m': round(distance(r['ends'][0]['xy'], r['ends'][1]['xy'])),
                         'width_m': r['width']} for r in runways],
            'xwb': xwb_geometry(runways, areas, aprons, list(zip(paint, pieces)), taxi_nodes, edges, stands, origin),
            'around': [min(c[1] for c in corners) - .005, min(c[0] for c in corners) - .007,
                       max(c[1] for c in corners) + .005, max(c[0] for c in corners) + .007],
            'stands': [{k: s[k] for k in ('name', 'lat', 'lon', 'heading')} for s in stands],
            'source': str(source), 'source_block_sha256': hashlib.sha256('\n'.join(lines).encode()).hexdigest(),
            'limitations': ['Scenery geometry, not operational AMDB', 'Runway exits come from the scenery ATC taxi network', 'Runway distances are geometric, not declared distances',
                            'Magnetic variation is zero in the preview fixture', 'Buildings come from OpenStreetMap when online (add_buildings)',
                            'ATC taxi edges are background geometry, not clearances or wingspan approvals; curved ATC edges are drawn straight']}


EXIT_LENGTH_M = 120.0      # an exit line follows the taxi network this far from the runway
EXIT_MAX_EDGES = 6
EXIT_RUNWAY_MARGIN_M = 3.0 # a taxi node within half the runway width plus this is on the runway
EXIT_MIN_SPACING_M = 30.0


def _on_runway(point, runways):
    """Index of the runway the projected point lies on, else None."""
    for index, r in enumerate(runways):
        a, b = r['ends'][0]['xy'], r['ends'][1]['xy']
        dx, dy, length = b[0]-a[0], b[1]-a[1], distance(b, a)
        t = ((point[0]-a[0])*dx + (point[1]-a[1])*dy) / length
        lateral = abs((point[0]-a[0])*dy - (point[1]-a[1])*dx) / length
        if -EXIT_RUNWAY_MARGIN_M <= t <= length + EXIT_RUNWAY_MARGIN_M and lateral <= r['width']/2 + EXIT_RUNWAY_MARGIN_M:
            return index
    return None


def runway_exits(taxiways, taxi_nodes, runways):
    """Runway exit lines (AMDB feature 19) for FlyByWire's OANS brake-to-vacate exit selection, from the scenery's ATC
    taxi network: every taxiway edge leaving a runway node for a node off the runways, followed outward along the
    straightest taxiway continuation for EXIT_LENGTH_M. Named after the first named edge; unnamed exits are left out
    (the OANS selects an exit by its label). Scenery geometry, not a declared exit or a wingspan approval."""
    adjacency = {}
    for e in taxiways:
        if e['a'] != e['b']:
            adjacency.setdefault(e['a'], []).append((e['b'], e['name']))
            adjacency.setdefault(e['b'], []).append((e['a'], e['name']))
    on_runway = {node: _on_runway(taxi_nodes[node], runways) for node in adjacency}
    exits, starts = [], []
    for start in sorted(adjacency):
        on = on_runway[start]
        if on is None:
            continue
        for first, first_name in adjacency[start]:
            if on_runway[first] is not None:
                continue
            path, names, previous, node = [taxi_nodes[start], taxi_nodes[first]], [first_name], start, first
            length = distance(path[0], path[1])
            for _ in range(EXIT_MAX_EDGES - 1):
                if length >= EXIT_LENGTH_M:
                    break
                heading = math.atan2(path[-1][1]-path[-2][1], path[-1][0]-path[-2][0])
                best = None
                for nxt, name in adjacency[node]:
                    if nxt == previous or on_runway[nxt] is not None:
                        continue
                    p = taxi_nodes[nxt]
                    turn = abs((math.atan2(p[1]-path[-1][1], p[0]-path[-1][0]) - heading + math.pi) % (2*math.pi) - math.pi)
                    if turn < math.radians(60) and (best is None or turn < best[0]):
                        best = (turn, nxt, name)
                if best is None:
                    break
                previous, node = node, best[1]
                path.append(taxi_nodes[node]); names.append(best[2])
                length += distance(path[-2], path[-1])
            name = next((n for n in names if n), '').upper()
            if not name or len(name) > 8:
                continue
            if any(n == name and r == on and distance(p, path[0]) < EXIT_MIN_SPACING_M for n, r, p in starts):
                continue
            starts.append((name, on, path[0]))
            exits.append((name, path, runways[on]['pair']))
    return exits


# ---- Project XWB (MIT) build_geo, for the ND OANS map layer (native/avionics/xp-kit-nd/oans-xwb-layer.js) ----------
XWB_LINE_CLASS = {**dict.fromkeys((1, 7, 51, 57, 60), 'cl'), **dict.fromkeys((2, 8, 9, 52, 58, 59), 'dy'),
                  20: 'ws', 21: 'ws', 22: 'wd', **dict.fromkeys((4, 5, 6, 54, 55, 56), 'hold')}
XWB_LIGHT_CLASS = {101: 'cl', 105: 'cl', 107: 'cl', 108: 'cl', 103: 'hold', 104: 'hold'}
XWB_STAND_CAT = {'A': (15, 15), 'B': (24, 22), 'C': (36, 40), 'D': (52, 56), 'E': (65, 72), 'F': (80, 75)}
SQUARE_M, SQUARES_MAX = 100, 400
LEAD_IN_M = 60   # places on one axis so close to each other share their lead-in line (the positions A, B, C of one stand)


class Squares:
    """Things by the squares of 100 m they touch: a stand looks at its neighbourhood, not at the whole airport. What touches
    very many (a taxiway of some km, a node with a wrong number) is near to everything."""
    def __init__(self):
        self.squares, self.everywhere = {}, []

    @staticmethod
    def touched(x0, y0, x1, y1):
        c0, c1, r0, r1 = (math.floor(v / SQUARE_M) for v in (min(x0, x1), max(x0, x1), min(y0, y1), max(y0, y1)))
        return None if (c1-c0+1) * (r1-r0+1) > SQUARES_MAX else [(c, r) for c in range(c0, c1+1) for r in range(r0, r1+1)]

    def add(self, thing, x0, y0, x1, y1):
        squares = self.touched(x0, y0, x1, y1)
        if squares is None:
            self.everywhere.append(thing)
        for square in squares or ():
            self.squares.setdefault(square, []).append(thing)

    def near(self, x0, y0, x1, y1):
        """Maybe a thing more than once: it touches several squares."""
        return self.everywhere + [thing for square in self.touched(x0, y0, x1, y1) for thing in self.squares.get(square, ())]


def _flat(points):
    return [round(v, 1) for p in points for v in p]


def _hull(points):
    points = sorted(set(points))
    if len(points) < 3:
        return points
    cross = lambda o, a, b: (a[0]-o[0])*(b[1]-o[1]) - (a[1]-o[1])*(b[0]-o[0])
    lower, upper = [], []
    for p in points:
        while len(lower) >= 2 and cross(lower[-2], lower[-1], p) <= 0:
            lower.pop()
        lower.append(p)
    for p in reversed(points):
        while len(upper) >= 2 and cross(upper[-2], upper[-1], p) <= 0:
            upper.pop()
        upper.append(p)
    return lower[:-1] + upper[:-1]


def _boxes_overlap(a, b):
    """XWB box_axes_overlap: separating axes of two 4-corner boxes, both shrunk by 1.5 m."""
    for q in (a, b):
        for e in (0, 1):
            ux, uy, length = q[e+1][0]-q[e][0], q[e+1][1]-q[e][1], distance(q[e+1], q[e])
            if length > 0:
                ux, uy = ux/length, uy/length
                pa = [p[0]*ux + p[1]*uy for p in a]
                pb = [p[0]*ux + p[1]*uy for p in b]
                if max(pa) - 1.5 <= min(pb) + 1.5 or max(pb) - 1.5 <= min(pa) + 1.5:
                    return False
    return True


def xwb_geometry(runways, areas, aprons, paint, taxi_nodes, edges, stands, origin):
    """The map geometry Project XWB's build_geo makes from an apt.dat block, in metres east / north of origin:
    runways (ends, displaced thresholds, blast pads), pavement rings (apron or taxiway), painted lines by class
    (cl taxi centreline, dy dashed yellow, ws / wd white solid / dashed, hold), the ATC taxi network (edges, vacate
    points), stand areas (merged boxes by ICAO category), stand labels (MARS groups) and straight stand lead-in lines."""
    rwys = []
    for r in runways:
        one, two = r['ends']
        rwys.append({'w': r['width'], 'id1': one['id'], 'id2': two['id'], 'x1': round(one['xy'][0], 2), 'y1': round(one['xy'][1], 2),
                     'x2': round(two['xy'][0], 2), 'y2': round(two['xy'][1], 2), 'disp1': one['displaced'], 'disp2': two['displaced'],
                     'blast1': one['blast'], 'blast2': two['blast']})
    xs = [r[k] for r in rwys for k in ('x1', 'x2')]
    ys = [r[k] for r in rwys for k in ('y1', 'y2')]
    classes = {'cl': [], 'dy': [], 'ws': [], 'wd': [], 'hold': []}
    first = lambda codes, light: next((c for c in codes if (c >= 100) == light), None)
    has_paint = any(XWB_LINE_CLASS.get(c) == 'cl' for (_, _, codes, _), _ in paint for one in codes for c in one)
    for (_, nodes, codes, closed), pieces in paint:
        kinds = [XWB_LINE_CLASS.get(first(c, False)) or (None if has_paint else XWB_LIGHT_CLASS.get(first(c, True))) for c in codes]
        for kind, points in chains(nodes, closed, kinds, origin, pieces):
            classes[kind].append(points)
    roads = [e for e in edges if e['kind'] != 'runway']

    # taxi centrelines: none painted (fewer than 50 points) -> the taxi network
    no_paint = sum(len(c) for c in classes['cl']) < 50
    net = Squares()   # (from, to, is it paint)
    for c in classes['cl']:
        for a, b in zip(c, c[1:]):
            net.add((a, b, not no_paint), a[0], a[1], b[0], b[1])
    for e in roads:
        net.add((e['p'], e['q'], False), *e['p'], *e['q'])
    if no_paint:
        classes['cl'] += [[e['p'], e['q']] for e in roads]
    # vacate points: named edges with exactly one end on a runway node
    on_rwy = {n for e in edges if e['kind'] == 'runway' for n in (e['a'], e['b'])}
    vac = []
    for e in roads:
        if e['name'] not in ('', '--') and (e['a'] in on_rwy) != (e['b'] in on_rwy):
            p, q = (e['p'], e['q']) if e['a'] in on_rwy else (e['q'], e['p'])
            length = distance(p, q)
            if length >= 1 and not any(v[4] == e['name'] and distance(v, p) < 30 for v in vac):
                vac.append((p[0], p[1], (q[0]-p[0])/length, (q[1]-p[1])/length, e['name']))

    # stands (build_geo "Parkpositionen")
    st, places = [], Squares()
    for s in stands:
        h = math.radians(s['heading'])
        fx, fy = math.sin(h), math.cos(h)
        cat = s['cat'] if s['cat'] in XWB_STAND_CAT else (
            'E' if 'heavy' in s['cls'] else 'C' if 'jets' in s['cls'] else 'B' if 'props' in s['cls'] or 'turbo' in s['cls']
            else 'A' if 'helo' in s['cls'] else 'C')
        span, length = XWB_STAND_CAT[cat]
        name = s['name'].upper()
        base = re.match(r'^(.*\d)[A-Z]$', name)
        places.add(len(st), s['x'], s['y'], s['x'], s['y'])
        st.append({'x': s['x'], 'y': s['y'], 'fx': fx, 'fy': fy, 'rx': fy, 'ry': -fx, 'name': s['name'], 'span': span, 'len': length,
                   'base': base.group(1) if base else name, 'lead': False})

    def around(i, m):   # the other stands less than m metres away: (index, stand, distance squared)
        a = st[i]
        for j in places.near(a['x']-m, a['y']-m, a['x']+m, a['y']+m):
            dx, dy = a['x']-st[j]['x'], a['y']-st[j]['y']
            if j != i and dx*dx + dy*dy < m*m:
                yield j, st[j], dx*dx + dy*dy

    def ray_hit(px, py, dx, dy, tmin, tmax):
        best = None
        x0, y0, x1, y1 = px + dx*tmin, py + dy*tmin, px + dx*tmax, py + dy*tmax
        for a, b, _ in net.near(min(x0, x1) - 1, min(y0, y1) - 1, max(x0, x1) + 1, max(y0, y1) + 1):
            sx, sy, sl = b[0]-a[0], b[1]-a[1], distance(b, a)
            den = dx*sy - dy*sx
            if sl > .1 and abs(den) > .35*sl:
                qx, qy = a[0]-px, a[1]-py
                t, u = (qx*sy - qy*sx)/den, (qx*dy - qy*dx)/den
                if tmin <= t <= tmax and 0 <= u <= 1 and (best is None or t < best):
                    best = t
        return best
    parent = list(range(len(st)))

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i
    for i, a in enumerate(st):
        for j, b, d2 in around(i, LEAD_IN_M):
            limit = .45*max(a['span'], b['span']) + 3
            if d2 < limit*limit or (a['base'] and a['base'] == b['base']):
                parent[find(i)] = find(j)
    mars = [find(i) for i in range(len(st))]
    for s in st:   # tail to the taxi lane behind the stand
        s['hit'] = ray_hit(s['x'], s['y'], -s['fx'], -s['fy'], 10, s['len'] + 45)
        s['tail'] = max(18, min(s['len'] + 3, s['hit'] - 7)) if s['hit'] is not None else s['len'] + 3
        s['hw'] = s['span']/2 + 2
    for i, a in enumerate(st):   # no overlap with the neighbours
        for j, b, _ in around(i, 200):
            if mars[j] != mars[i]:
                for k in (0, .5, 1):
                    qx, qy = b['x'] - b['fx']*b['tail']*k - a['x'], b['y'] - b['fy']*b['tail']*k - a['y']
                    along = -(qx*a['fx'] + qy*a['fy'])
                    if -5 < along < a['tail'] + 5:
                        a['hw'] = min(a['hw'], abs(qx*a['rx'] + qy*a['ry'])/2 - .75)
        a['hw'] = max(a['hw'], 6, .45*(a['span']/2 + 2))
    for s in st:
        fx, fy, rx, ry, hw = s['fx'], s['fy'], s['rx'], s['ry'], s['hw']
        nx, ny, tx, ty = s['x'] + fx*3, s['y'] + fy*3, s['x'] - fx*s['tail'], s['y'] - fy*s['tail']
        s['box'] = [(nx + rx*hw, ny + ry*hw), (nx - rx*hw, ny - ry*hw), (tx - rx*hw, ty - ry*hw), (tx + rx*hw, ty + ry*hw)]
    for i, a in enumerate(st):
        for j, b, _ in around(i, 160):
            if j > i and find(i) != find(j) and _boxes_overlap(a['box'], b['box']):
                parent[find(i)] = find(j)
    groups, labels = {}, {}
    for i, s in enumerate(st):
        groups.setdefault(find(i), []).extend(s['box'])
        labels.setdefault(mars[i], []).append(s)
    stand_areas = [_flat(h) for h in (_hull(g) for g in groups.values()) if len(h) >= 3]
    stand_lbls = []
    for group in labels.values():
        names = sorted((s['name'] for s in group if s['name'] and 'ramp start' not in s['name'].lower()), key=lambda n: (len(n), n))
        if names:
            x = y = 0.0
            for s in group:
                back = min(s['tail']*.3, 18)
                x, y = x + (s['x'] - s['fx']*back), y + (s['y'] - s['fy']*back)
            stand_lbls.append([round(x/len(group), 1), round(y/len(group), 1), '_'.join(names)])
    for i, s in enumerate(st):   # straight lead-in lines where no painted line reaches the stand
        x, y = s['x'], s['y']
        reached = any(painted and ((p[0]-x)*(p[0]-x) + (p[1]-y)*(p[1]-y) < 225 or (q[0]-x)*(q[0]-x) + (q[1]-y)*(q[1]-y) < 225)
                      for p, q, painted in net.near(x-15, y-15, x+15, y+15))
        if reached or any(m['lead'] and abs((x-m['x'])*m['rx'] + (y-m['y'])*m['ry']) < 4 and s['fx']*m['fx'] + s['fy']*m['fy'] > .99
                          for _, m, _ in around(i, LEAD_IN_M)):
            continue
        length = s['hit'] if s['hit'] is not None else s['tail']
        classes['cl'].append([[x, y], [x - s['fx']*length, y - s['fy']*length]])
        s['lead'] = True

    def on_apron(e):
        return any(inside_any(p, aprons) for p in (((e['p'][0]+e['q'][0])/2, (e['p'][1]+e['q'][1])/2), e['p'], e['q']))
    ends = lambda e: _flat((e['p'], e['q']))
    return {'rwys': rwys, 'polys': [[int(apron)] + [_flat(r) for r in rings] for _, rings, apron in areas],
            **{k: [_flat(c) for c in v] for k, v in classes.items()},
            'edges': [ends(e) + [int(e['kind'] == 'runway'), e['name'], e['w']] for e in edges],
            'vac': [[round(x, 1), round(y, 1), round(ux, 3), round(uy, 3), n] for x, y, ux, uy, n in vac],
            'stand_areas': stand_areas, 'stand_lbls': stand_lbls, 'apron_tw': [ends(e) + [e['w']] for e in roads if on_apron(e)],
            'cx': (min(xs) + max(xs))/2, 'cy': (min(ys) + max(ys))/2, 'extent': max(max(xs) - min(xs), max(ys) - min(ys), 1500),
            'n_nodes': len(taxi_nodes)}

# ---- OpenStreetMap buildings (ODbL, (c) OpenStreetMap contributors), queried as Project XWB 2.18.0 (MIT) does ----
OVERPASS_URLS = ('https://overpass-api.de/api/interpreter', 'https://overpass.private.coffee/api/interpreter',
                 'https://overpass.kumi.systems/api/interpreter')
OSM_SKIP = {'no', 'storage_tank', 'roof', 'ruins', 'construction', 'carport', 'shed', 'container', 'tank', 'silo'}
OSM_BUDGET_S = 40


def _overpass(query, deadline):
    import json
    import time
    from urllib.parse import urlencode
    from urllib.request import Request, urlopen
    for url in OVERPASS_URLS:
        left = deadline - time.monotonic()
        if left < 3:
            break
        try:
            request = Request(url, data=urlencode({'data': query}).encode(), headers={'User-Agent': 'A380X-XP12-OANS'})
            with urlopen(request, timeout=min(left, 30)) as response:
                return json.load(response)['elements']
        except Exception:   # overloaded or broken mirror (HTTP 502, HTML error page, timeout): try the next one
            continue
    return None


def osm_buildings(code, box, fetch=_overpass):
    """[{'terminal': bool, 'ring': [[lat, lon], ...]}] of the aerodrome (by ICAO), else of box (south, west, north,
    east); None when no server answered."""
    import time
    deadline = time.monotonic() + OSM_BUDGET_S
    select = '(way["building"]{0};way["aeroway"="terminal"]{0};)->.w;(rel["building"]{0};rel["aeroway"="terminal"]{0};)->.r;' \
             '.w out tags geom;.r out body geom;'
    elements = fetch('[out:json][timeout:25];area["aeroway"="aerodrome"]["icao"="%s"]->.a;' % code + select.format('(area.a)'),
                     deadline)
    if elements == []:   # no aerodrome with this ICAO tag in OSM: the buildings around the scenery instead
        elements = fetch('[out:json][timeout:25];' + select.format('(%.5f,%.5f,%.5f,%.5f)' % box), deadline)
    if elements is None:
        return None
    result = []
    for element in elements:
        tags = element.get('tags', {})
        terminal = tags.get('aeroway') == 'terminal' or tags.get('building') in ('terminal', 'airport_terminal')
        if not terminal and (tags.get('building', 'no') in OSM_SKIP and 'building:part' not in tags):
            continue
        # shortcut: a relation outer ring split over several ways is skipped, not joined; join them if terminals go missing
        ways = [element] if element.get('type') == 'way' else [m for m in element.get('members', [])
                                                              if m.get('type') == 'way' and m.get('role') in ('outer', '')]
        for way in ways:
            ring = [[round(p['lat'], 7), round(p['lon'], 7)] for p in way.get('geometry') or [] if p]
            if len(ring) >= 4 and ring[0] == ring[-1]:
                result.append({'terminal': terminal, 'ring': ring})
    return result


def buildings_of(code, origin, around, cache_dir, fetch=_overpass, first=1):
    """The OSM buildings of an airport as features in metres (verticalpolygonalstructure: terminals plysttyp 1, others 4), from
    cache_dir/<ICAO>.json or fetched once and cached there. None offline: nothing cached, asked again next time."""
    import json
    cache = Path(cache_dir) / (code + '.json')
    try:
        buildings = json.loads(cache.read_text())['buildings']
    except (OSError, ValueError, KeyError):
        buildings = osm_buildings(code, tuple(around), fetch)
        if buildings is None:
            return None
        temporary = cache.with_suffix(f'.{os.getpid()}.tmp')   # on Windows each ND has its own reader
        try:
            cache.parent.mkdir(parents=True, exist_ok=True)
            temporary.write_text(json.dumps({'source': 'OpenStreetMap (ODbL)', 'buildings': buildings}))
            temporary.replace(cache)
        except OSError:   # a full disk, no permission: shown all the same, and asked for again next time
            with contextlib.suppress(OSError):
                temporary.unlink()
    features = []
    for building in buildings:
        ring = [project(lat, lon, origin) for lat, lon in building['ring']]
        if abs(sum(x1 * y2 - x2 * y1 for (x1, y1), (x2, y2) in zip(ring, ring[1:]))) / 2 >= 150:   # XWB: sheds and kiosks are noise on the map
            features.append({'type': 'Feature', 'geometry': {'type': 'Polygon', 'coordinates': [ring]},
                             'properties': {'feattype': 27, 'id': first + len(features), 'plysttyp': 1 if building['terminal'] else 4}})
    return features


def add_buildings(airport, cache_dir, fetch=_overpass):
    """Buildings into the features of a converted airport; how many."""
    last = max(f['properties']['id'] for c in airport['features'].values() for f in c['features'])
    features = buildings_of(airport['catalogue']['idarpt'], airport['origin'], airport['around'], cache_dir, fetch, last + 1)
    if features is None:
        return 0
    airport['features']['verticalpolygonalstructure'] = {'type': 'FeatureCollection', 'features': features}
    return len(features)


def load_airports(wanted=('UAAA', 'EGLL'), root=XP):
    sources = scenery_sources(root)
    return {code: convert(code, *find_airport(code, sources)) for code in wanted}


def amdb(airport, projection, layers=None):
    """The features in metres, or in degrees (EPSG:4326); layers: only these."""
    features = {k: v for k, v in airport['features'].items() if layers is None or k in layers}
    if projection != 'EPSG:4326':
        return features
    import copy
    data = copy.deepcopy(features)
    def walk(coords):
        if isinstance(coords[0], (float,int)):
            return unproject(*coords,airport['origin'])
        return [walk(point) for point in coords]
    for collection in data.values():
        for feature in collection['features']:
            feature['geometry']['coordinates'] = walk(feature['geometry']['coordinates'])
            if 'midpoint' in feature['properties']:
                feature['properties']['midpoint']['coordinates'] = walk(feature['properties']['midpoint']['coordinates'])
    return data
