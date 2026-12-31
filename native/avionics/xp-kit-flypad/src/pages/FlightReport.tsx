/* SPDX-License-Identifier: GPL-3.0-or-later
 * The page Flight Report: this flight from stand to stand with its landing, and the logbook of the last 200 flights. The plugin
 * measures, rates and keeps them (native/avionics/a380x_flight_report.h, frame.report); the page waits until it is opened. */
import React, { useEffect, useRef } from 'react';
import { Link, useHistory, useLocation } from 'react-router-dom';
import { IconPlane } from '@tabler/icons';
import { ArrowLeft, ArrowLeftRight, ArrowUpRight, Box, ChevronLeft, ChevronRight, InfoCircleFill, Repeat, Rulers, Speedometer2, TrashFill, Wind } from 'react-bootstrap-icons';
import { Units } from '@flybywiresim/fbw-sdk-react';
import { t } from '@efb/Localization/translation';
import { PromptModal, useModals } from '@efb/UtilComponents/Modals/Modals';
import { Navbar } from '@efb/UtilComponents/Navbar';
import { PageLink, PageRedirect, TabRoutes } from '@efb/Utils/routing';
import { post } from '@xp/bridge';
import { RunwayFromAbove, RunwayFromBehind } from './TouchdownPicture';
import { useFrame } from './useFrame';

/* A flight is a row of the frame in the order of frpa_flight_json (a380x_flight_report.inc). A number that is not known is null. */
const TEXTS = ['date', 'flight', 'from', 'toRwy', 'to', 'ldRwy'] as const;
const NUMBERS = ['cut', 'rating', 'out', 'off', 'on', 'in', 'block', 'air', 'fuelOut', 'fuelIn', 'toRoll', 'toIas', 'toGw', 'landings', 'bounces',
  'fpm', 'g', 'pitch', 'bank', 'side', 'past', 'ias', 'vapp', 'head', 'cross', 'roll', 'gw', 'lda', 'width', 'disp'] as const;
type Flight = { id: number } & Record<typeof TEXTS[number], string> & Record<typeof NUMBERS[number], number | null>;
const flightOf = (row: any[]): Flight => Object.fromEntries(['id', ...TEXTS, ...NUMBERS].map((name, i) => [name, row[i]])) as Flight;

const FLYING = 2;                                            /* frame.report.state: 0 no flight, 1 off the stand, 2 flying, 3 landed, 4 complete */
const COMPLETE = 4;

const GREEN = 'text-utility-green [.theme-light_&]:text-lime-800';           /* FlyByWire's are too pale on the grey of the light theme */
const AMBER = 'text-utility-amber [.theme-light_&]:text-amber-700';
const RATINGS = [{ name: 'Unknown', look: '' }, { name: 'Smooth', look: GREEN }, { name: 'Normal', look: '' },
  { name: 'Firm', look: AMBER }, { name: 'Hard', look: 'text-utility-red' }];

const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
const dateText = (date: string): string => `${date.slice(8)} ${t(`StatusBar.${MONTHS[Number(date.slice(5, 7)) - 1]}`)} ${date.slice(0, 4)}`;
const number = (value: number | null, unit = '', digits = 0): string => (
  value === null ? '---' : `${value.toLocaleString('en-US', { minimumFractionDigits: digits, maximumFractionDigits: digits })}${unit && ` ${unit}`}`);
const weight = (kg: number | null): string => number(kg === null ? null : Units.kilogramToUser(kg), Units.userWeightSuffixEis2);
const length = (metres: number | null, digits = 0): string => number(metres === null ? null : Units.metreToUser(metres), Units.userLengthSuffixEis2, digits);
const duration = (minutes: number | null): string => (minutes === null ? '---' : `${Math.floor(minutes / 60)}:${String(minutes % 60).padStart(2, '0')}`);
const clock = (seconds: number | null): string => (seconds === null ? '--:--' : `${String(Math.floor(seconds / 3600)).padStart(2, '0')}:${String(Math.floor(seconds / 60) % 60).padStart(2, '0')}Z`);

/** The landing in one line, for the Dashboard. */
export const landingLine = (row: any[]): { rating: string; look: string; line: string } => {
  const f = flightOf(row);
  const { name, look } = RATINGS[f.rating ?? 0];
  return { rating: t(`XP.Report.${name}`), look, line: [`${f.to} ${f.ldRwy}`.trim(), number(f.fpm, 'ft/min'), number(f.g, 'g', 2)].filter(Boolean).join(', ') };
};

