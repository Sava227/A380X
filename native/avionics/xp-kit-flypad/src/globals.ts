/* SPDX-License-Identifier: GPL-3.0-or-later
 * The parts of the MSFS JavaScript environment that FlyByWire's flyPad uses, backed by our plugin.
 * Must be imported before any FlyByWire module. */
import { getFrame, interaction, onFrame, post, screenOn } from './bridge';
import { getStored, onStored, setStored } from './store';
import { getVar, setVar } from './vars';
import { airportData, airportMetar, xpFetch, type AirportData } from './network';

const w = window as any;

/* ---- View listeners (NXDataStore, the presets' progress) ------------------------------------------------ */
type Callback = (...args: any[]) => void;
const events = new Map<string, Set<Callback>>();
export const emit = (name: string, ...args: any[]): void => {
  [...(events.get(name) ?? [])].forEach((callback) => callback(...args));
};
const on = (name: string, callback: Callback) => {
  if (!events.has(name)) events.set(name, new Set());
  events.get(name)!.add(callback);
  registered_(name);
  return { clear: () => events.get(name)?.delete(callback) };
};
/* A page that opens learns the current state at once, not with the next change */
const onRegister = new Map<string, () => void>();
const registered_ = (name: string): void => { const tell = onRegister.get(name); if (tell) setTimeout(tell, 0); };
const off = (name: string, callback?: Callback): void => {
  if (callback) events.get(name)?.delete(callback); else events.delete(name);
};

/* A listener of a simulator service that does not exist here: handlers connect inside the page, calls answer
 * nothing, and any other method is accepted and ignored. */
const listener = (extra: Record<string, unknown> = {}) => new Proxy({
  on, off, connected: true,
  trigger: () => {},
  triggerToAllSubscribers: (name: string, ...args: any[]) => setTimeout(() => emit(name, ...args), 0),
  call: () => Promise.resolve(undefined),
  unregister: () => {},
  ...extra,
} as Record<string | symbol, unknown>, {
  get: (target, key) => (key in target ? target[key] : key === 'then' ? undefined : () => undefined),
});
w.RegisterViewListener = (_name: string, ready?: () => void) => {
  if (ready) setTimeout(ready, 0);
  return listener();
};
w.RegisterCommBusListener = (ready?: () => void) => {
  if (ready) setTimeout(ready, 0);
  return listener({ callWasm: () => {}, callSimConnect: () => {}, callLayoutBroadcast: () => {} });
};
/* The event bus of FlyByWire's instruments talks to the other instruments through this. The tablet is alone: the only
 * message for another instrument is the ground power button's. */
w.RegisterGenericDataListener = (ready?: () => void) => {
  if (ready) setTimeout(ready, 0);
  return listener({
    onDataReceived: (key: string, callback: Callback) => on(`data:${key}`, callback),
    send: (key: string, message: any) => {
      if (key !== 'wt.eb.evt' || !Array.isArray(message?.data)) return;
      if (message.data.some((event: any) => event?.topic === 'gpu_toggle')) post('service gpu');
    },
  });
};

/* Airports of the simulator's navigation data (the Performance page's runways): LOAD_AIRPORT answers with the event
 * SendAirport. Our data comes from X-Plane's runways; FlyByWire reads the fields below and nothing else. */
