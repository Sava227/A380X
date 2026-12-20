// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-PFD-ANIMATION-CLOCK v1
// CSS animations on the native frame clock (tools/patch_xp_kit_pfd.py, docs/ND_TERRAIN.md "Terrain alerts").
// The aircraft-local display helper renders the page in an offscreen window, where WebKit suspends the
// document timeline together with requestAnimationFrame (bridge.js supplies the frame clock for the
// latter). The FlyByWire PFD's warnings blink with CSS animations (Blink9Seconds: PULL UP, TERRAIN,
// SINK RATE, W/S AHEAD ...) whose first half-cycle is opacity 0; on a suspended timeline they stay
// there and the warning is never visible. On every native frame each running animation whose time
// did not move by itself is advanced by the frame interval (at most 250 ms); one that runs on its own
// (an ordinary browser) is left alone. Nothing of the page's content or styles is changed.
// Timers: WebKit also throttles an offscreen page's intervals to about one per second. FBW's hi-frequency
// ticker (simTimeHiFreq, a 0 ms setInterval) drives the PFD altitude filter, so the altitude readout
// stepped every second or two while the speed tape (requestAnimationFrame) was smooth. Intervals of a
// frame or less (<= 16 ms) run once per native frame instead; longer ones keep the browser's timer.
(() => {
  if (!window.__A380_NATIVE || typeof window.__a380NativeFrame !== 'function' ||
      typeof document.getAnimations !== 'function') return;
  const frame = window.__a380NativeFrame;
  const seen = new WeakMap();
  const frameIntervals = new Map();
  const browserSetInterval = window.setInterval, browserClearInterval = window.clearInterval;
  let nextInterval = 1e9;   // apart from the browser's own timer ids
  if (typeof browserSetInterval === 'function' && typeof browserClearInterval === 'function') {
    window.setInterval = function (callback, delay, ...args) {
      if (typeof callback !== 'function' || Number(delay) > 16) return browserSetInterval.apply(window, arguments);
      frameIntervals.set(++nextInterval, () => callback(...args));
      return nextInterval;
    };
    window.clearInterval = (id) => { if (!frameIntervals.delete(id)) browserClearInterval.call(window, id); };
  }
  let last = null;
  const advance = (now) => {
    const dt = last === null ? 0 : Math.min(Math.max(now - last, 0), 250);
    last = now;
    if (dt <= 0) return;
    for (const animation of document.getAnimations()) {
      if (animation.playState !== 'running') continue;
      const time = Number(animation.currentTime) || 0;
      const previous = seen.get(animation);
      const next = previous !== undefined && time - previous < dt * 0.5 ? previous + dt : time;
      if (next !== time) animation.currentTime = next;
      seen.set(animation, next);
    }
  };
  window.__a380NativeFrame = () => {
    for (const run of [...frameIntervals.values()]) {
      try { run(); } catch (error) { /* a failing timer must not stop the others or the frame */ }
    }
    try { advance(performance.now()); } catch (error) { /* never break the frame clock */ }
    frame();
  };
  window.__a380AnimationClock = { advance, intervals: frameIntervals };
})();
// Text simvars (2026-12-01): the plugin's state carries "strings" (NAV IDENT:3, the LS ident on the PFD); the bridge
// keeps a text map for the page's string reads (getString) but takes only numbers from the state, so they are put
// there on every state the display helper applies. Nothing else changes.
(() => {
  const trial = window.__a380xTrial, host = window.__xphfbw;
  if (!trial || typeof trial.apply !== 'function' || !host || typeof host.setString !== 'function') return;
  const apply = trial.apply;
  trial.apply = (state) => {
    apply(state);
    const strings = state && state.strings;
    if (strings && typeof strings === 'object') {
      for (const [name, value] of Object.entries(strings)) host.setString(name, String(value));
    }
  };
})();
// Excessive LOC / G/S deviation in an automatic landing (2026-12-20): the index and its scale flash, as on the aircraft. FlyByWire's
// page has no flashing scale. The plugin sends when each is dark (L:A380X_XP_LS_DARK: bit 0 LOC, bit 1 G/S, in step with the
// AUTOLAND light); both symbol groups of the page have the same id, LOC first.
(() => {
  const trial = window.__a380xTrial;
  if (!trial || typeof trial.apply !== 'function') return;
  const apply = trial.apply;
  let shown = 0;
  trial.apply = (state) => {
    apply(state);
    const dark = (state && state.numbers && state.numbers['L:A380X_XP_LS_DARK']) | 0;
    if (!dark && !shown) return;
    shown = dark;
    document.querySelectorAll('#LocalizerSymbolsGroup').forEach((group, index) => {
      group.style.visibility = dark & (1 << index) ? 'hidden' : '';
    });
  };
})();
