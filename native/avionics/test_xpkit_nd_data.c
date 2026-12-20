/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What the ND page gets from the FMS and the EFIS panel (a380x_xpkit_nd_data.inc, a380x_xpkit_vd.inc), on the mock SDK of
 * the FMS adapter test: the flight plan with its constraints, the temporary plan of a DIR TO, the vertical path, the
 * option symbols, the terrain of the vertical display.
 *
 *   test_xpkit_nd_data <work folder>
 *
 * The navigation data is written to the work folder, and the states are left there (nd_*.json) for
 * tools/fpln_layer_check.js.
 */
#define A380X_FMS_FIXTURE_ONLY
#include "test_fms_adapter.c"
#include <stdarg.h>
#include "a380x_efis_nd.h"
#include "a380x_xwb_btv.h"

typedef struct { size_t size; int failed; char data[262144]; } XpKitJson;
static void xpkit_append(XpKitJson *j, const char *format, ...)
{
    va_list args;
    int n;
    if (j->failed) return;
    va_start(args, format);
    n = vsnprintf(j->data + j->size, sizeof(j->data) - j->size, format, args);
    va_end(args);
    if (n < 0 || (size_t)n >= sizeof(j->data) - j->size) j->failed = 1; else j->size += (size_t)n;
}
static void xpkit_number(XpKitJson *j, const char *name, double value) { if (isfinite(value)) xpkit_append(j, "\"%s\":%.10g,", name, value); }
A380XB1Message a380x_guidance_fma_vertical(const A380XGuidanceState *state) { return state->vertical_mode; }
static EfisNdData nd_data;
static struct { int x, y, inside, zoom; unsigned serial; struct { unsigned seq; int type, x, y, amount; } events[32]; } xpkit_nd[2];
enum { XPKIT_ND_EVENTS = 32 };
static struct {
    XwbAirport apt;
    XwbBtv b;
    const char *cond_name;
    double cond_max, s, v;
    int oans_cond, on_ground;
    unsigned clear_generation;
} btva;
#define XpKitNd __typeof__(xpkit_nd[0])
#define XpKitNdEvent __typeof__(xpkit_nd[0].events[0])
#include "a380x_xpkit_nd_data.inc"
/* land rising to the north from 800 ft at 50.2 N, the sea from 51 N, no scenery loaded from 51.3 N */
static struct { XPLMDataRef hpath, groundspeed; } terrain;
static int terrain_taws_available(void) { return 1; }
static int terrain_probe(void *ctx, double lat, double lon, float *ft, int *wet)
{
    (void)ctx; (void)lon;
    *wet = lat > 51.0; *ft = lat > 51.0 ? 0.0f : (float)(800.0 + 3000.0 * (lat - 50.2));
    return lat < 51.3;
}
#include "a380x_xpkit_vd.inc"

