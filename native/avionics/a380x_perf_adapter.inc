/* SPDX-License-Identifier: GPL-3.0-or-later
 * Weight & balance and take-off performance, X-Plane side (docs/TAKEOFF_PERF.md).
 *
 * Every frame: the FBW loadsheet CG (a380x_wb.c) from X-Plane's empty mass and fuel tanks and the flyPad's
 * cabin / hold split (a380x_efb_payload_split). It feeds the FQMS CG of the FMS (F / S speeds, PERF / FUEL
 * pages), the FWS pitch-trim check, the flyPad (a380x/xp12/wb/...) and the SimBrief INSERT* ZFW / ZFWCG.
 * MFD PERF T.O CPNY T.O REQUEST runs the take-off calculator (a380x_toperf.c) on the T.O weight, CG,
 * the plan's departure runway and the weather at the aircraft, and fills V1 / VR / V2, FLAPS and THS FOR.
 *
 * Unity-build include of a380x_avionics.c after a380x_fms_adapter.inc (fmsa_fms, fmsa_nav, fmsa_fpln).
 */
#include "a380x_efb_core.h"   /* A380X_EFB_PAX_KG */
#include "a380x_wb.h"
#include "a380x_toperf.h"
#include "a380x_mfd_page_perf.h"   /* CPNY T.O REQUEST hooks */

enum { PERFR_OEW, PERFR_FUEL, PERFR_OAT, PERFR_QNH, PERFR_WIND_DIR, PERFR_WIND_SPD, PERFR_FRICTION, PERFR_COUNT };
static const char *const perf_raw_names[PERFR_COUNT] = {
    "sim/aircraft/weight/acf_m_empty", "sim/flightmodel/weight/m_fuel", "sim/weather/aircraft/temperature_ambient_deg_c",
    "sim/weather/aircraft/qnh_pas", "sim/weather/aircraft/wind_now_direction_degt", "sim/weather/aircraft/wind_now_speed_msc",
    "sim/weather/region/runway_friction"};
enum { PERFD_ZFW, PERFD_ZFWCG, PERFD_GW, PERFD_GWCG, PERFD_THS, PERFD_FROM_FLYPAD, PERFD_COUNT };
static const char *const perf_out_names[PERFD_COUNT] = {
    "a380x/xp12/wb/zfw_kg", "a380x/xp12/wb/zfw_cg_pct", "a380x/xp12/wb/gw_kg", "a380x/xp12/wb/gw_cg_pct",
    "a380x/xp12/wb/to_ths_deg", "a380x/xp12/wb/split_from_flypad"};
static struct {
    XPLMDataRef raw[PERFR_COUNT], out[PERFD_COUNT];
    int ready, valid, from_flypad;
    A380XWbOut wb;
} perf;

static float perf_get(void *refcon)
{
    int i = (int)(intptr_t)refcon;
    double v = i == PERFD_ZFW ? perf.wb.zfw_kg : i == PERFD_ZFWCG ? perf.wb.zfw_cg_pct : i == PERFD_GW ? perf.wb.gw_kg
             : i == PERFD_GWCG ? perf.wb.gw_cg_pct : i == PERFD_THS ? a380x_wb_ths_deg(perf.wb.gw_cg_pct) : perf.from_flypad;
    return perf.valid && isfinite(v) ? (float)v : 0.0f;
}

static void perf_update(void)
{
    A380XWbIn in;
    float fuel[A380X_WB_TANKS] = {0};
    int i;
    if (!perf.ready) return;
    memset(&in, 0, sizeof(in));
    in.oew_kg = perf.raw[PERFR_OEW] ? XPLMGetDataf(perf.raw[PERFR_OEW]) : 0.0;
    perf.from_flypad = a380x_efb_payload_split(in.pax, &in.pax_kg, in.cargo_kg);
    if (perf.raw[PERFR_FUEL]) XPLMGetDatavf(perf.raw[PERFR_FUEL], fuel, 0, A380X_WB_TANKS);
    for (i = 0; i < A380X_WB_TANKS; ++i) in.fuel_kg[i] = fuel[i];
    a380x_wb_compute(&in, &perf.wb);
    perf.valid = in.oew_kg > 100000.0 && isfinite(perf.wb.gw_cg_pct);
}

