// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-TRAFFIC v1 - TCAS for the FlyByWire ND page (docs/ND_TERRAIN.md "Traffic"). Loaded after native-bridge.js.
// The plugin sends state.nav.tcas (a380x_tcas.inc): the messages TCAS STBY / TA ONLY / TCAS and, once a second, the
// aircraft to draw as [slot, latitude, longitude, hundreds of feet, feet per minute, level], the most dangerous one last.
//  - ARC and ROSE NAV: FlyByWire's map draws them.
//  - ROSE LS and ROSE VOR: FlyByWire hides its map there and the traffic with it, the A380 shows traffic in every ROSE mode.
//    The same symbols are drawn here, on a canvas that is only there while something is on it.
//  - PLAN and the airport map (range ZOOM) show no traffic.
// native-bridge.js knows no traffic: it holds the ND in TCAS STBY and clears the list; both are replaced here. Without
// state.nav.tcas (an older plugin) the page stays as it was.
(() => {
  const base = window.__a380xTrial, nd = window.__a380Nd;
  if (!base || !nd) return;
  const side = new URLSearchParams(location.search).get('index') === '2' ? 1 : 0;
  const TA = 2;                // from this level on also with TRAF off (EFIS control panel), and at the edge when beyond it
  const D2R = Math.PI / 180;
  // ROSE in FlyByWire's CanvasMap.tsx: the limits of the traffic around the aircraft, and the map's outline on the page
  const LIMITS = [[-340, -227], [-103, -227], [-50, -244], [0, -250], [50, -244], [103, -227], [340, -227], [340, 180], [267, 180],
    [210, 241], [210, 383], [-210, 383], [-210, 300], [-264, 241], [-340, 241], [-340, -227]];
  const OUTLINE = 'M45,155 L282,155 a250,250 0 0 1 204,0 L723,155 L723,562 L648,562 L591,625 L591,768 L174,768 L174,683 L122,625 L45,625 L45,155';
  const COLOUR = ['#fff', '#fff', '#e38c56', '#ff0000'];
  let key = '', shown = 0, pictures = 0, canvas = null, context = null, scale = 1, drawn = '[]';

  const apply = base.apply;
  base.apply = (state) => {
    apply(state);
    const tcas = state?.nav?.tcas;
    if (!tcas) return;
    base.vars.set('L:A32NX_TCAS_MODE', tcas.mode);
    base.vars.set('L:A32NX_TCAS_TA_ONLY', tcas.ta);
    base.vars.set('L:A32NX_TCAS_FAULT', tcas.fault);
  };

  function traffic(tcas) {
    const all = !!tcas.on?.[side];
    return (Array.isArray(tcas.list) ? tcas.list : []).filter((t) => all || t[5] >= TA).map(([id, lat, lon, relative, speed, level]) =>
      ({ ID: String(id), lat, lon, relativeAlt: relative, vertSpeed: speed, intrusionLevel: level }));
  }

  // ---- ROSE LS and ROSE VOR ----
  function view(state) {       // where this ND is, what is up (true) and its pixels per NM; null: not such a rose, or no map
    const nav = state.nav || {}, c = nav.controls?.[side] || {}, ad = (n) => state.values?.['a380x/xp12/adirs/' + n];
    if (!state.ok || !(c.mode === 0 || c.mode === 1) || !(c.range > 0) || !nav.positionValid) return null;
    const ir = 'ir' + ((ad(side ? 'first_officer_ir_source' : 'captain_ir_source') ?? side) + 1);
    if (ad(ir + '_nav_valid') !== 1 || ad(ir + '_heading_valid') !== 1) return null;
    return { lat: ad(ir + '_latitude_deg'), lon: ad(ir + '_longitude_deg'), up: ad(ir + '_heading_deg') + nav.magVar, scale: 100 / 2 ** c.range };
  }
  function place(from, to) {   // right and down of the aircraft symbol, along the great circle as on FlyByWire's map
    const a = from.lat * D2R, b = to.lat * D2R, l = (to.lon - from.lon) * D2R;
    const h = Math.sin((b - a) / 2) ** 2 + Math.cos(a) * Math.cos(b) * Math.sin(l / 2) ** 2;
    const r = 2 * 3440.065 * Math.asin(Math.min(1, Math.sqrt(h))) * from.scale;
    const t = Math.atan2(Math.sin(l) * Math.cos(b), Math.cos(a) * Math.sin(b) - Math.sin(a) * Math.cos(b) * Math.cos(l)) - from.up * D2R;
    return [r * Math.sin(t), -r * Math.cos(t)];
  }
  function reach(x, y) {       // how far the limits are on the way to a place: less than 1 = it is beyond them
    for (let i = 0; i + 1 < LIMITS.length; i++) {
      const [ax, ay] = LIMITS[i], ex = LIMITS[i + 1][0] - ax, ey = LIMITS[i + 1][1] - ay, d = x * ey - y * ex;
      const s = (ax * ey - ay * ex) / d, t = (ax * y - ay * x) / d;
      if (s > 0 && t >= 0 && t <= 1) return s;
    }
    return Infinity;
  }
  function symbol(g, x, y, t, colour) {   // TrafficLayer.ts
    const width = colour ? 1.6 : 3.5, up = t.relativeAlt > 0, feet = Math.abs(t.relativeAlt);
    g.save();
    g.translate(384 + x, 384 + y);
    g.strokeStyle = g.fillStyle = colour ? COLOUR[t.intrusionLevel] : '#040405';
    g.lineWidth = width;
    g.beginPath();
    if (t.intrusionLevel === 3) g.rect(-7.8, -7.8, 15.6, 15.6);
    else if (t.intrusionLevel === 2) g.arc(0, 0, 7.8, 0, 2 * Math.PI);
    else for (const [px, py] of [[0, -9], [-6, 0], [0, 9], [6, 0], [0, -9]]) g.lineTo(px, py);
    g.stroke();
    if (t.intrusionLevel) g.fill();
    if (Math.abs(t.vertSpeed) >= 500) {
      const way = t.vertSpeed > 0 ? -1 : 1;
      g.beginPath(); g.moveTo(13 - width / 4, 6.25); g.lineTo(13 - width / 4, -6.25); g.stroke();
      g.beginPath(); g.moveTo(13, 9 * way); g.lineTo(10.5, 3.5 * way); g.lineTo(15.5, 3.5 * way); g.fill(); g.stroke();
    }
    const text = (up ? '+' : '-') + (feet < 10 ? '0' : '') + feet, below = up ? -12 : 25.5;
    if (colour) g.fillText(text, -24, below);
    else { g.strokeStyle = '#000'; g.lineWidth = 2.25; g.strokeText(text, -24, below); }
    g.restore();
  }
  function ready() {
    const map = document.querySelector('canvas.nd-canvas-map');
    if (!map?.parentNode) return false;
    if (canvas?.parentNode !== map.parentNode) {
      scale = Math.max(1, Math.min(4, Number(window.devicePixelRatio) || 1));
      canvas = document.createElement('canvas');
      canvas.width = canvas.height = Math.round(768 * scale);
      canvas.className = 'a380x-traffic';
      canvas.style.cssText = 'position:absolute;top:0;left:0;width:768px;height:768px;pointer-events:none';
      map.parentNode.insertBefore(canvas, map.nextSibling);   // over the rose, under the aircraft symbol and the messages
      context = canvas.getContext('2d');
    }
    return true;
  }
  function rose(state, list) {
    const from = list.length ? view(state) : null, at = [];
    if (from) for (const t of list) {
      const [x, y] = place(from, t), s = reach(x, y);
      if (s >= 1) at.push([x, y, t]);
      else if (t.intrusionLevel >= TA) at.push([x * s, y * s, t]);
    }
    const stamp = JSON.stringify(at.map(([x, y, t]) => [x.toFixed(1), y.toFixed(1), t.relativeAlt, t.vertSpeed, t.intrusionLevel]));
    if (stamp === drawn || (at.length && !ready())) return;
    if (canvas) canvas.style.display = at.length ? '' : 'none';
    if (at.length) {
      context.setTransform(scale, 0, 0, scale, 0, 0);
      context.clearRect(0, 0, 768, 768);
      context.save();
      context.clip(new Path2D(OUTLINE));
      context.lineJoin = context.lineCap = 'round';
      context.font = '21px Ecam';
      for (const colour of [false, true]) for (const [x, y, t] of at) symbol(context, x, y, t, colour);
      context.restore();
    }
    drawn = stamp; pictures = 1;
  }

  const onUpdate = nd.onUpdate;
  nd.onUpdate = function (bus, owner) {
    const state = base.state || {}, tcas = state.nav?.tcas;
    if (!tcas && !shown) return onUpdate.call(this, bus, owner);
    const own = Object.prototype.hasOwnProperty.call(bus, 'send'), send = bus.send;
    bus.send = function (topic, ...rest) { return topic === 'traffic' ? undefined : send.call(this, topic, ...rest); };
    try {
      return onUpdate.call(this, bus, owner);
    } finally {
      if (own) bus.send = send; else delete bus.send;
      const list = tcas && state.ok ? traffic(tcas) : [], next = JSON.stringify(list);
      // The page works out the places only when a list arrives, and the map moves on: again in every frame while there is one.
      // It is drawn in the next frame, so a change (TRAF pressed at the gate) asks for one more picture after this one.
      if (next !== key || list.length) bus.send('traffic', list);
      shown = list.length;
      rose(state, list);
      if (next !== key) { key = next; pictures = 2; }
    }
  };
  const needsSnapshot = nd.needsSnapshot;
  nd.needsSnapshot = () => {
    const changed = needsSnapshot.call(nd), due = pictures > 0;
    if (due) pictures--;
    return changed || due;
  };
  window.__a380NdTraffic = { traffic, place, reach, get canvas() { return canvas; } };
})();