static XpKitJson state, numbers, vd;
static A380XJson nav;
static const char *work;
static void publish(const char *name)
{
    char path[700];
    FILE *f;
    nd_data.lat = raw_of("sim/flightmodel/position/latitude")->v[0];
    nd_data.lon = raw_of("sim/flightmodel/position/longitude")->v[0];
    nd_data.altitude_ft = refs.side[0].altitude_value;
    nd_data.true_heading = raw_of("sim/flightmodel/position/true_psi")->v[0];
    nd_data.position_valid = 1;
    state.size = 0; state.failed = 0;
    xpkit_nd_json(&state);
    CHECK(!state.failed);
    a380x_json_free(&nav);
    memset(&nav, 0, sizeof(nav));
    CHECK(a380x_json_parse(&nav, state.data, state.size));
    numbers.size = 0; numbers.failed = 0;
    xpkit_nd_fma_numbers(&numbers);
    vd.size = 0; vd.failed = 0;
    xpkit_vd_json(&vd);
    CHECK(!numbers.failed && !vd.failed);
    if (!name) return;
    snprintf(path, sizeof(path), "%s/nd_%s.json", work, name);
    f = fopen(path, "wb");
    assert(f);
    fprintf(f, "{\"numbers\":{%s\"_end\":0},\"nav\":%s,\"vd\":%s}", numbers.data, state.data, vd.data);
    fclose(f);
}
static int at(int node, const char *key) { return a380x_json_get(&nav, node, key); }
static double num(int node, const char *key) { return a380x_json_num(&nav, at(node, key), NAN); }
static double item(int node, int i) { return a380x_json_num(&nav, a380x_json_item(&nav, node, i), NAN); }
static int active(int leg) { return leg >= 0 && nav.n[at(leg, "active")].num == 1.0; }
static int rows(const char *key) { return a380x_json_items(&nav, at(0, key)); }
static int leg_of(const char *list, const char *ident)
{
    int i, n = at(0, list);
    for (i = 0; n >= 0 && i < a380x_json_items(&nav, n); ++i)
        if (!strcmp(a380x_json_str(&nav, at(a380x_json_item(&nav, n, i), "ident")), ident)) return a380x_json_item(&nav, n, i);
    return -1;
}
static int pred_of(int element)
{
    int i;
    for (i = 0; i < rows("pred"); ++i) if (item(a380x_json_item(&nav, at(0, "pred"), i), 0) == element) return a380x_json_item(&nav, at(0, "pred"), i);
    return -1;
}

static int option_count(int list, const char *prefix, int type)
{
    int i, n = 0;
    for (i = 0; i < a380x_json_items(&nav, list); ++i) {
        int row = a380x_json_item(&nav, list, i);
        n += !strncmp(a380x_json_str(&nav, a380x_json_item(&nav, row, 0)), prefix, strlen(prefix)) && item(row, 3) == type;
    }
    return n;
}

static const double place[4][2] = {{50.6, 9.0}, {51.2, 9.4}, {51.8, 9.8}, {52.6, 10.4}};   /* WPA .. WPD */
static void fly(double lat, double lon, double track, double alt, double vs, double gs)
{
    set("sim/flightmodel/position/latitude", lat); set("sim/flightmodel/position/longitude", lon);
    set("sim/flightmodel/position/true_psi", track); set("sim/flightmodel/position/hpath", track);
    set("sim/flightmodel/position/true_airspeed", gs * 0.514444);
    set("sim/flightmodel/failures/onground_any", alt < 500);
    refs.side[0].altitude_value = (float)alt; refs.side[0].vertical_speed_value = (float)vs; refs.side[0].ias_value = 290;
    guidance_inputs.pressure_altitude_ft = (float)alt;
    ground_speed_knots = (float)gs;
}

