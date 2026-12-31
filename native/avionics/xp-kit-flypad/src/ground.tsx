/* SPDX-License-Identifier: GPL-3.0-or-later
 * What FlyByWire's Ground, Dispatch and Dashboard pages need here (patches/ground.mjs, patches/dispatch.mjs): the
 * tanks and weights of the aircraft file, the plugin's boarding speed, the true state of the ground services, and the
 * small additions in FlyByWire's style (wheel chocks, take-off trim, payload limit, checks before the pushback). */
import React, { useCallback, useEffect, useRef, useState } from 'react';
import { ArrowRight, CheckCircleFill, DropletFill, ExclamationCircleFill, Snow, TriangleFill, VinylFill, Wind } from 'react-bootstrap-icons';
import { Link } from 'react-router-dom';
import { MetarParserType, Units, useSimVar } from '@flybywiresim/fbw-sdk-react';
import { SimpleInput, t } from '@flybywiresim/flypad';
import PitchTrimUtils from '@shared/PitchTrimUtils';
import { Frame, getFrame, onFrame, post } from './bridge';
import { COCKPIT_DOOR } from './vars';

/** A value of the tablet frame; the component draws itself again only when the value changes. */
export const useFrame = <T extends string | number | boolean | null>(read: (f: Frame) => T): T => {
  const [value, setValue] = useState(() => read(getFrame()));
  useEffect(() => onFrame(() => setValue(read(getFrame()))), []);
  return value;
};

/* ---- Doors, places in frame.doors.ratio ---------------------------------------------------------------------- */
const DOOR_CLOSED = 0.01;   /* above this a door is open or moving, as in the plugin */
const DOOR_OPEN = 0.995;
const BOARDING_DOORS = [0, 2, 6, 8, 10];   /* M1L, M2L, M4L, M5L, U1L */

/* ---- Weights ------------------------------------------------------------------------------------------------ */
/** A limit of this aircraft in kg (frame.weights), or FlyByWire's */
export const aircraftLimit = (name: 'mtow' | 'mzfw' | 'maxFuel', fbw: number): number => getFrame()?.weights?.[name] || fbw;
/** The capacity of a tank in kg, counted as in frame.fuel.tanks, or FlyByWire's */
export const tankCapacity = (tank: number, fbw: number): number => getFrame()?.fuel?.tanks?.[tank]?.[2] || fbw;
const withUnit = (kg: number): string => `${Math.round(Units.kilogramToUser(kg))} ${Units.usingMetric ? 'KGS' : 'LBS'}`;

/** FlyByWire's number field. Left empty it shows the value in use again and reports nothing; theirs stayed empty, and
 *  some pages took that for zero. */
export const NumberField: React.FC<React.ComponentProps<typeof SimpleInput>> = ({ onBlur, ...props }) => {
  const [emptied, setEmptied] = useState(0);
  const done = (text: string): void => {
    if (Number.isNaN(parseFloat(text))) setEmptied((n) => n + 1); else onBlur?.(text);
  };
  return <SimpleInput key={emptied} {...props} onBlur={done} />;
};

/* ---- Payload ------------------------------------------------------------------------------------------------ */
export const useEnginesRunning = (): boolean => useFrame((f) => !!f?.fp?.eng?.some(Boolean));

/* as fp_cabin_step() in a380x_efb_flypad.h: one passenger per open boarding door and 60 kg of cargo at every step */
const BOARDING_STEP_S: Record<string, number> = { REAL: 5, FAST: 0.5 };
const CARGO_STEP_KG = 60;
const seatsThatChange = (now: number, planned: number): number => (BigInt(now || 0) ^ BigInt(planned || 0)).toString(2).replaceAll('0', '').length;
const boardingSteps = (f: Frame): number => {
  const cabin = f?.fp?.pax;
  if (!cabin) return 0;
  const doors = BOARDING_DOORS.filter((door) => f.doors.ratio[door] > DOOR_OPEN).length;
  const seats = cabin.act.reduce((sum: number, now: number, i: number) => sum + seatsThatChange(now, cabin.des[i]), 0);
  const cargo = cabin.cargo.reduce((sum: number, now: number, i: number) => sum + Math.ceil(Math.abs(cabin.cargoDes[i] - now) / CARGO_STEP_KG), 0);
  return Math.max(Math.ceil(seats / Math.max(1, doors)), cargo);
};
/** The time the plugin still needs for the planned load, in whole seconds */
export const useBoardingSeconds = (rate: string): number => Math.ceil(useFrame(boardingSteps) * (BOARDING_STEP_S[rate] ?? 0));

