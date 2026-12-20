/* SPDX-License-Identifier: GPL-3.0-or-later
 * Builds the tablet page dist/efb.html from FlyByWire's A380X flyPad (flyPadOS 3, GPL-3.0) and the
 * X-Plane bridge in this folder. See README.md for the pinned FlyByWire revision.
 *
 *   node build.mjs <workspace> [--dev] [--out <file>] [--inputs <file>] [--sizes]
 *                                   workspace/fbw = FlyByWire source, workspace/node_modules = libraries
 *
 * Without --out and --dev it also writes dist/licenses.txt (the libraries inside the page) and dist/manifest.json,
 * with which tools/package_xp_kit_cockpit.py makes sure that the page was built from the sources beside it.
 *
 * FlyByWire's files stay as they are. What differs in X-Plane is in patches/*.mjs, one module per subject:
 *   patches:   { '<file below workspace/fbw>': [[find, replace], ...] }   each `find` must occur exactly once
 *   overrides: { '<file below workspace/fbw>': '<our file below src/>' }  the whole file is ours
 *   texts:     { 'Settings.SomePage.SomeText': 'our English text' }       new or changed texts (other languages then
 *                                                                          show the English one for a changed text)
 */
import { createHash } from 'node:crypto';
import { createRequire } from 'node:module';
import { readFileSync, writeFileSync, mkdirSync, existsSync, readdirSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const workspace = path.resolve(process.argv[2] ?? '.');
const dev = process.argv.includes('--dev');
const fbw = path.join(workspace, 'fbw');
const require = createRequire(path.join(workspace, 'package.json'));
const esbuild = require('esbuild');
const sass = require('sass');
const postcss = require('postcss');
const tailwind = require('tailwindcss');
const FBW_REVISION = '2baa2b35eadaf4c78e172ce41bbe6b40b4aeafb2';
const common = path.join(fbw, 'fbw-common/src/systems');
const efb = path.join(common, 'instruments/src/EFB');
const a380 = path.join(fbw, 'fbw-a380x/src/systems');
const config = path.join(fbw, 'fbw-a380x/src/base/flybywire-aircraft-a380-842/config/a380x/a380-842');
const src = path.join(here, 'src');

/* FlyByWire's tsconfig path aliases (fbw-a380x/src/systems/tsconfig.json) */
const alias = {
  '@datalink/aoc': `${common}/datalink/aoc/src/index.ts`,
  '@datalink/atc': `${common}/datalink/atc/src/index.ts`,
  '@datalink/common': `${common}/datalink/common/src/index.ts`,
  '@datalink/router': `${common}/datalink/router/src/index.ts`,
  '@failures': `${a380}/failures/src/index.ts`,
  '@flybywiresim/checklists': `${common}/shared/src/checklists/index.ts`,
  '@flybywiresim/fbw-sdk': `${common}/index.ts`,
  '@flybywiresim/fbw-sdk-react': `${common}/index-react.ts`,
  '@flybywiresim/flypad': `${efb}/index.ts`,
  '@flybywiresim/oanc': `${common}/instruments/src/OANC/index.ts`,
};
const prefixes = {
  '@instruments/common/': `${a380}/instruments/src/Common/`,
  '@localization/': `${fbw}/fbw-a380x/src/localization/`,
  '@shared/': `${a380}/shared/src/`,
  '@simbridge/': `${fbw}/fbw-a32nx/src/systems/simbridge-client/src/`,
  '@fmgc/': `${fbw}/fbw-a32nx/src/systems/fmgc/src/`,
  '@xp/': `${src}/`,
  '@a380/': `${a380}/`,
  '@efb/': `${efb}/`,
  '@config/': `${config}/`,
};
const resolveFile = (base) => {
  for (const suffix of ['', '.ts', '.tsx', '.js', '/index.ts', '/index.tsx']) {
    const candidate = base + suffix;
    if (existsSync(candidate) && !(suffix === '' && !path.extname(candidate))) return candidate;
  }
  return null;
};
/* What we change in FlyByWire's files */
const changes = { patches: new Map(), overrides: new Map(), texts: new Map() };
const patchDir = path.join(here, 'patches');
for (const file of readdirSync(patchDir).filter((f) => f.endsWith('.mjs') && !f.startsWith('.')).sort()) {   /* not macOS's "._" files */
  const module = (await import(pathToFileURL(path.join(patchDir, file)).href)).default;
  for (const [target, list] of Object.entries(module.patches ?? {})) {
    if (!existsSync(path.join(fbw, target))) throw new Error(`patches/${file}: no such file ${target}`);
    if (!changes.patches.has(target)) changes.patches.set(target, []);
    changes.patches.get(target).push(...list.map(([find, replace]) => ({ file, find, replace })));
  }
  for (const [target, ours] of Object.entries(module.overrides ?? {})) {
    if (!existsSync(path.join(fbw, target))) throw new Error(`patches/${file}: no such file ${target}`);
    if (changes.overrides.has(target)) throw new Error(`patches/${file}: ${target} is already replaced`);
    changes.overrides.set(target, ours);
  }
  for (const [key, text] of Object.entries(module.texts ?? {})) {
    if (changes.texts.has(key)) throw new Error(`patches/${file}: text ${key} is already changed`);
    changes.texts.set(key, text);
  }
}
const applied = new Set();
const patched = (target, text) => {
  applied.add(target);
  for (const { file, find, replace } of changes.patches.get(target)) {
    const n = text.split(find).length - 1;
    if (n !== 1) throw new Error(`patches/${file}: found ${n} times instead of once in ${target}:\n${find}`);
    text = text.replace(find, () => replace);
  }
  return text;
};
/* A language file: our English texts; a text we changed leaves the other languages, which fall back to English */
const texts = (target, data) => {
  const english = target.endsWith('/en.json');
  for (const [key, text] of changes.texts) {
    const names = key.split('.');
    const last = names.pop();
    let at = data;
    for (const name of names) at = at && typeof at === 'object' ? (english ? (at[name] ??= {}) : at[name]) : undefined;
    if (!at) continue;
    if (english) at[last] = text; else delete at[last];
  }
  return data;
};
const cssParts = [];
const fbwPlugin = {
  name: 'fbw',
  setup(build) {
    build.onResolve({ filter: /^axios$/ }, () => ({ path: path.join(src, 'axios.ts') }));
    build.onResolve({ filter: /^@/ }, (args) => {
      if (alias[args.path]) return { path: alias[args.path] };
      for (const [prefix, target] of Object.entries(prefixes)) {
        if (args.path.startsWith(prefix)) {
          const found = resolveFile(target + args.path.slice(prefix.length));
          if (found) return { path: found };
          return { errors: [{ text: `unresolved ${args.path}` }] };
        }
      }
      return undefined;
    });
    build.onLoad({ filter: /\.(tsx|ts)$/ }, (args) => {
      const relative = path.relative(fbw, args.path);
      if (changes.overrides.has(relative)) {
        applied.add(relative);
        const file = path.join(src, changes.overrides.get(relative));
        return { contents: readFileSync(file, 'utf8'), loader: 'tsx', resolveDir: path.dirname(args.path) };
      }
      if (!changes.patches.has(relative)) return undefined;
      try {
        return { contents: patched(relative, readFileSync(args.path, 'utf8')), loader: args.path.endsWith('x') ? 'tsx' : 'ts', resolveDir: path.dirname(args.path) };
      } catch (e) {
        return { errors: [{ text: e.message }] };
      }
    });
    build.onLoad({ filter: /EFB\/Localization\/data\/[\w-]+\.json$/ }, (args) =>
      ({ contents: JSON.stringify(texts(args.path, JSON.parse(readFileSync(args.path, 'utf8')))), loader: 'json' }));
    build.onLoad({ filter: /\.s?css$/ }, (args) => {
      cssParts.push(args.path);
      return { contents: '', loader: 'js' };
    });
  },
};

const result = await esbuild.build({
  entryPoints: [path.join(src, 'main.tsx')],
  bundle: true,
  write: false,
  metafile: true,
  format: 'iife',
  target: ['safari15', 'chrome110'],
  minify: !dev,
  legalComments: 'none',
  jsx: 'transform',
  jsxFactory: 'React.createElement',
  jsxFragment: 'React.Fragment',
  tsconfigRaw: { compilerOptions: { experimentalDecorators: true, useDefineForClassFields: false } },
  nodePaths: [path.join(workspace, 'node_modules')],
  define: {
    'process.env.NODE_ENV': '"production"', 'process.env.VITE_BUILD': 'undefined',
    'process.env.AIRCRAFT_PROJECT_PREFIX': '"a380x"', 'process.env.AIRCRAFT_VARIANT': '"a380-842"',
    'process.env.CLIENT_ID': '""', 'process.env.CLIENT_SECRET': '""', 'process.env.SENTRY_DSN': '""',
    'process.env.SIMVAR_DISABLE': 'undefined', 'process.env.CHARTFOX_CLIENT_ID': '""', global: 'window',
    __XP_BUILT__: JSON.stringify(new Date().toISOString().slice(0, 10)),
    __XP_FBW_REF__: '"master"', __XP_FBW_SHA__: JSON.stringify(FBW_REVISION),
  },
  loader: { '.svg': 'dataurl', '.png': 'dataurl', '.jpg': 'dataurl', '.json5': 'text' },
  plugins: [fbwPlugin],
  logLevel: 'warning',
});
const js = result.outputFiles[0].text;
for (const target of [...changes.patches.keys(), ...changes.overrides.keys()])
  if (!applied.has(target)) throw new Error(`patched or replaced, but not part of the page: ${target}`);

/* CSS: the aircraft's Efb.scss, the libraries' sheets, the flyPad's own (toast.css changes the library's), then ours,
 * through tailwind. By name within a group: the files are loaded in no fixed order */
const order = (p) => (p.endsWith('EFB/Efb.scss') ? 0 : p.startsWith(src) ? 3 : p.includes('/node_modules/') ? 1 : 2);
cssParts.sort((a, b) => order(a) - order(b) || (a < b ? -1 : 1));
let css = '';
for (const file of cssParts) {
  css += file.endsWith('.scss')
    ? sass.compileString(readFileSync(file, 'utf8'), { url: new URL(`file://${file}`), loadPaths: [path.dirname(file)], logger: sass.Logger.silent }).css
    : readFileSync(file, 'utf8');
  css += '\n';
}
const fonts = new Set(['AirbusRMP', 'Inter-Regular', 'Inter-SemiBold', 'Manrope-Light', 'Manrope-Regular', 'Manrope-Medium', 'Manrope-SemiBold', 'Manrope-Bold', 'JetBrainsMono-Regular']);
const tailwindConfig = require(path.join(efb, 'tailwind.config.js'));
tailwindConfig.content = [`${efb}/**/*.{jsx,tsx}`, `${a380}/instruments/src/EFB/**/*.{jsx,tsx}`, `${src}/**/*.tsx`, `${patchDir}/*.mjs`].map((p) => p.replace(/([()[\]])/g, '\\$1'));
const processed = await postcss([tailwind(tailwindConfig)]).process(css, { from: undefined });
processed.root.walkAtRules('font-face', (rule) => {   /* only the Latin fonts are shipped; other scripts use system fonts */
  let keep = false;
  rule.walkDecls('src', (decl) => {
    const name = /\/([^/]+)\.(ttf|otf)"/.exec(decl.value)?.[1];
    keep = fonts.has(name);
    decl.value = `url("Fonts/efb/${name}.ttf") format("truetype")`;
  });
  if (!keep) rule.remove();
});
/* the page never sees the computer's own mouse or keyboard focus: those states become attributes (src/bridge.ts) */
processed.root.walkRules((rule) => {
  rule.selector = rule.selector.replace(/(?<!\\):(hover|focus-within|focus-visible|focus|active)(?![\w-])/g,
    (_all, state) => ({ hover: '[data-xh]', 'focus-within': '[data-xw]', 'focus-visible': '[data-xf]', focus: '[data-xf]', active: '[data-xa]' })[state]);
});
let cssOut = processed.root.toString();
if (!dev) cssOut = (await esbuild.transform(cssOut, { loader: 'css', minify: true, target: ['safari15', 'chrome110'] })).code;

const template = readFileSync(path.join(here, 'template.html'), 'utf8');
const html = template.replace('/*FLYPAD_CSS*/', () => cssOut.replaceAll('</style', '<\\/style'))
  .replace('/*FLYPAD_JS*/', () => js.replaceAll('</script', '<\\/script').replaceAll('<!--', '<\\!--'));
const outAt = process.argv.indexOf('--out');
const out = outAt > 0 ? path.resolve(process.argv[outAt + 1]) : path.join(here, 'dist/efb.html');
mkdirSync(path.dirname(out), { recursive: true });
writeFileSync(out, html);
const sha256 = (data) => createHash('sha256').update(data).digest('hex');
if (outAt < 0 && !dev) {
  /* the libraries of which something is in the page, each with its licence */
  const libraries = new Map();
  for (const [name, info] of Object.entries(Object.values(result.metafile.outputs)[0].inputs)) {
    const folder = /^(.*node_modules\/(?:@[^/]+\/)?[^/]+)\//.exec(path.resolve(name))?.[1];
    if (folder && info.bytesInOutput > 0) libraries.set(folder, JSON.parse(readFileSync(path.join(folder, 'package.json'), 'utf8')));
  }
  /* only its base sheet is in the page, which the list above does not know */
  const tailwind = path.join(workspace, 'node_modules/tailwindcss');
  libraries.set(tailwind, JSON.parse(readFileSync(path.join(tailwind, 'package.json'), 'utf8')));
  const rows = [...libraries].map(([folder, { name, version, license, author }]) => {
    if (!license) throw new Error(`no licence known: ${name}`);
    const file = readdirSync(folder).find((f) => /^(licen[sc]e|copying)/i.test(f));
    const by = typeof author === 'string' ? author : author?.name;
    const text = file ? readFileSync(path.join(folder, file), 'utf8').replace(/\r/g, '').trim()
      : `The package contains no licence file; its package.json names the licence "${license}"${by ? ` and the author ${by}` : ''}.`;
    return { title: `${name} ${version} (${license})`, text: license === 'GPL-3.0' ? 'GNU General Public License, version 3: see the file LICENSE beside this one.' : text };
  }).sort((a, b) => (a.title < b.title ? -1 : 1));
  const line = '='.repeat(100);
  writeFileSync(path.join(here, 'dist/licenses.txt'), `${[
    'Libraries inside the A380X flyPad page (efb.html). FlyByWire\'s and our own part: see flypad-notice.txt.',
    ...rows.map(({ title, text }) => `${line}\n${title}\n${line}\n${text}`)].join('\n\n')}\n`);
  /* every file this page depends on that is in this folder */
  const files = (dir) => readdirSync(path.join(here, dir), { withFileTypes: true }).flatMap((f) =>
    f.name.startsWith('.') ? [] : f.isDirectory() ? files(`${dir}/${f.name}`) : [`${dir}/${f.name}`]);
  const sources = ['build.mjs', 'template.html', ...files('patches'), ...files('src')].sort();
  writeFileSync(path.join(here, 'dist/manifest.json'), `${JSON.stringify({
    page: 'FlyByWire A380X flyPad (flyPadOS 3) with the X-Plane bridge', license: 'GPL-3.0-or-later',
    fbw_repository: 'https://github.com/flybywiresim/aircraft', fbw_revision: FBW_REVISION,
    html_sha256: sha256(html),
    sources: Object.fromEntries(sources.map((name) => [name, sha256(readFileSync(path.join(here, name)))])),
  }, null, 1)}\n`);
}
const top = Object.entries(Object.values(result.metafile.outputs)[0].inputs).sort((a, b) => b[1].bytesInOutput - a[1].bytesInOutput).slice(0, 12);
console.log(`efb.html ${(html.length / 1e6).toFixed(2)} MB (js ${(js.length / 1e6).toFixed(2)}, css ${(cssOut.length / 1e6).toFixed(2)})`);
if (process.argv.includes('--sizes')) for (const [name, info] of top) console.log(`${(info.bytesInOutput / 1024).toFixed(0).padStart(6)} KB  ${name}`);
/* --inputs <file>: the source files that ended up in the page (tools/flypad_dependencies.mjs reads the list) */
const inputsAt = process.argv.indexOf('--inputs');
if (inputsAt > 0) {
  const used = Object.entries(Object.values(result.metafile.outputs)[0].inputs).filter(([, i]) => i.bytesInOutput > 0).map(([name]) => path.resolve(name));
  writeFileSync(process.argv[inputsAt + 1], used.join('\n'));
}
