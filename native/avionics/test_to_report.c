/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include "a380x_to_report.h"
static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main(void)
{
    A380XToReport r = {0};
    A380XToReportIn in = {1, 0, 0, 0, 1.2e6};
    double v = 0; int done = 0;
    CHECK(!a380x_to_report_update(&r, &in, .05, .05) && !r.rolling);          /* parked, no power */
    in.takeoff_power = 1; a380x_to_report_update(&r, &in, .05, .05); CHECK(r.rolling);
    while (v < 80 && !done) { v += 1.6 * .05; in.gs_ms = v; in.ias_kt = v / .514444; in.on_ground = v < 80; done = a380x_to_report_update(&r, &in, .05, .05 / .61); }
    CHECK(done && fabs(r.sim_s - 50) < .2 && fabs(r.dist_m - 2000) < 10 && fabs(r.liftoff_ms - 80) < .1);
    CHECK(fabs(r.s100 - 32.15) < .1 && fabs(r.m100 - 827) < 5);
    CHECK(fabs(r.sim_s / r.wall_s - .61) < .001 && fabs(r.thrust_ns / r.sim_s - 1.2e6) < 1);   /* the slow simulator shows */
    CHECK(!a380x_to_report_update(&r, &in, .05, .05));                        /* once per take-off */
    in.on_ground = 1; in.gs_ms = 70; CHECK(!a380x_to_report_update(&r, &in, .05, .05) && !r.rolling);   /* touch-down with power */
    in.gs_ms = 5; a380x_to_report_update(&r, &in, .05, .05); CHECK(r.rolling); in.gs_ms = 30; in.takeoff_power = 0;
    CHECK(!a380x_to_report_update(&r, &in, .05, .05) && !r.rolling);          /* rejected take-off: no line */
    if (failures) { printf("%d of %d failed\n", failures, checks); return 1; }
    printf("T.O report: %d checks passed\n", checks); return 0;
}
