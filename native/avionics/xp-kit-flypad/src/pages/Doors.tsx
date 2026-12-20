/* SPDX-License-Identifier: GPL-3.0-or-later
 * The page Doors & Slides: the 16 cabin doors with their escape slides, the cockpit door and the three cargo doors, as
 * a plan of the aircraft and as buttons. The plugin has the rules (native/avionics/a380x_efb_web.inc): doors move on the
 * ground only, an armed slide keeps its door shut unless EMERGENCY OPS is on, arming needs a closed door. */
import React from 'react';
import { ExclamationTriangleFill } from 'react-bootstrap-icons';
import { t } from '@efb/Localization/translation';
import { A380GroundServiceOutline } from '@efb/Assets/GroundServiceOutline';
import { PromptModal, useModals } from '@efb/UtilComponents/Modals/Modals';
import { Frame, post } from '@xp/bridge';
import { DOORS } from '@xp/vars';
import { EmergencyOps } from './EmergencyOps';
import { useFrame } from './useFrame';

const CLOSED_RATIO = 0.01;   /* A380X_EFB_DOOR_CLOSED_RATIO: the plugin arms the slide of a door up to here */

export type DoorState = 'Closed' | 'Opening' | 'Open' | 'Closing' | 'Unknown';

export const doorState = (f: Frame, door: number): DoorState => {
  const ratio: number | null | undefined = f.doors?.ratio?.[door];
  if (ratio === null || ratio === undefined) return 'Unknown';
  const open = f.doors.want?.[door] ?? (ratio > 0.5 ? 1 : 0);
  if (open) return ratio < 1 - CLOSED_RATIO ? 'Opening' : 'Open';
  return ratio > CLOSED_RATIO ? 'Closing' : 'Closed';
};

interface Door { state: DoorState; armed: boolean; emerOps: boolean; onGround: boolean }
const pickDoor = (door: number) => (f: Frame): Door => ({
  state: doorState(f, door),
  armed: f.doors?.slides?.[door] === 1,
  emerOps: f.doors?.emerOps === true,
  onGround: f.ac?.onGround === true,
});

const MOVING = 'border-amber-600 bg-amber-600 text-white hover:border-theme-highlight';
const LOOKS: Record<DoorState, string> = {
  Closed: 'border-theme-accent bg-theme-accent text-theme-text hover:border-theme-highlight',
  Opening: MOVING,
  Open: 'border-green-700 bg-green-700 text-white hover:border-theme-highlight',
  Closing: MOVING,
  Unknown: 'border-theme-accent bg-theme-accent text-theme-text',
};

/** A tap opens or closes the door. The actions name the wanted state: a second tap, or one on the other tablet, cannot
 *  turn the door round. "fp dooropen" would disarm the slide of an armed door, which this button leaves to the pilot. */
const DoorButton: React.FC<{ door: number }> = ({ door }) => {
  const { state, armed, emerOps, onGround } = useFrame(pickDoor(door));
  const toOpen = state === 'Closed' || state === 'Closing';
  const held = toOpen && armed && !emerOps;
  let note: string | undefined;
  if (state !== 'Unknown' && !onGround) note = 'XP.Doors.GroundOnly';
  else if (held) note = 'XP.Doors.SlideArmed';
  else if (toOpen && armed) note = 'XP.Doors.SlideDeploys';

  return (
    <div
      className={`flex h-full w-full flex-row items-center justify-between rounded-md border-2 px-4 transition duration-100 ${LOOKS[state]} ${toOpen && armed && emerOps ? '!border-utility-red' : ''} ${!onGround || held || state === 'Unknown' ? 'pointer-events-none opacity-50' : ''}`}
      onClick={() => post(`fp ${toOpen ? 'dooropen' : 'doorclose'} ${door}`, `door${door}`)}
    >
      <span className="text-2xl font-bold text-current">{DOORS[door]}</span>
      <div className="flex flex-col items-end text-current">
        <span className="leading-6 text-current">{t(`XP.Doors.${state}`)}</span>
        {note && <span className="text-base leading-5 text-current">{t(note)}</span>}
      </div>
    </div>
  );
};

const SlideButton: React.FC<{ door: number }> = ({ door }) => {
  const { state, armed } = useFrame(pickDoor(door));
  const held = state !== 'Closed';

  return (
    <div
      className={`flex h-full w-full flex-col items-center justify-center rounded-md border-2 transition duration-100 ${armed ? 'border-theme-highlight bg-theme-highlight text-theme-body hover:bg-theme-body hover:text-theme-highlight' : 'border-theme-accent bg-theme-accent text-theme-text hover:border-theme-highlight'} ${held ? 'pointer-events-none opacity-50' : ''}`}
      onClick={() => post(`slide ${DOORS[door]} ${armed ? 0 : 1}`, `slide${door}`)}
    >
      <span className="leading-6 text-current">{t(armed ? 'XP.Doors.Armed' : 'XP.Doors.Disarmed')}</span>
      {held && state !== 'Unknown' && <span className="text-base leading-5 text-current">{t('XP.Doors.DoorOpen')}</span>}
    </div>
  );
};

