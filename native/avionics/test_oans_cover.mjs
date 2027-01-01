/* SPDX-License-Identifier: GPL-3.0-or-later
 * xp-kit-nd/oans-xwb-layer.js: the page under the airport map is hidden exactly while the opaque map covers it, the map of a
 * parked aircraft does not stay when its position is lost, an airport without a map says why, and every letter that is drawn
 * is in the display font.
 * The real file runs behind the real native-bridge.js on a page of a few fake elements, and the display helper is a list of
 * answers.   node test_oans_cover.mjs */
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const sources = ['native-bridge', 'oans-xwb-layer'].map((name) => fs.readFileSync(new URL(`./xp-kit-nd/${name}.js`, import.meta.url), 'utf8'));

/* the characters of the display font that have a picture; its list has many more, and they are empty */
function drawable(file) {
  const d = fs.readFileSync(new URL(file, import.meta.url)), at = {}, all = new Set([' ']);
  for (let k = 0; k < d.readUInt16BE(4); k++) at[d.toString('latin1', 12 + 16 * k, 16 + 16 * k)] = d.readUInt32BE(20 + 16 * k);
  const long = d.readInt16BE(at.head + 50), loca = (glyph) => (long ? d.readUInt32BE(at.loca + 4 * glyph) : 2 * d.readUInt16BE(at.loca + 2 * glyph));
  for (let k = 0; k < d.readUInt16BE(at.cmap + 2); k++) {
    const t = at.cmap + d.readUInt32BE(at.cmap + 8 + 8 * k), n = d.readUInt16BE(t + 6);   // n: twice the number of ranges
    if (d.readUInt16BE(t) !== 4) continue;
    for (let e = t + 14; e < t + 14 + n; e += 2) {
      const first = d.readUInt16BE(e + n + 2), add = d.readUInt16BE(e + 2 * n + 2), far = d.readUInt16BE(e + 3 * n + 2);
      for (let c = first; c <= d.readUInt16BE(e) && c < 0xffff; c++) {
        const listed = far ? d.readUInt16BE(e + 3 * n + 2 + far + 2 * (c - first)) : c, glyph = far && !listed ? 0 : (listed + add) & 0xffff;
        if (glyph && loca(glyph + 1) > loca(glyph)) all.add(String.fromCharCode(c));
      }
    }
  }
  return all;
}
const LETTERS = drawable('./fonts/FBW-Display-EIS-A380.ttf');
assert.ok(LETTERS.has('A') && LETTERS.has('°') && !LETTERS.has('a') && !LETTERS.has('Ö'), 'the font file is read rightly');

