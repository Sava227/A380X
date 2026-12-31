/* SPDX-License-Identifier: GPL-3.0-or-later
 * The X-Plane side of the jet bridges (a380x_jetway.inc) at a made-up airport: apt.dat files, an .acf and openSAM's list in the test's folder, an openSAM and an
 * X-Plane that behave as docs/JET_BRIDGES.md says, doors that need 8 s, a worker that can be slow, and A380XGround's end of the datarefs. */
/* with: a380x_efb_core.c */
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
#include "XPLMUtilities.h"
#include "a380x_efb.h"
#include "test_dsf_make.h"
#include "test_opensam_mock.h"
#include "../ground/a380x_ground_model.h"
#include "../ground/upper_bridge.h"

static const char *scene = "";
static int errors, checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { if (++errors < 40) fprintf(stderr, "line %d, %s, %.1f s: %s\n", __LINE__, scene, w.t, #expr); } } while (0)
#define RAD UB_RAD

/* ---- The world --------------------------------------------------------------------------------------------------------------------------- */
enum { STAND_BOTH, STAND_AFTER, STAND_ONE, STAND_NONE, STAND_FAR, STAND_LONELY, STANDS };
typedef struct { double x, z, h, len, cab; int style, size; } Tower;
static const Tower towers[STANDS][3] = {
    {{28.5, 34.5, 113, 16.0, 116, 3, 11}, {26.0, 43.0, 112, 16.0, 93, 3, 1}},                                            /* both doors; ours moves with them */
    {{27.5, 42.5, 134, 15.0, 84, 0, 1}, {35.5, 31.5, 121, 18.0, 94, 0, 12}},                                             /* ours has to wait for the way */
    {{21.5, 42.5, 145, 15.0, 85, 2, 2}},                                                                                /* only M1L */
    {{0}},
    {{58.0, 70.0, -20, 14.0, 40, 1, 1}},                                                                                /* turned away from the aircraft */
    {{0}},                                                                                                              /* kilometres from the others, without bridges */
};
#define TURN 0.6                 /* X-Plane's grid is turned by this much where the airport is, and not quite as large as a sphere's */
#define OURS "Non-commercial open-source development build"
#define LIST_WRONG "icao\tfallback\nstudio\topenSAM\n\nicao A388\ndoor_2 -3.50 0.83 -12.50\n"
#define LIST_RIGHT "icao\tfallback\nstudio\topenSAM\n\nicao A388\ndoor_2 -3.58 -0.06 -14.37\n"

static struct {
    double t, lat0, lon0, x, z, psi, speed;          /* aircraft: local coordinates, true heading, m/s */
    int ground, beacon, engines[4], replay, paused, rate;
    OpenSam os;
    int sam, sam_on, api;                            /* installed, enabled, 5.6 */
    int xp12, toggles, out; double moved;            /* X-Plane's toggle: there, presses that reached it, its bridges are out, seconds since */
    int drawer, status; double sill;                 /* A380XGround: enabled; what it says */
    double door[20]; int want[20], opened;           /* doors; how often one was opened for a bridge */
    int no_thread, real_thread, emergency_doors; double slow;
    int planes_missing, files_missing;
    char upper[4]; unsigned revision;
    int calls, orders, changed, serial_was; float way_was, canopy_was; int show_was; double at_was[3], cab_x, cab_z, flying, lit;
} w;
static char folder[900], notice[200], refusal[200], status_text[200], said[8000];

static void stand_place(int stand, double *x, double *z) { *x = 3000.0 + 260.0 * stand + (stand == STAND_LONELY ? 2500.0 : 0.0); *z = -8000.0 + 90.0 * stand; }
static double stand_heading(int stand) { return stand == STAND_AFTER ? 341.0 : 37.0; }
static void to_local(double lat, double lon, double *x, double *z)
{
    const double n = (lat - w.lat0) * 110580.0, e = (lon - w.lon0) * 111383.0 * cos(w.lat0 * RAD), s = sin(TURN * RAD), c = cos(TURN * RAD);
    *x = e * c + n * s; *z = -(n * c - e * s);
}
static void from_local(double x, double z, double *lat, double *lon)
{
    const double s = sin(TURN * RAD), c = cos(TURN * RAD), e = x * c + z * s, n = x * s - z * c;
    *lat = w.lat0 + n / 110580.0; *lon = w.lon0 + e / (111383.0 * cos(w.lat0 * RAD));
}
static UbAnchor stand_anchor(int stand)
{
    UbAnchor a;
    stand_place(stand, &a.x, &a.z); a.psi = stand_heading(stand) + TURN;
    return a;
}
static void park(int stand, double ahead, double side)
{
    const UbAnchor a = stand_anchor(stand);
    ub_to_local(&a, side, UB_REF_Z + ahead, &w.x, &w.z); w.psi = stand_heading(stand); w.speed = 0.0;
}

/* ---- XPLM ------------------------------------------------------------------------------------------------------------------------------------ */
enum { R_LAT = 1, R_LON, R_ELEVATION, R_HEIGHT, R_TRUE, R_SPEED, R_BEACON, R_ENGINES, R_STATUS, R_NUMBER, R_DOORS, R_MANAGED, R_API, R_DRAWER, R_SILL, R_COUNT };
static const char *const ref_names[R_COUNT] = {
    [R_LAT] = "sim/flightmodel/position/latitude", [R_LON] = "sim/flightmodel/position/longitude", [R_ELEVATION] = "sim/flightmodel/position/elevation",
    [R_HEIGHT] = "sim/flightmodel/position/local_y", [R_TRUE] = "true", [R_SPEED] = "speed", [R_BEACON] = "beacon", [R_ENGINES] = "engines", [R_STATUS] = "opensam/jetway/status",
    [R_NUMBER] = "opensam/jetway/number", [R_DOORS] = "opensam/jetway/door/status", [R_MANAGED] = "opensam/manage_xp12_jetways", [R_API] = "opensam/api/jw/state",
    [R_DRAWER] = "a380x/xp12/ground/upper/status", [R_SILL] = "a380x/xp12/ground/upper/sill_m",
};
#define REF(i) ((XPLMDataRef)(intptr_t)(i))
XPLMDataRef XPLMFindDataRef(const char *name)
{
    int i;
    ++w.calls;
    for (i = 1; i < R_COUNT; ++i) if (!strcmp(name, ref_names[i])) return (i >= R_STATUS && i <= R_API && !w.sam) || (i == R_API && !w.api) || (i >= R_DRAWER && w.drawer < 0) ? NULL : REF(i);
    return NULL;
}
static int sam_runs(void) { return w.sam && w.sam_on; }
int XPLMGetDatai(XPLMDataRef ref)
{
    ++w.calls;
    switch ((int)(intptr_t)ref) {
    case R_BEACON: return w.beacon;
    case R_STATUS: return sam_runs() ? os_status(&w.os) : 0;
    case R_NUMBER: return sam_runs() ? os_number(&w.os) : 0;
    case R_MANAGED: return sam_runs() && w.os.managed;
    case R_API: return sam_runs() ? os_api(&w.os) : 0;
    case R_DRAWER: return w.status;
    default: CHECK(!"a whole number of this name"); return 0;
    }
}
int XPLMGetDatavi(XPLMDataRef ref, int *out, int offset, int count)
{
    int i;
    ++w.calls;
    for (i = 0; i < count; ++i) out[i] = ref == REF(R_ENGINES) ? w.engines[offset + i] : ref == REF(R_DOORS) && i < 2 && sam_runs() ? w.os.docked[i] : 0;
    return count;
}
float XPLMGetDataf(XPLMDataRef ref) { ++w.calls; return ref == REF(R_SPEED) ? (float)(w.speed * 1.944) : ref == REF(R_TRUE) ? (float)w.psi : ref == REF(R_SILL) ? (float)w.sill : 0.0f; }
double XPLMGetDatad(XPLMDataRef ref)
{
    double lat, lon;
    ++w.calls;
    from_local(w.x, w.z, &lat, &lon);
    return ref == REF(R_LAT) ? lat : ref == REF(R_LON) ? lon : ref == REF(R_ELEVATION) ? 26.0 : ref == REF(R_HEIGHT) ? -3.0 : 0.0;
}
void XPLMWorldToLocal(double lat, double lon, double alt, double *x, double *y, double *z) { ++w.calls; to_local(lat, lon, x, z); *y = alt - 29.0; }
void XPLMLocalToWorld(double x, double y, double z, double *lat, double *lon, double *alt) { ++w.calls; from_local(x, z, lat, lon); *alt = y + 29.0; }
void XPLMDebugString(const char *text) { if (strlen(said) + strlen(text) < sizeof(said)) strcat(said, text); }

static struct { char name[64]; XPLMGetDatai_f i; XPLMGetDataf_f f; XPLMGetDatad_f d; XPLMGetDatavf_f vf; XPLMGetDatavi_f vi; void *refcon; } pub[12];
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f gi, XPLMSetDatai_f si, XPLMGetDataf_f gf, XPLMSetDataf_f sf, XPLMGetDatad_f gd,
    XPLMSetDatad_f sd, XPLMGetDatavi_f gvi, XPLMSetDatavi_f svi, XPLMGetDatavf_f gvf, XPLMSetDatavf_f svf, XPLMGetDatab_f gb, XPLMSetDatab_f sb, void *refcon, void *write_refcon)
{
    int i;
    (void)si; (void)sf; (void)sd; (void)svi; (void)svf; (void)gb; (void)sb; (void)write_refcon;
    CHECK(!writable && type == (gi ? xplmType_Int : gf ? xplmType_Float : gd ? xplmType_Double : gvi ? xplmType_IntArray : xplmType_FloatArray));
    for (i = 0; i < 12 && pub[i].name[0]; ++i) CHECK(strcmp(pub[i].name, name));
    CHECK(i < 12);
    if (i == 12) return NULL;
    snprintf(pub[i].name, sizeof(pub[i].name), "%s", name); pub[i].i = gi; pub[i].f = gf; pub[i].d = gd; pub[i].vf = gvf; pub[i].vi = gvi; pub[i].refcon = refcon;
    return (XPLMDataRef)&pub[i];
}
void XPLMUnregisterDataAccessor(XPLMDataRef ref) { memset(ref, 0, sizeof(pub[0])); }
static int find_pub(const char *name)
{
    char full[80];
    int i;
    snprintf(full, sizeof(full), "a380x/xp12/ground/upper/%s", name);
    for (i = 0; i < 12; ++i) if (!strcmp(pub[i].name, full)) return i;
    return -1;
}
static double value(const char *name)      /* as A380XGround reads it */
{
    const int i = find_pub(name);
    return i < 0 ? NAN : pub[i].i ? pub[i].i(pub[i].refcon) : pub[i].f ? (double)pub[i].f(pub[i].refcon) : pub[i].d(pub[i].refcon);
}
static void places(int *out)      /* of the ground vehicles, as A380XGround reads them */
{
    int i;
    for (i = 0; i < 12 && strcmp(pub[i].name, "a380x/xp12/ground/place"); ++i) { }
    CHECK(i < 12 && pub[i].vi(pub[i].refcon, NULL, 0, 0) == GS_SERVICES && pub[i].vi(pub[i].refcon, out, 0, GS_SERVICES) == GS_SERVICES);
}
static int plan_of(UbPlan *p)
{
    float f[UB_PLAN_FLOATS] = {0};
    const int i = find_pub("plan");
    CHECK(i >= 0 && pub[i].vf(pub[i].refcon, NULL, 0, 0) == UB_PLAN_FLOATS && pub[i].vf(pub[i].refcon, f, 0, UB_PLAN_FLOATS) == UB_PLAN_FLOATS);
    return ub_plan_unpack(f, p);
}

enum { C_DOCK = 1, C_UNDOCK, C_TOGGLE };
#define COMMAND(i) ((XPLMCommandRef)(intptr_t)(i))
static XPLMCommandCallback_f handler; static void *handler_refcon; static int handlers;
XPLMCommandRef XPLMFindCommand(const char *name)
{
    ++w.calls;
    if (!strcmp(name, "openSAM/dock_jwy")) return w.sam ? COMMAND(C_DOCK) : NULL;
    if (!strcmp(name, "openSAM/undock_jwy")) return w.sam ? COMMAND(C_UNDOCK) : NULL;
    return !strcmp(name, "sim/ground_ops/jetway") && w.xp12 ? COMMAND(C_TOGGLE) : NULL;
}
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int before, void *refcon) { CHECK(c == COMMAND(C_TOGGLE) && before == 1 && !handlers); handler = f; handler_refcon = refcon; handlers = 1; }
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int before, void *refcon) { CHECK(c == COMMAND(C_TOGGLE) && f == handler && before == 1 && refcon == handler_refcon && handlers); handlers = 0; }
/* X-Plane's own bridges: begin, end; our handler sees both first and lets them through */
static void toggle(void)
{
    int goes = !handlers || handler(COMMAND(C_TOGGLE), xplm_CommandBegin, handler_refcon);
    if (handlers) handler(COMMAND(C_TOGGLE), xplm_CommandEnd, handler_refcon);
    CHECK(goes);
    ++w.toggles; w.out = !w.out; w.moved = 0.0;
}
static double u1(void) { return w.door[10]; }
void XPLMCommandOnce(XPLMCommandRef c)
{
    ++w.calls; ++w.orders;
    CHECK(c != NULL && !w.replay);
    if (c == COMMAND(C_TOGGLE)) { CHECK(!sam_runs()); CHECK(!w.out || (w.door[0] <= 0.01 && w.door[2] <= 0.01) || w.emergency_doors); toggle(); return; }
    CHECK(sam_runs() && !w.beacon);
    if (c == COMMAND(C_UNDOCK)) CHECK(w.door[0] <= 0.01 && w.door[2] <= 0.01 && u1() <= 0.01);      /* nobody loses the ground under his feet */
    os_order(&w.os, c == COMMAND(C_DOCK));
}
XPLMPluginID XPLMFindPluginBySignature(const char *s) { ++w.calls; return !strcmp(s, "openSAM.hotbso") && w.sam ? 3 : !strcmp(s, "org.a380x.xp12.ground") && w.drawer >= 0 ? 4 : XPLM_NO_PLUGIN_ID; }
int XPLMIsPluginEnabled(XPLMPluginID id) { ++w.calls; CHECK(id == 3 || id == 4); return id == 3 ? w.sam_on : w.drawer; }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *signature, char *description)
{
    (void)name; (void)signature; (void)description;
    CHECK(id == 3);
    snprintf(path, 1024, "%s/openSAM/mac_x64/openSAM.xpl", folder);
}
void XPLMGetNthAircraftModel(int index, char *file, char *path) { CHECK(index == 0); strcpy(file, "plane.acf"); snprintf(path, 512, "%s/plane.acf", folder); }