/* FQMS GW CG for the FMS / FWS (forward-declared in a380x_fms_adapter.inc). */
static int perf_gw_cg(double *pct)
{
    if (!perf.valid) return 0;
    *pct = perf.wb.gw_cg_pct;
    return 1;
}

/* SimBrief INSERT*: the loaded aircraft's ZFW / ZFWCG (a380x_simbrief_uplink.inc). */
static int perf_zfw(double *kg, double *cg)
{
    if (!perf.valid) return 0;
    *kg = perf.wb.zfw_kg; *cg = round(perf.wb.zfw_cg_pct * 10.0) / 10.0;
    return 1;
}

/* ---- CPNY T.O REQUEST ------------------------------------------------------------------------------------ */
static const A380XNavRunway *perf_dep_runway(int plan, const char **icao)
{
    const A380XFplnRoute *r = fmsa_fpln ? a380x_fpln_route(fmsa_fpln, plan == A380X_FMS_PLAN_TMPY ? A380X_PLAN_TEMPORARY : plan, 0) : NULL;
    const A380XNavAirport *apt;
    int i;
    if (!r || !r->origin_icao[0] || !r->origin_rwy[0] || !fmsa_nav) return NULL;
    apt = a380x_nav_airport(fmsa_nav, r->origin_icao);
    if (!apt) return NULL;
    *icao = r->origin_icao;
    for (i = 0; i < apt->runway_count; ++i)
        if (!strcmp(apt->runways[i].ident, r->origin_rwy)) return &apt->runways[i];
    return NULL;
}

static int perf_to_available(void *ctx, int plan)
{
    const char *icao;
    (void)ctx;
    return perf.valid && fmsa_fpln && plan >= 0 && plan <= A380X_FMS_PLAN_TMPY &&
           a380x_fms_outputs(&fmsa_fms)->flight_phase < A380X_FMS_PHASE_TAKEOFF && perf_dep_runway(plan, &icao) != NULL;
}

/* Thrust X-Plane's engines give at a FLEX temperature / full take-off thrust (packs on, anti-ice off, static). */
typedef struct { double oat_c, hpa, pa_ft; } PerfFlexDay;
static double perf_flex_thrust(void *ctx, int flex_c)
{
    const PerfFlexDay *d = (const PerfFlexDay *)ctx;
    A380xEwdFadecLimits n;
    double flex;
    if (!a380x_ewd_fadec_limits(d->oat_c, d->hpa, d->pa_ft, 0.0, 2, 0, 0, &n) || !(n.toga_n1 > n.idle_n1) ||
        !a380x_ewd_fadec_flex_n1(d->oat_c, d->hpa, d->pa_ft, 0.0, 2, 0, 0, flex_c, &flex)) return NAN;
    return a380x_thrust_xp_fraction((flex - n.idle_n1) / (n.toga_n1 - n.idle_n1));
}