function page({ fails = () => false, answers = {} } = {}) {   // answers: ICAO -> the helper's map, or the reason why there is none
  const texts = [], asked = [], posts = [], below = [], errors = [];
  const context2d = new Proxy({}, { get: (target, key) => key in target ? target[key]
    : key === 'measureText' ? () => ({ width: 10 })
    : (...args) => { if (key === 'fillText') { texts.push(args[0]); for (const c of args[0]) if (!LETTERS.has(c)) errors.push('a gap for ' + c + ' in ' + args[0]); }
      if (fails(key)) throw new Error('drawing failed at ' + key); return { addColorStop() {} }; } });
  const element = (name) => ({ name, style: {}, dataset: {}, isConnected: true, addEventListener() {}, setAttribute() {}, getContext: () => context2d });
  const body = { children: [element('ND_CONTENT'), element('btv')], appendChild(e) { this.children.push(e); } };
  const document = { body, documentElement: element('html'), getElementById: () => body.children[0], createElement: element, querySelector: () => ({ frameCount: 1 }) };
  const helper = (data) => {
    posts.push(data);
    if (data.type !== 'a380x-airport') return;
    const a = answers[data.icao];
    asked.push(data.icao);
    setImmediate(() => (typeof a === 'string' ? window.__a380Nd.airportResult(data.id, a, null) : window.__a380Nd.airportResult(data.id, null, a)));
  };
  const window = { __a380xTrial: { state: {}, vars: new Map(), apply() {} }, __xphfbw: {}, devicePixelRatio: 1, addEventListener() {},
    webkit: { messageHandlers: { a380: { postMessage: helper } } } };
  const cell = () => ({ set() {}, get: () => 0 });   // of FlyByWire's page only what the bridge touches
  const flyByWire = { cursorVisible: cell(), oansRef: { instance: { dataLoading: true, loadAirportMap: (icao) => below.push(icao) } },
    controlPanelRef: { instance: { activeDatabase: cell(), navigraphAvailable: cell(), store: { airports: cell() } } } };
  const context = vm.createContext({ window, document, location: { search: '?index=1' }, URLSearchParams, performance: { now: () => 1000 },
    Path2D: class { addPath() {} moveTo() {} lineTo() {} closePath() {} }, console: { error: (...a) => errors.push(a.join(' ')), log() {} }, setTimeout: () => 0 });
  for (const source of sources) vm.runInContext(source, context);
  const nd = window.__a380Nd;
  return { nd, window, body, errors, flyByWire, texts, asked, below, layer: window.__a380NdOansXwb,
    show(state) { window.__a380xTrial.state = state; texts.length = 0; nd.onUpdate({ send() {} }, flyByWire); },
    posts: (type) => posts.filter((data) => data.type === type),
    displayAirport() { this.layer.C.hit.find(({ r }) => r?.[0] === 90 && r[2] === 212).fn(); },   // the key of the panel
    hidden: () => body.children.filter((e) => e.style.visibility === 'hidden').map((e) => e.name),
    map: () => body.children.find((e) => e.name === 'canvas') };
}
const state = (range, more = {}) => ({ ok: true, values: {}, nav: { controls: [{ range, mode: 3, zoom: 2, powered: true }, {}], airport: '' }, ...more });

let p = page();
p.show(state(3));
assert.deepEqual(p.hidden(), [], 'the normal ND is not touched');
p.show(state(0));
assert.equal(p.errors.length, 0, p.errors[0]);
assert.equal(p.map().style.display, '');
assert.deepEqual(p.hidden(), ['ND_CONTENT', 'btv'], 'everything but the map is hidden');
p.show(state(3));
assert.equal(p.map().style.display, 'none');
assert.deepEqual(p.hidden(), [], 'the page is back');
for (const off of [state(0, { ok: false }), state(0, { values: { 'a380x/xp12/du/captain_nd': 0 } })]) {
  p.show(state(0)); assert.equal(p.hidden().length, 2);
  p.show(off); assert.deepEqual(p.hidden(), [], 'no data or a dark display: the page is back');
}
/* the canvases of FlyByWire's map: no memory while they are covered, also those of the next airport; back, and painted again, if
   the map that covers them cannot be drawn */
{
  let broken = false;
  const q = page({ fails: (key) => broken && key === 'fillRect' });
  const canvases = [[7000, 4000], [3500, 2000]].map(([width, height]) => ({ width, height })), fbw = q.flyByWire.oansRef.instance;
  const size = () => canvases.map((c) => [c.width, c.height]);
  Object.assign(fbw, { layerCanvasRefs: canvases.map((instance) => ({ instance })), lastLayerDrawnIndex: 5, lastFeatureDrawnIndex: 7 });
  q.show(state(3)); assert.deepEqual(size(), [[7000, 4000], [3500, 2000]], 'not covered');
  q.show(state(0)); assert.deepEqual(size(), [[0, 0], [0, 0]], 'covered');
  canvases[0].width = 6000; canvases[0].height = 5000;
  q.show(state(0)); assert.deepEqual(size(), [[0, 0], [0, 0]], 'the next airport');
  q.show(state(3)); assert.deepEqual([size(), fbw.lastLayerDrawnIndex], [[[0, 0], [0, 0]], 5], 'no range of the ND shows them');
  broken = true;
  q.show(state(0)); assert.deepEqual([size(), fbw.lastLayerDrawnIndex, fbw.lastFeatureDrawnIndex], [[[6000, 5000], [3500, 2000]], 0, 0], 'needed again');
  assert.deepEqual([q.errors.length, q.hidden().length], [1, 0]);
}
/* nothing but the validity of the position changes: a new picture, with the reason (and back) */
const parked = (positionValid) => { const s = state(0); Object.assign(s.nav, { lat: 50, lon: 8.5, positionValid }); return s; };
for (let k = 0; k < 3; k++) { p.nd.needsSnapshot(); p.show(parked(true)); }
assert.equal(p.nd.needsSnapshot(), false, 'parked: no new picture');
p.show(parked(false));
assert.ok(p.texts.includes('MAP NOT AVAIL') && p.nd.needsSnapshot(), 'the position is lost: ' + p.texts);
p.show(parked(true));
assert.ok(!p.texts.includes('MAP NOT AVAIL') && p.nd.needsSnapshot(), 'the position is back');
/* the two lines at the lower edge come from messages-layer.js: drawn with and without an airport, and a new picture with a new line */
let lines = [['TA ONLY', 'white'], ['NAV PRIMARY LOST', 'amber']];
p.window.__a380NdMessages = { lines: () => lines };
p.texts.length = 0; p.show(parked(true));
assert.ok(p.texts.includes('TA ONLY') && p.texts.includes('NAV PRIMARY LOST') && p.nd.needsSnapshot(), 'both lines: ' + p.texts);
p.texts.length = 0; p.show(parked(true));
assert.ok(!p.texts.length && !p.nd.needsSnapshot(), 'the same lines: the same picture');
p.window.__a380NdOansXwb.view.msg = 'BTV RWY 27L'; p.window.__a380NdOansXwb.view.msgT = performance.now();
p.texts.length = 0; p.show(parked(true));
assert.ok(p.texts.includes('BTV RWY 27L') && p.texts.includes('TA ONLY') && !p.texts.includes('NAV PRIMARY LOST'), 'the answer to a click takes the lower line for four seconds');
p.window.__a380NdOansXwb.view.msg = ''; lines = [null, null];
p.texts.length = 0; p.show(parked(true));
assert.ok(p.texts.length && !p.texts.includes('TA ONLY') && p.nd.needsSnapshot(), 'gone');
/* drawing that fails before the map is filled: FlyByWire's own map stays in view */
p = page({ fails: (key) => key === 'fillRect' });
p.show(state(0));
assert.equal(p.errors.length, 1);
assert.deepEqual(p.hidden(), [], 'a map that is not filled hides nothing');
/* drawing that fails later: the map is opaque already */
p = page({ fails: (key) => key === 'fillText' });
p.show(state(0));
assert.equal(p.errors.length, 1);
assert.equal(p.hidden().length, 2);
p.show(state(3));
assert.deepEqual(p.hidden(), []);

