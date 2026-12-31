/* SPDX-License-Identifier: GPL-3.0-or-later
 * From the pilot's press to the cab at door U1L and back, at real stands, with the code that flies: a380x_jetway.inc with its worker, and A380XGround with its
 * drawing. Around them the checker's own X-Plane: a round earth, values that answer only in their own type, commands with handlers, objects that load late,
 * and the airport's bridges of test_jetway_world.h. */
/* with: ../ground/A380XGround.c a380x_efb_core.c */
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "XPLMDataAccess.h"
#include "XPLMGraphics.h"
#include "XPLMInstance.h"
#include "XPLMPlanes.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMScenery.h"
#include "XPLMUtilities.h"
#include "a380x_efb.h"
#include "test_jetway_world.h"
#include "../ground/a380x_ground_model.h"
#include "../ground/upper_bridge.h"

int XPluginStart(char *name, char *signature, char *description);      /* A380XGround.c */
void XPluginStop(void);
int XPluginEnable(void);
void XPluginDisable(void);
void XPluginReceiveMessage(XPLMPluginID from, int message, void *param);

static long checks, failed;
static const char *scene = "";
static double now;               /* seconds of the clock since the start */
#define CHECK(c) do { static int said; ++checks; if (!(c)) { ++failed; if (said++ < 3) printf("line %d, %s, %.1f s: %s\n", __LINE__, scene, now, #c); } } while (0)
#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define RAD UB_RAD

/* ---- Stands out of X-Plane's own apt.dat ------------------------------------------------------------------------------------------------------ */
typedef struct { double lat, lon, h; int style, size; double len, cab; } Row;
typedef struct {
    const char *icao, *name;
    double lat, lon, h;          /* row 1300: where the nose wheel stands */
    int sam[2], xp[2];           /* a bridge comes to M1L, M2L: with openSAM, by X-Plane alone */
    int upper;                   /* ours finds room */
    int n; Row row[6];
} Stand;
enum { S_G19, S_G18, S_E5, S_A7, S_303, S_246, S_79, S_105, S_EMPTY, S_12, S_120A, S_RIGHT, S_267, STANDS };
static const Stand stands[STANDS] = {
    {"WSSS", "G19", 1.34224200, 103.98586100, -158.60, {1, 0}, {1, 0}, 1, 4,
     {{1.3420963, 103.9860433, 314.7, 0, 0, 13.92, 284.3}, {1.3421093, 103.9861546, 5.4, 0, 0, 11.61, 278.5}, {1.3423131, 103.9852657, 326.3, 0, 1, 19.13, 284.3}, {1.3424096, 103.9854019, 13.5, 0, 0, 12.52, 339.5}}},
    {"WSSS", "G18", 1.34195000, 103.98656800, -154.80, {1, 1}, {1, 0}, 1, 4,
     {{1.3417429, 103.9867389, 341.2, 0, 1, 19.05, 284.3}, {1.3418080, 103.9868059, 12.6, 0, 2, 13.95, 317.3}, {1.3420963, 103.9860433, 314.7, 0, 0, 13.92, 284.3}, {1.3421093, 103.9861546, 5.4, 0, 0, 11.61, 278.5}}},
    {"WSSS", "E5", 1.35554700, 103.99270400, 349.10, {1, 1}, {1, 1}, 1, 6,
     {{1.3560650, 103.9931068, 118.6, 0, 1, 13.15, 72.4}, {1.3559529, 103.9931060, 100.4, 0, 11, 10.32, 75.9}, {1.3556227, 103.9925044, 118.5, 0, 0, 12.42, 67.4},
      {1.3555144, 103.9925020, 129.5, 0, 11, 13.29, 85.8}, {1.3552688, 103.9920586, 137.3, 0, 0, 9.51, 112.4}, {1.3551689, 103.9920213, 142.4, 0, 10, 12.17, 124.2}}},
    {"LTFM", "A7-(F)", 41.25821000, 28.73536700, 107.90, {1, 1}, {1, 1}, 1, 6,
     {{41.2584751, 28.7355336, 218.4, 2, 12, 20.22, 201.8}, {41.2584751, 28.7355336, 281.1, 2, 2, 18.88, 270.7}, {41.2577697, 28.7352128, 205.0, 2, 12, 20.44, 177.5},
      {41.2577697, 28.7352128, 269.9, 2, 3, 22.30, 222.8}, {41.2583564, 28.7356818, 241.3, 2, 3, 19.22, 202.1}, {41.2576563, 28.7354227, 241.1, 2, 3, 21.30, 189.1}}},
    {"EGLL", "303", 51.46862500, -0.45571400, 359.50, {1, 1}, {1, 1}, 1, 4,
     {{51.4686972, -0.4548275, 126.0, 0, 1, 13.63, 114.9}, {51.4686990, -0.4561284, 130.2, 0, 12, 12.45, 107.7}, {51.4687551, -0.4560899, 104.3, 0, 1, 14.56, 93.7}, {51.4686232, -0.4549654, 129.5, 0, 12, 16.67, 111.9}}},
    {"EGLL", "246", 51.47188200, -0.44235600, -90.00, {1, 1}, {1, 1}, 1, 6,
     {{51.4715625, -0.4423155, 82.8, 0, 1, 13.84, 37.8}, {51.4716371, -0.4424933, 40.5, 0, 12, 15.46, 22.5}, {51.4723562, -0.4423596, 26.3, 0, 12, 16.67, 37.0},
      {51.4724120, -0.4425047, 32.3, 0, 1, 20.97, 358.9}, {51.4721239, -0.4435632, 214.7, 0, 2, 16.16, 173.1}, {51.4716366, -0.4425601, 25.4, 0, 1, 17.79, 7.0}}},
    {"CYYC", "Gate 79", 51.12810800, -114.00331300, -102.70, {0, 0}, {1, 0}, 1, 5,                                   /* openSAM says "can dock", and none comes */
     {{51.1289472, -114.0031870, 65.5, 0, 2, 20.87, 349.9}, {51.1287650, -114.0032431, 121.8, 0, 1, 21.38, 30.4}, {51.1277241, -114.0033836, 351.6, 0, 2, 20.63, 15.3},
      {51.1276436, -114.0033097, 16.1, 0, 2, 23.09, 353.4}, {51.1281964, -114.0046617, 170.3, 0, 1, 16.37, 131.3}}},
    {"ULLI", "105", 59.79958200, 30.26801100, 106.20, {1, 1}, {1, 0}, 1, 4,                                             /* two bridges for one door: openSAM sends both, X-Plane one */
     {{59.7997019, 30.2683632, 263.7, 2, 2, 17.53, 197.2}, {59.7998192, 30.2682044, 300.8, 2, 2, 17.99, 257.2}, {59.7990157, 30.2675547, 273.7, 2, 1, 15.10, 220.0}, {59.7988632, 30.2678723, 249.1, 2, 2, 21.06, 211.3}}},
    {"ZZZZ", "Gate 1", 10.0, 20.0, 80.0, {0, 0}, {0, 0}, 0, 0, {{0}}},                                                    /* no bridge anywhere */
    {"VOKN", "12", 11.91513700, 75.54872500, 158.20, {1, 1}, {1, 0}, 0, 3,                                               /* only for the hint: 2 m further ahead there is room for ours, but none for the one at M2L */
     {{11.9152826, 75.5490441, 354.2, 1, 3, 23.07, 263.4}, {11.9151448, 75.5490090, 302.6, 1, 3, 21.46, 253.7}, {11.9148558, 75.5482341, 288.1, 1, 3, 19.72, 198.8}}},
    {"UUEE", "120A", 55.97837800, 37.41869100, 304.70, {1, 1}, {1, 0}, 0, 5,                                             /* only for the vehicles: the neighbour's bridge stands ahead on the right */
     {{55.9790753, 37.4181405, 103.0, 2, 1, 26.08, 33.8}, {55.9785200, 37.4186652, 52.9, 2, 2, 30.79, 348.5}, {55.9782206, 37.4184003, 77.0, 2, 1, 19.66, 54.5},
      {55.9781516, 37.4183246, 132.0, 2, 1, 17.92, 58.5}, {55.9781104, 37.4176414, 116.6, 2, 1, 17.31, 86.6}}},
    {"ZZZR", "Gate 2", 55.97837800, 57.41869100, 304.70, {0, 0}, {0, 0}, 0, 1, {{55.9785200, 57.4186652, 52.9, 2, 2, 30.79, 348.5}}},      /* .. and it is the only one */
    {"RKSI", "267", 37.46898100, 126.43883900, -134.10, {1, 0}, {1, 1}, 0, 4,                                             /* only for the forecast: openSAM does not see the one for M2L */
     {{37.4685637, 126.4389992, 338.4, 1, 3, 18.56, 332.1}, {37.4692139, 126.4382787, 337.1, 1, 3, 20.83, 321.2}, {37.4692481, 126.4383477, 356.4, 1, 13, 22.73, 324.3},
      {37.4686304, 126.4390656, 355.5, 1, 13, 17.26, 342.5}}},
};