/* ---- A flight ---- */
const Entries: React.FC<{ entries: [string, string][] }> = ({ entries }) => (
  <div className="flex flex-row justify-around">
    {entries.map(([title, info], i) => (
      <React.Fragment key={title}>
        {i > 0 && <div className="mx-4 my-auto h-8 w-1 shrink-0 bg-theme-accent" />}
        <div className="flex w-full flex-col items-center">
          <h3 className="text-center font-light">{t(`XP.Report.${title}`)}</h3>
          <h2 className="font-bold">{info}</h2>
        </div>
      </React.Fragment>
    ))}
  </div>
);
const Line: React.FC = () => <div className="my-5 h-0.5 w-full shrink-0 bg-theme-accent" />;

const TIMES = [{ name: 'OUT', at: 0 }, { name: 'OFF', at: 15 }, { name: 'ON', at: 85 }, { name: 'IN', at: 100 }] as const;
const PLANE_AT = [0, 7.5, 50, 92.5, 100];                    /* by state; flying: where it is, when the destination is known */

/** From stand to stand: the airports, the four times, and how far the flight is. `way`: percent from the take-off to the destination. */
const Way: React.FC<{ f: Flight; state: number; way: number }> = ({ f, state, way }) => {
  const times = [f.out, f.off, f.on, f.in];
  let at = PLANE_AT[state];
  if (state === FLYING && way >= 0) at = TIMES[1].at + (way / 100) * (TIMES[2].at - TIMES[1].at);
  if (state === COMPLETE && f.in === null) at = TIMES[2].at;                                 /* it ended after the landing, before it was parked */
  return (
    <div>
      <div className="flex flex-row justify-between">
        <div className="w-1/3">
          <h1 className="text-4xl font-bold">{f.from || '----'}</h1>
          <p className="h-7">{f.toRwy && `${t('XP.Report.Runway')} ${f.toRwy}`}</p>
        </div>
        <div className="text-center">
          <h1 className="font-bold">{f.flight || t('XP.Report.NoNumber')}</h1>
          <p>{dateText(f.date)}</p>
        </div>
        <div className="w-1/3 text-right">
          <h1 className="text-4xl font-bold">{f.to || '----'}</h1>
          <p className="h-7">{f.ldRwy && `${t('XP.Report.Runway')} ${f.ldRwy}`}</p>
        </div>
      </div>
      <div className="relative mx-10 mt-3 h-20">
        <div className="absolute inset-x-0 top-10 -mt-0.5 border-b-4 border-dashed border-theme-text" />
        <div className="absolute left-0 top-10 -mt-0.5 h-1 bg-theme-highlight" style={{ width: `${at}%` }} />
        {TIMES.map((time, i) => (
          <div key={time.name} className="absolute top-0 flex h-20 w-24 -translate-x-1/2 flex-col items-center justify-between" style={{ left: `${time.at}%` }}>
            <p className="leading-none">{time.name}</p>
            <div className={`h-4 w-4 rounded-full border-2 ${times[i] === null ? 'border-theme-text bg-theme-body' : 'border-theme-highlight bg-theme-highlight'}`} />
            <p className={`leading-none ${times[i] === null ? '' : 'font-bold'}`}>{clock(times[i])}</p>
          </div>
        ))}
        {state < COMPLETE && (
          <IconPlane
            className="absolute top-10 -translate-x-1/2 -translate-y-1/2 fill-current text-theme-highlight"
            style={{ left: `${at}%` }}
            size={50}
            strokeLinejoin="miter"
          />
        )}
      </div>
    </div>
  );
};

const Reading: React.FC<{ title: string; info: string; note?: string }> = ({ title, info, note, children }) => (
  <div>
    <div className="flex flex-row items-center space-x-4 text-theme-highlight">
      {children}
      <p className="whitespace-nowrap">{t(`XP.Report.${title}`)}</p>
    </div>
    <p className="whitespace-nowrap">
      <span className="font-bold">{info}</span>
      {note && ` ${note}`}
    </p>
  </div>
);
const abs = (value: number | null): number | null => (value === null ? null : Math.abs(value));
/* from where, or to which side: nothing when it is not known or 0 */
const sideText = (value: number | null, left: string, right: string): string => (value ? t(`XP.Report.${value < 0 ? left : right}`) : '');
const againstVapp = (f: Flight): string => {
  if (f.ias === null || f.vapp === null) return '';
  const more = f.ias - f.vapp;
  return `(VAPP${more ? ` ${more > 0 ? '+' : '-'}${Math.abs(more)}` : ''})`;
};

