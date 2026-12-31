/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > About > Aircraft Check (docs/REPORTING.md): a sentence about every part of the aircraft, and the button that writes
 * Output/A380X-XP12_report.txt. The plugin looks only while this page is open, so the page says so every two seconds
 * (frame.check and post('check ...'): native/avionics/a380x_check.inc). */
import React, { useEffect } from 'react';
import { CheckCircle, ExclamationTriangleFill, Icon, QuestionCircle } from 'react-bootstrap-icons';
import { t } from '@efb/Localization/translation';
import { SettingsPage } from '@efb/Settings/Settings';
import { post } from '@xp/bridge';
import { useFrame } from '../pages/useFrame';

interface Row { name: string; state: number; text: string }

/* in the order of ChkState (a380x_check.h) */
const STATES: { word: string; color: string; Sign: Icon }[] = [
  { word: 'XP.Check.NotKnown', color: 'text-theme-unselected', Sign: QuestionCircle },
  { word: 'XP.Check.Ok', color: 'text-utility-green', Sign: CheckCircle },
  { word: 'XP.Check.Look', color: 'text-utility-amber', Sign: ExclamationTriangleFill },
];
const LOOK = 2;

export const useAircraftVersion = (): string => useFrame<string>((frame) => frame.check?.version ?? '');
/** The aircraft's files are of different versions: the status bar turns red, as FlyByWire's does for damaged files, and leads here. */
export const useAircraftMixed = (): boolean => useFrame<boolean>((frame) => frame.check?.mixed === true);

const summary = (rows: Row[]): string => {
  const look = rows.filter((row) => row.state === LOOK).length;
  const unknown = rows.filter((row) => row.state === 0).length;
  const words = !rows.length ? 'Checking' : look > 1 ? 'SomeLook' : look ? 'OneLooks' : unknown ? 'NothingWrong' : 'AllWell';
  return t(`XP.Check.${words}`).replace('{n}', `${look || unknown}`).replace('{all}', `${rows.length}`);
};

const Report: React.FC = () => {
  const report = useFrame<number>((frame) => frame.check?.report ?? 0);
  const when = useFrame<string>((frame) => frame.check?.when ?? '');
  return (
    <div className="flex flex-row items-center py-4">
      <button
        type="button"
        disabled={report === 2}
        className="flex-none rounded-md border-2 border-theme-highlight bg-theme-highlight px-5 py-2.5 text-theme-body transition duration-100 hover:bg-theme-body hover:text-theme-highlight"
        onClick={() => post('check report', 'check report')}
      >
        {t('XP.Check.Write')}
      </button>
      <div className="ml-6">
        {report === 1 ? (
          <>
            <p className="text-utility-green">{t('XP.Check.Written').replace('{when}', when)}</p>
            <p>{t('XP.Check.Send')}</p>
          </>
        ) : (
          <p className={report < 0 ? 'text-utility-amber' : ''}>{t(report === 2 ? 'XP.Check.Writing' : report < 0 ? 'XP.Check.NotWritten' : 'XP.Check.What')}</p>
        )}
      </div>
    </div>
  );
};

/** A line ends between two words, never inside "X-Plane" or "add-on". */
const Sentence: React.FC<{ text: string }> = ({ text }) => (
  <p className="flex-1 pr-6">
    {text.split(' ').map((word, at) => <React.Fragment key={at}><span className="whitespace-nowrap">{word}</span>{' '}</React.Fragment>)}
  </p>
);

export const AircraftCheckPage: React.FC = () => {
  const rows = useFrame<Row[]>((frame) => frame.check?.rows ?? []);
  const older = useFrame((frame) => Object.keys(frame).length > 0 && !frame.check);   /* the page is new, the plugin is not: it knows no check */
  useEffect(() => {
    const open = (): void => post('check open', 'check open');
    open();
    const again = setInterval(open, 2000);
    return () => clearInterval(again);
  }, []);
  return (
    <SettingsPage name={t('XP.Check.Title')} backRoute="/settings/about">
      <p className={`py-4 text-2xl ${older ? 'text-utility-amber' : ''}`}>{older ? t('XP.Check.Older') : summary(rows)}</p>
      {rows.map(({ name, state, text }) => {
        const { word, color, Sign } = STATES[state] ?? STATES[0];
        return (
          <div key={name} className="flex flex-row items-center py-2">
            <Sign size={24} className={`flex-none ${color}`} />
            <p className="ml-4 w-60 flex-none">{name}</p>
            <Sentence text={text} />
            <p className={`w-32 flex-none pr-2 text-right ${color}`}>{t(word)}</p>
          </div>
        );
      })}
      {!older && <Report />}
    </SettingsPage>
  );
};
