"""Read-only X-Plane apt.dat geometry for the ND/OANS browser review.

This is NOT a licensed AMDB or a source of declared operational distances.
Coordinates and pavement outlines are real scenery data; runway lengths are
geometric. No buildings, taxi clearances or BTV stopping predictions are invented.

Record definitions: https://developer.x-plane.com/article/airport-data-apt-dat-12-00-file-format-specification/
"""
import hashlib
import math
import re
from pathlib import Path

XP = Path('/Users/sava/Library/Application Support/Steam/steamapps/common/X-Plane 12')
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
TAXI_CENTRELINE_CODES = frozenset(LINE_LAYERS[0][0])
APRON_WORDS = ('apron', 'ramp', 'gate', 'stand', 'park', 'cargo')   # XWB: a pavement named so is apron
LANE_WIDTH_M = {'a': 7.5, 'b': 10.5, 'c': 15, 'd': 18, 'e': 23, 'f': 25}   # XWB, by ICAO class of the ATC edge


def inside(point, ring):
    x, y, result = point[0], point[1], False
    for (x1, y1), (x2, y2) in zip(ring, ring[1:] + ring[:1]):
        if (y1 > y) != (y2 > y) and x < (x2 - x1) * (y - y1) / (y2 - y1) + x1:
            result = not result
    return result


def runway_markings(a, b, width, ends):
    """White runway paint (AMDB runwaymarking polygons) from the row 100 marking codes, ICAO/EASA layout:
    side stripes, centreline dashes, threshold bars, aiming points and touchdown-zone bars.
    shortcut: no designator numbers or displaced-threshold arrows, the OANS labels name the runway ends."""
    length = math.dist(a, b)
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
    rho = math.hypot(x, y)
    if rho < 1e-8:
        return [origin[1], origin[0]]
    c = rho / R
    lat = math.asin(math.cos(c) * math.sin(lat0) + y * math.sin(c) * math.cos(lat0) / rho)
    lon = lon0 + math.atan2(x * math.sin(c), rho * math.cos(lat0) * math.cos(c) - y * math.sin(lat0) * math.sin(c))
    return [math.degrees(lon), math.degrees(lat)]


def scenery_sources(root=XP):
    sources = []
    ini = root / 'Custom Scenery/scenery_packs.ini'
    if ini.exists():
        for line in ini.read_text().splitlines():
            if line.startswith('SCENERY_PACK '):
                pack = line[len('SCENERY_PACK '):].strip()
                source = (root / ('Global Scenery/Global Airports' if pack == '*GLOBAL_AIRPORTS*' else pack)
                          / 'Earth nav data/apt.dat')
                if source.is_file() and source not in sources:
                    sources.append(source)
    fallback = root / 'Global Scenery/Global Airports/Earth nav data/apt.dat'
    if fallback.is_file() and fallback not in sources:
        sources.append(fallback)
    return sources


def airport_blocks(path, wanted):
    block, identifiers = [], set()
    with path.open(errors='replace') as file:
        for line in file:
            fields = line.split()
            if not fields or fields[0].startswith('#'):
                continue
            if fields[0] in ('1', '16', '17', '99'):
                matched = wanted.intersection(identifiers)
                for code in matched:
                    yield code, block
                block = []
                identifiers = {fields[4]} if len(fields) > 4 else set()
            if fields[0] == '1302' and len(fields) > 2 and fields[1] in ('icao_code', 'local_code'):
                identifiers.add(fields[2])
            block.append(line.rstrip())
    for code in wanted.intersection(identifiers):
        yield code, block


