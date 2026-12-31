/* SPDX-License-Identifier: GPL-3.0-or-later
 * Where the main wheels touched the runway, to scale, for src/pages/FlightReport.tsx: the first part of the runway from above
 * with its markings, and the runway from behind, where a metre beside the centre line can be seen. */
import React from 'react';
import { Units } from '@flybywiresim/fbw-sdk-react';
import { t } from '@efb/Localization/translation';

type Point = [number, number];
const polygon = (points: Point[]): string => points.map((p) => p.join(',')).join(' ');
const both = (half: Point[]): Point[] => [...half, ...[...half].reverse().map(([x, y]): Point => [x, -y])];

/* The aircraft in metres from its main wheels: x towards the nose, y to the right */
const FUSELAGE = polygon(both([[35.1, 0], [34.7, 0.9], [33.7, 1.7], [32, 2.4], [29.5, 3.1], [26, 3.5], [22, 3.6], [-13, 3.6], [-20, 3.1], [-27, 2.1], [-33, 1], [-37, 0.4]]));
const WING: Point[] = [[14.5, 3], [11.5, 4.6], [-12.4, 39.1], [-14, 39.9], [-15.6, 39.6], [-10.4, 14.8], [-9.6, 9], [-11.8, 3]];
const TAILPLANE: Point[] = [[-24.6, 2], [-33.4, 14.8], [-35, 15.2], [-35.8, 15], [-34.4, 1]];
const ENGINES: Point[] = [[7.2, 14.9], [-0.4, 25.7]];

const FromAbove: React.FC = () => (
  <g className="fill-current text-theme-highlight" stroke="black" strokeWidth={0.4} strokeLinejoin="round">
    {[1, -1].map((side) => (
      <g key={side} transform={`scale(1 ${side})`}>
        {ENGINES.map(([x, y]) => <rect key={y} x={x - 5.4} y={y - 1.8} width={8.8} height={3.6} rx={1.2} />)}
        <polygon points={polygon(WING)} />
        <polygon points={polygon(TAILPLANE)} />
      </g>
    ))}
    <polygon points={FUSELAGE} />
    <line x1={-21} x2={-36} y1={0} y2={0} strokeWidth={0.8} />
  </g>
);

/* The aiming point marking [behind the threshold, length] by the length of the runway: ICAO Annex 14, and the FAA's in the United
 * States, Canada and the Pacific. The touchdown zone markings are left out where it is. */
const aimingPoint = (lda: number, airport: string): Point => {
  if (/^[KPC]/.test(airport) && lda >= 1300) return [311, 46];
  if (lda < 800) return [150, 30];
  if (lda < 1200) return [250, 45];
  return lda < 2400 ? [300, 45] : [400, 60];
};
const ZONE = [150, 300, 450, 600, 750, 900];
const BARS = [3, 3, 2, 2, 1, 1];

interface RunwayProps { runway: string; airport: string; lda: number; width: number; before: number; past: number; side: number }

const W = 1242;
const MIDDLE = 120;

/** The landing goes from left to right. Shown are the first 900 m, or more when the touchdown was behind them. `before`: the
 *  runway in front of a displaced threshold. */
