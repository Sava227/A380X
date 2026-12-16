// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-BTV v1 - OANS brake to vacate for the FlyByWire ND page (docs/AUTOBRAKE.md). Loaded after native-bridge.js.
// The bundle's own OansBrakeToVacateSelection publishes the crew's runway / exit selection on the page bus
// (oansSelectedLandingRunway "EGLL27R", oansSelectedExit "A6", oansExitCoordinates {lat,long}) and the OANS panel the
// BTV STOP DISTANCE (oansManualStoppingDistance, m). In MSFS the PRIM (BrakeToVacate.ts) reads them; here this layer
// sends them to the aircraft (a380x-nd-btv message, shared protocol v10 nd_btv, native/avionics/a380x_xwb_btv_adapter.inc).
// Back from the aircraft, state.nav.btv carries the PRIM / BCU values the bundle reads as L:vars (requested stopping
// distance, runway length / bearing, remaining distances, dry / wet / stop-bar distances, ROT, turnaround, state),
// the ND message (ndBtvMessage) and a clear counter: when the PRIM clears BTV after the landing the OANS drops its
// selection (oans_remove_btv_data), as FBW's clearBtvData.
(() => {
  const base = window.__a380xTrial, nd = window.__a380Nd;
  if (!base || !nd || typeof base.rawWord !== 'function') return;
  const side = new URLSearchParams(location.search).get('index') === '2' ? 1 : 0;
  const set = (name, value) => base.vars.set(name.toUpperCase(), value);
  const finite = (value) => typeof value === 'number' && Number.isFinite(value);
  const post = (data) => { try { window.webkit?.messageHandlers?.a380?.postMessage(data); } catch (e) { /* preview */ } };
  const selection = { runway: '', exit: '', lat: 0, lon: 0, manual: 0 };
  let subscribed = null, message = null, clear = null, revision = 0, capturedRevision = 0;
  const send = () => post({ type: 'a380x-nd-btv', side, ...selection });

  function subscribe(bus) {
    if (!bus || subscribed === bus || typeof bus.on !== 'function') return;
    subscribed = bus;
    bus.on('oansSelectedLandingRunway', (runway) => {
      selection.runway = typeof runway === 'string' ? runway.slice(0, 15) : '';
      if (!selection.runway) { selection.exit = ''; selection.lat = selection.lon = 0; }
      send();
    });
    bus.on('oansSelectedExit', (exit) => {
      selection.exit = typeof exit === 'string' ? exit.slice(0, 15) : '';
      if (!selection.exit) selection.lat = selection.lon = 0;
      send();
    });
    bus.on('oansExitCoordinates', (c) => {
      if (finite(c?.lat) && finite(c?.long)) { selection.lat = c.lat; selection.lon = c.long; send(); }
    });
    bus.on('oansManualStoppingDistance', (d) => { selection.manual = finite(d) ? d : 0; send(); });
  }

  const apply = base.apply;
  base.apply = (state) => {
    apply(state);
    const btv = state?.nav?.btv || {}, ok = !!state?.ok;
    const word = (name, value) => set(name, base.rawWord(finite(value) ? value : 0, ok && finite(value)));
    word('L:A32NX_OANS_BTV_REQ_STOPPING_DISTANCE', btv.reqStop);
    word('L:A32NX_OANS_RWY_LENGTH', btv.rwyLength);
    word('L:A32NX_OANS_RWY_BEARING', btv.rwyBearing);
    word('L:A32NX_OANS_BTV_REMAINING_DIST_TO_EXIT', btv.remExit);
    word('L:A32NX_OANS_BTV_REMAINING_DIST_TO_RWY_END', btv.remEnd);
    word('L:A32NX_BTV_ROT', btv.rot);
    word('L:A32NX_BTV_TURNAROUND_MAX_REVERSE', btv.taMax);
    word('L:A32NX_BTV_TURNAROUND_IDLE_REVERSE', btv.taIdle);
    set('L:A32NX_OANS_BTV_DRY_DISTANCE_ESTIMATED', finite(btv.dry) ? btv.dry : 0);
    set('L:A32NX_OANS_BTV_WET_DISTANCE_ESTIMATED', finite(btv.wet) ? btv.wet : 0);
    set('L:A32NX_OANS_BTV_STOP_BAR_DISTANCE_ESTIMATED', finite(btv.stopBar) ? btv.stopBar : 0);
    set('L:A32NX_BTV_STATE', finite(btv.state) ? btv.state : 0);
    set('L:A32NX_BTV_EXIT_MISSED', btv.exitMissed ? 1 : 0);
    set('L:A32NX_BTV_APPR_DIFFERENT_RUNWAY', btv.differentRunway ? 1 : 0);
  };

  const onUpdate = nd.onUpdate;
  nd.onUpdate = function (bus, owner) {
    const result = onUpdate.call(this, bus, owner);
    subscribe(owner?.bus || bus);
    const btv = base.state?.nav?.btv || {};
    const text = typeof btv.msg === 'string' ? btv.msg : '';
    if (text !== message) { message = text; bus.send('ndBtvMessage', text); revision++; }
    if (finite(btv.clear) && btv.clear !== clear) {
      if (clear !== null) { bus.send('oans_remove_btv_data', true); revision++; }
      clear = btv.clear;
    }
    return result;
  };
  const needsSnapshot = nd.needsSnapshot;
  nd.needsSnapshot = () => {
    const changed = needsSnapshot.call(nd), moved = revision !== capturedRevision;
    capturedRevision = revision;
    return changed || moved;
  };
  window.__a380NdBtv = { get selection() { return { ...selection }; }, get revision() { return revision; } };
})();
