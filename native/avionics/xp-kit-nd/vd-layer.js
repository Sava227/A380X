// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-VD v1 - vertical display (VD) terrain profile and F-PLN vertical path for the FlyByWire ND page
// (docs/ND_TERRAIN.md "Vertical display"). Loaded after native-bridge.js.
//  - F-PLN altitude: in MSFS the FMS publishes a32nx_fms_vertical_target_profile (distance from the aircraft,
//    predicted altitude) and the bundle's VerticalDisplayCanvasMap draws it. The aircraft's FMS sends the same list in
//    state.nav.vdProfile ([[nm, ft], ...]); this layer publishes it when it changes. The FCU selected altitude is the
//    bundle's own (cyan) symbol.
//  - Terrain: the plugin samples its probed terrain ahead along the track (state.vd[side]: VD range, aircraft altitude,
//    elevations "ft,ft,w,n,..."); this layer fills the profile under the path, on its own canvas just behind the
//    bundle's VD canvas (540 x 200 at 150, 800), in the VD's own vertical range (L:A32NX_VD_n_RANGE_LOWER/UPPER,
//    written by the bundle). Brown terrain, its top edge coloured like the ND terrain against the aircraft altitude
//    (red more than 2000 ft above, amber from 500 ft below, green lower; cyan sea; no data is left open).
//    Shown like the VD itself: ARC or ROSE NAV, not at the ZOOM (OANS) range.
(() => {
  const base = window.__a380xTrial, nd = window.__a380Nd;
  if (!base || !nd) return;
  const side = new URLSearchParams(location.search).get('index') === '2' ? 1 : 0;
  const W = 540, H = 200, X = 150, Y = 800;
  const FILL = '#6e4a22', GREEN = '#00ff00', AMBER = '#ffbf00', RED = '#ff0000', SEA = '#00ffff';
  // profileStamp starts as the empty list: no plan, nothing is sent (an empty profile still makes FBW's VD redraw
  // its path canvas on every altitude / position change).
  let canvas = null, context = null, drawn = '', profileStamp = '[]', revision = 0, capturedRevision = 0;
  const get = (name) => base.vars.get(name.toUpperCase());

  function attach() {
    if (canvas && canvas.isConnected) return true;
    const vd = document.querySelector('canvas[width="540"][height="200"]');
    if (!vd || !vd.parentElement) return false;
    const scale = window.devicePixelRatio || 1;
    canvas = document.createElement('canvas');
    canvas.width = Math.round(W * scale); canvas.height = Math.round(H * scale);
    Object.assign(canvas.style, { position: 'absolute', left: X + 'px', top: Y + 'px', width: W + 'px', height: H + 'px',
      pointerEvents: 'none' });
    canvas.dataset.a380xVdTerrain = '1';
    vd.parentElement.insertBefore(canvas, vd);
    context = canvas.getContext('2d');
    context.setTransform(scale, 0, 0, scale, 0, 0);
    drawn = '';
    return true;
  }

  function visible(state) {
    const c = state?.nav?.controls?.[side];
    return !!state?.ok && !!c && (c.mode === 2 || c.mode === 3) && (c.range | 0) !== 0;
  }

  function draw(state) {
    const data = state?.vd?.[side];
    const lower = get(`L:A32NX_VD_${side + 1}_RANGE_LOWER`), upper = get(`L:A32NX_VD_${side + 1}_RANGE_UPPER`);
    const show = visible(state) && data?.on && typeof data.elev === 'string' && Number.isFinite(lower) && Number.isFinite(upper) && upper > lower;
    const key = show ? [data.range, data.alt, data.elev, lower, upper].join('|') : 'off';
    if (key === drawn) return;
    // The canvas exists only once there is a profile, and leaves the layout without one (compositing cost).
    if (!show) { if (canvas) canvas.style.display = 'none'; drawn = key; revision++; return; }
    if (!attach()) return;
    drawn = key; revision++;
    canvas.style.display = '';
    context.clearRect(0, 0, W, H);
    const values = data.elev.split(','), n = values.length, alt = data.alt;
    const x = (i) => (i / (n - 1)) * W, y = (ft) => (upper - ft) * H / (upper - lower);
    const colour = (ft) => ft - alt > 2000 ? RED : ft - alt > -500 ? AMBER : GREEN;
    // filled runs of known samples (land or sea), open over no data
    let i = 0;
    while (i < n) {
      if (values[i] === 'n') { i++; continue; }
      const start = i;
      while (i < n && values[i] !== 'n') i++;
      context.beginPath();
      context.moveTo(x(start), H);
      for (let k = start; k < i; k++) context.lineTo(x(k), y(values[k] === 'w' ? 0 : +values[k]));
      context.lineTo(x(i - 1), H);
      context.closePath();
      context.fillStyle = FILL;
      context.fill();
    }
    // top edge, coloured per segment
    context.lineWidth = 2;
    for (let k = 1; k < n; k++) {
      const a = values[k - 1], b = values[k];
      if (a === 'n' || b === 'n') continue;
      const fa = a === 'w' ? 0 : +a, fb = b === 'w' ? 0 : +b;
      context.strokeStyle = a === 'w' && b === 'w' ? SEA : colour(Math.max(fa, fb));
      context.beginPath();
      context.moveTo(x(k - 1), y(fa));
      context.lineTo(x(k), y(fb));
      context.stroke();
    }
  }

  const onUpdate = nd.onUpdate;
  nd.onUpdate = function (bus, owner) {
    const result = onUpdate.call(this, bus, owner);
    const state = base.state, list = Array.isArray(state?.nav?.vdProfile) ? state.nav.vdProfile : [];
    const stamp = JSON.stringify(list);
    if (stamp !== profileStamp) {
      profileStamp = stamp;
      bus.send('a32nx_fms_vertical_target_profile',
        list.filter((p) => Array.isArray(p) && Number.isFinite(p[0]) && Number.isFinite(p[1]))
          .map(([distanceFromAircraft, altitude]) => ({ distanceFromAircraft, altitude })));
      revision++;
    }
    try { draw(state); } catch (error) { console.error('A380X VD terrain: ' + error); }
    return result;
  };
  const needsSnapshot = nd.needsSnapshot;
  nd.needsSnapshot = () => {
    const changed = needsSnapshot.call(nd), moved = revision !== capturedRevision;
    capturedRevision = revision;
    return changed || moved;
  };
  window.__a380NdVd = { get revision() { return revision; }, get drawn() { return drawn; } };
})();
