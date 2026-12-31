// SPDX-License-Identifier: GPL-3.0-or-later
// A380X-ND-MESSAGES v1 - the green title (departure or approach) and RWY AHEAD of the FlyByWire ND page (docs/ND_TERRAIN.md
// "Messages"). Loaded after native-bridge.js. The plugin sends state.nav.title and state.nav.rwyAhead (a380x_xpkit_nd_data.inc).
// FlyByWire shows the yellow box with the runway in the airport view only (range ZOOM). There our airport map
// (oans-xwb-layer.js) covers the page, so the same box is drawn once more above it, and the map draws the lines at its lower
// edge from lines(): TCAS and the FM's message. Without the values the page stays as it was.
(() => {
  const base = window.__a380xTrial, nd = window.__a380Nd;
  if (!base || !nd) return;
  const side = new URLSearchParams(location.search).get('index') === '2' ? 1 : 0, letter = side ? 'R' : 'L';
  // FlyByWire SimVarString.pack: 8 characters per number, 6 bits each
  const code = (char) => { const c = char.charCodeAt(0) - 31; return c > 0 && c < 64 ? c : 0; };
  const packed = (text) => [...text].reduce((value, char, index) => value + code(char) * 2 ** (index * 6), 0);
  const quiet = () => {};
  let ahead, box = null, shown = '', bright = null, revision = 0, capturedRevision = 0;

  const apply = base.apply;
  base.apply = (state) => {
    apply(state);
    const title = state?.nav?.title;
    if (typeof title !== 'string') return;
    base.vars.set(`L:A32NX_EFIS_${letter}_APPR_MSG_0`, packed(title.slice(0, 8)));
    base.vars.set(`L:A32NX_EFIS_${letter}_APPR_MSG_1`, packed(title.slice(8, 16)));
  };

  // [TCAS, FM message], each [text, colour] or null: TcasWxrMessages.tsx (none in PLAN), FmMessages.tsx and the two flags that
  // our FMS raises (a380x_fms.h nd_fm_message_flags)
  function lines(state) {
    const tcas = state?.nav?.tcas, flags = state?.numbers?.[`L:A32NX_EFIS_${letter}_ND_FM_MESSAGE_FLAGS`] | 0;
    const warn = !tcas || state.nav.controls?.[side]?.mode === 4 ? null
      : tcas.fault ? ['TCAS', 'amber'] : tcas.ta ? ['TA ONLY', 'white'] : tcas.mode === 0 ? ['TCAS STBY', 'white'] : null;
    return [warn, flags & 1 << 9 ? ['NAV PRIMARY LOST', 'amber'] : flags & 1 << 6 ? ['NAV PRIMARY', 'white'] : null];
  }

  function draw(text) {
    if (text && !box?.isConnected) {
      box = document.createElement('div');
      Object.assign(box.style, { position: 'fixed', left: '271.5px', top: '207.5px', width: '213px', height: '43px', boxSizing: 'border-box',
        border: '3px solid #ffff00', background: '#000000', color: '#ffff00', font: '32.5px Ecam', lineHeight: '39px', textAlign: 'center',
        whiteSpace: 'nowrap', paintOrder: 'stroke fill', zIndex: 1001, pointerEvents: 'none' });
      document.body.appendChild(box);
      shown = ''; bright = null;
    }
    if (box) {
      if (text !== shown) { box.textContent = text; box.style.display = text ? 'block' : 'none'; }
      if (text) box.style.visibility = 'visible';   // the airport map hides everything beside itself when it opens
    }
    if (text !== shown) { shown = text; revision++; }
    const now = !!text && performance.now() % 1000 >= 500;   // FlyByWire's RwyAheadAnimation: the outline flashes once a second
    if (text && now !== bright) { bright = now; box.style.webkitTextStroke = '1px ' + (now ? '#ffff80' : '#808000'); revision++; }
  }

  const onUpdate = nd.onUpdate;
  nd.onUpdate = function (bus, owner) {
    const state = base.state, text = state?.nav?.rwyAhead;
    if (typeof text !== 'string') { draw(''); return onUpdate.call(this, bus, owner); }
    // FlyByWire's airport map works out a runway ahead of its own, on the ND that has it loaded; the plugin's counts.
    const btv = owner?.oansRef?.instance?.btvUtils;
    if (btv && btv.updateRwyAheadAdvisory !== quiet) { btv.updateRwyAheadAdvisory = quiet; btv.transmitRwyAheadAdvisory = quiet; ahead = undefined; }
    const result = onUpdate.call(this, bus, owner);
    if (text !== ahead) { ahead = text; bus.send('ndRwyAheadQfu', text); }
    draw(state.ok && state.nav.controls?.[side]?.range === 0 ? text : '');
    return result;
  };
  const needsSnapshot = nd.needsSnapshot;
  nd.needsSnapshot = () => {
    const changed = needsSnapshot.call(nd), moved = revision !== capturedRevision;
    capturedRevision = revision;
    return changed || moved;
  };
  window.__a380NdMessages = { packed, lines };
})();
