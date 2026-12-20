/* SPDX-License-Identifier: GPL-3.0-or-later
 * The EMERGENCY OPS switch on the pages Doors & Slides and Announcements: with it on, a door whose slide is armed can be
 * opened and its slide deploys. Switching it on asks first. */
import React from 'react';
import { t } from '@efb/Localization/translation';
import { Toggle } from '@efb/UtilComponents/Form/Toggle';
import { PromptModal, useModals } from '@efb/UtilComponents/Modals/Modals';
import { post } from '@xp/bridge';
import { useFrame } from './useFrame';

export const EmergencyOps: React.FC<{ className?: string }> = ({ className = '' }) => {
  const on = useFrame((f) => f.doors?.emerOps === true);
  const { showModal } = useModals();

  const toggle = () => {
    if (on) post('emerops 0', 'emerops');
    else {
      showModal(
        <PromptModal
          title={t('XP.EmergencyOps.Title')}
          bodyText={t('XP.EmergencyOps.Confirm')}
          confirmText={t('XP.EmergencyOps.SwitchOn')}
          onConfirm={() => post('emerops 1', 'emerops')}
        />,
      );
    }
  };

  return (
    <div
      className={`rounded-lg border-2 p-4 transition duration-100 ${on ? 'border-utility-red' : 'border-theme-accent hover:border-theme-highlight'} ${className}`}
      onClick={toggle}
    >
      <div className="flex flex-row items-center justify-between">
        <h2 className={`font-bold ${on ? 'text-utility-red' : ''}`}>{t('XP.EmergencyOps.Title')}</h2>
        <Toggle value={on} onToggle={() => undefined} />
      </div>
      <p className="mt-2">{t(on ? 'XP.EmergencyOps.On' : 'XP.EmergencyOps.Off')}</p>
    </div>
  );
};