/* ---- airports without a map, and buildings that come later ---- */
const near = (icao, ...others) => {
  const s = parked(true);
  return Object.assign(s, { nav: { ...s.nav, airport: icao, airports: [icao, ...others].map((idarpt, k) => ({ idarpt, coordinates: { lat: 50 + k / 10, lon: 8.5 } })) } });
};
const map = (more) => ({ catalogue: { name: 'TESTFIELD', city: 'CITY', iata: 'TST', coordinates: { lat: 50, lon: 8.5 } }, metric: {}, ...more,
  xwb: { rwys: [{ w: 45, id1: '09', id2: '27', x1: -1000, y1: 0, x2: 1000, y2: 0, disp1: 0, disp2: 0, blast1: 0, blast2: 0 }], polys: [[1, [0, 100, 100, 100, 100, 200, 0, 200]]],
    cl: [[0, 50, 100, 50]], dy: [], ws: [], wd: [], hold: [], edges: [], vac: [], stand_areas: [], stand_lbls: [], apron_tw: [], cx: 0, cy: 0, extent: 2000, n_nodes: 0 } });
const shown = async (p, s) => { p.show(s); await new Promise(setImmediate); p.show(s); assert.deepEqual(p.errors, []); return p.texts; };
const has = (texts, ...wanted) => wanted.every((t) => texts.includes(t));
const TRIES = 'DISPLAY AIRPORT TRIES AGAIN';

