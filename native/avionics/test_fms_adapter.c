/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The FMS's X-Plane boundary (a380x_fms_adapter.inc) on the mock SDK of the MFD adapter test, for the flyPad: the
 * distances and the fuel it reads, the settings the FMS follows, and the airports of the performance pages.
 *
 *   test_fms_adapter <work folder> [X-Plane root]
 *
 * The navigation data is written to the work folder; with an X-Plane root, some large airports of the real data
 * are checked as well.
 */
#define main mfd_fixture_main
#include "test_mfd_adapter.c"
#undef main
#include <errno.h>
#include <sys/stat.h>
#include <time.h>
#include "XPLMNavigation.h"
#include "../afs/a380x_afs_wire.h"
#include "a380x_adirs.h"
#include "a380x_avionics_core.h"
#include "a380x_efb.h"
#include "a380x_efis.h"
#include "a380x_fms_fpln.h"
#include "a380x_guidance.h"
#include "a380x_json.h"
#include "a380x_mfd_page_data.h"
#include "a380x_navdata.h"
#include "a380x_pfd_data.h"

#define NEAR(a, b, tol) CHECK(fabs((double)(a) - (double)(b)) <= (tol))

/* ---- X-Plane: raw datarefs, commands, navigation data ---------------------------------------- */

typedef struct { const char *name; double v[4]; } Raw;
static Raw raw[] = {
    {"sim/time/zulu_time_sec", {43200}},
    {"sim/flightmodel/position/latitude", {50.033}}, {"sim/flightmodel/position/longitude", {8.570}},
    {"sim/flightmodel/position/mag_psi", {4}}, {"sim/flightmodel/position/psi", {0}}, {"sim/flightmodel/position/true_airspeed", {0}},
    {"sim/flightmodel/position/true_psi", {0}}, {"sim/flightmodel/position/hpath", {0}},
    {"sim/flightmodel/failures/onground_any", {1}},
    {"sim/weather/aircraft/temperature_ambient_deg_c", {15}}, {"sim/weather/aircraft/barometer_current_pas", {101325}},
    {"sim/flightmodel/weight/m_total", {400000}}, {"sim/flightmodel/weight/m_fuel_total", {100000}},
    {"sim/cockpit2/engine/indicators/N2_percent", {0}}, {"sim/flightmodel2/engines/starter_is_running", {0}},
    {"sim/cockpit2/radios/actuators/gps_power", {1}},
    {"sim/cockpit2/radios/actuators/transponder_mode", {1}}, {"sim/operation/failures/rel_xpndr", {0}},
};
static Raw *raw_of(const char *name)
{
    int i;
    for (i = 0; i < ARRAY_LEN(raw); ++i) if (!strcmp(raw[i].name, name)) return &raw[i];
    assert(0);
    return NULL;
}
static void set(const char *name, double v) { int i; for (i = 0; i < 4; ++i) raw_of(name)->v[i] = v; }
static int raw_int(void *r) { return (int)((Raw *)r)->v[0]; }
static float raw_float(void *r) { return (float)((Raw *)r)->v[0]; }
static int raw_array(void *r, float *out, int at, int n)
{
    int i;
    for (i = 0; i < n && at + i < 4; ++i) out[i] = (float)((Raw *)r)->v[at + i];
    return i;
}
double XPLMGetDatad(XPLMDataRef ref) { return ((Raw *)((MockRef *)ref)->refcon)->v[0]; }
int XPLMGetDatavi(XPLMDataRef ref, int *out, int at, int n)
{
    int i;
    for (i = 0; i < n && at + i < 4; ++i) out[i] = (int)((Raw *)((MockRef *)ref)->refcon)->v[at + i];
    return i;
}
int XPLMGetDatab(XPLMDataRef ref, void *out, int at, int n) { (void)ref; (void)out; (void)at; (void)n; return 0; }
/* The transponder keeps what it is told, or its own idea of it (at once or a frame later); everything else stays as the test set it. */
static struct { int writes, at_most, late; } xpdr = {0, 7, 0};
void XPLMSetDatai(XPLMDataRef ref, int v)
{
    const char *name = ((MockRef *)ref)->name;
    if (strcmp(name, "sim/cockpit2/radios/actuators/transponder_mode")) return;
    ++xpdr.writes;
    set(name, v > xpdr.at_most && !xpdr.late ? 3 : v);
    if (v > xpdr.at_most && xpdr.late) xpdr.late = 2;
}
void XPLMSetDataf(XPLMDataRef ref, float v) { (void)ref; (void)v; }
void XPLMSetDatavi(XPLMDataRef ref, int *in, int at, int n) { (void)ref; (void)in; (void)at; (void)n; }
void XPLMCommandBegin(XPLMCommandRef c) { (void)c; }
void XPLMCommandEnd(XPLMCommandRef c) { (void)c; }
static void fcu_turned(const char *name);
void XPLMCommandOnce(XPLMCommandRef c) { fcu_turned(((MockCommand *)c)->name); }

static char xplane_root[512];
void XPLMGetSystemPath(char *out) { snprintf(out, 512, "%s", xplane_root); }
void XPLMGetPrefsPath(char *out) { snprintf(out, 512, "%sX-Plane.prf", xplane_root); }

/* The names come from here, the positions from earth_aptmeta.dat. */
static const struct { const char *icao, *name; } nav_airports[] = {
    {"EDDF", "Frankfurt am Main"}, {"KORD", "Chicago O'Hare Intl"}, {"XXOD", "Flugplatz \"Alt\\Neu\" K\xc3\xb6ln"},
    {"XXBA", "No thresholds"}, {"XXNR", "No runway"},
};
XPLMNavRef XPLMFindNavAid(const char *name, const char *id, float *lat, float *lon, int *freq, XPLMNavType type)
{
    int i;
    (void)name; (void)lat; (void)lon; (void)freq; (void)type;
    for (i = 0; i < ARRAY_LEN(nav_airports); ++i) if (!strcmp(nav_airports[i].icao, id)) return i;
    return XPLM_NAV_NOT_FOUND;
}
void XPLMGetNavAidInfo(XPLMNavRef ref, XPLMNavType *type, float *lat, float *lon, float *height, int *freq,
                       float *heading, char *id, char *name, char *reg)
{
    (void)freq; (void)heading; (void)reg;
    *type = xplm_Nav_Airport; *lat = 50.0f; *lon = 8.0f; *height = 100.0f;
    snprintf(id, 32, "%s", nav_airports[ref].icao);
    snprintf(name, 256, "%s", nav_airports[ref].name);
}
float XPLMGetMagneticVariation(double lat, double lon) { (void)lat; return lon < -100 ? 13.0f : lon < 0 ? -4.25f : 4.0f; }

/* ---- What a380x_avionics.c provides before the FMS adapter ------------------------------------ */

typedef struct {
    int air_valid, altitude_valid, radio_altitude_valid;
    float ias_value, mach_value, altitude_value, vertical_speed_value, radio_altitude_value, decision_height_value;
} Side;
static struct { XPLMDataRef ground_track, on_ground; Side side[2]; } refs;
static A380XGuidanceState guidance;
static A380XGuidanceInputs guidance_inputs;
static A380XFmsFeed fms_feed;
static A380XPfdGuidance pfd_aircraft;
static EfisSide efis[2];
static A380XAdirsState adirs;
static A380XAdirsInputs adirs_inputs;
static float throttle_values[4], n1_values[4], ground_speed_knots;
static void (*fcu_command_observer)(A380XFcuCommand command);
static struct { int which, count; double value; } fcu_typed;
static void fcu_set_value(int which, double target) { fcu_typed.which = which; fcu_typed.value = target; ++fcu_typed.count; }   /* a380x_fcu_adapter.inc */
static int afsl_active(void) { return 0; }
static void afs_log(const char *format, ...) { (void)format; }
void a380x_guidance_command(A380XGuidanceState *state, const A380XGuidanceInputs *inputs, A380XFcuCommand command, double amount)
{ (void)state; (void)inputs; (void)command; (void)amount; }
int a380x_adirs_enter_heading(A380XAdirsState *state, const A380XAdirsInputs *inputs, int unit, double heading)
{ (void)state; (void)inputs; (void)unit; (void)heading; return 0; }

/* ---- The flyPad's settings --------------------------------------------------------------------- */

static struct { const char *key, *value; } settings[] = {
    {"CONFIG_THR_RED_ALT", NULL}, {"CONFIG_ACCEL_ALT", NULL}, {"CONFIG_ENG_OUT_ACCEL_ALT", NULL}, {"CONFIG_USING_METRIC_UNIT", NULL},
    {"AUTO_STEP_CLIMB", NULL},
};
static unsigned settings_rev = 7;
static int settings_read;
const char *a380x_efb_setting(const char *key, const char *fallback)
{
    int i;
    ++settings_read;
    for (i = 0; i < ARRAY_LEN(settings); ++i) if (!strcmp(settings[i].key, key)) return settings[i].value ? settings[i].value : fallback;
    return fallback;
}
unsigned a380x_efb_settings_revision(void) { return settings_rev; }
static void setting(const char *key, const char *value)
{
    int i;
    for (i = 0; i < ARRAY_LEN(settings); ++i) if (!strcmp(settings[i].key, key)) { settings[i].value = value; ++settings_rev; return; }
    assert(0);
}

