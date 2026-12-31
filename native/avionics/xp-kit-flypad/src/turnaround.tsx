/* SPDX-License-Identifier: GPL-3.0-or-later
 * The page Ground > Turnaround (patches/turnaround.mjs, docs/TURNAROUND.md): Departure, Arrival and Stop, the numbers it works with, and the list
 * of steps with what each waits for and how long it still takes. The plugin decides everything (turn_json() in a380x_turnaround.inc: frame.turn). */
import React from 'react';
import { ArrowRightCircleFill, CheckCircleFill, Circle, DashCircle, PauseCircleFill } from 'react-bootstrap-icons';
import { Units, usePersistentProperty } from '@flybywiresim/fbw-sdk-react';
import { SelectGroup, SelectItem, t, Toggle } from '@flybywiresim/flypad';
import { Frame, post } from './bridge';
import { useFrame } from './pages/useFrame';

const OFF = 0;
const WAITS = 1;             /* for the aircraft, or for its time */
const ENDED = 4;
const ARRIVAL = 1;
const isRunning = (phase: number): boolean => phase !== OFF && phase !== ENDED;
const isWorking = (f: Frame): boolean => (f.turn?.phase ?? OFF) > WAITS && f.turn?.phase !== ENDED;      /* numbers and start are settled */
const settled = (working: boolean): string => (working ? 'pointer-events-none opacity-50' : '');

const duration = (s: number): string => (s < 120 ? `${s} s` : `${Math.ceil(s / 60)} min`);
const about = (s: number | undefined): string => (s !== undefined && s > 0 ? t('XP.Turn.About').replace('{time}', duration(s)) : '');
const mass = (kg: number): string => `${Math.round(Units.kilogramToUser(kg))} ${Units.usingMetric ? 'kg' : 'lb'}`;

/* ---- The left side: what to press ------------------------------------------------------------------------------------ */
type Look = [look: string, touched: string];
const BEGIN: Look = ['border-theme-highlight bg-theme-highlight text-theme-body', 'hover:bg-theme-body hover:text-theme-highlight'];
const RUNS: Look = ['border-utility-green text-utility-green', ''];
const STOP: Look = ['border-utility-red text-utility-red', 'hover:bg-utility-red hover:text-theme-body'];

const Press: React.FC<{ look: Look; title: string; note?: string; off: boolean; action: string }> = ({ look, title, note, off, action }) => (
  <button
    type="button"
    className={`flex h-20 w-full flex-col items-center justify-center rounded-md border-2 transition duration-100 ${look[0]} ${off ? 'pointer-events-none' : look[1]} ${off && look !== RUNS ? 'opacity-40' : ''}`}
    onClick={() => post(`turn ${action}`)}
  >
    <span className="text-2xl font-bold text-current">{title}</span>
    {note && <span className="text-current">{note}</span>}
  </button>
);

const Presses: React.FC = () => {
  const { phase, mode, takes, deny, hint } = useFrame((f) => ({
    phase: f.turn?.phase ?? OFF, mode: f.turn?.mode ?? 0, takes: f.turn?.takes ?? [], deny: !!f.turn?.deny, hint: f.turn?.hint ?? '',
  }));
  const running = isRunning(phase);
  return (
    <div className="space-y-3">
      <div className="flex flex-row space-x-3">
        <Press look={running && mode !== ARRIVAL ? RUNS : BEGIN} title={t('XP.Turn.Departure')} note={running || deny ? '' : about(takes[0])} off={running} action="depart" />
        <Press look={running && mode === ARRIVAL ? RUNS : BEGIN} title={t('XP.Turn.Arrival')} note={running ? '' : about(takes[1])} off={running} action="arrive" />
      </div>
      <Press look={STOP} title={t('XP.Turn.Stop')} off={!running} action="stop" />
      {hint && <p className="text-utility-amber">{hint}</p>}
    </div>
  );
};

