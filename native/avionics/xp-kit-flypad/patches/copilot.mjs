/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > Realism: the row of the co-pilot's callouts (src/settings/CopilotCallouts.tsx) and its texts. */
export default {
  texts: {
    'XP.Copilot.Title': 'Co-Pilot Callouts',
    'XP.Copilot.Explanation': "Speeds, thrust, spoilers, reverse and braking. The computer's own voice speaks them, so X-Plane's text-to-speech must be on.",
  },
  patches: {
    'fbw-common/src/systems/instruments/src/EFB/Settings/Pages/RealismPage.tsx': [
      ["import { SimpleInput } from '../../UtilComponents/Form/SimpleInput/SimpleInput';\n",
        "import { SimpleInput } from '../../UtilComponents/Form/SimpleInput/SimpleInput';\nimport { CopilotCallouts } from '@xp/settings/CopilotCallouts';\n"],
      ["      <SettingItem name={t('Settings.Realism.SyncEfis')} unrealistic>\n",
        "      <CopilotCallouts />\n\n      <SettingItem name={t('Settings.Realism.SyncEfis')} unrealistic>\n"],
    ],
  },
};
