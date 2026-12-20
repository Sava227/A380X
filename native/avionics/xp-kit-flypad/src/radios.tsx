/* SPDX-License-Identifier: GPL-3.0-or-later
 * What this aircraft adds to FlyByWire's Air Traffic Control page (patches/atc.mjs): swap and 121.500 for COM 1, the
 * COM 2 radio and the transponder. The values are X-Plane's (frame.radios); the plugin checks every entry and says why
 * it refuses one (src/notes.ts). */
import React, { useEffect, useMemo, useState } from 'react';
import { ArrowDownUp, ArrowLeftRight } from 'react-bootstrap-icons';
import { t } from '@efb/Localization/translation';
import { SelectGroup, SelectItem } from '@efb/UtilComponents/Form/Select';
import { SimpleInput } from '@efb/UtilComponents/Form/SimpleInput/SimpleInput';
import { TooltipWrapper } from '@efb/UtilComponents/TooltipWrapper';
import { getFrame, onFrame, post } from './bridge';

interface RadioState { com2: (number | null)[]; squawk: number | null; mode: number | null; ident?: boolean }
const NONE: RadioState = { com2: [null, null], squawk: null, mode: null };
const radioText = (): string => JSON.stringify(getFrame()?.radios ?? NONE);
/** The radios as of the newest frame; the page is drawn again only when one of them changed. */
const useRadios = (): RadioState => {
  const [text, setText] = useState(radioText);
  useEffect(() => onFrame(() => setText(radioText())), []);
  return useMemo(() => JSON.parse(text), [text]);
};

const megahertz = (kilohertz: number | null): string => (kilohertz ? (kilohertz / 1000).toFixed(3) : '');
/* 1199 and 119.9 are 119.900; 119.92 is 119.925, as controllers say it */
const typedFrequency = (text: string): string => {
  const [, whole, fraction] = /^(\d{3})\.?(\d{0,3})$/.exec(text) ?? [];
  if (!whole) return text;
  return `${whole}.${/^\d[27]$/.test(fraction) ? `${fraction}5` : fraction.padEnd(3, '0')}`;
};

const BOX = 'mt-1 h-14 rounded-lg font-rmp';
const CYAN = 'border-theme-highlight text-theme-highlight hover:bg-theme-highlight hover:text-theme-body';
const AMBER = 'border-utility-amber text-utility-amber hover:bg-utility-amber hover:text-theme-body';

interface ButtonProps { hint: string; className: string; onPress: () => void }
const Button: React.FC<ButtonProps> = ({ hint, className, onPress, children }) => (
  <TooltipWrapper text={t(hint)}>
    <button
      type="button"
      className={`flex shrink-0 items-center justify-center rounded-md border-2 transition duration-100 ${className}`}
      onClick={onPress}
    >
      {children}
    </button>
  </TooltipWrapper>
);

interface FieldProps { value: string; maxLength: number; className: string; onEntry: (text: string) => string }
/** A value the pilot types over. X-Plane's value is back when nothing was typed or the aircraft refused the entry. */
const Field: React.FC<FieldProps> = ({ value, maxLength, className, onEntry }) => {
  const [typing, setTyping] = useState(false);
  const [entry, setEntry] = useState('');
  useEffect(() => {
    if (!entry) return undefined;
    const answered = setTimeout(() => setEntry(''), 1500);
    return () => clearTimeout(answered);
  }, [entry]);
  return (
    <SimpleInput
      className={`${BOX} text-center ${className}`}
      fontSizeClassName="text-4xl"
      value={typing ? '' : entry || value}
      placeholder={value}
      maxLength={maxLength}
      onFocus={() => setTyping(true)}
      onBlur={(text) => {
        setTyping(false);
        if (text) setEntry(onEntry(text));
      }}
    />
  );
};

/** Beside FlyByWire's two COM 1 displays. */
export const Com1Buttons: React.FC = () => (
  <div className="flex flex-col justify-between !border-l-0 py-4 pr-4 pt-12">
    <Button hint="XP.Radios.Swap" className={`h-16 w-24 ${CYAN}`} onPress={() => post('radio swap1')}><ArrowDownUp size={30} /></Button>
    <Button hint="XP.Radios.Guard" className={`h-16 w-24 ${AMBER}`} onPress={() => post('radio guard')}>121.500</Button>
  </div>
);

const Com2: React.FC<{ frequencies: RadioState['com2'] }> = ({ frequencies: [active, standby] }) => (
  <div className="flex flex-row items-end space-x-4 p-3">
    <div>
      <p>COM 2 {t('AirTrafficControl.Active')}</p>
      <div className={`flex w-44 items-center justify-center border-2 border-theme-accent text-4xl text-theme-highlight ${BOX}`}>
        {megahertz(active)}
      </div>
    </div>
    <Button hint="XP.Radios.Swap" className={`h-14 w-16 ${CYAN}`} onPress={() => post('radio swap2')}><ArrowLeftRight size={26} /></Button>
    <div>
      <p>{t('AirTrafficControl.Standby')}</p>
      <Field
        value={megahertz(standby)}
        maxLength={7}
        className="w-44 !text-utility-amber"
        onEntry={(text) => {
          const frequency = typedFrequency(text);
          post(`radio stby2 ${frequency}`);
          return frequency;
        }}
      />
    </div>
  </div>
);

const MODES: [number, string][] = [[1, 'STBY'], [3, 'ALT'], [6, 'TA'], [7, 'TA/RA']];   /* X-Plane's numbers */
const Transponder: React.FC<Pick<RadioState, 'squawk' | 'mode' | 'ident'>> = ({ squawk, mode, ident }) => (
  <div className="flex grow flex-row items-end space-x-4 p-3">
    <div>
      <p>{t('XP.Radios.Transponder')}</p>
      <Field
        value={squawk === null ? '' : String(squawk).padStart(4, '0')}
        maxLength={4}
        className="w-32"
        onEntry={(code) => {
          post(`radio squawk ${code}`);
          return code;
        }}
      />
    </div>
    <SelectGroup className="h-14 grow">
      {MODES.map(([number, name]) => (
        <SelectItem key={number} className="w-full" selected={mode === number} onSelect={() => post(`radio mode ${number}`)}>
          {name}
        </SelectItem>
      ))}
    </SelectGroup>
    <Button
      hint="XP.Radios.Ident"
      className={`h-14 w-24 ${CYAN} ${ident && 'bg-theme-highlight !text-theme-body'}`}
      onPress={() => post('radio ident')}
    >
      IDENT
    </Button>
  </div>
);

/** Below FlyByWire's COM 1 panel. */
export const Radios: React.FC = () => {
  const { com2, squawk, mode, ident } = useRadios();
  return (
    <div className="mt-4 flex flex-row divide-x-2 divide-theme-accent rounded-lg border-2 border-theme-accent">
      <Com2 frequencies={com2} />
      <Transponder squawk={squawk} mode={mode} ident={ident} />
    </div>
  );
};

/** In place of the controller list. */
export const NoControllers: React.FC<{ reason: string }> = ({ reason }) => (
  <div className="col-span-2 mt-32 space-y-2 text-center">
    <h1 className="font-bold">{t('XP.Radios.NoList')}</h1>
    <h2>{reason}</h2>
    <p>{t('XP.Radios.NextList')}</p>
  </div>
);
