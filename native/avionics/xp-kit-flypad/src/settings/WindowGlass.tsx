/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > X-Plane Options: the glass of the cockpit windows (docs/COCKPIT_GLASS.md). The plugin follows the saved setting. */
import React from 'react';
import { usePersistentNumberProperty } from '@flybywiresim/fbw-sdk-react';
import { t } from '@efb/Localization/translation';
import { SettingGroup, SettingItem } from '@efb/Settings/Settings';
import { Toggle } from '@efb/UtilComponents/Form/Toggle';

export const WindowGlassSettings: React.FC = () => {
  const [glass, setGlass] = usePersistentNumberProperty('CONFIG_WINDOW_GLASS', 1);
  return (
    <SettingGroup>
      <SettingItem name={t('XP.WindowGlass.Title')} groupType="parent">
        <Toggle value={!!glass} onToggle={(value) => setGlass(value ? 1 : 0)} />
      </SettingItem>
      <p className="opacity-80">{t('XP.WindowGlass.Explanation')}</p>
    </SettingGroup>
  );
};
