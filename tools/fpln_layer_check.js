/* SPDX-License-Identifier: GPL-3.0-or-later
 * JavaScriptCore check of the web ND's flight plan layer (native/avionics/xp-kit-nd/fpln-layer.js), loaded as in the
 * page: after the real bridge.js, native-bridge.js and every other layer it replaces messages of. The states come from
 * the plugin's own writer (test_xpkit_nd_data: nd_climb / nd_dirto_tmpy / nd_dirto_insert / nd_hdg .json). It drives
 * onUpdate with a recording bus and checks what reaches the FlyByWire bundle: one sender per topic, the solid / dashed /
 * temporary path, the constraints, the option symbols and everything the VerticalDisplay needs.
 * Run once per side: jsc fpln_layer_check.js -- <1|2> <folder with nd_*.json> <bridge.js> <native-bridge.js> <layers...>
 */
var g = this, args = arguments, side = args[0] === '2' ? 1 : 0, folder = args[1];
g.window = g;
g.location = {search: '?index=' + (side + 1) + '&duID=1', href: 'file:///xp-kit/nd.html?index=' + (side + 1) + '&duID=1', origin: 'file://'};
g.URLSearchParams = function (s) { this.s = String(s); };
g.URLSearchParams.prototype.get = function (k) { var m = new RegExp('[?&]' + k + '=([^&]*)').exec(this.s); return m ? m[1] : null; };
g.URL = function (name) { this.pathname = String(name).replace(/^[a-z]+:\/\/[^\/]*/, '').replace(/\?.*$/, ''); };
var clockMs = 1000, errors = [];
g.performance = {now: function () { return clockMs; }};
g.console = {log: function () {}, warn: function () {}, error: function (m) { errors.push(String(m)); }};
g.__A380_NATIVE = true;
g.__a380NdSource = 'bundle';
g.webkit = {messageHandlers: {a380: {postMessage: function () {}}}};
g.addEventListener = function () {};
g.MouseEvent = function () {};
function check(c, message) { if (!c) throw new Error('flight plan layer check failed: ' + message); }

/* the VD's canvases: what vd-layer.js paints is recorded as rectangles */
var painted = [];
function Canvas() { this.style = {}; this.dataset = {}; }
Canvas.prototype.getContext = function () {
  var self = {fillStyle: '', rects: [], setTransform: function () {}, clearRect: function () { painted = []; }, beginPath: function () { this.rects = []; },
    rect: function (x, y, w, h) { this.rects.push([x, y, w, h]); }, fill: function () { painted.push([this.fillStyle, this.rects]); }};
  return self;
};
var vdCanvas = new Canvas(), holder = {insertBefore: function (node) { node.isConnected = true; }};
vdCanvas.parentElement = holder;
g.document = {createElement: function () { return new Canvas(); }, elementFromPoint: function () { return null; },
  querySelector: function (s) { return s === 'canvas[width="540"][height="200"]' ? vdCanvas : s === 'a380x-nd' ? {frameCount: 1} : null; },
  documentElement: {setAttribute: function () {}}};
for (var k = 2; k < args.length; ++k) load(args[k]);
var trial = g.__a380xTrial, nd = g.__a380Nd;
check(trial && nd && g.__a380NdFpln && g.__a380NdPwp, 'scripts loaded');

var sent = [];
function Bus() {}
Bus.prototype.send = function (topic, data) { sent.push([topic, data]); };
var bus = new Bus();
function sub(value) { return {get: function () { return value; }, set: function () {}}; }
var owner = {efisNdMode: 3, cursorVisible: sub(false), controlPanelVisible: sub(false),
  controlPanelRef: {instance: {activeDatabase: sub(''), store: {airports: sub([])}, navigraphAvailable: sub(false), activeTabIndex: sub(0)}},
  oansRef: {instance: {dataLoading: false, dataAirportIcao: sub('')}}};
function read(name) {
  var s = JSON.parse(readFile(folder + '/nd_' + name + '.json'));
  s.ok = true; s.mode = 'native'; s.values = {}; s.words = {};
  return s;
}
function update(state) { trial.apply(state); sent = []; nd.onUpdate(bus, owner); check(!errors.length, errors.join('; ')); return sent; }
function all(topic) { return sent.filter(function (m) { return m[0] === topic; }); }
function last(topic) { var m = all(topic); return m.length ? m[m.length - 1][1] : undefined; }
function find(list, ident) { return (list || []).filter(function (s) { return s.ident === ident; })[0]; }
function near(a, b, tolerance) { return Math.abs(a - b) <= tolerance; }
var VD = 'vdSymbols_' + (side ? 'R' : 'L'), TARGET = 'a32nx_fms_vertical_target_profile', ACTUAL = 'a32nx_fms_vertical_actual_profile';
trial.vars.set('L:A32NX_VD_' + (side + 1) + '_RANGE_LOWER', 0);
trial.vars.set('L:A32NX_VD_' + (side + 1) + '_RANGE_UPPER', 20000);