def _distance_to_segment_squared(point, first, last):
    dx, dy = last[0] - first[0], last[1] - first[1]
    length_squared = dx * dx + dy * dy
    t = (max(0, min(1, ((point[0] - first[0]) * dx + (point[1] - first[1]) * dy) / length_squared))
         if length_squared else 0)
    return (point[0] - first[0] - t * dx) ** 2 + (point[1] - first[1] - t * dy) ** 2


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
        if not result or math.dist(result[-1], point) >= VERTEX_EPSILON_M:
            result.append(point)

    limit = len(nodes) if closed else len(nodes) - 1
    for i in range(limit):
        next_i = (i + 1) % len(nodes)
        first, last = nodes[i], nodes[next_i]
        a, b = projected[i], projected[next_i]
        # WED encodes split handles as colocated nodes. A span with only
        # one curved endpoint is a zero-length connector, not a real loop.
        if math.dist(a,b) < VERTEX_EPSILON_M and (len(first) != 4 or len(last) != 4):
            continue
        append(a)
        if len(first) == 4 or len(last) == 4:
            c2 = [2 * b[j] - controls[next_i][j] for j in (0, 1)]
            for point in _curve_endpoints(a, controls[i], c2, b, tolerance_m, max_depth):
                append(point)
        else:
            append(b)
    if result and closed:
        if math.dist(result[-1], result[0]) < VERTEX_EPSILON_M:
            result[-1] = result[0]
        else:
            result.append(result[0])
    elif result:
        # Retain the exact source endpoint, including sub-millimetre duplicates.
        result[-1] = projected[-1]
    return result


