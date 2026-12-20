// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-VD v1 - terrain on the vertical display (VD) of the FlyByWire ND page (docs/ND_TERRAIN.md "Vertical
// display"). Loaded after native-bridge.js. In MSFS FlyByWire's terrain renderer draws it (EfisTawsBridge.ts asks for it
// along the flight plan). Here the plugin samples the terrain ahead (state.vd[side], a380x_xpkit_vd.inc: the VD range and
// per column feet, "w" sea or "n" no data) and this layer paints it on its own canvas just behind the bundle's VD canvas
// (540 x 200 at 150, 800), in the VD's own vertical range (L:A32NX_VD_n_RANGE_LOWER/UPPER, written by the bundle):
// brown terrain in steps, the sea cyan from 0 ft down, no data left open. Shown like the VD itself: ARC or ROSE NAV,
// not at the ZOOM (OANS) range. The path, the waypoints and their constraints come from fpln-layer.js.
(() => {
  const base = window.__a380xTrial, nd = window.__a380Nd;
  if (!base || !nd) return;
  const side = new URLSearchParams(location.search).get('index') === '2' ? 1 : 0;
  const W = 540, H = 200, X = 150, Y = 800;
  const LAND = '#6f330f', SEA = '#00ffff';
  const RANGE = [0, 10, 20, 40, 80, 160, 320, 640];      // NM per range index, 0 = ZOOM
  let canvas = null, context = null, drawn = '', revision = 0, capturedRevision = 0;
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

  // The range of the VD (VerticalDisplay.tsx vdRange), 0 while it is not shown.
  function vdRange(state) {
    const c = state?.nav?.controls?.[side], range = RANGE[c?.range | 0] || 0;
    if (!state?.ok || !range || (c.mode !== 2 && c.mode !== 3)) return 0;
    return c.mode === 3 ? Math.max(10, Math.min(range, 160)) : Math.max(5, Math.min(range / 2, 160));
  }

  function draw(state) {
    const data = state?.vd?.[side], range = vdRange(state);
    const lower = get(`L:A32NX_VD_${side + 1}_RANGE_LOWER`), upper = get(`L:A32NX_VD_${side + 1}_RANGE_UPPER`);
    const show = range && data?.on && data.range === range && Number.isFinite(lower) && Number.isFinite(upper) && upper > lower;
    const key = show ? [range, data.elev, lower, upper].join('|') : 'off';
    if (key === drawn) return;
    // The canvas exists only once there is a profile, and leaves the layout without one (compositing cost).
    if (!show) { if (canvas) canvas.style.display = 'none'; drawn = key; revision++; return; }
    if (!attach()) return;
    drawn = key; revision++;
    canvas.style.display = '';
    context.clearRect(0, 0, W, H);
    const columns = data.elev.split(','), x = (i) => Math.round(i * W / columns.length);
    for (const [sea, colour] of [[true, SEA], [false, LAND]]) {
      context.fillStyle = colour;
      context.beginPath();
      columns.forEach((value, i) => {
        if (value === 'n' || (value === 'w') !== sea) return;
        const top = (upper - (sea ? 0 : +value)) * H / (upper - lower);
        if (top < H) context.rect(x(i), top, x(i + 1) - x(i), H - top);
      });
      context.fill();
    }
  }

  const onUpdate = nd.onUpdate;
  nd.onUpdate = function (bus, owner) {
    const result = onUpdate.call(this, bus, owner);
    try { draw(base.state); } catch (error) { console.error('A380X VD terrain: ' + error); }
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