/** The bar of a cargo hold follows the finger, also beyond its ends. `onShare` learns how full the hold is, 0 to 1. */
export const CargoTouch: React.FC<{ width: number; onShare: (share: number) => void }> = ({ width, onShare, children }) => {
  const bar = useRef<HTMLDivElement>(null);
  const press = (pressed: React.MouseEvent): void => {
    const follow = (e: { clientX: number }): void => {
      if (bar.current) onShare(Math.min(1, Math.max(0, (e.clientX - bar.current.getBoundingClientRect().left) / width)));
    };
    const release = (): void => {
      document.removeEventListener('mousemove', follow);
      document.removeEventListener('mouseup', release);
    };
    document.addEventListener('mousemove', follow);
    document.addEventListener('mouseup', release);
    follow(pressed);
  };
  return <div className="grabbable -m-3 cursor-pointer p-3" onMouseDown={press}><div ref={bar}>{children}</div></div>;
};

/** Shown when the plan is heavier than X-Plane lets this aircraft carry */
export const PayloadLimit: React.FC = () => {
  const excess = useFrame((f) => {
    const cabin = f?.fp?.pax;
    if (!cabin || !f.weights.maxPayload) return 0;
    const pax = cabin.des.reduce((sum: number, seats: number) => sum + seatsThatChange(0, seats), 0);
    const kg = pax * cabin.paxKg + cabin.cargoDes.reduce((sum: number, hold: number) => sum + hold, 0);
    return Math.round(Math.max(0, kg - f.weights.maxPayload));
  });
  if (!excess) return null;
  return (
    <p className="ml-6 flex items-center text-utility-amber">
      {t('XP.Payload.AboveLimit', [{ excess: withUnit(excess) }])}
    </p>
  );
};

/** The stabiliser setting for take-off that belongs to the gross weight CG on the chart: the plugin's for the loaded
 *  aircraft, the same FlyByWire formula for a plan. Written as on the MFD's PERF page. */
export const TakeoffTrim: React.FC<{ cg: number; loaded: boolean }> = ({ cg, loaded }) => {
  const ths = useFrame((f) => (f?.ac?.onGround ? f.weights.cg?.ths ?? null : null));
  if (ths === null) return null;
  const degrees = Math.round((loaded ? ths : PitchTrimUtils.cgToPitchTrim(cg)) * 10) / 10;
  return (
    <p className="absolute bottom-2 right-4 font-mono font-medium text-theme-highlight drop-shadow">
      {t('XP.Payload.TakeoffTrim')}
      <span className="ml-3 font-bold">{`${degrees >= 0 ? 'UP' : 'DN'} ${Math.abs(degrees).toFixed(1)}`}</span>
    </p>
  );
};

/* ---- Services ------------------------------------------------------------------------------------------------ */
enum Button { Hidden, Disabled, Inactive, Called, Active, Released }   /* ServiceButtonState in A380Services.tsx */
/* frame.fp.svc: jet bridge, stairs, baggage, catering, fuel, ground power, air starter, air conditioning, water and
 * lavatory; each away, coming, there or leaving */
const STAGES = [Button.Inactive, Button.Called, Button.Active, Button.Released];
const serviceButtons = (f: Frame): Button[] => {
  const standing = !!f?.ac?.onGround && Math.abs(f.fp?.gs ?? 0) < 0.5;
  const available = standing && !f.fp?.push?.attached;
  const stages: number[] = f?.fp?.svc ?? [];
  const service = (i: number): Button => (available ? STAGES[stages[i]] ?? Button.Inactive : Button.Disabled);
  /* a door that a service works at belongs to the service. One whose jet bridge is only "called" (5) may need the pilot */
  const bridge = (i: number): boolean => [2, 3, 4].includes(f?.jet?.door?.[i] ?? 0);
  const door = (n: number, ...users: (number | boolean)[]): Button => {
    const ratio = f?.doors?.ratio?.[n] ?? 0;
    if (!available || users.some((i) => (typeof i === 'number' ? stages[i] : i))) return Button.Disabled;
    return ratio <= DOOR_CLOSED ? Button.Inactive : ratio > DOOR_OPEN ? Button.Active : Button.Called;
  };
  /* also with the tug attached: forgotten chocks have to go before the pushback */
  const inPlace = f?.ground?.chocks ?? null;
  const chocks = inPlace === null ? Button.Hidden : !f.ac.onGround ? Button.Disabled : inPlace ? Button.Active : standing ? Button.Inactive : Button.Disabled;
  return [door(0, bridge(0), 1), door(2, bridge(1), 1), door(10, bridge(2)), door(9, 3), door(17, 2), service(0), service(1), service(4), service(5), service(2), service(3), chocks,
    service(6), service(7), service(8)];
};
/** The button states of the Services page. FlyByWire keeps them in the page and lets timers guess what the vehicles do;
 *  here the plugin knows, so both tablets agree and a page opened again shows what is there. */