def convert(code, lines, source):
    header = lines[0].split(maxsplit=5)
    metadata = {f[1]: ' '.join(f[2:]) for line in lines if (f := line.split()) and f[0] == '1302' and len(f) > 2}
    runways = [f for line in lines if (f := line.split()) and f[0] == '100']
    if not runways:
        raise ValueError(f'{code}: no paved-runway coordinates')
    origin = (float(metadata.get('datum_lat', runways[0][9])), float(metadata.get('datum_lon', runways[0][10])))
    catalogue = {'idarpt': code, 'iata': metadata.get('iata_code'), 'name': header[5] if len(header) > 5 else code,
                 'coordinates': {'lat': origin[0], 'lon': origin[1]}, 'elev': float(header[1]) * .3048,
                 'city': metadata.get('city')}
    features, identifier = {}, 0

    def add(layer, kind, geometry, **properties):
        nonlocal identifier
        identifier += 1
        features.setdefault(layer, {'type': 'FeatureCollection', 'features': []})['features'].append({
            'type': 'Feature', 'properties': {'feattype': kind, 'id': identifier, **properties}, 'geometry': geometry})

    add('aerodromereferencepoint', 26, {'type': 'Point', 'coordinates': [0, 0]},
        ident=code, name=catalogue['name'], iata=catalogue['iata'] or '')
    runway_info, runway_lines = [], []
    for f in runways:
        a, b = project(float(f[9]), float(f[10]), origin), project(float(f[18]), float(f[19]), origin)
        length, width = math.dist(a, b), float(f[1])
        if length < 10:
            continue
        nx, ny = -(b[1]-a[1])/length*width/2, (b[0]-a[0])/length*width/2
        ring = [[a[0]+nx,a[1]+ny], [b[0]+nx,b[1]+ny], [b[0]-nx,b[1]-ny], [a[0]-nx,a[1]-ny]]
        heading = math.degrees(math.atan2(b[0]-a[0], b[1]-a[1])) % 360
        pair = f[8]+'.'+f[17]
        add('runwayelement', 0, {'type':'Polygon','coordinates':[ring+[ring[0]]]}, idrwy=pair)
        add('taxiwayshoulder', 15, {'type':'Polygon','coordinates':[ring+[ring[0]]]})   # drawn as the brown edge
        for marking in runway_markings(a, b, width, ((float(f[11]), int(f[13])), (float(f[20]), int(f[22])))):
            add('runwaymarking', 3, {'type':'Polygon','coordinates':[marking]}, idrwy=pair)
        add('paintedcenterline', 4, {'type':'LineString','coordinates':[a,b]}, idrwy=pair,
            midpoint={'type':'Point','coordinates':[(a[0]+b[0])/2,(a[1]+b[1])/2]})
        for name, point, bearing, displacement in ((f[8], a, heading, float(f[11])), (f[17], b, (heading+180)%360, float(f[20]))):
            direction = 1 if name == f[8] else -1
            threshold = [point[i] + direction*(b[i]-a[i])/length*displacement for i in (0,1)]
            add('runwaythreshold', 2, {'type':'Point','coordinates':threshold}, idthr=name, lda=round(length-displacement),
                tora=round(length), brngtrue=bearing, brngmag=bearing)
        runway_info.append({'name': f[8]+'/'+f[17], 'length_m': round(length), 'width_m': width})
        runway_lines.append((a, b, width, pair))
    kind, nodes, rings, styles, source_name = None, [], [], [], ''
    pavements = []

    def flush():
        if kind == 110 and rings:
            pavements.append((source_name, rings.copy()))

    stands = []
    for line in lines[1:]:
        f = line.split()
        if not f or f[0].startswith('#'):
            continue
        record = int(f[0])
        if record not in range(111,117):
            flush(); kind, nodes, rings, styles, source_name = None, [], [], [], ''
        if record in (110,120):
            kind = record
            source_name = ' '.join(f[4:] if record == 110 else f[1:])
        elif 111 <= record <= 116 and kind:
            curved = record in (112,114,116)
            nodes.append(tuple(float(v) for v in f[1:5 if curved else 3]))
            styles.append({int(v) for v in f[5 if curved else 3:]})
            if record in (113,114,115,116):
                closed = record in (113,114)
                if kind == 110 and closed:
                    points = flatten(nodes, origin, True)
                    if len(points) >= 4:
                        rings.append(points)
                elif kind == 120 and len(nodes) >= 2:
                    # Only the LINE_LAYERS paint codes; a chain keeps one class and one code set.
                    chain, chain_codes, chain_layer = [], frozenset(), None

                    def flush_chain():
                        if len(chain) >= 2:
                            add(chain_layer[1], chain_layer[2], {'type':'LineString','coordinates':chain.copy()},
                                source_kind='xplane_painted_centerline', source_line_codes=sorted(chain_codes), source_name=source_name)

                    for i in range(len(nodes) if closed else len(nodes)-1):
                        layer = next((item for item in LINE_LAYERS if styles[i] & item[0]), None)
                        codes = styles[i] & layer[0] if layer else None
                        if codes:
                            if chain and codes != chain_codes:
                                flush_chain()
                                chain = []
                            chain_layer = layer
                            if chain and codes != chain_codes:
                                flush_chain()
                                chain = []
                            segment = flatten([nodes[i],nodes[(i+1)%len(nodes)]],origin,False)
                            if segment:
                                chain.extend(segment[1:] if chain else segment)
                                chain_codes = codes
                        elif chain:
                            flush_chain()
                            chain = []
                    flush_chain()
                nodes, styles = [], []
                if not closed:
                    kind = None
        elif record == 1300 and len(f) >= 7:
            lat, lon, heading = map(float, f[1:4])
            name = ' '.join(f[6:])
            add('parkingstandlocation', 23, {'type':'Point','coordinates':project(lat,lon,origin)}, idstd=name)
            stands.append({'name':name,'lat':lat,'lon':lon,'heading':heading})
    flush()
    # XWB, as the A350 OANS: apron dark, taxiways light with a brown shoulder. Apron = a pavement whose name says
    # so or that holds a parking stand.
    stand_points = [project(s['lat'], s['lon'], origin) for s in stands]
    aprons = []
    for name, pavement in pavements:
        outer = pavement[0]
        xs, ys = [p[0] for p in outer], [p[1] for p in outer]
        box = (min(xs), min(ys), max(xs), max(ys))
        apron = any(word in name.lower() for word in APRON_WORDS) or any(
            box[0] <= p[0] <= box[2] and box[1] <= p[1] <= box[3] and inside(p, outer) for p in stand_points)
        geometry = {'type':'Polygon','coordinates':pavement}
        if apron:
            add('apronelement', 21, geometry, source_name=name)
            aprons.append((box, outer))
        else:
            add('taxiwayelement', 14, geometry, source_name=name)
            add('taxiwayshoulder', 15, geometry)   # drawn as the brown edge under all pavement
    # Scenery ATC taxi-edge geometry is useful where painted centrelines are
    # absent or use unknown styles. It is background geometry, NOT a clearance
    # or an assertion that a taxiway is suitable for the A380's wingspan.
    # With painted centrelines the edges only carry the taxiway names (a line taxiway element has no fill).
    painted = 'taxiwayguidanceline' in features
    taxi_nodes = {f[4]: project(float(f[1]),float(f[2]),origin)
                  for line in lines if (f := line.split()) and f[0] == '1201' and len(f) >= 5}
    on_apron = lambda p: any(b[0] <= p[0] <= b[2] and b[1] <= p[1] <= b[3] and inside(p, ring) for b, ring in aprons)
    for line in lines:
        f = line.split()
        if len(f) >= 5 and f[0] == '1202' and f[4].startswith('taxiway') and f[1] in taxi_nodes and f[2] in taxi_nodes:
            p, q = taxi_nodes[f[1]], taxi_nodes[f[2]]
            add(*(('taxiwayelement',14) if painted else ('taxiwayguidanceline',16)),{'type':'LineString','coordinates':[p,q]},
                idlin=' '.join(f[5:]), source_kind='xplane_atc_taxi_edge')
            middle, length = [(p[0]+q[0])/2, (p[1]+q[1])/2], math.dist(p, q)
            if aprons and length > .1 and on_apron(middle):
                # XWB: taxi lanes over the dark apron in the light taxiway grey, extended by half a width at each end
                half = LANE_WIDTH_M.get(f[4][8:9].lower(), 18)/2
                ux, uy = (q[0]-p[0])/length*half, (q[1]-p[1])/length*half
                lane = [[p[0]-ux-uy, p[1]-uy+ux], [q[0]+ux-uy, q[1]+uy+ux], [q[0]+ux+uy, q[1]+uy-ux], [p[0]-ux+uy, p[1]-uy-ux]]
                add('taxiwayelement', 14, {'type':'Polygon','coordinates':[lane+[lane[0]]]}, source_kind='xplane_apron_taxi_lane')
    for name, coordinates, pair in runway_exits(lines, taxi_nodes, runway_lines):
        add('runwayexitline', 19, {'type':'LineString','coordinates':coordinates}, idlin=name, idrwy=pair,
            source_kind='xplane_atc_taxi_network')
    return {'catalogue': catalogue, 'origin': origin, 'features': features, 'runways': runway_info, 'xwb': xwb_geometry(lines, origin),
            'stands': stands, 'source': str(source), 'source_block_sha256': hashlib.sha256('\n'.join(lines).encode()).hexdigest(),
            'limitations': ['Scenery geometry, not operational AMDB', 'Runway exits come from the scenery ATC taxi network', 'Runway distances are geometric, not declared distances',
                            'Magnetic variation is zero in the preview fixture', 'Buildings come from OpenStreetMap when online (add_buildings)',
                            'ATC taxi edges are background geometry, not clearances or wingspan approvals; curved ATC edges are drawn straight']}


