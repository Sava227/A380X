/* SPDX-License-Identifier: GPL-3.0-or-later
 * One log line per take-off, so that "the acceleration is too slow" can be judged from a tester's Log.txt: time and
 * distance from take-off power to lift-off on X-Plane's physics clock, and how far behind real time the simulator ran
 * (below about 20 fps X-Plane slows time down). XPLM-free core; a380x_to_report.inc writes the line. */
#ifndef A380X_TO_REPORT_H
#define A380X_TO_REPORT_H
#include <math.h>
#include <string.h>

typedef struct {
    int rolling;
    double sim_s, wall_s, dist_m;   /* since take-off power */
    double s100, m100;              /* at 100 kt IAS; NAN before */
    double thrust_ns, liftoff_ms;   /* integral of the summed engine thrust; ground speed at lift-off */
} A380XToReport;
typedef struct { int on_ground, takeoff_power; double gs_ms, ias_kt, thrust_n; } A380XToReportIn;

/* Every frame. sim_dt: physics time since the last call, wall_dt: real time. 1: lifted off just now, *r is complete. */
static inline int a380x_to_report_update(A380XToReport *r, const A380XToReportIn *in, double sim_dt, double wall_dt)
{
    if (!r->rolling) {
        if (!in->on_ground || !in->takeoff_power || !(in->gs_ms < 20.0)) return 0;
        memset(r, 0, sizeof(*r));
        r->rolling = 1; r->s100 = r->m100 = NAN;
        return 0;
    }
    if (!(sim_dt >= 0.0 && sim_dt <= 1.0)) sim_dt = 0.0;
    if (!(wall_dt >= 0.0 && wall_dt <= 1.0)) wall_dt = 0.0;
    r->sim_s += sim_dt; r->wall_s += wall_dt; r->dist_m += in->gs_ms * sim_dt; r->thrust_ns += in->thrust_n * sim_dt;
    if (isnan(r->s100) && in->ias_kt >= 100.0) { r->s100 = r->sim_s; r->m100 = r->dist_m; }
    if (!in->on_ground) { r->rolling = 0; r->liftoff_ms = in->gs_ms; return r->sim_s > 5.0; }
    if (!in->takeoff_power) r->rolling = 0;   /* rejected */
    return 0;
}
#endif
