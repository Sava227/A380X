/* SPDX-License-Identifier: GPL-3.0-or-later
 * The MSFS variables FlyByWire's flyPad reads and writes, mapped onto the tablet frame and the plugin's actions.
 * A written value is returned at once and dropped as soon as the plugin has answered (frame.ack). Names without a
 * meaning in this aircraft live in a small table the plugin shares between both tablets ("lv"). */
import { getFrame, markDirty, onFrame, post } from './bridge';

const KG_PER_LB = 0.45359237;
/* FlyByWire's fuel density (fuel weight per gallon); the tank pictures work in gallons. */
const KG_PER_GAL = 3.039075693483925;

/* FlyByWire's fuel system tanks 1..11 are the plugin's tanks in the same order:
 * L OUTR, FEED 1, L MID, L INR, FEED 2, FEED 3, R INR, R MID, FEED 4, R OUTR, TRIM (a380x_efb_tank_names) */
const TANK_COUNT = 11;
/* The 14 cabin stations, in FlyByWire's order (cabin.json5 seatMap) */
export const STATIONS = [
  'MAIN_FWD_A', 'MAIN_FWD_B', 'MAIN_MID_1A', 'MAIN_MID_1B', 'MAIN_MID_1C', 'MAIN_MID_2A', 'MAIN_MID_2B', 'MAIN_MID_2C',
  'MAIN_AFT_A', 'MAIN_AFT_B', 'UPPER_FWD', 'UPPER_MID_A', 'UPPER_MID_B', 'UPPER_AFT',
];
const HOLDS = ['FWD', 'AFT', 'BULK'];
/* FlyByWire's exits (INTERACTIVE POINT n, TOGGLE_AIRCRAFT_EXIT n + 1) -> door of DOORS: the 16 cabin doors in the same
 * order (9 = main deck 5 right; the Services page calls it "Main4Right"), 16 forward cargo, 17 aft cargo */
const EXITS: Record<number, number> = { 16: 17, 17: 18 };
for (let i = 0; i < 16; i += 1) EXITS[i] = i;
export const COCKPIT_DOOR = 16;   /* its place in DOORS: nothing outside depends on it */
export const DOORS = [
  'M1L', 'M1R', 'M2L', 'M2R', 'M3L', 'M3R', 'M4L', 'M4R', 'M5L', 'M5R', 'U1L', 'U1R', 'U2L', 'U2R', 'U3L', 'U3R',
  'CKPT', 'FWD', 'AFT', 'BULK',
];
/* frame.fp.sw: cockpit switches and levers that FlyByWire's checklists can look at (a380x_efb_flypad.inc) */
enum Sw { SeatBelts, Beacon, GearDown, SpoilersArmed, BatteriesAuto, RtoArmed, CrewOxygenOff, EmerExitLight, FuelPumpsOn, WingLights, RudderTrim }

type Reader = (f: any, fp: any) => any;
type Writer = (value: any) => string | null;

const num = (v: any, fallback = 0): number => (typeof v === 'number' && Number.isFinite(v) ? v : fallback);
const bool = (v: any): number => (v ? 1 : 0);
const int = (v: any): number => Math.round(Number(v) || 0);
const dec = (v: any, digits = 2): string => String(Number((Number(v) || 0).toFixed(digits)));
const sw = (p: any, i: Sw, missing = 0): number => num(p.sw?.[i], missing);
const doorOpen = (f: any, door: number): number => {
  const ratio = num(f?.doors?.ratio?.[door]);
  return ratio > 0.995 ? 1 : ratio < 0.005 ? 0 : ratio;
};
/* The ground services the plugin runs for the Services page: frame.fp.svc = [jetway, stairs, baggage, catering, fuel,
 * ground power, air starter, air conditioning, water and lavatory], each 0 away, 1 coming, 2 there, 3 leaving */
const SERVICES = ['jet', 'stairs', 'bags', 'cater', 'fuel'];
const service = (i: number): string => {
  const stage = num(getFrame()?.fp?.svc?.[i]);
  return `fp svc${SERVICES[i]} ${stage === 0 || stage === 3 ? 1 : 0}`;
};

