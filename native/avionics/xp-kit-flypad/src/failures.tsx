/* SPDX-License-Identifier: GPL-3.0-or-later
 * What the Failures page has on top of FlyByWire's: how many failures are active, random failures, and one button that
 * repairs the whole aircraft. patches/failures.mjs puts them into Failures.tsx. */
import React from 'react';
import { useSimVar } from '@flybywiresim/fbw-sdk-react';
import { t } from '@efb/Localization/translation';
import { useFailuresOrchestrator } from '@efb/failures-orchestrator-provider';
import { TooltipWrapper } from '@efb/UtilComponents/TooltipWrapper';
import { post } from './bridge';

export const ActiveFailures: React.FC = () => {
  const { activeFailures } = useFailuresOrchestrator();
  if (activeFailures.size === 0) return null;
  return (
    <span className="rounded-md bg-utility-red px-4 py-1 text-theme-body">
      {t('XP.Failures.Active', [{ count: activeFailures.size.toString() }])}
    </span>
  );
};

/** On average one random failure per that many flight hours; each tap takes the next value. Off when X-Plane starts. */
const RANDOM_HOURS = [0, 20, 10, 5, 2, 1];
export const RandomFailures: React.FC = () => {
  const [hours, setHours] = useSimVar('L:XP_RANDOM_FAILURES', 'number', 250);
  const next = RANDOM_HOURS[(RANDOM_HOURS.indexOf(hours) + 1) % RANDOM_HOURS.length];
  return (
    <TooltipWrapper text={t('XP.Failures.TT.Random')}>
      <button
        type="button"
        className={`flex w-60 shrink-0 items-center justify-center rounded-md border-2 border-theme-highlight font-bold transition duration-100
                    ${hours > 0 ? 'bg-theme-highlight text-theme-body' : 'bg-theme-body text-theme-highlight'}`}
        onClick={() => setHours(next)}
      >
        {hours > 0 ? t('XP.Failures.RandomOn', [{ hours: hours.toString() }]) : t('XP.Failures.RandomOff')}
      </button>
    </TooltipWrapper>
  );
};

/** Always usable: X-Plane may have failures that are not in the page's list. */
export const RepairAll: React.FC = () => (
  <TooltipWrapper text={t('XP.Failures.TT.RepairAll')}>
    <button
      type="button"
      className="flex w-44 shrink-0 items-center justify-center rounded-md border-2 border-utility-green bg-theme-body font-bold
                 text-utility-green transition duration-100 hover:bg-utility-green hover:text-theme-body"
      onClick={() => post('fail_clear', 'fail_clear')}
    >
      {t('XP.Failures.RepairAll')}
    </button>
  </TooltipWrapper>
);
