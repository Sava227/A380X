/* SPDX-License-Identifier: GPL-3.0-or-later
 * What FlyByWire's flyPad loads with fetch() in MSFS. Its configuration files are part of this page. SimBrief, and
 * the weather / controller data of FlyByWire's public API, are requested by the plugin (the page itself cannot
 * reach any network) and only when the pilot asks for them. */
import airframe from '@config/airframe.json5';
import cabin from '@config/cabin.json5';
import checklists from '@config/checklists.json5';
import payload from '@config/flypad-payload.json5';
import { getFrame, onFrame, post } from './bridge';

const FILES: Record<string, string> = {
  'airframe.json5': airframe, 'cabin.json5': cabin, 'checklists.json5': checklists, 'flypad-payload.json5': payload,
};
const API = 'https://api.flybywiresim.com/';
/* the same list as web_path_ok() in a380x_simbrief_net.c; an action argument holds 39 characters */
const PUBLIC_API = /^(?:(?:metar|taf|atis)\/[A-Za-z0-9]{3,4}(?:\?source=[a-z]{1,15})?|api\/v1\/atc\?source=[a-z]{1,15})$/;
const BUILD = {
  built: __XP_BUILT__, ref: __XP_FBW_REF__, sha: __XP_FBW_SHA__, actor: '', event_name: 'X-Plane 12',
  pretty_release_name: 'A380X-XP12',
};

const answer = (body: string, status = 200, type = 'application/json'): Response =>
  new Response(body, { status, headers: { 'Content-Type': type } });
/* A file that is part of the page: its text is there at once (the checklists are read without waiting for them) */
const file = (body: string): Response => Object.assign(answer(body), { text: () => Promise.resolve(body), json: async () => JSON.parse(body) });

/* ---- Text and pictures from the plugin arrive in pieces of the tablet frame (frame.fp.blob) ---------------- */
interface Transfer { id: string; chunks: Uint8Array[]; got: number; resolve(bytes: Uint8Array): void; reject(e: Error): void; asked: number; until: number }
let transfer: Transfer | null = null;
const waiting: (() => void)[] = [];
let serial = 0;

const next = (): void => {
  transfer = null;
  waiting.shift()?.();
};
const ask = (t: Transfer): void => {
  t.asked = Date.now();
  post(`blob ${t.id} ${t.got}`, 'blob');
};

onFrame(() => {
  const t = transfer;
  if (!t) return;
  const b = getFrame()?.fp?.blob;
  if (b && b.id === t.id) {
    if (b.state === 'failed') { t.reject(new Error(b.error || 'Not available')); next(); return; }
    if (b.state === 'ready' && b.off === t.got && typeof b.data === 'string') {
      const raw = atob(b.data);
      const bytes = new Uint8Array(raw.length);
      for (let i = 0; i < raw.length; i += 1) bytes[i] = raw.charCodeAt(i);
      t.chunks.push(bytes);
      t.got += bytes.length;
      t.until = Date.now() + 15000;
      if (t.got >= b.size) {
        ask(t);   /* all of it has arrived: the plugin stops sending the last piece */
        const all = new Uint8Array(t.got);
        let at = 0;
        t.chunks.forEach((c) => { all.set(c, at); at += c.length; });
        t.resolve(all);
        next();
        return;
      }
      ask(t);
      return;
    }
  }
  if (Date.now() > t.until) { t.reject(new Error('No answer from the aircraft plugin')); next(); return; }
  if (Date.now() - t.asked > 1500) ask(t);
});

/** `signal`: aborted when the page no longer wants the answer, so that the next request need not wait for it. */
const bytesViaPlugin = (request: (id: string) => string, signal?: AbortSignal): Promise<Uint8Array> =>
  new Promise((resolve, reject) => {
    let id = '';
    const start = (): void => {
      if (signal?.aborted) { next(); return; }
      serial += 1;
      id = `r${Date.now() % 100000}x${serial}`;
      transfer = { id, chunks: [], got: 0, resolve, reject, asked: Date.now(), until: Date.now() + 45000 };
      post(request(id));
    };
    signal?.addEventListener('abort', () => {
      reject(new Error('No longer needed'));
      if (transfer?.id !== id) return;
      post(`blob ${id} 999999999`, 'blob');   /* the plugin stops sending it */
      next();
    });
    if (transfer) waiting.push(start); else start();
  });
const viaPlugin = async (request: (id: string) => string): Promise<string> => new TextDecoder().decode(await bytesViaPlugin(request));

