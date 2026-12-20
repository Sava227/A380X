/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380 weight and balance (a380x_wb.h). Arms in feet about FBW's datum, + forward. */
#include "a380x_wb.h"
#include <math.h>

#define LEMAC_FT 21.09
#define MAC_FT 40.35
#define OEW_ARM_FT 6.47        /* FBW LOADSHEET operating_empty_position */

/* FlyByWire's passenger stations (payload/mod.rs); the lettered stations of a section share its arm:
 * MAIN FWD 56 seats, MAIN MID 1 132, MAIN MID 2 124, MAIN AFT 82, UPPER FWD 14, UPPER MID 58, UPPER AFT 18. */
static const double CABIN_ARM[A380X_WB_CABINS] = {75.7, 30.6, -11.1, -46.9, 60.8, 11.7, -29.3};
static const double HOLD_ARM[A380X_WB_HOLDS] = {67.4, -18.5, -52.9};   /* CARGO_FWD / AFT / BULK */

/* X-Plane tank z (feet, + aft) of the installed ACF (acf/_tank_xyz/N,2), mapped onto FBW's frame by two
 * points that exist in both: the wing tanks' centroid when full (ACF ratios: z 96.72; FBW tanks 1..10 by
 * capacity: x 9.05) and the trim tank (z 201.0; FBW tank 11: x -87.14).
 * shortcut: constants of this ACF's tank layout; read acf_tank_Z at run time if the ACF tanks ever change. */
static const double TANK_Z_FT[A380X_WB_TANKS] = {83.99, 115.29, 95.01, 95.01, 115.29, 133.0, 133.0, 201.0, 96.72};
static double tank_arm(double z) { return 9.052 + (z - 96.72) * (-87.14 - 9.052) / (201.0 - 96.72); }

static double fin(double v) { return isfinite(v) && v > 0.0 ? v : 0.0; }

double a380x_wb_pct_mac(double arm_ft) { return -100.0 * (arm_ft - LEMAC_FT) / MAC_FT; }

void a380x_wb_compute(const A380XWbIn *in, A380XWbOut *out)
{
    double m = fin(in->oew_kg), mom = m * OEW_ARM_FT, seat_kg = fin(in->pax_kg), fuel = 0.0;
    int i;
    for (i = 0; i < A380X_WB_CABINS; ++i) {
        double n = in->pax[i] > 0 ? in->pax[i] : 0;
        m += n * seat_kg; mom += n * seat_kg * CABIN_ARM[i];
    }
    for (i = 0; i < A380X_WB_HOLDS; ++i) { m += fin(in->cargo_kg[i]); mom += fin(in->cargo_kg[i]) * HOLD_ARM[i]; }
    out->zfw_kg = m;
    out->zfw_cg_pct = m > 0 ? a380x_wb_pct_mac(mom / m) : NAN;
    for (i = 0; i < A380X_WB_TANKS; ++i) { fuel += fin(in->fuel_kg[i]); mom += fin(in->fuel_kg[i]) * tank_arm(TANK_Z_FT[i]); }
    out->gw_kg = m + fuel;
    out->gw_cg_pct = out->gw_kg > 0 ? a380x_wb_pct_mac(mom / out->gw_kg) : NAN;
}

double a380x_wb_ths_deg(double cg)
{
    if (!isfinite(cg)) return NAN;
    if (cg < 29.0) return 5.8;
    if (cg <= 34.5) return 5.8 - ((cg - 29.0) * 56.0) / 275.0;
    if (cg <= 43.0) return 4.68 - ((cg - 34.5) * 243.0) / 425.0;
    return -0.18;
}
