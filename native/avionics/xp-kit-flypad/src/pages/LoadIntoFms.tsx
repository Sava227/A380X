/* SPDX-License-Identifier: GPL-3.0-or-later
 * The button "Load into FMS" beside FlyByWire's SimBrief import (patches/ourpages.mjs): the imported plan goes to the
 * MFD, whose INIT page offers it for insertion. The plugin answers with a message. */
import React from 'react';
import { BoxArrowInRight } from 'react-bootstrap-icons';
import { t } from '@efb/Localization/translation';
import { post } from '@xp/bridge';
import { useFrame } from './useFrame';

export const LoadIntoFms: React.FC<{ className: string }> = ({ className }) => {
  const ready = useFrame((f) => !!f.ofp?.origin && f.ofp.status !== 'busy');

  return (
    <button
      type="button"
      onClick={() => post('simbrief fms', 'fms')}
      className={`flex items-center justify-center space-x-4 rounded-md border-2 border-theme-highlight bg-theme-highlight p-2 text-theme-body transition duration-100 hover:bg-theme-body hover:text-theme-highlight ${ready ? '' : 'pointer-events-none opacity-50'} ${className}`}
    >
      <BoxArrowInRight size={26} />
      <p className="text-current">{t('XP.LoadIntoFms')}</p>
    </button>
  );
};