const Landing: React.FC<{ f: Flight }> = ({ f }) => {
  const rating = RATINGS[f.rating ?? 0];
  return (
    <div className="flex grow flex-col justify-between">
      <div className="flex flex-row justify-between">
        <div className="w-full pr-6">
          <div className="flex flex-row items-end space-x-14">
            <div>
              <h3 className="font-light">{(f.landings ?? 0) > 1 ? t('XP.Report.LastLanding').replace('{n}', String(f.landings)) : t('XP.Report.Landing')}</h3>
              <h1 className={`text-4xl font-bold ${rating.look}`}>{t(`XP.Report.${rating.name}`)}</h1>
            </div>
            <div>
              <h3 className="font-light">{t('XP.Report.VerticalSpeed')}</h3>
              <h1 className="text-4xl font-bold">{number(f.fpm, 'ft/min')}</h1>
            </div>
            <div>
              <h3 className="font-light">{t('XP.Report.HighestLoad')}</h3>
              <h1 className="text-4xl font-bold">{number(f.g, 'g', 2)}</h1>
            </div>
          </div>
          <p className="h-10 text-utility-red">{rating.name === 'Hard' && t('XP.Report.Inspect')}</p>
          <div className="grid grid-cols-4 gap-y-6">
            <Reading title="TouchdownSpeed" info={number(f.ias, 'kt')} note={againstVapp(f)}><Speedometer2 size={23} /></Reading>
            <Reading title={(f.head ?? 0) < 0 ? 'Tailwind' : 'Headwind'} info={number(abs(f.head), 'kt')}><Wind size={23} /></Reading>
            <Reading title="Crosswind" info={number(abs(f.cross), 'kt')} note={sideText(f.cross, 'FromLeft', 'FromRight')}><Wind size={23} /></Reading>
            <Reading title="RollOut" info={length(f.roll)}><Rulers size={23} /></Reading>
            <Reading title="Pitch" info={f.pitch === null ? '---' : `${f.pitch.toFixed(1)}°`}><ArrowUpRight size={23} /></Reading>
            <Reading title="Bank" info={f.bank === null ? '---' : `${Math.abs(f.bank).toFixed(1)}°`} note={sideText(f.bank, 'Left', 'Right')}><ArrowLeftRight size={23} /></Reading>
            <Reading title="Bounces" info={number(f.bounces)}><Repeat size={23} /></Reading>
            <Reading title="LandingWeight" info={weight(f.gw)}><Box size={23} /></Reading>
          </div>
        </div>
        {f.side !== null && (
          <div className="flex shrink-0 flex-col items-center justify-end">
            <RunwayFromBehind width={f.width ?? 45} side={f.side} bank={f.bank ?? 0} />
            <p>
              <span className="font-bold text-theme-highlight">{length(Math.abs(f.side), 1)}</span>
              {` ${t(f.side < 0 ? 'XP.Report.LeftOfCentreLine' : 'XP.Report.RightOfCentreLine')}`}
            </p>
          </div>
        )}
      </div>
      {f.side !== null && f.past !== null && f.lda !== null
        ? <RunwayFromAbove runway={f.ldRwy} airport={f.to} lda={f.lda} width={f.width ?? 45} before={f.disp ?? 0} past={f.past} side={f.side} />
        : <h2 className="my-auto text-center font-bold opacity-60">{t('XP.Report.NoRunway')}</h2>}
    </div>
  );
};

const Report: React.FC<{ f: Flight; state: number; way?: number }> = ({ f, state, way = -1 }) => (
  <div className="flex h-full flex-col">
    <Way f={f} state={state} way={way} />
    {!!f.cut && (
      <div className="mt-4 flex flex-row items-center justify-center space-x-3">
        <InfoCircleFill size={20} />
        <p>{t('XP.Report.Interrupted')}</p>
      </div>
    )}
    <Line />
    <Entries
      entries={[
        ['BlockTime', duration(f.block)],
        ['FlightTime', duration(state < FLYING ? null : f.air)],
        ['FuelUsed', weight(f.fuelOut !== null && f.fuelIn !== null && f.fuelOut >= f.fuelIn ? f.fuelOut - f.fuelIn : null)],
        ['TakeoffWeight', weight(f.toGw)],
        ['TakeoffRoll', length(f.toRoll)],
        ['LiftOffSpeed', number(f.toIas, 'kt')],
      ]}
    />
    <Line />
    {f.fpm === null ? <h2 className="my-auto text-center font-bold opacity-60">{t('XP.Report.NotLanded')}</h2> : <Landing f={f} />}
  </div>
);

