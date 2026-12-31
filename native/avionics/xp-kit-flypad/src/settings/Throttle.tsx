/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > Sim Options > Throttle Detents: FlyByWire's calibration page with what X-Plane needs around it - the switch
 * between the calibration and X-Plane's own joystick settings, and for every lever which axis it is, its direction and
 * what the aircraft reads from it (frame.thr and post("thr ..."): native/avionics/a380x_throttle_cal.inc). */
import React, { useEffect, useState } from 'react';
import { t } from '@efb/Localization/translation';
import { ThrottleConfig } from '@efb/Settings/ThrottleConfig/ThrottleConfig';
import { setOffsetY } from '@efb/Store/features/keyboard';
import { useAppDispatch } from '@efb/Store/store';
import { Toggle } from '@efb/UtilComponents/Form/Toggle';
import { post } from '@xp/bridge';
import { useFrame } from '@xp/pages/useFrame';

/** Whether the levers can be used like this; the plugin decides (FlyByWire's own check knows only overlaps). */
export const useThrottleValid = (): boolean => useFrame((f) => !f.thr?.err);

export const ThrottleSwitch: React.FC = () => {
  const on = useFrame((f) => !!f.thr?.on);
  const saved = useFrame((f) => !!f.thr?.saved);
  return (
    <>
      <p>{t(on ? 'XP.Throttle.On' : 'XP.Throttle.Off')}</p>
      {(saved || on) && <Toggle value={on} onToggle={(value) => post(value ? 'thr on' : 'thr off', 'thr on')} />}
    </>
  );
};

/** FlyByWire's page, as soon as the plugin has sent the detents: its dead band fields start with the first values they see. */
export const ThrottleCalibration: React.FC<{ onClose: () => void }> = ({ onClose }) => {
  const ready = useFrame((f) => !!f.thr?.lim);
  const dispatch = useAppDispatch();
  useEffect(() => {
    const show = (): void => post('thr show 1', 'thr show');
    show();
    const again = setInterval(show, 2000);
    return () => {
      clearInterval(again);
      post('thr show 0', 'thr show');
      dispatch(setOffsetY(0));   /* gone with the on-screen keyboard open (power, a hardware button): it had lifted the whole tablet page */
    };
  }, []);
  return ready ? <ThrottleConfig isShown onClose={onClose} /> : null;
};

/* X-Plane's names of the axis (joystick_axis_assignments), as its joystick settings show them */
const FUNCTIONS: Record<number, string> = { 4: 'X-Plane Throttle', 20: 'X-Plane Throttle 1', 21: 'X-Plane Throttle 2', 22: 'X-Plane Throttle 3', 23: 'X-Plane Throttle 4' };
const DETENTS: Record<number, string> = { [-200]: 'REV FULL', [-60]: 'REV IDLE', 0: 'IDLE', 250: 'CLB', 350: 'FLX/MCT', 450: 'TO/GA' };
const BUTTON = 'rounded-md border-2 border-theme-highlight px-3 py-1 transition duration-100';

/* Detect takes two presses: the way the lever goes tells its direction, so it has to be at idle when the search begins. */
const Lever: React.FC<{ lever: number; axis: number; engine: number; toIdle: boolean; setToIdle: (lever: number) => void }> = ({ lever, axis, engine, toIdle, setToIdle }) => {
  const at = lever - 1;
  const fn = useFrame<number>((f) => f.thr?.as?.[at] ?? -1);
  const there = useFrame((f) => typeof f.thr?.in?.[at] === 'number');
  const tla = useFrame<number>((f) => f.thr?.tla?.[engine - 1] ?? 0);   /* the inner engine: it has the reverser */
  const inverted = useFrame<number>((f) => f.thr?.inv?.[at] ?? 0);
  const looking = useFrame((f) => f.thr?.find === lever);
  const detect = (): void => {
    post(`thr find ${toIdle ? lever : 0}`, 'thr find');
    setToIdle(toIdle || looking ? 0 : lever);
  };
  return (
    <div className="flex flex-col items-center space-y-2">
      <p>{toIdle ? t('XP.Throttle.ToIdle') : looking ? t('XP.Throttle.Push') : there ? `${FUNCTIONS[fn] ?? t('XP.Throttle.OtherAxis')}: ${DETENTS[tla] ?? `${(tla / 10).toFixed(0)}°`}` : t('XP.Throttle.NoAxis')}</p>
      <div className="flex flex-row space-x-3">
        <button type="button" className={`${BUTTON} ${toIdle || looking ? 'bg-theme-highlight text-theme-body' : 'text-theme-highlight'}`} onClick={detect}>
          {t('XP.Throttle.Detect')} {axis}
        </button>
        <button type="button" className={`${BUTTON} ${inverted ? 'bg-theme-highlight text-theme-body' : 'text-theme-highlight'}`} onClick={() => post(`thr inv ${lever} ${inverted ? 0 : 1}`, `thr inv ${lever}`)}>
          {t('XP.Throttle.Invert')}
        </button>
      </div>
    </div>
  );
};

/** One line below the levers, where FlyByWire's page tells how to set up MSFS. */
export const ThrottleHardware: React.FC = () => {
  const [toIdle, setToIdle] = useState(0);
  const axes = useFrame<number>((f) => f.thr?.axes ?? 4);
  const error = useFrame<string>((f) => f.thr?.err ?? '');
  const message = useFrame<string>((f) => f.thr?.msg ?? '');
  const levers = axes === 1 ? [[1, 2]] : axes === 2 ? [[1, 2], [3, 3]] : [[1, 1], [2, 2], [3, 3], [4, 4]];
  return (
    <div className={`w-full overflow-hidden rounded-md border-2 ${error ? 'border-utility-red' : 'border-theme-accent'} pt-2`}>
      <div className="flex flex-row justify-around">
        {levers.map(([lever, engine], i) => <Lever key={`${axes}-${lever}`} lever={lever} axis={i + 1} engine={engine} toIdle={toIdle === lever} setToIdle={setToIdle} />)}
      </div>
      <p className={`mt-2 py-0.5 text-center ${error ? 'bg-utility-red' : ''}`}>{error || message || '\u00a0'}</p>
    </div>
  );
};
