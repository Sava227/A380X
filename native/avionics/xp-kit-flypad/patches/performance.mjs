/* SPDX-License-Identifier: GPL-3.0-or-later
 * Performance: the Landing page with a calculator for the A380 (src/landing.ts) and corrections to FlyByWire's pages.
 * There is no take-off calculator for the A380: that tab stays away, as in FlyByWire's A380X. */
const EFB = 'fbw-common/src/systems/instruments/src/EFB';
export default {
  patches: {
    'fbw-a380x/src/systems/instruments/src/EFB/index.tsx': [
      ["import './Efb.scss';\n", "import './Efb.scss';\nimport { A380, LandingCalculator } from '@xp/landing';\n"],
      ['        landing: null,\n', '        landing: new LandingCalculator(A380),\n'],
    ],
    /* the landing distance available begins at the displaced threshold */
    [`${EFB}/Performance/Data/Runways.ts`]: [
      ['        length: rawRunway.length,\n',
        '        length: rawRunway.length - (i === 0 ? rawRunway.primaryThresholdLength : rawRunway.secondaryThresholdLength),\n'],
    ],
    [`${EFB}/Performance/Widgets/LandingWidget.tsx`]: [
      /* white on the red of a runway that is too short, in every theme */
      ["props.error ? 'bg-red-800' : ''}`}>\n    <p className=\"shrink-0 font-bold\">{props.label}</p>\n    <p>{props.value}</p>\n",
        "props.error ? 'bg-red-800 text-white' : 'text-theme-text'}`}>\n    <p className=\"shrink-0 font-bold text-current\">{props.label}</p>\n    <p className=\"text-current\">{props.value}</p>\n"],
      ["import { getAirportMagVar, getRunways } from '../Data/Runways';\n",
        "import { getAirportMagVar, getRunways } from '../Data/Runways';\nimport { LANDING_WEIGHT, landingWeather, noWeather, runwayMarks } from '@xp/landing';\n"],
      ["  const [totalWeight] = useSimVar('TOTAL WEIGHT', 'Pounds', 1000);\n", ''],
      ['  useSimVar,\n', ''],
      ['const { arrivingAirport, arrivingMetar, arrivingRunway } =', 'const { arrivingAirport, arrivingMetar, arrivingRunway, units, weights } ='],
      ['  const syncValuesWithApiMetar = async (icao: string): Promise<void> => {\n',
        '  const syncValuesWithApiMetar = async (icao: string, landingHeading = runwayHeading): Promise<void> => {\n'],
      [`      const windDirection = MathUtils.normalise360(parsedMetar.wind.degrees - magvar);
      const windEntry = \`\${windDirection.toFixed(0).padStart(3, '0')}/\${parsedMetar.wind.speed_kts.toFixed(0).padStart(2, '0')}\`;

      dispatch(
        setLandingValues({
          windDirection,
          windMagnitude: parsedMetar.wind.speed_kts,
          windEntry,
          temperature: parsedMetar.temperature.celsius,
          pressure: parsedMetar.barometer.mb,
        }),
      );
`, '      dispatch(setLandingValues(landingWeather(parsedMetar, magvar, landingHeading)));\n'],
      /* the OFP's landing weight, not today's weight; airport, runway and weight also when its METAR cannot be read */
      [`    try {
      const parsedMetar: MetarParserType = parseMetar(arrivingMetar);

      const weightKgs = Math.round(Units.poundToKilogram(totalWeight));

      if (!isValidIcao(arrivingAirport)) {
        toast.error('OFP airport is invalid');
        return;
      }

      const values: Partial<typeof initialState.landing> = {
        icao: arrivingAirport,
        weight: weightKgs,
        windDirection,
        windMagnitude: parsedMetar.wind.speed_kts,
        windEntry: undefined,
        temperature: parsedMetar.temperature.celsius,
        pressure: parsedMetar.barometer.mb,
      };

      try {
        values.availableRunways = await getRunways(arrivingAirport);
        const magvar = await getAirportMagVar(arrivingAirport);

        const runwayIndex = values.availableRunways.findIndex((r) => r.ident === arrivingRunway);
        if (runwayIndex >= 0) {
          const newRunway = values.availableRunways[runwayIndex];
          const windDirection = Math.round(MathUtils.normalise360(parsedMetar.wind.degrees - magvar));

          values.windEntry = \`\${windDirection.toFixed(0).padStart(3, '0')}/\${parsedMetar.wind.speed_kts}\`;
          values.selectedRunwayIndex = runwayIndex;
          values.runwayHeading = newRunway.magneticBearing;
          values.runwayLength = newRunway.length;
          values.slope = -Math.tan(newRunway.gradient * Avionics.Utils.DEG2RAD) * 100;
          values.elevation = newRunway.elevation;
        } else {
          toast.error('Could not find OFP runway!');
        }
      } catch (e) {
        toast.error(e);
      }

      dispatch(setLandingValues(values));
    } catch (_err) {
`, `    if (!isValidIcao(arrivingAirport)) {
      toast.error('OFP airport is invalid');
      return;
    }

    let runways: typeof availableRunways;
    let magvar: number;
    try {
      runways = await getRunways(arrivingAirport);
      magvar = await getAirportMagVar(arrivingAirport);
    } catch (_err) {
      toast.error('Could not fetch airport');
      return;
    }

    const runwayIndex = runways.findIndex((r) => r.ident === arrivingRunway);
    const landingHeading = runways[runwayIndex]?.magneticBearing;
    if (runwayIndex < 0) toast.error('Could not find OFP runway!');
    const landingWeight = Number(weights.estLandingWeight);
    dispatch(
      setLandingValues({
        ...noWeather,
        icao: arrivingAirport,
        availableRunways: runways,
        weight: Math.round(units === 'lbs' ? Units.poundToKilogram(landingWeight) : landingWeight) || undefined,
      }),
    );
    handleRunwayChange(runwayIndex, runways);

    try {
      dispatch(setLandingValues(landingWeather(parseMetar(arrivingMetar), magvar, landingHeading)));
    } catch (_err) {
`],
      ['          onConfirm={() => syncValuesWithApiMetar(arrivingAirport)}\n', '          onConfirm={() => syncValuesWithApiMetar(arrivingAirport, landingHeading)}\n'],
      ['            handleRunwayChange(0);\n', '            handleRunwayChange(0, runways);\n'],
      ['  const handleRunwayChange = (runwayIndex: number | undefined): void => {\n',
        '  const handleRunwayChange = (runwayIndex: number | undefined, runways = availableRunways): void => {\n'],
      ['runwayIndex >= 0 ? availableRunways[runwayIndex] : undefined;', 'runwayIndex >= 0 ? runways[runwayIndex] : undefined;'],
      ['        runwayBearing: undefined,\n', '        runwayHeading: undefined,\n'],
      ['        runwaySlope: undefined,\n', '        slope: undefined,\n'],
      ['  const handleWeightChange = (value: string): void => {\n', '  const handleWeightChange = (value: string): void => {\n    clearResult();\n'],
      ["min={weightUnit === 'kg' ? 41000 : 90389}", "min={weightUnit === 'kg' ? LANDING_WEIGHT.min : Units.kilogramToPound(LANDING_WEIGHT.min)}"],
      ["max={weightUnit === 'kg' ? 100000 : 220462}", "max={weightUnit === 'kg' ? LANDING_WEIGHT.max : Units.kilogramToPound(LANDING_WEIGHT.max)}"],
      [`                      onChange={(newValue: 'hPa' | 'inHg') => setPressureUnit(newValue)}
                    />
                  </div>
                </Label>
`, `                      onChange={(newValue: 'hPa' | 'inHg') => setPressureUnit(newValue)}
                    />
                  </div>
                </Label>
                <p className="pt-2 text-base text-theme-unselected">{t('XP.Landing.Note')}</p>
`],
      /* the A380's autobrake has LO, 2, 3 and HI */
      [`        runwayVisualizationLabels: [
          {
            label: 'LOW',
            distance: landingDistances.lowAutobrakeDist,
            type: LabelType.Main,
          },
          {
            label: 'MED',
            distance: landingDistances.mediumAutobrakeDist,
            type: LabelType.Main,
          },
          {
            label: 'MAX',
            distance: landingDistances.maxAutobrakeDist,
            type: LabelType.Main,
          },
        ],
`, `        runwayVisualizationLabels: runwayMarks(landingDistances).map((mark) => ({ ...mark, type: LabelType.Main })),
`],
      ["              label={t('Performance.Landing.Medium')}\n", "              label={t('XP.Landing.AutoBrake3')}\n"],
      ["              label={t('Performance.Landing.Low')}\n", "              label={t('XP.Landing.AutoBrakeLo')}\n"],
    ],
    /* the marks have lost their line and background to a missing space, the runway its near end below a red overrun;
     * five-digit distances in feet stay on one line */
    [`${EFB}/Performance/Widgets/RunwayVisualizationWidget.tsx`]: [
      ["bg-current${isLabelOverDistance(label) ? 'text-white'", "bg-current ${isLabelOverDistance(label) ? 'text-white'"],
      ["text-center font-bold text-current${", "whitespace-nowrap text-center font-bold text-current ${"],
      ['<div className="relative h-full w-44 shrink-0 bg-black">', '<div className="relative h-full w-44 bg-black">'],
    ],
    [`${EFB}/Performance/Widgets/TemperatureCorrectionWidget.tsx`]: [
      ['setFieldElevation(Math.round(airport.altitude / 0.3048))', 'setFieldElevation(Number.isFinite(airport.altitude) ? Math.round(airport.altitude / 0.3048) : undefined)'],
      [`    let temperature: number | undefined = parseInt(input);

    if (Number.isNaN(temperature)) {
      temperature = undefined;
    }
`, `    let temperature: number | undefined = parseFloat(input);

    if (Number.isNaN(temperature)) {
      temperature = undefined;
    } else if (temperatureUnit === 'F') {
      temperature = Units.fahrenheitToCelsius(temperature);
    }
`],
      [`    const parsedMetar: MetarParserType = parseMetar(ofpArrivingMetar);
    try {
      const airport = await getAirport(ofpArrivingAirport);
      dispatch(setIcao(ofpArrivingAirport));
      dispatch(setFieldElevation(airport.altitude));
      dispatch(setTemperature(parsedMetar.temperature.celsius));
    } catch (e) {
      toast.error(e);
      dispatch(setFieldElevation(undefined));
    }
`, `    dispatch(setIcao(ofpArrivingAirport));
    try {
      const airport = await getAirport(ofpArrivingAirport);
      dispatch(setFieldElevation(Number.isFinite(airport.altitude) ? Math.round(airport.altitude / 0.3048) : undefined));
    } catch (_err) {
      toast.error('Could not fetch airport');
      dispatch(setFieldElevation(undefined));
    }
    try {
      dispatch(setTemperature(parseMetar(ofpArrivingMetar).temperature.celsius));
    } catch (_err) {
      toast.error(t('Performance.Landing.MetarErrorDialogTitle'));
      dispatch(setTemperature(undefined));
    }
`],
    ],
    /* a number beyond the field's limits: the pages calculate with the corrected number that is shown */
    [`${EFB}/UtilComponents/Form/SimpleInput/SimpleInput.tsx`]: [
      ['      props.onBlur?.(constrainedValue);\n',
        '      if (constrainedValue !== value) props.onChange?.(constrainedValue);\n      props.onBlur?.(constrainedValue);\n'],
    ],
    /* without a distance, vertical speed or angle there is no result; it was "-90 degrees" */
    [`${EFB}/TODCalculator/Result/Result.tsx`]: [
      ['  if (!inputDataValid && !validCalculations.length) return null;\n',
        '  if (!calculationInput || (!inputDataValid && !validCalculations.length)) return null;\n'],
    ],
  },
  texts: {
    'XP.Landing.AutoBrake3': 'AUTO BRK 3',
    'XP.Landing.AutoBrakeLo': 'AUTO BRK LO',
    'XP.Landing.Note': 'Estimated distances, with a margin of 15 %. No landing data is published for the A380.',
  },
};
