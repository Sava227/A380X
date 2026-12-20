/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > Audio, below FlyByWire's three volumes: X-Plane's own ten volumes (frame.sounds) and the voice of the
 * ground proximity warnings (frame.gpwsVoice). */
import React, { useEffect, useRef, useState } from 'react';
import Slider from 'rc-slider';
import { t } from '@efb/Localization/translation';
import { SettingItem } from '@efb/Settings/Settings';
import { SelectGroup, SelectItem } from '@efb/UtilComponents/Form/Select';
import { SimpleInput } from '@efb/UtilComponents/Form/SimpleInput/SimpleInput';
import { TooltipWrapper } from '@efb/UtilComponents/TooltipWrapper';
import { getFrame, onFrame, post, type Frame } from '../bridge';
import { typed } from './typed';

/* The ids of frame.sounds, in two columns */
const COLUMNS = [['master', 'engines', 'exterior', 'interior', 'ui'], ['environment', 'weather', 'ground', 'warnings', 'radios']];

/* One value of the tablet frame. The page is drawn again only when it changes, not with every frame. */
const useFrame = <T extends string | number | undefined>(read: (frame: Frame) => T): T => {
  const [value, setValue] = useState(() => read(getFrame()));
  useEffect(() => onFrame(() => setValue(read(getFrame()))), []);
  return value;
};

const Volume: React.FC<{ id: string }> = ({ id }) => {
  const percent = useFrame<number | undefined>((frame) => {
    const value = (frame?.sounds as [string, number | null][] | undefined)?.find((sound) => sound[0] === id)?.[1];
    return typeof value === 'number' ? Math.round(value) : undefined;
  });
  /* What the pilot sets stays on the slider until the finger is off it and the simulator has the last value */
  const [held, setHeld] = useState<number | undefined>();
  const dragging = useRef(false);
  const last = useRef(0);
  const slider = useRef<any>(null);
  useEffect(() => onFrame(() => {
    if (!dragging.current && (getFrame()?.ack ?? 0) >= last.current) setHeld(undefined);
  }), []);

  const set = (value: number): void => {
    setHeld(value);
    last.current = Infinity;
    post(`vol ${id} ${value}`, `vol ${id}`, (action) => { last.current = action; });
  };
  if (percent === undefined) return null;   /* this simulator has no such volume */
  const shown = held ?? percent;
  return (
    <SettingItem name={t(`XP.Audio.Volume.${id}`)}>
      <div className="flex flex-row items-center space-x-6">
        <Slider
          ref={slider}
          style={{ width: '18rem' }}
          value={shown}
          onBeforeChange={() => { dragging.current = true; }}
          onChange={set}
          onAfterChange={() => { dragging.current = false; slider.current.blur(); }}
        />
        <SimpleInput
          min={0}
          max={100}
          value={shown}
          placeholder={`${shown}`}
          className="w-20 text-center"
          onBlur={typed(set)}
          decimalPrecision={0}
          number
        />
      </div>
    </SettingItem>
  );
};

export const XPlaneVolumes: React.FC = () => {
  const gpwsVoice = useFrame<string | undefined>((frame) => frame?.gpwsVoice);
  return (
    <>
      <SettingItem name={t('XP.Audio.Volumes')}>
        <TooltipWrapper text={t('XP.Audio.TT.Restore')}>
          <button
            type="button"
            className="rounded-md border-2 border-theme-highlight bg-theme-highlight px-5 py-2.5 text-theme-body transition duration-100 hover:bg-theme-body hover:text-theme-highlight"
            onClick={() => post('vol restore', 'vol restore')}
          >
            {t('XP.Audio.Restore')}
          </button>
        </TooltipWrapper>
      </SettingItem>

      <div className="grid grid-cols-2 gap-x-6">
        {COLUMNS.map((ids, i) => (
          <div key={ids[0]} className={`${i ? 'ml-3' : 'mr-3'} divide-y-2 divide-theme-accent`}>
            {ids.map((id) => <Volume key={id} id={id} />)}
          </div>
        ))}
      </div>

      <SettingItem name={t('XP.Audio.GpwsVoice')}>
        <SelectGroup>
          <SelectItem onSelect={() => post('gpws voice new', 'gpws')} selected={gpwsVoice !== 'old'}>{t('XP.Audio.New')}</SelectItem>
          <SelectItem onSelect={() => post('gpws voice old', 'gpws')} selected={gpwsVoice === 'old'}>{t('XP.Audio.Old')}</SelectItem>
        </SelectGroup>
      </SettingItem>
    </>
  );
};
