/* SPDX-License-Identifier: GPL-3.0-or-later
 * The flyPad's landing distance method (xp-kit-flypad/src/landing.ts) with A320 data against FlyByWire's A320
 * calculator, which interpolates the handbook's tables. Results: docs/LANDING_PERF.md.
 *   node tools/flypad_landing_check.mjs <folder with fbw (FlyByWire's source) and node_modules>
 * Fails when a reference case (68 t, CONF FULL, VLS, sea level, calm) is more than 5 % off, or when the weather fields
 * taken from a METAR are wrong. */
import { existsSync } from 'node:fs';
import { createRequire } from 'node:module';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const workspace = process.argv[2];
if (!workspace || !existsSync(path.join(workspace, 'fbw'))) {
  console.error('usage: node tools/flypad_landing_check.mjs <folder with fbw and node_modules>');
  process.exit(2);
}
const here = path.dirname(fileURLToPath(import.meta.url));
const esbuild = createRequire(path.join(path.resolve(workspace), 'package.json'))('esbuild');
const fbw = path.join(path.resolve(workspace), 'fbw');
/* the two modules need only these parts of FlyByWire's libraries; every approach speed below is given */
const stubs = {
  '@flybywiresim/fbw-sdk': `export * from '${fbw}/fbw-common/src/systems/shared/src/performance/landing';
    export const MathUtils = { DEGREES_TO_RADIANS: Math.PI / 180, normalise360: (a) => ((a % 360) + 360) % 360 };`,
  '@shared/OperatingSpeeds': `export const ApproachConf = { CONF_3: 4, CONF_FULL: 5 };
    export const SpeedsLookupTables = { getApproachVls: () => 0 };`,
};
const bundle = await esbuild.build({
  stdin: {
    contents: `export * from '${path.join(here, '../native/avionics/xp-kit-flypad/src/landing.ts')}';
      export { A320251NLandingCalculator } from '${fbw}/fbw-a32nx/src/systems/shared/src/performance/a32nx_landing.ts';
      export { parseMetar } from '${fbw}/fbw-common/src/systems/shared/src/parseMetar.ts';`,
    resolveDir: fbw, loader: 'ts',
  },
  bundle: true, write: false, format: 'esm', platform: 'neutral', logLevel: 'error',
  plugins: [{
    name: 'stubs',
    setup(build) {
      build.onResolve({ filter: /^@/ }, ({ path: name }) => (stubs[name] ? { path: name, namespace: 'stub' } : undefined));
      build.onLoad({ filter: /./, namespace: 'stub' }, ({ path: name }) => ({ contents: stubs[name], resolveDir: fbw, loader: 'ts' }));
    },
  }],
});
const { A320251NLandingCalculator, A380, LandingCalculator, landingWeather, parseMetar } =
  await import(`data:text/javascript;base64,${Buffer.from(bundle.outputFiles[0].text).toString('base64')}`);

const CONDITIONS = ['Dry', 'Good', 'Good-Medium', 'Medium', 'Medium-Poor', 'Poor'];
const MODES = ['max', 'medium', 'low'];
/* A320 VLS by weight, 40 to 80 t; [CONF 3, CONF FULL] */
const VLS = [[116, 118, 124, 130, 136, 141, 146, 151, 155], [116, 116, 116, 120, 125, 130, 135, 139, 143]];
const vls = (flaps, weight) => {
  const at = weight / 5000 - 8;
  const i = Math.min(7, Math.floor(at));
  return VLS[flaps][i] + (VLS[flaps][i + 1] - VLS[flaps][i]) * (at - i);
};
const run = (calculator, condition, { weight = 68000, flaps = 1, faster = 0, speed, wind = 0, reverse = false, elevation = 0,
  temperature = 15, slope = 0, overweight = false, autoland = false } = {}) =>
  calculator.calculateLandingDistances(weight, flaps, condition, speed ?? vls(flaps, weight) + faster, 0, wind, 0, reverse,
    elevation, temperature, slope, overweight, 1013.25, autoland);