EXIT_LENGTH_M = 120.0      # an exit line follows the taxi network this far from the runway
EXIT_MAX_EDGES = 6
EXIT_RUNWAY_MARGIN_M = 3.0 # a taxi node within half the runway width plus this is on the runway
EXIT_MIN_SPACING_M = 30.0


def _on_runway(point, runway_lines):
    """Index of the runway the projected point lies on, else None."""
    for index, (a, b, width, _) in enumerate(runway_lines):
        dx, dy = b[0]-a[0], b[1]-a[1]
        length = math.hypot(dx, dy)
        t = ((point[0]-a[0])*dx + (point[1]-a[1])*dy) / length
        lateral = abs((point[0]-a[0])*dy - (point[1]-a[1])*dx) / length
        if -EXIT_RUNWAY_MARGIN_M <= t <= length + EXIT_RUNWAY_MARGIN_M and lateral <= width/2 + EXIT_RUNWAY_MARGIN_M:
            return index
    return None


def runway_exits(lines, taxi_nodes, runway_lines):
    """Runway exit lines (AMDB feature 19) for FlyByWire's OANS brake-to-vacate exit selection, from the scenery's ATC
    taxi network: every taxiway edge leaving a runway node for a node off the runways, followed outward along the
    straightest taxiway continuation for EXIT_LENGTH_M. Named after the first named edge; unnamed exits are left out
    (the OANS selects an exit by its label). Scenery geometry, not a declared exit or a wingspan approval."""
    adjacency = {}
    for line in lines:
        f = line.split()
        if len(f) >= 5 and f[0] == '1202' and f[4].startswith('taxiway') and f[1] in taxi_nodes and f[2] in taxi_nodes and f[1] != f[2]:
            name = ' '.join(f[5:])
            adjacency.setdefault(f[1], []).append((f[2], name))
            adjacency.setdefault(f[2], []).append((f[1], name))
    on_runway = {node: _on_runway(point, runway_lines) for node, point in taxi_nodes.items()}
    exits, starts = [], []
    for start in sorted(adjacency):
        runway = on_runway[start]
        if runway is None:
            continue
        for first, first_name in adjacency[start]:
            if on_runway[first] is not None:
                continue
            path, names, previous, node = [taxi_nodes[start], taxi_nodes[first]], [first_name], start, first
            length = math.dist(path[0], path[1])
            for _ in range(EXIT_MAX_EDGES - 1):
                if length >= EXIT_LENGTH_M:
                    break
                heading = math.atan2(path[-1][1]-path[-2][1], path[-1][0]-path[-2][0])
                best = None
                for nxt, name in adjacency.get(node, []):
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
                length += math.dist(path[-2], path[-1])
            name = next((n for n in names if n.strip()), '').strip().upper()
            if not name or len(name) > 8:
                continue
            if any(n == name and r == runway and math.dist(p, path[0]) < EXIT_MIN_SPACING_M for n, r, p in starts):
                continue
            starts.append((name, runway, path[0]))
            exits.append((name, [list(p) for p in path], runway_lines[runway][3]))
    return exits