/* too slow: the reason, one try only, one line for the log; the key reads it again, and FlyByWire's map gets it then too */
const answers = { LFBO: 'slow: more than 60 s' };
p = page({ answers });
let waiting = true;
assert.ok(has(await shown(p, near('LFBO')), 'LFBO MAP NOT AVAIL', 'READING TOOK TOO LONG', TRIES), String(p.texts));
p.nd.airport('LFBO').finally(() => { waiting = false; });
for (let k = 0; k < 20; k++) await shown(p, near('LFBO'));
assert.deepEqual(p.asked, ['LFBO'], 'an airport that failed is not read again and again');
assert.deepEqual(p.posts('a380x-error').map((e) => e.text), ['Airport map LFBO: more than 60 s']);
assert.ok(waiting && !p.below.length, "FlyByWire's map gets no error, it would call it one of the page");
answers.LFBO = map();
p.displayAirport();
assert.ok(!has(await shown(p, near('LFBO')), 'NO AIRPORT DISPLAYED'));
assert.equal(p.layer.airport.icao, 'LFBO');
assert.deepEqual([p.asked, p.below], [['LFBO', 'LFBO'], ['LFBO']]);
/* an airport of the list that cannot be shown: the map that was there comes back, with the reason */
Object.assign(p.layer.view, { panel: true, tab: 'ARPT', asel: 'ZZZZ' });
answers.ZZZZ = 'missing: in no scenery pack';
p.show(near('LFBO')); p.displayAirport();
assert.ok(has(await shown(p, near('LFBO')), 'ZZZZ: NOT IN THE SCENERY') && !p.texts.includes('NO AIRPORT DISPLAYED'), String(p.texts));
assert.equal(p.layer.airport.icao, 'LFBO');
/* the nearest one is a heliport: the next one, and FlyByWire's map is free when that is the nearest; Windows says it this way */
for (const none of ['runway: no runway in the scenery', { problem: 'runway: no runway in the scenery' }]) {
  p = page({ answers: { LFHP: none, LFBO: map() } });
  p.nd.airport('LFHP');
  await shown(p, near('LFHP', 'LFBO')); await shown(p, near('LFHP', 'LFBO'));
  assert.equal(p.layer.airport?.icao, 'LFBO');
  assert.deepEqual(p.below, []);
  await shown(p, near('LFBO'));
  assert.deepEqual(p.below, ['']);
  p = page({ answers: { LFHP: none } });
  assert.ok(has(await shown(p, near('LFHP')), 'LFHP MAP NOT AVAIL', 'NO RUNWAY IN THE SCENERY') && !p.texts.includes(TRIES), 'that would not help');
}
/* the key asks again, whichever way the helper says no: as an error (Mac) or as an answer (Windows) */
for (const none of ['broken: the scenery cannot be read', { problem: 'broken: the scenery cannot be read' }]) {
  const given = { LFBO: none };
  p = page({ answers: given });
  assert.ok(has(await shown(p, near('LFBO')), 'SCENERY CANNOT BE READ', TRIES), String(p.texts));
  given.LFBO = map();
  p.displayAirport();
  await shown(p, near('LFBO'));
  assert.deepEqual([p.asked, p.layer.airport?.icao], [['LFBO', 'LFBO'], 'LFBO'], 'read again');
}
/* the second airport of a flight: the key tries what the text says, not the airport that was shown before; no such text once
   the pilot has chosen another one, because the key is for that one then */