#include "a380x_mfd_page_atccom.h"
static A380XDatisAnswer atis_answer;
static void atis_taken(const A380XDatisAnswer *a) { atis_answer = *a; a380x_mfd_atccom_deliver(a); }
#define a380x_mfd_atccom_deliver atis_taken
#include "a380x_fms_adapter.inc"
static int perf_gw_cg(double *pct) { *pct = 36.0; return 1; }

/* ---- Navigation data ---------------------------------------------------------------------------- */

static void write_file(const char *dir, const char *name, const char *text)
{
    char path[700];
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    f = fopen(path, "w");
    assert(f);
    fputs(text, f);
    fclose(f);
}

static void make_dir(const char *path) { int r = mkdir(path, 0755); assert(r == 0 || errno == EEXIST); (void)r; }

static void write_navdata(const char *work)
{
    char dir[600], cifp[640];
    make_dir(work);
    snprintf(dir, sizeof(dir), "%s/Custom Data", work); make_dir(dir);
    snprintf(cifp, sizeof(cifp), "%s/CIFP", dir); make_dir(cifp);
    write_file(dir, "cycle.json", "{\"cycle\":\"2612\",\"revision\":\"1\",\"name\":\"Test\"}\n");
    write_file(dir, "earth_fix.dat", "I\n1200 Version - data cycle 2612, build 20261128, metadata FixXP1200.\n\n"
        " 49.000000000    2.000000000  WPTAA ENRT LF 2105430 WPTAA\n99\n");
    write_file(dir, "earth_nav.dat", "I\n1200 Version - data cycle 2612, build 20261128, metadata NavXP1200.\n\n99\n");
    write_file(dir, "earth_aptmeta.dat", "I\n1210 Version - data cycle 2612, build 20261128, metadata AptXP1210.\n\n"
        "EDDF ED  50.033305556    8.570455556   363 C 13100 I  5000    -1\n"
        "KORD K5  41.976941667  -87.908150000   680 C 13000 I 18000 FL180\n"
        "XXOD ED  50.900000000    7.100000000   -11 C  9000 I  5000    -1\n"
        "XXBA LF  43.185555556   -0.002777778  1260 C  9800 I  5000    -1\n"
        "XXNR ED  51.000000000    7.000000000   100 C  1000 I  5000    -1\n");
    write_file(cifp, "EDDF.dat",
        "RWY:RW07C,+0267,      ,00328, ,IFCE,3,   ;N50015742,E008320467,0000;\n"
        "RWY:RW07L,+0512,      ,00304, ,IFEL,3,   ;N50021340,E008294948,0000;\n"
        "RWY:RW07R,+0259,      ,00327, ,IFSE,3,   ;N50013915,E008320303,0000;\n"
        "RWY:RW18 ,+0000,      ,00325, ,    , ,   ;N50020301,E008313335,0000;\n"
        "RWY:RW25C,-0267,      ,00363, ,IFCW,3,   ;N50024246,E008351313,0000;\n"
        "RWY:RW25L,-0259,      ,00361, ,IFSW,3,   ;N50022419,E008351151,0000;\n"
        "RWY:RW25R,-0512,      ,00351, ,IFNW,3,   ;N50024497,E008320138,0000;\n"
        "RWY:RW36 ,+0000,      ,00325, ,    , ,   ;N49595356,E008313463,0000;\n");
    write_file(cifp, "KORD.dat",
        "RWY:RW04L,-0107,      ,00656, ,    , ,   ;N41585396,W087545010,0000;\n"
        "RWY:RW04R,-0087,      ,00661, ,IFJU,2,   ;N41571198,W087535791,0000;\n"
        "RWY:RW09C,-0187,      ,00673, ,IOYG,3,   ;N41591789,W087555366,0000;\n"
        "RWY:RW09L,-0053,      ,00668, ,ISAJ,3,   ;N42001020,W087553603,0000;\n"
        "RWY:RW09R,-0160,      ,00668, ,IJAV,3,   ;N41590202,W087555365,0000;\n"
        "RWY:RW10C,-0176,      ,00669, ,ISXH,3,   ;N41575653,W087555348,0000;\n"
        "RWY:RW10L,-0162,      ,00672, ,IMED,3,   ;N41580838,W087555351,0000;\n"
        "RWY:RW10R,-0293,      ,00680, ,IIZJ,3,   ;N41572592,W087554030,0000;\n"
        "RWY:RW22L,+0087,      ,00654, ,ILQQ,2,   ;N41581172,W087524708,0000;\n"
        "RWY:RW22R,+0107,      ,00648, ,IRXZ,1,   ;N41595113,W087534694,0000;\n"
        "RWY:RW27C,+0187,      ,00652, ,IUYJ,3,   ;N41591792,W087532476,0000;\n"
        "RWY:RW27L,+0160,      ,00650, ,IIAC,3,   ;N41590204,W087532456,0000;\n"
        "RWY:RW27R,+0053,      ,00664, ,IABU,3,   ;N42001019,W087535670,0000;\n"
        "RWY:RW28C,+0176,      ,00650, ,IVZE,3,   ;N41575676,W087533052,0000;\n"
        "RWY:RW28L,+0293,      ,00658, ,IVQX,3,   ;N41572609,W087540104,0000;\n"
        "RWY:RW28R,+0162,      ,00651, ,ITSL,3,   ;N41580865,W087530142,0000;\n");
    /* 05/23 with a displaced threshold and a blank elevation, 09 without its other end, 14/32 with one threshold */
    write_file(cifp, "XXOD.dat",
        "RWY:RW05 ,     ,      ,00020, ,    , ,   ;N50520000,E007070000,1004;\n"
        "RWY:RW09 ,     ,      ,00020, ,    , ,   ;N50530000,E007070000,0000;\n"
        "RWY:RW14 ,     ,      ,00020, ,    , ,   ;N50530000,E007070000,0000;\n"
        "RWY:RW23 ,     ,      ,     , ,    , ,   ;N50530000,E007090000,0000;\n"
        "RWY:RW32 ,     ,      ,00020, ,    , ,   ;\n");
    write_file(cifp, "XXBA.dat", "RWY:RW02 ,-0876,      ,01238, ,    , ,   ;\nRWY:RW20 ,+0876,      ,01171, ,OS  ,1,   ;\n");
}

/* ---- Helpers --------------------------------------------------------------------------------------- */

static void fms_start(void)
{
    int i;
    for (i = 0; i < ARRAY_LEN(raw); ++i)
        XPLMRegisterDataAccessor(raw[i].name, xplmType_Float, 0, raw_int, NULL, raw_float, NULL, NULL, NULL, NULL, NULL,
                                 raw_array, NULL, NULL, NULL, &raw[i], NULL);
    refs.ground_track = XPLMFindDataRef("sim/flightmodel/position/hpath");
    refs.on_ground = XPLMFindDataRef("sim/flightmodel/failures/onground_any");
    refs.side[0].air_valid = refs.side[0].altitude_valid = 1;
    guidance.initialized = 1;
    assert(fmsa_init());
    assert(mfda_init(&fmsa_fms, &fmsa_fms.msgs, &fmsa_host));
    fmsa_enable();
}

static void fms_stop(void)
{
    int i;
    mfda_shutdown();
    fmsa_shutdown();
    for (i = 0; i < ARRAY_LEN(raw); ++i) XPLMUnregisterDataAccessor(XPLMFindDataRef(raw[i].name));
}

