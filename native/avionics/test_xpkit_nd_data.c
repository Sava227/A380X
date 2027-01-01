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
    XPLMDataRef lat, lon, gs, tpsi;
} btva;
#define XpKitNd __typeof__(xpkit_nd[0])
#define XpKitNdEvent __typeof__(xpkit_nd[0].events[0])
/* X-Plane's TCAS: the mock above has only four values for each name. A handle is the place in tcr_names + 1. */
static struct {
    float f[6][64], band[6], rate;
    int i[3][64], advisory, paused, replay, readings, said;
    double own_m;
    unsigned missing;                                    /* a bit for each name that this X-Plane does not have */
} sky;
static int fwsa_tcas_ra;                                 /* a380x_fws_adapter.inc */
static int panel_written[2];
static void efis_sync_side(int side) { ++panel_written[side]; }   /* a380x_efis.inc: EFIS panel -> X-Plane */
static XPLMDataRef sky_find(const char *name);
static int sky_vf(XPLMDataRef ref, float *out, int at, int n);
static int sky_vi(XPLMDataRef ref, int *out, int at, int n);
static int sky_geti(XPLMDataRef ref);
static float sky_getf(XPLMDataRef ref);
static double sky_getd(XPLMDataRef ref);
#define XPLMFindDataRef sky_find
#define XPLMGetDatavf sky_vf
#define XPLMGetDatavi sky_vi
#define XPLMGetDatai sky_geti
#define XPLMGetDataf sky_getf
#define XPLMGetDatad sky_getd
#define XPLMDebugString(text) ((void)(text), ++sky.said)
#include "a380x_tcas.inc"
#undef XPLMFindDataRef
#undef XPLMGetDatavf
#undef XPLMGetDatavi
#undef XPLMGetDataf
#undef XPLMGetDatad
#undef XPLMDebugString
static XPLMDataRef sky_find(const char *name)
{
    int i;
    for (i = 0; i < TCR_COUNT; ++i) if (!strcmp(name, tcr_names[i])) return sky.missing >> i & 1 ? NULL : (XPLMDataRef)(intptr_t)(i + 1);
    assert(0);
    return NULL;
}
static int sky_vf(XPLMDataRef ref, float *out, int at, int n)
{
    int r = (int)(intptr_t)ref - 1;
    assert(at == 0);
    if (r == TCR_BANDS) { assert(n == 6); memcpy(out, sky.band, sizeof(sky.band)); return 6; }
    assert(r >= 0 && r < TCR_FLOATS && n == 64);
    sky.readings += r == TCR_LAT;
    memcpy(out, sky.f[r], sizeof(sky.f[r]));
    return n;
}
static int sky_vi(XPLMDataRef ref, int *out, int at, int n)
{
    int r = (int)(intptr_t)ref - 1 - TCR_ID;
    assert(r >= 0 && r < 3 && at == 0 && n == 64);
    memcpy(out, sky.i[r], sizeof(sky.i[r]));
    return n;
}
static int sky_geti(XPLMDataRef ref)
{
    assert((intptr_t)ref == TCR_ADVISORY + 1 || (intptr_t)ref == TCR_PAUSED + 1 || (intptr_t)ref == TCR_REPLAY + 1);
    return (intptr_t)ref == TCR_PAUSED + 1 ? sky.paused : (intptr_t)ref == TCR_REPLAY + 1 ? sky.replay : sky.advisory;
}
static float sky_getf(XPLMDataRef ref)
{
    assert((intptr_t)ref == TCR_RATE + 1 || (intptr_t)ref == TCR_OWN_HEADING + 1);
    return (intptr_t)ref == TCR_RATE + 1 ? sky.rate : (float)raw_of("sim/flightmodel/position/true_psi")->v[0];
}
static double sky_getd(XPLMDataRef ref)
{
    int r = (int)(intptr_t)ref - 1;
    assert(r >= TCR_OWN_LAT && r <= TCR_OWN_ELE);
    return r == TCR_OWN_ELE ? sky.own_m : raw_of(tcr_names[r])->v[0];
}
#include "a380x_nd_lines.inc"
#undef XPLMGetDatai
#include "a380x_xpkit_nd_data.inc"
/* land rising to the north from 800 ft at 50.2 N, the sea from 51 N, no scenery loaded from 51.3 N */
static struct { XPLMDataRef groundspeed; } terrain;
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
    n = XPKIT_VD_COLUMNS / XPKIT_VD_STEP + 6;   /* one complete VD sweep and a few more */
    for (i = 0; i < n; ++i) publish(i == n - 1 ? "climb" : NULL);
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
    CHECK(n == XPKIT_VD_COLUMNS / XPKIT_VD_STEP && strstr(vd.data, "},{\"on\":1,\"range\":40,"));       /* ROSE: half of the range */
    CHECK(fabs(elevation(0, 0, &k) - 800.0) < 40.0);
    for (i = 1; i < 60; ++i) CHECK(elevation(0, i, &k) >= elevation(0, i - 1, &k) - 1.0 || k == 'w');
    CHECK(elevation(0, 50, &k) > 1800.0 && k == '0');           /* to the north, as the plan, not east */
    elevation(0, 66, &k); CHECK(k == 'w');                      /* 51 N */
    elevation(0, 95, &k); CHECK(k == 'n');
    guidance.lateral_mode = A380X_C1_HDG;
    for (i = 0; i < 2 * XPKIT_VD_COLUMNS / XPKIT_VD_STEP; ++i) publish(NULL);
    CHECK(fabs(elevation(0, 95, &k) - 800.0) < 80.0 && k == '0');       /* straight on to the east */
    guidance.lateral_mode = A380X_C1_NAV;
    efis[0].mode = 4;
    publish(NULL);
    CHECK(starts("[{\"on\":0}"));               /* no VD in PLAN */
}