export const RunwayFromAbove: React.FC<RunwayProps> = ({ runway, airport, lda, width, before, past, side }) => {
  const from = Math.min(-60, past - 60);
  const to = Math.max(900, Math.ceil((past + 90) / 150) * 150) + 45;
  const px = W / (to - from);
  const x = (metres: number) => (metres - from) * px;
  const y = MIDDLE + side * px;
  const half = (width / 2) * px;
  const height = MIDDLE + half + 42;
  const start = Math.max(x(-before), -10);
  const end = Math.min(x(lda), W + 10);
  const aim = aimingPoint(lda, airport);
  const stripes = Math.max(2, Math.round(width / 7.5));                       /* on each side of the centre line: 4, 6, 8, 12 or 16 in all */
  const stripe = (half - 2 * px) / stripes;
  const across = px * Math.min(1, width / 45);                                /* on a narrow runway the markings are closer together */
  /* from the approach the letter is read below the number, so it stands nearer to the threshold */
  const name = [runway.replace(/\d/g, ''), runway.replace(/\D/g, '')].filter(Boolean);
  const type = Math.max(16, 22 * px);
  const nameAt = (i: number) => x(45) + 0.9 * type * i;                       /* its left edge */
  const dashes: number[] = [];
  for (let at = nameAt(name.length) + 9 * px; at < Math.min(end, W); at += 50 * px) dashes.push(at);
  const arrows: number[] = [];
  for (let m = -6; m - 45 > Math.max(-before, from - 45); m -= 55) arrows.push(m);
  const step = Units.usingMetric ? 150 : 152.4;                               /* 500 ft */
  const marks: number[] = [];
  for (let m = 0; m <= lda && x(m) < W - 33; m += step) marks.push(m);
  const distance = `${Math.abs(Math.round(Units.metreToUser(past))).toLocaleString('en-US')} ${Units.userLengthSuffixEis2} ${t(past < 0 ? 'XP.Report.BeforeThreshold' : 'XP.Report.BehindThreshold')}`;
  const within = past * px > 360;                                             /* the text has room in its line */

  return (
    <svg width={W} height={height} viewBox={`0 0 ${W} ${height}`} className="text-theme-text">
      <rect x={start} y={MIDDLE - half} width={end - start} height={2 * half} fill="black" stroke="white" strokeWidth={2.5} />
      <g fill="white">
        {before > 0 && <rect x={x(0)} width={Math.max(2.5, 2 * px)} y={MIDDLE - half} height={2 * half} />}
        {arrows.map((m) => <path key={m} d={`M${x(m)} ${MIDDLE}l${-14 * px} ${-5 * px}v${3.8 * px}h${-22 * px}v${2.4 * px}h${22 * px}v${3.8 * px}z`} />)}
        {[...Array(stripes)].map((_, i) => [1, -1].map((sign) => (
          // eslint-disable-next-line react/no-array-index-key
          <rect key={`${i}${sign}`} x={x(6)} width={30 * px} y={MIDDLE + sign * (i + 0.7) * stripe - (sign < 0 ? stripe * 0.5 : 0)} height={stripe * 0.5} />
        )))}
        {name.map((text, i) => <text key={text} transform={`translate(${nameAt(i)} ${MIDDLE}) rotate(90)`} textAnchor="middle" fontSize={type} fontWeight="bold">{text}</text>)}
        {dashes.map((at) => <rect key={at} x={at} width={30 * px} y={MIDDLE - 1.2} height={2.4} />)}
        {ZONE.map((m, i) => (Math.abs(m - aim[0]) > 60 && m + 150 < lda) && [1, -1].map((sign) => [...Array(BARS[i])].map((_, bar) => (
          // eslint-disable-next-line react/no-array-index-key
          <rect key={`${m}${sign}${bar}`} x={x(m)} width={22.5 * px} y={MIDDLE + (sign * (9.5 + bar * 3.3) - 1.1) * across} height={2 * across} />
        ))))}
        {[1, -1].map((sign) => <rect key={sign} x={x(aim[0])} width={aim[1] * px} y={MIDDLE + (sign * 13 - 3.5) * across} height={7 * across} />)}
      </g>
      {marks.map((m, i) => (
        <g key={m} className="fill-current stroke-current">
          <line x1={x(m)} x2={x(m)} y1={MIDDLE + half + 6} y2={MIDDLE + half + (i % 2 ? 12 : 18)} strokeWidth={2} />
          {i % 2 === 0 && <text x={x(m)} y={MIDDLE + half + 37} textAnchor="middle" fontSize={18} stroke="none">{`${Math.round(Units.metreToUser(m)).toLocaleString('en-US')} ${Units.userLengthSuffixEis2}`}</text>}
        </g>
      ))}
      <g transform={`translate(${x(past)} ${y}) scale(${px})`}><FromAbove /></g>
      <g className="stroke-current text-theme-highlight" strokeWidth={2} fill="none">
        <path d={`M${x(0)} ${MIDDLE - half - 4}V8M${x(past)} ${y}V8M${x(0)} 16H${x(past)}`} />
        {past * px > 40 && <path d={`M${x(0) + 10} 11l-9 5l9 5M${x(past) - 10} 11l9 5l-9 5`} />}
      </g>
      <circle cx={x(past)} cy={y} r={5} fill="white" stroke="black" strokeWidth={1.5} />
      <text
        x={within ? x(past / 2) : x(Math.max(past, 0)) + 12}
        y={23}
        textAnchor={within ? 'middle' : 'start'}
        className="fill-current stroke-theme-body text-theme-highlight"
        strokeWidth={16}
        strokeLinejoin="round"
        paintOrder="stroke"
        fontSize={20}
        fontWeight="bold"
      >
        {distance}
      </text>
    </svg>
  );
};

/* From behind, in metres: x to the right, y down from the ground */
const HALF_WING: Point[] = [[2, -4], [14, -5], [39.8, -9.5], [39.9, -9.9], [14, -6.6], [3, -6.4]];
const HALF_TAILPLANE: Point[] = [[1, -8.7], [15.2, -10.8], [15.2, -11.1], [1, -9.9]];

export const RunwayFromBehind: React.FC<{ width: number; side: number; bank: number }> = ({ width, side, bank }) => {
  const px = 424 / Math.max(84, 2 * (Math.abs(side) + 41));
  return (
    <svg width={424} height={170} viewBox="0 0 424 170" className="text-theme-text">
      <g transform={`translate(212 150) scale(${px})`}>
        <rect x={-width / 2} y={0} width={width} height={3} fill="black" stroke="white" strokeWidth={0.5} />
        <rect x={-0.45} y={0} width={0.9} height={3} fill="white" />
        <line x1={0} x2={0} y1={0} y2={-29} className="stroke-current" strokeWidth={0.5} strokeDasharray="1.6 1.2" />
        <g transform={`translate(${side} 0) rotate(${bank})`} className="fill-current text-theme-highlight" stroke="black" strokeWidth={0.2}>
          {[1, -1].map((sign) => (
            <g key={sign} transform={`scale(${sign} 1)`}>
              <rect x={5.6} y={-6} width={1.2} height={5} />
              <rect x={2.2} y={-5} width={1} height={4} />
              <rect x={5.2} y={-1.5} width={2} height={1.5} rx={0.4} />
              <rect x={1.9} y={-1.5} width={1.6} height={1.5} rx={0.4} />
              <polygon points={polygon(HALF_WING)} />
              <circle cx={14.9} cy={-3.9} r={1.8} />
              <circle cx={25.7} cy={-5.6} r={1.8} />
              <polygon points={polygon(HALF_TAILPLANE)} />
            </g>
          ))}
          <polygon points="-0.6,-9.5 -0.3,-24.1 0.3,-24.1 0.6,-9.5" />
          <ellipse cx={0} cy={-6.3} rx={3.6} ry={4.2} />
        </g>
      </g>
    </svg>
  );
};
