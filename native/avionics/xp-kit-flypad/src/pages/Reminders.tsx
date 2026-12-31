/* SPDX-License-Identifier: GPL-3.0-or-later
 * Three sections for "Important Information" on FlyByWire's Dashboard (patches/ourpages.mjs, patches/report.mjs): the alignment of
 * the three IRs with Quick Align, the doors that are still open when the beacon is on, and the landing after a flight. */
import React from 'react';
import { t } from '@efb/Localization/translation';
import { RemindersSection } from '@efb/Dashboard/Widgets/Reminders/RemindersSection';
import { Frame, post } from '@xp/bridge';
import { COCKPIT_DOOR, DOORS } from '@xp/vars';
import { doorState } from './Doors';
import { landingLine } from './FlightReport';
import { useFrame } from './useFrame';

const PLAIN = 'border-theme-accent bg-theme-accent text-theme-text';
const GREEN = 'border-green-700 bg-green-700 text-white';
const AMBER = 'border-amber-600 bg-amber-600 text-white';
const RED = 'border-red-600 bg-red-600 text-white';

interface Ir { state: string; look: string; minutes?: number }

/* frame.adirs.ir[n] = [selector 0 OFF / 1 NAV / 2 ATT, aligning, seconds left, aircraft moved, NAV valid, fault] */
const ir = (f: Frame, unit: number): Ir => {
  const [mode, aligning, left, , valid, fault] = f.adirs?.ir?.[unit] ?? [];
  if (fault) return { state: 'Fault', look: RED };
  if (mode === 2) return { state: 'Attitude', look: AMBER };
  if (mode !== 1) return { state: 'Off', look: PLAIN };
  if (valid) return { state: 'Aligned', look: GREEN };
  if (aligning) return { state: 'Aligning', look: AMBER, minutes: Math.max(1, Math.ceil((left ?? 0) / 60)) };
  return { state: 'NotAligned', look: AMBER };
};

const ALIGNED = 6;   /* A380X_ADIRS_QUICK_ALIGNED; 0 = Quick Align is possible, 1 to 5 why it is not (a380x_adirs.h) */

export const AdirsReminder: React.FC = () => {
  const { units, status, moved } = useFrame((f) => ({
    units: [0, 1, 2].map((unit) => ir(f, unit)),
    status: (f.adirs?.status ?? null) as number | null,
    moved: [0, 1, 2].some((unit) => f.adirs?.ir?.[unit]?.[3] === 1),
  }));
  const ready = status === 0;
  const note = units.every((u) => u.state === 'Aligned') ? ALIGNED : status;

  return (
    <RemindersSection title={t('XP.Adirs.Title')} noLink>
      {status === null ? (
        <h1 className="m-auto my-4 text-center font-bold opacity-60">{t('XP.Adirs.NoData')}</h1>
      ) : (
        <>
          <div className="grid grid-cols-3 gap-3">
            {units.map(({ state, look, minutes }, unit) => (
              // eslint-disable-next-line react/no-array-index-key
              <div key={unit} className={`flex flex-col items-center rounded-md border-2 py-1.5 ${look}`}>
                <span className="text-current">{`IR ${unit + 1}`}</span>
                <span className="font-bold text-current">
                  {t(`XP.Adirs.${state}`)}
                  {minutes && ` ${minutes} ${t('XP.Adirs.Minutes')}`}
                </span>
              </div>
            ))}
          </div>
          <div className="mt-3 flex flex-row items-center justify-between space-x-4">
            <p>{t(ready && moved ? 'XP.Adirs.Moved' : `XP.Adirs.Status${note}`)}</p>
            <div
              className={`flex h-14 shrink-0 items-center justify-center rounded-md border-2 border-theme-highlight bg-theme-highlight px-6 text-theme-body transition duration-100 hover:bg-theme-body hover:text-theme-highlight ${ready ? '' : 'pointer-events-none opacity-50'}`}
              onClick={() => post('adirsalign', 'adirsalign')}
            >
              {t('XP.Adirs.QuickAlign')}
            </div>
          </div>
        </>
      )}
    </RemindersSection>
  );
};

export const DoorsReminder: React.FC = () => {
  const open = useFrame((f) => (f.ac?.beacon
    ? DOORS.filter((_, door) => door !== COCKPIT_DOOR && !['Closed', 'Unknown'].includes(doorState(f, door))) : []));
  if (!open.length) return null;

  return (
    <RemindersSection title={t('XP.Doors.Title')} pageLinkPath="/doors">
      <div className={`rounded-md border-2 px-4 py-2 ${AMBER}`}>
        <p className="text-current">
          {`${t('XP.Doors.BeaconOn')}: `}
          <span className="font-bold text-current">{open.join(', ')}</span>
        </p>
      </div>
    </RemindersSection>
  );
};

export const LandingReminder: React.FC = () => {
  const landing = useFrame((f) => ((f.report?.state ?? 0) > 2 ? f.report.f as any[] : null));
  if (!landing) return null;
  const { rating, look, line } = landingLine(landing);

  return (
    <RemindersSection title={t('XP.Report.LastLandingTitle')} pageLinkPath="/report/this-flight">
      <div className="flex flex-row items-center justify-between rounded-md bg-theme-accent px-4 py-2">
        <p className={`font-bold ${look}`}>{rating}</p>
        <p>{line}</p>
      </div>
    </RemindersSection>
  );
};