/* The FCU's altitude knob as A380XAFS turns it: it takes the commands of a frame in its own next one. */
static struct { int dead, up, down, push, step, turned, pushes, steps; double pushed_at; } fcu_knob;
static void fcu_turned(const char *name)
{
    const char *knob = strstr(name, "/fcu/");
    if (!knob || fcu_knob.dead) return;
    if (!strcmp(knob, "/fcu/altitude_up")) ++fcu_knob.up;
    else if (!strcmp(knob, "/fcu/altitude_down")) ++fcu_knob.down;
    else if (!strcmp(knob, "/fcu/altitude_push")) ++fcu_knob.push;
    else if (!strcmp(knob, "/fcu/altitude_step_toggle")) ++fcu_knob.step;
    else assert(0);
}
static void fcu_frame(void)
{
    static int up, down, push, step;        /* of the frame before */
    double *alt = &guidance.selected_altitude_ft;
    for (; step > 0; --step) { guidance.altitude_increment_1000 = !guidance.altitude_increment_1000; ++fcu_knob.steps; }
    for (; up > 0; --up) { ++fcu_knob.turned; *alt = guidance.altitude_increment_1000 ? floor(*alt / 1000.0 + 1e-6) * 1000.0 + 1000.0 : *alt + 100.0; }
    for (; down > 0; --down) { ++fcu_knob.turned; *alt = guidance.altitude_increment_1000 ? ceil(*alt / 1000.0 - 1e-6) * 1000.0 - 1000.0 : *alt - 100.0; }
    if (push) {
        assert(push == 1);
        ++fcu_knob.pushes;
        fcu_knob.pushed_at = *alt;
        if (*alt > refs.side[0].altitude_value + 50.0) guidance.vertical_mode = A380X_B1_CLB;
        if (*alt < refs.side[0].altitude_value - 50.0) guidance.vertical_mode = A380X_B1_DES;
        fmsa_on_fcu_command(A380X_FCU_ALT_PUSH);
    }
    up = fcu_knob.up; down = fcu_knob.down; push = fcu_knob.push; step = fcu_knob.step;
    fcu_knob.up = fcu_knob.down = fcu_knob.push = fcu_knob.step = 0;
}
static double frame_s = 0.1;
static void run(double seconds, int powered)
{
    int n = (int)(seconds / frame_s + 0.5);
    while (n-- > 0) { mock_clock += (float)frame_s; fcu_frame(); fmsa_update((float)frame_s, powered); }
}

static float out(const char *name)
{
    char full[96];
    XPLMDataRef r;
    snprintf(full, sizeof(full), "a380x/xp12/fms/%s", name);
    r = XPLMFindDataRef(full);
    assert(r);
    return XPLMGetDataf(r);
}

static double field(int plan, A380XFmsField f) { return a380x_fms_get(&fmsa_fms, plan, f).v; }

/* ---- Airports of the performance pages -------------------------------------------------------------- */

static int strips(const A380XJson *j) { return a380x_json_items(j, a380x_json_get(j, 0, "runways")); }
static double number_of(const A380XJson *j, int node, const char *key) { return a380x_json_num(j, a380x_json_get(j, node, key), NAN); }

/* A strip as the page reads it (network.ts AirportData): nothing may be missing. */
static void check_strip(const A380XJson *j, int node)
{
    const char *const arrays[2] = {"elevM", "displacedM"};
    int i, e, ends = a380x_json_get(j, node, "ends");
    CHECK(a380x_json_items(j, ends) == 2);
    CHECK(strlen(a380x_json_str(j, a380x_json_item(j, ends, 0))) >= 2 && strlen(a380x_json_str(j, a380x_json_item(j, ends, 1))) >= 2);
    CHECK(atoi(a380x_json_str(j, a380x_json_item(j, ends, 0))) + 18 == atoi(a380x_json_str(j, a380x_json_item(j, ends, 1))));
    CHECK(number_of(j, node, "lengthM") > 100.0 && number_of(j, node, "lengthM") < 7000.0);
    CHECK(number_of(j, node, "headingT") >= 0.0 && number_of(j, node, "headingT") <= 360.0);
    for (i = 0; i < 2; ++i)
        for (e = 0; e < 2; ++e) {
            int item = a380x_json_item(j, a380x_json_get(j, node, arrays[i]), e);
            CHECK(a380x_json_items(j, a380x_json_get(j, node, arrays[i])) == 2 && j->n[item].type == A380X_JSON_NUM);
        }
}

static int airport(const char *icao, A380XJson *j)
{
    static char text[12000];   /* as in a380x_efb_flypad.inc fp_request() */
    int n = a380x_fms_airport_text(icao, text, sizeof(text)), i;
    if (!n) { CHECK(!text[0]); return 0; }
    CHECK(n == (int)strlen(text));
    CHECK(a380x_json_parse(j, text, (size_t)n));
    CHECK(!strcmp(a380x_json_str(j, a380x_json_get(j, 0, "icao")), icao));
    CHECK(a380x_json_get(j, 0, "runways") >= 0);
    for (i = 0; i < strips(j); ++i) check_strip(j, a380x_json_item(j, a380x_json_get(j, 0, "runways"), i));
    return n;
}

static int strip_named(const A380XJson *j, const char *first, const char *second)
{
    int i, list = a380x_json_get(j, 0, "runways");
    for (i = 0; i < strips(j); ++i) {
        int s = a380x_json_item(j, list, i), ends = a380x_json_get(j, s, "ends");
        if (!strcmp(a380x_json_str(j, a380x_json_item(j, ends, 0)), first) &&
            !strcmp(a380x_json_str(j, a380x_json_item(j, ends, 1)), second)) return s;
    }
    return -1;
}
static double pair_of(const A380XJson *j, int strip, const char *key, int end)
{
    return a380x_json_num(j, a380x_json_item(j, a380x_json_get(j, strip, key), end), NAN);
}

static void test_airports(void)
{
    static const char *const refused[] = {"", "E", "ED", "EDDFX", "eddf", "ED F", "ED/F", "..", "../E", "ED\"F", "ED\nF", "\xc3\x84OO"};
    static A380XFlightPlans before;
    A380XNavStats a, b;
    A380XJson j;
    char small[200];
    clock_t t;
    int i, s, n;
    /* EDDF: four strips, the positions and elevations of X-Plane's data */
    memcpy(&before, fmsa_fpln, sizeof(before));
    n = airport("EDDF", &j);
    CHECK(n > 400 && n < 1200 && strips(&j) == 4);
    CHECK(!strcmp(a380x_json_str(&j, a380x_json_get(&j, 0, "name")), "Frankfurt am Main"));
    NEAR(number_of(&j, 0, "lat"), 50.033306, 1e-6);
    NEAR(number_of(&j, 0, "lon"), 8.570456, 1e-6);
    NEAR(number_of(&j, 0, "elevM"), 110.6, 0.05);
    NEAR(number_of(&j, 0, "magVar"), 4.0, 0.001);
    s = strip_named(&j, "07C", "25C");
    CHECK(s >= 0 && strip_named(&j, "07L", "25R") >= 0 && strip_named(&j, "07R", "25L") >= 0 && strip_named(&j, "18", "36") >= 0);
    NEAR(number_of(&j, s, "lengthM"), 3998.0, 12.0);
    NEAR(number_of(&j, s, "headingT"), 69.6, 0.1);
    NEAR(pair_of(&j, s, "elevM", 0), 100.0, 0.05);
    NEAR(pair_of(&j, s, "elevM", 1), 110.6, 0.05);
    CHECK(pair_of(&j, s, "displacedM", 0) == 0.0 && pair_of(&j, s, "displacedM", 1) == 0.0);
    s = strip_named(&j, "18", "36");
    NEAR(number_of(&j, s, "headingT"), 179.6, 0.1);
    a380x_json_free(&j);
    CHECK(!memcmp(&before, fmsa_fpln, sizeof(before)));                 /* the plans are not touched */
    /* asked again: from memory */
    a380x_nav_stats(fmsa_nav, &a);
    t = clock();
    for (i = 0; i < 1000; ++i) { static char text[12000]; n = a380x_fms_airport_text("EDDF", text, sizeof(text)); CHECK(n > 400); }
    CHECK((double)(clock() - t) / CLOCKS_PER_SEC < 1.0);
    a380x_nav_stats(fmsa_nav, &b);
    CHECK(a.cifp_loads == b.cifp_loads);
    /* eight strips */
    n = airport("KORD", &j);
    CHECK(n > 800 && n < 2400 && strips(&j) == 8 && number_of(&j, 0, "magVar") == -4.25);
    a380x_json_free(&j);
    /* only whole strips; a missing elevation is the airport's; the name is a JSON text */
    n = airport("XXOD", &j);
    CHECK(n > 0 && strips(&j) == 1);
    CHECK(!strcmp(a380x_json_str(&j, a380x_json_get(&j, 0, "name")), "Flugplatz \"Alt\\Neu\" K\xc3\xb6ln"));
    NEAR(number_of(&j, 0, "elevM"), -3.4, 0.05);
    s = strip_named(&j, "05", "23");
    CHECK(s >= 0);
    NEAR(pair_of(&j, s, "elevM", 0), 6.1, 0.05);
    NEAR(pair_of(&j, s, "elevM", 1), -3.4, 0.05);
    NEAR(pair_of(&j, s, "displacedM", 0), 306.0, 0.1);
    CHECK(pair_of(&j, s, "displacedM", 1) == 0.0);
    NEAR(number_of(&j, s, "lengthM"), 3297.0, 8.0);                     /* threshold to threshold + the displacement */
    a380x_json_free(&j);
    /* no position of any threshold: the airport's elevation still serves the Temperature Correction page */
    n = airport("XXBA", &j);
    CHECK(n > 0 && strips(&j) == 0);
    NEAR(number_of(&j, 0, "elevM"), 384.0, 0.1);
    a380x_json_free(&j);
    /* unknown, without a runway, not an ICAO code */
    CHECK(!airport("ZZZZ", &j) && !airport("XXNR", &j) && !airport("ZZZ", &j));
    for (i = 0; i < ARRAY_LEN(refused); ++i) CHECK(!airport(refused[i], &j));
    CHECK(!a380x_fms_airport_text(NULL, small, sizeof(small)) && !a380x_fms_airport_text("EDDF", NULL, 0));
    /* no room: nothing, never a part of it */
    for (i = 0; i < (int)sizeof(small); ++i) {
        small[i] = 'x';
        CHECK(!a380x_fms_airport_text("EDDF", small, (size_t)i) && small[i] == 'x' && (!i || !small[0]));
    }
}