const readers: Record<string, Reader> = {
  'L:XP_RANDOM_FAILURES': (f) => num(f.failure_hours),
  'SIM ON GROUND': (f) => bool(f.ac.onGround),
  'GROUND VELOCITY': (_f, p) => num(p.gs),
  'GPS GROUND SPEED': (_f, p) => num(p.gs),
  'INDICATED ALTITUDE': (f, p) => num(p.alt, num(f.ac.altFt)),
  'VERTICAL SPEED': (_f, p) => num(p.vs),
  'PLANE LATITUDE': (f, p) => num(p.lat, num(f.ac.lat)),
  'PLANE LONGITUDE': (f, p) => num(p.lon, num(f.ac.lon)),
  'GPS POSITION LAT': (f, p) => num(p.lat, num(f.ac.lat)),
  'GPS POSITION LON': (f, p) => num(p.lon, num(f.ac.lon)),
  'PLANE HEADING DEGREES TRUE': (_f, p) => num(p.hdgT),
  'PLANE HEADING DEGREES MAGNETIC': (_f, p) => num(p.hdgM),
  'PLANE PITCH DEGREES': (_f, p) => num(p.pitch),
  'E:ZULU TIME': (_f, p) => num(p.zulu),
  'E:LOCAL TIME': (_f, p) => num(p.local),
  'E:ABSOLUTE TIME': (_f, p) => num(p.abs),
  'E:ZULU DAY OF WEEK': (_f, p) => num(p.dow, 1),
  'E:ZULU DAY OF MONTH': (_f, p) => num(p.day, 1),
  'E:ZULU MONTH OF YEAR': (_f, p) => num(p.month, 1),
  'E:TIME OF DAY': (_f, p) => num(p.tod, 1),
  'E:SIMULATION RATE': (_f, p) => num(p.rate, 1),
  'GLASSCOCKPIT AUTOMATIC BRIGHTNESS': (f) => num(f.settings?.brightness, 100),
  TITLE: (f, p) => p.livery || `Airbus ${f.ac.variant}`,
  'ATC AIRLINE': (_f, p) => p.airline ?? '',
  'EMPTY WEIGHT': (f, p) => num(p.oew, num(f.weights.oew)),
  'TOTAL WEIGHT': (f) => num(f.weights.gw),
  'FUEL WEIGHT PER GALLON': () => KG_PER_GAL,
  'PUSHBACK ATTACHED': (_f, p) => bool(p.push?.attached),
  'PUSHBACK STATE': (_f, p) => num(p.push?.state, 3),
  'PUSHBACK ANGLE': (_f, p) => num(p.push?.steer),
  'PUSHBACK AVAILABLE': (f) => bool(f.ac.onGround),
  'COM ACTIVE FREQUENCY:1': (f) => num(f.radios.com1[0]) * 1000,
  'COM STANDBY FREQUENCY:1': (f) => num(f.radios.com1[1]) * 1000,
  'L:A32NX_IS_STATIONARY': (_f, p) => bool(Math.abs(num(p.gs)) < 0.5),
  'L:A32NX_FMGC_FLIGHT_PHASE': (_f, p) => num(p.phase),
  'L:A32NX_FWC_FLIGHT_PHASE': (f) => num(f.ac.phase),
  'L:A32NX_ELEC_AC_1_BUS_IS_POWERED': (f) => bool(f.ac.aircraftPower),
  'L:A32NX_ELEC_DC_2_BUS_IS_POWERED': (f) => bool(f.ac.aircraftPower),
  'L:A32NX_EXT_PWR_AVAIL:1': (f) => bool(f.ground.gpu),
  'LIGHT BEACON': (_f, p) => bool(sw(p, Sw.Beacon)),
  'LIGHT WING': (_f, p) => bool(sw(p, Sw.WingLights)),
  'CABIN SEATBELTS ALERT SWITCH': (_f, p) => bool(sw(p, Sw.SeatBelts)),
  'L:A32NX_SPOILERS_ARMED': (_f, p) => bool(sw(p, Sw.SpoilersArmed)),
  'L:A32NX_AUTOBRAKES_RTO_ARMED': (_f, p) => bool(sw(p, Sw.RtoArmed)),
  'L:A32NX_RUDDER_TRIM_1_COMMANDED_POSITION': (_f, p) => sw(p, Sw.RudderTrim),
  'L:A32NX_RUDDER_TRIM_2_COMMANDED_POSITION': (_f, p) => sw(p, Sw.RudderTrim),
  'L:PUSH_OVHD_OXYGEN_CREW': (_f, p) => bool(sw(p, Sw.CrewOxygenOff)),
  'L:XMLVAR_SWITCH_OVHD_INTLT_EMEREXIT_POSITION': (_f, p) => sw(p, Sw.EmerExitLight),
  'L:A32NX_PARK_BRAKE_LEVER_POS': (f) => bool(num(f.ac.parkBrake) > 0.5),
  'L:A32NX_HYD_NW_STRG_DISC_ECAM_MEMO': (_f, p) => bool(p.push?.disc),
  'L:A32NX_PUSHBACK_SYSTEM_ENABLED': (_f, p) => bool(p.push?.enabled),
  'L:A32NX_PUSHBACK_HDG_FACTOR': (_f, p) => num(p.push?.hdg) / 100,
  'L:A32NX_PUSHBACK_SPD_FACTOR': (_f, p) => num(p.push?.spd) / 100,
  'L:A32NX_RUDDER_PEDAL_POSITION': (_f, p) => num(p.push?.rudder),
  'L:A32NX_SIDESTICK_POSITION_Y': (_f, p) => num(p.push?.stick) / 100,
  'L:A32NX_AIRCRAFT_PRESET_LOAD': (f) => num(f.presets?.active),
  'L:A32NX_AIRCRAFT_PRESET_LOAD_EXPEDITE': (_f, p) => bool(p.expedite),
  'L:A32NX_TOTAL_FUEL_QUANTITY': (f) => num(f.weights.fob),
  'L:A32NX_FUEL_DESIRED': (f) => num(f.fuel.target, num(f.weights.fob)),
  'L:A32NX_REFUEL_STARTED_BY_USR': (f) => bool(f.fuel.refuelling),
  'L:A32NX_BOARDING_STARTED_BY_USR': (_f, p) => bool(p.pax?.boarding),
  'L:A32NX_WB_PER_PAX_WEIGHT': (_f, p) => num(p.pax?.paxKg, 84),
  'L:A32NX_WB_PER_BAG_WEIGHT': (_f, p) => num(p.pax?.bagKg, 20),
  'L:A32NX_AIRFRAME_ZFW': (f, p) => num(p.wb?.[0], num(f.weights.zfw)),
  'L:A32NX_AIRFRAME_ZFW_CG_PERCENT_MAC': (_f, p) => num(p.wb?.[1]),
  'L:A32NX_AIRFRAME_GW': (f, p) => num(p.wb?.[2], num(f.weights.gw)),
  'L:A32NX_AIRFRAME_GW_CG_PERCENT_MAC': (_f, p) => num(p.wb?.[3]),
  'L:A32NX_AIRFRAME_ZFW_DESIRED': (_f, p) => num(p.wb?.[4]),
  'L:A32NX_AIRFRAME_ZFW_CG_PERCENT_MAC_DESIRED': (_f, p) => num(p.wb?.[5]),
  'L:A32NX_AIRFRAME_GW_DESIRED': (_f, p) => num(p.wb?.[6]),
  'L:A32NX_AIRFRAME_GW_CG_PERCENT_MAC_DESIRED': (_f, p) => num(p.wb?.[7]),
  'L:A32NX_DESTINATION_FUEL_ON_BOARD': (_f, p) => num(p.destFob),
  'L:A32NX_GPS_WP_DISTANCE': (_f, p) => num(p.wpDist),
  'L:A32NX_AUTOPILOT_FPA_SELECTED': (_f, p) => num(p.fpa),
  'L:A32NX_TRK_FPA_MODE_ACTIVE': (_f, p) => bool(p.trkFpa),
  'L:A32NX_PAUSE_AT_TOD_ARMED': (_f, p) => bool(p.todArmed),
  'L:A32NX_CONFIG_ADIRS_IR_ALIGN_TIME': (_f, p) => num(p.alignTime),
  'L:A32NX_CABIN_AUTOBRIGHTNESS': () => 100,
  'L:A32NX_LIGHTING_PRESET_LOAD': () => 0,
  'L:A32NX_LIGHTING_PRESET_SAVE': () => 0,
  'L:A32NX_OUTDATED_VERSION': () => 0,
};