export const useServiceButtons = (): Record<string, Button> => {
  const states = useFrame((f) => serviceButtons(f).join(' ')).split(' ').map(Number);
  return {
    boarding1DoorButtonState: states[0], boarding2DoorButtonState: states[1], boarding3DoorButtonState: states[2],
    serviceDoorButtonState: states[3], cargo1DoorButtonState: states[4], jetWayButtonState: states[5], stairsButtonState: states[6],
    fuelTruckButtonState: states[7], gpuButtonState: states[8], baggageButtonState: states[9], cateringButtonState: states[10],
    wheelChocksButtonState: states[11], airStarterButtonState: states[12], airConditioningButtonState: states[13], waterButtonState: states[14],
  };
};
/** The services FlyByWire's page does not know: call, or send away while it comes or is there */
export const toggleService = (name: 'asu' | 'acu' | 'water', state: number): void =>
  post(`fp svc${name} ${state === Button.Inactive || state === Button.Released ? 1 : 0}`);
export { DropletFill as WaterIcon, Snow as AirConditioningIcon, Wind as AirStarterIcon };
export const toggleChocks = (): void => post('service chocks');
/** As on FlyByWire's A320 page, as large as the other icons */
export const ChocksIcon: React.FC = () => (
  <div className="flex h-9 w-9 items-end justify-center pb-1 text-current">
    <TriangleFill size={10} className="shrink-0" />
    <VinylFill size={28} className="-mx-0.5 shrink-0" />
    <TriangleFill size={10} className="shrink-0" />
  </div>
);
/** The ram air turbine after it came out (in flight by itself, or RAT MAN ON): the crew cannot take it in, the ground
 *  panel can. Nothing is shown while it is in its bay. */
export const StowRat: React.FC = () => {
  const state = useFrame((f) => f?.ground?.rat ?? 0);
  const standing = useFrame((f) => !!f?.ac?.onGround && Math.abs(f.fp?.gs ?? 0) < 0.5);
  if (!state) return null;
  const ready = state === 2 && standing;
  return (
    <button
      type="button"
      disabled={!ready}
      onClick={() => post('service rat')}
      className={`absolute flex h-11 items-center rounded-md border-2 px-4 font-manrope font-bold transition duration-100 ${ready ? 'border-utility-amber text-utility-amber hover:bg-utility-amber hover:text-theme-body' : 'border-theme-accent text-theme-text opacity-80'}`}
      style={{ right: 704, top: 572 }}
    >
      {t(state === 3 ? 'XP.Services.RatStowing' : ready ? 'XP.Services.RatStow' : 'XP.Services.RatOut')}
    </button>
  );
};
export const AllDoorsLink: React.FC = () => (
  <Link
    to="/doors"
    className="absolute flex h-11 items-center border-b-2 border-theme-highlight text-theme-highlight opacity-80 transition duration-100 hover:opacity-100"
    style={{ right: 930, top: 806 }}
  >
    <span className="font-manrope mr-2 font-bold text-theme-highlight">{t('XP.Services.AllDoors')}</span>
    <ArrowRight className="fill-current" />
  </Link>
);

/* ---- Pushback ----------------------------------------------------------------------------------------------- */
/** A pedal or stick axis that moves the tug, and `hold`: called whenever the page itself commands the tug. The axis
 *  then counts again only after it moved by a tenth of its travel, so an axis that trembles at rest leaves the
 *  sliders alone. */