/* Large airports of the simulator's own navigation data. */
static void test_real_airports(const char *root)
{
    static const char *const large[] = {"EDDF", "EGLL", "EHAM", "KORD", "KDFW", "KDEN", "KBOS", "KATL", "OMDB", "LFPG", "WSSS", "YSSY", "EGXY", "LFBT"};
    A380XNavdataConfig cfg;
    A380XNavdataHost host;
    A380XNavdata *own = fmsa_nav, *real;
    A380XJson j;
    int i, n, known = 0, most = 0, longest = 0;
    double worst = 0.0;
    memset(&cfg, 0, sizeof(cfg));
    memset(&host, 0, sizeof(host));
    cfg.xplane_root = root;
    host.airport_info = fmsa_nav_airport_info;
    host.magvar = fmsa_nav_magvar;
    real = a380x_nav_create(&cfg, &host);
    if (!real || a380x_nav_load_global(real)) { printf("real navigation data: SKIPPED\n"); a380x_nav_destroy(real); return; }
    fmsa_nav = real;
    for (i = 0; i < ARRAY_LEN(large); ++i) {
        clock_t t = clock();
        double ms;
        n = airport(large[i], &j);
        ms = (double)(clock() - t) * 1000.0 / CLOCKS_PER_SEC;
        if (!n) continue;
        ++known;
        if (strips(&j) > most) most = strips(&j);
        if (n > longest) longest = n;
        if (ms > worst) worst = ms;
        a380x_json_free(&j);
    }
    CHECK(longest < 6000);
    printf("real navigation data: %d of %d airports, up to %d strips, %d characters, %.1f ms for the first answer\n", known,
           ARRAY_LEN(large), most, longest, worst);
    fmsa_nav = own;
    a380x_nav_destroy(real);
}

/* ---- Settings ------------------------------------------------------------------------------------------ */

static void test_settings(void)
{
    MfdFmsError e;
    int reads;
    /* saved on the flyPad before the aircraft was loaded */
    NEAR(fmsa_fms.cfg.thr_red_agl_ft, 1000, 0);
    NEAR(fmsa_fms.cfg.accel_agl_ft, 3000, 0);
    NEAR(fmsa_fms.cfg.eo_accel_agl_ft, 1200, 0);
    CHECK(fmsa_fms.cfg.metric_units == 0);
    run(0.5, 1);
    CHECK(mfda_inputs.metric_units == 0);
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_FROM, "EDDF", &e));
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_TO, "KORD", &e));
    run(0.5, 1);
    NEAR(out("thr_red_alt_ft"), 1360, 0.5);                             /* 363 ft elevation, in steps of 10 ft */
    NEAR(out("acc_alt_ft"), 3360, 0.5);
    NEAR(out("eo_acc_alt_ft"), 1560, 0.5);
    /* read only when a setting was saved */
    reads = settings_read;
    run(1.0, 1);
    CHECK(settings_read == reads);
    /* a typed value and the defaults of this departure stay, the next departure gets the new ones */
    CHECK(a380x_fms_enter(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_ACC, 2500, &e));
    setting("CONFIG_THR_RED_ALT", "800");
    setting("CONFIG_ACCEL_ALT", "5000");
    setting("CONFIG_ENG_OUT_ACCEL_ALT", "900");
    setting("CONFIG_USING_METRIC_UNIT", "true");
    run(0.5, 1);
    CHECK(settings_read > reads && mfda_inputs.metric_units == 1);
    NEAR(out("thr_red_alt_ft"), 1360, 0.5);
    NEAR(out("acc_alt_ft"), 2500, 0.5);
    NEAR(out("eo_acc_alt_ft"), 1560, 0.5);
    CHECK(a380x_fms_sec_init(&fmsa_fms, 1));
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_SEC1, A380X_FMS_T_FROM, "EDDF", &e));
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_SEC1, A380X_FMS_T_TO, "KORD", &e));
    NEAR(field(A380X_FMS_PLAN_SEC1, A380X_FMS_F_THR_RED), 1160, 0.5);
    NEAR(field(A380X_FMS_PLAN_SEC1, A380X_FMS_F_ACC), 5360, 0.5);
    NEAR(field(A380X_FMS_PLAN_SEC1, A380X_FMS_F_EO_ACC), 1260, 0.5);
    /* the older form of the unit, the limits of the fields, texts that are no height */
    setting("CONFIG_USING_METRIC_UNIT", "0"); run(0.1, 1);
    CHECK(mfda_inputs.metric_units == 0);
    setting("CONFIG_USING_METRIC_UNIT", "1"); run(0.1, 1);
    CHECK(mfda_inputs.metric_units == 1);
    setting("CONFIG_USING_METRIC_UNIT", "false"); run(0.1, 1);
    CHECK(mfda_inputs.metric_units == 0);
    setting("CONFIG_USING_METRIC_UNIT", NULL);
    setting("CONFIG_THR_RED_ALT", "400"); setting("CONFIG_ACCEL_ALT", "10000"); setting("CONFIG_ENG_OUT_ACCEL_ALT", "10000");
    run(0.1, 1);
    CHECK(mfda_inputs.metric_units == 1);
    CHECK(fmsa_fms.cfg.thr_red_agl_ft == 400 && fmsa_fms.cfg.accel_agl_ft == 10000 && fmsa_fms.cfg.eo_accel_agl_ft == 10000);
    setting("CONFIG_THR_RED_ALT", "5001"); setting("CONFIG_ACCEL_ALT", "399"); setting("CONFIG_ENG_OUT_ACCEL_ALT", "");
    run(0.1, 1);
    CHECK(fmsa_fms.cfg.thr_red_agl_ft == 1500 && fmsa_fms.cfg.accel_agl_ft == 1500 && fmsa_fms.cfg.eo_accel_agl_ft == 1500);
    setting("CONFIG_THR_RED_ALT", "null"); setting("CONFIG_ACCEL_ALT", "-800"); setting("CONFIG_ENG_OUT_ACCEL_ALT", "99999999999999999999");
    run(0.1, 1);
    CHECK(fmsa_fms.cfg.thr_red_agl_ft == 1500 && fmsa_fms.cfg.accel_agl_ft == 1500 && fmsa_fms.cfg.eo_accel_agl_ft == 1500);
    /* they outlive a new flight */
    setting("CONFIG_THR_RED_ALT", "2000");
    run(0.1, 1);
    fmsa_plane_loaded();
    run(0.5, 1);
    CHECK(fmsa_fms.cfg.thr_red_agl_ft == 2000 && !a380x_fms_has_active_flight_plan(&fmsa_fms));
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_FROM, "EDDF", &e));
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_TO, "KORD", &e));
    run(0.5, 1);
    NEAR(out("thr_red_alt_ft"), 2360, 0.5);
}

/* ---- Distances and fuel along the plan ------------------------------------------------------------------- */

/* In cruise on the great circle from one point to another, a distance before the second */
static void fly_before(double nm, double from_lat, double from_lon, double lat, double lon)
{
    double at_lat, at_lon, track;
    a380x_geo_destination(lat, lon, a380x_geo_bearing_deg(lat, lon, from_lat, from_lon), nm, &at_lat, &at_lon);
    track = a380x_geo_bearing_deg(at_lat, at_lon, lat, lon);
    set("sim/flightmodel/position/latitude", at_lat);
    set("sim/flightmodel/position/longitude", at_lon);
    set("sim/flightmodel/position/hpath", track);
    set("sim/flightmodel/position/true_psi", track); set("sim/flightmodel/position/mag_psi", track + 4); set("sim/flightmodel/position/psi", track);   /* 4 degrees west */
    refs.side[0].altitude_value = 35000;
    guidance_inputs.pressure_altitude_ft = 35000;
}

static int unknown(void)
{
    return isnan(out("dest_efob_kg")) && isnan(out("dist_to_dest_nm")) && isnan(out("tod_dist_nm")) && isnan(out("dtg_active_nm"));
}

static const double kord[2] = {41.976942, -87.908150}, ll01[2] = {50.0, -7.0}, eddf[2] = {50.033306, 8.570456};

