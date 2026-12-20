/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A380 take-off speeds (the company T.O data of MFD PERF T.O, CPNY T.O REQUEST).
 * No certified A380 take-off data is public (FBW has no A380 calculator; SimBrief's TLR is empty
 * for the A380), so this is the certification method on FBW's A380 stall data, not an AFM:
 *   VS1g  = FBW VLS (CONF 1+F/2/3, CG, mass) / 1.23              (a380x_fms_speeds.c)
 *   V2    = max(1.13 VS1g, 1.10 VMCA)                            CS/FAR 25.107
 *   VR    = max(V2 - 10 kt, 1.05 VMCA)
 *   V1    = balanced field: accelerate-stop = continued take-off with one engine out (25.109 / 25.113),
 *           within [VMCG, VR]
 * Field lengths from thrust, weight, rolling friction, density altitude, wind (50 % headwind /
 * 150 % tailwind, 25.105), slope and a dry / wet stop. Pure C, no XPLM. docs/TAKEOFF_PERF.md.
 */
#ifndef A380X_TOPERF_H
#define A380X_TOPERF_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double tow_kg;
    double cg_pct;          /* take-off CG %MAC; NAN: 35 */
    double rwy_length_m;    /* TORA = TODA = ASDA (no clearway / stopway data in the navdata) */
    double elevation_ft;
    double slope_pct;       /* + uphill; NAN 0 */
    double oat_c;           /* NAN: ISA */
    double qnh_hpa;         /* NAN: 1013.25 */
    double headwind_kt;     /* along the runway, - tailwind */
    int wet;
    int conf;               /* FMS T.O FLAPS 1 (= CONF 1+F) .. 3; 0: the lowest that fits the runway */
} A380XToIn;

typedef struct {
    int ok;                 /* the runway is long enough */
    int conf;               /* 1..3 */
    int v1, vr, v2;         /* kt CAS */
    double required_m;      /* max(ASD, OEI TOD, 1.15 AEO TOD) at V1 */
    double ths_for_pct;     /* the take-off CG (THS FOR) */
    double ths_deg;         /* THS setting for it, + nose up (FBW PitchTrimUtils) */
} A380XToOut;

/* 1: speeds computed (ok says whether the runway suffices); 0: invalid input. */
int a380x_toperf_compute(const A380XToIn *in, A380XToOut *out);

/* Reduced thrust (FLEX, FAA AC 25-13): the highest assumed temperature, whole degC, at which the aircraft still has
 *   - the runway (required_m <= rwy_length_m, FLAPS of *out),
 *   - the second-segment gradient of a four-engined aircraft with one engine out, 3.0 % (25.121(b)),
 *   - at least 75 % of the full take-off thrust.
 * thrust_ratio(ctx, degC): thrust at that FLEX temperature / full take-off thrust of the day, NAN when it has none.
 * 0: no FLEX (TOGA). Otherwise *out gets the V speeds and required_m of the reduced thrust; VMCA / VMCG stay those of
 * full thrust (TOGA may be selected at any time). */
int a380x_toperf_flex(const A380XToIn *in, A380XToOut *out, double (*thrust_ratio)(void *ctx, int flex_c), void *ctx);

#ifdef __cplusplus
}
#endif
#endif
