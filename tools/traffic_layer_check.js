/* SPDX-License-Identifier: GPL-3.0-or-later
 * JavaScriptCore check of the ND's traffic layer, loaded as in the page: after the real bridge.js and native-bridge.js.
 * jsc traffic_layer_check.js -- <1|2> <bridge.js> <native-bridge.js> <traffic-layer.js>   (tools/test_patch_xp_kit_nd.py) */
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
g.addEventListener = function () {}; g.MouseEvent = function () {}; g.Path2D = function (d) { this.d = d; };
/* the page: FlyByWire's map in its container, and canvases that write down what is painted on them */
var container = {children: [], insertBefore: function (e, next) { var at = this.children.indexOf(next); this.children.splice(at < 0 ? this.children.length : at, 0, e); e.parentNode = this; }};
var map = {name: 'map', parentNode: container}, canvases = [], painted = [], paints = 0, at = [0, 0], stack = [];
container.children.push(map);
var pen = {save: function () { stack.push([at, pen.strokeStyle, pen.lineWidth]); }, restore: function () { var s = stack.pop(); at = s[0]; pen.strokeStyle = s[1]; pen.lineWidth = s[2]; },
  setTransform: function () {}, clearRect: function () { painted = []; ++paints; }, clip: function (p) { check(/^M45,155/.test(p.d), 'the outline of the rose'); }, beginPath: function () { shape = null; },
  translate: function (x, y) { at = [at[0] + x, at[1] + y]; }, moveTo: function (x, y) { shape = ['line', x, y]; }, lineTo: function (x, y) { shape = shape || ['diamond']; shape.end = [x, y]; },
  rect: function () { shape = ['square']; }, arc: function () { shape = ['circle']; }, stroke: function () { put('stroke', shape[0]); }, fill: function () { put('fill', shape[0]); },
  fillText: function (t, x, y) { put('text', t, x, y); }, strokeText: function () {}};
var shape = null;
function put(how, what, x, y) { painted.push({how: how, what: what, x: at[0] - 384, y: at[1] - 384, dy: y, colour: String(how === 'stroke' ? pen.strokeStyle : pen.fillStyle)}); }
g.document = {createElement: function () { var e = {style: {}, getContext: function () { return pen; }}; canvases.push(e); return e; }, elementFromPoint: function () { return null; },
  querySelector: function (q) { return /canvas/.test(q) ? map : {frameCount: 1}; }, documentElement: {setAttribute: function () {}}};
function check(c, m) { if (!c) throw new Error('traffic layer check failed: ' + m); }
for (var k = 1; k < args.length; ++k) load(args[k]);
var trial = g.__a380xTrial, nd = g.__a380Nd, sent = [];
check(trial && nd && g.__a380NdTraffic, 'scripts loaded');
function Bus() {} Bus.prototype.send = function (topic, data) { sent.push([topic, data]); };
var bus = new Bus();
function sub(v) { return {get: function () { return v; }, set: function () {}}; }
var owner = {efisNdMode: 3, cursorVisible: sub(false), controlPanelVisible: sub(false),
  controlPanelRef: {instance: {activeDatabase: sub(''), store: {airports: sub([])}, navigraphAvailable: sub(false), activeTabIndex: sub(0)}},
  oansRef: {instance: {dataLoading: false, dataAirportIcao: sub(''), zoomLevelIndex: sub(0), data: null,
    markerManager: {crosses: {items: function () { return []; }}, flags: {items: function () { return []; }}}}}};
/* over 50 N 8 E, magnetic heading 88 and 2 degrees of variation: the true east is up; the third IR says otherwise */
var mode = 3, range = 1, valid = 1, ok = true, source = side;
function state(tcas) {
  var c = {mode: mode, range: range}, other = {mode: 3, range: 3}, v = {}, p = 'a380x/xp12/adirs/';
  var nav = {positionValid: true, lat: 50, lon: 8, magVar: 2, controls: side ? [other, c] : [c, other], pointers: [], radios: [], route: [{ident: 'A', lat: 50.1, lon: 8}], symbols: []};
  for (var ir = 1; ir <= 3; ++ir) { v[p + 'ir' + ir + '_nav_valid'] = v[p + 'ir' + ir + '_heading_valid'] = valid; v[p + 'ir' + ir + '_latitude_deg'] = 50; v[p + 'ir' + ir + '_longitude_deg'] = 8; v[p + 'ir' + ir + '_heading_deg'] = ir === 3 ? 268 : 88; }
  v[p + 'captain_ir_source'] = side ? 0 : source; v[p + 'first_officer_ir_source'] = side ? source : 1;
  if (tcas) nav.tcas = tcas;
  return {ok: ok, mode: 'native', values: v, words: {}, nav: nav};
}
function run(s) { trial.apply(s); sent = []; nd.onUpdate(bus, owner); return sent.filter(function (m) { return m[0] === 'traffic'; }); }
function v(name) { return trial.vars.get(name); }
function near(a, b) { return Math.abs(a - b) < 1; }
function visible() { return canvases.length > 0 && canvases[0].style.display !== 'none'; }
function texts() { return painted.filter(function (p) { return p.how === 'text'; }).map(function (p) { return p.what; }).join(' '); }