/* ---- The earth, and X-Plane's grid on it ------------------------------------------------------------------------------------------------------- */
#define EARTH_A 6378137.0
#define EARTH_E2 0.00669437999014
static struct { double lat, lon, o[3], e[3], n[3], u[3]; } grid;
static void earth(double lat, double lon, double alt, double v[3])
{
    const double s = sin(lat * RAD), c = cos(lat * RAD), w = EARTH_A / sqrt(1.0 - EARTH_E2 * s * s);
    v[0] = (w + alt) * c * cos(lon * RAD); v[1] = (w + alt) * c * sin(lon * RAD); v[2] = (w * (1.0 - EARTH_E2) + alt) * s;
}
static void grid_at(double lat, double lon)
{
    const double s = sin(lat * RAD), c = cos(lat * RAD), sl = sin(lon * RAD), cl = cos(lon * RAD);
    grid.lat = lat; grid.lon = lon;
    earth(lat, lon, 0.0, grid.o);
    grid.e[0] = -sl; grid.e[1] = cl; grid.e[2] = 0.0; grid.n[0] = -s * cl; grid.n[1] = -s * sl; grid.n[2] = c; grid.u[0] = c * cl; grid.u[1] = c * sl; grid.u[2] = s;
}
static double dot(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void to_local(double lat, double lon, double alt, double *x, double *y, double *z)
{
    double v[3];
    int i;
    earth(lat, lon, alt, v);
    for (i = 0; i < 3; ++i) v[i] -= grid.o[i];
    *x = dot(v, grid.e); *y = dot(v, grid.u); *z = -dot(v, grid.n);
}
static void to_world(double x, double y, double z, double *lat, double *lon, double *alt)
{
    double v[3], p, la, w = 0.0;
    int i;
    for (i = 0; i < 3; ++i) v[i] = grid.o[i] + x * grid.e[i] + y * grid.u[i] - z * grid.n[i];
    p = hypot(v[0], v[1]); la = atan2(v[2], p * (1.0 - EARTH_E2));
    for (i = 0; i < 8; ++i) { w = EARTH_A / sqrt(1.0 - EARTH_E2 * sin(la) * sin(la)); la = atan2(v[2] + EARTH_E2 * w * sin(la), p); }
    *lat = la / RAD; *lon = atan2(v[1], v[0]) / RAD; *alt = p / cos(la) - w;
}
/* Metres in a degree at a place */
static double per_lat(double lat) { const double s = sin(lat * RAD), w = 1.0 - EARTH_E2 * s * s; return EARTH_A * (1.0 - EARTH_E2) / (w * sqrt(w)) * RAD; }
static double per_lon(double lat) { const double s = sin(lat * RAD); return EARTH_A / sqrt(1.0 - EARTH_E2 * s * s) * cos(lat * RAD) * RAD; }

/* ---- What there is, and how it stands ------------------------------------------------------------------------------------------------------------ */
enum { P_AVIONICS = 1, P_GROUND, P_SAM };
enum { MODE_SAM, MODE_SAM_WRONG, MODE_SAM_56, MODE_GUESS, MODE_XPLANE, MODES };      /* openSAM with its list corrected, not corrected, 5.6; not managing X-Plane's bridges; none */
static const char *const mode_names[MODES] = {"openSAM", "openSAM, wrong list", "openSAM 5.6", "openSAM that leaves X-Plane's bridges alone", "X-Plane alone"};
static char root[700];           /* X-Plane's folder of the test */
static World w;
static struct {
    int stand; double ahead, side, turn, speed, sink;      /* the aircraft from the stand's mark: metres ahead and to the right, degrees; m/s; how deep it sits */
    double lat, lon, alt, x, y, z, psi;
    int beacon, engines[16], replay, paused, ground; double rate;
    int sam_there, sam_runs, sam_first, drawer_runs, no_toggle, no_terrain, no_files, bare;      /* sam_first: its handler comes before ours; bare: no pictures of X-Plane's bridges */
    double slope_e, slope_n;
    double door[20]; int want[20];
    double slow;                                                                            /* seconds the worker needs */
    int real;                                                                               /* it is a real thread */
    char upper[8]; unsigned revision;
    int calls, wrong_type, opened[20], orders; char said[20000], notice[200], refusal[200], status_line[200]; int notices, refusals;
    int jumps; double way, replayed, ground_came, stopped;                                                                 /* of our bridge while it stood parked; metres its cab has gone */
} a;

static double ground_alt(double lat, double lon)
{
    const Stand *s = &stands[a.stand];
    return 25.0 + a.slope_e * (lon - s->lon) * per_lon(s->lat) + a.slope_n * (lat - s->lat) * per_lat(s->lat);
}
static void aircraft_place(void)
{
    const Stand *s = &stands[a.stand];
    const double h = s->h + a.turn, c = cos(s->h * RAD), q = sin(s->h * RAD), back = UB_NOSE_Z - UB_REF_Z;
    const double n = a.ahead * c - a.side * q - back * cos(h * RAD), e = a.ahead * q + a.side * c - back * sin(h * RAD);
    double xn, yn, zn;
    a.lat = s->lat + n / per_lat(s->lat); a.lon = s->lon + e / per_lon(s->lat);
    a.alt = ground_alt(a.lat, a.lon) + 5.44 - a.sink + (a.ground ? 0.0 : 500.0);
    to_local(a.lat, a.lon, a.alt, &a.x, &a.y, &a.z);
    to_local(a.lat + 0.001, a.lon, a.alt, &xn, &yn, &zn);
    a.psi = h + atan2(xn - a.x, a.z - zn) / RAD;
}

/* ---- XPLM: values ---------------------------------------------------------------------------------------------------------------------------------- */
typedef struct {
    char name[56]; XPLMDataTypeID type; int there, own;
    XPLMGetDatai_f i; XPLMGetDataf_f f; XPLMGetDatad_f d; XPLMGetDatavi_f vi; XPLMGetDatavf_f vf; void *refcon;
    double (*sim)(int index);
} Value;
static Value values[96];
static int n_values;
static double v_lat(int i) { (void)i; return a.lat; }
static double v_lon(int i) { (void)i; return a.lon; }
static double v_alt(int i) { (void)i; return a.alt; }
static double v_x(int i) { (void)i; return a.x; }
static double v_y(int i) { (void)i; return a.y; }
static double v_z(int i) { (void)i; return a.z; }
static double v_psi(int i) { (void)i; return fmod(a.psi + 720.0, 360.0); }
static double v_true(int i) { (void)i; return fmod(stands[a.stand].h + a.turn + 720.0, 360.0); }
static double v_theta(int i) { (void)i; return -0.85; }
static double v_zero(int i) { (void)i; return 0.0; }
static double v_grid_lat(int i) { (void)i; return grid.lat; }
static double v_grid_lon(int i) { (void)i; return grid.lon; }
static double v_replay(int i) { (void)i; return a.replay; }
static double v_beacon(int i) { (void)i; return a.beacon; }
static double v_engines(int i) { return i < 4 ? a.engines[i] : 0; }
static double v_speed(int i) { (void)i; return fabs(a.speed) * 1.94384; }
static double v_status(int i) { (void)i; return a.sam_runs ? w_status(&w) : 0; }
static double v_number(int i) { (void)i; return a.sam_runs ? w_number(&w) : 0; }
static double v_docked(int i) { return a.sam_runs && i < 2 ? w_docked(&w, i) : 0; }
static double v_managed(int i) { (void)i; return a.sam_runs && w.managed; }
static double v_api(int i) { (void)i; return a.sam_runs ? w_api(&w) : 0; }
static double v_in(int i);
static double v_out(int i);
static const struct { const char *name; XPLMDataTypeID type; double (*sim)(int); } known[] = {      /* names and types: X-Plane's DataRefs.txt */
    {"sim/flightmodel/position/latitude", xplmType_Double, v_lat}, {"sim/flightmodel/position/longitude", xplmType_Double, v_lon}, {"sim/flightmodel/position/elevation", xplmType_Double, v_alt},
    {"sim/flightmodel/position/local_x", xplmType_Double, v_x}, {"sim/flightmodel/position/local_y", xplmType_Double, v_y}, {"sim/flightmodel/position/local_z", xplmType_Double, v_z},
    {"sim/flightmodel/position/psi", xplmType_Float, v_psi}, {"sim/flightmodel/position/true_psi", xplmType_Float, v_true}, {"sim/flightmodel/position/theta", xplmType_Float, v_theta},
    {"sim/flightmodel/position/phi", xplmType_Float, v_zero}, {"sim/flightmodel/position/lat_ref", xplmType_Float, v_grid_lat}, {"sim/flightmodel/position/lon_ref", xplmType_Float, v_grid_lon},
    {"sim/time/is_in_replay", xplmType_Int, v_replay}, {"sim/cockpit2/switches/beacon_on", xplmType_Int, v_beacon}, {"sim/flightmodel2/engines/engine_is_burning_fuel", xplmType_IntArray, v_engines},
    {"sim/cockpit2/gauges/indicators/ground_speed_kt", xplmType_Float, v_speed},
    {"opensam/jetway/status", xplmType_Int, v_status}, {"opensam/jetway/number", xplmType_Int, v_number}, {"opensam/jetway/door/status", xplmType_IntArray, v_docked},
    {"opensam/manage_xp12_jetways", xplmType_Int, v_managed}, {"opensam/api/jw/state", xplmType_Int, v_api},
    {"a380x/xp12/ground/in", xplmType_FloatArray, v_in}, {"a380x/xp12/ground/out", xplmType_FloatArray, v_out}, {"a380x/xp12/pushback/steer_deg", xplmType_Float, v_zero},
};
static Value *value_named(const char *name)
{
    int i;
    for (i = 0; i < n_values; ++i) if (!strcmp(values[i].name, name)) return &values[i];
    if (n_values == ARRAY_LEN(values)) exit(3);
    snprintf(values[n_values].name, sizeof(values[0].name), "%s", name);
    return &values[n_values++];
}
static void values_start(void)
{
    int i;
    for (i = 0; i < ARRAY_LEN(known); ++i) { Value *v = value_named(known[i].name); v->type = known[i].type; v->sim = known[i].sim; v->there = 1; }
}
static void sam_values(void)      /* they come and go with openSAM */
{
    int i;
    for (i = 0; i < n_values; ++i) if (!strncmp(values[i].name, "opensam/", 8)) values[i].there = a.sam_there && (strcmp(values[i].name, "opensam/api/jw/state") || w.api);
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
    int i;
    ++a.calls;
    for (i = 0; i < n_values; ++i) if (!strcmp(values[i].name, name)) return values[i].there ? &values[i] : NULL;
    if (!strncmp(name, "sim/", 4)) { printf("%s: not a name that X-Plane has\n", name); CHECK(!"known"); }
    return NULL;
}
static int right(const Value *v, XPLMDataTypeID type)      /* another type, or its plugin has gone: X-Plane answers 0 */
{
    ++a.calls;
    if (v->there && !(v->type & type)) { ++a.wrong_type; printf("%s is read as another type\n", v->name); }
    return v->there && v->type & type;
}
int XPLMGetDatai(XPLMDataRef ref) { const Value *v = ref; return !right(v, xplmType_Int) ? 0 : v->i ? v->i(v->refcon) : (int)v->sim(0); }
float XPLMGetDataf(XPLMDataRef ref) { const Value *v = ref; return !right(v, xplmType_Float) ? 0.0f : v->f ? v->f(v->refcon) : (float)v->sim(0); }
double XPLMGetDatad(XPLMDataRef ref) { const Value *v = ref; return !right(v, xplmType_Double) ? 0.0 : v->d ? v->d(v->refcon) : v->sim(0); }
int XPLMGetDatavi(XPLMDataRef ref, int *out, int offset, int count)
{
    const Value *v = ref;
    int i;
    if (!right(v, xplmType_IntArray)) return 0;
    if (v->vi) return v->vi(v->refcon, out, offset, count);
    for (i = 0; i < count; ++i) out[i] = (int)v->sim(offset + i);
    return count;
}
int XPLMGetDatavf(XPLMDataRef ref, float *out, int offset, int count)
{
    const Value *v = ref;
    int i;
    if (!right(v, xplmType_FloatArray)) return 0;
    if (v->vf) return v->vf(v->refcon, out, offset, count);
    for (i = 0; i < count; ++i) out[i] = (float)v->sim(offset + i);
    return count;
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f gi, XPLMSetDatai_f si, XPLMGetDataf_f gf, XPLMSetDataf_f sf, XPLMGetDatad_f gd,
    XPLMSetDatad_f sd, XPLMGetDatavi_f gvi, XPLMSetDatavi_f svi, XPLMGetDatavf_f gvf, XPLMSetDatavf_f svf, XPLMGetDatab_f gb, XPLMSetDatab_f sb, void *refcon, void *write_refcon)
{
    Value *v = value_named(name);
    (void)si; (void)sf; (void)sd; (void)svi; (void)svf; (void)gb; (void)sb; (void)write_refcon;
    CHECK(!writable && !v->there && strlen(name) < sizeof(v->name));
    CHECK(type == (gi ? xplmType_Int : gf ? xplmType_Float : gd ? xplmType_Double : gvi ? xplmType_IntArray : xplmType_FloatArray));
    v->type = type; v->there = v->own = 1; v->i = gi; v->f = gf; v->d = gd; v->vi = gvi; v->vf = gvf; v->refcon = refcon;
    return v;
}
void XPLMUnregisterDataAccessor(XPLMDataRef ref) { Value *v = ref; CHECK(v->there && v->own); v->there = 0; }

/* ---- XPLM: commands ----------------------------------------------------------------------------------------------------------------------------------- */
enum { C_DOCK, C_UNDOCK, C_TOGGLE, COMMANDS };
static const char *const command_names[COMMANDS] = {"openSAM/dock_jwy", "openSAM/undock_jwy", "sim/ground_ops/jetway"};
static struct { XPLMCommandCallback_f handler; void *refcon; int n; } ours[COMMANDS];
XPLMCommandRef XPLMFindCommand(const char *name)
{
    int i;
    ++a.calls;
    for (i = 0; i < COMMANDS; ++i) if (!strcmp(name, command_names[i])) return i == C_TOGGLE ? a.no_toggle ? NULL : (XPLMCommandRef)&ours[i] : a.sam_there ? (XPLMCommandRef)&ours[i] : NULL;
    return NULL;
}
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int before, void *refcon)
{
    const int i = (int)((__typeof__(&ours[0]))c - ours);
    CHECK(i == C_TOGGLE && before && !ours[i].n); ours[i].handler = f; ours[i].refcon = refcon; ours[i].n = 1;
}
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int before, void *refcon)
{
    const int i = (int)((__typeof__(&ours[0]))c - ours);
    CHECK(i == C_TOGGLE && before && ours[i].n && ours[i].handler == f && ours[i].refcon == refcon); ours[i].n = 0;
}
static void our_handler(void)
{
    if (!ours[C_TOGGLE].n) return;
    CHECK(ours[C_TOGGLE].handler((XPLMCommandRef)&ours[C_TOGGLE], xplm_CommandBegin, ours[C_TOGGLE].refcon) == 1);      /* every press goes on */
    ours[C_TOGGLE].handler((XPLMCommandRef)&ours[C_TOGGLE], xplm_CommandContinue, ours[C_TOGGLE].refcon);
    ours[C_TOGGLE].handler((XPLMCommandRef)&ours[C_TOGGLE], xplm_CommandEnd, ours[C_TOGGLE].refcon);
}
/* sim/ground_ops/jetway, pressed by anybody. openSAM's handler takes it or lets it go on; which of the two handlers comes first the SDK does not say */
static void toggle_pressed(void)
{
    const int before = w.presses;
    if (!w.sam || !a.sam_first) our_handler();
    w_toggle(&w);
    if (w.sam && a.sam_first && w.presses != before) our_handler();
}
void XPLMCommandOnce(XPLMCommandRef c)
{
    const int i = (int)((__typeof__(&ours[0]))c - ours), before = w.presses;
    ++a.calls; ++a.orders;
    CHECK(c && !a.replay);
    if (i == C_TOGGLE) { CHECK(!w.sam); toggle_pressed(); return; }      /* with openSAM only its own commands */
    CHECK(w.sam && a.sam_runs);
    if (i == C_UNDOCK) CHECK((a.door[0] <= 0.01 || w_out(&w, 0) <= 0.0) && (a.door[2] <= 0.01 || w_out(&w, 1) <= 0.0));
    w_order(&w, i == C_DOCK);
    if (w.presses != before) our_handler();                            /* openSAM pressed X-Plane's toggle for us */
}

