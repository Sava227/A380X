// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-OFFSET v1 - FMS lateral OFFSET on the FlyByWire ND page (FCOM DSC-22-FMS-10-40-50).
// Loaded after native-bridge.js. The plugin sends, per straight route leg, the offset path in
// state.nav.route[i].ofs ([[lat, lon], ...], native/avionics/a380x_xpkit_nd_data.inc) and, while the
// aircraft flies the offset, state.nav.offset ("R05"). This layer rewrites the bridge's
// 'vectorsActive' message: offset legs are drawn along the offset path (solid) and the original legs
// go to the bundle's dashed vector group. It also shows "OFST R05" in the bottom left corner.
(() => {
  const base = window.__a380xTrial, nd = window.__a380Nd;
  if (!base || !nd) return;
  const line = (a, b) => ({ type: 0, startPoint: { lat: a[0], long: a[1] }, endPoint: { lat: b[0], long: b[1] } });
  let label = null, shown = '', revision = 0, capturedRevision = 0;
  function vectors(route) {
    const legs = (route || []).filter((p) => p.start), active = [], dashed = [];
    for (const p of legs) {
      if (Array.isArray(p.ofs) && p.ofs.length >= 2) {
        for (let i = 1; i < p.ofs.length; i++) active.push(line(p.ofs[i - 1], p.ofs[i]));
        dashed.push(line(p.start, [p.lat, p.lon]));
      } else active.push(line(p.start, [p.lat, p.lon]));
    }
    return { active, dashed };
  }
  function showLabel(text) {
    if (text === shown) return;
    shown = text; revision++;
    const host = document.getElementById && document.getElementById('ND_CONTENT');
    if (!label && host && document.createElement) {
      label = document.createElement('div');
      label.style.cssText = 'position:absolute;left:14px;bottom:110px;font:26px Ecam,monospace;color:#00ff00;z-index:5';
      host.appendChild(label);
    }
    if (label) label.textContent = text ? 'OFST ' + text : '';
  }
  const onUpdate = nd.onUpdate;
  nd.onUpdate = function (bus, owner) {
    const own = Object.prototype.hasOwnProperty.call(bus, 'send'), send = bus.send;
    bus.send = function (topic, data, ...rest) {
      if (topic === 'vectorsActive') {
        const v = vectors(base.state?.nav?.route);
        send.call(this, 'vectorsDashed', v.dashed);
        data = v.active;
      }
      return send.call(this, topic, data, ...rest);
    };
    try {
      return onUpdate.call(this, bus, owner);
    } finally {
      if (own) bus.send = send; else delete bus.send;
      showLabel(String(base.state?.nav?.offset || ''));
    }
  };
  const needsSnapshot = nd.needsSnapshot;
  nd.needsSnapshot = () => {
    const changed = needsSnapshot.call(nd), relabelled = revision !== capturedRevision;
    capturedRevision = revision;
    return changed || relabelled;
  };
  window.__a380NdOffset = { vectors, get label() { return shown; } };
})();