const DESIGNATOR: Record<string, number> = { '': 0, L: 1, R: 2, C: 3, W: 4, A: 5, B: 6 };
const magVars = new Map<string, number>();
const rawAirport = (a: AirportData) => ({
  icao: `A      ${a.icao.padEnd(5)}`, name: a.name, lat: a.lat, lon: a.lon, altitude: a.elevM,
  runways: a.runways.map((r) => ({
    designation: r.ends.map((e) => e.replace(/\D/g, '')).join('-'),
    designatorCharPrimary: DESIGNATOR[r.ends[0].replace(/\d/g, '')] ?? 0,
    designatorCharSecondary: DESIGNATOR[r.ends[1].replace(/\d/g, '')] ?? 0,
    direction: r.headingT, length: r.lengthM, width: 0,
    elevation: (r.elevM[0] + r.elevM[1]) / 2, primaryElevation: r.elevM[0], secondaryElevation: r.elevM[1],
    primaryThresholdLength: r.displacedM[0], secondaryThresholdLength: r.displacedM[1],
  })),
});
const loadAirport = async (facility: string): Promise<boolean> => {
  const a = await airportData(facility.slice(-5).trim());
  if (!a) return false;
  magVars.set(`${a.lat},${a.lon}`, a.magVar);
  emit('SendAirport', rawAirport(a));
  return true;
};
w.Facilities = { getMagVar: (lat: number, lon: number) => magVars.get(`${lat},${lon}`) ?? 0 };
w.Coherent = {
  on, off,
  trigger: () => {},
  call: (name: string, ...args: any[]): Promise<any> => {
    if (name === 'GET_METAR_BY_IDENT') return airportMetar(String(args[0] ?? ''));
    if (name === 'LOAD_AIRPORT') return loadAirport(String(args[0] ?? ''));
    if (name === 'setValueReg_Number' || name === 'setValueReg_Bool' || name === 'setValueReg_String') return writeRegistered(Number(args[0]), args[1]);
    if (name.startsWith('setValue_')) return Promise.resolve();   /* position and attitude are X-Plane's to set */
    return new Promise(() => {});   /* no such simulator service here: never answers, like a missing listener */
  },
};
w.GetStoredData = (key: string): string => getStored(key);
w.SetStoredData = (key: string, value: string): string => { setStored(key, value); return value; };
w.DeleteStoredData = (key: string): string => { setStored(key, ''); return ''; };
w.SearchStoredData = () => null;
onStored((key, value) => emit('FBW_NXDATASTORE_UPDATE', key, value));

/* ---- Variables ------------------------------------------------------------------------------------------ */
/* The simulator hands out a number for each (variable, unit) pair once and reads by that number afterwards;
 * FlyByWire's SDK replaces SimVar.GetSimVarValue/SetSimVarValue with versions that work this way. */
const registered: Array<[string, string]> = [];
const registeredIds = new Map<string, number>();
const registeredId = (name: string, unit: string): number => {
  const key = `${name}\n${unit}`;
  let id = registeredIds.get(key);
  if (id === undefined) {
    id = registered.length;
    registered.push([name, unit]);
    registeredIds.set(key, id);
  }
  return id;
};
const readRegistered = (id: number): any => {
  const r = registered[id];
  return r ? getVar(r[0], r[1]) : 0;
};
const writeRegistered = (id: number, value: any): Promise<void> => {
  const r = registered[id];
  if (r) setVar(r[0], r[1], value);
  return Promise.resolve();
};
w.SimVar = {
  GetSimVarValue: (name: string, unit: string) => getVar(name, unit),
  SetSimVarValue: (name: string, unit: string, value: any) => { setVar(name, unit, value); return Promise.resolve(); },
  GetGlobalVarValue: (name: string, unit: string) => getVar(`E:${name}`, unit),
  GetGameVarValue: (_name: string, unit: string) => {
    const kind = String(unit).toLowerCase();
    return kind === 'xyz' ? { x: 0, y: 0, z: 0 } : kind === 'string' ? '' : 0;
  },
  GetRegisteredId: (name: string, unit: string) => registeredId(String(name), String(unit ?? 'number')),
  IsReady: () => true,
  SimVarBatch: class {
    private readonly list: Array<[string, string]> = [];
    constructor(readonly count = '', readonly index = '') {}
    add(name: string, unit: string) { this.list.push([name, unit]); }
    getCount() { return this.count; }
    getIndex() { return this.index; }
    getNames() { return this.list.map((e) => e[0]); }
    getUnits() { return this.list.map((e) => e[1]); }
  },
  GetSimVarArrayValues: (_batch: unknown, callback?: (values: unknown[]) => void) => { if (callback) setTimeout(() => callback([]), 0); },
};
const zeroStruct = { lat: 0, long: 0, alt: 0, pitchDegree: 0, bankDegree: 0, headingDegree: 0, x: 0, y: 0, z: 0 };
w.simvar = {
  getValueReg: (id: number) => {
    const v = readRegistered(id);
    return typeof v === 'boolean' ? Number(v) : typeof v === 'number' ? v : Number(v) || 0;
  },
  getValueReg_String: (id: number) => {
    const v = readRegistered(id);
    return v === null || v === undefined ? '' : String(v);
  },
  getValue_LatLongAlt: () => ({ ...zeroStruct, lat: Number(getVar('PLANE LATITUDE', 'degree latitude')) || 0, long: Number(getVar('PLANE LONGITUDE', 'degree longitude')) || 0, alt: Number(getVar('PLANE ALTITUDE', 'feet')) || 0 }),
  getValue_LatLongAltPBH: () => ({ lla: { ...zeroStruct }, pbh: { ...zeroStruct } }),
  getValue_PBH: () => ({ ...zeroStruct }),
  getValue_PID_STRUCT: () => ({ pid_p: 0, pid_i: 0, pid_i2: 0, pid_d: 0, i_boundary: 0, i2_boundary: 0, d_boundary: 0 }),
  getValue_XYZ: () => ({ ...zeroStruct }),
};