/* KORD - a waypoint 600 NM before - EDDF at FL350 */
static void plan_route(void)
{
    MfdFmsError e;
    A380XNavFix wpt;
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_FROM, "KORD", &e));
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_TO, "EDDF", &e));
    CHECK(a380x_nav_make_latlon(ll01[0], ll01[1], "LL01", &wpt));
    CHECK(a380x_fpln_next_waypoint(fmsa_fpln, A380X_PLAN_ACTIVE, 0, 0, &wpt) == A380X_FPLN_OK);
    CHECK(a380x_fpln_delete_element(fmsa_fpln, A380X_PLAN_ACTIVE, 0, 2) == A380X_FPLN_OK);
    CHECK(a380x_fpln_tmpy_insert(fmsa_fpln, &fmsa_aircraft) == A380X_FPLN_OK);
    CHECK(a380x_fms_enter(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_CRZ_FL, 350, &e));
    CHECK(a380x_fms_enter(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_ZFW, 300000, &e));
    CHECK(a380x_fms_enter(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_ZFWCG, 36, &e));
}

static void test_route(void)
{
    const double last_leg = a380x_geo_distance_nm(ll01[0], ll01[1], eddf[0], eddf[1]);
    double tod, efob, dist;
    /* nothing planned */
    fmsa_plane_loaded();
    run(1.0, 1);
    CHECK(unknown() && !a380x_fms_uplink_refusal());       /* the tablet may load its plan */
    /* in cruise */
    plan_route();
    CHECK(strstr(a380x_fms_uplink_refusal(), "has a flight plan already"));
    set("sim/flightmodel/failures/onground_any", 0);
    set("sim/cockpit2/engine/indicators/N2_percent", 90);
    set("sim/weather/aircraft/temperature_ambient_deg_c", -54);
    set("sim/weather/aircraft/barometer_current_pas", 23842);
    set("sim/flightmodel/position/true_airspeed", 250);
    refs.side[0].ias_value = 280; refs.side[0].mach_value = 0.85f;
    ground_speed_knots = 486;
    guidance.selected_altitude_ft = 35000;
    fmsa_fms.phase = A380X_FMS_PHASE_CRUISE;
    fly_before(77, kord[0], kord[1], ll01[0], ll01[1]);
    run(1.5, 1);
    CHECK(a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_CRUISE);
    CHECK(strstr(a380x_fms_uplink_refusal(), "only before take-off"));
    dist = out("dist_to_dest_nm"); tod = out("tod_dist_nm"); efob = out("dest_efob_kg");
    NEAR(out("dtg_active_nm"), 77.0, 1.0);
    NEAR(dist, 77.0 + last_leg, 1.0);
    CHECK(dist == (float)a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_DEST_DIST).v);     /* as on the MFD */
    CHECK(efob > 60000.0 && efob < 100000.0);
    CHECK(efob == (float)a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_DEST_EFOB).v);
    /* from the aircraft, about 120 NM less than to the destination */
    CHECK(tod > 400.0 && dist - tod > 80.0 && dist - tod < 160.0);
    /* 50 NM on: all of them are 50 NM less */
    fly_before(27, kord[0], kord[1], ll01[0], ll01[1]);
    run(1.5, 1);
    NEAR(out("tod_dist_nm"), tod - 50.0, 1.0);
    NEAR(out("dist_to_dest_nm"), dist - 50.0, 1.0);
    NEAR(out("dtg_active_nm"), 27.0, 1.0);
    /* still at the cruise level 60 NM before the destination: the T/D is behind, where it was */
    fmsa_fpln->plan[A380X_PLAN_ACTIVE].active_leg_index = 2;
    fly_before(60, ll01[0], ll01[1], eddf[0], eddf[1]);
    run(1.5, 1);
    NEAR(out("dist_to_dest_nm"), 60.0, 1.0);
    NEAR(out("dtg_active_nm"), 60.0, 1.0);
    NEAR(out("tod_dist_nm"), 60.0 - (dist - tod), 1.0);
    CHECK(out("tod_dist_nm") < -20.0);
    /* all FMCs failed or no power: the FMS is reset, unknown until there is a plan again */
    fmsa_ctl.fmc_failed[0] = fmsa_ctl.fmc_failed[1] = fmsa_ctl.fmc_failed[2] = 1;
    run(1.5, 1);
    CHECK(unknown());
    fmsa_ctl.fmc_failed[0] = fmsa_ctl.fmc_failed[1] = fmsa_ctl.fmc_failed[2] = 0;
    run(1.5, 1);
    CHECK(unknown());
    fmsa_fms.phase = A380X_FMS_PHASE_PREFLIGHT;
    plan_route();
    fmsa_fms.phase = A380X_FMS_PHASE_CRUISE;
    fly_before(77, kord[0], kord[1], ll01[0], ll01[1]);
    run(1.5, 1);
    NEAR(out("dist_to_dest_nm"), dist, 1.0);
    NEAR(out("tod_dist_nm"), tod, 1.0);
    run(1.5, 0);
    CHECK(unknown());
}

/* ---- Cruise steps: STEP AHEAD and "Automatic Step Climb" ----------------------------------------------------- */

static const A380XFplnPlan *active_plan(void) { return a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE); }
static int temporary(void) { return fmsa_fpln->plan[A380X_PLAN_TEMPORARY].exists; }
static int steps_left(void)
{
    const A380XFplnPlan *p = active_plan();
    int i, n = 0;
    for (i = p->active_leg_index; i < p->pri.count; ++i) n += p->pri.el[i].cruise_step.valid;
    return n;
}
static int shown(MfdMsgId id) { return mfd_msg_has_id(&fmsa_fms.msgs, id); }
static double cruise_level(void) { return field(A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_CRZ_FL); }
/* A new flight in cruise at FL350 with a step at LL01, so many miles ahead of the aircraft */
static void step_flight(double alt_ft, double nm, const char *automatic)
{
    int leg;
    fmsa_plane_loaded();
    fmsa_fms.phase = A380X_FMS_PHASE_PREFLIGHT;
    plan_route();
    for (leg = 1; leg < active_plan()->pri.count && strcmp(active_plan()->pri.el[leg].ident, "LL01"); ++leg) {}
    CHECK(a380x_fpln_add_cruise_step(fmsa_fpln, A380X_PLAN_ACTIVE, leg, (float)alt_ft) == A380X_FPLN_OK);
    CHECK(a380x_fpln_tmpy_insert(fmsa_fpln, &fmsa_aircraft) == A380X_FPLN_OK);
    setting("AUTO_STEP_CLIMB", automatic);
    memset(&fcu_knob, 0, sizeof(fcu_knob));
    guidance.selected_altitude_ft = 35000;
    guidance.altitude_increment_1000 = 0;
    guidance.lateral_mode = A380X_C1_NAV;
    guidance.vertical_mode = A380X_B1_ALT;
    fmsa_fms.phase = A380X_FMS_PHASE_CRUISE;
    fly_before(nm, kord[0], kord[1], ll01[0], ll01[1]);
    run(1.5, 1);
    CHECK(steps_left() == 1 && !temporary() && cruise_level() == 350);
}
static void closer(double nm) { fly_before(nm, kord[0], kord[1], ll01[0], ll01[1]); run(1.5, 1); }
/* Within 20 NM the FMS has taken the step: the FCU at the level, one push, the new cruise level, the step gone */
static int step_taken(double alt_ft)
{
    return fcu_knob.pushes == 1 && fcu_knob.pushed_at == alt_ft && guidance.selected_altitude_ft == alt_ft && cruise_level() == alt_ft / 100.0 &&
           steps_left() == 0 && !temporary() && !shown(MFD_MSG_STEP_AHEAD) && shown(MFD_MSG_NEW_CRZ_ALT);
}

/* A step to FL370 at a waypoint so many miles before the T/D; the aircraft is 19 NM before it */
static void late_step(double before_tod_nm)
{
    A380XNavFix wpt;
    double lat, lon;
    int i;
    step_flight(37000, 60, "ENABLED");
    CHECK(a380x_fpln_drop_cruise_steps(fmsa_fpln, 0, 60000) == 1);
    a380x_geo_destination(eddf[0], eddf[1], a380x_geo_bearing_deg(eddf[0], eddf[1], ll01[0], ll01[1]),
                          out("dist_to_dest_nm") - out("tod_dist_nm") + before_tod_nm, &lat, &lon);
    CHECK(a380x_nav_make_latlon(lat, lon, "LL02", &wpt));
    for (i = 1; i < active_plan()->pri.count && strcmp(active_plan()->pri.el[i].ident, "LL01"); ++i) {}
    CHECK(a380x_fpln_next_waypoint(fmsa_fpln, A380X_PLAN_ACTIVE, 0, i, &wpt) == A380X_FPLN_OK);
    CHECK(a380x_fpln_delete_element(fmsa_fpln, A380X_PLAN_ACTIVE, 0, i + 2) == A380X_FPLN_OK);
    CHECK(a380x_fpln_tmpy_insert(fmsa_fpln, &fmsa_aircraft) == A380X_FPLN_OK);
    CHECK(a380x_fpln_add_cruise_step(fmsa_fpln, A380X_PLAN_ACTIVE, i + 1, 37000) == A380X_FPLN_OK && a380x_fpln_tmpy_insert(fmsa_fpln, &fmsa_aircraft) == A380X_FPLN_OK);
    fmsa_fpln->plan[A380X_PLAN_ACTIVE].active_leg_index = i + 1;
    fly_before(19, ll01[0], ll01[1], lat, lon);
    run(3.0, 1);
}

