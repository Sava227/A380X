/* SPDX-License-Identifier: GPL-3.0-or-later
 * How our own pages read the plugin's frame: a component is drawn again only when the values it picked have changed. */
import { useEffect, useState } from 'react';
import { Frame, getFrame, onFrame } from '@xp/bridge';

/** `pick` gets {} before the first frame, so it must live with missing fields. */
export const useFrame = <T>(pick: (frame: Frame) => T): T => {
  const read = (): T => pick(getFrame() ?? {});
  const [value, setValue] = useState(read);
  useEffect(() => onFrame(() => setValue((old) => {
    const next = read();
    return JSON.stringify(next) === JSON.stringify(old) ? old : next;
  })), []);
  return value;
};