const ThisFlight: React.FC = () => {
  const { state, row, way, count } = useFrame((f) => ({
    state: (f.report?.state ?? 0) as number, row: (f.report?.f ?? null) as any[] | null, way: f.report?.way as number | undefined, count: (f.report?.count ?? 0) as number,
  }));
  if (state && row) return <Report f={flightOf(row)} state={state} way={way} />;
  return (
    <div className="flex h-full flex-col items-center justify-center space-y-8">
      <h1 className="text-center" style={{ maxWidth: '22em' }}>{t('XP.Report.NoFlight')}</h1>
      {count > 0 && (
        <Link
          to="/report/logbook"
          className="flex items-center justify-center rounded-md border-2 border-theme-highlight bg-theme-highlight px-12 py-2 text-theme-body transition duration-100 hover:bg-theme-body hover:text-theme-highlight"
        >
          {t('XP.Report.OpenLogbook')}
        </Link>
      )}
    </div>
  );
};

/* ---- The logbook ---- */
interface Log { count: number; page: number; pages: number; fault: number; minutes: number; landings: number; mean: number | null; last: any[] | null; rows: any[][] }
const LOGBOOK = '/report/logbook';                           /* + "/12": the flight with this id is opened */
const COLUMNS = { gridTemplateColumns: '10rem 8.5rem 11rem 11rem 8rem 10rem 6rem 1fr 1.5rem' };
let shown = 1;                                               /* this page comes back when something else was open in between */
const show = (page: number) => {
  shown = page;
  post(`report page ${page}`, 'report page');
};

/* Asks first. `done`: it is deleted. */
const useDelete = (): ((f: Flight, title: string, done?: () => void) => void) => {
  const { showModal } = useModals();
  return (f, title, done) => showModal(
    <PromptModal
      title={title}
      bodyText={t('XP.Report.DeleteQuestion').replace('{flight}', [f.flight, `${f.from || '----'} - ${f.to || '----'}`, dateText(f.date)].filter(Boolean).join(', '))}
      confirmText={t('XP.Report.Delete')}
      onConfirm={() => {
        post(`report delete ${f.id}`, 'report delete');
        done?.();
      }}
    />,
  );
};

const PageButton: React.FC<{ to: number; pages: number }> = ({ to, pages, children }) => (
  <div
    className={`flex h-12 w-16 items-center justify-center rounded-md border-2 border-theme-accent bg-theme-accent transition duration-100 hover:border-theme-highlight hover:bg-theme-body hover:text-theme-highlight ${to < 1 || to > pages ? 'pointer-events-none opacity-50' : ''}`}
    onClick={() => show(to)}
  >
    {children}
  </div>
);

const Airport: React.FC<{ icao: string; runway: string }> = ({ icao, runway }) => (
  <p className="truncate pr-2">
    <span className="font-bold">{icao || '----'}</span>
    {` ${runway}`}
  </p>
);

const Row: React.FC<{ f: Flight }> = ({ f }) => {
  const rating = RATINGS[f.rating ?? 0];
  return (
    <Link
      to={`${LOGBOOK}/${f.id}`}
      className="grid items-center rounded-md border-2 border-theme-accent bg-theme-accent px-4 transition duration-100 hover:border-theme-highlight"
      style={{ ...COLUMNS, height: '2.9rem' }}
    >
      <p>{dateText(f.date)}</p>
      <p className="truncate pr-2">{f.flight || '---'}</p>
      <Airport icao={f.from} runway={f.toRwy} />
      <Airport icao={f.to} runway={f.ldRwy} />
      <p>{duration(f.block)}</p>
      <p>{number(f.fpm, 'ft/min')}</p>
      <p>{number(f.g, 'g', 2)}</p>
      <p className={rating.look}>{t(`XP.Report.${rating.name}`)}</p>
      <ChevronRight size={22} />
    </Link>
  );
};

