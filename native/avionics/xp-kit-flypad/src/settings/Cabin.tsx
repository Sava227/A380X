/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > X-Plane Options: when the passenger cabin is drawn (docs/NO_CABIN.md). The plugin follows the saved setting at once
 * (a380x_hide.inc). Without frame.hide its switches are not there: everything is drawn, and there is nothing to choose. */
import React from 'react';
import { usePersistentProperty } from '@flybywiresim/fbw-sdk-react';
import { t } from '@efb/Localization/translation';
import { SettingGroup, SettingItem } from '@efb/Settings/Settings';
import { SelectGroup, SelectItem } from '@efb/UtilComponents/Form/Select';
import { useFrame } from '../pages/useFrame';

const CHOICES = ['AUTO', 'ALWAYS', 'INSIDE'];

export const CabinSettings: React.FC = () => {
  const [saved, setSaved] = usePersistentProperty('XP_CABIN', 'AUTO');
  const noCabin = useFrame<boolean | undefined>((frame) => frame.hide?.noCabin);
  if (noCabin === undefined) return null;
  const choice = CHOICES.includes(saved) ? saved : 'AUTO';   /* as the plugin reads it */
  return (
    <SettingGroup>
      <SettingItem name={t('XP.Cabin.Title')} groupType="parent">
        {noCabin ? <p>{t('XP.Cabin.None')}</p> : (
          <SelectGroup>
            {CHOICES.map((value) => (
              <SelectItem key={value} onSelect={() => setSaved(value)} selected={choice === value}>{t(`XP.Cabin.${value}`)}</SelectItem>
            ))}
          </SelectGroup>
        )}
      </SettingItem>
      <p className="opacity-80">{t(`XP.Cabin.What.${noCabin ? 'None' : choice}`)}</p>
    </SettingGroup>
  );
};