/* ---- XPLM: plugins, files, objects, ground ----------------------------------------------------------------------------------------------------------------- */
static XPLMPluginID self = P_AVIONICS;      /* whose code runs */
XPLMPluginID XPLMFindPluginBySignature(const char *s)
{
    ++a.calls;
    return !strcmp(s, "openSAM.hotbso") ? a.sam_there ? P_SAM : XPLM_NO_PLUGIN_ID : !strcmp(s, "org.a380x.xp12.ground") ? P_GROUND : XPLM_NO_PLUGIN_ID;
}
int XPLMIsPluginEnabled(XPLMPluginID id) { ++a.calls; return id == P_SAM ? a.sam_there && a.sam_runs : id == P_GROUND ? a.drawer_runs : 1; }
XPLMPluginID XPLMGetMyID(void) { return self; }
void XPLMEnableFeature(const char *feature, int on) { CHECK(on && !strcmp(feature, "XPLM_USE_NATIVE_PATHS")); }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *signature, char *description)
{
    (void)name; (void)signature; (void)description;
    if (path) snprintf(path, 512, id == P_SAM ? "%s/Resources/plugins/openSAM/mac_x64/openSAM.xpl" : "%s/Aircraft/A380/plugins/A380XGround/mac_x64/A380XGround.xpl", root);
}
void XPLMGetSystemPath(char *out) { snprintf(out, 512, "%s/", root); }
void XPLMGetNthAircraftModel(int index, char *file, char *path) { CHECK(index == 0); strcpy(file, "plane.acf"); snprintf(path, 512, "%s/Aircraft/A380/plane.acf", root); }
void *XPLMFindSymbol(const char *name) { (void)name; return NULL; }      /* an X-Plane without sound functions: the ground plugin stays silent */
void XPLMDebugString(const char *text) { if (strlen(a.said) + strlen(text) < sizeof(a.said)) strcat(a.said, text); }
void XPLMWorldToLocal(double lat, double lon, double alt, double *x, double *y, double *z) { ++a.calls; to_local(lat, lon, alt, x, y, z); }
void XPLMLocalToWorld(double x, double y, double z, double *lat, double *lon, double *alt) { ++a.calls; to_world(x, y, z, lat, lon, alt); }
XPLMProbeRef XPLMCreateProbe(XPLMProbeType type) { CHECK(type == xplm_ProbeY); return (XPLMProbeRef)&grid; }
void XPLMDestroyProbe(XPLMProbeRef probe) { CHECK(probe == (XPLMProbeRef)&grid); }
XPLMProbeResult XPLMProbeTerrainXYZ(XPLMProbeRef probe, float x, float y, float z, XPLMProbeInfo_t *info)
{
    double lat, lon, alt, h = y;
    int i;
    CHECK(probe && info->structSize == (int)sizeof(*info));
    if (a.no_terrain) return xplm_ProbeMissed;
    for (i = 0; i < 4; ++i) { to_world(x, h, z, &lat, &lon, &alt); h += ground_alt(lat, lon) - alt; }
    info->locationX = x; info->locationY = (float)h; info->locationZ = z; info->normalX = info->normalZ = 0.0f; info->normalY = 1.0f;
    return xplm_ProbeHitTerrain;
}
typedef struct { int there; char path[300]; } Object;
static Object loaded[40];
static struct { XPLMObjectLoaded_f done; void *refcon; int object; double wait; } loading[24];
static struct Instance { int there; const Object *object; const char **names; XPLMDrawInfo_t at; float data[16]; } instances[96];
static int file_there(const char *path) { struct stat s; return !stat(path, &s) && s.st_size > 0; }
void XPLMLoadObjectAsync(const char *path, XPLMObjectLoaded_f done, void *refcon)
{
    char full[1100];
    int i, k;
    CHECK(path[0] != '/' && !strncmp(path, "Aircraft/A380/objects/ground/", 29));
    for (i = 0; i < ARRAY_LEN(loading) && loading[i].done; ++i) { }
    for (k = 0; k < ARRAY_LEN(loaded) && loaded[k].path[0]; ++k) { }
    if (i == ARRAY_LEN(loading) || k == ARRAY_LEN(loaded)) exit(3);
    snprintf(full, sizeof(full), "%s/%s", root, path);
    snprintf(loaded[k].path, sizeof(loaded[k].path), "%s", path); loaded[k].there = file_there(full);
    if (strstr(path, "upper_bridge")) {                             /* X-Plane reads its pictures together with it */
        const char colour = strstr(path, "_s0") || strstr(path, "_s1") || strstr(path, "_l0") || strstr(path, "_l1") ? '1' : '2';
        snprintf(full, sizeof(full), "%s/Aircraft/A380/objects/ground/jetway_%c_ALB.dds", root, colour); CHECK(file_there(full));
        snprintf(full, sizeof(full), "%s/Aircraft/A380/objects/ground/jetway_%c_NML.png", root, colour); CHECK(file_there(full));
    }
    loading[i].done = done; loading[i].refcon = refcon; loading[i].object = k; loading[i].wait = 0.7;
}
void XPLMUnloadObject(XPLMObjectRef object) { Object *o = object; CHECK(o->there); memset(o, 0, sizeof(*o)); }
XPLMInstanceRef XPLMCreateInstance(XPLMObjectRef object, const char **names)
{
    int i, k;
    for (i = 0; i < ARRAY_LEN(instances) && instances[i].there; ++i) { }
    if (i == ARRAY_LEN(instances)) exit(3);
    CHECK(object && ((Object *)object)->there);
    for (k = 0; names[k]; ++k) CHECK(value_named(names[k])->there);      /* registered before the object was loaded */
    memset(&instances[i], 0, sizeof(instances[i])); instances[i].there = 1; instances[i].object = object; instances[i].names = names;
    return &instances[i];
}
void XPLMDestroyInstance(XPLMInstanceRef instance) { struct Instance *i = instance; CHECK(i->there); i->there = 0; }
void XPLMInstanceSetPosition(XPLMInstanceRef instance, const XPLMDrawInfo_t *at, const float *data)
{
    struct Instance *i = instance;
    int k;
    ++a.calls;
    CHECK(i->there && at->structSize == (int)sizeof(*at) && isfinite(at->x) && isfinite(at->y) && isfinite(at->z) && isfinite(at->heading));
    i->at = *at;
    for (k = 0; i->names[k]; ++k) { i->data[k] = data[k]; CHECK(isfinite(data[k])); }
}
static struct { int there; XPLMFlightLoop_f f; void *refcon; double wait, since; int counter; } loops[4];
XPLMFlightLoopID XPLMCreateFlightLoop(XPLMCreateFlightLoop_t *make)
{
    int i;
    CHECK(make->structSize == (int)sizeof(*make));
    for (i = 0; i < ARRAY_LEN(loops) && loops[i].there; ++i) { }
    if (i == ARRAY_LEN(loops)) exit(3);
    loops[i].there = 1; loops[i].f = make->callbackFunc; loops[i].refcon = make->refcon; loops[i].wait = 1e9; loops[i].since = 0.0;
    return (XPLMFlightLoopID)&loops[i];
}
void XPLMDestroyFlightLoop(XPLMFlightLoopID id) { ((__typeof__(&loops[0]))id)->there = 0; }
void XPLMScheduleFlightLoop(XPLMFlightLoopID id, float interval, int relative) { CHECK(relative == 1); ((__typeof__(&loops[0]))id)->wait = interval; }