/* ---- The tablets (a380x_efb.c): what the bridges use of them ------------------------------------------------------------------------------------ */
#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
enum { FP_SVC_AWAY, FP_SVC_COMING, FP_SVC_THERE, FP_SVC_LEAVING };
enum { FPR_HDG_T };
static struct { XPLMDataRef latitude, longitude, ground_speed, beacon, engines; } refs;
static struct { int on[GS_SERVICES]; double in[GS_SERVICES], out[GS_SERVICES]; } fp_services;
static struct { int stage; } fp_push;
static unsigned char slide_armed[A380X_EFB_SLIDES];
static int emergency_ops;
static const A380XEfbPart *the_part;

static int fp_service_stage(const void *s, int i)
{
    (void)s;
    return fp_services.on[i] ? fp_services.in[i] >= 1.0 && fp_services.out[i] <= 0.0 ? FP_SVC_THERE : FP_SVC_COMING : fp_services.in[i] > 0.0 ? FP_SVC_LEAVING : FP_SVC_AWAY;
}
static double get_double(XPLMDataRef ref) { return ref ? XPLMGetDatad(ref) : 0.0; }
static float get_float(XPLMDataRef ref) { return ref ? XPLMGetDataf(ref) : 0.0f; }
static int get_int(XPLMDataRef ref) { return ref ? XPLMGetDatai(ref) : 0; }
static XPLMDataRef optional_ref(const char *name) { return XPLMFindDataRef(name); }
static double fp_ref(int i, double fallback) { (void)i; (void)fallback; return (double)XPLMGetDataf(REF(R_TRUE)); }
static int on_ground(void) { return w.ground; }
static int fp_standing(void) { return w.ground && fabs(w.speed) < 0.25; }
static int fp_replay(void) { return w.replay; }
static int fp_sim_rate(void) { return w.rate; }
static void set_text(char *to, const char *format, va_list args) { vsnprintf(to, 200, format, args); }
static void set_status(const char *format, ...) { va_list a; va_start(a, format); set_text(status_text, format, a); va_end(a); }
static void set_notice(const char *format, ...) { va_list a; va_start(a, format); set_text(notice, format, a); va_end(a); }
static void set_refusal(const char *format, ...) { va_list a; va_start(a, format); set_text(refusal, format, a); va_end(a); }
static void efb_changed(void) { ++w.changed; }
static float efb_door_ratio(int d) { return (float)w.door[d]; }
static int efb_slide_holds(int d) { return d < A380X_EFB_SLIDES && slide_armed[d] && w.door[d] <= 0.01; }
static int efb_door_go(int d, int open) { if (w.want[d] == open) return 0; w.want[d] = open; return 1; }
/* A door is opened for a bridge: is it really there? */
static void fp_door(int d, int open, int service)
{
    const int at = d == 0 ? 0 : d == 2 ? 1 : 2;
    CHECK(open && service && (d == 0 || d == 2 || d == 10) && !emergency_ops && fp_standing() && !w.replay);
    slide_armed[d] = 0;                                             /* as the tablet's own function does */
    if (at == 2) CHECK(value("show") == 1 && value("way") == 2.0 && value("canopy") == 1.0);
    else if (sam_runs()) CHECK(w.os.docked[at] || (w.os.guess && w.os.guessed >= 25.0));
    else CHECK(w.out && w.moved >= 25.0);
    ++w.opened;
    efb_door_go(d, open);
}
static void fp_service(int i, int on) { CHECK(i == GS_STAIRS && !on); fp_services.on[i] = on; }
static int efb_arg_int(const A380XEfbAction *a, int index, int lo, int hi, int *out)
{
    char *end;
    const long v = index < a->argc ? strtol(a->arg[index], &end, 10) : -1;
    if (index >= a->argc || *end || v < lo || v > hi) return 0;
    *out = (int)v;
    return 1;
}
const char *a380x_efb_setting(const char *key, const char *fallback) { CHECK(!strcmp(key, "CONFIG_A380X_UPPER_BRIDGE")); return w.upper[0] ? w.upper : fallback; }
unsigned a380x_efb_settings_revision(void) { return w.revision; }
int a380x_efb_set_setting(const char *key, const char *v) { CHECK(!strcmp(key, "CONFIG_A380X_UPPER_BRIDGE")); snprintf(w.upper, sizeof(w.upper), "%s", v); ++w.revision; return 1; }
int a380x_efb_add_part(const A380XEfbPart *part) { the_part = part; return 1; }

