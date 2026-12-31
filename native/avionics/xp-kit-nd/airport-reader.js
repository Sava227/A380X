// SPDX-License-Identifier: GPL-3.0-or-later
// The airport map of the ND out of X-Plane's scenery, for a Mac without Python (docs/AIRPORT_MAP_READER.md). The display
// helper runs this in JavaScriptCore, outside of the pages (a380x_xpkit_airport.inc): a380xAirport(ICAO code, rows, file, sha).
// It is tools/nd_airport_preview.py (convert, xwb_geometry) line by line, where the comments tell why things are done; Windows
// uses that one. WHAT CHANGES HERE CHANGES THERE: test_airport_reader.py compares both, value by value. That needs the same
// operations in the same order, Python's rounding and Python's idea of a blank, and Maps, because an object would sort numbers.
(() => {
  'use strict';
  const R = 6371000, { PI, abs, acos, asin, atan2, cos, floor, max, min, sin, sqrt } = Math;
  const RAD = PI / 180, DEG = 180 / PI;
  const CURVE_TOLERANCE_M = 0.20, CURVE_MAX_DEPTH = 10, VERTEX_EPSILON_M = 0.001;
  const LINE_LAYERS = [[new Set([1, 7, 51, 57, 60]), 'taxiwayguidanceline', 16],
    [new Set([2, 8, 9, 52, 58, 59]), 'taxiwayintersectionmarking', 17],
    [new Set([4, 5, 6, 54, 55, 56]), 'taxiwayholdingposition', 18]];
  const APRON_WORDS = ['apron', 'ramp', 'gate', 'stand', 'park', 'cargo'];
  const LANE_WIDTH_M = new Map([['a', 7.5], ['b', 10.5], ['c', 15], ['d', 18], ['e', 23], ['f', 25]]);
  const RUNWAY_LENGTH_M = [10, 20000], RUNWAY_WIDTH_M = 3000, BLAST_PAD_M = 400, DATUM_MAX_M = 5000, AROUND_MAX_M = 25000;
  const NUMBER = /^[+-]?(?:[0-9]+\.?[0-9]*|\.[0-9]+)(?:[eE][+-]?[0-9]+)?$/, RECORD = /^[0-9]{1,4}$/;
  const BLANK = /[\t-\r\x1c-\x20\x85\xa0\u1680\u2000-\u200a\u2028\u2029\u202f\u205f\u3000]+/;   // where str.split() cuts
  const NODES = new Set(['111', '112', '113', '114', '115', '116']), CURVES = new Set(['112', '114', '116']);
  const CLOSING = new Set(['113', '114']), ENDING = new Set(['115', '116']);
  const EXIT_LENGTH_M = 120, EXIT_MAX_EDGES = 6, EXIT_RUNWAY_MARGIN_M = 3, EXIT_MIN_SPACING_M = 30;
  const XWB_LINE_CLASS = new Map([...[1, 7, 51, 57, 60].map((c) => [c, 'cl']), ...[2, 8, 9, 52, 58, 59].map((c) => [c, 'dy']),
    [20, 'ws'], [21, 'ws'], [22, 'wd'], ...[4, 5, 6, 54, 55, 56].map((c) => [c, 'hold'])]);
  const XWB_LIGHT_CLASS = new Map([[101, 'cl'], [105, 'cl'], [107, 'cl'], [108, 'cl'], [103, 'hold'], [104, 'hold']]);
  const XWB_STAND_CAT = new Map([['A', [15, 15]], ['B', [24, 22]], ['C', [36, 40]], ['D', [52, 56]], ['E', [65, 72]], ['F', [80, 75]]]);
  const SQUARE_M = 100, SQUARES_MAX = 400, LEAD_IN_M = 60;
  const LIMITATIONS = ['Scenery geometry, not operational AMDB', 'Runway exits come from the scenery ATC taxi network', 'Runway distances are geometric, not declared distances',
    'Magnetic variation is zero in the preview fixture', 'Buildings come from OpenStreetMap when online (add_buildings)',
    'ATC taxi edges are background geometry, not clearances or wingspan approvals; curved ATC edges are drawn straight'];

  // ---- Python's ways ----
  const fields = (line) => line.split(BLANK).filter((f) => f !== '');
  const text = (f, from) => f.slice(from).join(' ');
  const letters = (s) => Array.from(s);   // whole characters, not halves of one
  const modulo = (x, m) => { const r = x % m; return r < 0 ? r + m : r; };
  /** round(v, digits): the decimal nearest to the exact value, a tie goes to the even digit (toFixed takes the larger one) */
  function round(v, digits = 0) {
    const twice = v * 2 ** (digits + 1);
    if (Number.isInteger(twice) && twice % 2 !== 0 && abs(v) < 1e15) {
      const p = 10 ** digits, low = floor(v * p);
      return (low % 2 === 0 ? low : low + 1) / p;
    }
    return Number(v.toFixed(digits));
  }
  const byText = (a, b) => {
    const x = letters(a), y = letters(b);
    for (let k = 0; k < x.length && k < y.length; ++k) if (x[k] !== y[k]) return x[k].codePointAt(0) - y[k].codePointAt(0);
    return x.length - y.length;
  };
  const put = (map, key, value) => { const list = map.get(key); if (list) list.push(value); else map.set(key, [value]); };

  // ---- fields ----
  function number(field) {
    const value = NUMBER.test(field) ? Number(field) : Infinity;
    return Number.isFinite(value) ? value : null;
  }
  function place(f, k) {
    const lat = f.length > k + 1 ? number(f[k]) : null, lon = f.length > k + 1 ? number(f[k + 1]) : null;
    return lat !== null && lon !== null && abs(lat) <= 90 && abs(lon) <= 360 ? [lat, lon] : null;
  }
  function distance(a, b) { const dx = a[0] - b[0], dy = a[1] - b[1]; return sqrt(dx * dx + dy * dy); }
  function project(lat, lon, origin) {
    const p = lat * RAD, l = lon * RAD, p0 = origin[0] * RAD, l0 = origin[1] * RAD, delta = l - l0;
    const c = acos(min(1, max(-1, sin(p0) * sin(p) + cos(p0) * cos(p) * cos(delta)))), k = c > 1e-10 ? c / sin(c) : 1;
    return [R * k * cos(p) * sin(delta), R * k * (cos(p0) * sin(p) - sin(p0) * cos(p) * cos(delta))];
  }
  function unproject(x, y, origin) {
    const lat0 = origin[0] * RAD, lon0 = origin[1] * RAD, rho = sqrt(x * x + y * y);
    if (rho < 1e-8) return [origin[1], origin[0]];
    const c = rho / R, lat = asin(min(1, max(-1, cos(c) * sin(lat0) + y * sin(c) * cos(lat0) / rho)));
    const lon = lon0 + atan2(x * sin(c), rho * cos(lat0) * cos(c) - y * sin(lat0) * sin(c));
    return [lon * DEG, lat * DEG];
  }
  function runway(f) {
    const a = place(f, 9), b = place(f, 18), width = f.length > 1 ? number(f[1]) : null;
    if (!a || !b || !width || !(width > 0 && width <= RUNWAY_WIDTH_M)) return null;
    const length = distance(project(b[0], b[1], a), [0, 0]);
    if (!(length >= RUNWAY_LENGTH_M[0] && length <= RUNWAY_LENGTH_M[1])) return null;
    const more = (k) => (f.length > k ? number(f[k]) : null) || 0;
    return { width, ends: [[8, a], [17, b]].map(([k, at]) => ({ id: f[k], at, displaced: more(k + 3) >= 0 && more(k + 3) < length ? more(k + 3) : 0,
      blast: max(0, min(more(k + 4), BLAST_PAD_M)), marking: Math.trunc(more(k + 5)) })) };
  }

  // ---- areas ----
  function inside(point, ring) {
    const x = point[0], y = point[1];
    let result = false;
    for (let i = 0; i < ring.length; ++i) {
      const [x1, y1] = ring[i], [x2, y2] = ring[i + 1 < ring.length ? i + 1 : 0];
      if (y1 > y !== y2 > y && x < (x2 - x1) * (y - y1) / (y2 - y1) + x1) result = !result;
    }
    return result;
  }
  const insideAny = (p, areas) => areas.some(({ x0, y0, x1, y1, ring }) => x0 <= p[0] && p[0] <= x1 && y0 <= p[1] && p[1] <= y1 && inside(p, ring));
  function boxed(ring) {
    let x0 = Infinity, y0 = Infinity, x1 = -Infinity, y1 = -Infinity;
    for (const [x, y] of ring) { x0 = min(x0, x); y0 = min(y0, y); x1 = max(x1, x); y1 = max(y1, y); }
    return { x0, y0, x1, y1, ring };
  }

  function runwayMarkings(a, b, width, ends) {
    const length = distance(a, b), u = [(b[0] - a[0]) / length, (b[1] - a[1]) / length], n = [-u[1], u[0]], out = [];
    const rect = (s0, s1, d0, d1) => out.push([[s0, d0], [s1, d0], [s1, d1], [s0, d1], [s0, d0]]
      .map(([s, d]) => [a[0] + u[0] * s + n[0] * d, a[1] + u[1] * s + n[1] * d]));
    const best = max(ends[0].marking, ends[1].marking), half = width / 2;
    if (best < 1) return [];
    if (best >= 2) { rect(0, length, half - 1.8, half - 0.9); rect(0, length, -half + 0.9, -half + 1.8); }
    const last = length - ends[1].displaced - 80;
    for (let s = ends[0].displaced + 80; s + 30 <= last; s += 50) rect(s, s + 30, -0.45, 0.45);
    const bars = width >= 60 ? 16 : width >= 45 ? 12 : width >= 30 ? 8 : width >= 23 ? 6 : 4;
    for (const [{ displaced: t, marking }, sign, base] of [[ends[0], 1, 0], [ends[1], -1, length]]) {
      if (marking < 2) continue;
      const across = (s0, s1, d0, d1) => (sign > 0 ? rect(base + sign * s0, base + sign * s1, d0, d1) : rect(base + sign * s1, base + sign * s0, d0, d1));
      const step = (half - 6) / (bars / 2 - 1);
      for (let k = 0; k < bars / 2; ++k) {
        const c = half - 3 - k * step;
        across(t + 6, t + 36, c - 0.9, c + 0.9); across(t + 6, t + 36, -c - 0.9, -c + 0.9);
      }
      const aim = length - t >= 2400 ? 400 : 300;
      if (length - t >= 1200) { across(t + aim, t + aim + 50, 10, 19); across(t + aim, t + aim + 50, -19, -10); }
      if (marking !== 3 && marking !== 5 && marking !== 7) continue;
      for (const [offset, count] of [[150, 3], [450, 2], [600, 2], [750, 1], [900, 1]]) {
        if (t + offset + 22.5 > (length - t) / 2 + t) break;
        for (let k = 0; k < count; ++k) {
          const c = 11 + k * 3.3;
          across(t + offset, t + offset + 22.5, c - 0.9, c + 0.9); across(t + offset, t + offset + 22.5, -c - 0.9, -c + 0.9);
        }
      }
    }
    return out;
  }

  // ---- curves ----
  function distanceToSegmentSquared(point, first, last) {
    const dx = last[0] - first[0], dy = last[1] - first[1], lengthSquared = dx * dx + dy * dy;
    const t = lengthSquared ? max(0, min(1, ((point[0] - first[0]) * dx + (point[1] - first[1]) * dy) / lengthSquared)) : 0;
    const ex = point[0] - first[0] - t * dx, ey = point[1] - first[1] - t * dy;
    return ex * ex + ey * ey;
  }
  const middle = (p, q) => [(p[0] + q[0]) * 0.5, (p[1] + q[1]) * 0.5];
  function curve(first, control1, control2, last, take) {
    const stack = [[first, control1, control2, last, 0]], limit = CURVE_TOLERANCE_M * CURVE_TOLERANCE_M;
    while (stack.length) {
      const [a, b, c, d, depth] = stack.pop();
      if (depth >= CURVE_MAX_DEPTH || max(distanceToSegmentSquared(b, a, d), distanceToSegmentSquared(c, a, d)) <= limit) { take(d); continue; }
      const ab = middle(a, b), bc = middle(b, c), cd = middle(c, d), abc = middle(ab, bc), bcd = middle(bc, cd), half = middle(abc, bcd);
      stack.push([half, bcd, cd, d, depth + 1], [a, ab, abc, half, depth + 1]);
    }
  }
  function flatten(nodes, origin, closed) {
    if (!nodes.length) return [];
    const result = [], projected = nodes.map((n) => project(n[0], n[1], origin));
    const controls = nodes.map((n, i) => (n.length === 4 ? project(n[2], n[3], origin) : projected[i]));
    const append = (point) => { if (!result.length || distance(result[result.length - 1], point) >= VERTEX_EPSILON_M) result.push(point); };
    for (let i = 0; i < (closed ? nodes.length : nodes.length - 1); ++i) {
      const next = (i + 1) % nodes.length, a = projected[i], b = projected[next], bent = nodes[i].length === 4, bentNext = nodes[next].length === 4;
      if (distance(a, b) < VERTEX_EPSILON_M && !(bent && bentNext)) continue;
      append(a);
      if (bent || bentNext) curve(a, controls[i], [2 * b[0] - controls[next][0], 2 * b[1] - controls[next][1]], b, append);
      else append(b);
    }
    const end = result.length - 1;
    if (end >= 0 && !closed) result[end] = projected[projected.length - 1];
    else if (end >= 0 && distance(result[end], result[0]) < VERTEX_EPSILON_M) result[end] = result[0];
    else if (end >= 0) result.push(result[0]);
    return result;
  }

  // ---- what an airport is made of ----
  function shapes(rows, origin) {
    const pavements = [], paint = [];
    let kind = null, name = '', nodes = [], codes = [], rings = [];
    for (const f of [...rows, ['99']]) {
      if (!NODES.has(f[0])) {
        if (kind === '110' && rings.length && rings[0].length >= 4) pavements.push({ name, rings: rings.filter((ring) => ring.length >= 4) });
        kind = f[0] === '110' || f[0] === '120' ? f[0] : null; name = text(f, f[0] === '110' ? 4 : 1);
        nodes = []; codes = []; rings = [];
      } else if (kind) {
        const curved = CURVES.has(f[0]), at = place(f, 1);
        if (at) {
          nodes.push(curved ? at.concat(place(f, 3) || []) : at);
          codes.push(f.slice(curved ? 5 : 3).filter((v) => RECORD.test(v)).map(Number));
        }
        if (CLOSING.has(f[0]) || ENDING.has(f[0])) {
          if (kind === '110' && CLOSING.has(f[0])) rings.push(flatten(nodes, origin, true));
          else if (kind === '120' && nodes.length >= 2) paint.push({ name, nodes, codes, closed: CLOSING.has(f[0]), pieces: new Map() });
          nodes = []; codes = [];
          if (kind === '120' && ENDING.has(f[0])) kind = null;
        }
      }
    }
    return { pavements, paint };
  }
  /** kinds: a text for every node, '' = not drawn */
  function chains({ nodes, closed, pieces }, kinds, origin) {
    const result = [];
    let last = '';
    for (let i = 0; i < (closed ? nodes.length : nodes.length - 1); ++i) {
      if (kinds[i]) {
        if (!pieces.has(i)) pieces.set(i, flatten([nodes[i], nodes[(i + 1) % nodes.length]], origin, false));
        if (kinds[i] !== last) result.push({ kind: kinds[i], points: [] });
        const { points } = result[result.length - 1], piece = pieces.get(i);
        for (let k = points.length ? 1 : 0; k < piece.length; ++k) points.push(piece[k]);
      }
      last = kinds[i];
    }
    return result.filter((chain) => chain.points.length >= 2);
  }
  function standsOf(rows, origin) {
    const stands = [];
    let last = null;
    for (const f of rows) {
      if (f[0] === '1300') {
        const at = place(f, 1), heading = f.length > 3 ? number(f[3]) : null;
        last = null;
        if (at && heading !== null) {
          const [x, y] = project(at[0], at[1], origin);
          last = { name: text(f, 6), heading, x, y, cls: f.length > 5 ? f[5] : '', cat: null };
          stands.push(last);
        }
      } else if (f[0] === '1301' && last && f.length >= 2 && /^\p{L}/u.test(f[1])) last.cat = letters(f[1])[0].toUpperCase();
    }
    return stands;
  }

  function convert(code, lines, source, sha) {
    const rows = lines.map(fields).filter((f) => f.length && RECORD.test(f[0]));
    const about = new Map(rows.filter((f) => f[0] === '1302' && f.length > 2).map((f) => [f[1], text(f, 2)]));
    const runways = rows.filter((f) => f[0] === '100').map(runway).filter(Boolean);
    if (!runways.length) return null;
    const ends = runways.flatMap((r) => r.ends);
    let origin = place([about.get('datum_lat') || '', about.get('datum_lon') || ''], 0);
    if (!origin || ends.every((end) => distance(project(end.at[0], end.at[1], origin), [0, 0]) > DATUM_MAX_M)) origin = ends[0].at;
    for (const end of ends) end.xy = project(end.at[0], end.at[1], origin);
    const catalogue = { idarpt: code, iata: about.get('iata_code') ?? null, name: text(rows[0], 5) || code,
      coordinates: { lat: origin[0], lon: origin[1] }, elev: (number(rows[0][1] ?? '') || 0) * 0.3048, city: about.get('city') ?? null };
    const features = {};
    let identifier = 0;
    const add = (layer, feattype, type, coordinates, properties = {}) => {
      if (!features[layer]) features[layer] = { type: 'FeatureCollection', features: [] };
      features[layer].features.push({ type: 'Feature', properties: { feattype, id: ++identifier, ...properties }, geometry: { type, coordinates } });
    };

    add('aerodromereferencepoint', 26, 'Point', [0, 0], { ident: code, name: catalogue.name, iata: catalogue.iata || '' });
    for (const r of runways) {
      const [one, two] = r.ends, a = one.xy, b = two.xy, width = r.width, length = distance(a, b);
      const nx = -(b[1] - a[1]) / length * width / 2, ny = (b[0] - a[0]) / length * width / 2, pair = r.pair = one.id + '.' + two.id;
      const ring = [[a[0] + nx, a[1] + ny], [b[0] + nx, b[1] + ny], [b[0] - nx, b[1] - ny], [a[0] - nx, a[1] - ny]];
      const heading = modulo(atan2(b[0] - a[0], b[1] - a[1]) * DEG, 360);
      add('runwayelement', 0, 'Polygon', [[...ring, ring[0]]], { idrwy: pair });
      add('taxiwayshoulder', 15, 'Polygon', [[...ring, ring[0]]]);
      for (const marking of runwayMarkings(a, b, width, r.ends)) add('runwaymarking', 3, 'Polygon', [marking], { idrwy: pair });
      add('paintedcenterline', 4, 'LineString', [a, b], { idrwy: pair, midpoint: { type: 'Point', coordinates: [(a[0] + b[0]) / 2, (a[1] + b[1]) / 2] } });
      for (const [end, bearing, direction] of [[one, heading, 1], [two, (heading + 180) % 360, -1]])
        add('runwaythreshold', 2, 'Point', [0, 1].map((i) => end.xy[i] + direction * (b[i] - a[i]) / length * end.displaced),
          { idthr: end.id, lda: round(length - end.displaced), tora: round(length), brngtrue: bearing, brngmag: bearing });
    }
    const { pavements, paint } = shapes(rows, origin);
    for (const line of paint) {
      const kinds = line.codes.map((c) => {
        const layer = LINE_LAYERS.findIndex(([known]) => c.some((v) => known.has(v)));
        return layer < 0 ? '' : layer + ' ' + [...new Set(c.filter((v) => LINE_LAYERS[layer][0].has(v)))].sort((x, y) => x - y).join(' ');
      });
      for (const { kind, points } of chains(line, kinds, origin)) {
        const [layer, ...lineCodes] = kind.split(' ').map(Number);
        add(LINE_LAYERS[layer][1], LINE_LAYERS[layer][2], 'LineString', points,
          { source_kind: 'xplane_painted_centerline', source_line_codes: lineCodes, source_name: line.name });
      }
    }
    const stands = standsOf(rows, origin);
    for (const s of stands) if (s.name) add('parkingstandlocation', 23, 'Point', [s.x, s.y], { idstd: s.name });
    for (const p of pavements) {
      const outer = [boxed(p.rings[0])], name = p.name.toLowerCase();
      p.apron = APRON_WORDS.some((word) => name.includes(word)) || stands.some((s) => insideAny([s.x, s.y], outer));
      add(p.apron ? 'apronelement' : 'taxiwayelement', p.apron ? 21 : 14, 'Polygon', p.rings, { source_name: p.name });
      if (!p.apron) add('taxiwayshoulder', 15, 'Polygon', p.rings);
    }
    const aprons = pavements.filter((p) => p.apron).map((p) => boxed(p.rings[0]));
    const painted = 'taxiwayguidanceline' in features, taxiNodes = new Map();
    for (const f of rows) if (f[0] === '1201' && f.length >= 5) { const at = place(f, 1); if (at) taxiNodes.set(f[4], project(at[0], at[1], origin)); }
    const edges = rows.filter((f) => f[0] === '1202' && f.length >= 5 && taxiNodes.has(f[1]) && taxiNodes.has(f[2])).map((f) => ({ a: f[1], b: f[2],
      p: taxiNodes.get(f[1]), q: taxiNodes.get(f[2]), kind: f[4], name: text(f, 5), w: LANE_WIDTH_M.get((letters(f[4])[8] || '').toLowerCase()) ?? 18 }));
    const taxiways = edges.filter((e) => e.kind.startsWith('taxiway'));
    for (const { p, q, name, w } of taxiways) {
      add(painted ? 'taxiwayelement' : 'taxiwayguidanceline', painted ? 14 : 16, 'LineString', [p, q], { idlin: name, source_kind: 'xplane_atc_taxi_edge' });
      const length = distance(p, q);
      if (length > 0.1 && insideAny([(p[0] + q[0]) / 2, (p[1] + q[1]) / 2], aprons)) {
        const half = w / 2, ux = (q[0] - p[0]) / length * half, uy = (q[1] - p[1]) / length * half;
        const lane = [[p[0] - ux - uy, p[1] - uy + ux], [q[0] + ux - uy, q[1] + uy + ux], [q[0] + ux + uy, q[1] + uy - ux], [p[0] - ux + uy, p[1] - uy - ux]];
        add('taxiwayelement', 14, 'Polygon', [[...lane, lane[0]]], { source_kind: 'xplane_apron_taxi_lane' });
      }
    }
    for (const [name, path, pair] of runwayExits(taxiways, taxiNodes, runways))
      add('runwayexitline', 19, 'LineString', path, { idlin: name, idrwy: pair, source_kind: 'xplane_atc_taxi_network' });
    const around = [Infinity, Infinity, -Infinity, -Infinity];
    for (const layer of ['aerodromereferencepoint', 'runwaythreshold', 'parkingstandlocation', 'runwayelement'])
      for (const { geometry: { coordinates: c } } of features[layer]?.features || [])
        for (const p of layer === 'runwayelement' ? c[0] : [c]) {
          if (distance(p, [0, 0]) > AROUND_MAX_M) continue;
          const [lon, lat] = unproject(p[0], p[1], origin);
          around[0] = min(around[0], lat); around[1] = min(around[1], lon); around[2] = max(around[2], lat); around[3] = max(around[3], lon);
        }
    const [arp] = features.aerodromereferencepoint.features;
    return { catalogue, metric: features, xwb: xwbGeometry(runways, pavements, aprons, paint, taxiNodes, edges, stands, origin),
      wgs84: { aerodromereferencepoint: { type: 'FeatureCollection', features: [{ ...arp, geometry: { type: 'Point', coordinates: [origin[1], origin[0]] } }] } },
      around: [around[0] - 0.005, around[1] - 0.007, around[2] + 0.005, around[3] + 0.007],
      source, source_block_sha256: sha, limitations: LIMITATIONS };
  }

  function onRunway(point, runways) {
    const index = runways.findIndex((r) => {
      const a = r.ends[0].xy, b = r.ends[1].xy, dx = b[0] - a[0], dy = b[1] - a[1], length = distance(b, a);
      const t = ((point[0] - a[0]) * dx + (point[1] - a[1]) * dy) / length;
      const lateral = abs((point[0] - a[0]) * dy - (point[1] - a[1]) * dx) / length;
      return -EXIT_RUNWAY_MARGIN_M <= t && t <= length + EXIT_RUNWAY_MARGIN_M && lateral <= r.width / 2 + EXIT_RUNWAY_MARGIN_M;
    });
    return index < 0 ? null : index;
  }
  function runwayExits(taxiways, taxiNodes, runways) {
    const adjacency = new Map(), exits = [], starts = [];
    for (const { a, b, name } of taxiways) if (a !== b) { put(adjacency, a, [b, name]); put(adjacency, b, [a, name]); }
    const on = new Map([...adjacency.keys()].map((node) => [node, onRunway(taxiNodes.get(node), runways)]));
    for (const start of [...adjacency.keys()].sort(byText)) {
      const runwayIndex = on.get(start);
      if (runwayIndex === null) continue;
      for (const [first, firstName] of adjacency.get(start)) {
        if (on.get(first) !== null) continue;
        const path = [taxiNodes.get(start), taxiNodes.get(first)], names = [firstName];
        let previous = start, node = first, length = distance(path[0], path[1]);
        for (let step = 1; step < EXIT_MAX_EDGES && length < EXIT_LENGTH_M; ++step) {
          const here = path[path.length - 1], before = path[path.length - 2], heading = atan2(here[1] - before[1], here[0] - before[0]);
          let best = null;
          for (const [next, name] of adjacency.get(node)) {
            if (next === previous || on.get(next) !== null) continue;
            const p = taxiNodes.get(next), turn = abs(modulo(atan2(p[1] - here[1], p[0] - here[0]) - heading + PI, 2 * PI) - PI);
            if (turn < 60 * RAD && (!best || turn < best[0])) best = [turn, next, name];
          }
          if (!best) break;
          previous = node; node = best[1];
          path.push(taxiNodes.get(node)); names.push(best[2]);
          length += distance(here, path[path.length - 1]);
        }
        const name = (names.find((n) => n) || '').toUpperCase();
        if (!name || letters(name).length > 8 || starts.some(([n, r, p]) => n === name && r === runwayIndex && distance(p, path[0]) < EXIT_MIN_SPACING_M)) continue;
        starts.push([name, runwayIndex, path[0]]);
        exits.push([name, path, runways[runwayIndex].pair]);
      }
    }
    return exits;
  }

  // ---- Project XWB (MIT) build_geo ----
  class Squares {
    constructor() { this.squares = new Map(); this.everywhere = []; }
    touched(x0, y0, x1, y1) {
      const c0 = floor(min(x0, x1) / SQUARE_M), c1 = floor(max(x0, x1) / SQUARE_M), r0 = floor(min(y0, y1) / SQUARE_M), r1 = floor(max(y0, y1) / SQUARE_M);
      if ((c1 - c0 + 1) * (r1 - r0 + 1) > SQUARES_MAX) return null;
      const keys = [];
      for (let c = 0; c <= c1 - c0; ++c) for (let r = 0; r <= r1 - r0; ++r) keys.push((c0 + c) * 0x4000000 + r0 + r);
      return keys;
    }
    add(thing, x0, y0, x1, y1) {
      const keys = this.touched(x0, y0, x1, y1);
      if (keys) for (const key of keys) put(this.squares, key, thing); else this.everywhere.push(thing);
    }
    near(x0, y0, x1, y1) { return this.everywhere.concat(...this.touched(x0, y0, x1, y1).map((key) => this.squares.get(key) || [])); }
  }
  const flat = (points) => { const out = []; for (const [x, y] of points) out.push(round(x, 1), round(y, 1)); return out; };
  function hull(given) {
    const points = given.slice().sort((a, b) => a[0] - b[0] || a[1] - b[1]).filter((p, i, all) => !i || p[0] !== all[i - 1][0] || p[1] !== all[i - 1][1]);
    if (points.length < 3) return points;
    const cross = (o, a, b) => (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
    const half = (list) => {
      const out = [];
      for (const p of list) { while (out.length >= 2 && cross(out[out.length - 2], out[out.length - 1], p) <= 0) out.pop(); out.push(p); }
      return out.slice(0, -1);
    };
    return [...half(points), ...half(points.slice().reverse())];
  }
  function boxesOverlap(a, b) {
    for (const q of [a, b]) for (const e of [0, 1]) {
      const length = distance(q[e + 1], q[e]);
      if (!(length > 0)) continue;
      const ux = (q[e + 1][0] - q[e][0]) / length, uy = (q[e + 1][1] - q[e][1]) / length;
      const pa = a.map((p) => p[0] * ux + p[1] * uy), pb = b.map((p) => p[0] * ux + p[1] * uy);
      if (max(...pa) - 1.5 <= min(...pb) + 1.5 || max(...pb) - 1.5 <= min(...pa) + 1.5) return false;
    }
    return true;
  }
  function xwbGeometry(runways, pavements, aprons, paint, taxiNodes, edges, stands, origin) {
    const rwys = runways.map(({ width, ends: [one, two] }) => ({ w: width, id1: one.id, id2: two.id, x1: round(one.xy[0], 2), y1: round(one.xy[1], 2),
      x2: round(two.xy[0], 2), y2: round(two.xy[1], 2), disp1: one.displaced, disp2: two.displaced, blast1: one.blast, blast2: two.blast }));
    const xs = rwys.flatMap((r) => [r.x1, r.x2]), ys = rwys.flatMap((r) => [r.y1, r.y2]);
    const classes = { cl: [], dy: [], ws: [], wd: [], hold: [] };
    const hasPaint = paint.some((line) => line.codes.some((c) => c.some((v) => XWB_LINE_CLASS.get(v) === 'cl')));
    for (const line of paint) {
      const kinds = line.codes.map((c) => XWB_LINE_CLASS.get(c.find((v) => v < 100)) || (!hasPaint && XWB_LIGHT_CLASS.get(c.find((v) => v >= 100))) || '');
      for (const { kind, points } of chains(line, kinds, origin)) classes[kind].push(points);
    }
    const roads = edges.filter((e) => e.kind !== 'runway');

    // taxi centrelines: none painted (fewer than 50 points) -> the taxi network
    const noPaint = classes.cl.reduce((count, c) => count + c.length, 0) < 50, net = new Squares();
    for (const c of classes.cl) for (let k = 0; k + 1 < c.length; ++k) net.add([c[k], c[k + 1], !noPaint], c[k][0], c[k][1], c[k + 1][0], c[k + 1][1]);
    for (const { p, q } of roads) net.add([p, q, false], p[0], p[1], q[0], q[1]);
    if (noPaint) for (const { p, q } of roads) classes.cl.push([p, q]);
    // vacate points: named edges with exactly one end on a runway node
    const onRwy = new Set(edges.filter((e) => e.kind === 'runway').flatMap((e) => [e.a, e.b])), vac = [];
    for (const e of roads) {
      if (e.name === '' || e.name === '--' || onRwy.has(e.a) === onRwy.has(e.b)) continue;
      const [p, q] = onRwy.has(e.a) ? [e.p, e.q] : [e.q, e.p], length = distance(p, q);
      if (length >= 1 && !vac.some((v) => v[4] === e.name && distance(v, p) < 30)) vac.push([p[0], p[1], (q[0] - p[0]) / length, (q[1] - p[1]) / length, e.name]);
    }

    // stands (build_geo "Parkpositionen")
    const places = new Squares();
    const st = stands.map((s, i) => {
      const h = s.heading * RAD, fx = sin(h), fy = cos(h), has = (word) => s.cls.includes(word);
      const cat = XWB_STAND_CAT.has(s.cat) ? s.cat : has('heavy') ? 'E' : has('jets') ? 'C' : has('props') || has('turbo') ? 'B' : has('helo') ? 'A' : 'C';
      const [span, len] = XWB_STAND_CAT.get(cat), name = s.name.toUpperCase(), base = /^(.*\p{Nd})[A-Z]$/u.exec(name);
      places.add(i, s.x, s.y, s.x, s.y);
      return { x: s.x, y: s.y, fx, fy, rx: fy, ry: -fx, name: s.name, span, len, base: base ? base[1] : name, lead: false };
    });
    const around = (i, m) => {
      const a = st[i], found = [];
      for (const j of places.near(a.x - m, a.y - m, a.x + m, a.y + m)) {
        const dx = a.x - st[j].x, dy = a.y - st[j].y;
        if (j !== i && dx * dx + dy * dy < m * m) found.push([j, st[j], dx * dx + dy * dy]);
      }
      return found;
    };
    const rayHit = (px, py, dx, dy, tmin, tmax) => {
      let best = null;
      const x0 = px + dx * tmin, y0 = py + dy * tmin, x1 = px + dx * tmax, y1 = py + dy * tmax;
      for (const [a, b] of net.near(min(x0, x1) - 1, min(y0, y1) - 1, max(x0, x1) + 1, max(y0, y1) + 1)) {
        const sx = b[0] - a[0], sy = b[1] - a[1], sl = distance(b, a), den = dx * sy - dy * sx;
        if (!(sl > 0.1 && abs(den) > 0.35 * sl)) continue;
        const qx = a[0] - px, qy = a[1] - py, t = (qx * sy - qy * sx) / den, u = (qx * dy - qy * dx) / den;
        if (tmin <= t && t <= tmax && u >= 0 && u <= 1 && (best === null || t < best)) best = t;
      }
      return best;
    };
    const parent = st.map((_, i) => i);
    const find = (i) => { while (parent[i] !== i) { parent[i] = parent[parent[i]]; i = parent[i]; } return i; };
    st.forEach((a, i) => {
      for (const [j, b, d2] of around(i, LEAD_IN_M)) {
        const limit = 0.45 * max(a.span, b.span) + 3;
        if (d2 < limit * limit || (a.base && a.base === b.base)) parent[find(i)] = find(j);
      }
    });
    const mars = st.map((_, i) => find(i));
    for (const s of st) {   // tail to the taxi lane behind the stand
      s.hit = rayHit(s.x, s.y, -s.fx, -s.fy, 10, s.len + 45);
      s.tail = s.hit !== null ? max(18, min(s.len + 3, s.hit - 7)) : s.len + 3;
      s.hw = s.span / 2 + 2;
    }
    st.forEach((a, i) => {   // no overlap with the neighbours
      for (const [j, b] of around(i, 200)) {
        if (mars[j] === mars[i]) continue;
        for (const k of [0, 0.5, 1]) {
          const qx = b.x - b.fx * b.tail * k - a.x, qy = b.y - b.fy * b.tail * k - a.y, along = -(qx * a.fx + qy * a.fy);
          if (along > -5 && along < a.tail + 5) a.hw = min(a.hw, abs(qx * a.rx + qy * a.ry) / 2 - 0.75);
        }
      }
      a.hw = max(a.hw, 6, 0.45 * (a.span / 2 + 2));
    });
    for (const s of st) {
      const { fx, fy, rx, ry, hw } = s, nx = s.x + fx * 3, ny = s.y + fy * 3, tx = s.x - fx * s.tail, ty = s.y - fy * s.tail;
      s.box = [[nx + rx * hw, ny + ry * hw], [nx - rx * hw, ny - ry * hw], [tx - rx * hw, ty - ry * hw], [tx + rx * hw, ty + ry * hw]];
    }
    st.forEach((a, i) => {
      for (const [j, b] of around(i, 160)) if (j > i && find(i) !== find(j) && boxesOverlap(a.box, b.box)) parent[find(i)] = find(j);
    });
    const groups = new Map(), labels = new Map();
    st.forEach((s, i) => { for (const corner of s.box) put(groups, find(i), corner); put(labels, mars[i], s); });
    const standAreas = [...groups.values()].map(hull).filter((h) => h.length >= 3).map(flat), standLbls = [];
    for (const group of labels.values()) {
      const names = group.map((s) => s.name).filter((n) => n && !n.toLowerCase().includes('ramp start')).sort((a, b) => letters(a).length - letters(b).length || byText(a, b));
      if (!names.length) continue;
      let x = 0, y = 0;
      for (const s of group) { const back = min(s.tail * 0.3, 18); x += s.x - s.fx * back; y += s.y - s.fy * back; }
      standLbls.push([round(x / group.length, 1), round(y / group.length, 1), names.join('_')]);
    }
    st.forEach((s, i) => {   // straight lead-in lines where no painted line reaches the stand
      const { x, y } = s, close = (p) => (p[0] - x) * (p[0] - x) + (p[1] - y) * (p[1] - y) < 225;
      if (net.near(x - 15, y - 15, x + 15, y + 15).some(([p, q, painted]) => painted && (close(p) || close(q)))
        || around(i, LEAD_IN_M).some(([, m]) => m.lead && abs((x - m.x) * m.rx + (y - m.y) * m.ry) < 4 && s.fx * m.fx + s.fy * m.fy > 0.99)) return;
      const length = s.hit !== null ? s.hit : s.tail;
      classes.cl.push([[x, y], [x - s.fx * length, y - s.fy * length]]);
      s.lead = true;
    });

    const onApron = ({ p, q }) => [[(p[0] + q[0]) / 2, (p[1] + q[1]) / 2], p, q].some((at) => insideAny(at, aprons)), line = ({ p, q }) => flat([p, q]);
    return { rwys, polys: pavements.map((p) => [p.apron ? 1 : 0, ...p.rings.map(flat)]),
      cl: classes.cl.map(flat), dy: classes.dy.map(flat), ws: classes.ws.map(flat), wd: classes.wd.map(flat), hold: classes.hold.map(flat),
      edges: edges.map((e) => [...line(e), e.kind === 'runway' ? 1 : 0, e.name, e.w]),
      vac: vac.map(([x, y, ux, uy, name]) => [round(x, 1), round(y, 1), round(ux, 3), round(uy, 3), name]),
      stand_areas: standAreas, stand_lbls: standLbls, apron_tw: roads.filter(onApron).map((e) => [...line(e), e.w]),
      cx: (min(...xs) + max(...xs)) / 2, cy: (min(...ys) + max(...ys)) / 2, extent: max(max(...xs) - min(...xs), max(...ys) - min(...ys), 1500),
      n_nodes: taxiNodes.size };
  }

  /** The map as JSON; '' when the rows have no usable runway. */
  globalThis.a380xAirport = (code, rows, source, sha) => { const map = convert(code, rows.split('\n'), source, sha); return map ? JSON.stringify(map) : ''; };
})();
