/* SPDX-License-Identifier: GPL-3.0-or-later
 * Weight and balance (a380x_wb.c) and the take-off speed calculator (a380x_toperf.c). */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "a380x_toperf.h"
#include "a380x_wb.h"

static int failures, checks;
#define CHECK(c, ...) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static A380XToIn base(double tow_kg, int conf)
{
    A380XToIn in = {tow_kg, 36.0, 99999.0, 0.0, 0.0, NAN, NAN, 0.0, 0, conf};
    return in;
}

static void test_wb(void)
{
    A380XWbIn in = {277000.0, {0}, 84.0, {0}, {0}};
    A380XWbOut o;
    static const double ratio[9] = {0.3, 0.078, 0.22, 0.22, 0.078, 0.023, 0.023, 0.058, 0};
    double zfwcg_empty, aft;
    int i;
    a380x_wb_compute(&in, &o);
    CHECK(fabs(o.zfw_cg_pct - 36.23) < 0.01 && o.zfw_kg == 277000.0 && o.gw_kg == o.zfw_kg, "empty: FBW OEW at 36.2 %%MAC (%.2f)", o.zfw_cg_pct);
    zfwcg_empty = o.zfw_cg_pct;
    in.pax[0] = 56; in.pax[1] = 132; in.pax[2] = 124; in.pax[3] = 82; in.pax[4] = 14; in.pax[5] = 58; in.pax[6] = 18;
    /* 484 bags of 20 kg over the FWD / AFT holds by their size, and 16 500 kg of freight */
    in.cargo_kg[0] = 10000 + 9680.0 * 28577 / 48887; in.cargo_kg[1] = 6000 + 9680.0 * 20310 / 48887; in.cargo_kg[2] = 500;
    a380x_wb_compute(&in, &o);
    CHECK(fabs(o.zfw_kg - (277000.0 + 484 * 104.0 + 16500.0)) < 1e-6, "ZFW sums: %.0f", o.zfw_kg);
    CHECK(o.zfw_cg_pct > 23.0 && o.zfw_cg_pct < zfwcg_empty, "full cabin moves the ZFW CG forward, inside 23..48: %.2f", o.zfw_cg_pct);
    for (i = 0; i < 9; ++i) in.fuel_kg[i] = ratio[i] * 200000.0;
    a380x_wb_compute(&in, &o);
    CHECK(fabs(o.gw_kg - o.zfw_kg - 200000.0) < 1e-6 && o.gw_cg_pct > 29.0 && o.gw_cg_pct < 43.0, "GW CG with fuel in the T.O range: %.2f", o.gw_cg_pct);
    aft = o.gw_cg_pct;
    in.fuel_kg[7] += 10000.0;   /* trim tank (THS) */
    a380x_wb_compute(&in, &o);
    CHECK(o.gw_cg_pct > aft, "trim tank fuel moves the CG aft: %.2f > %.2f", o.gw_cg_pct, aft);
    memset(in.pax, 0, sizeof(in.pax)); in.pax[1] = 100;
    in.cargo_kg[0] = 0; in.cargo_kg[1] = 20000; in.cargo_kg[2] = 2500;
    a380x_wb_compute(&in, &o);
    CHECK(o.zfw_cg_pct > zfwcg_empty, "aft cargo moves the ZFW CG aft: %.2f", o.zfw_cg_pct);
}

static void test_ths(void)
{
    CHECK(a380x_wb_ths_deg(25.0) == 5.8 && a380x_wb_ths_deg(29.0) == 5.8, "THS nose-up limit");
    CHECK(fabs(a380x_wb_ths_deg(34.5) - 4.68) < 1e-9 && fabs(a380x_wb_ths_deg(43.0) + 0.18) < 1e-9, "FBW break points");
    CHECK(a380x_wb_ths_deg(50.0) == -0.18 && isnan(a380x_wb_ths_deg(NAN)), "aft limit, no CG");
    CHECK(a380x_wb_ths_deg(38.0) < a380x_wb_ths_deg(32.0), "aft CG needs less nose-up trim");
}

static void test_speeds(void)
{
    A380XToIn in = base(500e3, 2);
    A380XToOut o, w;
    CHECK(a380x_toperf_compute(&in, &o), "computes");
    /* line figure: 500 t, VR 140 / V2 150 (V1 130 on that runway) */
    CHECK(o.v2 == 150 && o.vr == 140 && o.v1 >= 128 && o.v1 <= 140 && o.ok, "500 t CONF 2: %d/%d/%d", o.v1, o.vr, o.v2);
    in = base(575e3, 2);
    a380x_toperf_compute(&in, &o);
    CHECK(o.required_m > 2700 && o.required_m < 3200, "MTOW ISA SL field length ~3000 m: %.0f", o.required_m);
    CHECK(o.v1 <= o.vr && o.vr <= o.v2, "V1 <= VR <= V2: %d/%d/%d", o.v1, o.vr, o.v2);
    in = base(300e3, 1);
    a380x_toperf_compute(&in, &o);
    CHECK(o.v2 >= 136 && o.vr >= 130, "light: VMCA floors (V2 >= 1.10 VMCA, VR >= 1.05 VMCA): %d/%d", o.vr, o.v2);
    /* wet runway lowers V1 (stop is longer) */
    in = base(500e3, 2); in.wet = 1;
    a380x_toperf_compute(&in, &w);
    in.wet = 0; a380x_toperf_compute(&in, &o);
    /* (here the factored all-engine distance limits, so the field length need not grow) */
    CHECK(w.v1 < o.v1 && w.required_m >= o.required_m, "wet: V1 %d < %d", w.v1, o.v1);
    /* tailwind lengthens the run, headwind shortens it */
    in.headwind_kt = -10; a380x_toperf_compute(&in, &w);
    CHECK(w.required_m > o.required_m, "tailwind needs more runway");
    in.headwind_kt = 20; a380x_toperf_compute(&in, &w);
    CHECK(w.required_m < o.required_m, "headwind needs less runway");
    /* hot and high needs more runway, same CAS speeds */
    in = base(500e3, 2); in.elevation_ft = 5000; in.oat_c = 35;
    a380x_toperf_compute(&in, &w);
    CHECK(w.required_m > o.required_m * 1.2 && w.v2 == o.v2, "hot/high: %.0f m", w.required_m);
}

