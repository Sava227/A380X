// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-CHRONO v1 - glareshield CHRONO buttons for the FlyByWire ND page. Loaded after native-bridge.js.
// Each glareshield CHRONO cycles start / stop / reset in the aircraft (a380x/xp12/glareshield/chrono_<left|right>_mode
// 0 1 2, state.values, native/avionics/a380x_xpkit_adapter.inc). The ND bundle's chrono runs on FBW's
// A32NX_EFIS_<L|R>_CHRONO_PUSHED H event (NDComponent.onInteractionEvent -> chrono_pushed), so one push per step.
// A tester found the button dead on 2026-12-15: nothing sent the event to the ND page.
(() => {
  const base = window.__a380xTrial, nd = window.__a380Nd;
  if (!base || !nd || typeof base.apply !== 'function') return;
  const side = new URLSearchParams(location.search).get('index') === '2' ? 1 : 0;
  const letter = side ? 'R' : 'L', key = `a380x/xp12/glareshield/chrono_${side ? 'right' : 'left'}_mode`;
  let mode = null, revision = 0, capturedRevision = 0;

  const apply = base.apply;
  base.apply = (state) => {
    apply(state);
    const value = state?.values?.[key];
    if (typeof value !== 'number' || !Number.isFinite(value)) return;
    const instrument = nd.instrument;
    if (typeof instrument?.onInteractionEvent !== 'function') { if (mode === null) mode = value; return; }
    if (mode !== null && value !== mode) {
      const steps = (((Math.round(value) - Math.round(mode)) % 3) + 3) % 3;
      for (let step = 0; step < steps; step++) instrument.onInteractionEvent([`A32NX_EFIS_${letter}_CHRONO_PUSHED`]);
      revision++;
    }
    mode = value;
  };

  const needsSnapshot = nd.needsSnapshot;
  nd.needsSnapshot = () => {
    const changed = needsSnapshot.call(nd), pushed = revision !== capturedRevision;
    capturedRevision = revision;
    return changed || pushed;
  };
  window.__a380NdChrono = { get mode() { return mode; }, get revision() { return revision; } };
})();