const Logbook: React.FC = () => {
  const log = useFrame((f) => (f.report?.log ? { ...f.report.log, count: f.report.count } : null) as Log | null);
  const ask = useDelete();
  if (!log) return null;
  shown = log.page;                                          /* the last page can have been deleted */
  if (!log.last) return <h1 className="mx-auto flex h-full items-center text-center" style={{ maxWidth: '22em' }}>{t('XP.Report.NoFlights')}</h1>;
  const last = flightOf(log.last);
  return (
    <div className="flex h-full flex-col justify-between">
      <Entries
        entries={[['Flights', number(log.count)], ['BlockTime', duration(log.minutes)], ['Landings', number(log.landings)], ['MeanLanding', number(log.mean, 'ft/min')]]}
      />
      <div className="grow pt-5">
        <div className="mb-1 grid border-x-2 border-transparent px-4" style={COLUMNS}>
          {['Date', 'Flight', 'From', 'To', 'BlockTime', 'VerticalSpeed', 'Load', 'Landing'].map((name) => <p key={name} className="font-light">{t(`XP.Report.${name}`)}</p>)}
        </div>
        <div className="space-y-1.5 tabular-nums">
          {log.rows.map((row) => <Row key={row[0]} f={flightOf(row)} />)}
        </div>
      </div>
      <div className="flex flex-row items-center justify-between">
        <div
          className="flex h-12 shrink-0 items-center space-x-3 rounded-md border-2 border-theme-accent bg-theme-accent px-6 transition duration-100 hover:border-theme-highlight hover:bg-theme-body hover:text-theme-highlight"
          onClick={() => ask(last, t('XP.Report.DeleteLast'))}
        >
          <TrashFill size={22} />
          <p className="text-current">{t('XP.Report.DeleteLast')}</p>
        </div>
        {log.fault > 0 && <p className={`px-6 text-center ${AMBER}`}>{t(`XP.Report.Fault${log.fault}`)}</p>}
        <div className="flex shrink-0 flex-row items-center space-x-4">
          <PageButton to={log.page - 1} pages={log.pages}><ChevronLeft size={26} /></PageButton>
          <p>{t('XP.Report.PageOf').replace('{page}', String(log.page)).replace('{pages}', String(log.pages))}</p>
          <PageButton to={log.page + 1} pages={log.pages}><ChevronRight size={26} /></PageButton>
        </div>
      </div>
    </div>
  );
};

/* A flight of the logbook that was tapped: the page is about it until the arrow or a tab is. */
const useOpened = (): Flight | null => {
  const { pathname } = useLocation();
  const history = useHistory();
  const rows = useFrame((f) => (f.report?.log?.rows ?? null) as any[][] | null);
  const opened = useRef<Flight | null>(null);
  const id = Number(pathname.slice(LOGBOOK.length + 1));
  const row = rows?.find((r) => r[0] === id);
  const missing = !!id && !!rows && !row && opened.current?.id !== id;
  if (row) opened.current = flightOf(row);

  useEffect(() => {
    if (missing) history.replace(LOGBOOK);
  }, [missing]);
  return id && opened.current?.id === id ? opened.current : null;
};

export const FlightReport: React.FC = () => {
  const tabs: PageLink[] = [
    { name: 'This Flight', alias: t('XP.Report.ThisFlight'), component: <ThisFlight /> },
    { name: 'Logbook', alias: t('XP.Report.Logbook'), component: <Logbook /> },
  ];
  const history = useHistory();
  const inLogbook = useLocation().pathname.startsWith(LOGBOOK);
  const opened = useOpened();
  const ask = useDelete();

  useEffect(() => {                                          /* the plugin sends the flights only while they are looked at */
    if (!inLogbook) return undefined;
    show(shown);
    return () => post('report page 0', 'report page');
  }, [inLogbook]);

  return (
    <div className="w-full">
      <div className="relative mb-4">
        {opened ? (
          <Link to={LOGBOOK} className="flex w-max flex-row items-center space-x-3 transition duration-100 hover:text-theme-highlight">
            <ArrowLeft size={30} />
            <h1 className="font-bold text-current">{`${t('XP.Report.Title')} - ${t('XP.Report.Logbook')}`}</h1>
          </Link>
        ) : <h1 className="font-bold">{t('XP.Report.Title')}</h1>}
        <div className="absolute right-0 top-0 flex flex-row space-x-4">
          {opened && (
            <div
              className="flex items-center space-x-3 rounded-md border border-theme-accent px-6 transition duration-100 hover:border-theme-highlight hover:text-theme-highlight"
              onClick={() => ask(opened, t('XP.Report.DeleteFlight'), () => history.replace(LOGBOOK))}
            >
              <TrashFill size={20} />
              <p className="text-current">{t('XP.Report.DeleteFlight')}</p>
            </div>
          )}
          <Navbar className="" tabs={tabs} basePath="/report" />
        </div>
      </div>
      {/* without ligatures: the font of the headings makes one short line of "---" */}
      <div className="h-content-section-reduced w-full rounded-lg border-2 border-theme-accent p-5" style={{ fontVariantLigatures: 'none' }}>
        {opened ? <Report f={opened} state={COMPLETE} /> : <TabRoutes basePath="/report" tabs={tabs} />}
        <PageRedirect basePath="/report" tabs={tabs} />
      </div>
    </div>
  );
};
