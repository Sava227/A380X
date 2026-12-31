/* SPDX-License-Identifier: GPL-3.0-or-later
 * JavaScriptCore check of the ND's message layer, loaded as in the page.
 * jsc messages_layer_check.js -- <1|2> <bridge.js> <native-bridge.js> <messages-layer.js>   (tools/test_patch_xp_kit_nd.py) */
var g = this, args = arguments, side = args[0] === '2' ? 1 : 0;
g.window = g;
g.location = {search: '?index=' + (side + 1), href: 'file:///xp-kit/nd.html?index=' + (side + 1), origin: 'file://'};
g.URLSearchParams = function (s) { this.s = String(s); };
g.URLSearchParams.prototype.get = function (k) { var m = new RegExp('[?&]' + k + '=([^&]*)').exec(this.s); return m ? m[1] : null; };
g.URL = function (name) { this.pathname = String(name); };
var clockMs = 1000;
g.performance = {now: function () { return clockMs; }};
g.console = {log: function () {}, warn: function () {}, error: function (m) { throw new Error(m); }};
g.__A380_NATIVE = true; g.__a380NdSource = 'bundle';
g.webkit = {messageHandlers: {a380: {postMessage: function () {}}}};
g.addEventListener = function () {}; g.MouseEvent = function () {};
var boxes = [];
g.document = {createElement: function () { var e = {style: {}, isConnected: false}; boxes.push(e); return e; }, elementFromPoint: function () { return null; },
  body: {appendChild: function (e) { e.isConnected = true; }},
  querySelector: function () { return {frameCount: 1}; }, documentElement: {setAttribute: function () {}}};
function check(c, m) { if (!c) throw new Error('message layer check failed: ' + m); }
for (var k = 1; k < args.length; ++k) load(args[k]);
var trial = g.__a380xTrial, nd = g.__a380Nd, sent = [], own = 0;
function sub(v) { return {get: function () { return v; }, set: function () {}}; }
var btv = {updateRwyAheadAdvisory: function () { ++own; }, transmitRwyAheadAdvisory: function () { ++own; }};
var owner = {efisNdMode: 3, cursorVisible: sub(false), controlPanelVisible: sub(false),
  controlPanelRef: {instance: {activeDatabase: sub(''), store: {airports: sub([])}, navigraphAvailable: sub(false), activeTabIndex: sub(0)}},
  oansRef: {instance: {btvUtils: btv, dataLoading: false, dataAirportIcao: sub(''), zoomLevelIndex: sub(0), data: null,
    markerManager: {crosses: {items: function () { return []; }}, flags: {items: function () { return []; }}}}}};
