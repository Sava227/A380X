/* SPDX-License-Identifier: GPL-3.0-or-later
 * "A380X T.O report:" line at lift-off (a380x_to_report.h). Unity-build include after thrust, flaps and W&B. */
#include "a380x_to_report.h"
enum { TOR_CLOCK, TOR_MASS, TOR_THRUST, TOR_XP_CG, TOR_ON_GROUND, TOR_COUNT };
static const char *const tor_names[TOR_COUNT] = {
    "sim/time/total_flight_time_sec", "sim/flightmodel/weight/m_total", "sim/cockpit2/engine/indicators/thrust_n",
    "sim/flightmodel2/misc/cg_offset_z_mac", "sim/flightmodel/failures/onground_any"};
static struct { XPLMDataRef raw[TOR_COUNT]; int bound; double clock; A380XToReport r; } tor;

static void to_report_update(double wall_dt, int takeoff_power)
{
    A380XToReportIn in;
    float n[4] = {0};
    double now, sim_dt;
    int i;
    if (!tor.bound) { for (i = 0; i < TOR_COUNT; ++i) tor.raw[i] = XPLMFindDataRef(tor_names[i]); tor.bound = 1; }
    if (!tor.raw[TOR_CLOCK] || !tor.raw[TOR_ON_GROUND]) return;
    now = XPLMGetDataf(tor.raw[TOR_CLOCK]); sim_dt = now - tor.clock; tor.clock = now;
    if (tor.raw[TOR_THRUST]) XPLMGetDatavf(tor.raw[TOR_THRUST], n, 0, 4);
    in.on_ground = XPLMGetDatai(tor.raw[TOR_ON_GROUND]) != 0; in.takeoff_power = takeoff_power;
    in.gs_ms = ground_speed_knots * 0.514444; in.ias_kt = refs.side[0].ias_value;
    in.thrust_n = (double)n[0] + n[1] + n[2] + n[3];
    if (!a380x_to_report_update(&tor.r, &in, sim_dt, wall_dt)) return;
    {
        const A380XToReport *r = &tor.r;
        char line[420], power[24];
        if (thr.core.flex_rating[0]) snprintf(power, sizeof(power), "FLEX %.0f", thr_value(THR_R_FLEX_TEMP));
        else snprintf(power, sizeof(power), "%s", thr.core.tla[0] > 35.0 ? "TOGA" : "MCT");
        snprintf(line, sizeof(line), "A380X T.O report: %.0f t, FLAPS %d, %s (TLA %.0f, N1 %.0f %%), %.0f C QNH %.0f: 100 kt after %.0f s / %.0f m, "
                 "lift-off after %.0f s / %.0f m at GS %.0f IAS %.0f, mean %.2f m/s2, thrust %.0f kN, CG %.1f %% (X-Plane %.1f %%), "
                 "simulator at %.0f %% of real time\n",
                 tor.raw[TOR_MASS] ? XPLMGetDataf(tor.raw[TOR_MASS]) / 1000.0 : 0.0, flp.core.lever.detent, power, thr.core.tla[0],
                 life.valid ? (double)life.value[LIFE_OUT_N1][0] : thr.in.n1[0],      /* the N1 the crew reads on the E/WD */
                 perf.raw[PERFR_OAT] ? XPLMGetDataf(perf.raw[PERFR_OAT]) : 0.0, perf.raw[PERFR_QNH] ? XPLMGetDataf(perf.raw[PERFR_QNH]) / 100.0 : 0.0,
                 r->s100, r->m100, r->sim_s, r->dist_m, r->liftoff_ms / 0.514444, in.ias_kt, r->liftoff_ms / r->sim_s,
                 r->thrust_ns / r->sim_s / 1000.0, perf.valid ? perf.wb.gw_cg_pct : 0.0,
                 tor.raw[TOR_XP_CG] ? XPLMGetDataf(tor.raw[TOR_XP_CG]) : 0.0, r->wall_s > 0 ? 100.0 * r->sim_s / r->wall_s : 0.0);
        XPLMDebugString(line);
    }
}
