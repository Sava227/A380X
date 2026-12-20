/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > Audio: the number beside a slider at its lowest position reads 0, like the slider (the wind starts there). */
const PAGE = 'fbw-common/src/systems/instruments/src/EFB/Settings/Pages/AudioPage.tsx';

export default {
  patches: {
    [PAGE]: ['exterior', 'engine', 'wind'].map((name) => [
      `min={1}\n              max={100}\n              value={${name}Volume + 50}`,
      `min={0}\n              max={100}\n              value={${name}Volume + 50}`,
    ]),
  },
};
