// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-OANS-XWB v1 - the OANS of Project XWB (MIT, FlyWithLua Project_XWB.lua: MAPX.view_nd / surface_steps /
// runways / qfu_labels / labels / draw_marks and the NDUI overlay + MAP DATA / LANDING / ARPT SEL / STATUS panel),
// drawn over the FlyByWire ND page while the EFIS range is ZOOM. Loaded after native-bridge.js and btv-layer.js.
//  - Units are XWB's ND units (300 x 380), 2.56 px each, centred vertically in the 768 x 1024 page.
//  - Map geometry: the "xwb" block of the airport's reader (airport-reader.js on the Mac, tools/nd_airport_preview.py
//    xwb_geometry on Windows, a port of build_geo), buildings from its OpenStreetMap features; on the Mac they come later,
//    when Python has them. World paths are built once per airport (Path2D) and drawn through the view transform each frame.
//  - BTV: state.nav.btv (a380x_xpkit_nd_data.inc: core mode, runway end, exits as runway s/d paths, ROW lines);
//    runway / exit / stop distance / LDG PERF CODE go back as the a380x-nd-btv message (runway "EGLL27R/<code>").
//  - Pointer: the bridge's DOM mouse events on this canvas (press, drag = PLAN pan, tap, double tap = context menu).
//  - The two lines at the lower edge (TCAS, the FM's message) come from messages-layer.js, which also draws RWY AHEAD.
//  shortcut: no keyboard (the KCCU keys reach the MFD only) - ARPT SEL and BTV STOP DISTANCE pick from lists; no
//    chrono or taxi route; add them with their data. No traffic: none in ZOOM (FlyByWire's CanvasMap.tsx).
(() => {
  const base = window.__a380xTrial, nd = window.__a380Nd;
  if (!base || !nd) return;
  const side = new URLSearchParams(location.search).get('index') === '2' ? 1 : 0;
  const VW = 300, VH = 380, PX = 768 / VW, OY = (1024 - VH * PX) / 2, D2R = Math.PI / 180, NM = 1852;
  const MC = { bg: '#000', apron: '#393943', pave: '#9c9eb5', runway: '#9c9eb5', rwy_far: '#ebebeb', shoulder: '#833b21',
    stand_area: '#64667b', stand_line: '#393943', terminal: '#00bece', building: '#008eff', taxiline: '#dfd26c',
    hold: '#e62828', label: '#f2d400', white: '#ffffff', green: '#00ff00', sel: '#33e6ff', ffw: '#fff0db', mag: '#ff40ff',
    acft: '#fa75e4', ring: '#e6e6e6', amber: '#ffa600', short: '#ff5050', rec: '#4dff4d', grey: '#9a9a9a', red: '#ff2828',
    stand_txt: '#a0e6ff', stand_bg: '#10243a', stand_frame: '#406a8a', blast: '#4a4a4a', chevron: '#f2d400',
    key_bg: '#1a1a1a', key_frame: '#ffffff', dis: '#6e6e6e', menu_bg: '#333333', menu_hi: '#575757', tab_bg: '#3c3c3c',
    cross: '#ffe600', lubber: '#ffe600', road: '#bebebe' };
  const TXT = { cap: 6.57, small: 5.97, big: 7.76 }, FONT_H = 10.2, CAP_EM = 0.7;
  const RANGES = [0.2, 0.5, 1, 2, 5];
  const EG = { arc: [150, 303.55, 193], rose: [150, 190, 98], plan: [150, 190, 98] };
  const EGP = { arc: [150, 237.4, 193], rose: [150, 127, 98], plan: [150, 127, 98] };
  const HDR = [7.76, 20.3, 31.4, 42.5, 53.6], UI_COL = 2.7, PANEL_Y = 294.1;
  const N = { top: 24.5, side: 7.5, B: 360.25, l_y: 308.4, l_x: 48.7, t_x1: 69.8, t_x2: 229.6, t_y: 349.5, r_y: 287.2,
    r_x: 251.8, lbl_h: 9.3, msg_h: 12.9 };
  const LOCK_MSG = 'NOT AVAIL DURING BTV BRAKING';
  const COND = { 6: 'DRY', 5: 'GOOD', 4: 'GOOD/MED', 3: 'MEDIUM', 2: 'MED/POOR', 1: 'POOR' };
  const post = (data) => { try { window.webkit?.messageHandlers?.a380?.postMessage(data); } catch (e) { /* preview */ } };
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
  const fin = (v) => typeof v === 'number' && Number.isFinite(v);

  // ---- view state (XWB new_view + NDUI) ----
  const V = { panel: false, tab: 'ARPT', amode: 'ICAO', kind: 'RWY', dd: null, free: null, planAcft: false, planKey: '',
    showApt: null, manual: null, asel: null, msel: null, ctx: null, marks: {}, rdisp: null, rdT: 0, panelAuto: false,
    msg: '', msgT: 0, lastTap: null, press: null, mx: null, my: null, hover: false, crew: [] };
  const sel = { runway: '', exit: '', manual: 0, cond: 0 };
  // revision: inputs / loads / messages (redraw); shot: drawn frames (snapshot)
  let canvas = null, ctx = null, dpr = 1, revision = 0, shot = 0, captured = 0, drawn = '', hits = [], C = null;
  let apt = null, aptIcao = '', loading = '', failed = {}, waits = '', offered = null, clearSeen = null, panelSeen = null, bus = null;
  const catalogue = {};   // icao -> {name, iata, city, lat, lon} once loaded
  // Why there is no map: the first word of what the reader says (docs/AIRPORT_MAP_READER.md)
  const WHY = { missing: 'NOT IN THE SCENERY', runway: 'NO RUNWAY IN THE SCENERY', broken: 'SCENERY CANNOT BE READ', large: 'TOO LARGE TO READ',
    slow: 'READING TOOK TOO LONG' };
  const why = (icao) => WHY[failed[icao].message.split(':')[0]] || 'MAP READER FAILED';
  const message = (t) => { V.msg = t; V.msgT = performance.now(); revision++; };
  const sendBtv = () => post({ type: 'a380x-nd-btv', side, runway: (sel.runway + (sel.cond ? '/' + sel.cond : '')).slice(0, 15),
    exit: sel.exit, lat: 0, lon: 0, manual: sel.manual });

  // ---- projection (tools/nd_airport_preview.py project: azimuthal equidistant about the airport origin) ----
  function project(lat, lon, o) {
    const p = lat * D2R, l = lon * D2R, p0 = o.lat * D2R, d = l - o.lon * D2R;
    const dot = clamp(Math.sin(p0) * Math.sin(p) + Math.cos(p0) * Math.cos(p) * Math.cos(d), -1, 1), c = Math.acos(dot);
    const k = c > 1e-10 ? c / Math.sin(c) : 1;
    return [6371000 * k * Math.cos(p) * Math.sin(d), 6371000 * k * (Math.cos(p0) * Math.sin(p) - Math.sin(p0) * Math.cos(p) * Math.cos(d))];
  }

  // ---- airport (worker output) -> drawing data ----
  function path(list, closed) {
    const p = new Path2D();
    for (const c of list) {
      if (c.length < 4) continue;
      p.moveTo(c[0], c[1]);
      for (let k = 2; k < c.length; k += 2) p.lineTo(c[k], c[k + 1]);
      if (closed) p.closePath();
    }
    return p;
  }
  function prepare(icao, data) {
    const x = data.xwb, cat = data.catalogue || {};
    if (!x || !Array.isArray(x.rwys)) throw new Error('no XWB geometry');
    const G = { icao, origin: cat.coordinates, name: cat.name || icao, iata: cat.iata || '', city: cat.city || '',
      src: data.source || '', cx: x.cx, cy: x.cy, extent: x.extent, nNodes: x.n_nodes || 0 };
    G.rwys = x.rwys.map((r) => {
      const L = Math.hypot(r.x2 - r.x1, r.y2 - r.y1);
      return { ...r, L, ux: (r.x2 - r.x1) / L, uy: (r.y2 - r.y1) / L };
    }).filter((r) => r.L > 1);
    G.ends = [];
    for (const r of G.rwys) for (const e of [1, 2]) {
      const ox = e === 1 ? r.x1 : r.x2, oy = e === 1 ? r.y1 : r.y2, ux = e === 1 ? r.ux : -r.ux, uy = e === 1 ? r.uy : -r.uy;
      G.ends.push({ id: e === 1 ? r.id1 : r.id2, ox, oy, ux, uy, len: r.L, disp: e === 1 ? r.disp1 : r.disp2, width: r.w,
        hdg: (Math.atan2(ux, uy) / D2R + 360) % 360, r });
    }
    G.polys = x.polys.map(([apron, ...rings]) => ({ apron, path: path(rings, true) }));
    G.pave = path(x.polys.filter((p) => !p[0]).flatMap((p) => p.slice(1)), true);
    G.standAreas = path(x.stand_areas, true);
    G.nStandAreas = x.stand_areas.length;
    G.standLbls = x.stand_lbls.map(([sx, sy, text]) => ({ x: sx, y: sy, text })).filter((l) => shown(l.text));
    for (const k of ['cl', 'dy', 'ws', 'wd', 'hold']) G[k] = path(x[k], false);
    G.nCl = x.cl.length;
    G.edges = x.edges.map(([x1, y1, x2, y2, rwy, name, w]) => ({ x1, y1, x2, y2, rwy: !!rwy, name, w, len: Math.hypot(x2 - x1, y2 - y1) }));
    G.twNet = path(G.edges.filter((e) => !e.rwy).map((e) => [e.x1, e.y1, e.x2, e.y2]), false);
    G.lbl = G.edges.filter((e) => !e.rwy && e.name !== '--' && shown(e.name)).sort((a, b) => b.len - a.len);
    G.vac = x.vac.map(([vx, vy, ux, uy, name]) => ({ x: vx, y: vy, ux, uy, name }));
    G.apronTw = new Map();
    for (const [x1, y1, x2, y2, w] of x.apron_tw) {
      if (!G.apronTw.has(w)) G.apronTw.set(w, new Path2D());
      G.apronTw.get(w).moveTo(x1, y1); G.apronTw.get(w).lineTo(x2, y2);
    }
    putBuildings(G, data.metric?.verticalpolygonalstructure?.features || []);
    if (Array.isArray(data.around)) {   // the Mac's reader: the buildings have another one
      G.bldText = 'READING';
      post({ type: 'a380x-airport-buildings', icao, where: [G.origin.lat, G.origin.lon, ...data.around] });
    }
    return G;
  }
  function putBuildings(G, list) {
    const ring = (f) => (f.geometry?.coordinates?.[0] || []).flat(), terminals = list.filter((f) => f.properties?.plysttyp === 1);
    G.terms = path(terminals.map(ring), true);
    G.bldg = path(list.filter((f) => f.properties?.plysttyp !== 1).map(ring), true);
    G.bldText = list.length ? `OSM ${terminals.length} TERM ${list.length - terminals.length} BLDG` : 'NONE';
  }
  nd.airportBuildings = (icao, list) => {   // list null: this Mac has no Python
    if (apt?.icao !== icao) return;
    putBuildings(apt, list || []);
    if (!list) apt.bldText = 'NONE (NEEDS PYTHON 3)';
    revision++;
  };
  // The maps come straight from the display helper. The bridge's own nd.airport keeps every answer for the rest of the flight:
  // up to 10 MB with each large airport, and also the Windows helper's no ({problem}), so that nothing would read it again.
  const maps = new Map(), asked = new Map(), bridgeResult = nd.airportResult;
  let lastId = Math.floor(Math.random() * 1e9);   // a page that was here before asked with other numbers
  function ask(icao) {   // the last four airports are kept, both maps of one airport share one question
    if (!/^[A-Z0-9_-]{2,16}$/.test(icao)) return Promise.reject(new Error('Invalid airport identifier'));
    const map = maps.get(icao) || new Promise((resolve, reject) => {
      asked.set(++lastId, { resolve, reject });
      post({ type: 'a380x-airport', id: lastId, icao });
    });
    maps.delete(icao); maps.set(icao, map);
    if (maps.size > 4) maps.delete(maps.keys().next().value);
    return map;
  }
  nd.airportResult = (id, error, data) => {
    const own = asked.get(id), no = error || data?.problem;
    if (!own) { bridgeResult.call(nd, id, error, data); return; }
    asked.delete(id);
    if (no) own.reject(new Error(no)); else own.resolve(data);
  };
  // An airport that could not be read is not read again by itself: it would fail again, and every try costs the computer
  // time. The page tells why, DISPLAY AIRPORT tries again, the log gets one line.
  const read = (icao) => (failed[icao] ? Promise.reject(failed[icao]) : ask(icao).catch((error) => { throw fail(icao, error); }));
  function fail(icao, error) {
    maps.delete(icao);
    if (!failed[icao]) {
      failed[icao] = error instanceof Error ? error : new Error(String(error));
      post({ type: 'a380x-error', text: 'Airport map ' + icao + ': ' + failed[icao].message.replace(/^\w+: /, '') });
    }
    return failed[icao];
  }
  // FlyByWire's own map below asks here. It cannot take a no: it goes on waiting, and onUpdate frees it.
  nd.airport = (icao) => read(icao).catch(() => { waits = icao; return new Promise(() => {}); });
  function load(icao, again) {
    if (again) delete failed[icao];
    if (!icao || icao === aptIcao || icao === loading || failed[icao]) return;
    loading = icao; revision++;
    read(icao).then((data) => {
      const cat = data.catalogue || {};
      catalogue[icao] = { name: cat.name, iata: cat.iata, city: cat.city, lat: cat.coordinates?.lat, lon: cat.coordinates?.lon };
      if (loading !== icao) return;
      apt = prepare(icao, data); aptIcao = icao; loading = ''; V.ui = null; revision++;
    }).catch((error) => {
      fail(icao, error);
      if (loading === icao) loading = '';
      revision++;
      if (aptIcao && V.manual?.icao === icao) { V.manual = V.showApt = null; message(icao + ': ' + why(icao)); }   // the map that was there comes back
    });
  }

  // ---- drawing primitives (XWB DL), in ND units ----
  // The display font has capitals, figures and some signs; any other letter would be a gap. Names from the scenery are drawn in
  // capitals without accents. The names themselves stay as they are: the plugin knows the exits by them.
  const DRAWN = /^[ "%&'()*+,\-./0-9:;<=>@A-Z[\]_|°]*$/, OTHER = /[^ "%&'()*+,\-./0-9:;<=>@A-Z[\]_|°]/g, spelled = new Map();
  const SPELL = { Ø: 'O', Æ: 'AE', Œ: 'OE', Ł: 'L', Đ: 'D', Ð: 'D', Þ: 'TH', Ħ: 'H', Ŧ: 'T', '–': '-', '—': '-', '‐': '-', '‑': '-', '~': '-',
    '’': "'", '‘': "'", 'ʻ': "'", '´': "'", '`': "'", '\\': '/', '{': '(', '}': ')', '\u00a0': ' ' };
  function shown(name) {
    const s = String(name);
    if (DRAWN.test(s)) return s;
    if (!spelled.has(s)) {
      if (spelled.size > 5000) spelled.clear();
      spelled.set(s, s.toUpperCase().normalize('NFD').replace(OTHER, (c) => SPELL[c] ?? '').replace(/^[ /]+|[ /]+$/g, ''));
    }
    return spelled.get(s);
  }
  const font = (cap) => (cap / CAP_EM).toFixed(2) + 'px Ecam';
  const tw = (s, cap = TXT.cap) => { ctx.font = font(cap); return ctx.measureText(shown(s)).width; };
  function text(x, y, col, s, cap = TXT.cap) { ctx.font = font(cap); ctx.fillStyle = col; ctx.fillText(shown(s), x, y + (FONT_H + cap) / 2); }
  function txtb(x, b, col, s, cap = TXT.cap, right = false) {
    const w = tw(s, cap);
    if (right) x -= w;
    ctx.fillStyle = col; ctx.fillText(shown(s), x, b);
    return x + w;
  }
  const keyText = (r, col, s, cap = TXT.cap) => text((r[0] + r[2]) / 2 - tw(s, cap) / 2, (r[1] + r[3]) / 2 - FONT_H / 2, col, s, cap);
  function textRot(x, y, a, col, s, cap = TXT.cap) {
    ctx.save(); ctx.translate(x, y); ctx.rotate(a); ctx.font = font(cap); ctx.fillStyle = col; ctx.textAlign = 'center';
    ctx.fillText(shown(s), 0, cap / 2); ctx.restore();
  }
  function line(x1, y1, x2, y2, col, th) { ctx.strokeStyle = col; ctx.lineWidth = th; ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.stroke(); }
  const rectf = (x0, y0, x1, y1, col) => { ctx.fillStyle = col; ctx.fillRect(x0, y0, x1 - x0, y1 - y0); };
  const rect = (x0, y0, x1, y1, col, th) => { ctx.strokeStyle = col; ctx.lineWidth = th; ctx.strokeRect(x0, y0, x1 - x0, y1 - y0); };
  function poly(pts, col, th, closed = true) {
    ctx.beginPath(); pts.forEach(([x, y], i) => (i ? ctx.lineTo(x, y) : ctx.moveTo(x, y)));
    if (closed) ctx.closePath();
    if (th) { ctx.strokeStyle = col; ctx.lineWidth = th; ctx.stroke(); } else { ctx.fillStyle = col; ctx.fill(); }
  }
  function circle(x, y, r, col, th) { ctx.beginPath(); ctx.arc(x, y, r, 0, 2 * Math.PI); if (th) { ctx.strokeStyle = col; ctx.lineWidth = th; ctx.stroke(); } else { ctx.fillStyle = col; ctx.fill(); } }
  const overlap = (r, list) => list.some((q) => r[0] < q[2] && q[0] < r[2] && r[1] < q[3] && q[1] < r[3]);
  function boxText(x, y, s, col, frame, bg) {
    const w = tw(s);
    rectf(x - 2, y - 1, x + w + 2, y + FONT_H + 1, bg || MC.bg);
    if (frame) rect(x - 3, y - 2, x + w + 3, y + FONT_H + 2, frame, 1.5);
    text(x, y, col, s);
  }
  const screenT = () => ctx.setTransform(PX * dpr, 0, 0, PX * dpr, 0, OY * dpr);
  function worldT() {   // the view transform (XWB XY) as a canvas matrix: world metres -> ND units -> pixels
    const a = C.sc * C.hc, b = -C.sc * C.hs, c = -C.sc * C.hs, d = -C.sc * C.hc, k = PX * dpr;
    ctx.setTransform(k * a, k * b, k * c, k * d, k * (C.ax - a * C.wcx - c * C.wcy), k * (C.ay - b * C.wcx - d * C.wcy) + OY * dpr);
  }
  const wfill = (p, col, rule) => { ctx.fillStyle = col; ctx.fill(p, rule || 'nonzero'); };
  function wstroke(p, col, th, dash) { ctx.strokeStyle = col; ctx.lineWidth = th / C.sc; ctx.setLineDash(dash ? dash.map((v) => v / C.sc) : []); ctx.stroke(p); ctx.setLineDash([]); }

  // ---- aircraft, BTV and view ----
  function own(state) {
    const nav = state.nav || {}, v = state.values || {}, ad = (n) => v['a380x/xp12/adirs/' + n], ir = side + 1;
    const mag = ad(`ir${ir}_heading_deg`), magVar = nav.magVar || 0;
    return { lat: nav.lat, lon: nav.lon, ok: !!state.ok && !!nav.positionValid, mag: fin(mag) ? mag + (state.numbers?.['L:A32NX_PUSH_TRUE_REF'] ? magVar : 0) : 0, psi: (fin(mag) ? mag : 0) + magVar,
      gs: ad(`ir${ir}_ground_speed_knots`), tas: nav.tas, windDir: nav.windDir, windSpeed: nav.windSpeed, magVar };
  }
  function btvState(state) {   // XWB S: landing runway end on the displayed airport, exits, target
    const b = state.nav?.btv || {}, G = apt;
    const S = { mode: b.mode | 0, air: !!b.air, locked: b.mode === 2 || b.mode === 3, cond: b.cond || 'DRY', exits: [], E: null, b };
    S.ui = S.air || S.mode !== 0;   // XWB btv_ui
    if (!G || b.icao !== G.icao || !b.id) return S;
    S.E = G.ends.find((e) => e.id === b.id) || null;
    if (!S.E) return S;
    S.exits = (b.exits || []).map((x) => {
      const p = [];
      for (let k = 0; k + 1 < x.p.length; k += 2) p.push([x.p[k], x.p[k + 1]]);
      const cum = [0];
      for (let i = 1; i < p.length; i++) cum.push(cum[i - 1] + Math.hypot(p[i][0] - p[i - 1][0], p[i][1] - p[i - 1][1]));
      return { name: x.n, s: x.s, dist: x.d, t0: x.t0, plen: x.pl, too_short: !!x.sh, path: p, cum };
    }).filter((x) => x.path.length >= 2);
    S.exit = b.manual > 0 ? null : S.exits[b.sel] || null;
    S.recIdx = b.rec;
    S.manual = b.manual > 0 ? b.manual : 0;
    if ((S.mode === 2 || S.mode === 3) && b.target) S.target = { s: b.target[0], name: b.target[1], exit: S.exits.find((x) => x.name === b.target[1]) };
    else if (S.exit) S.target = { s: S.exit.s, name: S.exit.name, exit: S.exit };
    else if (S.manual) S.target = { s: S.E.disp + S.manual, name: 'MANUAL', exit: null };
    return S;
  }
  function pathPoint(x, t) {
    const p = x.path, cum = x.cum, n = p.length;
    for (let i = 0; i < n - 1; i++) if (t <= cum[i + 1] || i === n - 2) {
      const L = cum[i + 1] - cum[i], f = L > 0 ? (t - cum[i]) / L : 0, a = p[i], b = p[i + 1];
      return [a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, L > 0 ? (b[0] - a[0]) / L : 0, L > 0 ? (b[1] - a[1]) / L : 0];
    }
    return [p[0][0], p[0][1], 0, 0];
  }
  function pathScreen(x, ta, tb) {
    const pts = [C.XYr(...pathPoint(x, ta).slice(0, 2))];
    for (let i = 1; i < x.path.length - 1; i++) if (x.cum[i] > ta && x.cum[i] < tb) pts.push(C.XYr(x.path[i][0], x.path[i][1]));
    pts.push(C.XYr(...pathPoint(x, tb).slice(0, 2)));
    return pts;
  }

  function view(state, A, S) {   // XWB MAPX.view_nd + setup
    const G = apt, ctl = state.nav?.controls?.[side] || {};
    const mode = ctl.mode === 3 ? 'arc' : ctl.mode === 4 ? 'plan' : 'rose';
    const [ax, ay, Rr] = (V.panel ? EGP : EG)[mode];
    const [acx, acy] = project(A.lat, A.lon, G.origin);
    const E = S.E, air = S.air, btv = air && mode === 'plan' && !!E;
    const key = G.icao + '/' + (E ? E.id : '-') + (air ? '/A' : '/G');
    if (V.planKey !== key) { V.planKey = key; V.free = null; V.planAcft = false; }
    if (V.showApt === G.icao) { V.showApt = null; V.free = [G.cx, G.cy]; }
    const rng = RANGES[clamp(ctl.zoom | 0, 0, RANGES.length - 1)], now = performance.now() / 1000;
    let cur = V.rdisp;
    if (!cur) cur = rng;
    else {
      const dt = clamp(now - V.rdT, 0, 0.1);
      cur = Math.exp(Math.log(cur) + (Math.log(rng) - Math.log(cur)) * (1 - Math.exp(-dt / 0.08)));
      if (Math.abs(Math.log(cur / rng)) < 0.003) cur = rng;
    }
    V.rdisp = cur; V.rdT = now;
    const sc = Rr / ((mode === 'arc' ? cur : cur / 2) * NM);
    const hv = mode === 'plan' ? (btv ? E.hdg : 0) : A.psi, hc = Math.cos(hv * D2R), hs = Math.sin(hv * D2R);
    let wcx = acx, wcy = acy;
    if (mode === 'plan') {
      if (V.free) [wcx, wcy] = V.free;
      else if (V.planAcft) [wcx, wcy] = [acx, acy];
      else if (air) [wcx, wcy] = E ? [E.ox + E.ux * E.len / 2, E.oy + E.uy * E.len / 2] : [G.cx, G.cy];
      else if ((acx - G.cx) ** 2 + (acy - G.cy) ** 2 >= (G.extent * 0.6 + 1000) ** 2) [wcx, wcy] = [G.cx, G.cy];
    }
    const XY = (x, y) => { const dx = x - wcx, dy = y - wcy; return [ax + (dx * hc - dy * hs) * sc, ay - (dx * hs + dy * hc) * sc]; };
    const INV = (px, py) => { const X = (px - ax) / sc, Y = (ay - py) / sc; return [wcx + X * hc + Y * hs, wcy - X * hs + Y * hc]; };
    const XYr = E ? (s, d) => XY(E.ox + s * E.ux - d * E.uy, E.oy + s * E.uy + d * E.ux) : null;
    return { G, mode, ax, ay, Rr, sc, hv, hc, hs, wcx, wcy, acx, acy, rng, btv, E, XY, INV, XYr, anim: cur !== rng,
      placed: [], hit: [], marks: [], A, S, air };
  }

  // ---- map (XWB surface_steps + runways) ----
  function surfaces() {
    const G = C.G, sc = C.sc;
    worldT();
    ctx.lineJoin = 'round';
    if (sc >= 0.12) wstroke(G.pave, MC.shoulder, 2 * (sc >= 0.4 ? 3 : 2));   // under the fill: outer edges only
    for (const p of G.polys) wfill(p.path, p.apron ? MC.apron : MC.pave, 'evenodd');
    ctx.lineCap = 'square';
    for (const [w, p] of G.apronTw) { ctx.strokeStyle = MC.pave; ctx.lineWidth = Math.max(w * sc, 1) / sc; ctx.stroke(p); }
    ctx.lineCap = 'butt';
    if (sc >= 0.09 && G.nStandAreas) { wfill(G.standAreas, MC.stand_area); wstroke(G.standAreas, MC.stand_line, 1); }
    wfill(G.terms, MC.terminal);
    if (sc >= 0.05) wfill(G.bldg, MC.building);
    runways();
    worldT();
    if (sc >= 0.12) {
      const th = sc >= 0.9 ? 2 : sc >= 0.35 ? 1.5 : 1;
      if (sc >= 0.18) {
        wstroke(G.wd, MC.road, sc >= 0.9 ? 1.2 : 1, [4, 3.5]);
        wstroke(G.ws, MC.road, sc >= 0.9 ? 1.2 : 1);
        wstroke(G.dy, MC.taxiline, sc >= 0.9 ? 1.5 : 1, [4.5, 3.5]);
      }
      wstroke(G.nCl ? G.cl : G.twNet, MC.taxiline, th);
      wstroke(G.hold, MC.hold, sc >= 0.9 ? 3 : sc >= 0.25 ? 2 : 1.5);
    }
    ctx.lineJoin = 'miter';
    screenT();
  }
  function runways() {
    const G = C.G, sc = C.sc, E = C.E;
    const P = (r, a, c) => [r.x1 + r.ux * a - r.uy * c, r.y1 + r.uy * a + r.ux * c];
    const rq = (r, a0, a1, c0, c1, col) => poly([P(r, a0, c0), P(r, a1, c0), P(r, a1, c1), P(r, a0, c1)], col);
    const wline = (p, q, col, th) => { ctx.strokeStyle = col; ctx.lineWidth = th / sc; ctx.beginPath(); ctx.moveTo(...p); ctx.lineTo(...q); ctx.stroke(); };
    function chevron(r, a, d, c0, hl, hw2, t, col) {
      const k = hw2 * (1 - t / hl);
      poly([P(r, a, c0), P(r, a - d * hl, c0 + hw2), P(r, a - d * hl, c0 + k), P(r, a - d * t, c0)], col);
      poly([P(r, a, c0), P(r, a - d * t, c0), P(r, a - d * hl, c0 - k), P(r, a - d * hl, c0 - hw2)], col);
    }
    const vis = G.rwys.map((r) => ({ r, rank: (E && (r.id1 === E.id || r.id2 === E.id) ? 1e6 : 0) + r.L })).sort((a, b) => a.rank - b.rank).map((v) => v.r);
    C.vis = vis;
    if (sc >= 0.12) for (const r of vis) rq(r, -25 - r.blast1, r.L + 25 + r.blast2, r.w / 2 + 9, -r.w / 2 - 9, MC.shoulder);
    for (const r of vis) {
      const L = r.L, hw = r.w / 2;
      rq(r, 0, L, hw, -hw, r.w * sc >= 8 ? MC.runway : MC.rwy_far);
      for (const endi of [1, 2]) {
        const bl = endi === 1 ? r.blast1 : r.blast2;
        if (bl <= 5) continue;
        rq(r, endi === 1 ? -bl : L, endi === 1 ? 0 : L + bl, hw, -hw, MC.blast);
        if (r.w * sc >= 10 && bl >= 25) {
          const th = Math.max(1.2, 1.5 * sc), sp = Math.max(30, bl / 6), d = endi === 1 ? 1 : -1, e0 = endi === 1 ? 0 : L;
          for (let t = sp * 0.6; t < bl - 8; t += sp) {
            const apex = e0 - d * t, back = apex - d * hw * 0.55;
            wline(P(r, back, hw - 3), P(r, apex, 0), MC.chevron, th);
            wline(P(r, back, -hw + 3), P(r, apex, 0), MC.chevron, th);
          }
        }
      }
      if (r.w * sc < 8) continue;
      rq(r, 0, L, hw - 0.5, hw - 1.4, MC.white);
      rq(r, 0, L, -hw + 1.4, -hw + 0.5, MC.white);
      for (let t = r.disp1 + 60; t < L - r.disp2 - 60; t += 50) rq(r, t, Math.min(t + 30, L - r.disp2 - 60), 0.45, -0.45, MC.white);
      for (const endi of r.w * sc >= 18 ? [1, 2] : []) {
        const disp = endi === 1 ? r.disp1 : r.disp2, A = (a) => (endi === 1 ? a : L - a);
        const bar = (a0, a1, c0, c1) => rq(r, Math.min(A(a0), A(a1)), Math.max(A(a0), A(a1)), c0, c1, MC.white);
        const nb = r.w >= 55 ? 8 : r.w >= 40 ? 6 : 4, gap = (hw - 3 - 3) / nb;
        for (let k = 0; k < nb; k++) { const c = 3 + k * gap; bar(disp + 6, disp + 36, c + 1.8, c); bar(disp + 6, disp + 36, -c, -c - 1.8); }
        bar(disp + 400, disp + 460, hw - 6, hw - 15); bar(disp + 400, disp + 460, -hw + 15, -hw + 6);
        for (const [z, n] of [[150, 3], [300, 3], [550, 2], [700, 2], [850, 1]]) for (let k = 0; k < n; k++) {
          const c = 7 + k * 3.6;
          bar(disp + z, disp + z + 22, c + 1.8, c); bar(disp + z, disp + z + 22, -c, -c - 1.8);
        }
        if (disp > 0 && disp <= 20) bar(disp - 1, disp + 1, hw, -hw);
      }
      for (const endi of [1, 2]) {
        const disp = endi === 1 ? r.disp1 : r.disp2;
        if (disp <= 20) continue;
        const d = endi === 1 ? 1 : -1, A = (a) => (endi === 1 ? a : L - a);
        rq(r, Math.min(A(disp - 3), A(disp)), Math.max(A(disp - 3), A(disp)), hw, -hw, MC.white);
        const hl = Math.min(hw * 0.4, Math.max(4.5, 4 / sc)), tk = hl * 0.34, ws = Math.max(tk * 0.707, 0.9 / sc), ls = hl * 2.4;
        if (r.w * sc >= 14) {
          const nh = Math.max(2, Math.floor((r.w - 6) / 9)), pitch = (r.w - 6) / nh, hh = Math.min(Math.max(pitch * 0.55, 2.2 / sc), disp * 0.3);
          for (let k = 0; k < nh; k++) chevron(r, A(disp - 5), d, -hw + 3 + pitch * (k + 0.5), hh, pitch * 0.4, hh * 0.32, MC.white);
        }
        const total = ls + tk + hl * 0.2 + hl, step = Math.max(110, 2.2 * total);
        for (let t = 25; t + total < disp - 30; t += step) {
          rq(r, Math.min(A(t), A(t + ls)), Math.max(A(t), A(t + ls)), ws / 2, -ws / 2, MC.white);
          chevron(r, A(t + ls + tk + hl * 0.2), d, 0, hl, hl, tk, MC.white);
        }
      }
    }
  }

  // ---- labels (XWB qfu_labels, labels, draw_marks) ----
  function onRunway(px, py, mpx) {
    const [wx, wy] = C.INV(px, py), m = mpx / C.sc;
    return C.G.rwys.some((r) => {
      const qx = wx - r.x1, qy = wy - r.y1, al = qx * r.ux + qy * r.uy, cr = -qx * r.uy + qy * r.ux;
      return al > -m && al < r.L + m && Math.abs(cr) < r.w / 2 + m;
    });
  }
  function placeBox(cx, cy, s, col, frame, force, bg, allowRwy) {
    const w = tw(s), r = [cx - w / 2 - 3, cy - FONT_H / 2 - 2, cx + w / 2 + 3, cy + FONT_H / 2 + 2];
    if (!force && !allowRwy && onRunway(cx, cy, w / 2 + 4)) return null;
    if (force || !overlap(r, C.placed)) { C.placed.push(r); boxText(r[0] + 3, r[1] + 2, s, col, frame, bg); return r; }
    return null;
  }
  function qfuLabels() {
    const { XY, E, G } = C, cap = TXT.cap;
    for (const r of C.vis) for (const endi of [1, 2]) {
      const id = endi === 1 ? r.id1 : r.id2, ex = endi === 1 ? r.x1 : r.x2, ey = endi === 1 ? r.y1 : r.y2, d = endi === 1 ? 1 : -1;
      const [px, py] = XY(ex, ey), [qx, qy] = XY(ex + d * r.ux * 100, ey + d * r.uy * 100);
      let sx = qx - px, sy = qy - py; const sl = Math.hypot(sx, sy);
      if (sl < 1e-6) continue;
      sx /= sl; sy /= sl;
      const W2 = tw(id, cap) / 2 + 2.6, H2 = cap / 2 + 2.6, g = H2 * 0.9, off = 2 + g + H2, cx = px - sx * off, cy = py - sy * off;
      if (cx < -8 || cx > VW + 8 || cy < -8 || cy > VH + 8) continue;
      const bx = -sy, by = sx, P = (X, Y) => [cx + bx * X + sx * Y, cy + by * X + sy * Y];
      const Ex = G.ends.find((q) => q.id === id), isSel = !!Ex && E === Ex, col = isSel ? MC.sel : MC.white;
      const house = [P(-W2, -H2), P(W2, -H2), P(W2, H2), P(0, H2 + g), P(-W2, H2)];
      poly(house, MC.bg);
      if (isSel) poly(house, col, 0.9);
      else poly([house[1], house[2], house[3], house[4], house[0]], col, 0.9, false);   // open on the far side
      const outer = [P(-W2 - 2.2, -H2 - 2.2), P(W2 + 2.2, -H2 - 2.2), P(W2 + 2.2, H2 + g + 2.2), P(-W2 - 2.2, H2 + g + 2.2)];
      if (isSel) poly(outer, MC.sel, 0.9);
      textRot(cx, cy, Math.atan2(by, bx), col, id, cap);
      if (Ex && Ex === E) {
        const th = W2 * 0.67, hw = W2 * 0.9;
        poly([P(0, -H2 - 0.4), P(-hw, -H2 - 0.4 - th), P(hw, -H2 - 0.4 - th)], MC.green);
        const b1 = P(-hw - 0.5, -H2 - th - 1.2), b2 = P(hw + 0.5, -H2 - th - 1.2);
        line(b1[0], b1[1], b2[0], b2[1], MC.white, 0.9);
      }
      if (Ex) C.hit.push({ poly: outer, qfu: Ex });
      const xs = outer.map((p) => p[0]), ys = outer.map((p) => p[1]);
      C.placed.push([Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)]);
    }
  }
  function labels() {
    const { G, XY, sc, E, S } = C;
    qfuLabels();
    const T = S.target, ts = T?.s, tx = T?.exit;
    const thLine = sc >= 0.9 ? 2 : sc >= 0.35 ? 1.5 : 1;
    if (E && (S.ui || S.b.rowOn) && !S.locked) {   // ROW lines
      const b = S.b, dry = S.cond === 'DRY';
      const list = dry ? [['DRY', b.rowDry, 300, true], ['WET', b.rowWet, 600, false]] : [[S.cond, b.rowPri, 300, true]];
      const short = list.some((l) => l[3] && l[1] > E.len), hw = E.width / 2, ext = Math.max(8, 9 / sc);
      for (const [name, s, cap2] of list) {
        if (!(s > 0)) continue;
        const col = short ? MC.short : s > E.len ? MC.amber : MC.mag, sb = Math.min(s, E.len + cap2);
        const p1 = C.XYr(sb, hw + ext), p2 = C.XYr(sb, -hw - ext);
        line(p1[0], p1[1], p2[0], p2[1], col, 2);
        const w = tw(name), at = (p, q) => {
          const dx = p[0] - q[0], dy = p[1] - q[1], dl = Math.hypot(dx, dy);
          if (dl < 1e-6) return null;
          const k = (w / 2 + 5) / dl;
          return placeBox(p[0] + dx * k, p[1] + dy * k, name, col, null, false, MC.bg, true);
        };
        if (!at(p1, p2) && !at(p2, p1)) { const dx = p1[0] - p2[0], dy = p1[1] - p2[1], dl = Math.max(Math.hypot(dx, dy), 1e-6); placeBox(p1[0] + dx / dl * (w / 2 + 5), p1[1] + dy / dl * (w / 2 + 5), name, col, null, true); }
      }
    }
    if (E && S.ui && T) { const a = C.XYr(E.disp, 0), b2 = C.XYr(ts, 0); line(a[0], a[1], b2[0], b2[1], S.b.rop ? MC.short : MC.sel, 1.6); }
    if (E && T && !tx && (S.ui || S.locked)) { const p1 = C.XYr(ts, E.width / 2 + 10), p2 = C.XYr(ts, -E.width / 2 - 10); line(p1[0], p1[1], p2[0], p2[1], MC.sel, 3); }
    if (E && S.locked) {   // predicted stop bar while BTV brakes
      const b = S.b, a = b.braking ? Math.max(b.aCmd, b.aMeas, 0.35) : Math.max(b.aMeas, 0.35), sp = Math.min(b.s + b.v * b.v / (2 * a), E.len + 150);
      const p1 = C.XYr(sp, E.width / 2 + 6), p2 = C.XYr(sp, -E.width / 2 - 6);
      line(p1[0], p1[1], p2[0], p2[1], b.rop ? MC.short : MC.green, 3);
    }
    if (E && (S.ui || tx || sc >= 0.09)) {   // exits
      const prio = (x, i) => (x === tx ? 0 : i === S.recIdx ? 1 : x.too_short ? 3 : 2);
      const order = S.exits.map((x, i) => ({ x, i })).sort((a, b) => prio(a.x, a.i) - prio(b.x, b.i) || a.x.s - b.x.s);
      for (const { x, i } of order) {
        const selected = x === tx, col = selected ? MC.sel : i === S.recIdx ? MC.rec : x.too_short ? MC.short : MC.label;
        const w = tw(x.name), tmax = Math.max(x.plen || 0, x.t0 + 1);
        let found = null, ft = null;
        for (const pxl of [10, 18, 28, 40, 55]) {
          const t = Math.min(x.t0 + pxl / sc, tmax), [ps, pd, us, ud] = pathPoint(x, t);
          const q = C.XYr(ps, pd), q2 = C.XYr(ps + us, pd + ud), dxs = q2[0] - q[0], dys = q2[1] - q[1], dl = Math.hypot(dxs, dys);
          const nx = dl > 0 ? -dys / dl : 0, ny = dl > 0 ? dxs / dl : 0;
          for (const n of [0, 12, -12]) {
            const lx = q[0] + nx * n, ly = q[1] + ny * n, r = [lx - w / 2 - 3, ly - FONT_H / 2 - 2, lx + w / 2 + 3, ly + FONT_H / 2 + 2];
            if (!overlap(r, C.placed) && !onRunway(lx, ly, w / 2 + 3)) { found = r; ft = t; break; }
          }
          if (found) break;
        }
        if (!found && selected) { ft = Math.min(x.t0 + 20 / sc, tmax); const q = C.XYr(...pathPoint(x, ft).slice(0, 2)); found = [q[0] - w / 2 - 3, q[1] - FONT_H / 2 - 2, q[0] + w / 2 + 3, q[1] + FONT_H / 2 + 2]; }
        const m = { x, i, rect: found };
        m.pts = selected ? pathScreen(x, 0, tmax) : pathScreen(x, x.t0, ft ?? Math.min(x.t0 + 40 / sc, tmax));
        poly(m.pts, col, selected ? thLine : col !== MC.label ? 1.6 : 1.2, false);
        if (found) {
          C.placed.push(found);
          if (selected) boxText(found[0] + 3, found[1] + 2, x.name, MC.sel, MC.sel, MC.bg);
          else if (col !== MC.label) boxText(found[0] + 3, found[1] + 2, x.name, MC.bg, null, col);
          else boxText(found[0] + 3, found[1] + 2, x.name, MC.label, null, MC.bg);
          C.hit.push({ r: found, exit: m });
        }
        C.marks.push(m);
      }
    }
    for (const r of C.vis) {   // runway pair along the runway
      const t = r.id1 + '-' + r.id2, w = tw(t, TXT.small), mp = XY((r.x1 + r.x2) / 2, (r.y1 + r.y2) / 2);
      if (!(mp[0] > 15 && mp[0] < VW - 15 && mp[1] > 15 && mp[1] < VH - 15 && r.L * sc > w * 2.5)) continue;
      const a = XY(r.x1, r.y1), b = XY(r.x2, r.y2), ul = Math.hypot(b[0] - a[0], b[1] - a[1]);
      let ux = (b[0] - a[0]) / ul, uy = (b[1] - a[1]) / ul;
      if (ux < 0) { ux = -ux; uy = -uy; }
      const vx = -uy, vy = ux, W2 = w / 2 + 2, H2 = TXT.small / 2 + 2, [cx, cy] = mp;
      const box = [[cx - ux * W2 - vx * H2, cy - uy * W2 - vy * H2], [cx + ux * W2 - vx * H2, cy + uy * W2 - vy * H2], [cx + ux * W2 + vx * H2, cy + uy * W2 + vy * H2], [cx - ux * W2 + vx * H2, cy - uy * W2 + vy * H2]];
      const rr = [Math.min(...box.map((p) => p[0])), Math.min(...box.map((p) => p[1])), Math.max(...box.map((p) => p[0])), Math.max(...box.map((p) => p[1]))];
      if (!overlap(rr, C.placed)) { C.placed.push(rr); poly(box, MC.bg); textRot(cx, cy, Math.atan2(uy, ux), MC.white, t, TXT.small); }
    }
    if (sc >= 0.09) {   // vacate points of all runways
      const edge = 22.5 * sc + 1.5;
      for (const v of G.vac) {
        if (E) { const rx = v.x - E.ox, ry = v.y - E.oy, along = rx * E.ux + ry * E.uy; if (Math.abs(rx * E.uy - ry * E.ux) < 45 && along > -60 && along < E.len + 60) continue; }
        const [px, py] = XY(v.x, v.y);
        if (px < -30 || px > VW + 30 || py < -30 || py > VH + 30) continue;
        const [qx, qy] = XY(v.x + v.ux / sc, v.y + v.uy / sc), dl = Math.hypot(qx - px, qy - py);
        if (!(dl > 0)) continue;
        const dx = (qx - px) / dl, dy = (qy - py) / dl, w = tw(v.name), off = edge + 6 + Math.abs(dx) * (w / 2 + 3) + Math.abs(dy) * (FONT_H / 2 + 2);
        const lx = px + dx * off, ly = py + dy * off, r = [lx - w / 2 - 3, ly - FONT_H / 2 - 2, lx + w / 2 + 3, ly + FONT_H / 2 + 2];
        if (overlap(r, C.placed)) continue;
        C.placed.push(r);
        line(px + dx * edge, py + dy * edge, px + dx * (edge + 4), py + dy * (edge + 4), MC.white, 1.2);
        boxText(r[0] + 3, r[1] + 2, v.name, MC.label, null, MC.bg);
      }
    }
    if (sc >= 0.12) {   // taxiway names
      const per = {};
      for (const m of C.marks) if (m.rect) (per[m.x.name] ||= []).push([(m.rect[0] + m.rect[2]) / 2, (m.rect[1] + m.rect[3]) / 2]);
      let count = 0;
      const minlen = 18 / sc;
      for (const e of G.lbl) {
        if (count >= 110 || e.len < minlen) break;
        const [px, py] = XY((e.x1 + e.x2) / 2, (e.y1 + e.y2) / 2);
        if (!(px > 12 && px < VW - 12 && py > 10 && py < VH - 10)) continue;
        const lst = per[e.name];
        if (lst && lst.some((q) => (q[0] - px) ** 2 + (q[1] - py) ** 2 < 170 * 170)) continue;
        if (placeBox(px, py, e.name, MC.bg, null, false, MC.label)) { count++; (per[e.name] ||= []).push([px, py]); }
      }
    }
    if (sc >= 0.33) for (const l of G.standLbls) {
      const [px, py] = XY(l.x, l.y);
      if (px > -20 && px < VW + 20 && py > -20 && py < VH + 20) placeBox(px, py, l.text, MC.stand_txt, MC.stand_frame, false, MC.stand_bg);
    }
    const mk = marks();
    for (const [cx, cy] of mk.crosses) {
      const [px, py] = XY(cx, cy);
      for (const [col, th] of [[MC.bg, 3.4], [MC.cross, 1.8]]) { line(px - 6, py - 6, px + 6, py + 6, col, th); line(px - 6, py + 6, px + 6, py - 6, col, th); }
    }
    for (const [cx, cy] of mk.flags) {
      const [px, py] = XY(cx, cy);
      line(px, py + 0.5, px, py - 15, MC.bg, 3); line(px, py + 0.5, px, py - 15, MC.mag, 1.4);
      poly([[px + 0.6, py - 15], [px + 10, py - 11.5], [px + 0.6, py - 8]], MC.mag); circle(px, py, 1.6, MC.mag);
    }
  }
  const marks = () => (V.marks[aptIcao] ||= { crosses: [], flags: [] });

  // ---- overlay (XWB NDUI) ----
  const lay = () => { const B = V.panel ? PANEL_Y : N.B, yl = B - N.lbl_h; return [B - N.B, yl, yl - N.msg_h, yl - 2 * N.msg_h]; };
  function notches(plan, blocks) {
    const [dy] = lay(), xl = N.side, xr = VW - N.side, ly = N.l_y + dy, ty = N.t_y + dy, ry = N.r_y + dy;
    if (!blocks) { rectf(0, 0, VW, N.top, MC.bg); rectf(0, N.top, xl, VH, MC.bg); rectf(xr, N.top, VW, VH, MC.bg); return; }
    if (V.panel || plan) return;
    rectf(xl, ly, N.l_x, VH, MC.bg);
    poly([[N.l_x, ly], [N.t_x1, ly + (N.t_x1 - N.l_x)], [N.t_x1, VH], [N.l_x, VH]], MC.bg);
    rectf(N.t_x1, ty, N.t_x2, VH, MC.bg);
    poly([[N.r_x, ry], [N.r_x, VH], [N.t_x2, VH], [N.t_x2, ry + (N.r_x - N.t_x2)]], MC.bg);
    rectf(N.r_x, ry, xr, VH, MC.bg);
  }
  const fmt = (v) => (Math.abs(v - Math.round(v)) < 1e-6 ? String(Math.round(v)) : v.toFixed(2).replace(/0+$/, ''));
  function compass() {
    const { mode, ax, ay, Rr: R } = C, cap = TXT.cap, hs = fmt(C.rng / 2), rs = fmt(C.rng);
    const dashed = (r) => {
      if (r < 5) return;
      const n = Math.max(8, Math.round(2 * Math.PI * r / 10.2)), per = 2 * Math.PI / n, on = 4.5 / r;
      ctx.strokeStyle = MC.ring; ctx.lineWidth = 0.8; ctx.beginPath();
      for (let k = 0; k < n; k++) { const a1 = k * per - on / 2, a2 = a1 + on; ctx.moveTo(ax + r * Math.sin(a1), ay - r * Math.cos(a1)); ctx.lineTo(ax + r * Math.sin(a2), ay - r * Math.cos(a2)); }
      ctx.stroke();
    };
    const rlabel = (x, y, s) => { const w = tw(s, cap); rectf(x - w / 2 - 1.5, y - cap / 2 - 2, x + w / 2 + 1.5, y + cap / 2 + 2, MC.bg); text(x - w / 2, y - FONT_H / 2, MC.sel, s, cap); };
    if (mode === 'plan') {
      circle(ax, ay, R, MC.ring, 1); dashed(R / 2);
      const rot = C.hv * D2R;
      ['N', 'E', 'S', 'W'].forEach((l, k) => {
        const a = k * Math.PI / 2 - rot, sx = Math.sin(a), sy = -Math.cos(a), tx = ax + sx * (R - 11), ty = ay + sy * (R - 11);
        text(tx - tw(l, cap) / 2, ty - FONT_H / 2, MC.white, l, cap);
        const o = k % 2 === 0 ? 8 : 7.5, px = tx + sx * o, py = ty + sy * o, qx = -sy, qy = sx;
        poly([[px + sx * 2.8, py + sy * 2.8], [px - sx * 1.8 + qx * 2.6, py - sy * 1.8 + qy * 2.6], [px - sx * 1.8 - qx * 2.6, py - sy * 1.8 - qy * 2.6]], MC.white);
      });
      const th = 225 * D2R; rlabel(ax + (R - 16) * Math.sin(th), ay - (R - 16) * Math.cos(th), hs);
      return;
    }
    const hdg = C.A.mag;
    if (mode === 'arc') {
      ctx.strokeStyle = MC.ring; ctx.lineWidth = 1.1; ctx.beginPath(); ctx.arc(ax, ay, R, (-90 - 62) * D2R, (-90 + 62) * D2R); ctx.stroke();
      for (let deg = Math.ceil((hdg - 62) / 5) * 5; deg <= hdg + 62; deg += 5) {
        const t = (deg - hdg) * D2R, sx = Math.sin(t), sy = -Math.cos(t), l = deg % 10 === 0 ? 8 : 4.5;
        line(ax + R * sx, ay + R * sy, ax + (R - l) * sx, ay + (R - l) * sy, MC.ring, 1);
        const dd = ((deg % 360) + 360) % 360;
        if (dd % 10 === 0) { const big = dd % 30 === 0, rr = R + (big ? 15 : 13); textRot(ax + rr * sx, ay + rr * sy, t, MC.white, String(dd / 10), big ? 10.75 : 7.76); }
      }
      dashed(R / 2);
      const r = R / 2, lim = Math.min(N.l_y, N.r_y) - 10;
      let c = Math.cos(100 * D2R);
      if (ay - r * c > lim && r > 1) c = clamp((ay - lim) / r, -1, 1);
      const sn = Math.sqrt(Math.max(0, 1 - c * c));
      for (const sg of [-1, 1]) rlabel(ax + sg * r * sn, ay - r * c, hs);
      for (const a of [-52, 52]) rlabel(ax + (R - 14) * Math.sin(a * D2R), ay - (R - 14) * Math.cos(a * D2R), rs);
      line(ax, ay - R - 9, ax, ay - R + 9, MC.lubber, 1.6);
      return;
    }
    circle(ax, ay, R, MC.ring, 1);
    for (let deg = 0; deg < 360; deg += 5) {
      const t = (deg - hdg) * D2R, sx = Math.sin(t), sy = -Math.cos(t), l = deg % 10 === 0 ? 7 : 4;
      line(ax + R * sx, ay + R * sy, ax + (R - l) * sx, ay + (R - l) * sy, MC.ring, 0.9);
      if (deg % 30 === 0) textRot(ax + (R - 15) * sx, ay + (R - 15) * sy, t, MC.white, String(deg / 10), deg % 90 === 0 ? TXT.big : cap);
      if (deg % 45 === 0) { const px = ax + (R + 2) * sx, py = ay + (R + 2) * sy; poly([[px, py], [px + sx * 6 - sy * 3, py + sy * 6 + sx * 3], [px + sx * 6 + sy * 3, py + sy * 6 - sx * 3]], MC.ring); }
    }
    dashed(R / 2);
    const th = 225 * D2R; rlabel(ax + (R - 16) * Math.sin(th), ay - (R - 16) * Math.cos(th), hs);
    line(ax, ay - R - 9, ax, ay - R + 7, MC.lubber, 1.6);
  }
  function plane(px, py, th) {   // XWB draw_plane ff, L 0.8
    const L = 0.8, fx = Math.sin(th), fy = -Math.cos(th), rx = Math.cos(th), ry = Math.sin(th);
    px += 0.66 * L; py += 0.66 * L;
    const seg = (a1, b1, a2, b2) => line(px + (fx * a1 + rx * b1) * L, py + (fy * a1 + ry * b1) * L, px + (fx * a2 + rx * b2) * L, py + (fy * a2 + ry * b2) * L, MC.acft, 1.6 * L);
    seg(9.3, 0, -20.1, 0); seg(0, -15, 0, 15); seg(-16.8, -6, -16.8, 6);
  }
  function headerLines() {   // XWB NDUI.header_lines
    const { E, S } = C, out = [];
    C.btvTop = null;
    if (!(E && S.ui)) return out;
    const adv = tw('M'), col = (n) => UI_COL + n * adv, G = MC.green, W = MC.white, Y = MC.sel, T = S.target;
    const cond = S.cond, lda = Math.round(E.len - E.disp);
    if ((C.mode === 'arc' || C.mode === 'rose') && S.mode >= 1 && S.mode <= 3 && T) {
      C.btvTop = 'BTV' + E.id + '/' + cond + '/' + (T.exit ? T.name : Math.round(T.s - E.disp) + 'M');
      return out;
    }
    out.push([['RWY ', W, col(0)], [E.id, G], [' - ', W], [String(lda), G], [' M', Y], [' - ', W], [cond, G]]);
    if (T) {
      const dist = String(Math.round(T.s - E.disp));
      out.push(T.exit ? [['EXIT', W, col(0)], [T.name, G, col(5)], [dist, G, col(10)], ['M', Y]] : [['STOP', W, col(0)], [dist, G, col(10)], ['M', Y]]);
    } else out.push([['FOR BTV: SELECT EXIT', W, col(0)]]);
    return out;
  }
  const segsEnd = (segs) => segs.reduce((x, s) => (s[2] ?? x) + tw(s[0]), UI_COL);
  const drawSegs = (segs, b) => segs.reduce((x, s) => txtb(s[2] ?? x, b, s[1], s[0]), UI_COL);
  function aptTexts(G) {
    const city = shown([G.city, G.name].find((n) => n && shown(n)) || G.icao).slice(0, 24);
    return [city, G.icao + (G.iata ? '   ' + G.iata.toUpperCase() : '')];
  }
  function header(na) {
    const cap = TXT.cap, b1 = HDR[0], A = C.A;
    rectf(0, 0, 84, b1 + 2.3, MC.bg);
    txtb(UI_COL, b1, MC.white, 'GS', cap);
    txtb(38.6, b1, MC.green, fin(A.gs) ? String(Math.round(A.gs)) : '', 14 / 1.675, true);
    txtb(41.5, b1, MC.white, 'TAS', cap);
    if (A.tas >= 60) txtb(80.1, b1, MC.green, String(Math.round(A.tas)), TXT.big, true);
    else for (let k = 0; k < 3; k++) rectf(61.4 + 7.1 * k, 3.05, 65.9 + 7.1 * k, 3.95, MC.green);
    if (C.hdr?.length) C.hdr.forEach((segs, i) => { const b = HDR[i + 1]; rectf(0, b - 10.3, segsEnd(segs) + 1.5, b + 2.3, MC.bg); drawSegs(segs, b); });
    else {
      const b = HDR[1], ok = fin(A.windDir) && fin(A.windSpeed) && A.tas > 60;
      const wd = ok ? Math.round(A.windDir) % 360 : 0, wsp = ok ? Math.round(A.windSpeed) : 0;
      rectf(0, b - 10.3, ok ? Math.max(46, 33 + tw(String(wsp)) + 1) : 46, b + 2.3, MC.bg);
      if (ok) { txtb(3.9, b, MC.green, String(wd).padStart(3, '0')); txtb(33, b, MC.green, String(wsp)); }
      else for (const [x0, x1] of [[4, 8.2], [10.5, 14.7], [16.9, 21.1], [32.7, 36.9], [39.2, 43.4]]) rectf(x0, 15.25, x1, 16.45, MC.green);
      line(25.55, 19.6, 29.8, 12.7, MC.white, 0.6);
    }
    if (C.btvTop) { const w = tw(C.btvTop), b = HDR[1]; rectf(150 - w / 2 - 1.5, b - 10.3, 150 + w / 2 + 1.5, b + 2.3, MC.bg); txtb(150 - w / 2, b, MC.green, C.btvTop); }
    if (C.G && !na) {
      aptTexts(C.G).forEach((t, i) => { const w = tw(t); rectf(297 - w - 1.5, HDR[i] - 10.3, VW, HDR[i] + 2.3, MC.bg); txtb(297, HDR[i], MC.white, t, cap, true); });
      const f = C.fms, ic = C.G.icao;
      if ((f.from || f.dest || f.altn) && !C.hdr?.length && !C.btvTop && ic !== f.from && ic !== f.dest && ic !== f.altn) {
        const l1 = 'ARPT NOT IN', l2 = 'ACTIVE F-PLN', w = Math.max(tw(l1), tw(l2));
        rectf(150 - w / 2 - 1.5, 22.4 - 9, 150 + w / 2 + 1.5, 31.4 + 2.3, MC.bg);
        txtb(150 - tw(l1) / 2, 22.4, MC.white, l1); txtb(150 - tw(l2) / 2, 31.4, MC.white, l2);
      }
    }
    const act = V.msg && performance.now() - V.msgT < 4000;
    V.crew.forEach((l, i) => {   // FlyByWire's two boxes: TCAS, below it the FM's message
      if (!l || (i && act)) return;
      const y = lay()[3 - i], r = [N.t_x1, y, N.t_x2, y + N.msg_h];
      rectf(...r, MC.bg); rect(...r, MC.grey, 0.7);
      text(150 - tw(l[0]) / 2, y + (N.msg_h - FONT_H) / 2, MC[l[1]], l[0]);
    });
    if (act) {   // XWB message(): the last action, briefly
      const w = tw(V.msg), [, , ylo] = lay();
      rectf(150 - w / 2 - 4, ylo, 150 + w / 2 + 4, ylo + N.msg_h, MC.bg); rect(150 - w / 2 - 4, ylo, 150 + w / 2 + 4, ylo + N.msg_h, MC.ffw, 0.6);
      text(150 - w / 2, ylo + (N.msg_h - FONT_H) / 2, MC.white, V.msg);
    }
  }
  function onLabel() {
    const G = C.G, { acx, acy } = C;
    let t = null;
    for (const r of G.rwys) { const qx = acx - r.x1, qy = acy - r.y1, al = qx * r.ux + qy * r.uy, cr = -qx * r.uy + qy * r.ux; if (al > 0 && al < r.L && Math.abs(cr) < r.w / 2 + 5) { t = r.id1 + '-' + r.id2; break; } }
    if (!t) { let bd = 900; for (const l of G.standLbls) { const d2 = (l.x - acx) ** 2 + (l.y - acy) ** 2; if (d2 < bd) { bd = d2; t = l.text; } } }
    if (!t) {
      let bd = 22;
      for (const e of G.lbl) {
        const vx = e.x2 - e.x1, vy = e.y2 - e.y1, L2 = vx * vx + vy * vy, f = L2 > 0 ? clamp(((acx - e.x1) * vx + (acy - e.y1) * vy) / L2, 0, 1) : 0;
        const dd = Math.hypot(e.x1 + vx * f - acx, e.y1 + vy * f - acy);
        if (dd < bd) { bd = dd; t = e.name; }
      }
    }
    if (!t) return;
    t = t.slice(0, 26);
    const w = tw(t, TXT.small) + 6, [, yl] = lay(), r = [150 - w / 2, yl, 150 + w / 2, yl + N.lbl_h];
    rectf(...r, MC.bg); rect(...r, MC.label, 0.9); keyText(r, MC.label, t, TXT.small);
  }

  // ---- panel (XWB NDUI.panel and tabs) ----
  const inRect = (r, x, y) => x != null && r && x >= r[0] && x <= r[2] && y >= r[1] && y <= r[3];
  const hov = (r) => V.hover && inRect(r, V.mx, V.my);
  const hitAdd = (r, fn, ex) => { C.hit.push({ r, fn, ui: true, ...ex }); };
  function button(r, t, en, fn, col) {
    rectf(...r, MC.key_bg); rect(...r, en && hov(r) ? MC.sel : MC.key_frame, 0.9);
    keyText(r, en ? col || MC.white : MC.dis, t, tw(t) > r[2] - r[0] - 4 ? TXT.small : TXT.cap);
    hitAdd(r, en ? fn : () => {});
  }
  function radio(x, yc, t, on, fn) {
    const r = [x, yc - 5, x + 78, yc + 5];
    circle(x + 5, yc, 3.6, hov(r) ? MC.sel : MC.white, 0.9);
    if (on) circle(x + 5, yc, 2.2, MC.sel);
    text(x + 12, yc - FONT_H / 2, MC.white, t);
    hitAdd(r, fn);
  }
  function ddfield(r, t, focused, fn) {
    rectf(...r, MC.bg); rect(...r, focused ? MC.sel : MC.key_frame, 0.9);
    const ar = [r[2] - 12, r[1], r[2], r[3]];
    rectf(...ar, MC.key_bg); rect(...ar, hov(ar) ? MC.sel : MC.key_frame, 0.9);
    poly([[ar[0] + 2.5, r[1] + 4.5], [ar[2] - 2.5, r[1] + 4.5], [(ar[0] + ar[2]) / 2, r[3] - 4]], MC.white);
    text(r[0] + 3, (r[1] + r[3]) / 2 - FONT_H / 2, MC.sel, t);
    hitAdd(r, fn);
  }
  const ddOpen = (kind, field, items) => { V.dd = V.dd?.kind === kind ? null : { kind, field, items, scroll: 0 }; };
  function ddDraw() {
    const dd = V.dd;
    if (!dd) return;
    const items = dd.items, lh = 11, rows = Math.min(items.length, 9);
    let w = 0;
    for (const it of items) w = Math.max(w, tw(it.t) + (it.t2 ? tw(it.t2) + 10 : 0));
    w = Math.max(w + 10, dd.field[2] - dd.field[0]);
    const x1 = dd.field[0], y1 = dd.field[1] - 1, y0 = y1 - Math.max(rows, 1) * lh - 4, r = [x1, y0, x1 + w, y1];
    dd.scroll = clamp(dd.scroll, 0, Math.max(0, items.length - rows));
    rectf(...r, MC.menu_bg); rect(...r, MC.key_frame, 0.9);
    hitAdd(r, () => {}, { keep: true });
    if (!items.length) { text(x1 + 4, y0 + 2, MC.dis, 'NO MATCH'); return; }
    for (let k = 0; k < rows; k++) {
      const it = items[k + dd.scroll], ry = y0 + 2 + k * lh, rr = [x1 + 1, ry, x1 + w - 1, ry + lh];
      if (hov(rr)) rectf(...rr, MC.menu_hi);
      text(x1 + 4, ry + (lh - FONT_H) / 2, it.c || MC.sel, it.t);
      if (it.t2) text(x1 + w - 4 - tw(it.t2), ry + (lh - FONT_H) / 2, MC.grey, it.t2);
      hitAdd(rr, () => { V.dd = null; it.fn(); }, { keep: true });
    }
    if (items.length > rows) {   // no wheel on the ND (it is the range): the scroll bar halves page the list
      const f0 = dd.scroll / items.length, f1 = (dd.scroll + rows) / items.length, sb = [r[2] + 1, y0, r[2] + 13, y1];
      rectf(...sb, MC.key_bg); rect(...sb, MC.key_frame, 0.9);
      rectf(sb[0] + 3, y0 + 2 + (y1 - y0 - 4) * f0, sb[2] - 3, y0 + 2 + (y1 - y0 - 4) * f1, MC.key_frame);
      hitAdd([sb[0], y0, sb[2], (y0 + y1) / 2], () => { dd.scroll -= rows; }, { keep: true });
      hitAdd([sb[0], (y0 + y1) / 2, sb[2], y1], () => { dd.scroll += rows; }, { keep: true });
    }
  }
  function toggleKey(r, up, fn) {
    rectf(...r, MC.key_bg); rect(...r, hov(r) ? MC.sel : MC.key_frame, 0.9);
    const cx = (r[0] + r[2]) / 2, cy = (r[1] + r[3]) / 2, s = up ? -1 : 1;
    for (let k = 0; k < 2; k++) { const yy = cy - s * 3.3 + s * k * 4.2; poly([[cx - 5, yy - s * 1.9], [cx + 5, yy - s * 1.9], [cx, yy + s * 2.6]], MC.white); }
    hitAdd(r, fn);
  }
  function panel(na) {
    const y0 = PANEL_Y, th = 15, tabs = [['MAP DATA', 'MAP'], ['LANDING', 'LDG'], ['ARPT SEL', 'ARPT'], ['STATUS', 'STAT']];
    rectf(0, y0, VW, VH, MC.bg);
    let selx = null;
    tabs.forEach(([label, id], i) => {
      const x = 2 + i * 68, on = V.tab === id, pts = [[x, y0 + th], [x + 6, y0 + 1], [x + 60, y0 + 1], [x + 66, y0 + th]], r = [x, y0, x + 66, y0 + th];
      poly(pts, on ? MC.bg : MC.tab_bg);
      poly(pts, on ? MC.sel : hov(r) ? MC.white : MC.key_frame, 0.9, false);
      keyText(r, on ? MC.sel : MC.white, label);
      if (on) selx = [x, x + 66];
      hitAdd(r, () => { V.tab = id; V.dd = null; });
    });
    const yt = y0 + th;
    if (selx) { line(0.5, yt, selx[0], yt, MC.key_frame, 0.9); line(selx[1], yt, 276, yt, MC.key_frame, 0.9); } else line(0.5, yt, 276, yt, MC.key_frame, 0.9);
    line(0.6, yt, 0.6, VH - 0.6, MC.key_frame, 0.9); line(0.6, VH - 0.6, VW - 0.6, VH - 0.6, MC.key_frame, 0.9); line(VW - 0.6, yt, VW - 0.6, VH - 0.6, MC.key_frame, 0.9);
    toggleKey([278, y0, 297, y0 + th], false, () => { V.panel = false; V.dd = null; });
    hitAdd([0, yt, VW, VH], () => { V.dd = null; });
    ({ ARPT: tabArpt, MAP: tabMap, LDG: tabLdg, STAT: tabStatus })[V.tab](na);
  }
  const inFpln = (icao) => !!icao && [C.fms.from, C.fms.dest, C.fms.altn].includes(icao);
  const dist = (lat1, lon1, lat2, lon2) => { const p = (lat2 - lat1) * D2R, l = (lon2 - lon1) * D2R * Math.cos((lat1 + lat2) / 2 * D2R); return 6371000 * Math.hypot(p, l); };
  const latlon = (lat, lon) => {
    const f = (v, n, h) => { const a = Math.abs(v), d = Math.floor(a); return String(d).padStart(n, '0') + '°' + ((a - d) * 60).toFixed(1).padStart(4, '0') + h; };
    return fin(lat) && fin(lon) ? f(lat, 2, lat >= 0 ? 'N' : 'S') + '/' + f(lon, 3, lon >= 0 ? 'E' : 'W') : '';
  };
  function codeOf(icao) {
    const m = catalogue[icao];
    if (V.amode === 'ICAO' || !m) return icao;
    return V.amode === 'IATA' ? m.iata || '---' : (m.city || m.name || icao).toUpperCase().slice(0, 9);
  }
  function tabArpt() {
    const y0 = PANEL_Y + 15, A = C.A, lk = C.S.locked, nav = C.nav;
    if (!V.asel) V.asel = aptIcao || (failed[C.want] ? C.want : null);
    const s = V.asel, fr = [4, y0 + 3, 84, y0 + 15];
    const openList = () => {
      const seen = new Set(), items = [];
      const add = (icao, lat, lon, tag) => {
        if (!icao || seen.has(icao)) return;
        seen.add(icao);
        const d = fin(lat) && fin(A.lat) ? dist(A.lat, A.lon, lat, lon) : null;
        items.push({ t: codeOf(icao), t2: tag || (d != null ? Math.round(d / NM) + 'NM' : ''), c: inFpln(icao) ? MC.green : MC.sel, fn: () => { V.asel = icao; load2(icao); } });
      };
      for (const [icao, tag] of [[C.fms.from, 'ORIG'], [C.fms.dest, 'DEST'], [C.fms.altn, 'ALTN']]) add(icao, null, null, tag);
      for (const a of nav.airports || []) add(a.idarpt, a.coordinates?.lat, a.coordinates?.lon);
      ddOpen('arpt', fr, items);
    };
    ddfield(fr, s ? codeOf(s) : '', V.dd?.kind === 'arpt', () => (lk ? message(LOCK_MSG) : openList()));
    [['ICAO', 'ICAO'], ['IATA', 'IATA'], ['CITY NAME', 'CITY']].forEach(([t, m], i) => radio(4, y0 + 25 + i * 10, t, V.amode === m, () => { V.amode = m; V.dd = null; }));
    if (s) {
      const m = catalogue[s] || {}, near = (nav.airports || []).find((a) => a.idarpt === s), lat = m.lat ?? near?.coordinates?.lat, lon = m.lon ?? near?.coordinates?.lon;
      [(m.city || m.name || '').toUpperCase().slice(0, 22), s + (m.iata ? '  ' + m.iata : ''), latlon(lat, lon)].forEach((l, i) => txtb(151 - tw(l) / 2, y0 + 10.5 + i * 9.5, inFpln(s) ? MC.green : MC.label, l));
      if (lk) txtb(151 - tw(LOCK_MSG) / 2, y0 + 41, MC.amber, LOCK_MSG);
      else if (failed[s]) txtb(151 - tw(why(s), TXT.small) / 2, y0 + 41, MC.amber, why(s), TXT.small);
      else if (fin(lat) && fin(A.lat) && dist(A.lat, A.lon, lat, lon) > 15 * NM && C.mode !== 'plan') txtb(151 - tw('SET PLAN MODE') / 2, y0 + 41, MC.white, 'SET PLAN MODE');
    }
    button([90, y0 + 49.5, 212, y0 + 61.5], 'DISPLAY AIRPORT', !!s && !lk, () => { V.manual = { icao: s, nearest: nav.airport }; V.showApt = s; if (s !== aptIcao) message('OANS ' + s); load(s, true); });
    line(218, y0 + 3, 218, VH - 3, MC.key_frame, 0.8);
    txtb(260 - tw('FMS AIRPORTS', TXT.small) / 2, y0 + 8.5, MC.white, 'FMS AIRPORTS', TXT.small);
    [[C.fms.from, 'ORIGIN'], [C.fms.dest, 'DEST'], [C.fms.altn, 'ALTN']].forEach(([icao, t], i) =>
      button([224, y0 + 10.5 + i * 12.5, 296, y0 + 21.5 + i * 12.5], icao || t, !!icao && !lk, () => { V.asel = icao; V.dd = null; load2(icao); }, icao && s === icao ? MC.label : MC.green));
  }
  // ARPT SEL info needs the airport's name / IATA / city: read it (worker, cached) without displaying it
  const load2 = (icao) => { if (!catalogue[icao] && /^[A-Z0-9]{3,7}$/.test(icao)) read(icao).then((d) => { const c = d.catalogue || {}; catalogue[icao] = { name: c.name, iata: c.iata, city: c.city, lat: c.coordinates?.lat, lon: c.coordinates?.lon }; revision++; }).catch(() => { revision++; }); };
  function mdItems(kind) {
    const G = C.G;
    if (!G) return [];
    G.md ||= {};
    if (G.md[kind]) return G.md[kind];
    let out = [];
    if (kind === 'RWY') out = G.ends.map((E) => ({ t: E.id, x: E.ox + E.ux * E.disp, y: E.oy + E.uy * E.disp, E }));
    else if (kind === 'TWY') { const seen = new Set(); for (const e of G.lbl) if (!seen.has(e.name)) { seen.add(e.name); out.push({ t: e.name, x: (e.x1 + e.x2) / 2, y: (e.y1 + e.y2) / 2 }); } out.sort((a, b) => a.t.localeCompare(b.t)); }
    else if (kind === 'STAND') out = G.standLbls.map((l) => ({ t: l.text, x: l.x, y: l.y })).sort((a, b) => a.t.localeCompare(b.t, undefined, { numeric: true }));
    return (G.md[kind] = out);
  }
  function tabMap() {
    const y0 = PANEL_Y + 15, lk = C.S.locked, items = mdItems(V.kind), fr = [4, y0 + 3, 84, y0 + 15];
    let s = V.msel;
    if (s && (s.kind !== V.kind || s.icao !== aptIcao)) s = null;
    ddfield(fr, s ? s.t.slice(0, 10) : '', V.dd?.kind === 'map', () => (lk ? message(LOCK_MSG) : ddOpen('map', fr, items.map((it) => ({ t: it.t, fn: () => { V.msel = { ...it, kind: V.kind, icao: aptIcao }; } })))));
    ['RWY', 'TWY', 'STAND', 'OTHER'].forEach((k, i) => radio(4, y0 + 24 + i * 10, k, V.kind === k, () => { V.kind = k; V.dd = null; }));
    const mk = marks(), find = (list) => (s ? list.findIndex((c) => (c[0] - s.x) ** 2 + (c[1] - s.y) ** 2 < 225) : -1);
    const ci = find(mk.crosses), fi = find(mk.flags);
    button([90, y0 + 3, 152, y0 + 15], ci >= 0 ? 'DEL CROSS' : 'ADD CROSS', !!s && !lk, () => (ci >= 0 ? mk.crosses.splice(ci, 1) : mk.crosses.push([s.x, s.y])));
    button([156, y0 + 3, 214, y0 + 15], fi >= 0 ? 'DEL FLAG' : 'ADD FLAG', !!s && !lk, () => (fi >= 0 ? mk.flags.splice(fi, 1) : mk.flags.push([s.x, s.y])));
    button([218, y0 + 3, 296, y0 + 15], 'LDG SHIFT', false);
    button([90, y0 + 19, 296, y0 + 31], 'CENTER MAP ON' + (s ? ' ' + s.t.slice(0, 12) : ''), !!s && !lk, () => { V.free = [s.x, s.y]; if (C.mode !== 'plan') message('SET PLAN MODE'); });
    if (lk) txtb(90, y0 + 43, MC.amber, LOCK_MSG);
    else if (s) {
      const E = s.E, segs = E ? [['RWY ', MC.white, 90], [E.id, MC.green], ['  TORA ', MC.white], [String(Math.round(E.len)), MC.green], ['M', MC.sel], ['  LDA ', MC.white], [String(Math.round(E.len - E.disp)), MC.green], ['M', MC.sel]]
        : [[V.kind + ' ', MC.white, 90], [s.t.slice(0, 30), MC.green]];
      segs.reduce((x, g) => txtb(g[2] ?? x, y0 + 43, g[1], g[0]), 90);
    }
  }
  function tabLdg() {
    const y0 = PANEL_Y + 15, S = C.S, E = S.E, lk = S.locked, fly = S.ui;
    button([6, y0 + 3, 78, y0 + 15], 'MODIFY RWY', fly && !!C.G && !lk, () => ddOpen('rwy', [6, y0 + 3, 120, y0 + 15], C.G.ends.map((q) => ({
      t: q.id, t2: Math.round(q.len - q.disp) + 'M', c: q === E ? MC.green : MC.sel,
      fn: () => { sel.runway = C.G.icao + q.id; sel.exit = ''; sel.manual = 0; sendBtv(); message('BTV RWY ' + q.id); } }))));
    txtb(112, y0 + 12.5, MC.white, 'LDG PERF CODE');
    const fr = [196, y0 + 3, 296, y0 + 15], code = (k) => k + '-' + COND[k];
    ddfield(fr, sel.cond ? code(sel.cond) : 'AUTO ' + (S.cond || 'DRY'), V.dd?.kind === 'cond', () => (lk ? message(LOCK_MSG) : ddOpen('cond', fr,
      [{ t: 'AUTO', t2: 'WX', fn: () => { sel.cond = 0; sendBtv(); } }, ...[6, 5, 4, 3, 2, 1].map((k) => ({ t: code(k), c: sel.cond === k ? MC.green : MC.sel, fn: () => { sel.cond = k; sendBtv(); } }))])));
    const yb = y0 + 31;
    if (!fly) { txtb(6, yb, MC.dis, 'BTV: SELECTION IN FLIGHT ONLY'); return; }
    if (!E) { txtb(6, yb, MC.amber, 'SELECT LANDING RUNWAY'); return; }
    txtb(txtb(6, yb, MC.white, 'RWY '), yb, MC.green, E.id);
    txtb(txtb(58, yb, MC.green, String(Math.round(E.len - E.disp))) + 3, yb, MC.sel, 'M');
    const b = S.b, ld = S.cond === 'DRY' ? b.rowDry : b.rowPri, lt = ld > 0 ? String(Math.round(ld - E.disp)) : '----';
    let xr = 296 - tw('M');
    txtb(xr, yb, MC.sel, 'M'); xr -= 3 + tw(lt); txtb(xr, yb, MC.green, lt); txtb(xr - 4 - tw('ROW LDG DIST:'), yb, MC.white, 'ROW LDG DIST:');
    const ye = y0 + 49, x = txtb(6, ye, MC.white, 'BTV EXIT AT'), r = [x + 5, ye - 9, x + 51, ye + 4];
    const val = S.manual ? String(Math.round(S.manual)) : S.exit ? String(Math.round(S.exit.dist)) : '----';
    rectf(...r, MC.bg); rect(...r, V.dd?.kind === 'stop' || hov(r) ? MC.sel : MC.key_frame, 0.9);
    txtb(r[2] - 3, ye, MC.sel, val, TXT.cap, true);
    const lda = Math.floor(E.len - E.disp), stops = [];
    for (let m = 300; m <= lda; m += 100) stops.push(m);
    hitAdd(r, () => (lk ? message(LOCK_MSG) : ddOpen('stop', r, stops.map((m) => ({ t: m + ' M', fn: () => {
      sel.runway = C.G.icao + E.id; sel.exit = ''; sel.manual = m; sendBtv(); message('BTV STOP DISTANCE ' + m + ' M'); } })))));
    txtb(txtb(r[2] + 3, ye, MC.sel, 'M') + 4, ye, MC.white, 'FROM THRESHOLD');
  }
  function tabStatus() {
    const y0 = PANEL_Y + 15, G = C.G, E = C.S.E;
    const src = (G?.src.match(/([^/\\]+)[/\\]Earth nav data/) || [])[1] || G?.src || '';
    const lines = [
      ['DATABASE', 'X-PLANE APT.DAT'],
      G || !failed[C.want] ? ['MAP DATA', G ? (src === 'Global Airports' ? 'X-PLANE GLOBAL AIRPORTS' : src.toUpperCase().slice(0, 30)) : 'NO AIRPORT']
        : ['MAP DATA', C.want + ': ' + why(C.want), MC.amber],
      ['TAXI NET', G && G.nNodes ? G.nNodes + ' NODES' : 'NONE'],
      ['BUILDINGS', G ? G.bldText : 'NONE'],
      ['BTV', 'A380X BCU  RWY ' + C.S.cond],
      ['EFIS', `${C.mode.toUpperCase()}${C.btv ? ' (BTV)' : ''}  ${fmt(C.rng)}NM  FMS ${C.fms.dest ? 'OK' : '-'}`],
      ['LDG CALC', E ? `RWY ${E.id} LDA ${Math.round(E.len - E.disp)}M  ${C.S.cond}` : 'NO RUNWAY'],
    ];
    lines.forEach(([k, v, col], i) => { const b = y0 + 9 + i * 8.1; txtb(6, b, MC.white, k, TXT.small); txtb(64, b, col || MC.green, v, TXT.small); });
    txtb(6, y0 + 9 + lines.length * 8.1, MC.grey, 'PROJECT XWB OANS  (C) OPENSTREETMAP CONTRIBUTORS', TXT.small);
  }
  function ctxOpen(mx, my, head = []) {
    const [wx, wy] = C.INV(mx, my), mk = marks(), items = [...head];
    for (const [list, t] of [[mk.crosses, 'DELETE CROSS'], [mk.flags, 'DELETE FLAG']]) {
      const i = list.findIndex((c) => { const [px, py] = C.XY(c[0], c[1]); return (px - mx) ** 2 + (py - my) ** 2 < 100; });
      if (i >= 0) items.push([t, true, () => list.splice(i, 1)]);
    }
    items.push(['ADD CROSS', true, () => mk.crosses.push([wx, wy])], ['ADD FLAG', true, () => mk.flags.push([wx, wy])],
      ['MAP DATA', true, () => { V.panel = true; V.tab = 'MAP'; }], ['ERASE ALL CROSSES', mk.crosses.length > 0, () => { mk.crosses.length = 0; }],
      ['ERASE ALL FLAGS', mk.flags.length > 0, () => { mk.flags.length = 0; }], ['CENTER ON ACFT', true, () => { V.free = null; V.planAcft = true; }]);
    const w = Math.max(tw('ERASE ALL CROSSES') + 12, ...items.map((it) => tw(it[0]) + 12)), h = items.length * 12.5 + 4;
    V.ctx = { x: clamp(mx, 2, VW - w - 2), y: clamp(my, 2, VH - h - 2), w, h, items };
  }
  function ctxDraw() {
    const m = V.ctx;
    if (!m) return;
    const r = [m.x, m.y, m.x + m.w, m.y + m.h];
    rectf(...r, MC.menu_bg); rect(...r, MC.key_frame, 0.9);
    hitAdd(r, () => {}, { keep: true });
    m.items.forEach((it, k) => {
      const ry = m.y + 2 + k * 12.5, rr = [m.x + 1, ry, m.x + m.w - 1, ry + 12.5];
      if (it[1] && hov(rr)) rectf(...rr, MC.menu_hi);
      text(m.x + 5, ry + (12.5 - FONT_H) / 2, it[1] ? MC.white : MC.dis, it[0]);
      if (it.sep) line(m.x + 3, ry + 12.5, m.x + m.w - 3, ry + 12.5, MC.key_frame, 0.8);
      if (it[1]) hitAdd(rr, () => { V.ctx = null; it[2](); }, { keep: true });
    });
  }
  function hoverExit() {   // XWB overlay: the exit under the cursor, white, with its distance
    if (!V.hover || V.ctx || !C.S.ui || C.S.locked) return;
    const h = hitAt(C.hit, V.mx, V.my);
    if (h?.exit && h.exit.x !== C.S.exit) {
      const x = h.exit.x;
      poly(h.exit.pts, MC.white, 1.8, false); rect(...h.exit.rect, MC.white, 0.9);
      const tip = `${x.name} ${Math.round(x.dist)}M${x.too_short ? ' TOO SHORT' : h.exit.i === C.S.recIdx ? ' RECOMMENDED' : ''}`;
      boxText(clamp(V.mx + 10, 2, VW - tw(tip) - 6), V.my + 10, tip, MC.white, MC.key_frame);
    } else if (h?.qfu && h.qfu !== C.S.E) poly(h.poly, MC.white, 0.9);
  }
  function inPoly(pts, x, y) {
    let sgn = 0;
    for (let i = 0; i < pts.length; i++) {
      const a = pts[i], b = pts[(i + 1) % pts.length], c = (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]);
      if (c !== 0) { const s = c > 0 ? 1 : -1; if (!sgn) sgn = s; else if (s !== sgn) return false; }
    }
    return true;
  }
  function hitAt(list, x, y, uiOnly) {
    if (!list || x == null) return null;
    for (let i = list.length - 1; i >= 0; i--) { const h = list[i]; if ((!uiOnly || h.ui) && ((h.r && inRect(h.r, x, y)) || (h.poly && inPoly(h.poly, x, y)))) return h; }
    return null;
  }

  // ---- input (XWB NDUI.pre_input / input), from the bridge's DOM events ----
  const toUnits = (e) => [e.clientX / PX, (e.clientY - OY) / PX];
  function onDown(e) {
    const [x, y] = toUnits(e);
    V.press = { x, y, lx: x, ly: y, drag: 0, ui: !!hitAt(hits, x, y, true) };
    revision++;
  }
  function onMove(e) {
    const [x, y] = toUnits(e);
    V.mx = x; V.my = y; V.hover = true;
    const p = V.press;
    if (p) {
      const dx = x - p.lx, dy = y - p.ly;
      p.lx = x; p.ly = y; p.drag += Math.abs(dx) + Math.abs(dy);
      if (!p.ui && C && C.mode === 'plan' && C.G && p.drag >= 6) {   // drag = pan, PLAN only
        const X = dx / C.sc, Y = -dy / C.sc, ox = X * C.hc + Y * C.hs, oy = -X * C.hs + Y * C.hc;
        V.free = [C.wcx - ox, C.wcy - oy]; C.wcx = V.free[0]; C.wcy = V.free[1];
      }
    }
    revision++;
  }
  function onUp(e) {
    const p = V.press;
    V.press = null; revision++;
    if (!p || p.drag >= 6 || !C) return;
    const [mx, my] = toUnits(e), h = hitAt(hits, mx, my), S = C.S;
    if (h && !h.keep) V.ctx = null;
    if (h?.ui) h.fn(mx, my);
    else if (h?.exit) {
      V.ctx = null; V.dd = null;
      if (S.locked) message(LOCK_MSG);
      else if (S.ui) {
        const x = h.exit.x, E = S.E;
        const it = x === S.exit && !S.manual
          ? ['UNSET BTV EXIT', true, () => { sel.runway = C.G.icao + E.id; sel.exit = ''; sel.manual = 0; sendBtv(); message('BTV EXIT ' + x.name + ' UNSET'); }]
          : [x.too_short ? 'SET BTV EXIT (TOO SHORT)' : 'SET BTV EXIT', !x.too_short, () => { sel.runway = C.G.icao + E.id; sel.exit = x.name; sel.manual = 0; sendBtv(); message(`BTV EXIT ${x.name}  ${Math.round(x.dist)} M`); }];
        const dec = ['DECLUTTER RWY', false, null]; dec.sep = true;
        ctxOpen(mx, my, [it, dec]);
      }
    } else if (h?.qfu) {
      V.ctx = null; V.dd = null;
      if (S.locked) message(LOCK_MSG);
      else if (!S.ui) message('BTV: RWY SELECTION IN FLIGHT');
      else if (S.E !== h.qfu) { sel.runway = C.G.icao + h.qfu.id; sel.exit = ''; sel.manual = 0; sendBtv(); message('BTV RWY ' + h.qfu.id); }
    } else {
      const had = !!(V.ctx || V.dd);
      V.ctx = null; V.dd = null;
      if (!had && C.INV) {
        const now = performance.now(), lt = V.lastTap;
        if (lt && now - lt[0] < 500 && Math.abs(mx - lt[1]) < 8 && Math.abs(my - lt[2]) < 8) { V.lastTap = null; ctxOpen(mx, my); }
        else V.lastTap = [now, mx, my];
      }
    }
  }

  // The nearest airport; when that has no runway (a heliport, a seaplane base) the nearest of the others within 20 NM
  function nearest(nav, A) {
    const none = (icao) => failed[icao]?.message.startsWith('runway');
    if (!none(nav.airport) || !A.ok) return nav.airport;
    let best = nav.airport, least = 20 * NM;
    for (const { idarpt, coordinates: at } of nav.airports || []) {
      const d = none(idarpt) ? Infinity : dist(A.lat, A.lon, at?.lat, at?.lon);
      if (d < least) { best = idarpt; least = d; }
    }
    return best;
  }

  // ---- frame ----
  // The map is opaque and covers the whole page. FlyByWire's own airport map below it (four canvases of several thousand
  // pixels) would still be painted into every picture, so the covered page is not painted meanwhile. Only once the map
  // is filled: if it fails before, FlyByWire's map stays in view.
  let covered = false;
  function cover(on) {
    if (covered === on) return;
    covered = on;
    for (const e of document.body.children) if (e !== canvas) e.style.visibility = on ? 'hidden' : '';
  }
  // Nor do its canvases keep their memory: one pixel per metre of the airport, some 100 MB each at a large one. They get their
  // size again with every airport that FlyByWire's map loads, hence at every frame while it is covered.
  const sizes = new Map();
  function release(map) {
    for (const ref of map?.layerCanvasRefs || []) {
      const c = ref.instance;
      if (c && c.width && c.height) { sizes.set(c, [c.width, c.height]); c.width = c.height = 0; }
    }
  }
  function restore(map) {
    if (!sizes.size) return;
    for (const [c, [w, h]] of sizes) if (!c.width) { c.width = w; c.height = h; }
    sizes.clear();
    if (map) map.lastLayerDrawnIndex = map.lastFeatureDrawnIndex = 0;   // it paints them again, some features a frame
  }
  function attach() {
    if (canvas?.isConnected) return true;
    const host = document.getElementById('ND_CONTENT') || document.body;
    if (!host) return false;
    dpr = window.devicePixelRatio || 1;
    canvas = document.createElement('canvas');
    canvas.width = Math.round(768 * dpr); canvas.height = Math.round(1024 * dpr);
    Object.assign(canvas.style, { position: 'fixed', left: '0px', top: '0px', width: '768px', height: '1024px', zIndex: 1000, display: 'none' });
    canvas.dataset.a380xOansXwb = '1';
    canvas.addEventListener('mousedown', onDown); canvas.addEventListener('mousemove', onMove); canvas.addEventListener('mouseup', onUp);
    document.body.appendChild(canvas);
    ctx = canvas.getContext('2d');
    drawn = '';
    return true;
  }
  function frame(state) {
    const nav = state.nav || {}, ctl = nav.controls?.[side] || {};
    const show = !!state.ok && ctl.range === 0 && ctl.powered !== false && (state.values?.['a380x/xp12/du/' + (side ? 'first_officer' : 'captain') + '_nd'] ?? 1) > 0;
    if (!show) { if (canvas && canvas.style.display !== 'none') { canvas.style.display = 'none'; cover(false); shot++; } return; }
    if (!attach()) return;
    if (canvas.style.display === 'none') { canvas.style.display = ''; drawn = ''; }
    const b = nav.btv || {};
    if (fin(b.clear) && b.clear !== clearSeen) { if (clearSeen !== null) { sel.runway = sel.exit = ''; sel.manual = 0; } clearSeen = b.clear; }
    const pv = nd.instrument?.controlPanelVisible?.get?.();   // the KCCU / bridge panel toggle (pointer type 5)
    if (panelSeen !== null && pv !== panelSeen) { V.panel = !V.panel; V.dd = null; revision++; }
    panelSeen = pv;
    // airport: DISPLAY AIRPORT (until the nearest airport changes), else the nearest, else the FMS destination in flight
    if (V.manual && V.manual.nearest !== nav.airport) V.manual = null;
    const A = own(state), want = V.manual?.icao || nearest(nav, A) || (b.air ? nav.fms?.dest : '') || aptIcao;
    load(want);
    const S = btvState(state);
    V.crew = window.__a380NdMessages?.lines(state) || [];
    const stamp = JSON.stringify([aptIcao, want, loading, A.ok, A.lat?.toFixed(7), A.lon?.toFixed(7), A.psi.toFixed(1), A.mag.toFixed(1), Math.round(A.gs || 0), Math.round(A.tas || 0),
      Math.round(A.windDir || 0), Math.round(A.windSpeed || 0), ctl.mode, ctl.zoom, b, nav.fms, V.panel, V.tab, V.amode, V.kind, V.free, V.planAcft,
      V.asel, V.msel?.t, !!V.dd, V.dd?.scroll, !!V.ctx, V.mx, V.my, V.msg && performance.now() - V.msgT < 4000, revision, sel, V.crew]);
    if (stamp === drawn && !(V.rdisp && V.rdisp !== RANGES[clamp(ctl.zoom | 0, 0, 4)])) return;
    drawn = stamp; shot++;
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.fillStyle = MC.bg; ctx.fillRect(0, 0, canvas.width, canvas.height);
    cover(true);
    screenT();
    ctx.textAlign = 'left';
    const fms = { from: nav.fms?.from || '', dest: nav.fms?.dest || '', altn: nav.fms?.altn || '' };
    if (!apt || aptIcao !== want || !A.ok) {   // XWB NDUI.noapt
      C = { A, S, G: null, want, fms, nav, hit: [], placed: [], mode: ctl.mode === 3 ? 'arc' : ctl.mode === 4 ? 'plan' : 'rose', rng: RANGES[clamp(ctl.zoom | 0, 0, 4)], hdr: [] };
      mask();
      header(true);
      const na = !A.ok ? 'MAP NOT AVAIL' : null;
      if (na || loading) { const t = na || 'ARPT MAP LOADING'; text(VW / 2 - tw(t) / 2, VH / 2 - FONT_H / 2, na ? MC.red : MC.white, t); }
      else {
        text(VW / 2 - tw('OANS') / 2, 120, MC.white, 'OANS'); text(VW / 2 - tw('NO AIRPORT DISPLAYED') / 2, 138, MC.white, 'NO AIRPORT DISPLAYED');
        if (failed[want]) {
          [want + ' MAP NOT AVAIL', why(want)].forEach((t, i) => text(VW / 2 - tw(t) / 2, 160 + 12 * i, MC.amber, t));
          if (!/^(missing|runway|large)/.test(failed[want].message)) {
            if (offered !== failed[want]) { offered = failed[want]; V.asel = want; }   // the key is for this airport, until another one is chosen
            if (V.asel === want) text(VW / 2 - tw('DISPLAY AIRPORT TRIES AGAIN') / 2, 190, MC.white, 'DISPLAY AIRPORT TRIES AGAIN');
          }
        }
        if (!V.panelAuto) { V.panel = true; V.tab = 'ARPT'; V.panelAuto = true; }
      }
      if (!na) { if (V.panel) panel(true); else toggleKey([267.4, 357.5, 288.3, 374.7], true, () => { V.panel = true; }); ddDraw(); ctxDraw(); }
      V.ctx = null; hits = C.hit;
      return;
    }
    C = view(state, A, S);
    C.fms = fms; C.nav = nav; C.want = want;
    surfaces();
    C.hdr = headerLines();
    C.placed.push([0, 0, 84, HDR[0] + 2.3]);
    if (C.hdr.length) C.hdr.forEach((segs, i) => C.placed.push([0, HDR[i + 1] - 10.3, segsEnd(segs) + 2, HDR[i + 1] + 2.3]));
    else C.placed.push([0, HDR[1] - 10.3, 48, HDR[1] + 2.3]);
    const [city, codes] = aptTexts(C.G);
    C.placed.push([297 - Math.max(tw(city), tw(codes)) - 2, 0, VW, HDR[1] + 2.3]);
    if (C.btvTop) { const w = tw(C.btvTop); C.placed.push([150 - w / 2 - 2, HDR[1] - 10.3, 150 + w / 2 + 2, HDR[1] + 2.3]); }
    C.placed.push([0, lay()[3], VW, VH]);
    labels();
    notches(C.mode === 'plan', false);
    compass();
    const [px, py] = C.XY(C.acx, C.acy);
    if (px > -20 && px < VW + 20 && py > -20 && py < VH + 20) plane(px, py, (A.psi - C.hv) * D2R);
    notches(C.mode === 'plan', true);
    mask();
    header(false);
    if (V.panel) panel(false); else toggleKey([267.4, 357.5, 288.3, 374.7], true, () => { V.panel = true; });
    onLabel();
    ddDraw();
    hoverExit();
    ctxDraw();
    hits = C.hit;
  }
  // the page is 1024 high, XWB's ND 380 units (972.8 px): black above and below
  const mask = () => { rectf(0, -OY / PX - 1, VW, 0, MC.bg); rectf(0, VH, VW, VH + OY / PX + 1, MC.bg); };

  const onUpdate = nd.onUpdate;
  nd.onUpdate = function (b, owner) {
    const result = onUpdate.call(this, b, owner);
    // FlyByWire's map (it has the runway advisory) waits for an airport that failed: free for the next one when another is
    // the nearest, or once more the same one when that was read after all
    const below = waits && (waits !== base.state?.nav?.airport || !failed[waits]) ? owner?.oansRef?.instance : null;
    if (below) { const icao = failed[waits] ? '' : waits; waits = ''; below.loadAirportMap(icao); }
    if (owner?.bus && bus !== owner.bus) { bus = owner.bus; bus.on?.('oans_center_on_acft', () => { V.free = null; V.planAcft = true; revision++; }); }
    const map = owner?.oansRef?.instance;
    try { frame(base.state || {}); } catch (error) { console.error('OANS XWB', error); if (!covered) restore(map); }
    if (covered) release(map);
    return result;
  };
  const needsSnapshot = nd.needsSnapshot;
  nd.needsSnapshot = () => {
    const changed = needsSnapshot.call(nd), moved = shot !== captured;
    captured = shot;
    return changed || moved;
  };
  window.__a380NdOansXwb = { get view() { return V; }, get airport() { return apt; }, get C() { return C; }, frame, prepare, project };
})();