/* climb in NAV / CLB to WPA, WPB, WPC (at or below 12000 ft, 250 kt), WPD */
var climb = read('climb');
update(climb);
['symbols', 'vectorsActive', 'vectorsDashed', 'vectorsMissed', 'vectorsTemporary', TARGET, ACTUAL, VD].forEach(function (topic) {
  check(all(topic).length === 1, topic + ' has one sender');
});
var path = last('vectorsActive'), symbols = last('symbols'), vd = last(VD), target = last(TARGET);
check(path.length === 4 || path.length === 5, 'the plan from the FROM waypoint on');
check(near(path[0].endPoint.lat, 50.6, 1e-6) && path.every(function (v) { return v.type === 0; }), 'the active leg first');
check(!last('vectorsDashed').length && !last('vectorsTemporary').length && !last('vectorsMissed').length, 'nothing dashed or temporary in NAV');
var a = find(symbols, 'WPA'), c = find(symbols, 'WPC');
check((a.type & 128) && (a.type & 4096) && !a.constraints, 'WPA is the TO waypoint (white)');
check(!(c.type & 128) && (c.type & 4096) && (c.type & 1024) && (c.type & 131072), 'WPC: a circle, magenta as it is met');
check(side ? !c.constraints : c.constraints.join(' ') === '-FL120 250KT', 'CSTR: ' + c.constraints);
check(find(symbols, 'EDDF') && find(symbols, 'KORD') && symbols.filter(function (s) { return s.ident === 'KORD'; }).length === 1, 'both airports once');
var options = symbols.filter(function (s) { return s.type & 256; });
check(side ? options.length === 106 && climb.nav.opt[1].length === 200 && options.every(function (s) { return s.type === (8 | 256); })
  : options.length === 2 && options.every(function (s) { return s.type === (16 | 256); }), 'option symbols: ' + options.length);
check(symbols.filter(function (s) { return s.typePwp; }).length === climb.nav.pseudo.length, 'pseudo waypoints kept');
/* the VerticalDisplay of the bundle draws only symbols with both values */
check(vd.length >= 4 && vd.every(function (s) { return s.distanceFromAirplane && s.predictedAltitude; }), 'VD waypoints');
a = find(vd, 'WPA'); c = find(vd, 'WPC');
check((a.type & 128) && near(a.distanceFromAirplane, 25.8, 0.1) && !a.altConstraint, 'VD: WPA white at 25.8 NM');
check(c.altConstraint.altitudeDescriptor === '-' && c.altConstraint.altitude1 === 12000 && c.isAltitudeConstraintMet === true
  && c.predictedAltitude === 12000, 'VD: WPC below 12000 ft');
check(target[0].distanceFromAircraft === 0 && target[0].altitude === 4000 && last(ACTUAL).length > 1, 'VD: the paths');
target.forEach(function (p, i) { check(!i || p.distanceFromAircraft > target[i - 1].distanceFromAircraft, 'VD path ascending'); });
var edge = target.filter(function (p) { return p.distanceFromAircraft > 40 * 1.2; })[0];
check(near(edge.distanceFromAircraft, 48.1, 0.01), 'VD: a point just beyond 1.2 times the range scales it');
check(trial.vars.get('L:A32NX_FMA_VERTICAL_MODE') === 22 && trial.vars.get('L:A32NX_FG_ALTITUDE_CONSTRAINT') === 12000, 'CLB below a constraint');
check(painted.length === 2 && painted[1][0] === '#6f330f' && painted[1][1].length === 96 && near(painted[1][1][0][1], 200 * (1 - 819 / 20000), 0.5),
  'VD terrain: 96 brown columns');
check(nd.needsSnapshot() === true, 'the new picture is captured');