/* The airport of the airport map: the one nearest to the aircraft, not to the place where the list was made (up to 5 nm and one
 * scan before: after a landing at Los Angeles from the east that would be Hawthorne). */
static void test_nearest_airport(void)
{
    static const EfisNdNavPoint list[2] = {{33.9228, -118.3352, 1.0f, "KHHR"}, {33.9425, -118.4081, 3.0f, "KLAX"}};
    memcpy(nd_data.nav[0], list, sizeof(list)); nd_data.nav_count[0] = 2;
    fly(33.9420, -118.4100, 263, 130, 0, 20);
    publish(NULL);
    CHECK(rows("airports") == 2 && !strcmp(a380x_json_str(&nav, at(0, "airport")), "KLAX"));
    fly(33.9300, -118.3300, 263, 900, 0, 140);
    publish(NULL);
    CHECK(!strcmp(a380x_json_str(&nav, at(0, "airport")), "KHHR"));
    fly(34.5, -118.4100, 263, 9000, 0, 250);   /* 33 nm away */
    publish(NULL);
    CHECK(!a380x_json_str(&nav, at(0, "airport"))[0]);
    nd_data.nav_count[0] = 0;
}

/* TCAS, the title and RWY AHEAD: what the two layers of the page get (traffic-layer.js, messages-layer.js). */
/* One aircraft of X-Plane's list, nm away on a true bearing from us and feet above; kt and fpm 0: an add-on that does not say. */
static void sky_put(int slot, double nm, double bearing, double feet, double kt, double fpm, int threat)
{
    const double lat = raw_of("sim/flightmodel/position/latitude")->v[0], d = 0.0174532925199433;
    sky.f[TCR_LAT][slot] = (float)(lat + nm / 60.0 * cos(bearing * d));
    sky.f[TCR_LON][slot] = (float)(raw_of("sim/flightmodel/position/longitude")->v[0] + nm / 60.0 * sin(bearing * d) / cos(lat * d));
    sky.f[TCR_ELE][slot] = (float)(sky.own_m + feet * 0.3048);
    sky.f[TCR_DISTANCE][slot] = (float)(nm * 1852.0);
    sky.f[TCR_SPEED][slot] = (float)(kt * 0.514444); sky.f[TCR_VS][slot] = (float)fpm;
    sky.i[0][slot] = 0x400000 + slot; sky.i[TCR_THREAT - TCR_ID][slot] = threat;
}
static int tcas_rows(void) { return a380x_json_items(&nav, at(at(0, "tcas"), "list")); }
static double tcas_item(int row, int i) { return item(a380x_json_item(&nav, at(at(0, "tcas"), "list"), row), i); }
static int pfd_has(const char *text) { numbers.size = 0; tcas_pfd_numbers(&numbers); return strstr(numbers.data, text) != NULL; }