/* The plan's numbers or the pilot's own, and why the aircraft cannot take them */
const Numbers: React.FC = () => {
  const turn = useFrame((f: Frame) => ({
    plan: f.turn?.plan === 1, flight: f.turn?.flight ?? '', deny: f.turn?.deny ?? '', cut: !!f.turn?.cut, working: isWorking(f),
    fuel: f.turn?.num?.[0] === null || !f.turn ? t('XP.Turn.None') : mass(f.turn.num[0]), pax: `${f.turn?.num?.[1] ?? 0}`, cargo: mass(f.turn?.num?.[2] ?? 0),
  }));
  const lines: [string, string][] = [[t('XP.Turn.Fuel'), turn.fuel], [t('XP.Turn.Passengers'), turn.pax], [t('XP.Turn.Cargo'), turn.cargo]];
  return (
    <div>
      <h3 className="mb-2 font-medium">{t('XP.Turn.Numbers')}</h3>
      {turn.flight && (
        <SelectGroup className={`mb-2 ${settled(turn.working)}`}>
          <SelectItem className="grow" selected={turn.plan} onSelect={() => post('turn plan 1')}>{t('XP.Turn.Flight')}</SelectItem>
          <SelectItem className="grow" selected={!turn.plan} onSelect={() => post('turn plan 0')}>{t('XP.Turn.Targets')}</SelectItem>
        </SelectGroup>
      )}
      <p>{turn.plan ? turn.flight : t('XP.Turn.TargetsFrom')}</p>
      {!turn.flight && !turn.deny && <p>{t('XP.Turn.LoadPlan')}</p>}
      <div className="mt-2 divide-y divide-theme-accent border-y border-theme-accent">
        {lines.map(([name, value]) => (
          <div key={name} className="flex flex-row justify-between py-1.5 text-xl"><span>{name}</span><span className="font-bold">{value}</span></div>
        ))}
      </div>
      {(turn.deny || turn.cut) && <p className="mt-2 text-utility-amber">{turn.deny || t('XP.Turn.Cut')}</p>}
    </div>
  );
};

/* The speeds of the Fuel and Payload pages, the same settings. Long words go below their title; the Polish ones need smaller letters even there */
const Speed: React.FC<{ title: string; setting: string; values: [string, string, string] }> = ({ title, setting, values }) => {
  const [value, setValue] = usePersistentProperty(setting, values[2]);
  return (
    <div className="flex flex-row flex-wrap items-center justify-between gap-y-2">
      <span className="text-xl">{title}</span>
      <SelectGroup className={t('Settings.Instant').length > 13 ? '[&>*]:text-lg' : ''}>
        {['Settings.Instant', 'Settings.Fast', 'Settings.Real'].map((name, i) => (
          <SelectItem key={name} className="!px-3" selected={value === values[i]} onSelect={() => setValue(values[i])}>{t(name)}</SelectItem>
        ))}
      </SelectGroup>
    </div>
  );
};

const ReadyAt: React.FC = () => {
  const { at, ready, working } = useFrame((f) => ({ at: f.turn?.at === 1, ready: f.turn?.ready ?? '', working: isWorking(f) }));
  if (!ready) return null;
  return (
    <div className={`flex flex-row items-center space-x-4 ${settled(working)}`}>
      <div className="shrink-0"><Toggle value={at} onToggle={(on) => post(`turn at ${on ? 1 : 0}`)} /></div>
      <span>{t('XP.Turn.At').replace('{ready}', ready)}</span>
    </div>
  );
};

/* ---- The right side: what happens ----------------------------------------------------------------------------------------- */
type Row = [title: string, state: number, percent: number, left: number, note: string];
const STATES: [React.FC<{ size: number; className: string }>, string][] = [
  [Circle, 'text-theme-unselected'],
  [ArrowRightCircleFill, 'text-theme-highlight'],
  [CheckCircleFill, 'text-utility-green'],
  [PauseCircleFill, 'text-utility-amber'],
  [DashCircle, 'text-theme-unselected'],
];
const LATER = 0;
const RUNNING = 1;

