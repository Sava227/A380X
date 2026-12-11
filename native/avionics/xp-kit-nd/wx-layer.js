// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-WX v1 - weather radar image on the FlyByWire ND page (docs/ND_TERRAIN.md "Weather radar"). Loaded after
// native-bridge.js and the TERRAIN layer. The plugin sweeps X-Plane 12's weather over the ND map (native/avionics/
// a380x_wxr.inc) and sends per ND a raster in state.wx (cells of "cell" px from x0, y0; run-length classes a..e:
// none, green, amber, red, magenta). This layer draws it in solid radar colours under the map symbols, clipped like
// the TERRAIN image (FBW clip paths), and tells the bundle the radar works (no WXR INOP) while it shows.
(() => {
  const base = window.__a380xTrial, nd = window.__a380Nd;
  if (!base || !nd) return;
  const side = new URLSearchParams(location.search).get('index') === '2' ? 1 : 0;
  const set = (name, value) => base.vars.set(name.toUpperCase(), value);
  const COLOUR = [null, '#00e000', '#ffbf00', '#ff0000', '#ff40ff'];
  const CLIP = {
    arc: 'M0,312 a492,492 0 0 1 768,0 L768,562 L648,562 L591,625 L0,625 L0,312',
    rose: 'M45,155 L282,155 a250,250 0 0 1 204,0 L723,155 L723,384 L45,384 L45,155',
  };
  let canvas = null, context = null, scale = 1, drawnKey = '', revision = 0, capturedRevision = 0;

  function decode(cells, total) {
    const runs = [], re = /([a-e])(\d*)/gy;
    let count = 0, match;
    if (typeof cells !== 'string') return null;
    re.lastIndex = 0;
    while (re.lastIndex < cells.length) {
      match = re.exec(cells);
      if (!match) return null;
      const length = match[2] ? Number(match[2]) : 1;
      if (!(length > 0)) return null;
      runs.push([match[1].charCodeAt(0) - 97, length]);
      count += length;
    }
    return count === total ? runs : null;
  }
  function ensureCanvas() {
    const map = document.querySelector('canvas.nd-canvas-map');
    const container = map?.parentNode;
    if (!container) return false;
    if (!canvas || canvas.parentNode !== container) {
      scale = Math.max(1, Math.min(4, Number(window.devicePixelRatio) || 1));
      canvas = document.createElement('canvas');
      canvas.width = canvas.height = Math.round(768 * scale);
      canvas.className = 'a380x-wxr';
      canvas.style.cssText = 'position:absolute;top:0;left:0;width:768px;height:768px;pointer-events:none';
      container.insertBefore(canvas, container.firstChild);
      context = canvas.getContext('2d');
    }
    return true;
  }
  function draw(w) {
    context.setTransform(scale, 0, 0, scale, 0, 0);
    context.clearRect(0, 0, 768, 768);
    if (!w) return true;
    const runs = decode(w.cells, w.rows * w.cols);
    if (!runs) return false;
    const cell = w.cell | 0 || 24;
    context.save();
    context.clip(new Path2D(w.mode === 3 ? CLIP.arc : CLIP.rose));
    context.translate(w.x0, w.y0);
    let k = 0;
    for (const [c, length] of runs) {
      let left = length;
      while (left > 0) {
        const row = Math.floor(k / w.cols), col = k % w.cols, span = Math.min(left, w.cols - col);
        if (c > 0 && COLOUR[c]) { context.fillStyle = COLOUR[c]; context.fillRect(col * cell, row * cell, span * cell, cell); }
        k += span; left -= span;
      }
    }
    context.restore();
    return true;
  }
  const apply = base.apply;
  base.apply = (state) => {
    apply(state);
    const w = state?.ok && Array.isArray(state.wx) ? state.wx[side] : null;
    const on = !!(w && w.on);
    if (on) {   // the TERRAIN layer reports the radar failed (it was not ported before): it works now
      set('L:A32NX_WXR_1_FAILED', 0);
      set('L:A32NX_WXR_2_FAILED', 0);
      set('L:A380X_WXR_OFF', 0);
    }
    const shown = on && typeof w.cells === 'string' && w.cells.length > 0;
    const key = shown ? `${w.rev}|${w.mode}` : 'off';
    if (key === drawnKey) return;
    // No canvas at all until there is a picture, and none in the layout without one: an idle full-map layer
    // still costs the compositor on every captured frame.
    if (!shown) { if (canvas) canvas.style.display = 'none'; drawnKey = key; revision++; return; }
    if (ensureCanvas() && draw(w)) { canvas.style.display = ''; drawnKey = key; revision++; }
  };
  const needsSnapshot = nd.needsSnapshot;
  nd.needsSnapshot = () => {
    const changed = needsSnapshot.call(nd), image = revision !== capturedRevision;
    capturedRevision = revision;
    return changed || image;
  };
  window.__a380NdWx = { decode, get revision() { return revision; }, get canvas() { return canvas; } };
})();
