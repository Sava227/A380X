/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A380 weight and balance: ZFW / GW and their CG in %MAC, and the take-off THS for a CG.
 * The FlyByWire A380 loadsheet model (fbw-a380x a380_systems airframe/mod.rs, payload/mod.rs,
 * fuel/mod.rs; shared PitchTrimUtils.ts): moments about FBW's fore/aft datum (feet, + forward),
 * %MAC = -100 (x - LEMAC) / MAC. Pure C, no XPLM.
 */
#ifndef A380X_WB_H
#define A380X_WB_H

#ifdef __cplusplus
extern "C" {
#endif

#define A380X_WB_CABINS 7    /* FlyByWire's cabin sections: MAIN FWD, MAIN MID 1, MAIN MID 2, MAIN AFT, UPPER FWD, UPPER MID, UPPER AFT */
#define A380X_WB_HOLDS 3     /* FWD, AFT, BULK */
#define A380X_WB_TANKS 9     /* X-Plane fuel tanks of the installed ACF */

typedef struct {
    double oew_kg;                     /* empty aircraft (X-Plane acf_m_empty) */
    int pax[A380X_WB_CABINS];          /* passengers per cabin section */
    double pax_kg;                     /* per passenger in the seat (FlyByWire: 84 kg) */
    double cargo_kg[A380X_WB_HOLDS];   /* per hold, baggage included */
    double fuel_kg[A380X_WB_TANKS];    /* X-Plane m_fuel[] */
} A380XWbIn;

typedef struct {
    double zfw_kg, zfw_cg_pct;         /* zero fuel weight and its CG, %MAC */
    double gw_kg, gw_cg_pct;           /* with the fuel */
} A380XWbOut;

void a380x_wb_compute(const A380XWbIn *in, A380XWbOut *out);
/* FBW PitchTrimUtils.cgToPitchTrim: THS degrees for a take-off CG (+ nose up). */
double a380x_wb_ths_deg(double cg_pct);
/* %MAC of an arm in FBW's frame (feet, + forward). */
double a380x_wb_pct_mac(double arm_ft);

#ifdef __cplusplus
}
#endif
#endif
