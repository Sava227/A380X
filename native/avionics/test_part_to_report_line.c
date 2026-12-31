/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_to_report.inc: the take-off line in Log.txt has the N1 the crew reads on the E/WD (a380x_engine_life.inc), and X-Plane's
 * own while there is none. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"

static char line_read[600];
static float clock_s;
static int on_ground = 1;
XPLMDataRef XPLMFindDataRef(const char *name)
{
    return strstr(name, "flight_time") ? (void *)1 : strstr(name, "onground") ? (void *)2 : strstr(name, "thrust_n") ? (void *)3 : strstr(name, "m_total") ? (void *)4 : NULL;
}
float XPLMGetDataf(XPLMDataRef ref) { return ref == (void *)1 ? clock_s : 445000.0f; }
int XPLMGetDatai(XPLMDataRef ref) { return ref == (void *)2 && on_ground; }
int XPLMGetDatavf(XPLMDataRef ref, float *v, int at, int n) { (void)ref; (void)at; for (int i = 0; i < n; ++i) v[i] = 280000.0f; return n; }
void XPLMDebugString(const char *text) { snprintf(line_read, sizeof line_read, "%s", text); }

/* ---- what the line takes from the other parts of the plugin ---- */
enum { THR_R_FLEX_TEMP, PERFR_OAT = 0, PERFR_QNH, LIFE_OUT_N1 = 0 };
static struct { struct { int flex_rating[4]; double tla[4]; } core; struct { double n1[4]; } in; } thr = {{{0}, {45, 45, 45, 45}}, {{98, 98, 98, 98}}};
static double thr_value(int which) { return which == THR_R_FLEX_TEMP ? 45.0 : 0.0; }
static struct { struct { struct { int detent; } lever; } core; } flp = {{{2}}};
static struct { XPLMDataRef raw[2]; int valid; struct { double gw_cg_pct; } wb; } perf;
static struct { struct { float ias_value; } side[1]; } refs;
static struct { int valid; float value[1][4]; } life;
static float ground_speed_knots;
#include "a380x_to_report.inc"

static const char *take_off(void)
{
    line_read[0] = 0; on_ground = 1; ground_speed_knots = 0; to_report_update(0.05, 0);
    for (int i = 0; i < 1000 && !line_read[0]; ++i) { clock_s += 0.05f; ground_speed_knots += 0.2f; refs.side[0].ias_value = ground_speed_knots; on_ground = ground_speed_knots < 150; to_report_update(0.05, 1); }
    return line_read;
}

int main(void)
{
    int bad = 0;
    life.valid = 1; life.value[LIFE_OUT_N1][0] = 86.4f;
    if (!strstr(take_off(), "TOGA (TLA 45, N1 86 %)")) { ++bad; printf("beside the E/WD: %s\n", line_read); }
    life.valid = 0; thr.core.flex_rating[0] = 1;
    if (!strstr(take_off(), "FLEX 45 (TLA 45, N1 98 %)")) { ++bad; printf("without our readings: %s\n", line_read); }
    printf("T.O report line: %s\n", bad ? "FAILED" : "the N1 of the E/WD, X-Plane's without it, passed");
    return bad != 0;
}
