/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > X-Plane Options: the frame rate test (docs/FRAME_RATE_TEST.md). The plugin tries the settings, measures and judges
 * (native/avionics/a380x_fps_test.inc: frame.fps and post('fps ...')); here are the words for it. */
import React from 'react';
import { t } from '@efb/Localization/translation';
import { SettingGroup, SettingItem } from '@efb/Settings/Settings';
import { post } from '@xp/bridge';
import { useFrame } from '../pages/useFrame';

/** says: a verdict of a380x_fps_test.h, or "off"; from and to: so many percent more frames, both the same when it is sure of the number */
interface Row { pair: number; says: string; all: number; less: number; from: number; to: number }
interface Test { why: string; lead: number; left: number; now: number; rows: Row[]; limit: string; held: number; card: number }
const SCREENS = 1;

const gives = ({ says, all, less, from, to }: Row): string => {
  if (says !== 'number' && says !== 'range') return t(`XP.FrameTest.Says.${says}`);
  const [low, high] = [Math.abs(from), Math.abs(to)].sort((a, b) => a - b);
  return t(from < 0 ? 'XP.FrameTest.Fewer' : 'XP.FrameTest.More').replace('{n}', low === high ? `${low}` : `${low} to ${high}`)
    .replace('{less}', less.toFixed(1)).replace('{all}', all.toFixed(1));
};
const running = ({ lead, left, now }: Test): string => (lead ? t('XP.FrameTest.Lead').replace('{n}', `${lead}`)
  : t('XP.FrameTest.Running').replace('{what}', t(`XP.FrameTest.Now.${now}`)).replace('{n}', `${left}`));
/** What the frame rate depends on here. The 2K textures are not advised when they are installed, fewer pictures only when they have just helped */
const advice = ({ limit, held, card, rows }: Test, small: boolean): string => {
  const helped = rows.some((row) => row.pair === SCREENS && (row.says === 'number' || row.says === 'range') && row.from > 0);
  const words = limit === 'card' && small ? 'card2k' : limit === 'processor' && helped ? 'processorScreens' : limit;
  return t(`XP.FrameTest.Limit.${words}`).replace('{n}', `${limit === 'held' ? held : card}`);
};

export const FrameTestSettings: React.FC = () => {
  const test = useFrame<Test | undefined>((frame) => frame.fps);
  const small = useFrame<boolean>((frame) => frame.textures?.set === '2k');
  if (!test) return null;
  const press = test.left ? 'stop' : 'start';
  return (
    <SettingGroup>
      <SettingItem name={t('XP.FrameTest.Title')} groupType="parent">
        <button
          type="button"
          className="rounded-md border-2 border-theme-highlight bg-theme-highlight px-5 py-1.5 text-theme-body transition duration-100 hover:bg-theme-body hover:text-theme-highlight"
          onClick={() => post(`fps ${press}`, `fps ${press}`)}
        >
          {t(test.left ? 'XP.FrameTest.Stop' : 'XP.FrameTest.Start')}
        </button>
      </SettingItem>
      {test.left ? <p>{running(test)}</p>
        : test.why ? <p className="text-utility-amber">{t(`XP.FrameTest.Why.${test.why}`)}</p>
          : !test.rows.length && <p className="opacity-80">{t('XP.FrameTest.What')}</p>}
      {test.rows.map((row) => (
        <SettingItem key={row.pair} name={t(`XP.FrameTest.Pair.${row.pair}`)} groupType="sub"><p>{gives(row)}</p></SettingItem>
      ))}
      {test.limit && <p className="opacity-80">{advice(test, small)}</p>}
    </SettingGroup>
  );
};
