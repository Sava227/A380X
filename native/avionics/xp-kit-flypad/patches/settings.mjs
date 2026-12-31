/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings: only what does something in this aircraft. FlyByWire's rows for services of MSFS (SimBridge, GSX,
 * Navigraph, ACARS, ...) are commented out here; src/store.ts keeps their saved values off. Number fields take the
 * typed value when they are left, so that a value out of range is corrected before it is saved. */
const EFB = 'fbw-common/src/systems/instruments/src/EFB';
const PAGES = `${EFB}/Settings/Pages`;

export default {
  patches: {
    'fbw-a380x/src/systems/instruments/src/EFB/index.tsx': [
      ['          eclSoftKeys: true,\n', '          eclSoftKeys: false,\n'],
      ['          pilotSeat: true,\n', '          pilotSeat: false,\n'],
      ['          cabinLighting: true,\n', '          cabinLighting: false,\n'],
      ['          oansPerformanceMode: true,\n', '          oansPerformanceMode: false,\n'],
      /* the check of FlyByWire's own MSFS package */
      ["      hashFile: '/Data/a380x_hashes.json',\n      hashSeed: 380,\n", ''],
    ],
    [`${EFB}/Efb.tsx`]: [
      ["    document.documentElement.classList.add(`theme-${theme}`, 'animationsEnabled');\n", "    document.documentElement.classList.add('animationsEnabled');\n"],
      ["  const [theme] = usePersistentSetting('EFB_UI_THEME');\n",
        "  const [theme] = usePersistentSetting('EFB_UI_THEME');\n"
        + '  /* also when it was chosen on the other tablet */\n'
        + '  useEffect(() => {\n'
        + "    document.documentElement.classList.remove('theme-blue', 'theme-dark', 'theme-light');\n"
        + '    document.documentElement.classList.add(`theme-${theme}`);\n'
        + '  }, [theme]);\n'
        + "  const [language] = usePersistentProperty('EFB_LANGUAGE', 'en');\n"],
      /* a new language draws every text again, on both tablets */
      ['            <div className="bg-theme-body" style={{ transform:', '            <div key={language} className="bg-theme-body" style={{ transform:'],
    ],
    [`${EFB}/Settings/Settings.tsx`]: [
      ["import { SimOptionsPage } from './Pages/SimOptionsPage';\n", "import { SimOptionsPage } from './Pages/SimOptionsPage';\nimport { XPlanePage } from '@xp/settings/XPlanePage';\n"],
      ["    { alias: t('Settings.Realism.Title'),", "    { alias: t('XP.Settings.XPlane.Title'), name: 'X-Plane Options', component: <XPlanePage /> },\n    { alias: t('Settings.Realism.Title'),"],
      /* nine rows instead of eight on the same page */
      ['  <div className="space-y-6">\n', '  <div className="space-y-4">\n'],
    ],
    [`${PAGES}/AircraftOptionsPinProgramsPage.tsx`]: [
      /* the fields show the saved height, also when it was changed on the other tablet, and save it when they are left */
      ...[['thrustReductionHeight', 5000, 'handleSetThrustReductionAlt'], ['accelerationHeight', 10000, 'handleSetAccelerationAlt'], ['accelerationOutHeight', 10000, 'handleSetAccelerationOutAlt']]
        .map(([height, max, save]) => [
          `              value={${height}Setting}\n              min={400}\n              max={${max}}\n              onChange={(event) => ${save}(event)}\n`,
          `              value={${height}}\n              min={400}\n              max={${max}}\n              decimalPrecision={0}\n              number\n              onBlur={(event) => ${save}(event)}\n`,
        ]),
    ],
    [`${PAGES}/SimOptionsPage.tsx`]: [
      ["          <SettingItem name={t('Settings.SimOptions.AutoLoadMsfsRoute')}>\n",
        "          {/* MSFS's route, SimBridge, MSFS's ILS signals, FlyByWire's flight recorder, objects of FlyByWire's model\n"
        + "          <SettingItem name={t('Settings.SimOptions.AutoLoadMsfsRoute')}>\n"],
      ["          <SettingItem name={t('Settings.SimOptions.ThrottleDetents')}>\n", "          */}\n          <SettingItem name={t('Settings.SimOptions.ThrottleDetents')}>\n"],
      ['            <button\n              type="button"\n              className="rounded-md border-2 border-theme-highlight bg-theme-highlight px-5\n'
        + '                                       py-2.5 text-theme-body transition duration-100 hover:bg-theme-body hover:text-theme-highlight"\n'
        + "              onClick={() => setShowThrottleSettings(true)}\n            >\n              {t('Settings.SimOptions.Calibrate')}\n            </button>\n",
        '            <div className="flex flex-row items-center space-x-8">\n              <ThrottleSwitch />\n              <button\n                type="button"\n'
        + '                className="rounded-md border-2 border-theme-highlight bg-theme-highlight px-5 py-2.5 text-theme-body transition duration-100 hover:bg-theme-body hover:text-theme-highlight"\n'
        + "                onClick={() => setShowThrottleSettings(true)}\n              >\n                {t('Settings.SimOptions.Calibrate')}\n              </button>\n            </div>\n"],
      /* only while it is open: its fields start with the values of that moment */
      ["import { ThrottleConfig } from '../ThrottleConfig/ThrottleConfig';\n", "import { ThrottleCalibration, ThrottleSwitch } from '@xp/settings/Throttle';\n"],
      ['      <ThrottleConfig isShown={showThrottleSettings} onClose={() => setShowThrottleSettings(false)} />\n',
        '      {showThrottleSettings && <ThrottleCalibration onClose={() => setShowThrottleSettings(false)} />}\n'],
    ],
    [`${EFB}/Settings/ThrottleConfig/ThrottleConfig.tsx`]: [
      ["import { BaseThrottleConfig } from './BaseThrottleConfig';\n", "import { BaseThrottleConfig } from './BaseThrottleConfig';\nimport { ThrottleHardware, useThrottleValid } from '@xp/settings/Throttle';\n"],
      /* the number of levers is part of the calibration, not a setting of the tablet */
      ["  const [axisNum, setAxisNum] = usePersistentNumberProperty('THROTTLE_AXIS', numberOfThrottles);\n", "  const [axisNum, setAxisNum] = useSimVar('L:XP_THROTTLE_AXES', 'number', 200);\n"],
      /* The answer comes with a later frame than the change: read once with the change, it would be the one before */
      ['  const [validConfig, setValidConfig] = useState(true);\n  const [validationError, setValidationError] = useState<string>();\n', '  const validConfig = useThrottleValid();\n'],
      [`  // when a throttle config changes this checks if there are any overlaps in the throttle mappings
  // and sets the validation error and valid config
  useEffect(() => {
    const errors: string[] = [];
    errors.push(...getOverlapErrors(1, throttleOneSimvars));
    errors.push(...getOverlapErrors(2, throttleTwoSimvars));
    // to avoid false errors only 2 axis are used
    if (numberOfThrottles === 4) {
      errors.push(...getOverlapErrors(3, throttleThreeSimvars));
      errors.push(...getOverlapErrors(4, throttleFourSimvars));
    }
    setValidationError(errors[0]);
    setValidConfig(errors.length === 0);
  }, [throttleOneSimvars, throttleTwoSimvars, throttleThreeSimvars, throttleFourSimvars]);

`, ''],
      ['        {validConfig && numberOfThrottles === 4 && axisNum === 2 && (\n          <div className="w-full overflow-hidden rounded-md border-2 border-theme-accent">\n'
        + "            <h2 className=\"py-4 text-center\">{t('Settings.ThrottleConfig.FourThrottleWarning')}</h2>\n          </div>\n        )}\n", '        <ThrottleHardware />\n'],
      /* why it cannot be used stands in the box above: the buttons that help stay on the page */
      ['        {!validConfig && (\n          <div className="w-full overflow-hidden rounded-md border-2 border-theme-accent">\n            <div className="flex w-full items-center justify-center bg-utility-red py-3">\n'
        + '              <ExclamationCircleFill size={25} />\n            </div>\n            <h2 className="py-4 text-center">{validationError}</h2>\n          </div>\n        )}\n', ''],
      /* Finnish, Hungarian and Norwegian have a wider list between the four levers */
      ['    <div className="mx-16 flex flex-row">\n', '    <div className="mx-4 flex flex-row">\n'],
    ],
    [`${EFB}/Settings/ThrottleConfig/DetentConfig.tsx`]: [
      /* this warning keeps its place only while it is shown: the box below the levers needs it where texts take two lines */
      ["style={{ visibility: showWarning ? 'visible' : 'hidden' }}", "style={{ display: showWarning ? 'block' : 'none' }}"],
    ],
    [`${PAGES}/RealismPage.tsx`]: [
      ["import { AircraftContext } from '@flybywiresim/flypad';\n", "import { AircraftContext } from '@flybywiresim/flypad';\nimport { typed } from '@xp/settings/typed';\n"],
      ['                onChange={(event) => {\n                  if (!Number.isNaN(event) && parseInt(event) >= 0 && parseInt(event) <= 50.0) {\n'
        + '                    setTodOffset(parseFloat(event.trim()));\n                  }\n                }}\n',
        '                number\n                placeholder={`${todOffset}`}\n                onBlur={typed(setTodOffset)}\n'],
    ],
    [`${PAGES}/ThirdPartyOptionsPage.tsx`]: [
      ["import React, { useState } from 'react';\n", "import React, { useEffect, useState } from 'react';\n"],
      ['useState(overrideSimbriefUserID);\n', 'useState(overrideSimbriefUserID);\n  useEffect(() => setOverrideSimbriefDisplay(overrideSimbriefUserID), [overrideSimbriefUserID]);   /* the other tablet changed it */\n'],
      ['      <Route exact path="/settings/3rd-party-options/navigraph-login">\n', '      {/* Navigraph\n      <Route exact path="/settings/3rd-party-options/navigraph-login">\n'],
      ['      <Route exact path="/settings/3rd-party-options">\n', '      */}\n      <Route exact path="/settings/3rd-party-options">\n'],
      ["          <SettingItem name={t('Settings.ThirdPartyOptions.NavigraphAccountLink.SettingTitle')}>\n",
        "          {/* Navigraph\n          <SettingItem name={t('Settings.ThirdPartyOptions.NavigraphAccountLink.SettingTitle')}>\n"],
      ["          <TooltipWrapper text={t('Settings.ThirdPartyOptions.TT.OverrideSimBriefUserID')}>\n            <SettingItem name={t('Settings.ThirdPartyOptions.OverrideSimBriefUserID')}>\n",
        "          */}\n          <TooltipWrapper text={t('XP.Settings.TT.SimBriefId')}>\n            <SettingItem name={t('Settings.AtsuAoc.SimBriefUsernamePilotId')}>\n"],
      ["t('Settings.ThirdPartyOptions.YourSimBriefPilotIdHasBeenValidatedAndUpdatedTo')", "t('Settings.AtsuAoc.YourSimBriefPilotIdHasBeenValidatedAndUpdatedTo')"],
      ["          <SettingItem name={t('Settings.ThirdPartyOptions.GsxFuelEnabled')}>\n", "          {/* GSX\n          <SettingItem name={t('Settings.ThirdPartyOptions.GsxFuelEnabled')}>\n"],
      ['        </SettingsPage>\n', '          */}\n        </SettingsPage>\n'],
    ],
    [`${PAGES}/AtsuAocPage.tsx`]: [
      ["  [ConfigWeatherMap.MSFS]: 'MSFS',\n", "  [ConfigWeatherMap.MSFS]: 'X-Plane',\n"],
      /* only the ATC page asks for this source, and it knows these two */
      ['createWeatherSourceButtons(CONFIG_ATIS_WEATHER_SOURCES)', 'createWeatherSourceButtons([ConfigWeatherMap.IVAO, ConfigWeatherMap.VATSIM] as const)'],
      /* ours instead of FlyByWire's rows, which ask the service from the page and save the code with every key pressed */
      ["import React from 'react';\n", "import React from 'react';\nimport { AcarsSettings } from '@xp/settings/Acars';\n"],
      ["      <SettingItem name={t('Settings.AtsuAoc.HoppieProvider')}>\n", "      <AcarsSettings />\n      {/* FlyByWire's ACARS rows\n      <SettingItem name={t('Settings.AtsuAoc.HoppieProvider')}>\n"],
      ["      <SettingItem name={t('Settings.AtsuAoc.AtisAtcSource')}>\n", "      */}\n      <SettingItem name={t('Settings.AtsuAoc.AtisAtcSource')}>\n"],
      ["      <SettingItem name={t('Settings.AtsuAoc.TafSource')}>\n", "      {/* nothing in this aircraft shows a TAF; error reports and TELEX are services of FlyByWire\n      <SettingItem name={t('Settings.AtsuAoc.TafSource')}>\n"],
      ['    </SettingsPage>\n', '      */}\n    </SettingsPage>\n'],
    ],
    [`${PAGES}/AudioPage.tsx`]: [
      ["import { AircraftContext } from '@flybywiresim/flypad';\n",
        "import { AircraftContext } from '@flybywiresim/flypad';\nimport { typed } from '@xp/settings/typed';\nimport { XPlaneVolumes } from '@xp/settings/Volumes';\n"],
      ...['Exterior', 'Engine', 'Wind'].map((name) => [
        `              onChange={(value) => set${name}Volume(Number.parseInt(value) - 50)}\n`,
        `              decimalPrecision={0}\n              placeholder={\`\${${name.toLowerCase()}Volume + 50}\`}\n              onBlur={typed((value) => set${name}Volume(value - 50))}\n`,
      ]),
      ['    </SettingsPage>\n', '      <XPlaneVolumes />\n    </SettingsPage>\n'],
    ],
    [`${PAGES}/FlyPadPage.tsx`]: [
      ["import { languageOptions, tt } from '../../Localization/translation';\n", "import { languageOptions, tt } from '../../Localization/translation';\nimport { typed } from '@xp/settings/typed';\n"],
      /* the cockpit's tablets stop at 5 % */
      ['                  ref={brightnessSliderRef}\n', '                  ref={brightnessSliderRef}\n                  min={5}\n'],
      ['                  min={1}\n', '                  min={5}\n'],
      ['                  onChange={(value) => setBrightnessSetting(parseInt(value))}\n', '                  placeholder={`${brightnessSetting}`}\n                  onBlur={typed(setBrightnessSetting)}\n'],
    ],
    [`${PAGES}/AboutPage.tsx`]: [
      ['                <div className="flex flex-row items-center">\n                  <img className="w-[36px]" src={FbwTail} alt="" />\n                  <h1 className="font-manrope ml-4 text-4xl font-bold">flyPadOS 3</h1>\n                </div>\n',
        '                <h1 className="font-manrope text-4xl font-bold">A380X-XP12</h1>\n'],
      ['                <p className="mt-3 text-2xl">\n                  Made with love by contributors in Québec, Germany, the United States, Singapore, Indonesia, New\n'
        + '                  Zealand, Australia, Spain, the United Kingdom, France, the Netherlands, Sweden, and Switzerland!\n                </p>\n',
        '                <div className="mt-3 flex flex-row items-center">\n                  <img className="w-[28px]" src={FbwTail} alt="" />\n'
        + '                  <p className="ml-3 text-2xl">flyPadOS 3 by FlyByWire Simulations, adapted for X-Plane</p>\n                </div>\n'],
      ['              <p>Licensed under the GNU General Public License Version 3</p>\n',
        "              <p>\n                Licensed under the GNU General Public License Version 3 (GPL-3.0). The source, with all changes for\n                X-Plane, is in the aircraft&apos;s repository.\n              </p>\n"],
      ['                <BuildInfoEntry title="Aircraft Version" value={buildInfo?.version} />\n', '                <BuildInfoEntry title="Aircraft" value={buildInfo?.prettyReleaseName} />\n'],
      ['                <BuildInfoEntry title="Livery Title" value={title} />\n', '                <BuildInfoEntry title="Livery" value={title} />\n'],
      ['                <BuildInfoEntry title="Ref" value={buildInfo?.ref} />\n                <BuildInfoEntry title="SHA" value={buildInfo?.sha} underline={7} />\n'
        + '                <BuildInfoEntry title="Event Name" value={buildInfo?.eventName} />\n                <BuildInfoEntry title="Pretty Release Name" value={buildInfo?.prettyReleaseName} />\n',
        '                <BuildInfoEntry title="FlyByWire Ref" value={buildInfo?.ref} />\n                <BuildInfoEntry title="FlyByWire SHA" value={buildInfo?.sha} underline={7} />\n'],
    ],
  },
  texts: {
    'XP.Settings.XPlane.Title': 'X-Plane Options',
    'XP.Throttle.On': 'Your Calibration',
    'XP.Throttle.Off': 'X-Plane\'s Joystick Settings',
    'XP.Throttle.Detect': 'Detect Axis',
    'XP.Throttle.Invert': 'Invert',
    'XP.Throttle.ToIdle': 'Set it to idle, then press again',
    'XP.Throttle.Push': 'Now push it fully forward',
    'XP.Throttle.NoAxis': 'No lever: press Detect',
    'XP.Throttle.OtherAxis': 'Other Axis',
    'XP.Settings.TT.SimBriefId': 'The SimBrief account your flight plans are imported from',
    'XP.Settings.Acars.Training': 'Training',
    'XP.Settings.Acars.Connection': 'Datalink',
    'XP.Settings.Acars.Ready': 'Ready, nothing sent yet',
    'XP.Settings.Acars.Test': 'Test',
    'XP.Settings.Acars.Enter': 'Enter the code',
    'XP.Settings.Acars.Saved': 'Saved',
    'XP.Settings.Acars.Forget': 'Forget',
    'XP.Settings.Acars.TT.Code': 'Your own private code. It stays on this computer (Output/preferences) and goes only to the service',
    'XP.Settings.Acars.Datis': 'D-ATIS on the MFD',
    'XP.Settings.Acars.TT.Datis': 'X-Plane: made from the weather in the simulator. The others: the text published for that network, or the real one in the United States',
    'XP.Audio.Volumes': 'X-Plane Volumes',
    'XP.Audio.Restore': 'Restore',
    'XP.Audio.TT.Restore': 'Set X-Plane\'s volumes back to their values when the aircraft was loaded',
    'XP.Audio.Volume.master': 'Master',
    'XP.Audio.Volume.engines': 'Engines',
    'XP.Audio.Volume.exterior': 'Exterior',
    'XP.Audio.Volume.interior': 'Interior',
    'XP.Audio.Volume.ui': 'User Interface',
    'XP.Audio.Volume.environment': 'Environment',
    'XP.Audio.Volume.weather': 'Weather',
    'XP.Audio.Volume.ground': 'Ground',
    'XP.Audio.Volume.warnings': 'Warnings',
    'XP.Audio.Volume.radios': 'Radios',
    'XP.Audio.GpwsVoice': 'GPWS Voice',
    'XP.Audio.New': 'New',
    'XP.Audio.Old': 'Old',
  },
};
