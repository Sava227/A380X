# flyPad landing distances

**flyPad → Performance → Landing** shows the landing distances of the A380 for maximum manual braking, AUTO BRK 3 and
AUTO BRK LO. FlyByWire's flyPad has the page, but its calculator holds the A320's handbook tables only, and its A380X
leaves it out. Airbus publishes no such tables for the A380, so this aircraft computes the distances
(`native/avionics/xp-kit-flypad/src/landing.ts`). They are estimates for the simulator and the page says so.

## Method

1. **Air distance**: 7 s at the approach ground speed from 50 ft to touchdown; 4 s more for an autoland, 3 s more for
   the overweight procedure (soft touchdown).
2. **Touchdown** at 96 % of the approach speed. The approach speed counts as VLS at least (FlyByWire's A380 table).
3. **Braking** to a standstill: the smaller of what the mode asks for and what the runway allows.

   | Mode | Deceleration | From |
   | --- | --- | --- |
   | Maximum manual | all the runway allows | 1 s after touchdown |
   | AUTO BRK 3 | 3.0 m/s² | 2.5 s |
   | AUTO BRK LO | 2.0 m/s² | 2.5 s |

   | Runway condition | Dry (6) | Good (5) | Good-Medium (4) | Medium (3) | Medium-Poor (2) | Poor (1) |
   | --- | --- | --- | --- | --- | --- | --- |
   | m/s² | 3.0 | 2.0 | 1.75 | 1.5 | 1.25 | 1.0 |

   Dry and Good are the values of the DRY and WET stop lines on the ND (`a380x_xwb_btv.h`), the autobrake's are those of
   `a380x_autobrake.h`. The reversers add 124 kN from 5 s after touchdown down to 70 kt. With the overweight procedure
   manual braking is as gentle as AUTO BRK LO.
4. **Corrections**: true airspeed from QNH, elevation and temperature; 150 % of a tail wind; a downhill slope. Head wind,
   uphill slope and dense air give no credit, as in FlyByWire's calculator. A variable wind counts as a tail wind.
5. **Margin**: 15 % on every distance, as in FlyByWire's calculator.

The runway length on the page is the landing distance available: X-Plane's runway length from the displaced threshold.

## Checks

`node tools/flypad_landing_check.mjs <folder with fbw and node_modules>` runs the same method with A320 data against
FlyByWire's A320 calculator. The grip of each runway condition is set once, from its reference case (68 t, CONF FULL, VLS,
sea level, calm, maximum manual braking). Differences in %, all six runway conditions and three modes:

| Case | Difference |
| --- | --- |
| Reference, medium and low autobrake | -4 to +2 |
| CONF 3 | -7 to 0 |
| VLS + 10 kt | -4 to +5 |
| 5000 ft, ISA + 20 | -14 to -3 |
| Tail wind 10 kt | -11 to 0 |
| Reversers | -2 to +1, Poor +10 |
| Slope -1 % | -8 to 0 |
| Autoland | -4 to +1 |
| 55 t | -18 to -8 |
| 78 t (above the maximum landing weight) | -26 to -7 |
| Overweight procedure, 70 t | -21 to 0 |

Most differences are inside the margin of 15 %. The handbook is more careful than this method at low weights and above the
maximum landing weight: keep more runway in hand there.

A380, 386 t, CONF FULL, 143 kt, sea level, calm, without the margin: 1418 m on a dry and 1834 m on a wet runway. The
ND's lines for the same approach are at 1300 m and 1720 m; they have no reaction time and a shorter flare.
