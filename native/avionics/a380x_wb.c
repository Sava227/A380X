/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380 weight and balance (a380x_wb.h). Arms in feet about FBW's datum, + forward. */
#include "a380x_wb.h"
#include <math.h>

#define LEMAC_FT 21.09
#define MAC_FT 40.35
#define OEW_ARM_FT 6.47        /* FBW LOADSHEET operating_empty_position */
#define BAG_KG 20.0            /* of the flyPad's 104 kg per passenger: 84 kg in the seat (FBW per_pax_weight) */

/* Cabin classes over FBW's stations (seat-weighted arms):
 * F 14 = PAX_UPPER_FWD 60.8; J 76 = UPPER_MID 58 @ 11.7 + UPPER_AFT 18 @ -29.3;
 * W 56 = MAIN_FWD 56 @ 75.7; Y 338 = MAIN_MID_1 132 @ 30.6 + MAIN_MID_2 124 @ -11.1 + MAIN_AFT 82 @ -46.9. */
static const double CLASS_ARM[A380X_WB_CLASSES] = {
    60.8, (58 * 11.7 + 18 * -29.3) / 76.0, 75.7, (132 * 30.6 + 124 * -11.1 + 82 * -46.9) / 338.0};
static const double HOLD_ARM[A380X_WB_HOLDS] = {67.4, -18.5, -52.9};   /* CARGO_FWD / AFT / BULK */
static const double HOLD_MAX_KG[2] = {28577.0, 20310.0};              /* bags over FWD / AFT by size */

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
    double m = fin(in->oew_kg), mom = m * OEW_ARM_FT, bags = 0.0, seat_kg, fuel = 0.0;
    int i;
    seat_kg = fin(in->pax_kg) > BAG_KG ? in->pax_kg - BAG_KG : fin(in->pax_kg);
    for (i = 0; i < A380X_WB_CLASSES; ++i) {
        double n = in->pax[i] > 0 ? in->pax[i] : 0;
        m += n * seat_kg; mom += n * seat_kg * CLASS_ARM[i];
        bags += n * (fin(in->pax_kg) - seat_kg);
    }
    for (i = 0; i < 2; ++i) {
        double b = bags * HOLD_MAX_KG[i] / (HOLD_MAX_KG[0] + HOLD_MAX_KG[1]);
        m += b; mom += b * HOLD_ARM[i];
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
