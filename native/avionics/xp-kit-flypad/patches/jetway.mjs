/* SPDX-License-Identifier: GPL-3.0-or-later
 * The jet bridges on the Services page of Ground (src/jetway.tsx, docs/JET_BRIDGES.md). After patches/ground.mjs. */
const SERVICES = 'fbw-common/src/systems/instruments/src/EFB/Ground/Pages/Services/A380_842/A380Services.tsx';

export default {
  patches: {
    [SERVICES]: [
      ["from '@xp/ground';", "from '@xp/ground';\nimport { JetBridges } from '@xp/jetway';"],
      ['      <StowRat />\n', '      <JetBridges />\n      <StowRat />\n'],
    ],
  },
  texts: {
    'XP.Jet.Called': 'called',
    'XP.Jet.Coming': 'coming',
    'XP.Jet.Docked': 'docked',
    'XP.Jet.Leaving': 'leaving',
    'XP.Jet.ListCorrected': 'Corrected. Load the aircraft again',
    'XP.Jet.ListWrong': 'M2L is wrong in openSAM. Correct it',
    'XP.Jet.NoneCame': 'No bridge came?',
    'XP.Jet.Parked': 'parked',
    'XP.Jet.Upper': 'Upper deck bridge',
  },
};