export const useTugAxis = (name: string, travel: number): [number, () => void] => {
  const [position] = useSimVar(name, 'number', 50);
  const now = useRef(position);
  const held = useRef<number | null>(position);   /* where the axis lay when the page took over */
  const used = useRef(position);
  now.current = position;
  if (held.current !== null && Math.abs(position - held.current) >= travel / 10) held.current = null;
  if (held.current === null) used.current = position;
  const hold = useCallback(() => { held.current = now.current; }, []);
  return [used.current, hold];
};

const Check: React.FC<{ done: boolean }> = ({ done, children }) => (
  <div className={`flex items-center space-x-3 ${done ? 'text-utility-green' : 'text-utility-amber'}`}>
    {done ? <CheckCircleFill size={20} /> : <ExclamationCircleFill size={20} />}
    <span>{children}</span>
  </div>
);
/** What has to be done before the tug moves the aircraft: green when it is, amber when not. In the free corner of the
 *  map: between the controls the words of most languages do not fit. */
export const BeforePushback: React.FC = () => {
  const onGround = useFrame((f) => !!f?.ac?.onGround);
  const open = useFrame((f) => !!f?.doors?.ratio?.some((ratio: number, door: number) => ratio > DOOR_CLOSED && door !== COCKPIT_DOOR));
  const slides = useFrame((f) => !!f?.doors?.slides?.every(Boolean));
  const beacon = useFrame((f) => !!f?.ac?.beacon);
  const chocks = useFrame((f) => !!f?.ground?.chocks);
  const brake = useFrame((f) => (f?.ac?.parkBrake ?? 0) > 0.5);
  const tug = useFrame((f) => !!f?.fp?.push?.attached && !!f.fp.push.disc);
  if (!onGround) return null;
  return (
    <div className="absolute left-6 top-6 z-30 space-y-1 rounded-md bg-theme-secondary px-4 py-3" style={{ marginTop: 0 }}>
      <p className="font-bold">{t('XP.Pushback.Before')}</p>
      <Check done={!open}>{t(open ? 'XP.Pushback.DoorsOpen' : 'XP.Pushback.DoorsClosed')}</Check>
      <Check done={slides}>{t(slides ? 'XP.Pushback.SlidesArmed' : 'XP.Pushback.SlidesDisarmed')}</Check>
      <Check done={beacon}>{t(beacon ? 'XP.Pushback.BeaconOn' : 'XP.Pushback.BeaconOff')}</Check>
      <Check done={!chocks}>{t(chocks ? 'XP.Pushback.ChocksInPlace' : 'XP.Pushback.ChocksRemoved')}</Check>
      {/* on until the tug holds the aircraft, then off */}
      <Check done={brake !== tug}>{`${t('Pushback.ParkingBrake.Title')} ${t(`Pushback.ParkingBrake.${brake ? 'On' : 'Off'}`)}`}</Check>
    </div>
  );
};

/* ---- Dispatch ----------------------------------------------------------------------------------------------- */
/** The airline and the registration with which the folder name of a livery begins: "Lufthansa D-AIMM Old Livery" ->
 *  "Lufthansa D-AIMM". Other names stay whole. */
export const airlineOf = (livery: string): string => /^.*?\b[A-Z0-9]{1,2}-[A-Z0-9]{3,5}\b/.exec(livery)?.[0] ?? livery;

/* ---- Dashboard ---------------------------------------------------------------------------------------------- */
/** Wind, temperature and dew point as the weather report gives them, null when it does not: FlyByWire's parser leaves 0
 *  for a missing value and makes 180 degrees of a variable wind. */
export const reported = (metar: MetarParserType): Record<'wind' | 'temperature' | 'dewpoint', string | null> => {
  const [report] = metar.raw_text.split(/ (?:TEMPO|BECMG|RMK)/);
  const [, from] = / (\d{3}|VRB)P?\d+(?:G\d+)?(?:KT|MPS|KPH)/.exec(report) ?? [];
  const [, temperature, dewpoint] = / (M?\d\d)\/(M?\d\d)?/.exec(report) ?? [];
  const celsius = (text?: string): string | null => (text ? `${Number(text.replace('M', '-'))} °C` : null);
  return {
    wind: from ? `${from === 'VRB' ? from : `${Number(from)}°`} / ${metar.wind.speed_kts.toFixed(0)} kts` : null,
    temperature: celsius(temperature),
    dewpoint: celsius(dewpoint),
  };
};