/* the worker: real, or a slow one that is done `slow` seconds later */
static void *(*worker)(void *); static double worker_wait;
static int worker_create(pthread_t *t, const pthread_attr_t *attr, void *(*f)(void *), void *arg)
{
    if (w.no_thread) return 1;
    if (w.real_thread) return pthread_create(t, attr, f, arg);
    CHECK(!worker && !arg);
    worker = f; worker_wait = w.slow;
    return 0;
}
static void worker_run(void) { void *(*f)(void *) = worker; worker = NULL; if (f) f(NULL); }
static int worker_join(pthread_t t, void **result) { if (w.real_thread) return pthread_join(t, result); worker_run(); return 0; }
#define pthread_create worker_create
#define pthread_join worker_join
#include "a380x_jetway.inc"
#undef pthread_create
#undef pthread_join

AptPath *a380x_airport_files(int *count)
{
    AptPath *p = (AptPath *)calloc(2, sizeof(AptPath));
    if (w.files_missing) { free(p); return NULL; }
    snprintf(p[0], sizeof(p[0]), "%s/%s", folder, w.files_missing ? "none.dat" : "custom.dat");
    snprintf(p[1], sizeof(p[1]), "%s/global.dat", folder);
    *count = 2;
    return p;
}

/* ---- Files ---------------------------------------------------------------------------------------------------------------------------------------- */
static void put(const char *name, const char *text)
{
    char path[1200];
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", folder, name);
    f = fopen(path, "wb");
    if (!f || fputs(text, f) < 0) exit(2);
    fclose(f);
}
static void write_stand(FILE *f, int stand, double off, const Tower *k, int n)
{
    const UbAnchor a = stand_anchor(stand);
    const double h = stand_heading(stand);
    double x, z, lat, lon;
    int i;
    ub_to_local(&a, off, UB_NOSE_Z, &x, &z); from_local(x, z, &lat, &lon);
    fprintf(f, "1300 %.8f %.8f %.2f gate jets|heavy Gate %d\n1301 F airline\n", lat, lon, h, stand + 1);
    for (i = 0; i < n; ++i) if (k[i].len > 0.0) {
        ub_to_local(&a, k[i].x + off, k[i].z, &x, &z); from_local(x, z, &lat, &lon);
        fprintf(f, "1500 %.8f %.8f %.1f %d %d %.1f %.2f %.1f\n", lat, lon, fmod(k[i].h + h + 720.0, 360.0), k[i].style, k[i].size, fmod(k[i].h + h + 720.0, 360.0), k[i].len, fmod(k[i].cab + h + 720.0, 360.0));
    }
}
static void write_airports(void)
{
    char path[1200];
    double lat, lon, x, z;
    int i;
    FILE *f;
    stand_place(0, &x, &z); from_local(x + 900.0, z - 500.0, &lat, &lon);
    snprintf(path, sizeof(path), "%s/custom.dat", folder); f = fopen(path, "wb"); if (!f) exit(2);
    fprintf(f, "I\n1200 made up\n\n1 20 0 0 ZZFA Far away\n100 45.00 1 0 0.25 1 3 0 09 %.6f %.6f 0 0 3 0 0 0 27 %.6f %.6f 0 0 3 0 0 0\n", lat + 1.0, lon, lat + 1.0, lon + 0.03);
    write_stand(f, STAND_NONE, 0.0, towers[STAND_BOTH], 3);                       /* a mistake in a far airport's rows does not bring its bridges here */
    fprintf(f, "\n1 26 1 0 ZZJB Test field\n1302 city Nowhere\n100 45.00 1 0 0.25 1 3 0 09 %.6f %.6f 0 0 3 0 0 0 27 %.6f %.6f 0 0 3 0 0 0\n", lat, lon, lat, lon + 0.03);
    for (i = 0; i < STANDS; ++i) write_stand(f, i, 0.0, towers[i], 3);
    fputs("1500 broken\n1500 10 20 30 4 77 30 12 40\n99\n", f);
    fclose(f);
    snprintf(path, sizeof(path), "%s/global.dat", folder); f = fopen(path, "wb"); if (!f) exit(2);
    fprintf(f, "I\n1200 made up\n\n1 26 1 0 ZZJB Test field, as X-Plane has it\n100 45.00 1 0 0.25 1 3 0 09 %.6f %.6f 0 0 3 0 0 0 27 %.6f %.6f 0 0 3 0 0 0\n", lat, lon, lat, lon + 0.03);
    write_stand(f, STAND_NONE, 0.0, towers[STAND_BOTH], 3);                       /* the pack above has this airport: these do not exist */
    write_stand(f, STAND_LONELY, 0.0, towers[STAND_BOTH], 3);
    fprintf(f, "\n17 26 0 0 ZZHP A heliport beside it\n102 H1 %.6f %.6f 0 20 20 1 0 0 0.25 0\n99\n", lat, lon);
    fclose(f);
}

/* ---- Time ---------------------------------------------------------------------------------------------------------------------------------------------- */
static void rules(double sim)      /* what must be true after every frame */
{
    const double way = value("way"), canopy = value("canopy");
    const int show = (int)value("show");
    const double at[3] = {value("anchor_lat"), value("anchor_lon"), value("anchor_psi")};
    UbPlan p;
    const int serial = plan_of(&p);
    double x, z;
    CHECK(way >= 0.0 && way <= 2.0 && canopy >= 0.0 && canopy <= 1.0 && (canopy == 0.0 || way == 2.0));
    CHECK(!show || (serial > 0 && w.flying < 1.3));
    if (serial != w.serial_was) CHECK((!w.show_was || w.way_was == 0.0f || !show) && way == 0.0);      /* a new plan only for a bridge that stands at its parked place */
    else if (serial) CHECK(at[0] == w.at_was[0] && at[1] == w.at_was[1] && at[2] == w.at_was[2]);
    if (show) {                                                     /* the cab never jumps, and is never faster than a hurrying bridge */
        const UbPose q = ub_way(&p, &ub_std, way);
        x = q.x - q.len * sin(q.h * RAD); z = q.z + q.len * cos(q.h * RAD);
        if (w.show_was && serial == w.serial_was) { CHECK(hypot(x - w.cab_x, z - w.cab_z) <= 1.65 * sim + 1e-4); CHECK(fabs(canopy - (double)w.canopy_was) <= 0.35 * sim + 1e-6); }
        w.cab_x = x; w.cab_z = z;
    }
    if (show && w.show_was && way != (double)w.way_was && way > 1.0) CHECK(w.door[10] <= 0.01);        /* no way with an open door at its canopy */
    if (show) { to_local(at[0], at[1], &x, &z); CHECK(hypot(x - w.x, z - w.z) < 320.0); }
    if (sim == 0.0 && show && w.show_was) CHECK(way == (double)w.way_was);
    if (show && w.show_was && w.way_was == 0.0f && way > 0.0) CHECK(w.lit >= 1.7);      /* its lamps first */
    w.lit = value("lamps") != 0.0 ? w.lit + sim : 0.0;
    w.way_was = (float)way; w.canopy_was = (float)canopy; w.show_was = show; w.serial_was = serial; memcpy(w.at_was, at, sizeof(at));
}
static void frame(double dt)
{
    const double sim = w.paused ? 0.0 : dt * w.rate, step = fmin(sim, 0.25 * w.rate);
    int i;
    w.t += dt; w.moved += step; w.flying = w.ground ? 0.0 : w.flying + dt;
    if (!w.replay) { w.x += w.speed * step * sin((w.psi + TURN) * RAD); w.z -= w.speed * step * cos((w.psi + TURN) * RAD); }
    if (sam_runs() && sim > 0.0) os_step(&w.os, step, w.beacon, w.ground, w.x, w.z);
    for (i = 0; i < 20; ++i) w.door[i] = ub_clamp(w.door[i] + (w.want[i] ? step : -step) / 8.0, 0.0, 1.0);
    if (fp_services.on[GS_STAIRS]) fp_services.in[GS_STAIRS] = 1.0; else fp_services.in[GS_STAIRS] = fmax(0.0, fp_services.in[GS_STAIRS] - step / 20.0);
    if (worker && (worker_wait -= dt) <= 0.0) worker_run();
    jetway_update(dt, sim);
    rules(step);
}
static void run(double seconds) { while (seconds > 1e-9) { frame(0.05); seconds -= 0.05; } }