const Step: React.FC<{ n: number }> = ({ n }) => {
  const [title, state, percent, left, note] = useFrame((f): Row => f.turn?.rows?.[n] ?? ['', LATER, -1, -1, '']);
  const [Icon, colour] = STATES[state] ?? STATES[LATER];
  return (
    <div className="flex h-[3.85rem] flex-row items-center space-x-4">
      <Icon size={28} className={`shrink-0 ${colour}`} />
      <span className={`w-60 shrink-0 text-xl ${state === RUNNING ? 'font-bold' : ''}`}>{title}</span>
      <div className="grow">
        <p className="leading-tight">{note}</p>
        {percent >= 0 && (
          <div className="mt-1.5 h-2 w-full overflow-hidden rounded-full bg-theme-accent">
            <div className={`h-full ${state === RUNNING ? 'bg-theme-highlight' : 'bg-utility-amber'}`} style={{ width: `${percent}%` }} />
          </div>
        )}
      </div>
      <span className="w-20 shrink-0 text-right text-xl">{left >= 0 ? duration(left) : ''}</span>
    </div>
  );
};

const Steps: React.FC = () => {
  const turn = useFrame((f) => ({ phase: f.turn?.phase ?? OFF, mode: f.turn?.mode ?? 0, good: !!f.turn?.good, text: f.turn?.text ?? '', left: f.turn?.left ?? -1, rows: f.turn?.rows?.length ?? 0 }));
  let left = turn.mode === ARRIVAL ? 'XP.Turn.LeftArrival' : 'XP.Turn.LeftDeparture';
  if (turn.phase === WAITS) left = 'XP.Turn.Takes';
  let look = '';
  if (turn.phase === ENDED) look = turn.good ? 'text-utility-green' : 'text-utility-amber';
  return (
    <>
      <div className="mb-2 flex h-20 flex-row items-center justify-between space-x-6 border-b-2 border-theme-accent pb-3">
        <h2 className={`font-bold leading-tight ${look}`}>{turn.text}</h2>
        {turn.left >= 0 && (
          <div className="shrink-0 text-right">
            <p>{t(left)}</p>
            <h2 className="font-bold">{duration(turn.left)}</h2>
          </div>
        )}
      </div>
      {Array.from({ length: turn.rows }, (_, n) => <Step key={n} n={n} />)}
    </>
  );
};

const About: React.FC<{ title: string; text: string }> = ({ title, text }) => (
  <div>
    <h3 className="mb-1 font-bold">{title}</h3>
    <p className="text-xl leading-snug">{text}</p>
  </div>
);

export const TurnaroundPage: React.FC = () => {
  const shown = useFrame((f) => (f.turn?.phase ?? OFF) !== OFF);
  const flies = useFrame((f) => f.ac?.onGround === false);
  return (
    <div className="flex h-content-section-reduced flex-row space-x-4">
      <div className="flex w-[27rem] shrink-0 flex-col justify-between rounded-lg border-2 border-theme-accent p-4">
        <div className="space-y-5">
          <Presses />
          <Numbers />
        </div>
        <div className="space-y-3">
          <ReadyAt />
          <Speed title={t('XP.Turn.Boarding')} setting="CONFIG_BOARDING_RATE" values={['INSTANT', 'FAST', 'REAL']} />
          <Speed title={t('XP.Turn.Refuelling')} setting="REFUEL_RATE_SETTING" values={['2', '1', '0']} />
        </div>
      </div>
      <div className="grow rounded-lg border-2 border-theme-accent p-4">
        {shown ? <Steps /> : (
          <div className="space-y-8 p-2">
            <h2 className={`font-bold ${flies ? 'text-utility-amber' : ''}`}>{t(flies ? 'XP.Turn.InFlight' : 'XP.Turn.OnePress')}</h2>
            <About title={t('XP.Turn.Departure')} text={t('XP.Turn.DepartureDoes')} />
            <About title={t('XP.Turn.Arrival')} text={t('XP.Turn.ArrivalDoes')} />
            <About title={t('XP.Turn.Stop')} text={t('XP.Turn.StopDoes')} />
          </div>
        )}
      </div>
    </div>
  );
};