static void perf_to_request(void *ctx, int plan)
{
    const char *icao = "";
    const A380XNavRunway *rw = perf_dep_runway(plan, &icao);
    A380XToIn in;
    A380XToOut o;
    A380XFmsValue taxi = a380x_fms_get(&fmsa_fms, plan, A380X_FMS_F_TAXI);
    double wind_dir, wind_kt, rad;
    PerfFlexDay day;
    int flex = 0;
    MfdFmsError err;
    (void)ctx;
    if (!rw || !perf.valid || !isfinite(rw->length_ft)) return;
    memset(&in, 0, sizeof(in));
    in.tow_kg = perf.wb.gw_kg - (taxi.has ? taxi.v : 0.0);
    in.cg_pct = perf.wb.gw_cg_pct;
    in.rwy_length_m = rw->length_ft * 0.3048;
    in.elevation_ft = rw->thr_elev_ft;
    in.slope_pct = rw->gradient_pct;
    in.oat_c = perf.raw[PERFR_OAT] ? XPLMGetDataf(perf.raw[PERFR_OAT]) : NAN;
    in.qnh_hpa = perf.raw[PERFR_QNH] ? XPLMGetDataf(perf.raw[PERFR_QNH]) / 100.0 : NAN;
    wind_dir = perf.raw[PERFR_WIND_DIR] ? XPLMGetDataf(perf.raw[PERFR_WIND_DIR]) : 0.0;
    wind_kt = perf.raw[PERFR_WIND_SPD] ? XPLMGetDataf(perf.raw[PERFR_WIND_SPD]) * 1.9438444924 : 0.0;
    rad = (wind_dir - (isfinite(rw->true_brg) ? rw->true_brg : wind_dir)) * M_PI / 180.0;
    in.headwind_kt = wind_kt * cos(rad);
    in.wet = perf.raw[PERFR_FRICTION] && XPLMGetDataf(perf.raw[PERFR_FRICTION]) >= 1.0f;
    in.conf = 0;
    if (!a380x_toperf_compute(&in, &o)) return;
    if (isfinite(in.oat_c)) {
        day.oat_c = in.oat_c;
        day.pa_ft = in.elevation_ft + (1013.25 - (isfinite(in.qnh_hpa) ? in.qnh_hpa : 1013.25)) * 27.0;
        day.hpa = 1013.25 * pow(1.0 - 6.8756e-6 * day.pa_ft, 5.2559);
        flex = a380x_toperf_flex(&in, &o, perf_flex_thrust, &day);
    }
    memset(&err, 0, sizeof(err));
    a380x_fms_enter(&fmsa_fms, plan, A380X_FMS_F_TO_POWER, flex ? A380X_FMS_TO_FLEX : A380X_FMS_TO_TOGA, &err);
    if (flex) a380x_fms_enter(&fmsa_fms, plan, A380X_FMS_F_FLEX_TEMP, flex, &err);
    a380x_fms_enter(&fmsa_fms, plan, A380X_FMS_F_TO_FLAPS, o.conf, &err);
    a380x_fms_enter(&fmsa_fms, plan, A380X_FMS_F_V1, o.v1, &err);
    a380x_fms_enter(&fmsa_fms, plan, A380X_FMS_F_VR, o.vr, &err);
    a380x_fms_enter(&fmsa_fms, plan, A380X_FMS_F_V2, o.v2, &err);
    a380x_fms_enter(&fmsa_fms, plan, A380X_FMS_F_THS_FOR, o.ths_for_pct, &err);
    if (!o.ok) mfd_msg_add(&fmsa_fms.msgs, MFD_MSG_CHECK_TO_DATA, NULL, NULL, NULL, NULL, NULL);
    {
        char line[440], power[24];
        if (flex) snprintf(power, sizeof(power), "FLEX %d C", flex); else snprintf(power, sizeof(power), "TOGA");
        snprintf(line, sizeof(line), "A380X T.O perf: %s %s %.0f m, TOW %.0f kg CG %.1f %%, OAT %.0f C QNH %.0f, wind %+.0f kt, %s -> "
                 "%s FLAPS %d V1 %d VR %d V2 %d, THS %.1f %s; needs %.0f m%s\n", icao, rw->ident, in.rwy_length_m, in.tow_kg,
                 in.cg_pct, in.oat_c, in.qnh_hpa, in.headwind_kt, in.wet ? "WET" : "DRY", power, o.conf, o.v1, o.vr, o.v2,
                 fabs(o.ths_deg), o.ths_deg >= 0 ? "UP" : "DN", o.required_m, o.ok ? "" : " - RUNWAY TOO SHORT");
        XPLMDebugString(line);
    }
}

static void perf_init(void)
{
    A380XMfdCpnyToHooks h;
    int i;
    memset(&perf, 0, sizeof(perf));
    for (i = 0; i < PERFR_COUNT; ++i) perf.raw[i] = XPLMFindDataRef(perf_raw_names[i]);
    for (i = 0; i < PERFD_COUNT; ++i)
        perf.out[i] = XPLMRegisterDataAccessor(perf_out_names[i], xplmType_Float, 0, NULL, NULL, perf_get, NULL, NULL, NULL,
                                               NULL, NULL, NULL, NULL, NULL, NULL, (void *)(intptr_t)i, NULL);
    memset(&h, 0, sizeof(h));
    h.available = perf_to_available;
    h.request = perf_to_request;
    a380x_mfd_cpny_to_set_hooks(&h);
    perf.ready = 1;
}

static void perf_shutdown(void)
{
    int i;
    a380x_mfd_cpny_to_set_hooks(NULL);
    for (i = 0; i < PERFD_COUNT; ++i) if (perf.out[i]) XPLMUnregisterDataAccessor(perf.out[i]);
    memset(&perf, 0, sizeof(perf));
}