for (let i = 1; i <= 4; i += 1) readers[`ENG COMBUSTION:${i}`] = (_f, p) => bool(p.eng?.[i - 1]);
for (let i = 0; i < TANK_COUNT; i += 1) {
  readers[`FUELSYSTEM TANK QUANTITY:${i + 1}`] = (f) => num(f.fuel.tanks[i]?.[1]) / KG_PER_GAL;
}
STATIONS.forEach((name, i) => {
  readers[`L:A32NX_PAX_${name}`] = (_f, p) => Number(p.pax?.act?.[i] ?? 0);
  readers[`L:A32NX_PAX_${name}_DESIRED`] = (_f, p) => Number(p.pax?.des?.[i] ?? 0);
});
HOLDS.forEach((name, i) => {
  readers[`L:A32NX_CARGO_${name}`] = (_f, p) => num(p.pax?.cargo?.[i]);
  readers[`L:A32NX_CARGO_${name}_DESIRED`] = (_f, p) => num(p.pax?.cargoDes?.[i]);
});
Object.entries(EXITS).forEach(([exit, door]) => { readers[`INTERACTIVE POINT OPEN:${exit}`] = (f) => doorOpen(f, door); });
readers['INTERACTIVE POINT OPEN:18'] = (_f, p) => [0, 0.5, 1, 0.5][num(p.svc?.[4])] ?? 0;
['CENTER_SMALL', 'CENTER', 'LEFT', 'RIGHT'].forEach((leg) => {
  readers[`L:A32NX_GEAR_${leg}_POSITION`] = (_f, p) => (sw(p, Sw.GearDown) ? 100 : 0);
});
/* the batteries' switches, one bit each in this order. They and the pumps read on when the frame lacks them: OFF is
 * what the checklists wait for. */
