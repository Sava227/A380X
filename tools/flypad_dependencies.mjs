/* SPDX-License-Identifier: GPL-3.0-or-later
 * Lists every simulator variable, saved setting and simulator service named in the FlyByWire sources that end up in
 * the tablet page, and which of them the X-Plane bridge (native/avionics/xp-kit-flypad/src) handles.
 *
 *   node native/avionics/xp-kit-flypad/build.mjs <workspace> --inputs inputs.txt
 *   node tools/flypad_dependencies.mjs <workspace> inputs.txt [--all]      (default: only what is not handled)
 */
import { createRequire } from 'node:module';
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const workspace = path.resolve(process.argv[2]);
const inputs = readFileSync(process.argv[3], 'utf8').split('\n').filter(Boolean);
const all = process.argv.includes('--all');
const fbw = path.join(workspace, 'fbw');
const bridge = path.join(here, '../native/avionics/xp-kit-flypad/src');
const require = createRequire(path.join(workspace, 'package.json'));
const esbuild = require('esbuild');

/* the bridge's own tables, loaded without a browser */
const bundle = await esbuild.build({
  stdin: { contents: `export { mapped } from './vars'; export { DEFAULTS, FIXED } from './store';`, resolveDir: bridge, loader: 'ts' },
  bundle: true, write: false, format: 'esm', platform: 'neutral',
});
globalThis.window = globalThis;
globalThis.location = { search: '' };
globalThis.document = { addEventListener() {} };
globalThis.addEventListener = () => {};
globalThis.HTMLElement = class {};
const tables = await import(`data:text/javascript;base64,${Buffer.from(bundle.outputFiles[0].text).toString('base64')}`);
const readable = new Set(tables.mapped.read());
const writable = new Set(tables.mapped.write());
const defaults = new Set([...Object.keys(tables.DEFAULTS), ...Object.keys(tables.FIXED)]);

const clean = (name) => {
  const t = name.trim().replace(/^A:/, '');
  return /^[LKE]:/.test(t) ? t : t.toUpperCase();
};
const found = new Map();   /* kind -> name -> Set(places) */
const note = (kind, name, file, line) => {
  if (!found.has(kind)) found.set(kind, new Map());
  const names = found.get(kind);
  if (!names.has(name)) names.set(name, new Set());
  names.get(name).add(`${path.relative(fbw, file)}:${line}`);
};
const STR = String.raw`\s*(?:'([^']*)'|"([^"]*)"|\x60([^\x60]*)\x60)`;
const RULES = [
  ['read', new RegExp(String.raw`(?:GetSimVarValue|useSimVar|useSplitSimVar|useSimVarValue|useInteractionSimVar|getSimVarValueFast|registerSimVar|subscribeToSimVar)\s*(?:<[^>]*>)?\(${STR}`, 'g')],
  ['read', new RegExp(String.raw`(?:useGlobalVar|GetGlobalVarValue)\(${STR}`, 'g'), 'E:'],
  ['read', new RegExp(String.raw`(?:useGameVar|GetGameVarValue)\(${STR}`, 'g'), 'GAME:'],
  ['read', new RegExp(String.raw`name:${STR}\s*,\s*type:\s*(?:SimVarValueType|\\w+)`, 'g')],
  ['write', new RegExp(String.raw`SetSimVarValue\(${STR}`, 'g')],
  ['setting', new RegExp(String.raw`(?:usePersistentProperty|usePersistentNumberProperty|usePersistentBooleanProperty|usePersistentSetting|NXDataStore\.(?:get|set|getSetting|getLegacy|setLegacy|subscribe|getAndSubscribe|getAndSubscribeLegacy|subscribeLegacy))\s*(?:<[^>]*>)?\(${STR}`, 'g')],
  ['coherent', new RegExp(String.raw`Coherent\.(?:call|trigger|on)\(${STR}`, 'g')],
  ['listener', new RegExp(String.raw`RegisterViewListener\(${STR}`, 'g')],
  ['event', new RegExp(String.raw`useInteractionEvent\(${STR}`, 'g')],
];
for (const file of inputs) {
  if (!file.startsWith(fbw) || !/\.(tsx?|js)$/.test(file)) continue;
  const text = readFileSync(file, 'utf8');
  const lineAt = (i) => text.slice(0, i).split('\n').length;
  for (const [kind, re, prefix = ''] of RULES) {
    re.lastIndex = 0;
    for (let m = re.exec(text); m; m = re.exec(text)) note(kind, prefix + (m[1] ?? m[2] ?? m[3]), file, lineAt(m.index));
  }
  /* the third string of useSplitSimVar is the variable or event it writes */
  const split = new RegExp(String.raw`useSplitSimVar\(${STR}\s*,${STR}\s*,${STR}`, 'g');
  for (let m = split.exec(text); m; m = split.exec(text)) note('write', m[7] ?? m[8] ?? m[9], file, lineAt(m.index));
  /* setters of useSimVar write the same name */
  const pair = new RegExp(String.raw`\[\s*\w*\s*,\s*\w+\s*\]\s*=\s*useSimVar\(${STR}`, 'g');
  for (let m = pair.exec(text); m; m = pair.exec(text)) note('write', m[1] ?? m[2] ?? m[3], file, lineAt(m.index));
}
const handled = (kind, name) => {
  if (/\$\{/.test(name)) return null;   /* built at run time: look at the source */
  if (kind === 'read') return readable.has(clean(name));
  if (kind === 'write') return writable.has(clean(name));
  if (kind === 'setting') return defaults.has(name);
  return false;
};
for (const [kind, names] of found) {
  console.log(`\n== ${kind}${kind === 'setting' ? ' (every one is saved; -- starts with FlyByWire\'s own default)' : ''}`);
  for (const [name, places] of [...names].sort()) {
    const ok = handled(kind, name);
    if (ok && !all) continue;
    console.log(`${ok ? 'ok ' : ok === null ? 'dyn' : '-- '} ${name}   [${[...places].slice(0, 4).join(', ')}${places.size > 4 ? ` +${places.size - 4}` : ''}]`);
  }
}