/* X-Plane begins a new flight with the same aircraft and does not load it again */
static void test_new_flight(void)
{
    step_flight(37000, 60, "ENABLED");
    fmsa_new_flight(); run(10.0, 1);
    CHECK(a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_CRUISE && active_plan()->pri.count > 1);        /* in the air it goes on */
    set("sim/flightmodel/failures/onground_any", 1); ground_speed_knots = 0;
    fmsa_new_flight(); run(10.0, 1);                                                                      /* on a runway, engines running */
    CHECK(a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_PREFLIGHT && !a380x_fms_uplink_refusal());
    plan_route();                                                                                        /* a plan that waits for its take-off stays */
    fmsa_new_flight(); run(10.0, 1);
    CHECK(a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_PREFLIGHT && active_plan()->pri.count > 1);
    set("sim/flightmodel/failures/onground_any", 0); ground_speed_knots = 486;
}

static void test_steps(void)
{
    static const struct { int lateral, vertical; } selected[] = {
        {A380X_C1_HDG, A380X_B1_ALT}, {A380X_C1_NAV, A380X_B1_VS}, {A380X_C1_NAV, A380X_B1_FPA}, {A380X_C1_NAV, A380X_B1_OP_CLB},
        {A380X_C1_NAV, A380X_B1_OP_DES},
    };
    MfdFmsError e;
    int i;
    /* off (the default): the message, once, and nothing else */
    step_flight(37000, 60, NULL);
    CHECK(!shown(MFD_MSG_STEP_AHEAD));
    closer(21);
    CHECK(!shown(MFD_MSG_STEP_AHEAD));
    closer(19);
    CHECK(shown(MFD_MSG_STEP_AHEAD));
    mfd_msg_remove_id(&fmsa_fms.msgs, MFD_MSG_STEP_AHEAD);
    closer(10);
    run(5.0, 1);
    CHECK(!shown(MFD_MSG_STEP_AHEAD) && fcu_knob.turned == 0 && fcu_knob.pushes == 0 && steps_left() == 1 && cruise_level() == 350);
    /* the pilot climbs: the step is done, without a TMPY, and the message is gone */
    step_flight(37000, 19, NULL);
    CHECK(shown(MFD_MSG_STEP_AHEAD));
    guidance.selected_altitude_ft = 37000;
    fmsa_on_fcu_command(A380X_FCU_ALT_PUSH);
    run(0.5, 1);
    CHECK(cruise_level() == 370 && steps_left() == 0 && !temporary() && !shown(MFD_MSG_STEP_AHEAD) && shown(MFD_MSG_NEW_CRZ_ALT));
    /* not far enough: the step stays */
    step_flight(37000, 19, NULL);
    guidance.selected_altitude_ft = 36000;
    fmsa_on_fcu_command(A380X_FCU_ALT_PUSH);
    run(0.5, 1);
    CHECK(cruise_level() == 360 && steps_left() == 1 && shown(MFD_MSG_STEP_AHEAD));
    /* on: the FMS takes the step itself */
    step_flight(37000, 60, "ENABLED");
    closer(21);
    CHECK(fcu_knob.turned == 0 && !shown(MFD_MSG_STEP_AHEAD));
    closer(19);
    run(3.0, 1);
    CHECK(step_taken(37000) && fcu_knob.turned == 20 && fcu_knob.steps == 0 && guidance.vertical_mode == A380X_B1_CLB);
    run(5.0, 1);
    CHECK(fcu_knob.pushes == 1 && fcu_knob.turned == 20);
    /* the push comes after the altitude is there, not with it */
    step_flight(37000, 60, "ENABLED");
    fly_before(19, kord[0], kord[1], ll01[0], ll01[1]);
    for (i = 0; i < 40 && guidance.selected_altitude_ft != 37000; ++i) run(0.1, 1);
    CHECK(i < 40 && fcu_knob.pushes == 0);
    run(0.4, 1);
    CHECK(fcu_knob.pushes == 0);
    run(2.0, 1);
    CHECK(step_taken(37000));
    /* down, more than one batch of detents, 1000 ft detents, and a metric level between two thousands */
    step_flight(31000, 19, "ENABLED");
    run(4.0, 1);
    CHECK(step_taken(31000) && fcu_knob.turned == 40 && guidance.vertical_mode == A380X_B1_DES && a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_CRUISE);
    step_flight(39000, 60, "ENABLED");
    guidance.altitude_increment_1000 = 1;
    closer(19);
    run(3.0, 1);
    CHECK(step_taken(39000) && fcu_knob.turned == 4 && fcu_knob.steps == 0);
    step_flight(37100, 60, "ENABLED");
    guidance.altitude_increment_1000 = 1;
    closer(19);
    run(6.0, 1);
    CHECK(step_taken(37100) && fcu_knob.turned == 3 && fcu_knob.steps == 2 && guidance.altitude_increment_1000);
    /* a fast simulation */
    frame_s = 1.6;
    step_flight(37000, 60, "ENABLED");
    closer(19);
    run(60.0, 1);
    CHECK(step_taken(37000) && fcu_knob.turned == 20);
    frame_s = 0.1;
    /* the pilot flies selected modes: the message only, also when NAV comes back later */
    for (i = 0; i < ARRAY_LEN(selected); ++i) {
        step_flight(37000, 60, "ENABLED");
        guidance.lateral_mode = (A380XC1Message)selected[i].lateral;
        guidance.vertical_mode = (A380XB1Message)selected[i].vertical;
        closer(19);
        run(3.0, 1);
        CHECK(shown(MFD_MSG_STEP_AHEAD) && fcu_knob.turned == 0 && fcu_knob.pushes == 0);
        guidance.lateral_mode = A380X_C1_NAV;
        guidance.vertical_mode = A380X_B1_ALT;
        run(3.0, 1);
        CHECK(fcu_knob.turned == 0 && fcu_knob.pushes == 0);
    }
    /* the pilot takes over before the push, and gets the detents back */
    step_flight(37100, 60, "ENABLED");
    guidance.altitude_increment_1000 = 1;
    fly_before(19, kord[0], kord[1], ll01[0], ll01[1]);
    for (i = 0; i < 60 && guidance.altitude_increment_1000; ++i) run(0.1, 1);
    CHECK(i < 60);
    guidance.vertical_mode = A380X_B1_VS;
    run(3.0, 1);
    CHECK(guidance.altitude_increment_1000 && fcu_knob.pushes == 0 && shown(MFD_MSG_STEP_AHEAD));
    /* an FCU that does not answer: no push, and it is left alone */
    step_flight(37000, 60, "ENABLED");
    fcu_knob.dead = 1;
    closer(19);
    run(30.0, 1);
    fcu_knob.dead = 0;
    run(5.0, 1);
    CHECK(fcu_knob.turned == 0 && fcu_knob.pushes == 0 && steps_left() == 1 && shown(MFD_MSG_STEP_AHEAD));
    /* the same level on the next flight is announced again */
    step_flight(37000, 19, NULL);
    CHECK(shown(MFD_MSG_STEP_AHEAD));
    /* in climb there is nothing to announce yet */
    step_flight(37000, 60, "ENABLED");
    CHECK(a380x_fms_enter(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_CRZ_FL, 360, &e));
    fmsa_fms.phase = A380X_FMS_PHASE_CLIMB;
    closer(19);
    CHECK(a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_CLIMB && !shown(MFD_MSG_STEP_AHEAD) && fcu_knob.turned == 0);
    /* a step the aircraft would not finish before the T/D */
    step_flight(37000, 60, "ENABLED");
    CHECK(a380x_fpln_drop_cruise_steps(fmsa_fpln, 0, 60000) == 1);
    for (i = active_plan()->pri.count - 1; i > 0 && a380x_fpln_is_disco(&active_plan()->pri.el[i]); --i) {}
    CHECK(a380x_fpln_add_cruise_step(fmsa_fpln, A380X_PLAN_ACTIVE, i, 37000) == A380X_FPLN_OK && a380x_fpln_tmpy_insert(fmsa_fpln, &fmsa_aircraft) == A380X_FPLN_OK);
    fmsa_fpln->plan[A380X_PLAN_ACTIVE].active_leg_index = i;
    fly_before(15, ll01[0], ll01[1], eddf[0], eddf[1]);
    run(3.0, 1);
    CHECK(a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_CRUISE && out("tod_dist_nm") < 0 && steps_left() == 1 &&
          !shown(MFD_MSG_STEP_AHEAD) && fcu_knob.turned == 0);
    /* the climb takes 20 NM: it ends 70 and 40 NM before the T/D, the second is left out */
    late_step(90);
    CHECK(step_taken(37000));
    late_step(60);
    CHECK(steps_left() == 1 && !shown(MFD_MSG_STEP_AHEAD) && fcu_knob.turned == 0 && cruise_level() == 350);
    /* engine out: every step goes, in the plan the aircraft flies and in the one being edited */
    step_flight(37000, 60, NULL);
    CHECK(a380x_fpln_add_cruise_step(fmsa_fpln, A380X_PLAN_ACTIVE, active_plan()->pri.count - 1, 39000) == A380X_FPLN_OK && temporary());
    CHECK(fmsa_hk_delete_cruise_steps(fmsa_fpln) == 1 && steps_left() == 0);
    for (i = 0; i < fmsa_fpln->plan[A380X_PLAN_TEMPORARY].pri.count; ++i) CHECK(!fmsa_fpln->plan[A380X_PLAN_TEMPORARY].pri.el[i].cruise_step.valid);
    setting("AUTO_STEP_CLIMB", NULL);
    test_new_flight();
    guidance.lateral_mode = A380X_C1_NONE;
    guidance.vertical_mode = A380X_B1_NONE;
}