# ---- Project XWB (MIT) build_geo, for the ND OANS map layer (native/avionics/xp-kit-nd/oans-xwb-layer.js) ----------
XWB_LINE_CLASS = {**dict.fromkeys((1, 7, 51, 57, 60), 'cl'), **dict.fromkeys((2, 8, 9, 52, 58, 59), 'dy'),
                  20: 'ws', 21: 'ws', 22: 'wd', **dict.fromkeys((4, 5, 6, 54, 55, 56), 'hold')}
XWB_LIGHT_CLASS = {101: 'cl', 105: 'cl', 107: 'cl', 108: 'cl', 103: 'hold', 104: 'hold'}
XWB_STAND_CAT = {'A': (15, 15), 'B': (24, 22), 'C': (36, 40), 'D': (52, 56), 'E': (65, 72), 'F': (80, 75)}


def _flat(points):
    return [round(v, 1) for p in points for v in p[:2]]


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
            ux, uy = q[e+1][0]-q[e][0], q[e+1][1]-q[e][1]
            length = math.hypot(ux, uy)
            if length > 0:
                ux, uy = ux/length, uy/length
                pa = [p[0]*ux + p[1]*uy for p in a]
                pb = [p[0]*ux + p[1]*uy for p in b]
                if max(pa) - 1.5 <= min(pb) + 1.5 or max(pb) - 1.5 <= min(pa) + 1.5:
                    return False
    return True