/* ---- Geometry helpers of the simulator's own scripts (great circle, on a sphere of 3440.065 NM) --------------- */
const DEG = Math.PI / 180;
const EARTH_NM = 3440.065;
class LatLong {
  lat: number;
  long: number;
  constructor(lat: any = 0, long = 0) {
    if (lat && typeof lat === 'object') { this.lat = Number(lat.lat) || 0; this.long = Number(lat.long) || 0; } else { this.lat = Number(lat) || 0; this.long = long; }
  }
  toStringFloat(): string { return `${this.lat.toFixed(6)}, ${this.long.toFixed(6)}`; }
  toString(): string { return `lat ${this.lat.toFixed(2)}, long ${this.long.toFixed(2)}`; }
}
class LatLongAlt extends LatLong {
  alt: number;
  constructor(lat: any = 0, long = 0, alt = 0) {
    super(lat, long);
    this.alt = lat && typeof lat === 'object' ? Number(lat.alt) || 0 : alt;
  }
  toLatLong(): LatLong { return new LatLong(this.lat, this.long); }
}
const greatCircleNm = (a: LatLong, b: LatLong): number => {
  const dLat = (b.lat - a.lat) * DEG;
  const dLon = (b.long - a.long) * DEG;
  const h = Math.sin(dLat / 2) ** 2 + Math.cos(a.lat * DEG) * Math.cos(b.lat * DEG) * Math.sin(dLon / 2) ** 2;
  return 2 * EARTH_NM * Math.asin(Math.min(1, Math.sqrt(h)));
};
const greatCircleHeading = (a: LatLong, b: LatLong): number => {
  const dLon = (b.long - a.long) * DEG;
  const y = Math.sin(dLon) * Math.cos(b.lat * DEG);
  const x = Math.cos(a.lat * DEG) * Math.sin(b.lat * DEG) - Math.sin(a.lat * DEG) * Math.cos(b.lat * DEG) * Math.cos(dLon);
  return (Math.atan2(y, x) / DEG + 360) % 360;
};
const bearingDistance = (bearing: number, nm: number, lat: number, lon: number): LatLongAlt => {
  const d = nm / EARTH_NM;
  const lat1 = lat * DEG;
  const lat2 = Math.asin(Math.sin(lat1) * Math.cos(d) + Math.cos(lat1) * Math.sin(d) * Math.cos(bearing * DEG));
  const lon2 = lon * DEG + Math.atan2(Math.sin(bearing * DEG) * Math.sin(d) * Math.cos(lat1), Math.cos(d) - Math.sin(lat1) * Math.sin(lat2));
  return new LatLongAlt(lat2 / DEG, ((lon2 / DEG + 540) % 360) - 180, 0);
};
w.LatLong = LatLong;
w.LatLongAlt = LatLongAlt;
w.Avionics = {
  Utils: {
    DEG2RAD: DEG,
    RAD2DEG: 1 / DEG,
    computeGreatCircleDistance: greatCircleNm,
    computeDistance: greatCircleNm,
    computeGreatCircleHeading: greatCircleHeading,
    bearingDistanceToCoordinates: bearingDistance,
    clampAngle: (a: number) => ((a % 360) + 360) % 360,
    diffAngle: (a: number, b: number) => ((((b - a) % 360) + 540) % 360) - 180,
    fmod: (a: number, b: number) => a - Math.floor(a / b) * b,
    lerpAngle: (from: number, to: number, t: number) => from + (((((to - from) % 360) + 540) % 360) - 180) * t,
    make_bcd16: (hz: number) => {
      const digits = String(Math.round(hz / 10000)).padStart(5, '0').slice(1);   /* 118.500 MHz -> "1850" */
      return parseInt(digits, 16);
    },
  },
  SVG: { NS: 'http://www.w3.org/2000/svg' },
};

