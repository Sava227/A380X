/* SPDX-License-Identifier: GPL-3.0-or-later
 * Landing distances of the A380 for FlyByWire's Performance > Landing page (patches/performance.mjs). FlyByWire has the
 * A320's handbook tables only and no A380 landing data is published, so the distance is computed: 7 s from 50 ft to
 * touchdown, touchdown at 96 % of the approach speed, then the brakes. Method and checks: docs/LANDING_PERF.md. */
import {
  LandingFlapsConfig, LandingPerformanceCalculator, LandingRunwayConditions, MathUtils, MetarParserType,
} from '@flybywiresim/fbw-sdk';
import { ApproachConf, SpeedsLookupTables } from '@shared/OperatingSpeeds';

interface Braking { decel: number; from: number }   /* m/s2 asked for, s after touchdown */
export interface LandingData {
  vls: (flaps: LandingFlapsConfig, weight: number) => number;   /* kt */
  grip: Record<LandingRunwayConditions, number>;                /* m/s2, the most the wheel brakes reach */
  reverse: number;                                              /* N, all reversers together */
  manual: Braking;
  medium: Braking;
  low: Braking;
}

/* Grip: what the DRY and WET stop lines on the ND use (a380x_xwb_btv.h); autobrake: a380x_autobrake.h */
export const A380: LandingData = {
  vls: (flaps, weight) => SpeedsLookupTables.getApproachVls(
    flaps === LandingFlapsConfig.Full ? ApproachConf.CONF_FULL : ApproachConf.CONF_3, 43, weight),
  grip: {
    [LandingRunwayConditions.Dry]: 3,
    [LandingRunwayConditions.Good]: 2,
    [LandingRunwayConditions.GoodMedium]: 1.75,
    [LandingRunwayConditions.Medium]: 1.5,
    [LandingRunwayConditions.MediumPoor]: 1.25,
    [LandingRunwayConditions.Poor]: 1,
  },
  reverse: 124000,
  manual: { decel: Infinity, from: 1 },
  medium: { decel: 3, from: 2.5 },   /* AUTO BRK 3 */
  low: { decel: 2, from: 2.5 },      /* AUTO BRK LO */
};
/* kg, the limits of the input field: up to the maximum take-off weight, for a return after take-off */
export const LANDING_WEIGHT = { min: 270000, max: 575000 };

const KNOT = 0.514444;
const GRAVITY = 9.81;
const MARGIN = 1.15;                  /* on every distance, as in FlyByWire's A320 calculator */
const AIR_TIME = 7;                   /* s */
const AUTOLAND_TIME = 4;              /* s more in the flare */
const OVERWEIGHT_TIME = 3;            /* s more for a soft touchdown */
const REVERSE_FROM = 5;               /* s after touchdown, down to 70 kt */
const REVERSE_TO = 70 * KNOT;

export class LandingCalculator implements LandingPerformanceCalculator {
  constructor(private readonly aircraft: LandingData) {}

  calculateLandingDistances(
    weight: number, flaps: LandingFlapsConfig, runwayCondition: LandingRunwayConditions, approachSpeed: number,
    windDirection: number, windMagnitude: number, runwayHeading: number, reverseThrust: boolean, elevation: number,
    temperature: number, slope: number, overweightProcedure: boolean, pressure: number, autoland: boolean,
  ): { maxAutobrakeDist: number; mediumAutobrakeDist: number; lowAutobrakeDist: number } {
    /* true airspeed at the runway; cold or dense air and a head wind give no credit */
    const altitude = elevation + 145442.15 * (1 - (pressure / 1013.25) ** 0.190263);
    const density = ((1 - 6.8756e-6 * altitude) ** 5.2559 * 288.15) / (273.15 + temperature);
    const airspeed = Math.max(approachSpeed, this.aircraft.vls(flaps, weight)) * Math.max(1, density ** -0.5);
    const tailWind = Math.max(0, -windMagnitude * Math.cos((windDirection - runwayHeading) * MathUtils.DEGREES_TO_RADIANS));
    const approach = (airspeed + 1.5 * tailWind) * KNOT;
    const touchdown = (0.96 * airspeed + 1.5 * tailWind) * KNOT;
    const airTime = AIR_TIME + (autoland ? AUTOLAND_TIME : 0) + (overweightProcedure ? OVERWEIGHT_TIME : 0);
    const downhill = (GRAVITY * Math.max(0, -slope)) / 100;
    const reverse = reverseThrust ? this.aircraft.reverse / weight : 0;

    const distance = ({ decel, from }: Braking): number => {
      const step = 0.05;
      let metres = airTime * approach;
      let speed = touchdown;
      for (let time = 0; speed > 0; time += step) {
        metres += speed * step;
        if (time < from) continue;
        const reversing = time >= REVERSE_FROM && speed > REVERSE_TO ? reverse : 0;
        speed -= Math.max(0.1, Math.min(decel, this.aircraft.grip[runwayCondition] + reversing - downhill)) * step;
      }
      return Math.round(MARGIN * metres);
    };
    return {
      /* the overweight procedure spares the brakes: the handbook's distance for it is close to a low autobrake's */
      maxAutobrakeDist: distance(overweightProcedure ? this.aircraft.low : this.aircraft.manual),
      mediumAutobrakeDist: distance(this.aircraft.medium),
      lowAutobrakeDist: distance(this.aircraft.low),
    };
  }
}

/** The marks on the runway picture. Autobrake modes that stop at nearly the same place share one. */
export const runwayMarks = (
  { maxAutobrakeDist, mediumAutobrakeDist, lowAutobrakeDist }: ReturnType<LandingPerformanceCalculator['calculateLandingDistances']>,
): { label: string; distance: number }[] => [
  ...(lowAutobrakeDist - mediumAutobrakeDist < 0.05 * lowAutobrakeDist
    ? [{ label: '3 / LO', distance: lowAutobrakeDist }]
    : [{ label: 'LO', distance: lowAutobrakeDist }, { label: '3', distance: mediumAutobrakeDist }]),
  { label: 'MAX', distance: maxAutobrakeDist },
];

/** The weather fields of the Landing page, before there are any ... */
export const noWeather = {
  windDirection: undefined, windMagnitude: undefined, windEntry: undefined, temperature: undefined, pressure: undefined,
};
/** ... and from a METAR; what the report leaves out (FlyByWire's parser says 0) stays empty. A variable wind (VRB) counts
 * as a tail wind; "24012KT 200V280" has a direction. */
export const landingWeather = (metar: MetarParserType, magneticVariation: number, runwayHeading?: number) => {
  const { wind, temperature, humidity_percent: humidity, barometer } = metar;
  const speed = Math.round(wind.speed_kts);
  const [report] = metar.raw_text.split(/ (?:TEMPO|BECMG|RMK)\b/);   /* not the forecast behind it */
  const variable = /\bVRB\d/.test(report);
  const direction = Math.round(MathUtils.normalise360(wind.degrees - magneticVariation));
  return {
    ...noWeather,
    ...(/\d(KT|MPS|KPH)\b/.test(report) && {
      windDirection: variable ? runwayHeading : direction,
      windMagnitude: variable ? -speed : speed,
      windEntry: variable ? `TL${speed}` : `${String(direction).padStart(3, '0')}/${String(speed).padStart(2, '0')}`,
    }),
    temperature: humidity ? temperature.celsius : undefined,
    pressure: barometer.mb || undefined,
  };
};
