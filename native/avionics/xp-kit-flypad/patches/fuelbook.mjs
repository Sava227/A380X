/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > Realism: whether a cold aircraft gets the fuel of its last flight back (fp_fuel_start in
 * a380x_efb_flypad.inc). FlyByWire's aircraft always does; here the pilot can leave it to X-Plane's own fuel setting. */
export default {
  texts: { 'Settings.Realism.KeepFuel': 'Keep Fuel Between Flights' },
  patches: {
    'fbw-common/src/systems/instruments/src/EFB/Settings/Pages/RealismPage.tsx': [
      ["  const [mcduInput, setMcduInput] = usePersistentBooleanProperty('MCDU_KB_INPUT', false);\n",
        "  const [keepFuel, setKeepFuel] = usePersistentNumberProperty('CONFIG_KEEP_FUEL', 1);\n  const [mcduInput, setMcduInput] = usePersistentBooleanProperty('MCDU_KB_INPUT', false);\n"],
      ["      <SettingItem name={t('Settings.Realism.AutofillChecklists')} unrealistic>\n",
        "      <SettingItem name={t('Settings.Realism.KeepFuel')}>\n        <Toggle value={!!keepFuel} onToggle={(value) => setKeepFuel(value ? 1 : 0)} />\n      </SettingItem>\n\n      <SettingItem name={t('Settings.Realism.AutofillChecklists')} unrealistic>\n"],
    ],
  },
};