static void test_traffic(void)
{
    double now = 5000.0;
    int i, t, k;
    memset(&sky, 0, sizeof(sky));
    sky.own_m = 3048.0; sky.rate = 1.0f;
    fly(50.2, 8.75, 25, 10000, 0, 320);
    mfda_powered = 1; survh_defaults(0);
    for (i = 0; i < 3; ++i) adirs.unit[i].heading_valid = adirs.unit[i].adr_valid = 1;
    adirs.ir_source[1] = adirs.adr_source[1] = 1;
    refs.side[0].radio_altitude_valid = refs.side[1].radio_altitude_valid = 1; refs.side[0].radio_altitude_value = refs.side[1].radio_altitude_value = 9000;
    guidance_inputs.on_ground = 0;
    efis[0].traf = 1; efis[1].traf = 0;
    /* nobody around */
    tcas_refresh(now); publish(NULL);
    t = at(0, "tcas");
    CHECK(num(t, "mode") == 2 && num(t, "ta") == 0 && num(t, "fault") == 0 && item(at(t, "on"), 0) == 1 && item(at(t, "on"), 1) == 0);
    CHECK(tcas_rows() == 0 && sky.said == 0);
    /* five aircraft and one far above; the worst threat is the last one, so that it is drawn on top */
    sky_put(1, 5, 60, 800, 390, -600, 0); sky_put(2, 5, 30, 19000, 400, 0, 0); sky_put(3, 17, 10, -1500, 310, 1200, 0);
    sky_put(4, 4, 330, -400, 280, 900, 4); sky_put(5, 6, 50, 200, 300, 0, 2); sky_put(63, 12, 350, 2400, 420, 10, -1);
    now += 1.0; tcas_refresh(now); publish("traffic");
    CHECK(tcas_rows() == 5);
    CHECK(tcas_item(4, 0) == 4 && tcas_item(4, 5) == 3 && tcas_item(4, 3) == -4 && tcas_item(4, 4) == 900 && tcas_item(3, 0) == 5 && tcas_item(3, 5) == 2);
    CHECK(tcas_item(2, 0) == 1 && tcas_item(2, 5) == 1 && tcas_item(2, 3) == 8 && tcas_item(2, 4) == -600 && tcas_item(1, 0) == 63 && tcas_item(0, 0) == 3);
    CHECK(fabs(tcas_item(4, 1) - sky.f[TCR_LAT][4]) < 2e-6 && fabs(tcas_item(4, 2) - sky.f[TCR_LON][4]) < 2e-6);
    CHECK(pfd_has("\"L:A32NX_TCAS_STATE\":0,") && pfd_has("\"L:A32NX_TCAS_RA_CORRECTIVE\":0,") && pfd_has("\"L:A32NX_TCAS_FAULT\":0,") && !fwsa_tcas_ra);
    /* a traffic advisory selects TRAF on both panels, once; the pilot may switch it off again, a replay and a panel without
     * power leave it as it is */
    CHECK(!panel_written[0] && !panel_written[1] && efis[0].traf && !efis[1].traf);
    sky.advisory = 1; tcas_refresh(now); CHECK(efis[0].traf && efis[1].traf && !panel_written[0] && panel_written[1] == 1);
    efis[0].traf = 0; tcas_refresh(now); CHECK(!efis[0].traf && pfd_has("\"L:A32NX_TCAS_STATE\":1,"));
    sky.advisory = 0; tcas_refresh(now); sky.advisory = 1; sky.replay = 1; tcas_refresh(now); CHECK(!efis[0].traf);
    sky.advisory = 0; sky.replay = 0; tcas_refresh(now); sky.advisory = 1; efis[0].powered = 0; tcas_refresh(now); CHECK(!efis[0].traf);
    sky.advisory = 0; tcas_refresh(now); sky.advisory = 1; efis[0].powered = 1; tcas_refresh(now); CHECK(efis[0].traf && panel_written[0] == 1);
    sky.advisory = 0; tcas_refresh(now); efis[1].traf = 0;
    /* a resolution advisory: descend out of the red zone; it is there at once, the list once a second */
    sky.advisory = 2; k = sky.readings;
    { static const float band[6] = {0, 0, -2000, -1500, -1500, 6000}; memcpy(sky.band, band, sizeof(band)); }
    tcas_refresh(now + 0.02);
    CHECK(sky.readings == k && fwsa_tcas_ra);
    CHECK(pfd_has("\"L:A32NX_TCAS_STATE\":2,") && pfd_has("\"L:A32NX_TCAS_RA_CORRECTIVE\":1,\"L:A32NX_TCAS_VSPEED_RED:1\":-1500,\"L:A32NX_TCAS_VSPEED_RED:2\":6000,") &&
          pfd_has("\"L:A32NX_TCAS_VSPEED_GREEN:1\":-2000,\"L:A32NX_TCAS_VSPEED_GREEN:2\":-1500,"));
    /* PULL UP comes first */
    nd_data.gpws_pull_up = 1; tcas_refresh(now + 0.04); publish(NULL);
    CHECK(num(at(0, "tcas"), "ta") == 1 && pfd_has("\"L:A32NX_TCAS_STATE\":1,") && pfd_has("\"L:A32NX_TCAS_VSPEED_RED:2\":0,") && !fwsa_tcas_ra);
    nd_data.gpws_pull_up = 0;
    /* STBY on MFD SURV, in each of the three ways: the message, no aircraft, no advisory */
    for (i = 0; i < 3; ++i) {
        static const int off[3] = {SURV_TCAS_LEVEL, SURV_XPDR_AUTO, SURV_ALT_RPTG};
        survh_state[off[i]] = 0; tcas_refresh(now + 0.1); publish(NULL);
        CHECK(num(at(0, "tcas"), "mode") == 0 && num(at(0, "tcas"), "fault") == 0 && tcas_rows() == 0 && pfd_has("\"L:A32NX_TCAS_STATE\":0,"));
        survh_defaults(0);
    }
    /* SYS 1 without its heading: amber TCAS, SYS 2 helps; no altitude, no radio altimeter, no power */
    adirs.unit[0].heading_valid = 0; tcas_refresh(now + 0.2); publish(NULL);
    CHECK(num(at(0, "tcas"), "fault") == 1 && num(at(0, "tcas"), "mode") == 0 && tcas_rows() == 0 && pfd_has("\"L:A32NX_TCAS_FAULT\":1,"));
    survh_state[SURV_XPDR_TCAS_SYS] = 2; tcas_refresh(now + 0.2); CHECK(!tcasa.t.fault);
    adirs.unit[1].adr_valid = 0; tcas_refresh(now + 0.2); CHECK(tcasa.t.fault);
    adirs.adr_source[1] = 2; tcas_refresh(now + 0.2); CHECK(!tcasa.t.fault);   /* AIR DATA on F/O 3 */
    adirs.unit[0].heading_valid = adirs.unit[1].adr_valid = 1; adirs.adr_source[1] = 1; survh_state[SURV_XPDR_TCAS_SYS] = 1;
    refs.side[0].radio_altitude_valid = 0; tcas_refresh(now + 0.2); CHECK(!tcasa.t.fault && !tcasa.t.ta_only);
    refs.side[1].radio_altitude_value = 600; tcas_refresh(now + 0.2); CHECK(tcasa.t.ta_only);
    refs.side[1].radio_altitude_valid = 0; tcas_refresh(now + 0.2); CHECK(tcasa.t.fault);
    refs.side[0].radio_altitude_valid = refs.side[1].radio_altitude_valid = 1; refs.side[1].radio_altitude_value = 9000;
    mfda_powered = 0; tcas_refresh(now + 0.2); CHECK(tcasa.t.fault);
    mfda_powered = 1; sky.advisory = 0;
    /* paused: nothing is read, ABV still works */
    tcas_refresh(now += 1.0); k = sky.readings; sky.paused = 1;
    survh_state[SURV_TCAS_ALT_SELECT] = 1; sky_put(2, 5, 30, 8000, 400, 0, 0);
    tcas_refresh(now += 1.0); CHECK(sky.readings == k && tcasa.t.count == 5);
    sky.paused = 0; tcas_refresh(now += 1.0); CHECK(sky.readings == k + 1 && tcasa.t.count == 6);
    survh_state[SURV_TCAS_ALT_SELECT] = 0;
    /* an add-on that only moves its aircraft: seen from the second reading on, at twice the simulator's speed too */
    memset(sky.f, 0, sizeof(sky.f)); memset(sky.i, 0, sizeof(sky.i));
    tcas_refresh(now += 1.0); CHECK(tcasa.t.count == 0);                     /* all gone at once */
    sky_put(7, 10, 0, 500, 0, 0, 0); tcas_refresh(now += 1.0); CHECK(tcasa.t.count == 0);
    sky.rate = 2.0f;
    sky_put(7, 10.25, 0, 550, 0, 0, 0); tcas_refresh(now += 1.0);
    CHECK(tcasa.t.count == 1 && fabs(tcasa.list[7].speed_kt - 450) < 5 && abs(tcasa.t.shown[0].vs - 1500) < 5);
    /* we are put to another place, and so are they */
    fly(52.0, 4.0, 90, 10000, 0, 320); sky_put(7, 10.5, 90, 500, 0, 0, 0);
    tcas_refresh(now += 1.0); CHECK(tcasa.t.count == 0);
    sky_put(7, 10.6, 90, 500, 0, 0, 0); tcas_refresh(now += 1.0); CHECK(tcasa.t.count == 1 && fabs(tcasa.t.shown[0].nm - 10.6) < 0.1);
    fly(50.2, 8.75, 25, 10000, 0, 320);
    sky.rate = 1.0f;
    /* sixty aircraft: eight are drawn, the nearest */
    for (i = 1; i <= 60; ++i) sky_put(i, 3 + i * 0.8, 25, -2000 + 60 * i, 350, 0, 0);
    tcas_refresh(now += 1.0); publish(NULL);
    CHECK(tcas_rows() == 8 && tcas_item(7, 0) == 1 && tcas_item(0, 0) == 8);
    /* an X-Plane without the lesser names still shows them; without the positions it says so once and shows none */
    for (i = 0; i < TCR_COUNT; ++i) {
        int own = i == TCR_OWN_LAT || i == TCR_OWN_LON || i == TCR_OWN_ELE || i == TCR_OWN_HEADING;
        sky.missing = 1u << i; tcasa.bound = 0; sky.said = 0;
        sky.f[TCR_LAT][1] += 0.002f; tcas_refresh(now += 1.0); sky.f[TCR_LAT][1] += 0.002f; tcas_refresh(now += 1.0);
        CHECK(sky.said == (i <= TCR_ELE || i == TCR_ADVISORY) && (tcasa.t.count > 0) == !(i <= TCR_ELE || own));
    }
    sky.missing = 0; tcasa.bound = 0;
    memset(sky.f, 0, sizeof(sky.f)); memset(sky.i, 0, sizeof(sky.i));
    tcas_refresh(now += 1.0); CHECK(tcasa.t.count == 0);
}