var bus = {send: function (topic, data) { sent.push([topic, data]); }}, numbers = {};
function run(extra) {
  var nav = {positionValid: true, lat: 50, lon: 8, magVar: 2, controls: [{range: 3}, {range: 3}], pointers: [], radios: [], route: [], symbols: []};
  for (var k in extra) nav[k] = extra[k];
  trial.apply({ok: true, mode: 'native', values: {}, words: {}, numbers: numbers, nav: nav}); sent = []; nd.onUpdate(bus, owner);
  return sent.filter(function (m) { return m[0] === 'ndRwyAheadQfu'; });
}
/* FlyByWire SimVarString.unpack */
function unpack(values) {
  var out = '', i = 0;
  do {
    var word = Math.floor(i / 8), digit = i % 8, code = Math.floor(values[word] / Math.pow(2, digit * 6)) & 0x3f;
    if (code > 0) out += String.fromCharCode(code + 31);
    ++i;
  } while (i < values.length * 8);
  return out;
}
function title() { var p = 'L:A32NX_EFIS_' + (side ? 'R' : 'L') + '_APPR_MSG_'; return unpack([trial.vars.get(p + '0'), trial.vars.get(p + '1')]); }
check(run({}).length === 0 && trial.vars.get('L:A32NX_EFIS_L_APPR_MSG_0') === undefined, 'without the values nothing changes');
btv.updateRwyAheadAdvisory(); check(own === 1, 'the page still works out its own');
['RNV25R-Y(RNP)', 'ILS09L-Z', 'ANEKI7X', '', 'ILS27'].forEach(function (text) { run({title: text}); check(title() === text, 'title ' + text + ' / ' + title()); });
var out = run({title: 'ILS27', rwyAhead: ''});
check(out.length === 1 && out[0][1] === '', 'first message');
btv.updateRwyAheadAdvisory(); btv.transmitRwyAheadAdvisory(); check(own === 1, 'the page is quiet');
out = run({rwyAhead: '09L - 27R'}); check(out.length === 1 && out[0][1] === '09L - 27R', 'text');
check(run({rwyAhead: '09L - 27R'}).length === 0, 'only on a change');
check(boxes.length === 0, 'no box of its own beside the airport view');
var zoom = [{range: 3}, {range: 3}]; zoom[side] = {range: 0};
nd.needsSnapshot(); run({rwyAhead: '09L - 27R', controls: zoom});
check(boxes.length === 1 && boxes[0].isConnected && boxes[0].textContent === '09L - 27R' && boxes[0].style.display === 'block' && boxes[0].style.visibility === 'visible', 'the box above the airport map');
check(nd.needsSnapshot(), 'a new picture');
boxes[0].style.visibility = 'hidden'; run({rwyAhead: '09L - 27R', controls: zoom}); check(boxes[0].style.visibility === 'visible', 'it stays in view when the map opens');
run({rwyAhead: '09L - 27R'}); check(boxes[0].style.display === 'none', 'gone with another range');
run({rwyAhead: '09L - 27R', controls: zoom}); check(boxes.length === 1 && boxes[0].style.display === 'block', 'the same box again');
out = run({rwyAhead: '', controls: zoom}); check(out.length === 1 && out[0][1] === '' && boxes[0].style.display === 'none', 'gone');
/* it flashes as FlyByWire's: two pictures a second while it is there, none without it */
run({rwyAhead: '09L - 27R', controls: zoom}); nd.needsSnapshot(); nd.needsSnapshot();
check(!nd.needsSnapshot() && /#808000/.test(boxes[0].style.webkitTextStroke), 'dark half');
clockMs = 1500; run({rwyAhead: '09L - 27R', controls: zoom}); check(/#ffff80/.test(boxes[0].style.webkitTextStroke) && nd.needsSnapshot(), 'bright half');
run({rwyAhead: '09L - 27R', controls: zoom}); check(!nd.needsSnapshot(), 'only at the change');
/* taken out of the page: a new one with the same text */
boxes[0].isConnected = false; run({rwyAhead: '09L - 27R', controls: zoom});
check(boxes.length === 2 && boxes[1].isConnected && boxes[1].textContent === '09L - 27R' && boxes[1].style.display === 'block' && /#ffff80/.test(boxes[1].style.webkitTextStroke), 'put back in full');
run({rwyAhead: '', controls: zoom}); nd.needsSnapshot();
/* the lines of the airport map: the order of FlyByWire's TcasWxrMessages, no TCAS in PLAN; only this side's flags count */
function lines(tcas, flags, mode) {
  var nav = {controls: [{range: 0, mode: 3}, {range: 0, mode: 3}]}, n = {};
  nav.controls[side].mode = mode; if (tcas) nav.tcas = {fault: tcas[0], ta: tcas[1], mode: tcas[2]};
  n['L:A32NX_EFIS_' + (side ? 'R' : 'L') + '_ND_FM_MESSAGE_FLAGS'] = flags; n['L:A32NX_EFIS_' + (side ? 'L' : 'R') + '_ND_FM_MESSAGE_FLAGS'] = 512;
  return g.__a380NdMessages.lines({nav: nav, numbers: n}).map(function (l) { return l ? l.join(' ') : '-'; }).join('/');
}
check(lines([0, 0, 2], 0, 3) === '-/-', 'nothing to say');
check(lines([0, 0, 0], 64, 3) === 'TCAS STBY white/NAV PRIMARY white', 'standby');
check(lines([0, 1, 2], 512, 0) === 'TA ONLY white/NAV PRIMARY LOST amber' && lines([0, 1, 1], 576, 2) === 'TA ONLY white/NAV PRIMARY LOST amber', 'the lost one first');
check(lines([1, 1, 0], 0, 1) === 'TCAS amber/-', 'a failure first');
check(lines([1, 0, 0], 64, 4) === '-/NAV PRIMARY white', 'PLAN');
check(lines(null, 0, 3) === '-/-' && g.__a380NdMessages.lines(undefined).join() === ',' && g.__a380NdMessages.lines({ok: false}).join() === ',', 'without the values');
print('message layer ' + (side + 1) + ': passed');
