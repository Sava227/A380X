/* SPDX-License-Identifier: GPL-3.0-or-later
 * The page Announcements: the captain's and the purser's recorded announcements, and the interphone to the purser. The
 * plugin plays one recording at a time and has the rules of the call (native/avionics/a380x_efb_announce.h). */
import React from 'react';
import { ExclamationTriangleFill, PlayFill, StopFill, TelephoneFill, VolumeUpFill } from 'react-bootstrap-icons';
import { t } from '@efb/Localization/translation';
import { PromptModal, useModals } from '@efb/UtilComponents/Modals/Modals';
import { Navbar } from '@efb/UtilComponents/Navbar';
import { PageLink, PageRedirect, TabRoutes } from '@efb/Utils/routing';
import { Frame, post } from '@xp/bridge';
import { EmergencyOps } from './EmergencyOps';
import { useFrame } from './useFrame';

/* The recordings by their ids in the plugin: what the captain says, in the order of a flight */
const NORMAL = ['cruise', 'flightinfo', 'landingprep', 'finalappr'];
const ABNORMAL = ['diversion', 'medical'];
const BEFORE_DEPARTURE = ['welcome', 'boarding', 'safety', 'crewprep', 'doors'];
const AFTER_LANDING = ['afterlanding', 'afterlanding2'];
const PURSER = ['p_welcome', 'p_descent', 'p_safety'];
const ALL = [...NORMAL, ...ABNORMAL, ...BEFORE_DEPARTURE, ...AFTER_LANDING, ...PURSER];

const absent = (f: Frame): string[] => f.announce?.absent ?? [];
const minutes = (seconds: number): string => `${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, '0')}`;
const stop = () => post('pastop', 'pa');

/** A tap plays the recording, a tap on the one that plays stops it. */
const Recording: React.FC<{ id: string }> = ({ id }) => {
  const { left, missing } = useFrame((f) => ({
    left: f.announce?.playing === id ? f.announce.remain ?? 0 : null,
    missing: absent(f).includes(id),
  }));
  const plays = left !== null;

  return (
    <div
      className={`flex h-20 flex-row items-center justify-between rounded-md border-2 px-6 transition duration-100 ${plays ? 'border-theme-highlight bg-theme-highlight text-theme-body' : 'border-theme-accent bg-theme-accent text-theme-text hover:border-theme-highlight'} ${missing ? 'pointer-events-none opacity-50' : ''}`}
      onClick={() => (plays ? stop() : post(`pa ${id}`, 'pa'))}
    >
      <div className="text-current">
        <h2 className="font-bold text-current">{t(`XP.Announcements.${id}.Title`)}</h2>
        <p className="text-current">{t(`XP.Announcements.${id}.Text`)}</p>
      </div>
      <div className="flex shrink-0 flex-row items-center space-x-4 pl-4 text-current">
        {missing && <span className="text-current">{t('XP.Announcements.NotInstalled')}</span>}
        {plays && <span className="font-mono text-3xl text-current">{minutes(left)}</span>}
        {!missing && (plays ? <StopFill size={40} /> : <PlayFill size={40} />)}
      </div>
    </div>
  );
};

const Recordings: React.FC<{ title: string; ids: string[] }> = ({ title, ids }) => (
  <div>
    <h2 className="mb-2 font-medium">{t(title)}</h2>
    <div className="space-y-3">
      {ids.map((id) => <Recording key={id} id={id} />)}
    </div>
  </div>
);