static double lines_now = 200.0;
static const char *title(void) { ndl_refresh(lines_now += 1.0); publish(NULL); return a380x_json_str(&nav, at(0, "title")); }
static double rnp(void)   /* as both NDs get it */
{
    const char *l, *r;
    ndl_refresh(lines_now += 1.0); numbers.size = 0; ndl_numbers(&numbers);
    l = strstr(numbers.data, "\"L:A32NX_FMGC_L_RNP\":"); r = strstr(numbers.data, "\"L:A32NX_FMGC_R_RNP\":");
    CHECK(l && r && strtod(l + 21, NULL) == strtod(r + 21, NULL));
    return l ? strtod(l + 21, NULL) : NAN;
}
static void test_lines(void)
{
    A380XFplnPlan *p = &fmsa_fpln->plan[A380X_PLAN_ACTIVE];
    __typeof__(p->pri.el[0]) *leg = &p->pri.el[p->active_leg_index];
    A380XFplnSegment segment = leg->segment;
    int phase = fmsa_fms.phase;
    double was;

    /* the title: the SID while it is flown, the approach from the descent on */
    snprintf(p->pri.sid, sizeof(p->pri.sid), "MARUN1M");
    snprintf(p->pri.approach, sizeof(p->pri.approach), "I28R");
    leg->segment = A380X_SEG_SID; fmsa_fms.phase = A380X_FMS_PHASE_CLIMB;
    CHECK(!strcmp(title(), "MARUN1M"));
    leg->segment = A380X_SEG_ENROUTE;
    CHECK(!title()[0]);
    fmsa_fms.phase = A380X_FMS_PHASE_CRUISE;
    CHECK(!title()[0]);                                  /* more than 250 NM to go */
    fmsa_fms.phase = A380X_FMS_PHASE_DESCENT;
    CHECK(!title()[0]);                                  /* no runway chosen yet */
    snprintf(p->pri.dest_rwy, sizeof(p->pri.dest_rwy), "RW28R");
    CHECK(!strcmp(title(), "I28R"));                     /* the test data has no such approach: its ident */
    snprintf(p->pri.approach, sizeof(p->pri.approach), "RNV28R");
    CHECK(!strcmp(title(), "RNAV28R"));                  /* the whole word, as FlyByWire's ND */
    p->pri.dest_rwy[0] = p->pri.sid[0] = p->pri.approach[0] = 0;
    leg->segment = segment; fmsa_fms.phase = phase;

    /* taxiing at 20 kt to a runway across the way, then on it */
    btva.lat = XPLMFindDataRef("sim/flightmodel/position/latitude"); btva.lon = XPLMFindDataRef("sim/flightmodel/position/longitude");
    btva.gs = XPLMFindDataRef("sim/flightmodel/position/true_airspeed"); btva.tpsi = XPLMFindDataRef("sim/flightmodel/position/true_psi");
    btva.apt.n_rwys = 1; btva.apt.rwy_width[0] = 60;
    snprintf(btva.apt.rwy[0][0].id, 8, "27R"); btva.apt.rwy[0][0].lat = 50.0010; btva.apt.rwy[0][0].lon = 8.62;
    snprintf(btva.apt.rwy[0][1].id, 8, "09L"); btva.apt.rwy[0][1].lat = 50.0010; btva.apt.rwy[0][1].lon = 8.58;
    guidance_inputs.on_ground = 1;
    fly(50.0, 8.60, 0, 300, 0, 20);
    ndl_refresh(lines_now += 1.0); publish("rwy_ahead");
    CHECK(ndl_is_rwy_ahead() && !strcmp(a380x_json_str(&nav, at(0, "rwyAhead")), "09L - 27R"));
    /* the pilot pauses for a minute: it is still there; after 30 s of taxiing it is not */
    was = ndl.rwy.since; sky.paused = 1;
    ndl_refresh(lines_now += 30.0); ndl_refresh(lines_now += 30.0); CHECK(ndl_is_rwy_ahead() && ndl.rwy.since == was + 60.0);
    sky.paused = 0; ndl_refresh(lines_now += 29.0); CHECK(ndl_is_rwy_ahead());
    ndl_refresh(lines_now += 2.0); CHECK(!ndl_is_rwy_ahead());
    fly(50.0010, 8.60, 0, 300, 0, 20);
    ndl_refresh(lines_now += 0.3); publish(NULL);
    CHECK(!ndl_is_rwy_ahead() && !a380x_json_str(&nav, at(0, "rwyAhead"))[0]);
    fly(50.0, 8.60, 180, 300, 0, 20);                    /* away from it */
    ndl_refresh(lines_now += 0.3);
    CHECK(!ndl_is_rwy_ahead());
    /* put to another airport while the old one is still loaded: nothing */
    fly(51.0, 7.0, 0, 300, 0, 20); ndl_refresh(lines_now += 0.3); CHECK(!ndl_is_rwy_ahead());
    btva.apt.n_rwys = 0; guidance_inputs.on_ground = 0;

    /* the FM's messages for the lower edge of the ND, and the PFD's */
    fmsa_msg_hold = 1; numbers.size = 0; ndl_numbers(&numbers);
    CHECK(strstr(numbers.data, "\"L:A32NX_PFD_MSG_SET_HOLD_SPEED\":1,") && strstr(numbers.data, "\"L:A32NX_EFIS_L_ND_FM_MESSAGE_FLAGS\":") &&
          strstr(numbers.data, "\"L:A32NX_EFIS_R_ND_FM_MESSAGE_FLAGS\":"));
    fmsa_msg_hold = 0;
    /* the RNP: up to 0.3 NM the ND gives the cross-track error in hundredths, so an ILS (0.5) stays calm */
    segment = leg->segment; leg->segment = A380X_SEG_APPROACH;
    snprintf(p->pri.approach, sizeof(p->pri.approach), "I28R"); CHECK(rnp() == 0.5);
    snprintf(p->pri.approach, sizeof(p->pri.approach), "RNV28R"); CHECK(rnp() == 0.3);
    leg->rnp_nm = 0.125f; CHECK(rnp() == 0.125);         /* the procedure's own */
    leg->rnp_nm = 0.3f; CHECK(rnp() <= 0.3 + 2.2e-16);   /* the page's question for the hundredths: a float's 0.3 is a little more */
    leg->rnp_nm = 0.11f; CHECK(rnp() == 0.11);
    fmsa_rnp_pilot = 0.25; CHECK(rnp() == 0.25);         /* the pilot's own, MFD POSITION */
    fmsa_rnp_pilot = NAN; leg->rnp_nm = NAN; p->pri.approach[0] = 0; leg->segment = A380X_SEG_ENROUTE; CHECK(rnp() >= 1.0);
    leg->segment = segment;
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
    test_nearest_airport();
    test_traffic();
    test_lines();
    fms_stop();
    a380x_json_free(&nav);
    if (g_fail) { printf("test_xpkit_nd_data: %d of %d checks FAILED\n", g_fail, g_checks); return 1; }
    printf("test_xpkit_nd_data: %d checks OK\n", g_checks);
    return 0;
}
#endif