/* The A320's data; the grip of every runway condition comes from its reference case with maximum manual braking */
const grip = {};
const handbook = new A320251NLandingCalculator();
const method = new LandingCalculator({
  vls, grip, reverse: 52000,
  manual: { decel: Infinity, from: 1 }, medium: { decel: 3, from: 2 }, low: { decel: 1.7, from: 2 },
});
CONDITIONS.forEach((_, condition) => {
  const wanted = run(handbook, condition).maxAutobrakeDist;
  let [low, high] = [0.3, 9];
  for (let i = 0; i < 40; ++i) {
    grip[condition] = (low + high) / 2;
    if (run(method, condition).maxAutobrakeDist > wanted) low = grip[condition]; else high = grip[condition];
  }
});
console.log(`A320 grip, m/s2: ${CONDITIONS.map((name, i) => `${name} ${grip[i].toFixed(2)}`).join(', ')}\n`);

const cases = {
  reference: {}, 'CONF 3': { flaps: 0 }, 'VLS + 10 kt': { faster: 10 }, '55 t': { weight: 55000 }, '78 t': { weight: 78000 },
  '5000 ft, ISA + 20': { elevation: 5000, temperature: 25 }, 'tail wind 10 kt': { wind: -10 }, reversers: { reverse: true },
  'slope -1 %': { slope: -1 }, autoland: { autoland: true }, 'overweight procedure, 70 t': { weight: 70000, overweight: true },
};
let failed = false;
console.log('Difference to FlyByWire\'s A320 calculator in %, maximum manual / medium / low');
console.log(''.padEnd(28) + CONDITIONS.map((name) => name.padEnd(15)).join(''));
for (const [name, values] of Object.entries(cases)) {
  const row = CONDITIONS.map((_, condition) => {
    const [wanted, got] = [run(handbook, condition, values), run(method, condition, values)];
    const off = MODES.map((mode) => (got[`${mode}AutobrakeDist`] / wanted[`${mode}AutobrakeDist`] - 1) * 100);
    if (name === 'reference' && off.some((x) => Math.abs(x) > 5)) failed = true;
    return off.map((x) => x.toFixed(0)).join(' / ').padEnd(15);
  });
  console.log(name.padEnd(28) + row.join(''));
}

console.log('\nA380, 386 t, CONF FULL, 143 kt, sea level, ISA, calm: maximum manual / AUTO BRK 3 / AUTO BRK LO, m');
const a380 = new LandingCalculator(A380);
for (const reverse of [false, true]) {
  CONDITIONS.forEach((name, condition) => {
    const got = run(a380, condition, { weight: 386000, speed: 143, reverse });
    console.log(`${name}${reverse ? ', reversers' : ''}`.padEnd(28) + MODES.map((mode) => got[`${mode}AutobrakeDist`]).join(' / '));
  });
}

console.log('\nWeather fields from a METAR, magnetic variation 2 E, runway 090');
const reports = [
  ['EDDF 181150Z 24012G25KT 9999 SCT030 M02/M05 Q1009', '238/12', 238, 12, -2, 1009],
  ['KLAX 181153Z VRB04KT 10SM FEW012 17/13 A2992', 'TL4', 90, -4, 17, 1013],
  ['UUEE 181130Z 01003MPS 6000 OVC008 00/M01 Q1020', '008/06', 8, 6, 0, 1020],
  ['EGLL 181150Z 27015KT 240V300 9999 SCT030 10/05 Q1013', '268/15', 268, 15, 10, 1013],   /* a range is no variable wind */
  ['EGLL 181150Z AUTO /////KT 9999 SCT030 10/05', undefined, undefined, undefined, 10, undefined],
  ['EGLL 181150Z AUTO 00000KT 9999', '358/00', 358, 0, undefined, undefined],
];
for (const [report, ...wanted] of reports) {
  const { windEntry, windDirection, windMagnitude, temperature, pressure } = landingWeather(parseMetar(report), 2, 90);
  const got = [windEntry, windDirection, windMagnitude, temperature, pressure === undefined ? undefined : Math.round(pressure)];
  const same = got.every((value, i) => value === wanted[i]);
  if (!same) failed = true;
  console.log(`${same ? 'ok   ' : 'WRONG'} ${report}: ${got.map((value) => value ?? '-').join(', ')}`);
}
process.exit(failed ? 1 : 0);