/** What is heard now, on all three tabs; its place stays when nothing plays. */
const NowPlaying: React.FC = () => {
  const { playing, remain, said, none } = useFrame((f) => ({
    playing: (f.announce?.playing ?? '') as string,
    remain: (f.announce?.remain ?? 0) as number,
    said: (f.announce?.said ?? '') as string,
    none: ALL.every((id) => absent(f).includes(id)),
  }));
  const title = playing.startsWith('r_') ? `${t('XP.Announcements.Purser')}: “${said}”` : t(`XP.Announcements.${playing}.Title`);

  return (
    <div
      className={`flex h-20 flex-row items-center rounded-md border-2 p-2 ${playing ? 'justify-between border-theme-highlight' : 'justify-center border-theme-accent'}`}
    >
      {playing ? (
        <>
          <div className="flex flex-row items-center space-x-4 pl-4">
            <VolumeUpFill size={36} className="text-theme-highlight" />
            <h2>
              {t('XP.Announcements.NowPlaying')}
              {' '}
              <span className="text-2xl font-bold">{title}</span>
            </h2>
          </div>
          <div className="flex h-full flex-row items-center space-x-6">
            <span className="font-mono text-3xl">{minutes(remain)}</span>
            <div
              className="flex h-full items-center space-x-2 rounded-md border-2 border-theme-highlight bg-theme-highlight px-8 text-theme-body transition duration-100 hover:bg-theme-body hover:text-theme-highlight"
              onClick={stop}
            >
              <StopFill size={32} />
              <span className="text-current">{t('XP.Announcements.Stop')}</span>
            </div>
          </div>
        </>
      ) : (
        <span>{t(none ? 'XP.Announcements.NoneInstalled' : 'XP.Announcements.Select')}</span>
      )}
    </div>
  );
};

const PilotTab: React.FC = () => (
  <div className="space-y-4">
    <Recordings title="XP.Announcements.Normal" ids={NORMAL} />
    <Recordings title="XP.Announcements.Abnormal" ids={ABNORMAL} />
  </div>
);

const GroundTab: React.FC = () => (
  <div className="space-y-4">
    <Recordings title="XP.Announcements.BeforeDeparture" ids={BEFORE_DEPARTURE} />
    <Recordings title="XP.Announcements.Arrival" ids={AFTER_LANDING} />
  </div>
);

const LOOKS = {
  plain: 'border-theme-accent bg-theme-accent text-theme-text hover:border-theme-highlight',
  next: 'border-theme-highlight bg-theme-highlight text-theme-body hover:bg-theme-body hover:text-theme-highlight',
  danger: 'border-utility-red bg-utility-red text-theme-body hover:bg-theme-body hover:text-utility-red',
  dangerHeld: 'border-utility-red bg-theme-accent text-theme-text',
};

interface OrderProps { order: string; look?: keyof typeof LOOKS; disabled: boolean; reason?: string; onClick?: () => void }

/** What the captain says to the purser; `reason` tells why it cannot be said now, in place of what it does. */
const Order: React.FC<OrderProps> = ({ order, look = 'plain', disabled, reason, onClick }) => (
  <div
    className={`flex h-20 flex-col items-center justify-center rounded-md border-2 transition duration-100 ${LOOKS[look]} ${disabled ? 'pointer-events-none opacity-50' : ''}`}
    onClick={onClick ?? (() => post(`purser ${order}`))}
  >
    <span className="text-2xl font-bold text-current">{t(`XP.Purser.${order}.Title`)}</span>
    <span className="text-lg text-current">{reason ?? t(`XP.Purser.${order}.Text`)}</span>
  </div>
);

