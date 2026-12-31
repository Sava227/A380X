/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > X-Plane Options: the size of the textures. Information only: X-Plane has the files open, so the installer changes
 * them. The plugin looks once which set is installed (a380x_textures.inc); when it cannot tell there is no frame.textures. */
import React from 'react';
import { t } from '@efb/Localization/translation';
import { SettingItem } from '@efb/Settings/Settings';
import { useFrame } from '../pages/useFrame';

export const TextureSettings: React.FC = () => {
  const textures = useFrame<{ set: 'full' | '2k'; mb: number } | undefined>((frame) => frame.textures);
  if (!textures) return null;
  return (
    <SettingItem name={t('XP.Textures.Title')}>
      <div className="text-right">
        <p>{t(`XP.Textures.Set.${textures.set}`).replace('$size', (textures.mb / 1024).toFixed(1))}</p>
        <p className="text-base opacity-80">{t(`XP.Textures.Hint.${textures.set}`)}</p>
      </div>
    </SettingItem>
  );
};