static void test_plan(void)
{
    MfdFmsError e;
    A380XNavFix wpt;
    int i, k, n, leg, p;
    double last = -1.0;
    /* EDDF, four waypoints to the north, KORD; FL350; WPC at or below 12000 ft, 250 kt */
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_FROM, "EDDF", &e));
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_TO, "KORD", &e));
    for (i = 0; i < 4; ++i) {
        char ident[8];
        snprintf(ident, sizeof(ident), "WP%c", 'A' + i);
        CHECK(a380x_nav_make_latlon(place[i][0], place[i][1], ident, &wpt));
        CHECK(a380x_fpln_next_waypoint(fmsa_fpln, A380X_PLAN_ACTIVE, 0, i, &wpt) == A380X_FPLN_OK);
        CHECK(a380x_fpln_delete_element(fmsa_fpln, A380X_PLAN_ACTIVE, 0, i + 2) == A380X_FPLN_OK);
    }
    CHECK(a380x_fpln_tmpy_insert(fmsa_fpln, &fmsa_aircraft) == A380X_FPLN_OK);
    CHECK(a380x_fms_enter(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_CRZ_FL, 350, &e));
    CHECK(a380x_fms_enter(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_ZFW, 300000, &e));
    CHECK(a380x_fms_enter(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_ZFWCG, 36, &e));
    {
        A380XFplnAltCstr c = {'-', 12000, NAN};
        CHECK(a380x_fpln_set_alt_cstr(fmsa_fpln, A380X_PLAN_ACTIVE, 0, 3, 0, &c) == A380X_FPLN_OK);
        CHECK(a380x_fpln_set_spd_cstr(fmsa_fpln, A380X_PLAN_ACTIVE, 0, 3, 0, 250) == A380X_FPLN_OK);
        if (temporary()) CHECK(a380x_fpln_tmpy_insert(fmsa_fpln, &fmsa_aircraft) == A380X_FPLN_OK);
    }
    for (n = 0; n < active_plan()->pri.count; ++n) if (!strcmp(active_plan()->pri.el[n].ident, "WPA")) fmsa_fpln->plan[A380X_PLAN_ACTIVE].active_leg_index = n;
    fmsa_fms.phase = A380X_FMS_PHASE_CLIMB;
    guidance.lateral_mode = A380X_C1_NAV; guidance.vertical_mode = A380X_B1_CLB; guidance.altitude_managed = 1;
    guidance.selected_altitude_ft = 20000;
    fly(50.2, 8.75, 25, 4000, 2500, 320);
    efis[0].mode = 3; efis[0].range_nm = 40; efis[0].range_index = 3; efis[0].powered = 1; efis[0].cstr = 1; efis[0].arpt = 1;
    efis[1].mode = 2; efis[1].range_nm = 80; efis[1].range_index = 4; efis[1].powered = 1; efis[1].wpt = 1;
    run(2.0, 1);
    for (i = 0; i < 30; ++i) publish(i == 29 ? "climb" : NULL);
    CHECK(num(a380x_json_item(&nav, at(0, "controls"), 0), "option") == 17 && num(a380x_json_item(&nav, at(0, "controls"), 1), "option") == 4);
    i = a380x_json_item(&nav, at(0, "opt"), 0);
    CHECK(option_count(i, "ED", 16) == 3 && option_count(i, "EDXC", 16) == 0 && option_count(i, "", 16) == a380x_json_items(&nav, i));
    i = a380x_json_item(&nav, at(0, "opt"), 1);
    CHECK(option_count(i, "FX", 8) == A380X_NAV_SCAN_MAX && a380x_json_items(&nav, i) == A380X_NAV_SCAN_MAX);
    /* the plan: from the FROM waypoint on, with the constraint of WPC */
    leg = leg_of("route", "WPC");
    CHECK(leg >= 0 && num(leg, "spd") == 250 && !strcmp(a380x_json_str(&nav, a380x_json_item(&nav, at(leg, "alt"), 0)), "-")
          && item(at(leg, "alt"), 1) == 12000 && item(at(leg, "alt"), 3) == 1 && a380x_json_items(&nav, at(leg, "start")) == 2);
    CHECK(active(leg_of("route", "WPA")) && !active(leg) && at(0, "tmpy") < 0);
    CHECK(num(at(0, "fm"), "solid") == 1 && num(at(0, "fm"), "nav") == 1 && num(at(0, "fm"), "man") == 1);
    /* the climb stays at or below the constraint and goes on after it */
    p = pred_of((int)num(leg, "e"));
    CHECK(p >= 0 && item(p, 2) <= 12000.0 && item(p, 2) > 11000.0 && item(p, 3) == 1 && item(p, 1) > 60.0);
    p = pred_of((int)num(leg_of("route", "WPD"), "e"));
    CHECK(p >= 0 && item(p, 2) > 15000.0);
    CHECK(rows("vdProfile") > 5 && rows("vdActual") > 2);
    for (i = 0; i < rows("vdProfile"); ++i) {
        int row = a380x_json_item(&nav, at(0, "vdProfile"), i);
        CHECK(item(row, 0) > last);
        last = item(row, 0);
        if (last < item(pred_of((int)num(leg, "e")), 1)) CHECK(item(row, 1) <= 12000.0);
    }
    i = a380x_json_item(&nav, at(0, "vdActual"), rows("vdActual") - 1);
    CHECK(item(i, 1) == 20000.0);                     /* CLB to the FCU altitude */
    /* CLB below a constraint: the VD's target altitude */
    CHECK(strstr(numbers.data, "\"L:A32NX_FMA_VERTICAL_MODE\":22,") && strstr(numbers.data, "\"L:A32NX_FG_ALTITUDE_CONSTRAINT\":12000,"));
    /* DIR TO WPC: yellow before the insertion, from the aircraft; the active plan stays */
    for (k = 0; k < active_plan()->pri.count && strcmp(active_plan()->pri.el[k].ident, "WPC"); ++k) {}
    CHECK(a380x_fpln_direct_to_leg(fmsa_fpln, A380X_PLAN_ACTIVE, &fmsa_aircraft, k, A380X_DIRTO_DIRECT, NAN) == A380X_FPLN_OK);
    fly(50.22, 8.77, 25, 4200, 2500, 320);
    run(0.1, 1);
    publish("dirto_tmpy");
    leg = leg_of("tmpy", "WPC");
    CHECK(leg >= 0 && fabs(item(at(leg, "start"), 0) - 50.22) < 0.001 && fabs(item(at(leg, "start"), 1) - 8.77) < 0.001);
    CHECK(leg_of("tmpy", "WPA") < 0 && leg_of("route", "WPA") >= 0);
    /* inserted: the active leg comes from the aircraft */
    CHECK(a380x_fpln_tmpy_insert(fmsa_fpln, &fmsa_aircraft) == A380X_FPLN_OK);
    publish(NULL);
    CHECK(at(0, "pred") >= 0 && a380x_json_items(&nav, at(0, "pred")) <= 0 && at(0, "vdProfile") < 0);   /* the predictions are of the old plan */
    run(0.1, 1);
    publish("dirto_insert");
    leg = leg_of("route", "WPC");
    CHECK(at(0, "tmpy") < 0 && active(leg) && fabs(item(at(leg, "start"), 0) - 50.22) < 0.001);
    CHECK(pred_of((int)num(leg, "e")) >= 0 && rows("vdProfile") > 3);
    /* HDG: the plan is dashed */
    guidance.lateral_mode = A380X_C1_HDG;
    run(0.1, 1);
    publish("hdg");
    CHECK(num(at(0, "fm"), "solid") == 0 && num(at(0, "fm"), "nav") == 0);
    guidance.nav_armed = 1;
    publish(NULL);
    CHECK(num(at(0, "fm"), "solid") == 0 && num(at(0, "fm"), "nav") == 0);
    guidance.nav_armed = 0;
    guidance.lateral_mode = A380X_C1_NAV;
    /* an option key off: its symbols go */
    efis[1].wpt = 0; efis[0].arpt = 0;
    publish(NULL);
    CHECK(a380x_json_items(&nav, a380x_json_item(&nav, at(0, "opt"), 0)) == 0 && a380x_json_items(&nav, a380x_json_item(&nav, at(0, "opt"), 1)) == 0);
}