def xwb_geometry(lines, origin):
    """The map geometry Project XWB's build_geo makes from an apt.dat block, in metres east / north of origin:
    runways (ends, displaced thresholds, blast pads), pavement rings (apron or taxiway), painted lines by class
    (cl taxi centreline, dy dashed yellow, ws / wd white solid / dashed, hold), the ATC taxi network (edges, vacate
    points), stand areas (merged boxes by ICAO category), stand labels (MARS groups) and straight stand lead-in lines."""
    W = lambda lat, lon: project(lat, lon, origin)
    rwys, pavements, stands, taxi_nodes, edges = [], [], [], {}, []
    classes = {'cl': [], 'dy': [], 'ws': [], 'wd': [], 'hold': []}
    records = [f for line in lines[1:] if (f := line.split()) and f[0].isdigit()]
    def codes(f):
        return [int(v) for v in f[5 if f[0] in ('112', '114', '116') else 3:] if v.isdigit()]
    has_paint = False
    kind = None
    for f in records:
        record = int(f[0])
        if record in (110, 120, 130):
            kind = record
        elif not 111 <= record <= 116:
            kind = None
        elif kind == 120 and any(XWB_LINE_CLASS.get(c) == 'cl' for c in codes(f) if c < 100):
            has_paint = True
            break
    kind, nodes, styles, rings, name = None, [], [], [], ''

    def finish():
        if kind == 110 and rings:
            pavements.append((name, rings.copy()))
    for f in records:
        record = int(f[0])
        if record not in range(111, 117):
            finish()
            kind, nodes, styles, rings = None, [], [], []
        if record == 100 and len(f) >= 22:
            rwys.append({'w': float(f[1]), 'id1': f[8], 'id2': f[17],
                         **dict(zip(('x1', 'y1'), (round(v, 2) for v in W(float(f[9]), float(f[10]))))),
                         **dict(zip(('x2', 'y2'), (round(v, 2) for v in W(float(f[18]), float(f[19]))))),
                         'disp1': float(f[11]), 'disp2': float(f[20]),
                         'blast1': min(float(f[12]), 400), 'blast2': min(float(f[21]), 400)})
        elif record in (110, 120):
            kind, name = record, ' '.join(f[4:] if record == 110 else f[1:])
        elif 111 <= record <= 116 and kind:
            curved = record in (112, 114, 116)
            nodes.append(tuple(float(v) for v in f[1:5 if curved else 3]))
            c = codes(f)
            styles.append((next((v for v in c if v < 100), None), next((v for v in c if v >= 100), None)))
            if record >= 113:
                closed = record in (113, 114)
                if kind == 110 and closed:
                    ring = flatten(nodes, origin, True)
                    if len(ring) >= 4:
                        rings.append(ring)
                elif kind == 120 and len(nodes) >= 2:
                    current, chain = None, []
                    for i in range(len(nodes) if closed else len(nodes)-1):
                        lt, light = styles[i]
                        cls = XWB_LINE_CLASS.get(lt) if has_paint else XWB_LINE_CLASS.get(lt) or XWB_LIGHT_CLASS.get(light)
                        if cls != current:
                            if current and len(chain) >= 2:
                                classes[current].append(chain)
                            current, chain = cls, []
                        if cls:
                            segment = flatten([nodes[i], nodes[(i+1) % len(nodes)]], origin, False)
                            chain.extend(segment[1:] if chain else segment)
                    if current and len(chain) >= 2:
                        classes[current].append(chain)
                nodes, styles = [], []
                if not closed:
                    kind = None
        elif record == 1201 and len(f) >= 5:
            taxi_nodes[f[4]] = W(float(f[1]), float(f[2]))
        elif record == 1202 and len(f) >= 5 and f[1] in taxi_nodes and f[2] in taxi_nodes:
            a, b = taxi_nodes[f[1]], taxi_nodes[f[2]]
            edges.append({'a': f[1], 'b': f[2], 'x1': a[0], 'y1': a[1], 'x2': b[0], 'y2': b[1], 'rwy': f[4] == 'runway',
                          'name': ' '.join(f[5:]).strip(), 'w': LANE_WIDTH_M.get(f[4][8:9].lower(), 18), 'len': math.dist(a, b)})
        elif record == 1300 and len(f) >= 4:
            stands.append({'lat': float(f[1]), 'lon': float(f[2]), 'hdg': float(f[3]), 'cls': f[5] if len(f) > 5 else '',
                           'name': ' '.join(f[6:]), 'cat': None})
        elif record == 1301 and len(f) >= 2 and stands and f[1][:1].isalpha():
            stands[-1]['cat'] = f[1][0].upper()
    finish()
    if not rwys:
        raise ValueError('no paved runways')
    xs = [r[k] for r in rwys for k in ('x1', 'x2')]
    ys = [r[k] for r in rwys for k in ('y1', 'y2')]
    named = lambda e: not e['rwy'] and e['name'] not in ('', '--')

    # taxi centrelines: none painted (fewer than 50 points) -> the taxi network
    if sum(len(c) for c in classes['cl']) < 50:
        classes['cl'] += [[[e['x1'], e['y1']], [e['x2'], e['y2']]] for e in edges if not e['rwy']]
        no_paint = True
    else:
        no_paint = False
    # vacate points: named edges with exactly one end on a runway node
    on_rwy = {n for e in edges if e['rwy'] for n in (e['a'], e['b'])}
    vac = []
    for e in edges:
        if named(e) and (e['a'] in on_rwy) != (e['b'] in on_rwy):
            p, q = (taxi_nodes[e['a']], taxi_nodes[e['b']]) if e['a'] in on_rwy else (taxi_nodes[e['b']], taxi_nodes[e['a']])
            length = math.dist(p, q)
            if length >= 1 and not any(v[4] == e['name'] and math.dist(v[:2], p) < 30 for v in vac):
                vac.append([p[0], p[1], (q[0]-p[0])/length, (q[1]-p[1])/length, e['name']])

    # stands (build_geo "Parkpositionen")
    st = []
    for s in stands:
        x, y = W(s['lat'], s['lon'])
        h = math.radians(s['hdg'])
        fx, fy = math.sin(h), math.cos(h)
        cat = s['cat'] if s['cat'] in XWB_STAND_CAT else (
            'E' if 'heavy' in s['cls'] else 'C' if 'jets' in s['cls'] else 'B' if 'props' in s['cls'] or 'turbo' in s['cls']
            else 'A' if 'helo' in s['cls'] else 'C')
        span, length = XWB_STAND_CAT[cat]
        name = s['name'].upper()
        base = re.match(r'^(.*\d)[A-Z]$', name)
        st.append({'x': x, 'y': y, 'fx': fx, 'fy': fy, 'rx': fy, 'ry': -fx, 'name': s['name'], 'span': span, 'len': length,
                   'base': base.group(1) if base else name})
    segments = [(c[k], c[k+1]) for c in classes['cl'] for k in range(len(c)-1)] + \
               [((e['x1'], e['y1']), (e['x2'], e['y2'])) for e in edges if not e['rwy']]

    def ray_hit(px, py, dx, dy, tmin, tmax):
        best = None
        for a, b in segments:
            sx, sy = b[0]-a[0], b[1]-a[1]
            den, sl = dx*sy - dy*sx, math.hypot(sx, sy)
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
        for j in range(i+1, len(st)):
            b = st[j]
            limit, d2 = .45*max(a['span'], b['span']) + 3, (a['x']-b['x'])**2 + (a['y']-b['y'])**2
            if d2 < limit*limit or (a['base'] and a['base'] == b['base'] and d2 < 3600):
                parent[find(i)] = find(j)
    mars = [find(i) for i in range(len(st))]
    for s in st:   # tail to the taxi lane behind the stand
        s['hit'] = ray_hit(s['x'], s['y'], -s['fx'], -s['fy'], 10, s['len'] + 45)
        s['tail'] = max(18, min(s['len'] + 3, s['hit'] - 7)) if s['hit'] is not None else s['len'] + 3
        s['hw'] = s['span']/2 + 2
    for i, a in enumerate(st):   # no overlap with the neighbours
        for j, b in enumerate(st):
            if j != i and mars[j] != mars[i] and (a['x']-b['x'])**2 + (a['y']-b['y'])**2 < 40000:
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
        for j in range(i+1, len(st)):
            b = st[j]
            if find(i) != find(j) and (a['x']-b['x'])**2 + (a['y']-b['y'])**2 < 25600 and _boxes_overlap(a['box'], b['box']):
                parent[find(i)] = find(j)
    groups = {}
    for i, s in enumerate(st):
        groups.setdefault(find(i), []).extend(s['box'])
    stand_areas = [_flat(h) for h in (_hull(g) for g in groups.values()) if len(h) >= 3]
    labels = {}
    for i, s in enumerate(st):
        labels.setdefault(mars[i], []).append(s)
    stand_lbls = []
    for group in labels.values():
        names = sorted((s['name'] for s in group if s['name'] and 'ramp start' not in s['name'].lower()), key=lambda n: (len(n), n))
        if names:
            back = [min(s['tail']*.3, 18) for s in group]
            stand_lbls.append([round(sum(s['x'] - s['fx']*b for s, b in zip(group, back))/len(group), 1),
                               round(sum(s['y'] - s['fy']*b for s, b in zip(group, back))/len(group), 1), '_'.join(names)])
    made = []   # straight lead-in lines where no painted line reaches the stand
    painted = [] if no_paint else list(classes['cl'])
    for s in st:
        if any((p[0]-s['x'])**2 + (p[1]-s['y'])**2 < 225 for c in painted for p in c) or any(
                abs((s['x']-m['x'])*m['rx'] + (s['y']-m['y'])*m['ry']) < 4 and s['fx']*m['fx'] + s['fy']*m['fy'] > .99 for m in made):
            continue
        length = s['hit'] if s['hit'] is not None and s['hit'] <= s['len'] + 45 else s['tail']
        classes['cl'].append([[s['x'], s['y']], [s['x'] - s['fx']*length, s['y'] - s['fy']*length]])
        made.append(s)

    polys = []
    stand_points = [(s['x'], s['y']) for s in st]
    for name, rings in pavements:
        outer = rings[0]
        apron = any(w in name.lower() for w in APRON_WORDS) or any(inside(p, outer) for p in stand_points)
        polys.append([int(apron)] + [_flat(r) for r in rings])
    aprons = [p[1] for p in polys if p[0]]
    def on_apron(x, y):
        return any(inside((x, y), [ring[k:k+2] for k in range(0, len(ring), 2)]) for ring in aprons)
    apron_tw = [[round(e['x1'], 1), round(e['y1'], 1), round(e['x2'], 1), round(e['y2'], 1), e['w']] for e in edges
                if aprons and not e['rwy'] and (on_apron((e['x1']+e['x2'])/2, (e['y1']+e['y2'])/2) or on_apron(e['x1'], e['y1']) or on_apron(e['x2'], e['y2']))]
    return {'rwys': rwys, 'polys': polys, **{k: [_flat(c) for c in v] for k, v in classes.items()},
            'edges': [[round(e['x1'], 1), round(e['y1'], 1), round(e['x2'], 1), round(e['y2'], 1), int(e['rwy']), e['name'], e['w']] for e in edges],
            'vac': [[round(x, 1), round(y, 1), round(ux, 3), round(uy, 3), n] for x, y, ux, uy, n in vac],
            'stand_areas': stand_areas, 'stand_lbls': stand_lbls, 'apron_tw': apron_tw,
            'cx': (min(xs) + max(xs))/2, 'cy': (min(ys) + max(ys))/2, 'extent': max(max(xs) - min(xs), max(ys) - min(ys), 1500),
            'n_nodes': len(taxi_nodes)}