/* The simulator's browser has mouse events only. Libraries that find window.PointerEvent switch to pointer events
 * (the on-screen keyboard does); the touch layer in bridge.ts sends what the simulator would: mouse events. */
try { w.PointerEvent = undefined; } catch { /* fixed by the browser */ }

/* The simulator draws its pages at one device pixel per CSS pixel, and FlyByWire's canvases (the seat map) take
 * their size from this ratio; the display helper may sit on a high-density screen. */
try { Object.defineProperty(window, 'devicePixelRatio', { get: () => 1, configurable: true }); } catch { /* fixed by the browser */ }

/* ---- The simulator's map element -----------------------------------------------------------------------------
 * In the simulator the pushback page lies on a satellite picture of the apron. X-Plane has none to give a page, so
 * this stand-in draws a north-up ground grid at the page's own scale (10 m squares, every 50 m stronger): the
 * aircraft symbol and FlyByWire's turn prediction then move over it as they do over the picture. */
w.SvgMapConfig = class {
  load(_folder: string, done?: () => void) { if (done) setTimeout(done, 0); }
  generateBingMap(_map: unknown) {}
};
const PUSHBACK_PX_PER_M_AT_RANGE_1 = 0.48596;   /* FlyByWire's PushbackMap: screen pixels per metre = this / range */
/** The width of the grid's squares in metres; FlyByWire's map page writes it on the map (patches/ground.mjs). */
export const gridStep = (pxPerM: number): number => {
  let step = 10;
  while (step * pxPerM < 14) step *= 5;
  return step;
};
class GroundGridMap extends HTMLElement {
  m_configId = 0;
  m_configs: unknown[] = [{}];
  private canvas: HTMLCanvasElement | null = null;
  private lat = 0;
  private lon = 0;
  private scaleLat = NaN;   /* one width of a degree for the whole airport: east must not change with the latitude */
  private radius = 370;
  private shown = true;
  connectedCallback() {
    if (this.canvas) return;
    this.style.display = 'block';
    this.style.width = '100%';
    this.style.height = '100%';
    this.canvas = document.createElement('canvas');
    this.canvas.style.width = '100%';
    this.canvas.style.height = '100%';
    this.appendChild(this.canvas);
    this.draw();
  }
  setConfig(id: number) { this.m_configId = id; }
  setBingId(_id: string) {}
  setVisible(shown: boolean) { this.shown = shown; this.draw(); }
  setParams(p: { lla?: { lat: number; long: number }; radius?: number }) {
    if (p?.lla) { this.lat = Number(p.lla.lat) || 0; this.lon = Number(p.lla.long) || 0; }
    if (p?.radius) this.radius = Number(p.radius) || this.radius;
    this.draw();
  }
  private draw() {
    const c = this.canvas;
    if (!c) return;
    const size = Math.max(16, Math.round(this.clientWidth || 600));
    if (c.width !== size) { c.width = size; c.height = size; }
    const g = c.getContext('2d');
    if (!g) return;
    g.fillStyle = '#0b0f17';
    g.fillRect(0, 0, size, size);
    if (!this.shown) return;
    const pxPerM = PUSHBACK_PX_PER_M_AT_RANGE_1 / (this.radius / 1852);
    /* where the centre lies in a local metric grid tied to the ground (north up, east right) */
    const north = this.lat * 111_320;
    if (!(Math.abs(this.lat - this.scaleLat) < 0.1)) this.scaleLat = this.lat;
    const east = this.lon * 111_320 * Math.cos(this.scaleLat * DEG);
    const step = gridStep(pxPerM);
    const half = size / 2;
    const first = (v: number) => Math.floor((v - half / pxPerM) / step) * step;
    g.lineWidth = 1;
    for (let e = first(east); (e - east) * pxPerM <= half; e += step) {
      const x = Math.round(half + (e - east) * pxPerM) + 0.5;
      g.strokeStyle = Math.round(e / step) % 5 === 0 ? '#2a3a55' : '#182233';
      g.beginPath(); g.moveTo(x, 0); g.lineTo(x, size); g.stroke();
    }
    for (let n = first(north); (n - north) * pxPerM <= half; n += step) {
      const y = Math.round(half - (n - north) * pxPerM) + 0.5;
      g.strokeStyle = Math.round(n / step) % 5 === 0 ? '#2a3a55' : '#182233';
      g.beginPath(); g.moveTo(0, y); g.lineTo(size, y); g.stroke();
    }
  }
}
if (!customElements.get('bing-map')) customElements.define('bing-map', GroundGridMap);

