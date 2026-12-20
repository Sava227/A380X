/* SPDX-License-Identifier: GPL-3.0-or-later
 * Dispatch and the Dashboard: this aircraft, its livery and its limits, what to do without a SimBrief ID, and weather
 * reports that lack a value. */
const EFB = 'fbw-common/src/systems/instruments/src/EFB';
const NO_ID = "t('XP.Dispatch.NoSimBriefId')";

export default {
  patches: {
    [`${EFB}/Dispatch/Pages/OverviewPage.tsx`]: [
      ["import { t, A320NoseOutline, A380NoseOutline, useAppSelector, getMaxPax } from '@flybywiresim/flypad';", "import { t, A320NoseOutline, A380NoseOutline, useAppSelector, getMaxPax } from '@flybywiresim/flypad';\nimport { aircraftLimit, airlineOf } from '@xp/ground';"],
      ["  let [airline] = useSimVar('ATC AIRLINE', 'String', 1_000);\n\n  airline ||= 'FlyByWire Simulations';\n", "  const [livery] = useSimVar('ATC AIRLINE', 'String', 1_000);\n"],
      ['<h1 className="font-bold">{airframeInfo.name}</h1>', '<h1 className="font-bold">A380X-XP12</h1>'],
      ['      <p>{airline}</p>\n', '      {!!livery && <p>{airlineOf(livery)}</p>}\n'],
      ['getConvertedInfo(airframeInfo.designLimits.weights.maxZfw, ', "getConvertedInfo(aircraftLimit('mzfw', airframeInfo.designLimits.weights.maxZfw), "],
      ['getConvertedInfo(airframeInfo.designLimits.weights.maxGw, ', "getConvertedInfo(aircraftLimit('mtow', airframeInfo.designLimits.weights.maxGw), "],
      ["getConvertedInfo(airframeInfo.designLimits.weights.maxFuel, 'volume')", "getConvertedInfo(aircraftLimit('maxFuel', 259_755), 'weight')"],
    ],
    [`${EFB}/Dispatch/Pages/LoadsheetPage.tsx`]: [
      ["usePersistentProperty('LOADSHEET_FONTSIZE', '14');\n", "usePersistentProperty('LOADSHEET_FONTSIZE', '18');\n  const [simbriefId] = usePersistentProperty('CONFIG_OVERRIDE_SIMBRIEF_USERID');\n"],
      /* a line longer than the page scrolls; it pushed the buttons of the page off the screen */
      ['relative h-content-section-reduced w-full overflow-hidden', 'relative h-content-section-reduced w-0 min-w-full overflow-hidden'],
      ["{t('Dispatch.Ofp.YouHaveNotYetImportedAnySimBriefData')}", `{simbriefId ? t('Dispatch.Ofp.YouHaveNotYetImportedAnySimBriefData') : ${NO_ID}}`],
    ],
    [`${EFB}/Dashboard/Widgets/FlightWidget.tsx`]: [
      ["      toast.error(t('Dashboard.YourFlight.NoImportDueToBoardingOrRefuel'));\n    } else {\n", `      toast.error(t('Dashboard.YourFlight.NoImportDueToBoardingOrRefuel'));\n    } else if (!overrideSimBriefUserID && !navigraphAuthInfo.loggedIn) {\n      toast.error(${NO_ID});\n    } else {\n`],
    ],
    [`${EFB}/Dashboard/Widgets/WeatherWidget.tsx`]: [
      ["import { Toggle } from '../../UtilComponents/Form/Toggle';\n", "import { Toggle } from '../../UtilComponents/Form/Toggle';\nimport { reported } from '@xp/ground';\n"],
      /* a value that the report does not contain is not available; FlyByWire shows 0 for it */
      ["{metar.barometer ? <BaroValue /> : 'N/A'}", "{metar.barometer.mb ? <BaroValue /> : t('Dashboard.ImportantInformation.Weather.NotAvailableShort')}"],
      ['{metar.raw_text ? (\n                      <>\n                        {metar.wind.degrees.toFixed(0)}\n                        &deg; / {metar.wind.speed_kts.toFixed(0)} kts\n                      </>\n                    ) : (', '{reported(metar).wind ?? ('],
      ['{metar.raw_text ? (\n                      <>{metar.temperature.celsius.toFixed(0)} &deg;C</>\n                    ) : (', '{reported(metar).temperature ?? ('],
      ['{metar.raw_text ? (\n                      <>{metar.dewpoint.celsius.toFixed(0)} &deg;C</>\n                    ) : (', '{reported(metar).dewpoint ?? ('],
    ],
  },
  texts: {
    'XP.Dispatch.NoSimBriefId': 'No SimBrief ID. Enter it in Settings > 3rd Party Options.',
  },
};