# OpenStreetMap buildings (ODbL, (c) OpenStreetMap contributors), queried as Project XWB 2.18.0 (MIT) does.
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


def add_buildings(airport, cache_dir, fetch=_overpass):
    """Add OSM buildings (verticalpolygonalstructure: terminals plysttyp 1, others 4) to a converted airport, from
    cache_dir/<ICAO>.json or fetched once and cached there. Offline: no buildings, nothing cached, asked again next time."""
    import json
    code, origin = airport['catalogue']['idarpt'], airport['origin']
    cache = Path(cache_dir) / (code + '.json')
    try:
        buildings = json.loads(cache.read_text())['buildings']
    except (OSError, ValueError, KeyError):
        points = [p for collection in airport['features'].values() for f in collection['features']
                  if f['geometry']['type'] == 'Point' for p in [f['geometry']['coordinates']]] + \
                 [p for f in airport['features'].get('runwayelement', {'features': []})['features'] for p in f['geometry']['coordinates'][0]]
        lons_lats = [unproject(x, y, origin) for x, y in points]
        box = (min(p[1] for p in lons_lats) - .005, min(p[0] for p in lons_lats) - .007,
               max(p[1] for p in lons_lats) + .005, max(p[0] for p in lons_lats) + .007)
        buildings = osm_buildings(code, box, fetch)
        if buildings is None:
            return 0
        cache.parent.mkdir(parents=True, exist_ok=True)
        temporary = cache.with_suffix('.tmp')
        temporary.write_text(json.dumps({'source': 'OpenStreetMap (ODbL)', 'buildings': buildings}))
        temporary.replace(cache)
    identifier = max(f['properties']['id'] for c in airport['features'].values() for f in c['features'])
    collection = airport['features'].setdefault('verticalpolygonalstructure', {'type': 'FeatureCollection', 'features': []})
    for building in buildings:
        ring = [project(lat, lon, origin) for lat, lon in building['ring']]
        area = abs(sum(x1 * y2 - x2 * y1 for (x1, y1), (x2, y2) in zip(ring, ring[1:]))) / 2
        if area < 150:   # XWB: sheds and kiosks are noise on the map
            continue
        identifier += 1
        collection['features'].append({'type': 'Feature', 'geometry': {'type': 'Polygon', 'coordinates': [ring]},
                                       'properties': {'feattype': 27, 'id': identifier, 'plysttyp': 1 if building['terminal'] else 4}})
    return len(collection['features'])


def load_airports(wanted=('UAAA', 'EGLL'), root=XP):
    airports, pending = {}, set(wanted)
    for source in scenery_sources(root):
        for code, lines in airport_blocks(source, pending):
            airports[code] = convert(code, lines, source)
            pending.discard(code)
            if not pending:
                return airports
        if not pending:
            break
    if pending:
        raise FileNotFoundError('Airport geometry missing: ' + ', '.join(sorted(pending)))
    return airports


def amdb(airport, projection):
    if projection != 'EPSG:4326':
        return airport['features']
    import copy
    data = copy.deepcopy(airport['features'])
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