/* ---- The tablets: what a380x_jetway.inc uses of a380x_efb.c ---------------------------------------------------------------------------------------------------- */
enum { FP_SVC_AWAY, FP_SVC_COMING, FP_SVC_THERE, FP_SVC_LEAVING };
enum { FPR_HDG_T };
static struct { XPLMDataRef latitude, longitude, ground_speed, beacon, engines, true_psi; } refs;
static struct { int on[GS_SERVICES]; double in[GS_SERVICES], out[GS_SERVICES]; } fp_services;
static struct { int stage; } fp_push;
static unsigned char slide_armed[A380X_EFB_SLIDES];
static int emergency_ops;
static const A380XEfbPart *part;
static double v_in(int i) { return i == GS_JETWAY ? 0.0 : fp_services.in[i]; }      /* the jet bridge is no vehicle */
static double v_out(int i) { return i == GS_JETWAY ? 0.0 : fp_services.out[i]; }
static int fp_service_stage(const void *s, int i)
{
    (void)s;
    return fp_services.on[i] ? fp_services.in[i] >= 1.0 && fp_services.out[i] <= 0.0 ? FP_SVC_THERE : FP_SVC_COMING : fp_services.in[i] > 0.0 ? FP_SVC_LEAVING : FP_SVC_AWAY;
}
static double get_double(XPLMDataRef r) { return r ? XPLMGetDatad(r) : 0.0; }
static float get_float(XPLMDataRef r) { return r ? XPLMGetDataf(r) : 0.0f; }
static int get_int(XPLMDataRef r) { return r ? XPLMGetDatai(r) : 0; }
static XPLMDataRef optional_ref(const char *name) { return XPLMFindDataRef(name); }
static double fp_ref(int i, double fallback) { (void)i; return refs.true_psi ? (double)XPLMGetDataf(refs.true_psi) : fallback; }
static int on_ground(void) { return a.ground; }
static int fp_standing(void) { return a.ground && fabs(get_float(refs.ground_speed)) < 0.5f; }
static int fp_replay(void) { return a.replay; }
static float fp_sim_rate(void) { return a.paused ? 0.0f : (float)a.rate; }
static void set_status(const char *format, ...) { va_list v; va_start(v, format); vsnprintf(a.status_line, sizeof(a.status_line), format, v); va_end(v); }
static void set_notice(const char *format, ...) { va_list v; va_start(v, format); vsnprintf(a.notice, sizeof(a.notice), format, v); va_end(v); ++a.notices; }
static void set_refusal(const char *format, ...) { va_list v; va_start(v, format); vsnprintf(a.refusal, sizeof(a.refusal), format, v); va_end(v); ++a.refusals; }
static void efb_changed(void) { }
static float efb_door_ratio(int d) { return (float)a.door[d]; }
static int efb_slide_holds(int d) { return d < A380X_EFB_SLIDES && slide_armed[d] && a.door[d] <= 0.01; }
static int efb_door_go(int d, int open) { if (a.want[d] == open) return 0; a.want[d] = open; return 1; }
static void fp_door(int d, int open, int service) { CHECK(open && service && !emergency_ops && fp_standing()); slide_armed[d] = 0; ++a.opened[d]; efb_door_go(d, open); }
static void fp_service(int i, int on) { fp_services.on[i] = on; }
static int efb_arg_int(const A380XEfbAction *act, int index, int lo, int hi, int *out)
{
    char *end;
    const long v = index < act->argc ? strtol(act->arg[index], &end, 10) : -1;
    if (index >= act->argc || *end || v < lo || v > hi) return 0;
    *out = (int)v;
    return 1;
}
const char *a380x_efb_setting(const char *key, const char *fallback) { (void)key; return a.upper[0] ? a.upper : fallback; }
unsigned a380x_efb_settings_revision(void) { return a.revision; }
int a380x_efb_set_setting(const char *key, const char *v) { (void)key; snprintf(a.upper, sizeof(a.upper), "%s", v); ++a.revision; return 1; }
int a380x_efb_add_part(const A380XEfbPart *p) { part = p; return 1; }

/* The worker: done `slow` seconds after it was started, or a real thread */
static void *(*worker)(void *); static double worker_wait;
static int chain_create(pthread_t *t, const pthread_attr_t *attr, void *(*f)(void *), void *arg)
{
    if (a.real) return pthread_create(t, attr, f, arg);
    CHECK(!worker && !arg); worker = f; worker_wait = a.slow;
    return 0;
}
static void worker_run(void) { void *(*f)(void *) = worker; worker = NULL; if (f) f(NULL); }
static int chain_join(pthread_t t, void **result) { if (a.real) return pthread_join(t, result); worker_run(); return 0; }
#define pthread_create chain_create
#define pthread_join chain_join
#include "a380x_jetway.inc"
#undef pthread_create
#undef pthread_join

AptPath *a380x_airport_files(int *count)
{
    AptPath *p = (AptPath *)calloc(2, sizeof(AptPath));
    if (a.no_files) { free(p); return NULL; }
    snprintf(p[0], sizeof(p[0]), "%s/Custom Scenery/Field/Earth nav data/apt.dat", root);
    snprintf(p[1], sizeof(p[1]), "%s/Global Scenery/Global Airports/Earth nav data/apt.dat", root);
    *count = 2;
    return p;
}

/* ---- Files --------------------------------------------------------------------------------------------------------------------------------------------------------- */
static void put(const char *name, const void *data, size_t size)
{
    char path[1200], *slash;
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", root, name);
    for (slash = path + strlen(root) + 1; (slash = strchr(slash, '/')) != NULL; ++slash) { *slash = 0; if (mkdir(path, 0755) && errno != EEXIST) exit(2); *slash = '/'; }
    f = fopen(path, "wb");
    if (!f || fwrite(data, 1, size, f) != size || fclose(f)) exit(2);
}
static void put_text(const char *name, const char *text) { put(name, text, strlen(text)); }
#define LIST_HEAD "icao\tfallback\nstudio\topenSAM\n\n"
#define LIST_WRONG LIST_HEAD "icao A388\ndoor_2 -3.50 0.83 -12.50\n"
#define LIST_RIGHT LIST_HEAD "icao A388\nstudio Non-commercial open-source\ndoor_1 -3.05 -0.21 -23.98\ndoor_2 -3.58 -0.06 -14.37\n\nicao A388\ndoor_2 -3.50 0.83 -12.50\n"
#define LIST_FILE "Resources/plugins/openSAM/planes.cfg"
#define APT_FILE "Global Scenery/Global Airports/Earth nav data/apt.dat"
static void files_start(void)
{
    static const char *const pictures[3] = {"ALB.dds", "LIT.dds", "NML.png"};
    static unsigned char picture[4000];
    static char text[20000];
    char name[200];
    int i, k, n = 0;
    for (i = 0; i < 6; ++i) {
        memset(picture, 40 + i, sizeof(picture)); memcpy(picture, i % 3 == 2 ? "\x89PNG" : "DDS ", 4);
        snprintf(name, sizeof(name), "Resources/default scenery/airport scenery/textures/jetway_%d_%s", i / 3 + 1, pictures[i % 3]); put(name, picture, sizeof(picture));
    }
    for (i = 0; i < 8; ++i) { snprintf(name, sizeof(name), "Aircraft/A380/objects/ground/a380x_upper_bridge_%c%d.obj", i < 4 ? 's' : 'l', i & 3); put_text(name, "I\n800\nOBJ\n"); }
    put_text("Aircraft/A380/plane.acf", "I\n1200 Version\nP acf/_ICAO A388\nP acf/_board_2/2 51.950000000\nP acf/_cgZ 99.108001709\nP acf/_studio Non-commercial open-source development build\n");
    put_text(LIST_FILE, LIST_RIGHT);
    put_text("Custom Scenery/Field/Earth nav data/apt.dat", "I\n1100 somebody's field\n\n1 10 1 0 ZZFF A field\n100 30.00 1 0 0.25 0 0 0 09 -30.00000000 60.00000000 0 0 1 0 0 0 27 -30.00000000 60.01000000 0 0 1 0 0 0\n99\n");
    n += snprintf(text + n, sizeof(text) - (size_t)n, "I\n1200 Version\n\n");
    for (i = 0; i < STANDS; ++i) {
        const Stand *s = &stands[i];
        if (!i || strcmp(stands[i - 1].icao, s->icao)) n += snprintf(text + n, sizeof(text) - (size_t)n, "1 25 1 0 %s Airport\n", s->icao);
        n += snprintf(text + n, sizeof(text) - (size_t)n, "1300 %.8f %.8f %.2f gate heavy|jets %s\n1301 F airline\n", s->lat, s->lon, s->h, s->name);
        for (k = 0; k < s->n; ++k) n += snprintf(text + n, sizeof(text) - (size_t)n, "1500 %.7f %.7f %.1f %d %d %.1f %.2f %.1f\n", s->row[k].lat, s->row[k].lon, s->row[k].h, s->row[k].style, s->row[k].size, s->row[k].h, s->row[k].len, s->row[k].cab);
    }
    n += snprintf(text + n, sizeof(text) - (size_t)n, "99\n");
    put(APT_FILE, text, (size_t)n);
}

