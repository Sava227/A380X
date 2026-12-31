/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > X-Plane Options: the taxi cameras (docs/TAXI_CAMERA.md). The plugin follows the saved setting. */
import React from 'react';
import { usePersistentNumberProperty } from '@flybywiresim/fbw-sdk-react';
import { t } from '@efb/Localization/translation';
import { SettingGroup, SettingItem } from '@efb/Settings/Settings';
import { Toggle } from '@efb/UtilComponents/Form/Toggle';

export const TaxiCameraSettings: React.FC = () => {
  const [camera, setCamera] = usePersistentNumberProperty('CONFIG_TAXI_CAMERA', 1);
  return (
    <SettingGroup>
      <SettingItem name={t('XP.TaxiCamera.Title')} groupType="parent">
        <Toggle value={!!camera} onToggle={(value) => setCamera(value ? 1 : 0)} />
      </SettingItem>
      <p className="opacity-80">{t('XP.TaxiCamera.Explanation')}</p>
    </SettingGroup>
  );
};
