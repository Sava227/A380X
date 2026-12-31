/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > X-Plane Options: how often the PFD and the ND are drawn at most (docs/DISPLAY_PERFORMANCE.md). The plugin follows
 * the saved setting at once (a380x_screen_rate.inc); anything but a number from 5 to 75 is the full rate. */
import React from 'react';
import { usePersistentProperty } from '@flybywiresim/fbw-sdk-react';
import { t } from '@efb/Localization/translation';
import { SettingGroup, SettingItem } from '@efb/Settings/Settings';
import { SelectGroup, SelectItem } from '@efb/UtilComponents/Form/Select';

const RATES = ['MAX', '30', '20', '15'];

export const DisplaySettings: React.FC = () => {
  const [rate, setRate] = usePersistentProperty('CONFIG_A380X_DISPLAY_RATE', 'MAX');
  return (
    <SettingGroup>
      <SettingItem name={t('XP.Display.Title')} groupType="parent">
        <SelectGroup>
          {RATES.map((value) => (
            <SelectItem key={value} onSelect={() => setRate(value)} selected={rate === value}>
              {value === 'MAX' ? t('XP.Display.Full') : value}
            </SelectItem>
          ))}
        </SelectGroup>
      </SettingItem>
      <p className="opacity-80">{t('XP.Display.What')}</p>
    </SettingGroup>
  );
};