static void test_flaps_choice(void)
{
    A380XToIn in = base(500e3, 0);
    A380XToOut o;
    in.rwy_length_m = 4000;
    a380x_toperf_compute(&in, &o);
    CHECK(o.conf == 1 && o.ok, "long runway: CONF 1+F");
    in.rwy_length_m = 2350;
    a380x_toperf_compute(&in, &o);
    CHECK(o.conf >= 2 && o.ok, "shorter runway: more flaps (%d)", o.conf);
    in.rwy_length_m = 1500;
    a380x_toperf_compute(&in, &o);
    CHECK(o.conf == 3 && !o.ok, "too short: CONF 3, not ok");
    in.tow_kg = 50e3;
    CHECK(!a380x_toperf_compute(&in, &o), "invalid weight refused");
    in = base(500e3, 0); in.cg_pct = 38.0;
    a380x_toperf_compute(&in, &o);
    CHECK(o.ths_for_pct == 38.0 && fabs(o.ths_deg - a380x_wb_ths_deg(38.0)) < 1e-9, "THS FOR = T.O CG, THS from FBW's table");
}

/* FLEX table of the A380X FADEC (a380x_ewd_fadec_flex_n1) through X-Plane's engine, ISA sea level. */
static double flex_ratio(void *ctx, int t)
{
    static const double T[] = {45, 50, 55, 60, 65, 70, 75, 80}, R[] = {.993, .950, .909, .849, .792, .737, .684, .632};
    int k;
    if (ctx) ++*(int *)ctx;
    if (t <= 45) return t < 30 ? NAN : 1.0;
    for (k = 1; k < 8; ++k) if (t <= T[k]) return R[k-1] + (R[k] - R[k-1]) * (t - T[k-1]) / (T[k] - T[k-1]);
    return 0.5;
}

static void test_flex(void)
{
    A380XToIn in = base(400e3, 2);
    A380XToOut full, o;
    int f, g, calls = 0;
    in.oat_c = 15; in.rwy_length_m = 4000;
    a380x_toperf_compute(&in, &o);
    f = a380x_toperf_flex(&in, &o, flex_ratio, &calls);
    CHECK(f == 68 && calls > 0, "400 t on 4000 m: the 25 %% limit (0.759 at 68 C, 0.748 at 69 C) gives FLEX %d", f);
    in.tow_kg = 480e3;
    a380x_toperf_compute(&in, &full); o = full;
    f = a380x_toperf_flex(&in, &o, flex_ratio, NULL);
    CHECK(f == 67, "480 t on 4000 m: 3 %% second-segment gradient needs 0.765 of the thrust: FLEX %d", f);
    CHECK(o.ok && o.required_m > full.required_m && o.required_m <= 4000 && o.vr == full.vr && o.v2 == full.v2 && o.conf == 2, "needs %.0f m (full thrust %.0f)", o.required_m, full.required_m);
    CHECK(o.v1 >= full.v1 && o.v1 <= o.vr, "V1 for the reduced thrust: %d (full %d)", o.v1, full.v1);
    in.rwy_length_m = full.required_m + 150; a380x_toperf_compute(&in, &o);
    g = a380x_toperf_flex(&in, &o, flex_ratio, NULL);
    CHECK(g > 0 && g < f && o.required_m <= in.rwy_length_m, "shorter runway: less FLEX (%d)", g);
    in.rwy_length_m = full.required_m + 1; a380x_toperf_compute(&in, &full); o = full;
    CHECK(a380x_toperf_flex(&in, &o, flex_ratio, NULL) == 0 && !memcmp(&o, &full, sizeof(o)), "runway-limited: TOGA, speeds unchanged");
    in = base(575e3, 2); in.oat_c = 15; a380x_toperf_compute(&in, &o);
    g = a380x_toperf_flex(&in, &o, flex_ratio, NULL);
    CHECK(g > 45 && g < f, "575 t: the second segment limits FLEX (%d)", g);
    in = base(480e3, 2); in.rwy_length_m = 900; a380x_toperf_compute(&in, &o);
    CHECK(!o.ok && a380x_toperf_flex(&in, &o, flex_ratio, NULL) == 0, "runway too short: TOGA");
    in = base(480e3, 2); in.oat_c = 70; a380x_toperf_compute(&in, &o);
    CHECK(a380x_toperf_flex(&in, &o, flex_ratio, NULL) == 0, "FLEX must be above the OAT");
}

int main(void)
{
    test_flex();
    test_wb();
    test_ths();
    test_speeds();
    test_flaps_choice();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("Weight & balance + T.O speeds: %d checks passed (FBW loadsheet CG, THS table, certification V-speeds, field length)\n", checks);
    return 0;
}