/* ---- One frame --------------------------------------------------------------------------------------------------------------------------------------------------------- */
static const struct Instance *our_bridge(void)
{
    int i;
    for (i = 0; i < ARRAY_LEN(instances); ++i) if (instances[i].there && strstr(instances[i].object->path, "upper_bridge")) return &instances[i];
    return NULL;
}
/* Where the pivot of its cab is, and the middle of the front edge of the cab's floor, out of what X-Plane was told to draw. The object: docs/GROUND_EQUIPMENT.md */
typedef struct { double x, y, z, fx, fz; } Cab;
static Cab cab_of(const struct Instance *i)
{
    const double h = (double)i->at.heading * RAD, p = (double)i->data[1] * RAD, along = 1.30 + ((double)i->data[2] - 1.30) * cos(p), c = ((double)i->at.heading + (double)i->data[3]) * RAD;
    Cab q;
    q.x = (double)i->at.x + along * sin(h); q.z = (double)i->at.z - along * cos(h); q.y = (double)i->at.y + (double)i->data[0] + ((double)i->data[2] - 1.30) * sin(p);
    q.fx = q.x + 2.75 * sin(c); q.fz = q.z - 2.75 * cos(c);
    return q;
}
/* The middle of the sill of U1L: 3.377 m to the left, 3.032 m above and 9.32 m ahead of the reference point (docs/GROUND_EQUIPMENT.md), the nose 0.85 degrees down */
static void sill_u1(double *x, double *y, double *z)
{
    const double h = a.psi * RAD, th = -0.85 * RAD, ahead = 9.32 * cos(th) - 3.032 * sin(th);
    *x = a.x + ahead * sin(h) - 3.377 * cos(h); *z = a.z - ahead * cos(h) - 3.377 * sin(h); *y = a.y + 3.032 * cos(th) + 9.32 * sin(th);
}
static double frame_s = 1.0 / 30.0;
static double where(const char *name) { XPLMDataRef r = XPLMFindDataRef(name); const Value *v = r; return !r ? NAN : v->type == xplmType_Int ? XPLMGetDatai(r) : v->type == xplmType_Float ? (double)XPLMGetDataf(r) : XPLMGetDatad(r); }
static void frame(void)
{
    static Cab was; static int had, serial; static double parked_way, planned = -9.0;
    const double sim = a.paused ? 0.0 : frame_s * a.rate;
    const struct Instance *b;
    double t;
    int i;
    now += frame_s;
    a.ahead += a.speed * sim;
    aircraft_place();
    i = w.presses;
    w_step(&w, sim, a.beacon, a.ground, a.lat * per_lat(a.lat), a.lon * per_lon(a.lat));
    for (; i < w.presses; ++i) our_handler();                          /* openSAM pressed X-Plane's toggle by itself */
    for (i = 0; i < 20; ++i) a.door[i] += fmax(-sim / 8.0, fmin(sim / 8.0, a.want[i] - a.door[i]));
    if (worker && (worker_wait -= frame_s) <= 0.0) worker_run();
    for (i = 0; i < ARRAY_LEN(loading); ++i) if (loading[i].done && (loading[i].wait -= frame_s) <= 0.0) {
        XPLMObjectLoaded_f done = loading[i].done;
        loading[i].done = NULL; self = P_GROUND; done(loaded[loading[i].object].there ? &loaded[loading[i].object] : NULL, loading[i].refcon); self = P_AVIONICS;
    }
    jetway_update(frame_s, sim);
    for (i = 0; i < ARRAY_LEN(loops); ++i) if (loops[i].there && a.drawer_runs) {
        loops[i].since += frame_s; loops[i].wait -= frame_s;
        if (loops[i].wait > 0.0) continue;
        self = P_GROUND; t = loops[i].f((float)loops[i].since, (float)loops[i].since, ++loops[i].counter, loops[i].refcon); self = P_AVIONICS;
        loops[i].since = 0.0; loops[i].wait = t < 0.0 ? 0.0 : t > 0.0 ? t : 1e9;
    }
    /* our bridge as it is drawn: it never jumps, except when it was planned anew while it stood parked (A380XGround looks for a new plan five times a second then) */
    b = our_bridge();
    if (serial != jetway.serial) planned = now;
    if (b) {
        const Cab c = cab_of(b);
        if (had) {
            const double gone = ub_dist(c.x - was.x, c.z - was.z);
            if (gone <= 0.05 || now > planned + 0.25 + frame_s) { CHECK(gone < 1.8 * sim * (jetway.j.hurry ? 1.6 : 1.0) + 0.02); CHECK(fabs(c.y - was.y) < 1.0 * sim + 0.02 || now < a.ground_came + 1.0); a.way += gone; }
            else { ++a.jumps; CHECK(parked_way <= 0.0 && where("a380x/xp12/ground/upper/way") <= 0.0); }
        }
        was = c; parked_way = where("a380x/xp12/ground/upper/way");
        CHECK(!a.replay || now < a.replayed + 1.0);
    }
    had = b != NULL; serial = jetway.serial;
    if (a.door[10] > 0.01 && jetway.j.at_door && !a.replay) {                       /* door U1L is open: the cab stands at it */
        double x, y, z;
        CHECK(b != NULL || now < a.stopped + 0.5);
        sill_u1(&x, &y, &z);
        if (b) CHECK(ub_dist(was.fx - x, was.fz - z) < 0.45 && was.y < y && was.y > y - 0.30);
    }
    for (i = 0; i < 2; ++i) if (a.opened[i * 2] && w.sam && w.managed) { CHECK(w_docked(&w, i)); a.opened[i * 2] = 0; }      /* no door opens into the void */
}
static void run(double seconds) { const double end = now + seconds; while (now < end - 1e-9) frame(); }
static void press(const char *text)                                      /* on the page */
{
    A380XEfbAction act;
    char line[64];
    snprintf(line, sizeof(line), "7 %s", text);
    CHECK(a380x_efb_parse_action(line, &act) && part->action(0, &act) == 1);
}
static const char *page(void)
{
    static char text[2000];
    A380XEfbJson j;
    a380x_efbj_init(&j, text, sizeof(text)); a380x_efbj_object(&j, NULL);
    part->json(&j, 0);
    a380x_efbj_end(&j, '}'); CHECK(a380x_efbj_finish(&j) > 0);
    return text;
}
static int page_has(const char *what) { return strstr(page(), what) != NULL; }

/* The aircraft at a stand, nothing called */
static void begin(int stand, int mode)
{
    const Stand *s = &stands[stand];
    const int managed = mode < MODE_GUESS;
    int i;
    memset(&w, 0, sizeof(w));
    w_init(&w);
    w.sam = mode != MODE_XPLANE; w.managed = managed; w.api = mode == MODE_SAM_56; w.row = s->n > 0 && stand != S_RIGHT;
    for (i = 0; i < 2; ++i) { w.own[i] = managed && s->sam[i]; w.xp[i] = !managed && s->xp[i]; w.go[i] = 38.0 + 6.0 * i; w.back[i] = 30.0 + 6.0 * i; }
    a.stand = stand; a.ahead = a.side = a.turn = a.speed = 0.0; a.sink = 0.05; a.beacon = 0; a.replay = a.paused = 0; a.ground = 1; a.rate = 1.0; a.slow = 0.4;
    a.sam_there = a.sam_runs = w.sam; a.drawer_runs = 1; a.no_toggle = a.no_terrain = a.no_files = 0; a.slope_e = a.slope_n = 0.0; a.jumps = 0; a.way = 0.0; a.replayed = a.ground_came = a.stopped = -9.0; a.orders = 0;
    memset(a.engines, 0, sizeof(a.engines)); memset(a.door, 0, sizeof(a.door)); memset(a.want, 0, sizeof(a.want)); memset(a.opened, 0, sizeof(a.opened));
    memset(&fp_services, 0, sizeof(fp_services)); fp_push.stage = emergency_ops = 0;
    for (i = 0; i < A380X_EFB_SLIDES; ++i) slide_armed[i] = 1;
    a.said[0] = a.notice[0] = a.refusal[0] = 0; a.notices = a.refusals = 0;
    put_text(LIST_FILE, mode == MODE_SAM_WRONG ? LIST_WRONG : LIST_RIGHT);
    grid_at(floor(s->lat) + 0.5, floor(s->lon) + 0.5);
    aircraft_place(); sam_values();
    if (worker) worker_run();                                            /* what was still being read belongs to the last flight */
    jetway_reset(); a380x_efb_aircraft_loaded();
    self = P_GROUND; XPluginReceiveMessage(XPLM_PLUGIN_XPLANE, XPLM_MSG_PLANE_LOADED, NULL); XPluginReceiveMessage(XPLM_PLUGIN_XPLANE, XPLM_MSG_AIRPORT_LOADED, NULL); self = P_AVIONICS;
}

/* ---- Tests -------------------------------------------------------------------------------------------------------------------------------------------------------------- */
/* Arrival, one press, everything at the doors, loading, away again, push back. Prints what the pilot would see */
static void test_turnaround(void)
{
    int stand, mode;
    for (stand = 0; stand <= S_EMPTY; ++stand) for (mode = 0; mode < MODES; ++mode) {
        const Stand *s = &stands[stand];
        static char title[100];
        double called, at[3] = {0}, x, y, z, gone;
        const struct Instance *b;
        Cab parked = {0}, c;
        int i, m1 = mode < MODE_GUESS ? s->sam[0] : s->xp[0], m2 = mode < MODE_GUESS ? s->sam[1] : s->xp[1], upper = s->upper;
        snprintf(title, sizeof(title), "%s %s, %s", s->icao, s->name, mode_names[mode]); scene = title;
        begin(stand, mode);
        a.slope_n = 0.004; a.slope_e = -0.006;
        a.beacon = 1; a.engines[0] = a.engines[1] = a.engines[2] = a.engines[3] = 1;
        a.ahead = -230.0; a.side = 0.3; a.turn = 0.4; a.speed = 6.0;
        while (a.ahead < -40.0) frame();
        b = our_bridge();
        CHECK((b != NULL) == upper);                             /* it waits at the stand while the aircraft rolls in */
        a.speed = 2.5; while (a.ahead < -0.2) frame();
        a.speed = 0.0; run(1.0);
        press("jet call"); run(1.0);
        CHECK(page_has("\"stage\":1") && page_has("Beacon off first") && a.orders == 0);
        run(20.0); a.engines[0] = a.engines[1] = a.engines[2] = a.engines[3] = 0; run(10.0);
        b = our_bridge(); if (b) parked = cab_of(b);
        a.beacon = 0; called = now;
        for (i = 0; i < 9000; ++i) {
            frame();
            if (!at[0] && a.want[0]) at[0] = now - called;
            if (!at[1] && a.want[2]) at[1] = now - called;
            if (!at[2] && a.want[10]) at[2] = now - called;
        }
        CHECK((at[0] > 0.0) == m1 && (at[1] > 0.0) == m2 && (at[2] > 0.0) == (upper && m1));
        CHECK(jetway.j.stage == (!m1 ? JET_AWAY : mode < MODE_GUESS ? JET_THERE : JET_CALLED));
        CHECK(w_out(&w, 0) >= m1 && w_out(&w, 1) >= m2);
        for (i = 0; i < 3; ++i) CHECK((a.door[jetway_doors[i]] >= 1.0) == (i == 0 ? m1 : i == 1 ? m2 : upper && m1));
        b = our_bridge();
        if (b && m1) {
            sill_u1(&x, &y, &z); c = cab_of(b); gone = ub_dist(c.fx - x, c.fz - z);
            CHECK(gone < 0.35 && y - c.y > 0.05 && y - c.y < 0.15);
            printf("  %-12s %-45s M1L %3.0f s  M2L %3.0f s  U1L %3.0f s, edge of the cab %.2f m from the sill, %.2f m below it, jumps %d\n", s->name, mode_names[mode], at[0], at[1], at[2], gone, y - c.y, a.jumps);
            for (i = 0; i < 1500; ++i) { a.sink += 0.25 / 1500.0; frame(); }      /* loading */
            run(3.0); sill_u1(&x, &y, &z); c = cab_of(our_bridge()); CHECK(y - c.y > 0.05 && y - c.y < 0.15);
        } else printf("  %-12s %-45s M1L %3.0f s  M2L %3.0f s  U1L -      \"%s\"\n", s->name, mode_names[mode], at[0], at[1], jet_texts[jetway.j.text] [0] ? jet_texts[jetway.j.text] : a.refusal);
        press("jet send"); run(170.0);
        CHECK(jetway.j.stage == JET_AWAY && !w_any_out(&w));
        for (i = 0; i < 20; ++i) CHECK(a.door[i] <= 0.0);
        b = our_bridge();
        CHECK((b != NULL) == upper);
        if (b) { c = cab_of(b); CHECK(ub_dist(c.x - parked.x, c.z - parked.z) < 0.03); }      /* where it stood before */
        CHECK(jet_parked(&jetway.j) && !jetway.j.lamps);
        a.speed = -2.0; while (a.ahead > -100.0) frame();
        CHECK((our_bridge() != NULL) == upper);                  /* it belongs to the stand */
        a.speed = -12.0; while (a.ahead > -340.0) frame();
        run(2.0); CHECK(our_bridge() == NULL);
        CHECK(a.wrong_type == 0);
    }
}