const Deck: React.FC<{ title: string; doors: number[] }> = ({ title, doors }) => (
  <div>
    <div className="mb-1.5 flex flex-row">
      <h3 className="w-[15.5rem] font-medium">{t(title)}</h3>
      <h3 className="grow text-center font-medium">{t('XP.Doors.Slide')}</h3>
    </div>
    <div className="space-y-1.5">
      {doors.map((door) => (
        <div key={door} className="flex h-[3.6rem] flex-row space-x-1.5">
          <div className="w-[15.5rem] shrink-0"><DoorButton door={door} /></div>
          <div className="grow"><SlideButton door={door} /></div>
        </div>
      ))}
    </div>
  </div>
);

const AllButton: React.FC<{ text: string; disabled: boolean; onClick: () => void }> = ({ text, disabled, onClick }) => (
  <div
    className={`flex h-14 items-center justify-center rounded-md border-2 border-theme-accent bg-theme-accent px-4 text-theme-text transition duration-100 hover:border-theme-highlight ${disabled ? 'pointer-events-none opacity-50' : ''}`}
    onClick={onClick}
  >
    {t(text)}
  </div>
);

/** `left`, `right`: the side of the page. The buttons stay clear of the flyPad's messages at the top in the middle. */
const Summary: React.FC<{ side: 'left' | 'right'; title: string; count: number | null }> = ({ side, title, count, children }) => (
  <div className={`flex items-center justify-between rounded-lg border-2 border-theme-accent px-4 py-3 ${side === 'left' ? 'flex-row-reverse' : 'flex-row'}`}>
    <div className={side === 'left' ? 'text-right' : ''}>
      <p className="text-lg leading-6">{t(title)}</p>
      <h2 className="text-3xl font-bold">{count ?? '-'}</h2>
    </div>
    <div className="flex flex-row space-x-2">{children}</div>
  </div>
);

/* FlyByWire's outline of the A380 (864 x 864) with a mark for each door. Its own door marks are covered: they know four
 * doors, and neither the over-wing door M3 nor the cargo doors are drawn. Distances from the centre line (x) and from
 * the top (y); M3 and the cargo doors lie between their neighbours as on the aircraft (objects/exterior/fuselage). */
const CENTRE = 434;
const SCALE = 1.08;          /* from the nose to the tail in the height of the page */
const PAIRS: [label: string, left: number, x: number, y: number][] = [
  ['M1', 0, 31, 111.7], ['M2', 2, 35.5, 209], ['M3', 4, 35.5, 381], ['M4', 6, 35.5, 514.2], ['M5', 8, 33.5, 608],
  ['U1', 10, 28, 246.7], ['U2', 12, 28, 459.5], ['U3', 14, 28, 559],
];
const CARGO: [door: number, y: number, height: number][] = [[17, 163, 30], [18, 538, 26], [19, 582, 18]];
const SLIDE = 46;            /* an armed slide is drawn beside the fuselage */
const COCKPIT = 16;

const MARKS: Record<DoorState, string> = {
  Closed: 'fill-theme-body stroke-theme-text',
  Opening: 'fill-amber-600 stroke-amber-600',
  Open: 'fill-green-600 stroke-green-600',
  Closing: 'fill-amber-600 stroke-amber-600',
  Unknown: 'fill-theme-body stroke-theme-unselected',
};
const Mark: React.FC<{ door: number; x: number; y: number; width: number; height: number }> = ({ door, x, y, width, height }) => {
  const { state, armed } = useFrame(pickDoor(door));
  return (
    <>
      {armed && <rect className="fill-theme-highlight" x={x > CENTRE ? CENTRE + SLIDE : CENTRE - SLIDE - 13} y={y - 4.5} width={13} height={9} rx={2} />}
      <rect className={MARKS[state]} strokeWidth={2} x={x - width / 2} y={y - height / 2} width={width} height={height} rx={2} />
    </>
  );
};