/* an older plugin: as before */
var out = run(state(null));
check(out.length === 1 && out[0][1].length === 0 && v('L:A32NX_TCAS_MODE') === 0, 'without tcas nothing changes');
/* mode 2, TRAF on for the captain only; the most dangerous one comes last */
var tcas = {mode: 2, ta: 0, fault: 0, on: [1, 0], list: [[12, 50.05, 8, 12, 0, 0], [13, 50, 8.05, 3, -700, 1], [14, 49.98, 8, 0, 499, 2], [11, 50.02, 8, -6, 700, 3]]};
out = run(state(tcas));
check(v('L:A32NX_TCAS_MODE') === 2 && v('L:A32NX_TCAS_TA_ONLY') === 0 && v('L:A32NX_TCAS_FAULT') === 0, 'messages');
check(out.length === 1, 'one sender');
check(out[0][1].length === (side ? 2 : 4), 'TRAF off keeps only TA and RA');
var last = out[0][1][out[0][1].length - 1];
check(last.ID === '11' && last.intrusionLevel === 3 && last.relativeAlt === -6 && last.vertSpeed === 700, 'values');
check(!Object.prototype.hasOwnProperty.call(bus, 'send'), 'the bus is as before');
check(nd.needsSnapshot() && nd.needsSnapshot() && !nd.needsSnapshot(), 'a picture of this frame and of the next, then none');
/* FlyByWire works the places out when a list arrives: in every frame, without a new picture when nothing moved */
check(run(state(tcas)).length === 1 && !nd.needsSnapshot(), 'every frame while there is traffic');
check(canvases.length === 0, 'ARC is drawn by the page');
tcas.on[side] = side ? 1 : 0; run(state(tcas)); nd.needsSnapshot(); check(nd.needsSnapshot(), 'TRAF pressed at the gate: seen at once');
tcas.on[side] = 1;
/* every mode and range: only ROSE LS and ROSE VOR need our canvas, never the airport map */
for (mode = 0; mode <= 4; ++mode) for (range = 0; range <= 7; ++range) {
  out = run(state(tcas));
  check(out.length === 1 && out[0][1].length === 4, 'the list for the page, mode ' + mode + ' range ' + range);
  check(visible() === (mode < 2 && range > 0), 'our canvas, mode ' + mode + ' range ' + range);
}
check(canvases.length === 1 && container.children.length === 2 && container.children[1] === canvases[0], 'one canvas, right above the map');
/* ROSE LS, 10 NM: 50 pixels each; north is on the left, east ahead */
mode = 0; range = 1; run(state(tcas));
var red = painted.filter(function (p) { return p.how === 'fill' && p.what === 'square'; }), amber = painted.filter(function (p) { return p.how === 'fill' && p.what === 'circle'; });
check(red.length === 2 && red[1].colour === '#ff0000' && near(red[1].x, -60.04) && near(red[1].y, 0), 'RA 1.2 NM on the left');
check(amber.length === 2 && amber[1].colour === '#e38c56' && near(amber[1].x, 60.04), 'TA 1.2 NM on the right');
var white = painted.filter(function (p) { return p.what === 'diamond' && p.colour === '#fff'; });
check(white.length === 3 && near(white[0].x, -150.1) && near(white[1].y, -96.5) && white[2].how === 'fill' && near(white[2].y, -96.5), 'others hollow, near ones filled');
check(texts() === '+12 +03 -00 -06', 'heights: ' + texts());
check(painted.filter(function (p) { return p.how === 'text'; }).map(function (p) { return p.dy; }).join() === '-12,-12,25.5,25.5', 'above when higher');
check(painted.filter(function (p) { return p.how === 'fill' && p.what === 'line'; }).length === 4, 'arrows from 500 ft/min on');
var before = paints; run(state(tcas)); check(paints === before, 'nothing moved: not painted again');
range = 2; run(state(tcas)); check(paints === before + 1 && near(painted.filter(function (p) { return p.what === 'square'; })[0].x, -30.02), 'another range');
/* beyond the rose: a threat stays at the edge, others are not shown; TRAF off leaves the threats */
range = 1; tcas.list = [[12, 50, 8.4, 5, 0, 1], [11, 50, 8.4, 5, 0, 3], [15, 49.5, 8, 5, 0, 2]]; run(state(tcas));
check(texts() === '+05 +05' && painted.filter(function (p) { return p.what === 'square'; }).every(function (p) { return near(p.x, 0) && near(p.y, -250); }), 'pinned ahead');
check(painted.filter(function (p) { return p.what === 'circle'; }).every(function (p) { return near(p.x, 340) && near(p.y, 0); }), 'pinned on the right');
tcas.on[side] = 0; tcas.list = [[12, 50.02, 8, 5, 0, 1], [11, 50.02, 8.02, 5, 0, 3]]; run(state(tcas)); check(texts() === '+05', 'TRAF off');
tcas.on[side] = 1;
/* the third IR on this side: its heading; no heading, no map: nothing; back again */
source = 2; run(state(tcas)); check(near(painted.filter(function (p) { return p.what === 'diamond'; })[0].x, 60.04), 'the selected IR');
valid = 0; run(state(tcas)); check(!visible(), 'no heading, no traffic'); valid = 1; source = side;
run(state(tcas)); check(visible(), 'back');
/* the plugin does not answer: gone */
ok = false; out = run(state(tcas)); check(out.length === 1 && !out[0][1].length && !visible(), 'without data nothing stays'); ok = true;
run(state(tcas)); check(visible(), 'back again');
out = run(state(null)); check(out.length === 1 && !out[0][1].length && !visible(), 'an older plugin takes over');
run(state(tcas));
/* gone: one empty list, then silence */
tcas.list = []; out = run(state(tcas));
check(out.length === 1 && out[0][1].length === 0 && !visible(), 'cleared');
check(run(state(tcas)).length === 0, 'silence without traffic');
/* standby and fault */
run(state({mode: 0, ta: 0, fault: 1, on: [1, 1], list: []}));
check(v('L:A32NX_TCAS_MODE') === 0 && v('L:A32NX_TCAS_FAULT') === 1, 'fault');
print('traffic layer ' + (side + 1) + ': passed');