/* The terrain of the vertical display: complete sweeps only, along the flight plan in NAV, else along the track. */
static double elevation(int side, int column, char *kind)
{
    const char *c = strstr(vd.data, side ? "},{" : "{");
    c = c ? strstr(c, "\"elev\":\"") : NULL;
    if (!c) { *kind = 0; return NAN; }
    for (c += 8; column > 0; --column) c = strchr(c, ',') + 1;
    *kind = *c == 'w' || *c == 'n' ? *c : '0';
    return atof(c);
}
static int starts(const char *prefix) { return !strncmp(vd.data, prefix, strlen(prefix)); }
static void test_vd_terrain(void)
{
    char k;
    int i, n;
    fly(50.2, 8.75, 90, 4000, 0, 320);
    efis[0].mode = 3; efis[0].range_nm = 80; efis[0].range_index = 4;
    efis[1].mode = 2; efis[1].range_nm = 80; efis[1].range_index = 4;
    publish(NULL);
    CHECK(starts("[{\"on\":0}"));               /* a new range: not before the first sweep is complete */
    for (n = 1; !starts("[{\"on\":1,\"range\":80,") && n < 100; ++n) publish(NULL);
    CHECK(n == 96 / 4 && strstr(vd.data, "},{\"on\":1,\"range\":40,"));       /* ROSE: half of the range */
    CHECK(fabs(elevation(0, 0, &k) - 800.0) < 40.0);
    for (i = 1; i < 60; ++i) CHECK(elevation(0, i, &k) >= elevation(0, i - 1, &k) - 1.0 || k == 'w');
    CHECK(elevation(0, 50, &k) > 1800.0 && k == '0');           /* to the north, as the plan, not east */
    elevation(0, 66, &k); CHECK(k == 'w');                      /* 51 N */
    elevation(0, 95, &k); CHECK(k == 'n');
    guidance.lateral_mode = A380X_C1_HDG;
    for (i = 0; i < 2 * 96 / 4; ++i) publish(NULL);
    CHECK(fabs(elevation(0, 95, &k) - 800.0) < 80.0 && k == '0');       /* straight on to the east */
    guidance.lateral_mode = A380X_C1_NAV;
    efis[0].mode = 4;
    publish(NULL);
    CHECK(starts("[{\"on\":0}"));               /* no VD in PLAN */
}