p = page({ answers: { LFBO: map(), LFPG: 'slow: more than 60 s' } });
await shown(p, near('LFBO'));
assert.ok(has(await shown(p, near('LFPG')), 'LFPG MAP NOT AVAIL', TRIES), String(p.texts));
p.displayAirport(); await shown(p, near('LFPG'));
assert.deepEqual(p.asked, ['LFBO', 'LFPG', 'LFPG']);
p.layer.view.asel = 'LFBO'; p.show(near('LFPG'));
assert.ok(has(p.texts, 'LFPG MAP NOT AVAIL') && !p.texts.includes(TRIES), String(p.texts));
/* a flight along many airports: the page keeps the last maps, not all of them, and both maps of one airport share one question */
p = page({ answers: Object.fromEntries([...'ABCDEFGH'].map((c) => ['LF' + c, map()])) });
for (const c of 'ABCDEFGH') { p.nd.airport('LF' + c); await shown(p, near('LF' + c)); }
assert.equal(p.asked.length, 8);
p.nd.airport('LFH'); p.nd.airport('LFG');
assert.equal(p.asked.length, 8, 'the last two are still there');
await p.nd.airport('LFA');
assert.equal(p.asked.length, 9, 'the first one is not kept for the rest of the flight');
/* the page was loaded again (its process had ended) while the helper still read for the one before: that answer is for nobody */
const [first, second] = [page(), page({ answers: { LFPG: map() } })];
first.show(near('LFBO')); second.show(near('LFPG'));
second.nd.airportResult(first.posts('a380x-airport')[0].id, null, map());
await shown(second, near('LFPG'));
assert.deepEqual([second.layer.airport?.icao, first.posts('a380x-airport')[0].id === second.posts('a380x-airport')[0].id], ['LFPG', false]);
for (const [reason, text] of [['large: more than 400 MB of memory', 'TOO LARGE TO READ'], ['broken: the scenery cannot be read', 'SCENERY CANNOT BE READ'],
  ['failed: signal 9', 'MAP READER FAILED'], ['Expecting value: line 1', 'MAP READER FAILED']]) {
  p = page({ answers: { LFBO: reason } });
  assert.ok(has(await shown(p, near('LFBO')), text), String(p.texts));
}
/* the buildings: asked for with the map's surroundings, drawn when they come, and the map does not wait for them */
const house = (plysttyp) => ({ properties: { plysttyp }, geometry: { coordinates: [[[0, 0], [9, 0], [9, 9], [0, 0]]] } });
p = page({ answers: { LFBO: map({ around: [49.9, 8.4, 50.1, 8.6] }) } });
await shown(p, near('LFBO'));
assert.equal(JSON.stringify(p.posts('a380x-airport-buildings')), JSON.stringify([{ type: 'a380x-airport-buildings', icao: 'LFBO', where: [50, 8.5, 49.9, 8.4, 50.1, 8.6] }]));
p.nd.airportBuildings('EDDF', [house(1)]);
assert.equal(p.layer.airport.bldText, 'READING', 'those of another airport');
p.nd.needsSnapshot(); p.nd.airportBuildings('LFBO', [house(1), house(0), house(0)]); p.show(near('LFBO'));
assert.ok(p.layer.airport.bldText === 'OSM 1 TERM 2 BLDG' && p.nd.needsSnapshot());
p.nd.airportBuildings('LFBO', null);
assert.equal(p.layer.airport.bldText, 'NONE (NEEDS PYTHON 3)');
p = page({ answers: { LFBO: map({ metric: { verticalpolygonalstructure: { features: [house(0)] } } }) } });   // Windows: with the map
await shown(p, near('LFBO'));
assert.deepEqual([p.layer.airport.bldText, p.posts('a380x-airport-buildings')], ['OSM 0 TERM 1 BLDG', []]);
/* names of the scenery with letters that the display font does not have: drawn with those it has, and kept as they are */
const named = map();
Object.assign(named.catalogue, { city: 'Søderström / Гогланд', name: 'Ærø' });
named.xwb.edges = [[-900, 50, 900, 50, 0, 'Apron Øst', 20], [-900, 90, 900, 90, 0, '??', 20]];
named.xwb.stand_lbls = [[50, 150, 'Umeå #1'], [90, 150, '!']];
named.source = 'Old Séries';
p = page({ answers: { LFBO: named } });
const closest = near('LFBO');
closest.nav.controls[0].zoom = 0;
assert.ok(has(await shown(p, closest), 'SODERSTROM', 'APRON OST', 'UMEA 1'), String(p.texts));
assert.deepEqual([p.layer.airport.lbl.map((e) => e.name), p.layer.airport.standLbls.map((l) => l.text)], [['Apron Øst'], ['Umeå #1']]);
for (const tab of ['MAP', 'LDG', 'ARPT', 'STAT']) {
  Object.assign(p.layer.view, { panel: true, tab });
  p.show(closest);
  assert.ok(p.texts.length > 20 && !p.errors.length, tab + ': ' + p.errors);
}
assert.ok(p.texts.includes('OLD SERIES'), String(p.texts));
named.catalogue.city = 'Гогланд';
p = page({ answers: { LFBO: named } });
assert.ok(has(await shown(p, closest), 'AERO'), 'nothing of the city can be written: ' + p.texts);
console.log('oans cover: ok');