const Plan: React.FC = () => (
  <div className="relative h-full overflow-hidden">
    <div className="absolute left-1/2 top-0" style={{ width: 864, height: 864, marginLeft: -CENTRE * SCALE, transform: `scale(${SCALE})`, transformOrigin: '0 12px' }}>
      <A380GroundServiceOutline
        className="text-theme-text opacity-80"
        main1LeftStatus={false}
        main2LeftStatus={false}
        main4RightStatus={false}
        upper1LeftStatus={false}
      />
      <svg className="absolute inset-0" viewBox="0 0 864 864" width="864" height="864">
        <Mark door={COCKPIT} x={CENTRE} y={88} width={20} height={10} />
        {PAIRS.map(([label, left, x, y]) => (
          <React.Fragment key={label}>
            <Mark door={left} x={CENTRE - x} y={y} width={15} height={21} />
            <text className="fill-theme-text font-body font-semibold" fontSize={17} textAnchor="middle" x={CENTRE} y={y + 5}>{label}</text>
            <Mark door={left + 1} x={CENTRE + x} y={y} width={15} height={21} />
          </React.Fragment>
        ))}
        {CARGO.map(([door, y, height]) => (
          <React.Fragment key={door}>
            <Mark door={door} x={CENTRE + 47} y={y} width={11} height={height} />
            <text className="fill-theme-text font-body" fontSize={16} x={CENTRE + 58} y={y + 6}>{DOORS[door]}</text>
          </React.Fragment>
        ))}
      </svg>
    </div>
  </div>
);

export const Doors: React.FC = () => {
  const { known, onGround, open, opening, armed, canArm, emerOps } = useFrame((f) => {
    const states = DOORS.map((_, door) => doorState(f, door));
    const slides: number[] = f.doors?.slides ?? [];
    return {
      known: states.some((s) => s !== 'Unknown'),
      onGround: f.ac?.onGround === true,
      open: states.filter((s) => s !== 'Closed' && s !== 'Unknown').length,
      opening: states.filter((s) => s === 'Opening' || s === 'Open').length,
      armed: slides.filter((s) => s === 1).length,
      canArm: slides.some((s, door) => s !== 1 && states[door] === 'Closed'),
      emerOps: f.doors?.emerOps === true,
    };
  });
  const { showModal } = useModals();

  const openAll = () => {
    const go = () => post('doors open', 'doors');
    if (!emerOps || !armed) go();
    else showModal(<PromptModal title={t('XP.Doors.OpenAll')} bodyText={t('XP.Doors.OpenAllConfirm')} onConfirm={go} />);
  };

  return (
    <div className="w-full">
      <div className="mb-4 flex flex-row items-center justify-between">
        <h1 className="font-bold">{t('XP.Doors.Title')}</h1>
        {known && !onGround && (
          <div className="flex flex-row items-center space-x-3">
            <ExclamationTriangleFill size={24} className="text-utility-amber" />
            <p>{t('XP.Doors.InFlight')}</p>
          </div>
        )}
      </div>
      <div className="flex h-content-section-reduced flex-row">
        <div className="flex w-[26.5rem] shrink-0 flex-col justify-between">
          <Summary side="left" title="XP.Doors.DoorsOpen" count={known ? open : null}>
            <AllButton text="XP.Doors.OpenAll" disabled={!known || !onGround || opening === DOORS.length} onClick={openAll} />
            <AllButton text="XP.Doors.CloseAll" disabled={!known || !onGround || opening === 0} onClick={() => post('doors close', 'doors')} />
          </Summary>
          <Deck title="XP.Doors.MainLeft" doors={[0, 2, 4, 6, 8]} />
          <Deck title="XP.Doors.UpperLeft" doors={[10, 12, 14]} />
          <EmergencyOps className="h-[9.7rem]" />
        </div>
        <div className="mx-2 grow"><Plan /></div>
        <div className="flex w-[26.5rem] shrink-0 flex-col justify-between">
          <Summary side="right" title="XP.Doors.SlidesArmed" count={known ? armed : null}>
            <AllButton text="XP.Doors.ArmAll" disabled={!known || !canArm} onClick={() => post('slides arm', 'slides')} />
            <AllButton text="XP.Doors.DisarmAll" disabled={!known || armed === 0} onClick={() => post('slides disarm', 'slides')} />
          </Summary>
          <Deck title="XP.Doors.MainRight" doors={[1, 3, 5, 7, 9]} />
          <Deck title="XP.Doors.UpperRight" doors={[11, 13, 15]} />
          <div className="h-[9.7rem]">
            <h3 className="mb-1.5 font-medium">{t('XP.Doors.CargoCockpit')}</h3>
            <div className="grid grid-cols-2 gap-1.5">
              {[17, 18, 19, COCKPIT].map((door) => (
                <div key={door} className="h-[3.6rem]"><DoorButton door={door} /></div>
              ))}
            </div>
          </div>
        </div>
      </div>
    </div>
  );
};
