/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > Realism: the co-pilot's callouts at take-off and landing (docs/COPILOT_CALLOUTS.md). The plugin follows the saved setting. */
import React from 'react';
import { usePersistentNumberProperty } from '@flybywiresim/fbw-sdk-react';
import { t } from '@efb/Localization/translation';
import { SettingGroup, SettingItem } from '@efb/Settings/Settings';
import { Toggle } from '@efb/UtilComponents/Form/Toggle';

export const CopilotCallouts: React.FC = () => {
  const [callouts, setCallouts] = usePersistentNumberProperty('CONFIG_COPILOT_CALLOUTS', 0);
  return (
    <SettingGroup>
      <SettingItem name={t('XP.Copilot.Title')} groupType="parent">
        <Toggle value={!!callouts} onToggle={(value) => setCallouts(value ? 1 : 0)} />
      </SettingItem>
      <p className="opacity-80">{t('XP.Copilot.Explanation')}</p>
    </SettingGroup>
  );
};