/* ---- The pilot ------------------------------------------------------------------------------------------------------------------------------------------- */
static int act(int tablet, const char *text)
{
    char line[80];
    A380XEfbAction a;
    snprintf(line, sizeof(line), "1 jet %s", text);
    refusal[0] = notice[0] = 0;
    return a380x_efb_parse_action(line, &a) && !strcmp(a.verb, the_part->key) && the_part->action(tablet, &a);
}
static const char *page(int tablet)      /* frame.jet */
{
    static char text[2][600];
    A380XEfbJson j;
    a380x_efbj_init(&j, text[tablet], sizeof(text[tablet]));
    a380x_efbj_object(&j, NULL); the_part->json(&j, tablet); a380x_efbj_end(&j, '}');
    CHECK(a380x_efbj_finish(&j) > 0);
    return text[tablet];
}
static int shows(const char *part) { return strstr(page(0), part) && !strcmp(page(0), page(1)); }
static int logged(const char *text) { return strstr(said, text) != NULL; }
static int planned(const char *text)      /* in the line about the last plan */
{
    const char *p = said, *last = NULL;
    while ((p = strstr(p, "upper deck: bridge ")) != NULL) last = p++;
    p = last ? strstr(last, text) : NULL;
    return p && p < strchr(last, '\n');
}

/* The plugin starts, the aircraft stands at a stand, its beacon is off; `sam` 0: no openSAM */
static void begin(const char *name, int sam, int stand)
{
    jetway_shutdown();
    CHECK(!handlers && find_pub("plan") < 0 && !worker);
    memset(&w, 0, sizeof(w));
    scene = name; said[0] = notice[0] = refusal[0] = status_text[0] = 0;
    w.lat0 = 10.3; w.lon0 = 20.7; w.ground = 1; w.rate = 1; w.xp12 = 1; w.sam = w.sam_on = sam; w.drawer = 1; w.status = 1; w.sill = 8.31; w.revision = 77;
    os_init(&w.os); w.os.bridges = stand == STAND_NONE || stand == STAND_FAR || stand == STAND_LONELY ? 0 : stand == STAND_ONE ? 1 : 2; w.os.row = w.os.bridges > 0;
    if (stand == STAND_ONE) w.os.door[0] = 0;
    memset(&fp_services, 0, sizeof(fp_services)); fp_push.stage = emergency_ops = 0; memset(slide_armed, 1, sizeof(slide_armed));
    refs.latitude = REF(R_LAT); refs.longitude = REF(R_LON); refs.ground_speed = REF(R_SPEED); refs.beacon = REF(R_BEACON); refs.engines = REF(R_ENGINES);
    park(stand, 0.0, 0.0);
    jetway_init();
    run(18.0);
}
static void all_away(void)
{
    CHECK(shows("\"stage\":0") && value("way") == 0.0 && value("lamps") == 0.0 && !w.want[0] && !w.want[2] && !w.want[10] && w.door[0] == 0.0 && w.door[2] == 0.0 && w.door[10] == 0.0);
    CHECK(fp_service_stage(&fp_services, GS_JETWAY) == FP_SVC_AWAY);
}