/* Every press gets an answer the pilot can read on any page of the tablet, not only on the one with the bridges */
static void test_answers(void)
{
    int mode;
    for (mode = 0; mode < MODES; ++mode) {
        scene = "no bridge at this stand";
        begin(S_EMPTY, mode); run(30.0);
        a.refusals = a.notices = 0; press("jet call"); run(2.0);
        CHECK(a.refusals == 1 && !strcmp(a.refusal, "No jet bridge at this stand") && a.orders == 0 && jetway.j.stage == JET_AWAY);
        press("jet call"); run(2.0);
        CHECK(a.refusals == 2 && a.orders == 0);
        scene = "beacon on";
        begin(S_G19, mode); a.beacon = 1; run(30.0);
        a.refusals = a.notices = 0; press("jet call"); run(1.0);
        CHECK(a.notices == 1 && !strcmp(a.notice, "Beacon off first: the bridges wait for it") && page_has("\"stage\":1"));
        scene = "it rolls on before they come";
        a.ahead += 6.0; run(1.0);
        CHECK(a.refusals == 1 && !strcmp(a.refusal, "The aircraft moved: call the bridges again when it stands") && page_has("\"stage\":0"));
        scene = "EMERGENCY OPS";
        begin(S_G19, mode); emergency_ops = 1; run(30.0); a.refusals = a.notices = 0; press("jet call"); run(80.0);
        CHECK(a.notices == 1 && strstr(a.notice, "EMERGENCY OPS is on") && slide_armed[0] && slide_armed[2] && slide_armed[10] && a.door[0] <= 0.0);
        emergency_ops = 0; run(20.0); CHECK(a.door[0] >= 1.0 && !slide_armed[0]);
    }
    for (mode = 0; mode < MODE_GUESS; ++mode) {
        scene = "openSAM promises a bridge that cannot come";
        begin(S_79, mode); run(30.0); a.refusals = a.notices = 0;
        press("jet call"); run(25.0);
        CHECK(a.refusals == 1 && !strncmp(a.refusal, "No jet bridge reaches the aircraft", 34) && jetway.j.stage == JET_AWAY);
    }
}
/* "No bridge came?" is asked when the time a bridge needs is over, not while it is on its way */
static void test_none_came(void)
{
    int mode;
    double called;
    scene = "no bridge came";
    for (mode = MODE_GUESS; mode < MODES; ++mode) {
        begin(S_G18, mode); run(30.0); CHECK(page_has("\"none\":0"));
        press("jet call"); run(1.0); called = now;
        while (page_has("\"none\":0") && now < called + 200.0) frame();
        CHECK(now - called > 25.0 && now - called < 62.0);
        run(5.0); CHECK(a.door[0] > 0.3 && page_has("\"none\":1") && page_has("\"stage\":5"));
        press("jet call"); run(1.0); CHECK(page_has("Press again within 10 s"));
        run(1.0); press("jet call"); run(1.0); CHECK(page_has("Corrected") && page_has("\"none\":0"));
        run(12.0); CHECK(a.door[0] <= 0.0 && w.presses == 1);
    }
}
/* Somebody uses X-Plane's own menu or a key */
static void test_somebody_presses(void)
{
    int mode, first;
    scene = "X-Plane's own menu";
    for (first = 0; first < 2; ++first) for (mode = 0; mode < MODES; ++mode) {
        begin(S_A7, mode); a.sam_first = first; run(30.0);
        toggle_pressed(); run(120.0);
        CHECK(w_out(&w, 0) >= 1.0 && w_out(&w, 1) >= 1.0 && a.orders == 0);
        CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0 && jetway.j.stage == (mode < MODE_GUESS ? JET_THERE : JET_CALLED));
        toggle_pressed(); run(1.0); CHECK(jetway.j.stage == JET_LEAVING); run(130.0);
        CHECK(!w_any_out(&w) && jetway.j.stage == JET_AWAY && a.door[0] <= 0.0 && a.door[2] <= 0.0 && a.door[10] <= 0.0);
        jetway_command(0); run(130.0);                                    /* our key */
        CHECK(w_out(&w, 0) >= 1.0 && a.door[0] >= 1.0);
        jetway_command(0); run(150.0); CHECK(!w_any_out(&w) && jetway.j.stage == JET_AWAY);
    }
    a.sam_first = 0;
}
/* Where the bridge at M2L docks: openSAM's list counts only for bridges that openSAM moves, and only as openSAM has read it: with the aircraft */
static void test_second_door(void)
{
    const double right_place = UB_REF_Z + 14.37;                          /* both our four lines and the .acf */
    int loaded_again;
    scene = "the second door";
    begin(S_A7, MODE_SAM); run(10.0); CHECK(fabs(jetway.m2z - right_place) < 0.01 && page_has("\"samfix\":0"));
    begin(S_A7, MODE_SAM_WRONG); run(10.0); CHECK(fabs(jetway.m2z - (UB_REF_Z + 12.5)) < 0.01 && page_has("\"samfix\":1"));
    begin(S_A7, MODE_XPLANE); run(10.0); CHECK(fabs(jetway.m2z - right_place) < 0.01 && page_has("\"samfix\":0"));
    begin(S_A7, MODE_GUESS); put_text(LIST_FILE, LIST_WRONG); a380x_efb_aircraft_loaded(); run(10.0); CHECK(fabs(jetway.m2z - right_place) < 0.01);      /* X-Plane moves them there */
    for (loaded_again = 0; loaded_again < 2; ++loaded_again) {
        begin(S_A7, MODE_SAM_WRONG); run(10.0);
        press("jet samfix"); run(1.0); CHECK(page_has("\"samfix\":2") && strstr(a.notice, "load the aircraft again"));
        a.stand = S_G18; aircraft_place(); jetway_reset();                /* a new flight, the same aircraft: openSAM still has the old list */
        if (loaded_again) a380x_efb_aircraft_loaded();
        run(20.0);
        CHECK(page_has(loaded_again ? "\"samfix\":0" : "\"samfix\":2") && fabs(jetway.m2z - (loaded_again ? right_place : UB_REF_Z + 12.5)) < 0.01);
    }
    scene = "loaded again while the airport was still being read";
    begin(S_A7, MODE_SAM_WRONG); a.slow = 6.0; run(3.0); CHECK(jetway_busy());
    put_text(LIST_FILE, LIST_RIGHT); jetway_reset(); a380x_efb_aircraft_loaded(); run(40.0);
    CHECK(page_has("\"samfix\":0") && fabs(jetway.m2z - right_place) < 0.01);
}
/* Which of the airport's bridges leave their parked place depends on who moves them, and so does the way of ours: it is looked for again when that changes */
static void test_who(void)
{
    int mode;
    scene = "who moves them";
    for (mode = 0; mode < MODES; ++mode) {
        begin(S_105, mode); run(20.0);
        CHECK(jetway.serial && jetway.plan.after == (mode < MODE_GUESS) && jetway.together == (mode >= MODE_GUESS) && (jetway.times.all > 50.0) == (mode < MODE_GUESS));
        CHECK(page_has(mode < MODE_GUESS ? "\"door\":[1,1,1]" : "\"door\":[1,0,1]"));
    }
    begin(S_267, MODE_SAM); a.beacon = 1; run(20.0); CHECK(page_has("\"door\":[1,0,"));      /* it looks 60 m to each side, and says nothing with the beacon on */
    begin(S_105, MODE_SAM); a.sam_there = a.sam_runs = w.sam = 0; w.xp[0] = 1; w.own[0] = w.own[1] = 0; sam_values(); run(20.0);
    CHECK(jetway.serial && !jetway.plan.after);
    a.sam_there = a.sam_runs = w.sam = 1; w.xp[0] = 0; w.own[0] = w.own[1] = 1; w.state = W_IDLE; sam_values(); run(20.0);      /* openSAM starts late */
    CHECK(jetway.serial && jetway.plan.after); press("jet call"); run(150.0); CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0);
    a.sam_runs = w.sam = 0; w.p[0] = w.p[1] = 0.0; w.xp[0] = 1; w.state = W_IDLE; run(150.0);                                      /* it is switched off while ours stands at the door */
    CHECK(jetway.j.stage == JET_AWAY && jetway.serial && !jetway.plan.after && our_bridge());
}
/* Why ours does not come is said once the others are there, also where X-Plane tells nothing; until then it matters more to look out */
static void test_why_not_ours(void)
{
    int mode;
    scene = "a hint at the price of another bridge";
    begin(S_12, MODE_SAM_WRONG); run(20.0); CHECK(page_has("\"door\":[1,1,0]") && page_has("upper deck") && !page_has("further ahead"));
    scene = "why ours does not come";
    for (mode = 0; mode < MODES; ++mode) {
        begin(S_A7, mode); run(20.0); a.drawer_runs = 0; a.stopped = now; self = P_GROUND; XPluginDisable(); self = P_AVIONICS; run(5.0);
        CHECK(page_has("No upper deck bridge: the ground equipment plugin is not running"));
        press("jet call"); run(20.0); CHECK(page_has("\"text\":\"Called. X-Plane does not tell") == (mode >= MODE_GUESS));
        run(100.0); CHECK(page_has("No upper deck bridge: the ground equipment plugin is not running") && a.door[0] >= 1.0 && a.door[10] <= 0.0);
        a.drawer_runs = 1; self = P_GROUND; XPluginEnable(); self = P_AVIONICS; run(100.0);
        CHECK(a.door[10] >= 1.0 && page_has("\"text\":\"Called. X-Plane does not tell") == (mode >= MODE_GUESS));
    }
}
/* A new flight while everything is out, or while the worker still reads the last airport */
static void test_new_flight(void)
{
    double slow;
    int from, mode;
    frame_s = 0.05;
    for (mode = 0; mode < MODES; ++mode) for (from = 0; from < 3; ++from) for (slow = 0.1; slow < 8.0; slow += 3.7) {
        scene = "a new flight";
        begin(S_A7, mode); a.slow = slow; run(from == 0 ? 0.5 : from == 1 ? 16.0 + slow : 30.0);
        if (from) { press("jet call"); run(from == 1 ? 15.0 : 130.0); CHECK(w_any_out(&w)); }
        a.stand = S_246; memset(w.p, 0, sizeof(w.p)); memset(w.x, 0, sizeof(w.x)); w.out = w.guess = 0; w.state = W_IDLE; w.guessed = 1e6; w.ground = 0.0;      /* X-Plane puts the scenery and its bridges back */
        memset(a.want, 0, sizeof(a.want)); memset(a.door, 0, sizeof(a.door)); a.opened[0] = a.opened[2] = 0; memset(&fp_services, 0, sizeof(fp_services));
        grid_at(51.5, -0.5); aircraft_place(); jetway_reset();
        self = P_GROUND; XPluginReceiveMessage(XPLM_PLUGIN_XPLANE, XPLM_MSG_AIRPORT_LOADED, NULL); self = P_AVIONICS;
        CHECK(our_bridge() == NULL);
        a.orders = 0; run(3.0 * slow + 20.0);
        CHECK(jetway.j.stage == JET_AWAY && a.orders == 0 && our_bridge() != NULL && a.door[0] <= 0.0);
        if (our_bridge()) { const Cab c = cab_of(our_bridge()); CHECK(ub_dist(c.x - a.x, c.z - a.z) < 70.0); }      /* at this stand */
        press("jet call"); run(140.0);
        CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0);
        press("jet send"); run(150.0); CHECK(jetway.j.stage == JET_AWAY && !w_any_out(&w));
    }
    frame_s = 1.0 / 30.0;
}
/* openSAM is started late, switched off and on again while its bridges are out */
static void test_opensam_comes_and_goes(void)
{
    int mode;
    for (mode = 0; mode < MODE_GUESS; ++mode) {
        scene = "openSAM starts late";
        begin(S_A7, mode); a.sam_there = a.sam_runs = w.sam = 0; w.xp[0] = w.xp[1] = 1; w.own[0] = w.own[1] = 0; sam_values(); run(20.0);
        CHECK(jetway.j.by == JET_BY_XPLANE);
        a.sam_there = a.sam_runs = w.sam = 1; w.xp[0] = w.xp[1] = 0; w.own[0] = w.own[1] = 1; w.state = W_IDLE; sam_values(); run(20.0);
        CHECK(jetway.j.by == JET_BY_OPENSAM); press("jet call"); run(130.0);
        CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0 && jetway.j.stage == JET_THERE && !ours[C_TOGGLE].n);
        CHECK(page_has(mode == MODE_SAM_WRONG ? "\"samfix\":1" : "\"samfix\":0"));
        scene = "openSAM is switched off";
        a.sam_runs = w.sam = 0; w.p[0] = w.p[1] = 0.0; w.state = W_IDLE; run(1.0);      /* its bridges vanish */
        CHECK(jetway.j.by == JET_BY_XPLANE && jetway.j.stage != JET_THERE && a.want[0] == 0 && a.want[2] == 0 && a.want[10] == 0);
        run(90.0); CHECK(jetway.j.stage == JET_AWAY && a.door[0] <= 0.0 && ours[C_TOGGLE].n == 1);
        scene = "openSAM is switched on";
        a.sam_runs = w.sam = 1; run(20.0); CHECK(jetway.j.by == JET_BY_OPENSAM); press("jet call"); run(130.0);
        CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && jetway.j.stage == JET_THERE);
        press("jet send"); run(150.0);
        scene = "openSAM's own window: the setting for X-Plane's bridges is switched off";      /* X-Plane's own ones stand there again */
        w.managed = 0; w.own[0] = w.own[1] = 0; w.xp[0] = w.xp[1] = 1; w.state = W_IDLE; run(20.0);
        press("jet call"); run(130.0);
        CHECK(jetway.j.stage == JET_CALLED && a.door[0] >= 1.0 && a.door[2] >= 1.0 && w.x[0] >= 1.0);
        toggle_pressed(); run(150.0); CHECK(jetway.j.stage == JET_AWAY && !w_any_out(&w));
    }
}
/* A service drives through a bridge that stands there: how many of its vehicles are not seen to drive */
static int hidden(int service)
{
    int i, row = 0, n = 0;
    for (i = 0; i < GS_VEHICLES; ++i) if (gs_vehicles[i].service == service) {
        if (gs_in_use(&gs_vehicles[i], jetway.place[service])) n += gs_seen(jetway.place[service], row) != GS_DRIVES;
        ++row;
    }
    return n;
}
/* Tug and stairs beside the bridges */
static void test_neighbours(void)
{
    int mode;
    for (mode = 0; mode < MODES; ++mode) {
        scene = "the neighbour's bridge on the right";                    /* it stands in the way of the tug, the dollies and the catering, whether this stand has bridges or not */
        begin(S_120A, mode); run(20.0); CHECK(hidden(GS_TUG) && hidden(GS_BAGS) && hidden(GS_CATER) && jetway_before_stairs());
        begin(S_RIGHT, mode); run(20.0); CHECK(hidden(GS_TUG) && hidden(GS_BAGS) && !jetway_before_stairs() && page_has("\"door\":[0,0,0]"));
        a.refusals = 0; press("jet call"); run(3.0); CHECK(a.refusals == 1 && !strcmp(a.refusal, "No jet bridge at this stand"));
        jetway_command(1); run(5.0); CHECK(hidden(GS_TUG)); a.upper[0] = 0; ++a.revision;                                    /* our own bridge is another matter */
        begin(S_EMPTY, mode); run(20.0); CHECK(!hidden(GS_TUG) && !hidden(GS_BAGS) && !hidden(GS_CATER) && jetway.place[GS_TUG] == 0);
    }
    scene = "tug and stairs";
    begin(S_A7, MODE_SAM); run(30.0);
    CHECK(jetway_before_stairs() && jetway_tug_may_come() && page_has("\"door\":[1,1,1]"));      /* parked bridges stand where the stairs drive */
    fp_push.stage = 1; a.refusals = 0; press("jet call"); CHECK(a.refusals == 1 && strstr(a.refusal, "The pushback tug is here")); fp_push.stage = 0;
    begin(S_EMPTY, MODE_SAM); run(30.0); CHECK(!jetway_before_stairs() && jetway_tug_may_come());
    scene = "the stairs stand there already";
    fp_services.on[GS_STAIRS] = 1; fp_services.in[GS_STAIRS] = 1.0; a.refusals = 0; press("jet call"); CHECK(a.refusals == 1 && strstr(a.refusal, "The stairs stand at the doors"));
    begin(S_A7, MODE_SAM); run(30.0); fp_services.on[GS_STAIRS] = 1; fp_services.in[GS_STAIRS] = 1.0; toggle_pressed(); run(3.0);
    CHECK(!fp_services.on[GS_STAIRS] && strstr(a.notice, "stairs leave"));      /* somebody else called them */
}
/* The scenery comes late, few frames, high rates, pause, replay, the switch of the upper deck bridge */
static void test_time_and_scenery(void)
{
    static const double frames[4] = {1.0 / 60.0, 1.0 / 20.0, 1.0 / 7.0, 0.4};
    static const double rates[4] = {1.0, 2.0, 8.0, 16.0};
    int i, k;
    double x, y, z;
    for (i = 0; i < 4; ++i) for (k = 0; k < 4; ++k) {
        scene = "frame and simulation rates";
        frame_s = frames[i];
        begin(S_A7, i & 1 ? MODE_SAM : MODE_XPLANE); a.rate = rates[k]; run(30.0); press("jet call"); run(400.0 / rates[k] + 30.0);
        CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0 && jetway.j.at_door);
        press("jet send"); run(500.0 / rates[k] + 60.0); CHECK(jetway.j.stage == JET_AWAY && !w_any_out(&w));
    }
    frame_s = 1.0 / 30.0;
    scene = "the ground is not loaded yet";
    begin(S_A7, MODE_SAM); a.no_terrain = 1; run(30.0); a.slope_n = 0.02; a.no_terrain = 0; a.ground_came = now; run(5.0); press("jet call"); run(130.0);
    CHECK(a.door[10] >= 1.0 && our_bridge()); if (our_bridge()) { const Cab c = cab_of(our_bridge()); sill_u1(&x, &y, &z); CHECK(y - c.y > 0.05 && y - c.y < 0.15); }
    scene = "pause";
    begin(S_A7, MODE_SAM); run(30.0); press("jet call"); run(20.0); a.paused = 1; run(60.0); CHECK(jetway.j.stage == JET_COMING); a.paused = 0; run(110.0); CHECK(jetway.j.stage == JET_THERE && a.door[10] >= 1.0);
    for (i = 0; i < 2; ++i) {                                               /* called and sent away in a pause: it is done when the simulator runs again */
        begin(S_A7, i ? MODE_XPLANE : MODE_SAM); run(30.0); a.paused = 1; run(5.0); press("jet call"); run(40.0); CHECK(a.door[0] <= 0.0 && !w_any_out(&w));
        a.paused = 0; run(130.0); CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0);
        a.paused = 1; run(5.0); press("jet send"); run(40.0); CHECK(a.door[0] >= 1.0 && w_any_out(&w)); a.paused = 0; run(150.0); CHECK(!w_any_out(&w) && jetway.j.stage == JET_AWAY && a.door[0] <= 0.0);
    }
    scene = "replay";
    begin(S_A7, MODE_SAM); run(30.0); press("jet call"); run(130.0); a.orders = 0;
    a.replay = 1; a.replayed = now; memset(a.door, 0, sizeof(a.door)); a.ahead = -400.0; a.speed = 5.0; run(20.0); CHECK(our_bridge() == NULL && a.orders == 0);
    a.refusals = 0; press("jet call"); CHECK(a.refusals == 1 && strstr(a.refusal, "replay"));
    a.replay = 0; a.stopped = now; a.speed = 0.0; a.ahead = 0.0; run(200.0); CHECK(jetway.j.wish == 0);
    scene = "the upper deck bridge switched off";
    begin(S_A7, MODE_SAM); run(30.0); jetway_command(1); run(3.0); CHECK(!our_bridge() && page_has("\"upper\":0"));
    press("jet call"); run(130.0); CHECK(a.door[0] >= 1.0 && a.door[10] <= 0.0 && !our_bridge());
    press("jet upper 1"); run(80.0); CHECK(a.door[10] >= 1.0 && our_bridge());
    press("jet upper 0"); run(80.0); CHECK(a.door[10] <= 0.0 && !our_bridge() && a.door[0] >= 1.0); a.upper[0] = 0; ++a.revision;
    scene = "the ground plugin is switched off";
    begin(S_A7, MODE_SAM); run(30.0); press("jet call"); run(130.0); a.drawer_runs = 0; a.stopped = now; self = P_GROUND; XPluginDisable(); self = P_AVIONICS; run(80.0);
    CHECK(a.door[10] <= 0.0 && a.door[0] >= 1.0 && page_has("the ground equipment plugin is not running"));
    a.drawer_runs = 1; self = P_GROUND; XPluginEnable(); self = P_AVIONICS; run(80.0); CHECK(a.door[10] >= 1.0 && our_bridge());
}
static unsigned seed;
static int dice(int n) { seed = seed * 1103515245u + 12345u; return (int)((seed >> 16) % (unsigned)n); }
static int said_times(const char *what)
{
    const char *p = a.said;
    int n = 0;
    while ((p = strstr(p, what)) != NULL) { ++n; ++p; }
    return n;
}
/* No airport files, no command, an older openSAM, one that does not answer, and a call before anything is known */
static void test_missing(void)
{
    int mode, i;
    for (mode = 0; mode < MODES; ++mode) {
        scene = "no airport files";
        begin(S_A7, mode); a.no_files = 1; run(60.0);
        CHECK(said_times("no airport data found") == 1 && !our_bridge());      /* once a flight, not twice a second */
        press("jet call"); run(150.0);
        CHECK(w_out(&w, 0) >= 1.0 && w_out(&w, 1) >= 1.0 && a.door[10] <= 0.0 && !our_bridge());
        CHECK(mode < MODE_GUESS ? a.door[0] >= 1.0 && a.door[2] >= 1.0 : a.door[0] <= 0.0 && page_has("open the doors yourself"));      /* nobody tells which bridges come */
        press("jet send"); run(150.0); CHECK(!w_any_out(&w) && jetway.j.stage == JET_AWAY);
        a.ahead = 6000.0; run(30.0); CHECK(said_times("no airport data found") == 1);
        scene = "called before the airport has been read";
        begin(S_A7, mode); a.slow = 12.0; run(0.3); press("jet call"); run(200.0);
        CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0);
    }
    scene = "an X-Plane without the command";
    jetway_shutdown(); a.no_toggle = 1; jetway_init(); begin(S_A7, MODE_XPLANE); a.no_toggle = 1; run(20.0); a.refusals = 0; press("jet call"); run(5.0);
    CHECK(a.refusals == 1 && a.orders == 0 && jetway.j.stage == JET_AWAY && !ours[C_TOGGLE].n);
    a.no_toggle = 0; run(3.0); press("jet call"); run(120.0); CHECK(a.door[0] >= 1.0);
    scene = "an openSAM before the setting for X-Plane's bridges";
    begin(S_A7, MODE_GUESS); value_named("opensam/manage_xp12_jetways")->there = 0; run(30.0); press("jet call"); run(130.0);
    CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0); press("jet send"); run(150.0); CHECK(!w_any_out(&w));
    scene = "an openSAM that tells no doors";      /* then its commands are not used either: X-Plane's toggle is */
    begin(S_A7, MODE_GUESS); value_named("opensam/jetway/door/status")->there = 0; w.sam = 0; run(30.0); press("jet call"); run(130.0);
    CHECK(jetway.j.by == JET_BY_XPLANE && a.door[0] >= 1.0 && a.door[2] >= 1.0); press("jet send"); run(150.0); CHECK(!w_any_out(&w));
    scene = "openSAM takes no order";
    for (i = 0; i < 2; ++i) {
        begin(S_A7, i ? MODE_SAM_56 : MODE_SAM); w.deaf = 1; run(30.0); a.refusals = 0; press("jet call"); run(60.0);
        CHECK(a.refusals == 1 && jetway.j.stage == JET_AWAY && a.door[0] <= 0.0 && a.orders >= 2 && a.orders <= 4);
        w.deaf = 0; press("jet call"); run(130.0); CHECK(a.door[0] >= 1.0);                                               /* the next press is a new try */
        w.deaf = 1; press("jet send"); run(260.0); CHECK(jetway.j.stage == JET_THERE && a.door[0] >= 1.0);                 /* they stay, and the doors open again */
        w.deaf = 0; press("jet send"); run(150.0); CHECK(!w_any_out(&w) && jetway.j.stage == JET_AWAY);
    }
}
/* A situation file brings back that the pilot had called them */
static void test_situation(void)
{
    int mode;
    scene = "a situation file";
    for (mode = 0; mode < MODES; ++mode) {
        begin(S_A7, mode); run(1.0); fp_services.on[GS_JETWAY] = 1; run(170.0);
        CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0);
        begin(S_A7, mode); a.ahead = -400.0; a.speed = 8.0; run(1.0); fp_services.on[GS_JETWAY] = 1; run(45.0);          /* saved while it taxied: forgotten */
        a.speed = 0.0; a.ahead = 0.0; run(60.0); CHECK(a.orders == 0 && jetway.j.stage == JET_AWAY);
        begin(S_A7, mode); a.slow = 12.0; run(1.0); fp_services.on[GS_JETWAY] = 1; run(190.0);                            /* a slow disk: the airport is known later */
        CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0);
    }
}
/* Damaged and very long airport files */
static void test_files(void)
{
    char path[1200], *whole = (char *)malloc(400000), *text = (char *)malloc(400000);
    size_t size, n, head;
    int round, i;
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", root, APT_FILE);
    f = fopen(path, "rb");
    if (!f || !whole || !text) exit(2);
    size = fread(whole, 1, 400000, f); fclose(f);
    scene = "a damaged airport file";
    seed = 77;
    for (round = 0; round < 120; ++round) {
        memcpy(text, whole, size); n = size;
        for (i = dice(40); i >= 0; --i) switch (dice(5)) {
            case 0: text[dice((int)n)] = (char)dice(256); break;
            case 1: text[dice((int)n)] = "0123456789.- \n\r\t"[dice(16)]; break;
            case 2: { const int at = dice((int)n), k = dice(60); if (at + k < (int)n) memset(text + at, '9', (size_t)k); break; }
            case 3: { const int at = dice((int)n), k = dice(90); if (at + k < (int)n) { memmove(text + at, text + at + k, n - (size_t)(at + k)); n -= (size_t)k; } break; }
            default: if (!dice(20)) n = (size_t)dice((int)n) + 1; break;
        }
        put(APT_FILE, text, n);
        begin(round % 6, round % MODES); run(5.0);
        CHECK(isfinite(jetway.in.need[0]) && isfinite(jetway.in.need[1]) && jetway.in.rows >= -1 && jetway.in.rows <= UB_TOWERS && isfinite(jetway.times.all));
        press("jet call"); run(16.0);
    }
    scene = "an airport file of 100,000 lines";
    f = fopen(path, "wb"); if (!f) exit(2);
    head = (size_t)(strstr(whole, "\n1 ") + 1 - whole);
    fwrite(whole, 1, head, f);
    for (i = 0; i < 100000; ++i) if (i % 50) fprintf(f, "1300 %.6f %.6f 10.0 gate jets Stand %d\n", -40.0 - i * 1e-4, 100.0 + i * 1e-4, i); else fprintf(f, "1 25 1 0 Y%03d Far away %d\n", i / 50 % 1000, i);
    fwrite(whole + head, 1, size - head, f); fclose(f);
    begin(S_A7, MODE_SAM); run(20.0); CHECK(jetway.list && jetway.list->n_rows == stands[S_A7].n && our_bridge());
    put(APT_FILE, whole, size); free(whole); free(text);
}
/* The worker is a thread of its own: X-Plane quits, or another aircraft is loaded, at any moment of its work */
static void test_thread(void)
{
    const struct timespec moment = {0, 200000};
    int i, k;
    scene = "the end while the worker reads";
    for (i = 0; i < 60; ++i) {
        jetway_shutdown(); CHECK(!jetway.ready && !jetway.list && !jetway.handler && !ours[C_TOGGLE].n);
        jetway_init(); a.real = 1; begin(i % 6, i % MODES);
        for (k = 0; k < 6 * i; ++k) { frame(); if (jetway_busy()) nanosleep(&moment, NULL); }      /* ever later: reading, planning, called */
        if (i & 1) press("jet call");
        for (k = 0; k < i; ++k) frame();
    }
    jetway_shutdown(); jetway_init();
    scene = "the worker as a thread";
    begin(S_A7, MODE_SAM);
    for (k = 0; k < 40000 && !our_bridge(); ++k) { frame(); if (jetway_busy()) nanosleep(&moment, NULL); }
    run(20.0); press("jet call"); run(130.0); CHECK(a.door[0] >= 1.0 && a.door[2] >= 1.0 && a.door[10] >= 1.0);
    jetway_reset(); while (jetway_busy() || jetway.again) { frame(); nanosleep(&moment, NULL); }
    a.real = 0;
}
/* Nothing goes on: what it costs */
static void test_cost(void)
{
    int calls;
    scene = "cost";
    begin(S_A7, MODE_SAM); run(60.0); calls = a.calls; run(60.0);
    printf("  calls to X-Plane a second: %d at a stand", (a.calls - calls) / 60); CHECK(a.calls - calls < 60 * 400);
    a.ground = 0; a.speed = 120.0; run(60.0); calls = a.calls; run(60.0); printf(", %d in flight\n", (a.calls - calls) / 60); CHECK(a.calls - calls < 60 * 160);
}
/* Everything at every moment. At the end one press brings all of them, and one more sends all of them away */
static void test_dice(void)
{
    int game, i;
    static char title[60];
    frame_s = 0.05;
    for (game = 0; game < 40; ++game) {
        int mode, stand, upper, rolled = 0;
        seed = (unsigned)game * 7919u + 5u; dice(2);
        mode = dice(MODES); stand = dice(6); snprintf(title, sizeof(title), "game %d: %s, %s", game, stands[stand].name, mode_names[mode]); scene = title; upper = stands[stand].upper;
        begin(stand, mode); a.slow = 0.1 * dice(40); w.stubborn = dice(2); w.arrives = dice(2); a.sam_first = dice(2); a.beacon = dice(2); run(dice(20));
        for (i = 0; i < 30; ++i) {
            switch (dice(15)) {
            case 0: case 1: case 2: if (!(jetway.j.count && jetway.j.ab == JAB_THERE && w.out)) press("jet call"); break;
            case 3: case 4: press("jet send"); break;
            case 5: case 6: a.beacon = !a.beacon; break;
            case 7: toggle_pressed(); break;
            case 8: a.paused = !a.paused; break;
            case 9: a.rate = dice(2) ? 8.0 : 1.0; break;
            case 10: emergency_ops = !emergency_ops; break;
            case 11: jetway_command(1); break;
            case 12: efb_door_go(jetway_doors[dice(3)], dice(2)); break;
            case 13: fp_push.stage = !fp_push.stage; break;
            default: if (!dice(3)) { a.ahead += dice(2) ? 1.6 : -1.6; rolled = !w.managed; } else a.engines[0] = !a.engines[0]; break;
            }
            run(dice(3) ? 0.1 * dice(80) : dice(80));
        }
        a.paused = a.beacon = emergency_ops = fp_push.stage = 0; a.rate = 1.0; memset(a.engines, 0, sizeof(a.engines)); a.upper[0] = 0; ++a.revision; run(5.0); a.ahead = 0.0; run(250.0);
        if (rolled) { w.x[0] = w.x[1] = 0.0; w.out = w.guess = 0; jetway_reset(); run(30.0); }      /* nobody tells whether X-Plane took them back: a new flight */
        memset(a.want, 0, sizeof(a.want)); press("jet send"); run(200.0);
        CHECK(!w_any_out(&w) && jetway.j.stage == JET_AWAY && jet_parked(&jetway.j) && a.door[0] <= 0.0 && a.door[2] <= 0.0 && a.door[10] <= 0.0);
        press("jet call"); run(200.0);
        for (i = 0; i < 2; ++i) CHECK((w_out(&w, i) >= 1.0) == (w.own[i] || w.xp[i]) && (a.door[2 * i] >= 1.0) == (w.own[i] || w.xp[i]));
        CHECK((a.door[10] >= 1.0 && jetway.j.at_door) == upper && (our_bridge() || !upper));
        press("jet send"); run(200.0);
        CHECK(!w_any_out(&w) && jetway.j.stage == JET_AWAY && a.door[0] <= 0.0 && a.door[2] <= 0.0 && a.door[10] <= 0.0 && (our_bridge() || !upper));
    }
    frame_s = 1.0 / 30.0;
}

