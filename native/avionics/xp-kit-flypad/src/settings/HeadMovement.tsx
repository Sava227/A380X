/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > X-Plane Options: the movement of the pilot's head (docs/HEAD_SHAKE.md). The plugin follows the saved setting;
 * frame.headshake.other is the plugin for which "Auto" stands back at the moment. */
import React from 'react';
import { usePersistentProperty } from '@flybywiresim/fbw-sdk-react';
import { t } from '@efb/Localization/translation';
import { SettingGroup, SettingItem } from '@efb/Settings/Settings';
import { SelectGroup, SelectItem } from '@efb/UtilComponents/Form/Select';
import { useFrame } from '../pages/useFrame';

const LEVELS = [['AUTO', 'Auto'], ['OFF', 'Off'], ['LOW', 'Low'], ['NORMAL', 'Normal'], ['HIGH', 'High']];

export const HeadMovementSettings: React.FC = () => {
  const [level, setLevel] = usePersistentProperty('CONFIG_HEAD_SHAKE', 'AUTO');
  const other = useFrame<string>((frame) => frame.headshake?.other ?? '');
  return (
    <SettingGroup>
      <SettingItem name={t('XP.HeadShake.Title')} groupType="parent">
        <SelectGroup>
          {LEVELS.map(([value, name]) => (
            <SelectItem key={value} onSelect={() => setLevel(value)} selected={level === value}>{t(`XP.HeadShake.${name}`)}</SelectItem>
          ))}
        </SelectGroup>
      </SettingItem>
      <p className="opacity-80">{other ? t('XP.HeadShake.StandsBack').replace('{plugin}', other) : t('XP.HeadShake.WhatAutoDoes')}</p>
    </SettingGroup>
  );
};