#ifndef ND_DATA_FIXTURE_ONLY
/* The data of the FMS adapter test with 240 waypoints around EDDF and three airports north of it, one of them with a
 * runway too short for the ND. */
static void write_options(void)
{
    char dir[600], text[16384];
    int i, n;
    snprintf(dir, sizeof(dir), "%s/Custom Data", work);
    n = snprintf(text, sizeof(text), "I\n1200 Version - data cycle 2612, build 20261128, metadata FixXP1200.\n\n");
    for (i = 0; i < 240; ++i)
        n += snprintf(text + n, sizeof(text) - (size_t)n, " %.9f %.9f  FX%c%c%c ENRT ED 2105430 FX\n", 49.9 + 0.04 * (i / 16), 8.2 + 0.08 * (i % 16),
                      'A' + i / 26, 'A' + i % 26, 'X');
    snprintf(text + n, sizeof(text) - (size_t)n, "99\n");
    write_file(dir, "earth_fix.dat", text);
    write_file(dir, "earth_aptmeta.dat", "I\n1210 Version - data cycle 2612, build 20261128, metadata AptXP1210.\n\n"
        "EDDF ED  50.033305556    8.570455556   363 C 13100 I  5000    -1\n"
        "KORD K5  41.976941667  -87.908150000   680 C 13000 I 18000 FL180\n"
        "EDXA ED  50.450000000    8.900000000   500 C  9000 I  5000    -1\n"
        "EDXB ED  50.600000000    8.600000000   500 C  6000 I  5000    -1\n"
        "EDXC ED  50.500000000    9.000000000   500 C  3000 I  5000    -1\n");
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: test_xpkit_nd_data <work folder>\n"); return 2; }
    work = argv[1];
    write_navdata(argv[1]);
    write_options();
    snprintf(xplane_root, sizeof(xplane_root), "%s/", argv[1]);
    XPLMCreateCommand("a380x/xp12/fcu/altitude_up", ""); XPLMCreateCommand("a380x/xp12/fcu/altitude_down", "");
    XPLMCreateCommand("a380x/xp12/fcu/altitude_push", ""); XPLMCreateCommand("a380x/xp12/fcu/altitude_step_toggle", "");
    fms_start();
    test_plan();
    test_vd_terrain();
    fms_stop();
    a380x_json_free(&nav);
    if (g_fail) { printf("test_xpkit_nd_data: %d of %d checks FAILED\n", g_fail, g_checks); return 1; }
    printf("test_xpkit_nd_data: %d checks OK\n", g_checks);
    return 0;
}
#endif