/* The names the flyPad looks up (a380x_efb_flypad.inc fp_native_names) */
static void test_names(void)
{
    static const char *const names[] = {"dest_efob_kg", "dist_to_dest_nm", "tod_dist_nm", "dtg_active_nm"};
    char full[96];
    int i;
    for (i = 0; i < ARRAY_LEN(names); ++i) {
        MockRef *r;
        snprintf(full, sizeof(full), "a380x/xp12/fms/%s", names[i]);
        r = XPLMFindDataRef(full);
        CHECK(r && (r->types & xplmType_Float) && !r->writable && isnan(XPLMGetDataf(r)));
    }
}

/* ---- HISTORY winds (WIND page): recorded in the descent, kept between sessions ------------------------ */

static void test_history_winds(void)
{
    A380XFplnWindEntry *h = fmsa_fpln->history_wind;
    const A380XFmgcInputs in = fmsa_fmgc_in;
    const A380XFmsInputs fi = fmsa_in;
    char path[600];
    snprintf(path, sizeof(path), "%sA380X-XP12_history_wind.prf", xplane_root);
    remove(path);
    memset(h, 0, sizeof(fmsa_fpln->history_wind));
    fmsa_history_load();                             /* no file yet */
    CHECK(!h[0].valid && !h[1].valid);
    fmsa_fmgc_in.phase = A380X_FMS_PHASE_DESCENT;
    fmsa_fmgc_in.cruise_alt_ft = 39000.0;
    fmsa_in.wind_valid = 1; fmsa_in.wind_dir_true_deg = 281.0; fmsa_in.wind_speed_kt = 88.0;
    fmsa_hist_prev_alt = 39000.0;
    fmsa_in.baro_alt_ft = 38700.0; fmsa_history_winds();
    fmsa_in.wind_dir_true_deg = 250.0; fmsa_in.wind_speed_kt = 40.0;
    fmsa_in.baro_alt_ft = 4000.0; fmsa_history_winds();   /* moved on the map: nothing */
    CHECK(!h[1].valid && !h[2].valid && !h[3].valid);
    fmsa_hist_prev_alt = 25100.0;
    fmsa_in.baro_alt_ft = 24990.0; fmsa_history_winds();
    CHECK(h[0].valid && h[0].alt_ft == 39000.0f && h[1].valid && h[1].spd_kt == 40.0f && !h[2].valid);
    memset(h, 0, sizeof(fmsa_fpln->history_wind));
    fmsa_history_load();
    CHECK(h[0].valid && h[0].alt_ft == 39000.0f && h[0].dir_true == 281.0f && h[0].spd_kt == 88.0f);
    CHECK(h[1].valid && h[1].alt_ft == 25000.0f && h[1].dir_true == 250.0f && !h[2].valid && !h[3].valid);
    write_file(xplane_root, "A380X-XP12_history_wind.prf", "1 39000 400 50\nrubbish\n");   /* a damaged file */
    memset(h, 0, sizeof(fmsa_fpln->history_wind));
    fmsa_history_load();
    CHECK(!h[0].valid && !h[1].valid);
    remove(path);
    fmsa_fmgc_in = in;
    fmsa_in = fi;
}

#ifndef A380X_FMS_FIXTURE_ONLY   /* test_xpkit_nd_data.c uses the mock X-Plane above */
/* ---- FCU values typed on the MFD's FCU BKUP page ---------------------------------------------------- */

static void test_fcu_typed(void)
{
    static const struct { unsigned cmd; int window; double value; } t[] = {
        {A380X_FCUB_C_SET_SPEED, A380X_AFS_SET_SPEED, 285}, {A380X_FCUB_C_SET_MACH, A380X_AFS_SET_MACH, 0.84},
        {A380X_FCUB_C_SET_HEADING, A380X_AFS_SET_HEADING, 270}, {A380X_FCUB_C_SET_ALTITUDE, A380X_AFS_SET_ALTITUDE, 12300},
        {A380X_FCUB_C_SET_VS, A380X_AFS_SET_VS, -700}, {A380X_FCUB_C_SET_FPA, A380X_AFS_SET_FPA, -3},
    };
    int i;
    fcu_typed.count = 0;
    for (i = 0; i < ARRAY_LEN(t); ++i) {
        fmsa_sys_command(NULL, MFD_CAPT, t[i].cmd, t[i].value);
        CHECK(fcu_typed.count == i + 1 && fcu_typed.which == t[i].window);
        NEAR(fcu_typed.value, t[i].value, 1e-9);
    }
}

/* ---- X-Plane's transponder and ours ------------------------------------------------------------------ */

static int xpdr_mode(void) { return (int)raw_of("sim/cockpit2/radios/actuators/transponder_mode")->v[0]; }
static void xpdr_outside(int mode) { set("sim/cockpit2/radios/actuators/transponder_mode", mode); }
static void xpdr_run(double seconds, int powered, int on_ground)
{
    int n = (int)(seconds / 0.05 + 0.5);
    while (n-- > 0) {
        mock_clock += 0.05f;
        if (xpdr.late == 2) { xpdr.late = 1; xpdr_outside(3); }     /* X-Plane's own idea of it, a frame later */
        survh_update(powered, on_ground);
    }
}
/* X-Plane's mode, our three selections, and how often we have written since the last look. */
static int xpdr_is(int mode, int on, int altitude, int tcas, int writes)
{
    int same = xpdr_mode() == mode && survh_state[SURV_XPDR_AUTO] == on && survh_state[SURV_ALT_RPTG] == altitude
        && survh_state[SURV_TCAS_LEVEL] == tcas && xpdr.writes == writes;
    if (!same) printf("mode %d auto %d altitude %d tcas %d writes %d\n", xpdr_mode(), survh_state[SURV_XPDR_AUTO],
                      survh_state[SURV_ALT_RPTG], survh_state[SURV_TCAS_LEVEL], xpdr.writes);
    xpdr.writes = 0;
    return same;
}

/* A client that knows one number and writes it every second, whatever happens. */
static void xpdr_client(int number, int seconds, int on_ground)
{
    while (seconds-- > 0) { xpdr_outside(number); xpdr_run(1.0, 1, on_ground); }
}