const PurserTab: React.FC = () => {
  const { line, left, asks, said, emerOps, onGround, armed, mute } = useFrame((f) => {
    const open = f.announce?.line === true;
    return {
      line: open,
      left: (f.announce?.lineLeft ?? 0) as number,
      asks: open && f.announce?.asked === true,
      said: (f.announce?.said ?? '') as string,
      emerOps: f.doors?.emerOps === true,
      onGround: f.ac?.onGround === true,
      armed: (f.doors?.armed ?? 0) as number,
      mute: absent(f).some((id) => id.startsWith('r_')),
    };
  });
  const { showModal } = useModals();

  const evacuate = () => showModal(
    <PromptModal
      title={t('XP.Purser.evacuate.Title')}
      bodyText={t(emerOps ? 'XP.Purser.EvacuateOn' : 'XP.Purser.EvacuateOff')}
      confirmText={t('XP.Purser.evacuate.Title')}
      onConfirm={() => post('purser evacuate')}
    />,
  );

  let hint = 'XP.Purser.CallFirst';
  if (asks) hint = emerOps ? 'XP.Purser.AskedOn' : 'XP.Purser.AskedOff';
  else if (line) hint = mute ? 'XP.Purser.Mute' : 'XP.Purser.Listening';
  let noEvacuation: string | undefined;
  if (!onGround) noEvacuation = t('XP.Doors.GroundOnly');
  else if (!armed) noEvacuation = t('XP.Purser.NoSlideArmed');
  const canEvacuate = line && !noEvacuation;

  return (
    <div className="flex flex-row space-x-8">
      <div className="w-1/2">
        <h2 className="mb-2 font-medium">{t('XP.Purser.Interphone')}</h2>
        <div className="space-y-3">
          <div
            className={`flex h-20 flex-row items-center justify-center space-x-4 rounded-md border-2 transition duration-100 ${LOOKS[line ? 'plain' : 'next']}`}
            onClick={() => post('purser call')}
          >
            <TelephoneFill size={28} />
            <span className="text-2xl font-bold text-current">{t('XP.Purser.Call')}</span>
          </div>
          <div className={`flex h-32 flex-col justify-center rounded-md border-2 px-6 ${asks ? 'border-utility-amber' : 'border-theme-accent'}`}>
            <div className="flex flex-row items-center justify-between">
              <h2 className="font-bold">{line ? `“${said}”` : t('XP.Purser.LineClosed')}</h2>
              {line && <span className="pl-4 font-mono text-2xl">{minutes(left)}</span>}
            </div>
            <p className="mt-2">{t(hint)}</p>
          </div>
          <div className="grid grid-cols-2 gap-3">
            <Order order="yes" look={asks ? 'next' : 'plain'} disabled={!line} />
            <Order order="cancel" look={asks ? 'next' : 'plain'} disabled={!line} />
            <Order order="boarding" disabled={!line} />
            <Order order="prepare" disabled={!line} />
            <Order order="arm" disabled={!line} />
            <Order order="disarm" disabled={!line} />
            <Order order="evacuate" look={canEvacuate ? 'danger' : 'dangerHeld'} disabled={!canEvacuate} reason={noEvacuation} onClick={evacuate} />
            <Order order="thanks" disabled={!line} />
          </div>
        </div>
      </div>
      <div className="w-1/2 space-y-6">
        <Recordings title="XP.Purser.Announcements" ids={PURSER} />
        <div>
          <div className="mb-2 flex flex-row items-center space-x-3">
            <ExclamationTriangleFill size={24} className="text-utility-amber" />
            <h2 className="font-medium">{t('XP.Purser.Emergency')}</h2>
          </div>
          <EmergencyOps />
        </div>
      </div>
    </div>
  );
};

export const Announcements: React.FC = () => {
  const tabs: PageLink[] = [
    { name: 'Pilot', alias: t('XP.Announcements.Pilot'), component: <PilotTab /> },
    { name: 'Purser', alias: t('XP.Announcements.Purser'), component: <PurserTab /> },
    { name: 'Ground', alias: t('XP.Announcements.Ground'), component: <GroundTab /> },
  ];

  return (
    <div className="w-full">
      <div className="relative mb-4">
        <h1 className="font-bold">{t('XP.Announcements.Title')}</h1>
        <Navbar className="absolute right-0 top-0" tabs={tabs} basePath="/announcements" />
      </div>
      <div className="h-content-section-reduced space-y-4 rounded-lg border-2 border-theme-accent p-4">
        <NowPlaying />
        <PageRedirect basePath="/announcements" tabs={tabs} />
        <TabRoutes basePath="/announcements" tabs={tabs} />
      </div>
    </div>
  );
};