int main(int argc, char **argv)
{
    int i;
    char name[256], signature[256], description[256];
    snprintf(root, sizeof(root), "%s/x", argc > 1 ? argv[1] : "/tmp"); mkdir(root, 0755);
    values_start(); files_start();
    a.stand = S_EMPTY; a.ground = 1; a.rate = 1.0; a.drawer_runs = 1; w_init(&w); w.sam = 0;
    grid_at(10.5, 20.5); aircraft_place();
    refs.latitude = XPLMFindDataRef("sim/flightmodel/position/latitude"); refs.longitude = XPLMFindDataRef("sim/flightmodel/position/longitude");
    refs.ground_speed = XPLMFindDataRef("sim/cockpit2/gauges/indicators/ground_speed_kt"); refs.beacon = XPLMFindDataRef("sim/cockpit2/switches/beacon_on");
    refs.engines = XPLMFindDataRef("sim/flightmodel2/engines/engine_is_burning_fuel"); refs.true_psi = XPLMFindDataRef("sim/flightmodel/position/true_psi");
    jetway_init();
    self = P_GROUND; CHECK(XPluginStart(name, signature, description) == 1 && XPluginEnable() == 1); self = P_AVIONICS;
    test_turnaround();
    test_answers();
    test_none_came();
    test_somebody_presses();
    test_second_door();
    test_who();
    test_why_not_ours();
    test_new_flight();
    test_opensam_comes_and_goes();
    test_neighbours();
    test_time_and_scenery();
    test_missing();
    test_situation();
    test_files();
    test_thread();
    test_cost();
    test_dice();
    jetway_shutdown();
    self = P_GROUND; XPluginDisable(); XPluginStop();
    for (i = 0; i < ARRAY_LEN(instances); ++i) CHECK(!instances[i].there);
    for (i = 0; i < n_values; ++i) CHECK(!values[i].own || !values[i].there);
    CHECK(!ours[C_TOGGLE].n);
    printf("%ld checks, %ld failed\n", checks, failed);
    if (!failed) printf("%ld checks passed\n", checks);
    return failed != 0;
}