/* repeated for a moment after a change (the VD only paints on these messages), then quiet */
clockMs += 120; update(climb);
check(all(VD).length === 1 && all(TARGET).length === 1 && !all('symbols').length, 'VD repainted while the map settles');
clockMs += 2000; update(climb); nd.needsSnapshot();
clockMs += 120; update(climb);
check(!sent.length, 'then nothing is sent again: ' + sent.map(function (m) { return m[0]; }));
climb.nav.controls[side].range = 2;
update(climb);
check(all(VD).length === 1 && all(TARGET).length === 1, 'a new range repaints at once');

/* the plan changed, its predictions come with the next frame: the old ones stay */
var pending = read('climb'); pending.nav.pred = null; delete pending.nav.vdProfile;
pending.nav.route = pending.nav.route.slice(0, 5);
clockMs += 500; update(pending);
check(all('vectorsActive').length === 1 && !all('symbols').length && !all(VD).length && !all(TARGET).length, 'no picture without predictions');

/* DIR TO WPC before the insertion: dashed yellow from the aircraft, the active plan stays */
var dirto = read('dirto_tmpy');
clockMs += 500; update(dirto);
var temporary = last('vectorsTemporary');
check(temporary.length >= 1 && near(temporary[0].startPoint.lat, dirto.nav.lat, 0.001) && near(temporary[0].startPoint.long, dirto.nav.lon, 0.001)
  && near(temporary[0].endPoint.lat, 51.8, 1e-6), 'the temporary path starts at the aircraft');
check(near(last('vectorsActive')[0].endPoint.lat, 50.6, 1e-6), 'the active plan is still to WPA');
check(last('symbols').filter(function (s) { return s.ident === 'WPC'; }).length === 1 && (find(last('symbols'), 'WPA').type & 128), 'WPC once, WPA still TO');

/* inserted: a solid line from the aircraft to WPC */
var inserted = read('dirto_insert');
clockMs += 500; update(inserted);
check(!last('vectorsTemporary').length, 'the temporary path goes');
path = last('vectorsActive');
check(near(path[0].startPoint.lat, inserted.nav.lat, 0.001) && near(path[0].endPoint.lat, 51.8, 1e-6), 'DIR TO: solid from the aircraft');
check((find(last('symbols'), 'WPC').type & 128) && !find(last('symbols'), 'WPA') && (find(last(VD), 'WPC').type & 128), 'WPC is the TO waypoint on both displays');

/* HDG: the plan dashed, null makes the bundle draw its track line */
var hdg = read('hdg');
clockMs += 500; update(hdg);
check(last('vectorsActive') === null && last('vectorsDashed').length >= 1, 'HDG: dashed plan and track line');

/* an RF leg, a hold, the missed approach and an OFFSET */
var drawn = g.__a380NdFpln.vectors([
  {ident: 'A', lat: 50, lon: 8, e: 1, active: true, start: [49, 8]},
  {ident: 'B', lat: 51, lon: 9, e: 2, arc: [50, 8, 50, 9, -90]},
  {ident: 'C', lat: 51, lon: 9, e: 2, hold: [51, 9, 5, 2], rev: [90, 1]},
  {ident: 'D', lat: 52, lon: 9, e: 4, start: [51, 9], ofs: [[51, 9.1], [52, 9.1]]},
  {ident: 'E', lat: 53, lon: 9, e: 5, start: [52, 9], m: 1}], true);
check(drawn.path.length === 1 + 1 + 4 + 1 && drawn.original.length === 1 && drawn.missed.length === 1, 'RF, hold, OFFSET, missed approach');
check(drawn.path[1].type === 1 && drawn.path[1].sweepAngle === -90 && drawn.path[1].centrePoint.long === 9, 'RF arc to the left');
check(drawn.path[3].type === 1 && drawn.path[3].sweepAngle === 180 && near(drawn.path[2].startPoint.long, 9 - 5 / 60 / Math.cos(51 * Math.PI / 180), 0.002)
  && drawn.path[3].endPoint.lat < 51 - 3.9 / 60, 'hold: inbound 090, right turns (to the south)');

/* an older plugin (no nav.fm): the bridge's own messages pass */
var old = read('climb'); delete old.nav.fm; old.nav.controls[side].option = 0;
clockMs += 500; update(old);
check(all('symbols').length >= 1 && all('vectorsActive').length >= 1 && !all(VD).length, 'older state passes through');
print('FLIGHT PLAN LAYER OK (' + (side ? 'F/O' : 'captain') + '): ' + symbols.length + ' symbols, ' + options.length + ' of the option keys, '
  + vd.length + ' on the VD');