/* ---- SimBrief ----------------------------------------------------------------------------------------------- */
/* The pictures of the flight plan text are on SimBrief's server, which this page cannot reach. */
const withoutPictures = (text: string): string => {
  if (!/<img/i.test(text)) return text;
  const plan = JSON.parse(text);
  const html = plan?.text?.plan_html;
  if (typeof html === 'string') plan.text.plan_html = html.replace(/<img\b[^>]*>/gi, '');
  return JSON.stringify(plan);
};
let planRead = 0;        /* frame.ofp.serial of the plan this page shows */
let planBusy = 0;
let planAgain = false;
export const lastPlanRead = (): number => (planBusy ? Infinity : planRead);
/** The latest flight plan of a SimBrief user (pilot ID or name). The plugin keeps the ID when SimBrief knows it. */
const simbrief = async (who: string): Promise<string> => {
  const again = planAgain;
  planAgain = false;
  planBusy += 1;
  try {
    const text = await viaPlugin((id) => `net ${id} ${again ? 'simbrief-last' : `simbrief/${who}`}`);
    planRead = getFrame()?.ofp?.serial ?? planRead;
    return withoutPictures(text);
  } finally {
    planBusy -= 1;
  }
};
/** The settings ask whether SimBrief knows an ID: no plan is imported, here or on the other tablet. */
const simbriefCheck = async (who: string): Promise<string> => withoutPictures(await viaPlugin((id) => `net ${id} sbcheck/${who}`));
/** Runs `read`, whose SimBrief request is answered with the plan the plugin already has (frame.ofp.serial = `serial`). */
export const readPlanAgain = async (serial: number, read: () => Promise<void>): Promise<void> => {
  planAgain = true;
  try { await read(); } finally { planAgain = false; planRead = Math.max(planRead, serial); }
};

/* FlyByWire's controllers page asks again whenever the aircraft has moved: one request a minute is enough, also when there
 * was no answer */
const kept = new Map<string, { at: number; text: Promise<string> }>();
const keptFor = (path: string, seconds: number): Promise<string> => {
  const known = kept.get(path);
  if (known && Date.now() - known.at < seconds * 1000) return known.text;
  const text = viaPlugin((id) => `net ${id} ${path}`);
  kept.set(path, { at: Date.now(), text });
  return text;
};

export const xpFetch = async (input: RequestInfo | URL, init?: RequestInit): Promise<Response> => {
  const url = String(input instanceof Request ? input.url : input);
  const name = /\/([\w-]+\.json5)(\?|$)/.exec(url)?.[1];
  if (name && FILES[name]) return file(FILES[name]);
  if (/a380x_build_info\.json/.test(url)) return file(JSON.stringify(BUILD));
  if (url.startsWith('https://www.simbrief.com/api/xml.fetcher.php')) {
    const asked = new URL(url).searchParams;
    const who = asked.get('userid') || asked.get('username') || '';
    if (!planAgain && !/^[\w.-]{1,28}$/.test(who)) throw new Error('This SimBrief ID is not valid: letters, digits, ".", "-" and "_" only');
    return answer(await (asked.has('username') ? simbriefCheck(who) : simbrief(who)));   /* only the settings page names a user */
  }
  if (url.startsWith(API) && (init?.method ?? 'GET') === 'GET') {
    const path = url.slice(API.length);
    if (PUBLIC_API.test(path)) return answer(await (path.startsWith('api/') ? keptFor(path, 55) : viaPlugin((id) => `net ${id} ${path}`)));
  }
  throw new Error('This service is not available in X-Plane');
};

/** MSFS's GET_METAR_BY_IDENT: the report X-Plane itself has for the airport. */
export const airportMetar = async (icao: string): Promise<{ icao: string; metarString: string }> => {
  const ident = icao.trim().toUpperCase();
  if (!/^[A-Z0-9]{3,4}$/.test(ident)) throw new Error('No METAR available');
  const text = (await viaPlugin((id) => `net ${id} xpmetar/${ident}`)).trim();
  return { icao: text ? ident : '', metarString: text };
};

/* ---- The pilot's own charts (src/charts.ts) --------------------------------------------------------------------- */
/** The list of the folder, as a380x_efb_charts.h describes it. */
export const chartList = (): Promise<string> => viaPlugin((id) => `net ${id} charts`);
/** One page as a PNG or JPEG file; `index`: the file's place in the last list. */
export const chartPicture = (index: number, page: number, signal?: AbortSignal): Promise<Uint8Array> =>
  bytesViaPlugin((id) => `net ${id} chart/${index}/${page}`, signal);

/* ---- MSFS's airport data: the runways of X-Plane's navigation data (CIFP) --------------------------------------- */
export interface AirportData {
  icao: string; name: string; lat: number; lon: number; elevM: number; magVar: number;
  /* one entry per strip: the lower numbered end first */
  runways: { ends: [string, string]; lengthM: number; headingT: number; elevM: [number, number]; displacedM: [number, number] }[];
}
export const airportData = async (icao: string): Promise<AirportData | null> => {
  const ident = icao.trim().toUpperCase();
  if (!/^[A-Z0-9]{3,4}$/.test(ident)) return null;
  try { return JSON.parse(await viaPlugin((id) => `net ${id} airport/${ident}`)) as AirportData; } catch { return null; }
};
