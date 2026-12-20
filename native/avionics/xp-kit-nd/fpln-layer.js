// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-FPLN v1 - flight plan, constraints, option symbols and the waypoints of the vertical display for the
// FlyByWire ND page (docs/ND_TERRAIN.md "Flight plan and options"). Loaded after native-bridge.js and the other layers.
// In MSFS the FMS publishes what the map and the VD draw (fmgc/src/efis EfisVectors.ts, EfisSymbols.ts,
// FlightManagementComputer.ts updateVerticalPath). Here the plugin sends the plan (state.nav, a380x_xpkit_nd_data.inc)
// and this layer does what those files do with it:
//  - vectors: the plan solid green while NAV (or LOC) flies it, dashed in HDG / TRACK; the temporary plan - a DIR TO
//    before the insertion - dashed yellow; the missed approach cyan; RF / AF arcs and holds;
//  - symbols: the waypoints from the FROM waypoint on, the constraint circles, the CSTR texts, both runways, the pseudo
//    waypoints, the option symbols (WPT / VOR.D / NDB, ARPT);
//  - vertical display: the vertical path, waypoints with their constraints, runway, DECEL and speed changes.
// It replaces the 'symbols', 'vectorsActive' and 'vectorsDashed' messages of native-bridge.js, fmgc-pwp-layer.js and
// fmgc-offset-layer.js. Without state.nav.fm (an older plugin) those pass as before and the VD has no path.
(() => {
  const base = window.__a380xTrial, nd = window.__a380Nd;
  if (!base || !nd) return;
  const side = new URLSearchParams(location.search).get('index') === '2' ? 1 : 0;
  // NdSymbolTypeFlags, NdPwpSymbolTypeFlags and EfisNdMode (fbw-common NavigationDisplay.ts)
  const T = { WAYPOINT: 8, AIRPORT: 16, RUNWAY: 32, ACTIVE: 128, OPTION: 256, CONSTRAINT: 1024, PLAN: 4096,
    LEFT: 8192, RIGHT: 16384, AMBER: 65536, MAGENTA: 131072 };
  const PWP_ON_VD = 2 | 8, ARC = 3, CSTR = 1;
  const RANGE = [0, 10, 20, 40, 80, 160, 320, 640];      // NM per range index, 0 = ZOOM
  const MAX_OPTIONS = 106;                               // EfisSymbols.ts: 640 words, 6 per symbol
  const REPLACED = new Set(['symbols', 'vectorsActive', 'vectorsDashed']);
  const VD_SYMBOLS = 'vdSymbols_' + (side ? 'R' : 'L');
  const CHECK_MS = 100, SETTLE_MS = 1500;
  let sent = {}, lastKey = '', checkedAt = -Infinity, settleUntil = -Infinity, revision = 0, capturedRevision = 0;
  const finite = (value) => typeof value === 'number' && Number.isFinite(value);
  const list = (value) => (Array.isArray(value) ? value : []);

  /* ---- lateral path ---- */
  const point = (p) => ({ lat: p[0], long: p[1] });
  const line = (a, b) => ({ type: 0, startPoint: point(a), endPoint: point(b) });
  const arc = (a, b, centre, sweepAngle) => ({ type: 1, startPoint: point(a), endPoint: point(b), centrePoint: point(centre), sweepAngle });
  const RAD = Math.PI / 180, EARTH_NM = 3440.065;
  function destination(p, bearing, nm) {
    const d = nm / EARTH_NM, b = bearing * RAD, lat = p[0] * RAD;
    const lat2 = Math.asin(Math.sin(lat) * Math.cos(d) + Math.cos(lat) * Math.sin(d) * Math.cos(b));
    const dLon = Math.atan2(Math.sin(b) * Math.sin(d) * Math.cos(lat), Math.cos(d) - Math.sin(lat) * Math.sin(lat2));
    return [lat2 / RAD, ((p[1] + dLon / RAD + 540) % 360) - 180];
  }
  function racetrack([lat, lon, legNm, radius], [inbound, turn]) {
    const fix = [lat, lon], abeam = inbound + 90 * turn, start = destination(fix, inbound + 180, legNm);
    const out = [destination(fix, abeam, 2 * radius), destination(start, abeam, 2 * radius)];
    return [line(start, fix), arc(fix, out[0], destination(fix, abeam, radius), 180 * turn),
      line(out[0], out[1]), arc(out[1], start, destination(start, abeam, radius), 180 * turn)];
  }
  function vectors(route, missedShown) {
    const path = [], original = [], missed = [], active = route.find((p) => p.active);
    for (const p of route) {
      if (p.f || (p.m && !missedShown)) continue;
      const to = p.m ? missed : path, end = [p.lat, p.lon];
      if (Array.isArray(p.ofs) && p.ofs.length >= 2) {   // OFFSET: the flown path solid, the plan dashed
        for (let i = 1; i < p.ofs.length; i++) to.push(line(p.ofs[i - 1], p.ofs[i]));
        original.push(line(p.start, end));
      } else if (p.start || p.line) to.push(line(p.start || p.line, end));
      else if (p.arc) to.push(arc(p.arc, end, p.arc.slice(2), p.arc[4]));
      else if (p.hold && p.rev && p.e <= (active ? active.e : -1) + 1) to.push(...racetrack(p.hold, p.rev));
    }
    return { path, original, missed };
  }

  /* ---- symbols ---- */
  const key = (ident, lat, lon) => [ident, lat.toFixed(3), lon.toFixed(3)].join('|');
  // The airport or runway leg of a plan is drawn by the symbol of nav.ends there.
  const isEnd = (p, ends) => p.w && ends.some((e) => Math.abs(e.lat - p.lat) < 0.1 && Math.abs(e.lon - p.lon) < 0.2);
  function constraintTexts(p, fm) {
    const texts = [], [desc, first, second, kind] = p.alt || [];
    const alt = (ft, prefix = '') => prefix + ((kind === 2 ? fm.tl && Math.round(ft / 100) * 100 >= fm.tl : fm.ta && ft >= fm.ta)
      ? 'FL' + Math.round(ft / 100) : String(Math.round(ft)));
    if (desc && !p.xa) {
      if ('@GIX'.includes(desc) && finite(first)) texts.push(alt(first));
      else if ('+HJV'.includes(desc) && finite(first)) texts.push(alt(first, '+'));
      else if ('-Y'.includes(desc) && finite(first)) texts.push(alt(first, '-'));
      else if (desc === 'B' && finite(first) && finite(second)) texts.push(alt(first, '-'), alt(second, '+'));
      else if (desc === 'C' && finite(second)) texts.push(alt(second, '+'));
    }
    if (finite(p.spd)) texts.push(Math.floor(p.spd) + 'KT');
    return texts;
  }
  // The waypoints of a plan, nearest last (painted on top). predictions: only for the active plan.
  function planSymbols(route, nav, range, cstr, predictions) {
    const fm = nav.fm, out = [], isActivePlan = !!predictions, active = route.find((p) => p.active);
    const phase = (p) => (fm.phase <= 2 && p.alt[3] === 1) || (fm.phase >= 3 && fm.phase <= 5 && p.alt[3] === 2);
    let circles = 0;
    for (const p of route) {
      const behind = active ? p.e < active.e : !!p.f;
      if (isEnd(p, list(nav.ends)) || (p.m && !fm.missed) || (p.t && range >= 160 && !p.active)) continue;
      const symbol = { databaseId: 'fms-' + (isActivePlan ? '' : 't') + p.e, ident: p.ident, location: { lat: p.lat, long: p.lon }, type: T.PLAN };
      const predicted = isActivePlan ? predictions.get(p.e) : undefined;
      if (p.active && isActivePlan) symbol.type |= T.ACTIVE;
      else if (p.rev && active && p.e > active.e + 1 && range <= 80) {
        symbol.type |= p.rev[1] < 0 ? T.LEFT : T.RIGHT;
        symbol.direction = p.rev[0];
      }
      if (isActivePlan && fm.nav && !behind && p.alt && !p.xa && phase(p) && circles < 2 && (fm.man || p.active)) {
        circles++;
        symbol.type |= T.CONSTRAINT | (fm.man && predicted ? (predicted[3] ? T.MAGENTA : T.AMBER) : 0);
      }
      if (cstr && !behind) {
        const texts = constraintTexts(p, fm);
        if (texts.length) symbol.constraints = texts;
      }
      out.push(symbol);
    }
    return out.reverse();
  }
  function symbols(nav, range, filter, predictions) {
    const merged = new Map();
    const add = (symbol) => {   // one symbol per place: a second one would get a second label (layoutNdLabels)
      const k = key(symbol.ident, symbol.location.lat, symbol.location.long), old = merged.get(k);
      if (!old) { merged.set(k, symbol); return; }
      const { type, constraints } = old;
      merged.delete(k);
      merged.set(k, Object.assign(old, symbol, { type: type | symbol.type }, symbol.constraints || !constraints ? {} : { constraints }));
    };
    planSymbols(list(nav.tmpy), nav, range, filter & CSTR, null).forEach(add);
    planSymbols(list(nav.route), nav, range, filter & CSTR, predictions).forEach(add);
    for (const e of list(nav.ends)) {
      add(e.rwy ? { databaseId: 'fms-rwy-' + e.d, ident: e.ident, location: { lat: e.lat, long: e.lon }, direction: e.brg, length: e.len, type: T.RUNWAY }
        : { databaseId: 'fms-apt-' + e.d, ident: e.ident, location: { lat: e.lat, long: e.lon }, type: T.AIRPORT | T.PLAN });
    }
    const pseudo = window.__a380NdPwp ? window.__a380NdPwp.symbols(list(nav.pseudo)) : [];
    const options = [];
    for (const [ident, lat, lon, type] of list(nav.opt?.[side])) {
      if (options.length >= MAX_OPTIONS) break;
      if (!merged.has(key(ident, lat, lon))) options.push({ databaseId: 'opt-' + ident + type, ident, location: { lat, long: lon }, type: type | T.OPTION });
    }
    return [...options, ...merged.values(), ...pseudo];
  }

  /* ---- vertical display ---- */
  const altitudeAt = (path, nm) => {
    for (let i = 1; i < path.length; i++) {
      const [d0, a0] = path[i - 1], [d1, a1] = path[i];
      if (nm <= d1) return d1 > d0 ? a0 + (a1 - a0) * Math.max(0, nm - d0) / (d1 - d0) : a1;
    }
    return undefined;
  };
  // The bundle fits the altitude scale to the path up to its first point beyond 1.2 times the VD range: put one there.
  function verticalPath(path, vdRange) {
    const end = vdRange * 1.2 + 0.1, altitude = altitudeAt(path, end), out = [];
    for (const [d, a] of path) {
      if (altitude !== undefined && d > end && (!out.length || out[out.length - 1].distanceFromAircraft < end))
        out.push({ distanceFromAircraft: end, altitude });
      out.push({ distanceFromAircraft: d, altitude: a });
    }
    return out;
  }
  function verticalSymbols(nav, predictions) {
    const out = [], path = list(nav.vdProfile);
    for (const p of list(nav.route)) {
      const predicted = predictions.get(p.e);
      if (p.f || p.m || !predicted || !(predicted[1] > 0)) continue;
      if (isEnd(p, list(nav.ends).filter((e) => e.d === 1 && e.dist > 0))) continue;
      const symbol = { databaseId: 'fms-' + p.e, ident: p.ident, location: { lat: p.lat, long: p.lon }, type: T.PLAN | (p.active ? T.ACTIVE : 0),
        distanceFromAirplane: predicted[1], predictedAltitude: predicted[2] || 1, isAltitudeConstraintMet: !!predicted[3] };
      if (p.alt) symbol.altConstraint = { altitudeDescriptor: { G: '@', H: '+' }[p.alt[0]] || p.alt[0],
        altitude1: p.alt[1] ?? undefined, altitude2: p.alt[2] ?? undefined };
      out.push(symbol);
    }
    out.reverse();
    const to = list(nav.ends).find((e) => e.d === 1);
    if (to && finite(to.dist) && to.dist > 0) out.push({ databaseId: 'fms-dest', ident: to.ident, location: { lat: to.lat, long: to.lon },
      direction: to.brg, length: to.len, type: to.rwy ? T.RUNWAY : T.AIRPORT | T.PLAN, distanceFromAirplane: to.dist, predictedAltitude: to.elev || 1 });
    if (window.__a380NdPwp) for (const symbol of window.__a380NdPwp.symbols(list(nav.pseudo))) {
      if (!(symbol.typePwp & PWP_ON_VD) || !finite(symbol.distanceFromAirplane)) continue;
      if (!finite(symbol.predictedAltitude)) symbol.predictedAltitude = altitudeAt(path, symbol.distanceFromAirplane);
      if (symbol.predictedAltitude) out.push(symbol);
    }
    return out;
  }

  /* ---- messages ---- */
  function emit(bus, topic, data, force) {
    const stamp = JSON.stringify(data);
    if (stamp === sent[topic] && !force) return;
    sent[topic] = stamp;
    revision++;
    bus.send(topic, data);
  }
  function publish(bus, nav) {
    const c = nav.controls?.[side] || {}, mode = c.mode ?? ARC, range = RANGE[c.range] || 0, filter = c.option | 0;
    const now = performance.now();
    const state = JSON.stringify([mode, range, filter, nav.fm, nav.to, nav.tmpy?.length, list(nav.route).length, nav.offset]);
    if (state !== lastKey) { lastKey = state; settleUntil = now + SETTLE_MS; }
    else if (now - checkedAt < CHECK_MS) return;
    checkedAt = now;
    const v = vectors(list(nav.route), nav.fm.missed), t = vectors(list(nav.tmpy), true);
    // null: the bundle draws its track line instead of a path (HDG / TRACK)
    emit(bus, 'vectorsActive', nav.fm.solid ? v.path : null);
    emit(bus, 'vectorsDashed', nav.fm.solid ? v.original : [...v.path, ...v.original]);
    emit(bus, 'vectorsMissed', v.missed);
    emit(bus, 'vectorsTemporary', [...t.path, ...t.missed]);
    if (nav.pred === null) return;                        // the predictions of a new plan come with the next frame
    const predictions = new Map(list(nav.pred).map((p) => [p[0], p]));
    emit(bus, 'symbols', symbols(nav, range, filter, predictions));
    // The VD's canvas is only painted by these topics, also after a new range or mode (the map hides for a moment first).
    const vdRange = mode === ARC ? Math.max(10, Math.min(range, 160)) : Math.max(5, Math.min(range / 2, 160)), repaint = now < settleUntil;
    emit(bus, 'a32nx_fms_vertical_target_profile', verticalPath(list(nav.vdProfile), vdRange), repaint);
    emit(bus, 'a32nx_fms_vertical_actual_profile', verticalPath(list(nav.vdActual), vdRange), repaint);
    emit(bus, VD_SYMBOLS, verticalSymbols(nav, predictions), repaint);
  }

  // The LS idents of ROSE LS (receivers 3 and 4: MMR 1 and 2); native-bridge.js knows only 1 and 2.
  const host = window.__xphfbw, apply = base.apply;
  if (host && typeof host.setString === 'function' && typeof apply === 'function') {
    base.apply = (state) => {
      apply(state);
      for (const name of ['NAV IDENT:3', 'NAV IDENT:4']) host.setString(name, String(state?.strings?.[name] ?? ''));
    };
  }

  const onUpdate = nd.onUpdate;
  nd.onUpdate = function (bus, owner) {
    const nav = base.state?.nav;
    if (!nav?.fm) { sent = {}; lastKey = ''; return onUpdate.call(this, bus, owner); }
    const own = Object.prototype.hasOwnProperty.call(bus, 'send'), send = bus.send;
    bus.send = function (topic, ...rest) { return REPLACED.has(topic) ? undefined : send.call(this, topic, ...rest); };
    try {
      return onUpdate.call(this, bus, owner);
    } finally {
      if (own) bus.send = send; else delete bus.send;
      try { publish(bus, nav); } catch (error) { console.error('A380X ND flight plan: ' + error); }
    }
  };
  const needsSnapshot = nd.needsSnapshot;
  nd.needsSnapshot = () => {
    const changed = needsSnapshot.call(nd), moved = revision !== capturedRevision;
    capturedRevision = revision;
    return changed || moved;
  };
  window.__a380NdFpln = { vectors, symbols, verticalSymbols, verticalPath, get revision() { return revision; } };
})();