static void test_transponder(void)
{
    static const int turning[] = {6, 3, 2, 1};
    int i;
    xpdr.writes = 0;
    xpdr_outside(1);
    survh_defaults(0);
    xpdr_run(0.5, 1, 1); CHECK(xpdr_is(5, 1, 1, 2, 1));
    xpdr_outside(3);                                             /* X-Plane sets its panel up for the flight */
    xpdr_run(1.0, 1, 1); CHECK(xpdr_is(5, 1, 1, 2, 1));
    xpdr_run(3.0, 1, 1); CHECK(xpdr_is(5, 1, 1, 2, 0));
    xpdr_run(1.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 1));          /* lift-off, touchdown */
    xpdr_run(1.0, 1, 1); CHECK(xpdr_is(5, 1, 1, 2, 1));
    /* standby from a pilot client stays standby through the lift-off, on every screen */
    xpdr_outside(1);
    xpdr_run(0.2, 1, 1); CHECK(xpdr_is(1, 1, 1, 2, 0));
    xpdr_run(0.3, 1, 1); CHECK(xpdr_is(1, 0, 1, 2, 0));
    CHECK(XPLMGetDatai(XPLMFindDataRef("a380x/xp12/surv/xpdr_auto")) == 0);
    xpdr_run(5.0, 1, 0); CHECK(xpdr_is(1, 0, 1, 2, 0));
    xpdr_run(5.0, 1, 1); CHECK(xpdr_is(1, 0, 1, 2, 0));
    /* its "mode C" on the ground: on, X-Plane's value untouched, and in the air what the cockpit has selected */
    xpdr_outside(3);
    xpdr_run(5.0, 1, 1); CHECK(xpdr_is(3, 1, 1, 2, 0));
    xpdr_run(5.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 1));
    /* the same in the air */
    xpdr_outside(0); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(0, 0, 1, 2, 0));
    xpdr_outside(3); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 1));
    /* one that insists on its number is given in to, but that is no new wish: our selectors stay */
    xpdr_outside(3); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(3, 1, 1, 2, 0));
    xpdr_outside(3); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(3, 1, 1, 2, 0));
    xpdr_run(1.0, 1, 1); CHECK(xpdr_is(5, 1, 1, 2, 1));
    for (i = 2; i <= 5; ++i) if (i != 4) {                      /* on, mode C, ground */
        xpdr_client(i, 10, 1); CHECK(xpdr_is(i, 1, 1, 2, 0));
        xpdr_client(i, 30, 0); CHECK(xpdr.writes <= 2); xpdr.writes = 0; CHECK(xpdr_is(i, 1, 1, 2, 0));
        xpdr_client(i, 10, 1); CHECK(xpdr_is(i, 1, 1, 2, 1));
        xpdr_run(1.0, 1, 0); xpdr.writes = 0; CHECK(xpdr_is(7, 1, 1, 2, 0));     /* the client is gone */
        xpdr_run(1.0, 1, 1); CHECK(xpdr_is(5, 1, 1, 2, 1));
    }
    xpdr_client(3, 5, 0); xpdr.writes = 0;                      /* standby in the cockpit, then its "mode C" again: on, as selected */
    survh_set(SURV_XPDR_AUTO, 0); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(1, 0, 1, 2, 1));
    xpdr_outside(3); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 1));
    /* a panel with all positions */
    xpdr_outside(6); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(6, 1, 1, 1, 0));
    xpdr_outside(2); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(2, 1, 0, 0, 0));
    xpdr_outside(7); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 0));
    xpdr_outside(3); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(3, 1, 1, 0, 0));
    xpdr_outside(2); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(2, 1, 0, 0, 0));
    xpdr_run(1.0, 1, 1); CHECK(xpdr_is(5, 1, 0, 0, 1));          /* and at touchdown and lift-off what was chosen last */
    xpdr_run(1.0, 1, 0); CHECK(xpdr_is(2, 1, 0, 0, 1));
    xpdr_outside(7); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 0));
    /* turned through the positions in between: only the last one was meant */
    for (i = 0; i < ARRAY_LEN(turning); ++i) { xpdr_outside(turning[i]); xpdr_run(0.15, 1, 0); }
    xpdr_run(1.0, 1, 0); CHECK(xpdr_is(1, 0, 1, 2, 0));
    xpdr_outside(7); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 0));
    xpdr_outside(4); xpdr_run(2.0, 1, 0); CHECK(xpdr_is(4, 1, 1, 2, 0));   /* its test function */
    xpdr_outside(7); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 0));
    /* our own selectors as before: once, at once */
    survh_set(SURV_XPDR_AUTO, 0); xpdr_run(0.05, 1, 0); CHECK(xpdr_is(1, 0, 1, 2, 1));
    xpdr_run(2.0, 1, 0); CHECK(xpdr_is(1, 0, 1, 2, 0));
    survh_set(SURV_XPDR_AUTO, 1); survh_set(SURV_TCAS_LEVEL, 1); xpdr_run(0.05, 1, 0); CHECK(xpdr_is(6, 1, 1, 1, 1));
    survh_set(SURV_TCAS_LEVEL, 2); xpdr_run(1.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 1));
    /* no power, or a failed transponder: whatever X-Plane does with its own then, the selection comes back with the power */
    xpdr_run(0.05, 0, 0); CHECK(xpdr_is(0, 1, 1, 2, 1));
    xpdr_outside(1); xpdr_run(5.0, 0, 0); CHECK(xpdr_is(1, 1, 1, 2, 0));
    xpdr_outside(3); xpdr_run(5.0, 0, 0); CHECK(xpdr_is(3, 1, 1, 2, 0));    /* long after our last write */
    xpdr_outside(1); xpdr_run(5.0, 0, 0); CHECK(xpdr_is(1, 1, 1, 2, 0));
    xpdr_run(1.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 1));
    set("sim/operation/failures/rel_xpndr", 6); xpdr_run(2.0, 1, 0); CHECK(xpdr_is(0, 1, 1, 2, 1));
    set("sim/operation/failures/rel_xpndr", 0); xpdr_run(2.0, 1, 0); CHECK(xpdr_is(7, 1, 1, 2, 1));
    xpdr_run(0.05, 0, 1); xpdr_run(2.0, 1, 1); CHECK(xpdr_is(5, 1, 1, 2, 2));
    /* an X-Plane that knows no TA/RA: written once, its answer is no wish, now or a frame later */
    xpdr.at_most = 5;
    xpdr_run(5.0, 1, 0); CHECK(xpdr_is(3, 1, 1, 2, 1));
    xpdr_run(5.0, 1, 1); CHECK(xpdr_is(5, 1, 1, 2, 1));
    xpdr.late = 1;
    xpdr_run(5.0, 1, 0); CHECK(xpdr_is(3, 1, 1, 2, 1));
    xpdr.at_most = 7; xpdr.late = 0;
    /* the next flight: X-Plane's own start position is no wish, and ours goes out again */
    xpdr_run(1.0, 1, 1); CHECK(xpdr_is(5, 1, 1, 2, 1));
    survh_new_flight(); xpdr_run(0.1, 1, 1); xpdr_outside(1); xpdr_run(5.0, 1, 1); CHECK(xpdr_is(5, 1, 1, 2, 1));
    xpdr_outside(1); xpdr_run(1.0, 1, 1); CHECK(xpdr_is(1, 0, 1, 2, 0));
    survh_defaults(1); xpdr_run(5.0, 1, 1); CHECK(survh_state[SURV_XPDR_AUTO] == 0 && xpdr_mode() == 1);   /* cold and dark */
    survh_defaults(fmsa_cold_and_dark);
}

/* An ATIS tells the wind against magnetic north, as the runways have their numbers and the PERF APPR page wants it; X-Plane counts it from true north. */
static float atis_wind;
static int atis_weather(double lat, double lon, double m, XPLMWeatherInfo_t *w)
{ (void)lat; (void)lon; (void)m; w->wind_dir_alt = atis_wind; w->wind_spd_alt = 10.0f; w->pressure_sl = 101325.0f; w->visibility = 10000.0f; return 1; }
static void test_atis(void)
{
    sys_weather_at = atis_weather;
    atis_wind = 280; atis_build(1, "KORD", A380X_ATIS_ARR); CHECK(strstr(atis_answer.text, "WIND 284 DEG 19 KT"));   /* 4.25 west */
    atis_wind = 2; atis_build(2, "EDDF", A380X_ATIS_DEP); CHECK(strstr(atis_answer.text, "DEP RWY 36") && strstr(atis_answer.text, "WIND 358 DEG 19 KT"));   /* 4 east */
    atis_wind = 4; atis_build(3, "EDDF", A380X_ATIS_DEP); CHECK(strstr(atis_answer.text, "WIND 360 DEG 19 KT"));
    sys_weather_at = NULL;
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: test_fms_adapter <work folder> [X-Plane root]\n"); return 2; }
    write_navdata(argv[1]);
    snprintf(xplane_root, sizeof(xplane_root), "%s/", argv[1]);
    setting("CONFIG_THR_RED_ALT", "1000");
    setting("CONFIG_ACCEL_ALT", "3000");
    setting("CONFIG_ENG_OUT_ACCEL_ALT", "1200");
    setting("CONFIG_USING_METRIC_UNIT", "false");
    XPLMCreateCommand("a380x/xp12/fcu/altitude_up", ""); XPLMCreateCommand("a380x/xp12/fcu/altitude_down", "");
    XPLMCreateCommand("a380x/xp12/fcu/altitude_push", ""); XPLMCreateCommand("a380x/xp12/fcu/altitude_step_toggle", "");
    CHECK(!a380x_fms_airport_text("EDDF", (char[200]){""}, 200));      /* asked before the FMS is there */
    fms_start();
    test_names();
    test_airports();
    if (argc > 2) test_real_airports(argv[2]);
    test_settings();
    test_route();
    test_steps();
    test_history_winds();
    test_fcu_typed();
    test_transponder();
    test_atis();
    fms_stop();
    CHECK(active_refs() == 0);
    CHECK(!a380x_fms_airport_text("EDDF", (char[200]){""}, 200));
    if (g_fail) {
        printf("test_fms_adapter: %d of %d checks FAILED\n", g_fail, g_checks);
        return 1;
    }
    printf("test_fms_adapter: %d checks OK\n", g_checks);
    return 0;
}
#endif