['1', 'ESS', '2', 'APU'].forEach((name, i) => {
  readers[`L:A32NX_OVHD_ELEC_BAT_${name}_PB_IS_AUTO`] = (_f, p) => (sw(p, Sw.BatteriesAuto, 15) >> i) & 1;
});
/* "FUEL PUMPS ... OFF" looks at the circuits of all 20 pumps: each reads 1 while any pump is on */
[2, 3, ...Array.from({ length: 16 }, (_, i) => 64 + i), 80, 81].forEach((n) => {
  readers[`CIRCUIT CONNECTION ON:${n}`] = (_f, p) => bool(sw(p, Sw.FuelPumpsOn, 1));
});
/* The throttle calibration (Settings > Sim Options > Throttle Detents): frame.thr, actions "thr ...". One axis moves
 * throttles 1 to 4, two move 1+2 and 3+4 (FlyByWire reads them as inputs 1 and 3): a throttle without an axis of its own
 * shows its leader's detents and is not written. Numbers travel in 1/1000. */
const DETENTS = ['REVERSE', 'REVERSE_IDLE', 'IDLE', 'CLIMB', 'FLEXMCT', 'TOGA'];
const leader = (f: any, n: number): number => { const axes = num(f?.thr?.axes, 4); return axes === 1 ? 1 : axes === 2 ? (n > 2 ? 3 : 1) : n; };
for (let n = 1; n <= 4; n += 1) {
  readers[`L:A32NX_THROTTLE_MAPPING_INPUT:${n}`] = (f) => num(f.thr?.in?.[n - 1]) / 1000;
  readers[`L:A32NX_THROTTLE_MAPPING_USE_REVERSE_ON_AXIS:${n}`] = (f) => bool(f.thr?.rev);
  readers[`L:A32NX_THROTTLE_MAPPING_USE_TOGA_ON_AXIS:${n}`] = (f) => bool(f.thr?.toga);
  DETENTS.forEach((detent, d) => ['LOW', 'HIGH'].forEach((end, e) => {
    readers[`L:A32NX_THROTTLE_MAPPING_${detent}_${end}:${n}`] = (f) => num(f.thr?.lim?.[leader(f, n) - 1]?.[2 * d + e]) / 1000;
  }));
}
readers['L:XP_THROTTLE_AXES'] = (f) => num(f.thr?.axes, 4);
/* The aircraft's failures (frame.failures: [identifier, 0 working / 1 armed / 2 failed]), one variable each:
 * src/overrides/failures-orchestrator.ts */