/* ---- Classes and helpers of the simulator's own scripts --------------------------------------------------- */
w.BaseInstrument = class extends HTMLElement {};
w.registerInstrument = () => {};
w.Include = { addScript: () => {}, addImport: () => {}, addImports: () => {}, setAsyncLoading: () => {} };
w.Utils = {
  loadFile: () => {},
  RemoveAllChildren: (e: Element) => { while (e.lastChild) e.removeChild(e.lastChild); },
  leadingZeros: (value: number, length: number) => String(Math.floor(Math.abs(value))).padStart(length, '0'),
  Clamp: (value: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, value)),
  inToPx: (v: number) => v * 96,
  DEG2RAD: Math.PI / 180,
  RAD2DEG: 180 / Math.PI,
};
w.LaunchFlowEvent = () => {};
w.RunwayDesignator = {};
w.GameState = { mainmenu: 0, loading: 1, briefing: 2, ingame: 3 };
w.EBrowserEvent = {};
w.CameraState = {};
w.diffAndSetAttribute = (e: Element, n: string, v: string) => { if (e && e.getAttribute(n) !== v) e.setAttribute(n, v); };
w.diffAndSetText = (e: Element, v: string) => { if (e && e.textContent !== v) e.textContent = v; };
w.diffAndSetStyle = (e: HTMLElement, n: string, v: string) => { if (e) (e.style as any)[n] = v; };
w.Name_Z = { msfsToFsIcao: (s: string) => s };
w.SHARED_INSTANCE = {};

/* ---- The page's only "network": FlyByWire's config files (inside the page) and the plugin ------------------ */
w.fetch = xpFetch;

/* ---- Power button (the command a380x/xp12/efb/power) ---------------------------------------------------------- */
/* frame.power.want = [count, on]: a new count asks for this state. frame.power.on: this tablet's last known state; a
 * page that starts with 1 takes the place of one that was lost (the display helper was started again in flight) and
 * switches itself on again. A tablet that is off starts like one touched by hand. */
let wanted: number | undefined;
onFrame(() => {
  const power = getFrame()?.power;
  const want = power?.want as [number, number] | undefined;
  if (!want) return;
  const on = wanted === undefined ? power.on : want[0] !== wanted ? want[1] : undefined;
  if (on !== undefined && Boolean(on) !== screenOn()) {
    if (on) (document.querySelector('#MSFS_REACT_MOUNT .h-screen.w-screen:empty') as HTMLElement | null)?.click();
    else interaction('A32NX_EFB_POWER');
  }
  [wanted] = want;
});

/* ---- Presets' progress ------------------------------------------------------------------------------------- */
let presetText = '';
const tellPreset = (): void => {
  const p = getFrame()?.presets;
  if (!p) return;
  const total = Math.max(1, p.count ?? 1);
  const text = p.active ? `${Math.min(1, (p.step ?? 0) / total)};${p.stepName || ''}` : '';
  if (text && text !== presetText) emit('AIRCRAFT_PRESET_WASM_CALLBACK', text);
  presetText = text;
};
onFrame(tellPreset);
onRegister.set('AIRCRAFT_PRESET_WASM_CALLBACK', () => { presetText = ''; tellPreset(); });
onRegister.set('SetGamercardInfo', () => emit('SetGamercardInfo', { sBuildVersion: `X-Plane ${getFrame()?.fp?.xp ?? '12'}` }));

export { post };
