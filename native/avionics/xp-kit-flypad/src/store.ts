/* SPDX-License-Identifier: GPL-3.0-or-later
 * The flyPad's saved settings (MSFS: GetStoredData / SetStoredData). The plugin keeps them in
 * Output/preferences/A380X-XP12_flypad.prf, so both tablets share them and they survive a restart.
 * A value that is too long for one action is saved in parts: KEY = "~<count>", KEY..0, KEY..1, ... */
import { getFrame, onFrame, post } from './bridge';

const PREFIX = 'A380X_';
/* Never saved: what changes on every start, and keys of services this page does not use */
const SESSION_ONLY = /^(A32NX_SENTRY|SENTRY_|CONFIG_HOPPIE_USERID|CONFIG_SAI_LOGON_KEY|NAVIGRAPH_)/;
const MAX_VALUE = 80;
const MAX_ENTRY = 100;   /* key and value of one "store" action */

const values = new Map<string, string>();    /* as the page knows them, not encoded */
const saved = new Map<string, string>();     /* as the plugin has them, encoded */
const pending = new Map<string, { coded: string; until: number }>();
const unsaved = new Set<string>();           /* written by this page, but not accepted by the rules below */
const listeners = new Set<(key: string, value: string) => void>();
let revision = -1;

/* Where the cockpit differs from FlyByWire's own default */
export const DEFAULTS: Record<string, string> = {
  EFB_BRIGHTNESS: '100',
  EFB_AUTO_OSK: '1',                  /* the on-screen keyboard opens by itself: the tablet is in a cockpit */
  REFUEL_RATE_SETTING: '0',           /* Real (FlyByWire's default "REAL" marks no button on the Fuel page) */
  CONFIG_A380X_FWC_RADIO_AUTO_CALL_OUT_PINS: '1048541',   /* all heights are called (FlyByWire's default leaves out nine) */
  SOUND_INTERIOR_WIND: '-50',         /* our recorded wind starts at its lowest: above that it covers the flight deck */
};
/* Services of MSFS that do not exist here. Their switches are not shown; an old saved value must not turn them on. */
export const FIXED: Record<string, string> = {
  CONFIG_SIMBRIDGE_ENABLED: 'PERM OFF',
  SIMBRIDGE_MIGRATED: 'true',
  SENTRY_CONSENT: 'Refused',
  GSX_FUEL_SYNC: '0',
  GSX_PAYLOAD_SYNC: '0',
  GSX_POWER_SYNC: '0',
  ACARS_PROVIDER: '"NONE"',
  CONFIG_ONLINE_FEATURES_STATUS: 'DISABLED',
};
/* The weather sources on offer here (FlyByWire's ConfigWeatherMap). Any other saved one reads as none: FlyByWire's
 * default takes its place. */
const OFFERED: Record<string, RegExp> = {
  CONFIG_ATIS_SRC: /^"(ivao|vatsim)"$/,
  CONFIG_METAR_SRC: /^"(ms|aviationweather|pilotedge|vatsim)"$/,
};

const encode = (s: string): string =>
  encodeURIComponent(s).replace(/[!'()*~]/g, (c) => `%${c.charCodeAt(0).toString(16).toUpperCase()}`);
const keyOf = (fullKey: string): string => (fullKey.startsWith(PREFIX) ? fullKey.slice(PREFIX.length) : fullKey);

export const getStored = (fullKey: string): string => {
  const key = keyOf(fullKey);
  const value = FIXED[key] ?? values.get(key) ?? DEFAULTS[key] ?? '';
  return OFFERED[key]?.test(value) === false ? '' : value;
};

const send = (key: string, coded: string): void => {
  if (pending.get(key)?.coded === coded || (!pending.has(key) && saved.get(key) === coded)) return;
  pending.set(key, { coded, until: Date.now() + 2000 });
  post(`store ${`${key}=${coded}`.match(/.{1,38}/g)!.join(' ')}`, `store ${key}`);   /* an action argument holds 39 characters */
};

export const setStored = (fullKey: string, value: string): void => {
  const key = keyOf(fullKey);
  const text = String(value);
  if (FIXED[key] !== undefined || (values.get(key) ?? DEFAULTS[key] ?? '') === text) return;
  values.set(key, text);
  if (SESSION_ONLY.test(key) || !/^[A-Za-z0-9_.-]{1,66}$/.test(key)) { unsaved.add(key); return; }
  const coded = encode(text) || '%';
  if (coded.length <= MAX_VALUE && key.length + coded.length <= MAX_ENTRY) { send(key, coded); return; }
  const parts = coded.match(new RegExp(`.{1,${Math.min(60, MAX_ENTRY - key.length - 4)}}`, 'g'))!;   /* ASCII: a cut inside %XX is joined again */
  if (parts.length > 24) { unsaved.add(key); console.warn(`flyPad: ${key} is too long to save`); return; }
  /* the plugin checks every value as percent-encoded text, so a part never ends inside a %XX */
  for (let i = 0; i < parts.length - 1; i += 1) {
    const cut = /%[0-9A-F]?$/.exec(parts[i])?.[0] ?? '';
    parts[i] = parts[i].slice(0, parts[i].length - cut.length);
    parts[i + 1] = cut + parts[i + 1];
  }
  parts.forEach((part, i) => send(`${key}..${i}`, part));
  send(key, `~${parts.length}`);
};

export const onStored = (listener: (key: string, value: string) => void): void => {
  listeners.add(listener);
};

/* The plugin sends the settings until this page has confirmed their revision, and again after every change. */
const read = (): void => {
  const store = getFrame()?.fp?.store;
  if (!store) return;
  const now = Date.now();
  pending.forEach((p, key) => { if (now > p.until) pending.delete(key); });
  if (store.rev === revision || !store.values) return;
  revision = store.rev;
  post(`fp storerev ${revision}`, 'storerev');
  const entries = store.values as Record<string, string>;
  saved.clear();
  Object.entries(entries).forEach(([key, coded]) => {
    saved.set(key, coded);
    if (pending.get(key)?.coded === coded) pending.delete(key);
  });
  Object.entries(entries).forEach(([key, coded]) => {
    if (key.includes('..') || pending.has(key) || unsaved.has(key) || FIXED[key] !== undefined) return;
    let text = coded === '%' ? '' : coded;
    if (text.startsWith('~')) {
      const parts = Array.from({ length: Number(text.slice(1)) || 0 }, (_, i) => `${key}..${i}`);
      if (parts.some((part) => pending.has(part) || entries[part] === undefined)) return;   /* still on its way */
      text = parts.map((part) => entries[part]).join('');
    }
    let value: string;
    try { value = decodeURIComponent(text); } catch { return; }
    if (values.get(key) === value) return;
    values.set(key, value);
    listeners.forEach((listener) => listener(key, value));
  });
};
onFrame(read);
read();   /* the frame the page started with */