const FAILURE = /^L:XP_FAILURE_(\d+)$/;

const writers: Record<string, Writer> = {
  'L:XP_RANDOM_FAILURES': (v) => `fail_random ${int(v)}`,   /* one per that many flight hours, 0 = off */
  'L:A32NX_FUEL_DESIRED': (v) => `fp fuel ${dec(Math.max(0, Number(v) || 0))}`,
  'L:A32NX_REFUEL_STARTED_BY_USR': (v) => `fp refuel ${bool(v)}`,
  'L:A32NX_BOARDING_STARTED_BY_USR': (v) => `fp board ${bool(v)}`,
  'L:A32NX_WB_PER_PAX_WEIGHT': (v) => `fp paxkg ${dec(v)}`,
  'L:A32NX_WB_PER_BAG_WEIGHT': (v) => `fp bagkg ${dec(v)}`,
  'L:A32NX_AIRCRAFT_PRESET_LOAD': (v) => `fp preset ${int(v)}`,
  'L:A32NX_AIRCRAFT_PRESET_LOAD_EXPEDITE': (v) => `fp expedite ${bool(v)}`,
  'L:A32NX_LIGHTING_PRESET_LOAD': (v) => (int(v) > 0 ? `fp lightload ${int(v)}` : null),
  'L:A32NX_LIGHTING_PRESET_SAVE': (v) => (int(v) > 0 ? `fp lightsave ${int(v)}` : null),
  'L:A32NX_PARK_BRAKE_LEVER_POS': (v) => `fp parkbrk ${bool(v)}`,
  'L:A32NX_PUSHBACK_SYSTEM_ENABLED': (v) => `fp pushsys ${bool(v)}`,
  'L:A32NX_PUSHBACK_HDG_FACTOR': (v) => `fp pushhdg ${int(Number(v) * 100) + 100}`,
  'L:A32NX_PUSHBACK_SPD_FACTOR': (v) => `fp pushspd ${int(Number(v) * 100) + 100}`,
  'K:TOGGLE_PUSHBACK': (v) => `fp pushstate ${v ? 3 : 0}`,   /* a Bool event: 0 calls the tug, 3 arrives as true and releases it */
  'PUSHBACK WAIT': () => null,   /* the tug holds whenever the commanded speed is 0 */
  'K:TUG_DISABLE': () => null,   /* sent whenever the nose wheel steering is connected: the tug has already left then */
  'L:A32NX_CONFIG_ADIRS_IR_ALIGN_TIME': (v) => `fp aligntime ${int(v)}`,
  'K:COM_RADIO_SET_HZ': (v) => `fp com1 ${int(Number(v) / 1000)}`,
  'K:COM_STBY_RADIO_SET_HZ': (v) => `fp com1s ${int(Number(v) / 1000)}`,
  'K:SIM_RATE_INCR': () => 'fp simrate 1',
  'K:SIM_RATE_DECR': () => 'fp simrate 0',
  'K:TOGGLE_JETWAY': () => service(0),
  'K:TOGGLE_RAMPTRUCK': () => service(1),
  'K:REQUEST_LUGGAGE': () => service(2),
  'K:REQUEST_CATERING': () => service(3),
  'K:REQUEST_FUEL_KEY': () => service(4),
  /* says where the door shall go: both tablets may ask for the same door at the same time */
  'K:TOGGLE_AIRCRAFT_EXIT': (v) => {
    const door = EXITS[int(v) - 1];
    if (door === undefined) return null;
    const moving = doorWanted.get(door);
    const now = doorOpen(getFrame(), door);
    const age = moving ? Date.now() - moving.at : Infinity;
    const stuck = age > 3000 && now === (moving?.open ? 0 : 1);   /* refused: the door did not start to move */
    const open = moving && age < 12000 && !stuck ? moving.open : now > 0.5;
    doorWanted.set(door, { open: !open, at: Date.now() });
    return `fp door${open ? 'close' : 'open'} ${door}`;
  },
};
for (let n = 1; n <= 4; n += 1) {   /* the switches count for all levers: FlyByWire writes them once per throttle */
  writers[`L:A32NX_THROTTLE_MAPPING_USE_REVERSE_ON_AXIS:${n}`] = (v) => (n === 1 ? `thr rev ${bool(v)}` : null);
  writers[`L:A32NX_THROTTLE_MAPPING_USE_TOGA_ON_AXIS:${n}`] = (v) => (n === 1 ? `thr toga ${bool(v)}` : null);
  DETENTS.forEach((detent, d) => ['LOW', 'HIGH'].forEach((end, e) => {
    writers[`L:A32NX_THROTTLE_MAPPING_${detent}_${end}:${n}`] = (v) => (leader(getFrame(), n) === n
      ? `thr ${e ? 'hi' : 'lo'} ${n} ${d} ${Math.round(Math.max(-1, Math.min(1, Number(v) || 0)) * 1000)}` : null);
  }));
}
writers['L:XP_THROTTLE_AXES'] = (v) => `thr axes ${int(v)}`;
writers['K:A32NX.THROTTLE_MAPPING_SET_DEFAULTS'] = () => 'thr defaults';
writers['K:A32NX.THROTTLE_MAPPING_LOAD_FROM_FILE'] = () => 'thr load';
writers['K:A32NX.THROTTLE_MAPPING_LOAD_FROM_LOCAL_VARIABLES'] = () => 'thr apply';
writers['K:A32NX.THROTTLE_MAPPING_SAVE_TO_FILE'] = () => 'thr save';
const doorWanted = new Map<number, { open: boolean; at: number }>();
STATIONS.forEach((name, i) => {
  writers[`L:A32NX_PAX_${name}_DESIRED`] = (v) => `seat ${i} ${Math.max(0, Number(v) || 0).toFixed(0)}`;
});
HOLDS.forEach((name, i) => {
  writers[`L:A32NX_CARGO_${name}_DESIRED`] = (v) => `hold ${i} ${dec(Math.max(0, Number(v) || 0))}`;
});

