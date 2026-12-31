/* SPDX-License-Identifier: GPL-3.0-or-later
 * The jet bridges on FlyByWire's Services page (patches/jetway.mjs, docs/JET_BRIDGES.md), drawn where they stand: one at each of the doors M1L,
 * M2L and U1L with its state (frame.jet), the plugin's sentence for the pilot, the switch of the upper deck bridge, and what to press when a
 * bridge did not come or openSAM's list of aircraft is wrong. */
import React from 'react';
import { t, Toggle } from '@flybywiresim/flypad';
import { post } from './bridge';
import { useFrame } from './ground';

const LEFT = 371;            /* between the page's left column and the aircraft .. */
const WIDTH = 236;           /* .. whose side is so far away */

/* frame.jet.door: how much of the way to the door the bridge covers, its colour and its word; the first is "no bridge here" */
const AMBER = 'border-utility-amber text-utility-amber';
const STATES: [number, string, string][] = [
  [0, '', ''],
  [0.56, 'border-theme-accent text-theme-text', 'XP.Jet.Parked'],
  [0.82, AMBER, 'XP.Jet.Coming'],
  [1, 'border-utility-green text-utility-green', 'XP.Jet.Docked'],
  [0.82, AMBER, 'XP.Jet.Leaving'],
  [1, `border-dashed ${AMBER}`, 'XP.Jet.Called'],
];
const Bridge: React.FC<{ door: number; name: string; top: number; way: number }> = ({ door, name, top, way }) => {
  const [share, look, word] = STATES[useFrame((f) => f?.jet?.door?.[door] ?? 0)] ?? STATES[0];
  if (!share) return null;
  return (
    <div
      className={`absolute flex h-7 items-center space-x-2 overflow-hidden rounded-r-md border-2 px-2 transition-all duration-1000 ${look}`}
      style={{ left: LEFT, top, width: way * share }}
    >
      <span className="font-bold text-current">{name}</span>
      <span className="text-current">{t(word)}</span>
    </div>
  );
};

/** Under the aircraft's left front side; nothing in flight */
export const JetBridges: React.FC = () => {
  const shown = useFrame((f) => !!f?.jet && !!f.ac?.onGround);
  const text = useFrame((f) => f?.jet?.text ?? '');
  const none = useFrame((f) => !!f?.jet?.none);            /* called, and X-Plane does not tell whether one came: the time it needs is over */
  const list = useFrame((f) => f?.jet?.samfix ?? 0);
  const upper = useFrame((f) => !!f?.jet?.upper);
  if (!shown) return null;
  const press = `absolute flex items-center rounded-md border-2 px-3 text-left font-manrope text-lg font-bold leading-tight transition duration-100 ${AMBER} hover:bg-utility-amber hover:text-theme-body`;
  return (
    <>
      <div className="absolute flex items-end text-lg leading-tight" style={{ left: LEFT, top: 0, width: WIDTH, height: 94 }}>{text}</div>
      <Bridge door={0} name="M1L" top={102} way={WIDTH + 7} />
      {none && (
        <button type="button" className={press} style={{ left: LEFT, top: 142, width: WIDTH, height: 44 }} onClick={() => post('jet call')}>
          {t('XP.Jet.NoneCame')}
        </button>
      )}
      {!none && list === 1 && (
        <button type="button" className={press} style={{ left: LEFT, top: 138, width: WIDTH, height: 56 }} onClick={() => post('jet samfix')}>
          {t('XP.Jet.ListWrong')}
        </button>
      )}
      {!none && list === 2 && (
        <div className="absolute flex items-center text-lg leading-tight" style={{ left: LEFT, top: 138, width: WIDTH, height: 56 }}>{t('XP.Jet.ListCorrected')}</div>
      )}
      <Bridge door={1} name="M2L" top={202} way={WIDTH} />
      <Bridge door={2} name="U1L" top={232} way={WIDTH} />
      <div className="absolute flex items-center space-x-3 bg-theme-body" style={{ left: LEFT, top: 268 }}>
        <Toggle value={upper} onToggle={(on) => post(`jet upper ${on ? 1 : 0}`)} />
        <span className="text-lg">{t('XP.Jet.Upper')}</span>
      </div>
    </>
  );
};