/* ---- Scenes ------------------------------------------------------------------------------------------------------------------------------------------------- */
static void restored(void) { fp_services.on[GS_JETWAY] = 1; fp_services.in[GS_JETWAY] = 1.0; }      /* the list of services as a situation file with docked bridges leaves it */
/* The published plan leads to U1L of the aircraft where it stands, from a tower that is one of the airport's */
static void plan_fits(int stand)
{
    const UbAnchor real = {w.x, w.z, w.psi + TURN};
    UbAnchor at;
    UbPlan p;
    UbPose q;
    double x, z, nx, nz, tx, tz, best = 1e9;
    int i;
    CHECK(plan_of(&p) > 0);
    to_local(value("anchor_lat"), value("anchor_lon"), &x, &z); to_local(value("anchor_lat") + 0.001, value("anchor_lon"), &nx, &nz);
    at = ub_anchor(x, z, nx, nz, value("anchor_psi"));
    q = ub_way(&p, &ub_std, 2.0);
    ub_to_local(&at, q.x - q.len * sin(q.h * RAD), q.z + q.len * cos(q.h * RAD), &x, &z); ub_from_local(&real, x, z, &x, &z);
    CHECK(hypot(x - ub_std.cx, z - ub_std.cz) < 0.07);
    ub_to_local(&at, p.x, p.z, &tx, &tz);
    for (i = 0; i < 3; ++i) if (towers[stand][i].len > 0.0) { const UbAnchor a = stand_anchor(stand); ub_to_local(&a, towers[stand][i].x, towers[stand][i].z, &x, &z); best = fmin(best, hypot(x - tx, z - tz)); }
    CHECK(best < 0.02);
}
static void test_opensam(void)
{
    begin("openSAM, call and send", 1, STAND_BOTH);
    CHECK(logged("A380X jet bridges: 6 bridges and 6 stands around here") && logged("moved by openSAM") && logged("upper deck: bridge "));
    CHECK(shows("\"by\":1") && shows("\"stage\":0") && shows("\"door\":[1,1,1]") && shows("\"text\":\"\"") && shows("\"upper\":1") && shows("\"samfix\":0"));
    CHECK(value("show") == 1 && value("way") == 0 && !handlers && !w.orders);
    plan_fits(STAND_BOTH);
    CHECK(act(1, "call") && !refusal[0]); run(1.0);
    CHECK(!slide_armed[0] && !slide_armed[2] && !slide_armed[10] && slide_armed[1] && slide_armed[3] && !strncmp(notice, "Slides M1L, M2L and U1L disarmed", 32));
    CHECK(w.os.docks == 1 && shows("\"stage\":2") && fp_service_stage(&fp_services, GS_JETWAY) == FP_SVC_COMING);
    run(5.0); CHECK(value("lamps") == 1 && value("way") > 0 && w.door[0] == 0.0 && shows("\"door\":[2,2,2]"));
    run(60.0);
    CHECK(shows("\"stage\":3") && shows("\"door\":[3,3,3]") && w.door[0] == 1.0 && w.door[2] == 1.0 && w.door[10] == 1.0 && w.opened == 3 && value("lamps") == 0 && fp_service_stage(&fp_services, GS_JETWAY) == FP_SVC_THERE);
    CHECK(logged("at the doors (M1L there, M2L there, U1L there)") && logged("the sill of U1L is 8.31 m above the ground"));
    CHECK(act(0, "call") && !refusal[0]); run(5.0); CHECK(w.orders == 1 && w.door[0] == 1.0);                 /* they are there already */
    CHECK(act(0, "send")); run(3.0); CHECK(shows("\"stage\":4,\"door\":[4,4,4]") && w.door[0] < 0.9 && value("way") == 2.0 && w.orders == 1);
    run(100.0); all_away(); CHECK(w.os.undocks == 1 && w.orders == 2 && value("show") == 1 && !w.toggles);
    CHECK(shows("\"door\":[1,1,1]"));

    begin("openSAM presses by itself", 1, STAND_BOTH); w.os.arrives = 1; w.beacon = 1; run(5.0); w.beacon = 0;
    run(7.0); CHECK(!w.os.docks); run(60.0);
    CHECK(w.os.docks == 1 && !w.orders && w.opened == 3 && shows("\"stage\":3"));
    w.beacon = 1; run(2.0); CHECK(shows("\"stage\":4") && !w.want[0] && !w.want[2] && !w.want[10]); run(80.0); all_away(); CHECK(!w.orders);

    begin("beacon on: the wish waits", 1, STAND_BOTH); w.beacon = 1; run(5.0);
    CHECK(act(0, "call") && shows("\"by\":1")); run(30.0); CHECK(!w.orders && shows("\"stage\":1") && shows("Beacon off first") && fp_services.on[GS_JETWAY]);
    w.beacon = 0; run(80.0); CHECK(w.orders == 1 && w.os.docks == 1 && w.opened == 3);

    begin("one bridge only", 1, STAND_ONE); CHECK(shows("\"door\":[1,0,1]"));
    act(0, "call"); run(90.0); CHECK(shows("\"door\":[3,0,3]") && w.opened == 2 && w.door[2] == 0.0);

    begin("ours follows the others", 1, STAND_AFTER); plan_fits(STAND_AFTER);
    act(0, "call"); run(25.0); CHECK(value("way") == 0.0); run(80.0); CHECK(shows("\"door\":[3,3,3]"));
    act(0, "send"); run(10.0); CHECK(w.orders == 1); run(120.0); all_away(); CHECK(w.os.undocks == 1);

    begin("no bridge", 1, STAND_NONE); CHECK(shows("\"door\":[0,0,0]") && shows("No jet bridge at this stand") && value("show") == 0);
    act(0, "call"); run(30.0); CHECK(shows("\"stage\":0") && shows("No jet bridge at this stand") && !w.orders);
    begin("out of reach", 1, STAND_FAR); CHECK(shows("No jet bridge reaches the aircraft here") && value("show") == 0);
    begin("2 m short", 1, STAND_ONE); park(STAND_ONE, -4.0, 0.0); w.os.bridges = 0; w.os.row = 0; w.beacon = 1; run(5.0); w.beacon = 0; run(20.0);
    CHECK(shows("\"door\":[0,0,0]"));

    begin("a false promise", 1, STAND_BOTH); w.os.bridges = 0; w.beacon = 1; run(3.0); w.beacon = 0; run(15.0);
    act(0, "call"); run(40.0); CHECK(shows("\"stage\":0") && shows("No jet bridge reaches the aircraft here") && w.orders == 2 && !w.opened);

    begin("version 5.6", 1, STAND_BOTH); w.api = 1; run(3.0); act(0, "call"); run(60.0); CHECK(w.opened == 3); act(0, "send"); run(90.0); all_away();

    begin("openSAM leaves X-Plane's bridges alone", 1, STAND_BOTH); w.os.managed = 0; w.os.bridges = 0; w.beacon = 1; run(2.0); w.beacon = 0; run(16.0);
    act(0, "call"); run(3.0); CHECK(w.os.passed_on == 1 && shows("\"stage\":5") && shows("\"door\":[5,5,"));
    run(60.0); CHECK(w.door[0] == 1.0 && w.door[2] == 1.0); act(0, "send"); run(130.0); CHECK(w.os.passed_on == 2 && w.door[0] == 0.0); all_away();
}
static void test_xplane(void)
{
    begin("X-Plane alone", 0, STAND_BOTH);
    CHECK(shows("\"by\":2") && shows("\"door\":[1,1,1]") && handlers == 1 && logged("moved by X-Plane alone") && value("show") == 1);
    act(0, "call"); run(1.0); CHECK(w.toggles == 1 && w.out && shows("\"stage\":5") && shows("X-Plane does not tell when a bridge is there"));
    run(70.0); CHECK(w.opened == 3 && shows("\"door\":[5,5,3]") && fp_service_stage(&fp_services, GS_JETWAY) == FP_SVC_COMING);
    act(0, "send"); run(130.0); CHECK(w.toggles == 2 && !w.out); all_away();
    toggle(); run(70.0); CHECK(w.toggles == 3 && w.opened == 6 && w.orders == 2);                               /* X-Plane's own menu */
    toggle(); run(3.0); CHECK(!w.want[0] && !w.want[2] && !w.want[10] && shows("\"stage\":4")); run(80.0); all_away();

    begin("a wrong count", 0, STAND_BOTH);
    toggle(); run(1.0); act(1, "call"); run(1.0); CHECK(w.toggles == 1 && shows("X-Plane does not tell when a bridge is there"));      /* as long as they come nothing is corrected */
    run(65.0); w.out = 0;                                                                                       /* X-Plane's own window sent them back unseen */
    act(1, "call"); run(1.0); CHECK(w.toggles == 1 && shows("Press again within 10 s")); act(1, "call"); run(1.0); CHECK(shows("Corrected") && w.toggles == 1);
    act(1, "call"); run(1.0); CHECK(w.toggles == 2 && w.out);

    begin("no bridge", 0, STAND_NONE); act(0, "call"); run(5.0); CHECK(!w.toggles && shows("No jet bridge at this stand") && shows("\"stage\":0"));
    begin("an X-Plane without moving bridges", 0, STAND_BOTH); jetway_shutdown(); w.xp12 = 0; jetway_init(); run(4.0); act(0, "call"); run(5.0); CHECK(!w.orders && shows("No jet bridge at this stand"));

    begin("the scenery cannot be read", 0, STAND_BOTH); jetway_shutdown(); w.files_missing = 1; said[0] = 0; jetway_init(); run(10.0);
    CHECK(logged("no airport data found") && shows("\"door\":[0,0,0]") && value("show") == 0);
    act(0, "call"); run(40.0); CHECK(w.toggles == 1 && !w.opened && shows("open the doors yourself")); act(0, "send"); run(25.0); CHECK(w.toggles == 2);
    begin("no thread", 0, STAND_BOTH); jetway_shutdown(); w.no_thread = 1; said[0] = 0; jetway_init(); run(30.0); CHECK(logged("no thread") && value("show") == 0);
}
static void test_refusals(void)
{
    begin("what refuses a call", 1, STAND_BOTH);
    w.speed = 2.0; act(0, "call"); CHECK(strstr(refusal, "parked on the ground")); park(STAND_BOTH, 0.0, 0.0); run(1.0);
    fp_push.stage = 1; act(0, "call"); CHECK(strstr(refusal, "tug")); fp_push.stage = 0;
    fp_services.on[GS_STAIRS] = 1; run(1.0); act(0, "call"); CHECK(strstr(refusal, "stairs")); fp_services.on[GS_STAIRS] = 0; run(25.0);
    w.replay = 1; act(0, "call"); CHECK(strstr(refusal, "replay")); w.replay = 0;
    CHECK(!w.orders && !act(0, "come") && !act(0, "call now") && !act(0, "upper") && !act(0, "upper 2") && !act(0, "upper x") && !act(0, "send 1") && !act(0, "samfix 1"));

    begin("doors of the pilot", 1, STAND_NONE); w.want[0] = w.want[2] = w.want[10] = 1; run(30.0);
    CHECK(w.door[0] == 1.0 && w.door[2] == 1.0 && w.door[10] == 1.0);                     /* no bridge, no plan: nobody shuts them */

    begin("the stairs leave when openSAM presses", 1, STAND_BOTH); w.os.arrives = 1; w.beacon = 1; run(2.0); fp_services.on[GS_STAIRS] = 1; w.beacon = 0; run(12.0);
    CHECK(w.os.docks == 1 && !fp_services.on[GS_STAIRS] && strstr(notice, "stairs leave"));

    begin("EMERGENCY OPS", 1, STAND_BOTH); emergency_ops = 1; act(0, "call"); run(70.0);
    CHECK(slide_armed[0] && slide_armed[2] && slide_armed[10] && !w.opened && w.os.state == OS_DOCKED && shows("EMERGENCY OPS is on") && w.door[0] == 0.0);

    begin("one command for both", 1, STAND_BOTH);
    jetway_command(0); run(60.0); CHECK(w.opened == 3); jetway_command(0); run(90.0); all_away();
    jetway_command(1); run(1.0); CHECK(shows("\"upper\":0") && value("show") == 0 && !strcmp(w.upper, "0")); act(0, "call"); run(60.0); CHECK(w.opened == 5 && shows("\"door\":[3,3,0]"));
    act(1, "upper 1"); run(60.0); CHECK(w.opened == 6 && shows("\"door\":[3,3,3]") && value("show") == 1);
    jetway_command(1); run(3.0); CHECK(!w.want[10] && value("show") == 1 && w.door[0] == 1.0); run(80.0); CHECK(value("show") == 0 && shows("\"stage\":3"));      /* it leaves first, then it is gone */
}
static void test_drawer(void)
{
    UbPlan p;
    begin("no ground plugin", 1, STAND_BOTH); jetway_shutdown(); w.drawer = -1; jetway_init(); run(18.0);
    CHECK(value("show") == 0 && shows("\"door\":[1,1,0]") && shows("the ground equipment plugin is not running"));
    act(0, "call"); run(60.0); CHECK(w.opened == 2 && shows("\"stage\":3"));
    begin("textures not found", 1, STAND_BOTH); w.status = 2; run(1.0); CHECK(shows("jetway textures were not found") && logged("cannot be drawn (status 2)")); act(0, "call"); run(60.0); CHECK(w.opened == 2 && value("way") == 0.0);
    begin("another colour at the next stand", 1, STAND_BOTH); w.status = 2; run(3.0); CHECK(shows("jetway textures were not found") && value("show") == 0);
    w.beacon = 1; w.speed = 8.0; w.psi = 200.0; run(45.0); CHECK(plan_of(&p) == 0); said[0] = 0;
    park(STAND_AFTER, 0.0, 0.0); run(8.0); CHECK(plan_of(&p) > 0 && logged("cannot be drawn") && value("show") == 0);      /* the answer was about the last stand's bridge: asked again */
    w.status = 1; run(2.0); CHECK(value("show") == 1); w.beacon = 0; run(15.0); act(0, "call"); run(130.0); CHECK(w.opened == 3);
    begin("its object comes late", 1, STAND_BOTH); w.status = 0; act(0, "call"); run(50.0); CHECK(w.opened == 2 && shows("still being loaded") && value("way") == 0.0); w.status = 1; run(50.0); CHECK(w.opened == 3);
    begin("it ends while ours is out", 1, STAND_BOTH); act(0, "call"); run(60.0); w.drawer = 0; run(15.0); CHECK(!w.want[10] && w.want[0]); run(60.0); CHECK(value("way") == 0.0 && shows("\"stage\":3"));
}
static void test_place(void)
{
    const UbAnchor stand = stand_anchor(STAND_BOTH);
    UbPlan was, is;
    double x, z, bx, bz, nx, nz;
    int i, seen = 0;
    UbAnchor at;
    begin("rolling to the stand", 1, STAND_BOTH);
    w.beacon = 1; park(STAND_BOTH, -400.0, 0.4); jetway_reset(); w.speed = 5.0; run(1.0); CHECK(value("show") == 0);
    for (i = 0; i < 1600 && w.speed > 0.0; ++i) {
        double side, ahead;
        frame(0.05);
        ub_from_local(&stand, w.x, w.z, &side, &ahead); ahead -= UB_REF_Z;
        if (value("show") == 1 && !seen) { CHECK(ahead > -152.0 && ahead < -140.0); seen = 1; }
        if (ahead > -0.4) w.speed = 0.0;
    }
    CHECK(seen && plan_of(&was) > 0); at = ub_anchor(0, 0, 0, -1, 0);
    to_local(value("anchor_lat"), value("anchor_lon"), &x, &z); to_local(value("anchor_lat") + 0.001, value("anchor_lon"), &nx, &nz); at = ub_anchor(x, z, nx, nz, value("anchor_psi"));
    CHECK(hypot(x - stand.x, z - stand.z) < 0.05);
    { UbPose q = ub_way(&was, &ub_std, 0.0); ub_to_local(&at, q.x - q.len * sin(q.h * RAD), q.z + q.len * cos(q.h * RAD), &bx, &bz); }
    run(4.0); CHECK(plan_of(&is) > 0 && value("show") == 1);
    to_local(value("anchor_lat"), value("anchor_lon"), &x, &z); to_local(value("anchor_lat") + 0.001, value("anchor_lon"), &nx, &nz); at = ub_anchor(x, z, nx, nz, value("anchor_psi"));
    CHECK(hypot(x - w.x, z - w.z) < 0.01);
    { UbPose q = ub_way(&is, &ub_std, 0.0); ub_to_local(&at, q.x - q.len * sin(q.h * RAD), q.z + q.len * cos(q.h * RAD), &nx, &nz); }
    CHECK(hypot(nx - bx, nz - bz) < 0.05);                                                                   /* the pilot saw it standing there: it did not jump */
    w.beacon = 0; act(0, "call"); run(80.0); CHECK(w.opened == 3);

    begin("too far to the side", 1, STAND_BOTH); park(STAND_BOTH, -100.0, 40.0); w.speed = 5.0; run(4.0);
    park(STAND_BOTH, 0.0, 13.0); w.os.bridges = 2; w.beacon = 1; run(3.0); w.beacon = 0; run(20.0); CHECK(shows("\"door\":[1,1,0]") && shows("No room for the upper deck bridge"));
    begin("bridges that only openSAM knows", 1, STAND_NONE); w.os.bridges = 2; w.os.row = 1; w.os.door[0] = 0; w.os.door[1] = 1; w.beacon = 1; run(3.0); w.beacon = 0; run(20.0);
    CHECK(shows("\"door\":[1,1,0]") && shows("The upper deck cannot be reached at this stand") && !shows("No jet bridge")); act(0, "call"); run(60.0); CHECK(shows("\"door\":[3,3,0]") && w.opened == 2 && !w.want[10]);

    begin("it rolls off while docked", 1, STAND_BOTH); act(0, "call"); run(60.0);
    w.speed = 1.5; run(1.5); CHECK(!w.want[0] && !w.want[2] && !w.want[10] && value("show") == 0 && shows("The aircraft moved"));
    run(10.0); w.speed = 0.0; run(60.0); CHECK(shows("\"stage\":0") && !w.toggles);
    begin("it is pushed back while docked", 1, STAND_BOTH); act(0, "call"); run(60.0); w.speed = -1.5; run(1.5); CHECK(value("show") == 0 && !w.want[0]); run(20.0); CHECK(value("show") == 0);
    begin("away, and back at the next stand", 1, STAND_BOTH); act(0, "call"); run(60.0); act(0, "send"); run(90.0);
    w.beacon = 1; w.speed = 8.0; w.psi = 200.0; run(30.0); CHECK(value("show") == 1); run(15.0); CHECK(value("show") == 0);
    park(STAND_AFTER, 0.0, 0.0); run(8.0); w.beacon = 0; run(20.0); CHECK(value("show") == 1); plan_fits(STAND_AFTER); act(0, "call"); run(130.0); CHECK(w.opened == 6);

    begin("it flies", 1, STAND_BOTH); w.ground = 0; run(3.0); CHECK(value("show") == 0 && shows("\"stage\":0") && shows("\"door\":[0,0,0]"));
    begin("only a pack that does not count has bridges here", 0, STAND_LONELY); run(5.0); CHECK(logged("2 files") && jetway.in.rows == 0 && value("show") == 0 && shows("No jet bridge at this stand"));
    begin("the tug pushes it a hand's breadth", 1, STAND_BOTH); x = w.x; w.x += 0.2; run(4.0); plan_fits(STAND_BOTH); CHECK(value("show") == 1 && fabs(w.x - x - 0.2) < 1e-9);
}
static void test_time(void)
{
    int i;
    double way;
    begin("a pause", 1, STAND_BOTH); act(0, "call"); run(20.0); way = value("way"); w.paused = 1; run(200.0); CHECK(way > 0.1 && value("way") == way && value("lamps") == 1); w.paused = 0; run(50.0); CHECK(w.opened == 3);
    begin("four times as fast", 1, STAND_BOTH); act(0, "call"); w.rate = 4; run(25.0); CHECK(w.opened == 3); act(0, "send"); run(45.0); all_away();
    begin("long frames", 1, STAND_BOTH); act(0, "call"); for (i = 0; i < 300; ++i) frame(2.5); CHECK(w.opened == 3);
    begin("a replay", 1, STAND_BOTH); act(0, "call"); run(60.0); w.replay = 1; i = w.orders; run(30.0); CHECK(shows("\"stage\":3") && w.want[0] && w.orders == i && value("way") == 2.0); w.replay = 0; run(5.0); CHECK(shows("\"stage\":3") && w.opened == 3);
    begin("a new flight", 1, STAND_BOTH); act(0, "call"); run(60.0); memset(w.door, 0, sizeof(w.door)); memset(w.want, 0, sizeof(w.want)); os_init(&w.os); park(STAND_AFTER, 0.0, 0.0); said[0] = 0; jetway_reset(); run(0.05);
    CHECK(value("show") == 0 && value("way") == 0.0); run(20.0); CHECK(logged("stands around here") && value("show") == 1 && shows("\"stage\":0")); plan_fits(STAND_AFTER);
    begin("a slow computer", 1, STAND_BOTH); jetway_shutdown(); w.slow = 20.0; jetway_init(); run(11.0); act(0, "call"); run(3.0); CHECK(w.os.docks == 1 && value("show") == 0);      /* the airport's bridges do not wait for ours */
    run(34.0); CHECK(w.opened == 2); run(60.0); CHECK(w.opened == 3 && shows("\"door\":[3,3,3]"));
    begin("X-Plane alone on a slow computer", 0, STAND_BOTH); jetway_shutdown(); w.slow = 20.0; jetway_init(); run(5.0); act(0, "call"); run(5.0); CHECK(!w.toggles && shows("Looking for the bridges")); run(20.0); CHECK(w.toggles == 1);
    begin("a situation file brings the pilot's wish back", 1, STAND_BOTH); act(0, "call"); run(60.0);
    memset(w.door, 0, sizeof(w.door)); memset(w.want, 0, sizeof(w.want)); os_init(&w.os); w.os.bridges = 2; w.os.row = 1; w.opened = 0; jetway_reset(); w.speed = 1.0; run(0.4); CHECK(!fp_services.on[GS_JETWAY]);
    restored(); run(3.0); CHECK(!w.os.docks && !refusal[0] && !fp_services.on[GS_JETWAY]);      /* it does not stand yet */
    w.speed = 0.0; run(1.0); CHECK(fp_services.on[GS_JETWAY] && shows("\"stage\":1")); run(130.0); CHECK(w.os.docks == 1 && w.opened == 3 && shows("\"stage\":3"));
    begin("the same without openSAM", 0, STAND_BOTH); restored(); run(1.0); CHECK(w.toggles == 1 && shows("\"stage\":5")); run(80.0); CHECK(w.toggles == 1 && w.opened == 3);
    begin("a situation file from the air", 1, STAND_BOTH); w.ground = 0; run(3.0); restored(); run(40.0); w.ground = 1; run(30.0); CHECK(!w.orders && !fp_services.on[GS_JETWAY]);
    begin("a new flight while the old one is read", 1, STAND_BOTH); w.slow = 6.0; jetway_reset(); run(1.0); park(STAND_AFTER, 0.0, 0.0); jetway_reset(); run(40.0); plan_fits(STAND_AFTER);
    begin("a new flight while it plans", 1, STAND_BOTH); w.slow = 4.0; park(STAND_BOTH, 1.5, 0.0); run(3.2); CHECK(worker && jetway.planning);
    jetway_reset(); park(STAND_AFTER, 0.0, 0.0);
    for (i = 0; i < 600; ++i) {                                     /* the answer for the last stand comes, and nobody wants it */
        UbPlan p;
        double x, z;
        frame(0.05);
        if (plan_of(&p)) { to_local(value("anchor_lat"), value("anchor_lon"), &x, &z); CHECK(hypot(x - w.x, z - w.z) < 0.5); }
    }
    plan_fits(STAND_AFTER);
    begin("the end while it reads", 1, STAND_BOTH); w.slow = 60.0; jetway_reset(); run(1.0); jetway_shutdown(); CHECK(!worker && !handlers);
    begin("real threads", 1, STAND_BOTH); jetway_shutdown(); w.real_thread = 1; jetway_init();
    for (i = 0; i < 4000 && value("show") != 1; ++i) { frame(0.05); if (jetway_busy()) usleep(1000); }
    plan_fits(STAND_BOTH); act(0, "call"); run(60.0); CHECK(w.opened == 3); jetway_reset(); run(1.0); jetway_shutdown();
}
static void test_opensam_comes_and_goes(void)
{
    begin("openSAM is switched off while docked", 1, STAND_BOTH); act(0, "call"); run(60.0); w.sam_on = 0; run(4.0);
    CHECK(shows("\"by\":2") && !w.want[0] && !w.want[2] && !w.want[10] && handlers == 1); run(90.0); all_away(); act(0, "call"); run(2.0); CHECK(w.toggles == 1);
    begin("openSAM starts later", 0, STAND_BOTH); w.sam = w.sam_on = 1; run(12.0); CHECK(shows("\"by\":1") && !handlers); act(0, "call"); run(60.0); CHECK(w.opened == 3 && !w.toggles);
}
static void test_list(void)
{
    char path[1200], text[600] = "";
    FILE *f;
    put("openSAM/planes.cfg", LIST_WRONG);
    begin("openSAM's list has the wrong second door", 1, STAND_BOTH);
    CHECK(shows("\"samfix\":1") && fabs(jetway.m2z - (UB_REF_Z + 12.5)) < 0.01 && planned("overlaps the bridge at M2L"));      /* no room beside it: ours comes all the same */
    if (value("show") == 1) plan_fits(STAND_BOTH);
    CHECK(act(1, "samfix") && strstr(notice, "load the aircraft again")); CHECK(shows("\"samfix\":2") && logged("openSAM's list corrected"));
    CHECK(act(1, "samfix") && strstr(refusal, "needs no correction"));
    snprintf(path, sizeof(path), "%s/openSAM/planes.cfg", folder); f = fopen(path, "rb"); if (f) { text[fread(text, 1, sizeof(text) - 1, f)] = 0; fclose(f); }
    CHECK(strstr(text, "door_2 -3.58 -0.06 -14.37\n\nicao A388\ndoor_2 -3.50 0.83 -12.50\n"));
    jetway_reset(); a380x_efb_aircraft_loaded(); run(20.0); CHECK(shows("\"samfix\":0") && fabs(jetway.m2z - 19.32) < 0.01 && planned("together with the others") && !planned("overlaps"));
    put("openSAM/planes.cfg", LIST_WRONG); jetway_reset(); a380x_efb_aircraft_loaded(); run(20.0); put("openSAM/planes.cfg", "# another one\n"); CHECK(act(0, "samfix") && strstr(refusal, "nothing was changed") && shows("\"samfix\":1"));
    put("openSAM/planes.cfg", LIST_WRONG); begin("a wrong second door where no bridge goes to it", 1, STAND_ONE); CHECK(shows("\"samfix\":1") && planned("to the door") && !planned("overlaps"));
    begin("the list without openSAM", 0, STAND_BOTH); CHECK(shows("\"samfix\":0") && fabs(jetway.m2z - (UB_REF_Z + 13.773)) < 0.01); act(0, "samfix"); CHECK(refusal[0]);
    w.sam = w.sam_on = 1; run(12.0); CHECK(shows("\"samfix\":1"));                                                          /* started later: read then */
    begin("the list of openSAM after a new flight", 0, STAND_BOTH); w.sam = w.sam_on = 1; jetway_reset(); run(5.0); CHECK(shows("\"samfix\":1"));
    put("openSAM/planes.cfg", LIST_RIGHT);
}
/* A small building with its middle at x, z in the frame of the aircraft at this stand, in the scenery's tile */
static void put_building(int stand, double x, double z, double half)
{
    static DsfFile file;
    DsfFac f = {"lib/hut.fac", 9, 0, {0}, {0}, {0}};
    const UbAnchor a = stand_anchor(stand);
    char path[1200];
    double lx, lz;
    for (; f.n < 4; ++f.n) { ub_to_local(&a, x + (f.n == 1 || f.n == 2 ? half : -half), z + (f.n > 1 ? half : -half), &lx, &lz); from_local(lx, lz, &f.lat[f.n], &f.lon[f.n]); }
    dsf_make(&file, &f, 1, 3, 12, 1);
    snprintf(path, sizeof(path), "%s/+10+020/+10+020.dsf", folder); dsf_save(path, file.b, file.n);
}
/* Metres between the published plan's bridge and that building, on its whole way */
static double hut_gap(double x, double z, double half)
{
    UbPlan p;
    UbShape hut, a[UB_SHAPES];
    double gap = 1e9;
    int i, j, n;
    if (!plan_of(&p)) return -1.0;
    ub_box(&hut, x, z, 0.0, -half, half, -half, half, 0.0, 9.0, UT_WALL);
    for (i = 0; i <= 200; ++i) { const UbPose q = ub_way(&p, &ub_std, i / 100.0); n = ub_up_shapes(&q, a); for (j = 0; j < n; ++j) if (a[j].tag != UT_TOWER) gap = fmin(gap, ub_shape_gap(a + j, &hut, 5.0)); }
    return gap;
}
static void test_scenery(void)
{
    char path[1200];
    UbPlan p, q;
    UbPose s;
    double x, z;
    begin("nothing known about the scenery", 1, STAND_BOTH);
    CHECK(plan_of(&p) && logged("size") && !logged("touches")); s = ub_way(&p, &ub_std, 0.0); x = s.x - s.len * sin(s.h * RAD); z = s.z + s.len * cos(s.h * RAD);
    CHECK(hut_gap(x, z, 1.0) < 0.0);
    snprintf(path, sizeof(path), "%s/+10+020", folder); mkdir(path, 0755);
    put_building(STAND_BOTH, x, z, 1.0);
    begin("a building where the bridge would park", 1, STAND_BOTH);
    plan_fits(STAND_BOTH); CHECK(hut_gap(x, z, 1.0) >= 0.25 && !logged("touches")); act(0, "call"); run(75.0); CHECK(w.opened == 3 && value("way") == 2.0);
    put_building(STAND_BOTH, 12.0, 18.0, 1.0);
    begin("a building close to the door", 1, STAND_BOTH); CHECK(plan_of(&q) && logged("touches the scenery"));
    put("+10+020/+10+020.dsf", "7z, packed");
    begin("a packed tile", 1, STAND_BOTH); CHECK(plan_of(&q) && q.h0 == p.h0 && q.l0 == p.l0 && q.x == p.x && !logged("touches"));
    snprintf(path, sizeof(path), "%s/+10+020/+10+020.dsf", folder); remove(path);
}
/* "Stop 2 m further ahead" is said where it is true, and nowhere else: the aircraft drives them */
static void test_promise(void)
{
    static const struct { int stand; double side, ahead; } line[5] =      /* where the plans of these stands begin, coming from behind */
        {{STAND_BOTH, 0.0, -20.5}, {STAND_BOTH, 3.0, -22.0}, {STAND_BOTH, 3.0, -1.0}, {STAND_AFTER, 0.0, -19.0}, {STAND_ONE, 0.0, -15.5}};
    int i, s, promised = 0;
    for (s = 0; s < 5; ++s) for (i = -6; i <= 1; ++i) {
        const double ahead = line[s].ahead + 0.5 * i;
        int said;
        begin("2 m further ahead", 1, line[s].stand); park(line[s].stand, ahead, line[s].side); run(4.0);
        said = jetway.ahead; promised += said;
        CHECK(jetway.result && !(said && jetway.result > 0));
        if (jetway.result > 0) continue;
        park(line[s].stand, ahead + 2.0, line[s].side); run(4.0);
        CHECK(said == (jetway.result > 0));
    }
    CHECK(promised >= 12);
}
/* The ground vehicles beside the bridges */
static void test_vehicles(void)
{
    int at[GS_SERVICES], now[GS_SERVICES], i;
    begin("no bridges, the usual places", 1, STAND_NONE); places(at);
    for (i = 0; i < GS_SERVICES; ++i) CHECK(at[i] == 0);
    fp_services.in[GS_BAGS] = 1.0; CHECK(jetway_tug_may_come() && !jetway_before_stairs());
    begin("beside the bridges", 1, STAND_BOTH); places(at); CHECK(at[GS_ASU] & 1 && at[GS_ACU] & 1 && at[GS_TUG] & 1);
    fp_services.in[GS_BAGS] = 1.0; CHECK(!jetway_tug_may_come()); fp_services.in[GS_BAGS] = 0.0; CHECK(jetway_tug_may_come());
    fp_services.in[GS_ASU] = 1.0; w.z += 250.0; run(0.6); places(now); CHECK(now[GS_ASU] == at[GS_ASU] && now[GS_ACU] == 0);      /* away from the stand; one that is there stays */
    fp_services.in[GS_ASU] = 0.0; run(0.2); places(now); CHECK(now[GS_ASU] == 0);
    begin("bridges that cannot come", 1, STAND_FAR); CHECK(shows("No jet bridge reaches the aircraft here") && value("show") == 0 && logged("1 bridges beside the ground vehicles"));
    jetway.room.no_stairs = 1; CHECK(!jetway_before_stairs());      /* the stairs are the only way on board then */
    begin("without the upper bridge", 1, STAND_BOTH); CHECK(act(0, "upper 0")); run(3.0); places(now); CHECK(value("show") == 0 && now[GS_ASU] & 1 && now[GS_ACU] & 1);
    CHECK(act(0, "upper 1")); run(3.0); CHECK(value("show") == 1 && plan_of(&(UbPlan){0}) > 0); places(now); CHECK(!memcmp(now, at, sizeof(now)));
    begin("its textures were not found", 1, STAND_BOTH); jetway_shutdown(); w.status = 2; jetway_init(); run(18.0); places(now); CHECK(value("show") == 0 && now[GS_ASU] & 1);
    begin("nobody draws them", 1, STAND_BOTH); jetway_shutdown(); w.drawer = -1; jetway_init(); run(18.0); places(now); CHECK(now[GS_ASU] == 0 && !jetway_before_stairs());
    begin("a new flight", 1, STAND_BOTH); jetway_reset(); places(now); for (i = 0; i < GS_SERVICES; ++i) CHECK(now[i] == 0);
    run(18.0); places(now); CHECK(!memcmp(now, at, sizeof(now))); jetway.room.no_stairs = 1; CHECK(jetway_before_stairs());
}
static void test_cost(void)
{
    int i;
    begin("nothing goes on", 1, STAND_BOTH); w.calls = 0; for (i = 0; i < 600; ++i) jetway_update(1.0 / 60.0, 1.0 / 60.0);      /* 10 s at 60 pictures a second */
    CHECK(w.calls < 10 * 250);
    printf("%d X-Plane calls a second at a stand", w.calls / 10);
    w.ground = 0; run(5.0); w.calls = 0; for (i = 0; i < 600; ++i) jetway_update(1.0 / 60.0, 1.0 / 60.0);
    CHECK(w.calls < 10 * 160); printf(", %d in flight\n", w.calls / 10);
}
/* Whatever happens at whatever moment: the rules hold, and afterwards the bridges can be called and sent away as ever */
static void test_every_moment(void)
{
    enum { E_CALL, E_SEND, E_BOTH, E_UPPER, E_BEACON, E_ROLL, E_RESET, E_SAM, E_DRAWER, E_REPLAY, E_EMERGENCY, E_FLIES, EVENTS };
    int sam, e, k;
    for (sam = 0; sam < 2; ++sam) for (e = 0; e < EVENTS; ++e) for (k = (e + sam) & 1; k < 14; k += 2) {      /* test_part_jetway.c does every moment */
        static char name[60];
        snprintf(name, sizeof(name), "%s, event %d at %d s", sam ? "openSAM" : "X-Plane alone", e, k * 11);
        begin(name, sam, STAND_ONE);
        act(0, "call"); run(fmin(70.0, k * 11.0)); if (k > 6) { act(0, "send"); run((k - 6) * 11.0); }
        switch (e) {
        case E_CALL: act(1, "call"); break;
        case E_SEND: act(1, "send"); break;
        case E_BOTH: act(1, "send"); act(0, "call"); act(1, "send"); break;
        case E_UPPER: act(1, "upper 0"); run(4.0); act(1, "upper 1"); break;
        case E_BEACON: w.beacon = 1; run(6.0); w.beacon = 0; break;
        case E_ROLL: w.speed = 1.0; run(3.0); if (k & 1) w.out = 0; w.speed = 0.0; run(1.0); w.speed = -1.0; run(3.0); w.speed = 0.0; break;      /* X-Plane's bridges stay, or go back */
        case E_RESET: os_init(&w.os); w.os.bridges = 1; w.os.door[0] = 0; w.out = 0; memset(w.door, 0, sizeof(w.door)); memset(w.want, 0, sizeof(w.want)); jetway_reset(); break;
        case E_SAM: w.sam = 1; w.sam_on = !sam; break;
        case E_DRAWER: w.drawer = 0; run(5.0); w.drawer = 1; break;
        case E_REPLAY: w.replay = 1; run(8.0); w.replay = 0; break;
        case E_EMERGENCY: emergency_ops = w.emergency_doors = 1; run(5.0); emergency_ops = 0; break;
        default: w.ground = 0; run(4.0); w.ground = 1; w.out = 0; break;
        }
        run(130.0);
        if (!shows("\"stage\":0")) { act(0, "send"); run(140.0); }
        w.emergency_doors = 0;
        CHECK(shows("\"stage\":0")); w.opened = 0;
        act(0, "call"); run(1.0); if (shows("Press again within")) { act(0, "call"); run(1.0); act(0, "call"); }
        if (shows("open the doors yourself")) {                                                                  /* after rolling with X-Plane's bridges at the doors: the pilot looks */
            run(70.0); CHECK(!w.want[0] && !w.want[2]);
            if (w.out) efb_door_go(0, 1); else { act(0, "call"); run(1.0); act(0, "call"); run(62.0); act(0, "call"); }
        }
        run(130.0); CHECK(w.opened >= 1 && w.door[0] == 1.0 && value("way") == 2.0 && w.door[10] == 1.0);
        act(0, "send"); run(140.0); all_away();
    }
}

int main(int argc, char **argv)
{
    char path[1000];
    if (argc < 2) return 2;
    snprintf(folder, sizeof(folder), "%s", argv[1]);
    snprintf(path, sizeof(path), "%s/openSAM", folder); mkdir(path, 0755);
    w.lat0 = 10.3; w.lon0 = 20.7;
    write_airports();
    put("plane.acf", "I\n1200 Version\nP acf/_ICAO A388\nP acf/_board_2/2 53.920000000\nP acf/_cgZ 99.108001709\nP acf/_studio " OURS "\n");
    put("openSAM/planes.cfg", LIST_RIGHT);
    test_opensam(); test_xplane(); test_refusals(); test_drawer(); test_place(); test_time(); test_opensam_comes_and_goes(); test_list(); test_scenery(); test_promise(); test_vehicles(); test_cost(); test_every_moment();
    jetway_shutdown();
    CHECK(!handlers && !worker && find_pub("plan") < 0);
    if (errors) { fprintf(stderr, "%d of %d checks failed\n", errors, checks); return 1; }
    printf("%d checks passed\n", checks);
    return 0;
}