/** What is mapped, for tools/flypad_dependencies.mjs. */
export const mapped = { read: () => Object.keys(readers), write: () => Object.keys(writers) };

/* The value a read returns right after a write, until the plugin has handled it */
const pending = new Map<string, { value: any; id: number; until: number }>();
/* Values that only matter inside this page */
const local = new Map<string, any>();

const clean = (name: string): string => {
  const trimmed = name.trim();
  const upper = trimmed.startsWith('A:') ? trimmed.slice(2) : trimmed;
  return /^[LKE]:/.test(upper) ? upper : upper.toUpperCase();
};

onFrame(() => {
  const ack = getFrame()?.ack ?? 0;
  const now = Date.now();
  pending.forEach((p, name) => {
    if ((p.id > 0 && ack >= p.id) || now > p.until) pending.delete(name);
  });
});

export const getVar = (rawName: string, unit = ''): any => {
  const name = clean(rawName);
  const waiting = pending.get(name);
  if (waiting) return waiting.value;
  const f = getFrame();
  if (!f) return /string/i.test(unit) ? '' : 0;
  const reader = readers[name];
  if (reader) {
    const value = reader(f, f.fp ?? {});
    if (name === 'TOTAL WEIGHT' && /pound/i.test(unit)) return value / KG_PER_LB;
    return value;
  }
  const failure = FAILURE.exec(name);
  if (failure) return f.failures?.find(([identifier]: [number, number]) => identifier === Number(failure[1]))?.[1] === 2 ? 1 : 0;
  if (local.has(name)) return local.get(name);
  const shared = name.startsWith('L:') ? f.fp?.lv?.[name.slice(2)] : undefined;
  return shared ?? (/string/i.test(unit) ? '' : 0);
};

export const setVar = (rawName: string, _unit: string, value: any): void => {
  const name = clean(rawName);
  markDirty();
  const writer = writers[name];
  const failure = FAILURE.exec(name);
  const action = failure ? `fail ${failure[1]} ${value ? 1 : 0}` : writer?.(value);
  if (!writer && !failure) {
    local.set(name, value);
    return;
  }
  if (!action) return;
  const event = name.startsWith('K:');
  const entry = { value, id: 0, until: Date.now() + 2500 };
  if (!event) pending.set(name, entry);
  post(action, event ? '' : name, (id) => { entry.id = id; });
};
