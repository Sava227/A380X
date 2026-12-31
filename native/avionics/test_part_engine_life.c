/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_engine_life.h, a380x_engine_life.inc and a380x_thrust_shown_n1 against a mock of X-Plane that has no function to write
 * a dataref (so nothing can be written): the fan speed of the displays for every lever position, a whole engine life from the
 * cold start to the hot stop and the motoring, every weather without an amber number, a burning engine, missing datarefs,
 * pauses, a new flight, frame rates, start and end of the plugin. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#include "a380x_thrust.h"

/* ---- X-Plane ---- */
typedef struct { char name[80]; XPLMDataTypeID type; float f[4]; int i[4]; double d; XPLMGetDatavf_f vf; XPLMGetDatai_f get; void *refcon; } Ref;
static Ref refs[40];
static const char *absent;
static int ref_count, registered;
static char log_text[2000];
static Ref *ref(const char *name)
{
    int k = 0;
    while (k < ref_count && strcmp(refs[k].name, name)) ++k;
    if (k == ref_count) {
        assert(k < 40);
        snprintf(refs[ref_count++].name, sizeof refs->name, "%s", name);
        refs[k].type = strstr(name, "burning") || strstr(name, "starter") ? xplmType_IntArray : strstr(name, "pressure_altitude") ? xplmType_Double
            : strstr(name, "/engine") ? xplmType_FloatArray
            : !strcmp(name, "sim/time/paused") || strstr(name, "in_replay") || strstr(name, "/failures/rel_") ? xplmType_Int : xplmType_Float;
    }
    return &refs[k];
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
    int k;
    if (!strncmp(name, "a380x/", 6)) { for (k = 0; k < ref_count; ++k) if (!strcmp(refs[k].name, name) && refs[k].refcon) return &refs[k]; return NULL; }
    return absent && !strcmp(absent, name) ? NULL : ref(name);
}
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef r) { return ((Ref *)r)->type; }
float XPLMGetDataf(XPLMDataRef r) { assert(((Ref *)r)->type & xplmType_Float); return ((Ref *)r)->f[0]; }
double XPLMGetDatad(XPLMDataRef r) { assert(((Ref *)r)->type & xplmType_Double); return ((Ref *)r)->d; }
int XPLMGetDatai(XPLMDataRef r) { Ref *x = r; assert(x->type & xplmType_Int); return x->get ? x->get(NULL) : x->i[0]; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int at, int n)
{
    Ref *x = r;
    assert(x->type & xplmType_FloatArray);
    if (x->vf) return x->vf((void *)((intptr_t)x->refcon - 1), v, at, n);
    memcpy(v, x->f + at, sizeof(float) * (size_t)n); return n;
}
int XPLMGetDatavi(XPLMDataRef r, int *v, int at, int n) { assert(((Ref *)r)->type & xplmType_IntArray); memcpy(v, ((Ref *)r)->i + at, sizeof(int) * (size_t)n); return n; }
void XPLMDebugString(const char *s) { strncat(log_text, s, sizeof log_text - strlen(log_text) - 1); }
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf,
    XPLMGetDatad_f rd, XPLMSetDatad_f wd, XPLMGetDatavi_f rvi, XPLMSetDatavi_f wvi, XPLMGetDatavf_f rvf, XPLMSetDatavf_f wvf, XPLMGetDatab_f rb, XPLMSetDatab_f wb, void *r, void *w)
{
    Ref *x = ref(name);
    (void)rf; (void)rd; (void)rvi; (void)rb; (void)w;
    assert(!writable && !wi && !wf && !wd && !wvi && !wvf && !wb && (rvf || ri));
    x->type = type; x->vf = rvf; x->get = ri; x->refcon = (void *)((intptr_t)r + 1);
    ++registered;
    return x;
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { Ref *x = r; assert(x->refcon); x->refcon = NULL; x->vf = NULL; x->get = NULL; --registered; }

#include "a380x_engine_life.inc"

static int checks, failed;
#define CHECK(ok, ...) do { ++checks; if (!(ok)) { ++failed; printf("line %d: ", __LINE__); printf(__VA_ARGS__); putchar('\n'); } } while (0)
static A380XThrust fadec;
static A380XThrustInputs levers;
static double idle_n2 = 69.1;

static double read_out(const char *name, int engine)
{
    float v = NAN;
    XPLMDataRef r = XPLMFindDataRef(name);
    return r && XPLMGetDatavf(r, &v, engine, 1) == 1 ? v : NAN;
}
#define N1(e) read_out("a380x/xp12/engine/n1_percent", e)
#define EGT(e) read_out("a380x/xp12/engine/egt_c", e)
#define OIL(e) read_out("a380x/xp12/engine/oil_temperature_c", e)
#define PSI(e) read_out("a380x/xp12/engine/oil_pressure_psi", e)
#define NACELLE(e) read_out("a380x/xp12/engine/nacelle_temperature_c", e)
#define VIB(k, e) read_out(k == 1 ? "a380x/xp12/engine/vibration_n1" : k == 2 ? "a380x/xp12/engine/vibration_n2" : "a380x/xp12/engine/vibration_n3", e)

static void air(double sat, double mach, double altitude)
{
    ref("sim/weather/aircraft/temperature_ambient_deg_c")->f[0] = (float)sat;
    ref("sim/flightmodel/misc/machno")->f[0] = (float)mach;
    ref("sim/flightmodel2/position/pressure_altitude")->d = altitude;
}
static void engine(int e, double n2, int burning, int starter, double throttle)
{
    ref("sim/cockpit2/engine/indicators/N2_percent")->f[e] = (float)n2;
    ref("sim/cockpit2/engine/indicators/N1_percent")->f[e] = (float)(100.0 * pow(0.01 * n2, 3.6));
    ref("sim/flightmodel2/engines/engine_is_burning_fuel")->i[e] = burning;
    ref("sim/flightmodel2/engines/starter_is_running")->i[e] = starter;
    ref("sim/flightmodel/engine/ENGN_thro_use")->f[e] = (float)throttle;
    levers.engine_running[e] = burning;
}
static void all(double n2, int burning, int starter, double throttle) { int e; for (e = 0; e < 4; ++e) engine(e, n2, burning, starter, throttle); }
static void frame(double dt) { life_update((float)dt, &fadec, &levers, 0); }
static void pass(double seconds, double dt) { double t; for (t = 0.0; t < seconds - 1e-9; t += dt) frame(dt); }
static double n2_for(double ratio) { return idle_n2 + (100.0 - idle_n2) * ratio; }
static void start_plugin(void)
{
    life_shutdown();
    log_text[0] = 0;
    a380x_thrust_init(&fadec, NULL);
    memset(&levers, 0, sizeof levers);
    levers.limits = (A380XThrustLimits){1, 18.60, 82.58, 83.83, 83.83, 68.16, 0, 0};
    levers.on_ground = 1;
    ref("sim/time/sim_speed_actual")->f[0] = 1.0f;
    ref("sim/flightmodel/forces/g_nrml")->f[0] = 1.0f;
    air(15.0, 0.0, 0.0);
    life_init();
}

/* What a settled engine reads is what was ordered. */
static void test_fan_speed(void)
{
    static const A380XThrustLimits at[] = {{1, 18.60, 82.58, 83.83, 83.83, 68.16, 0, 0}, {1, 16.8, 74.8, 75.4, 75.4, 61.3, 0, 0}, {1, 33.7, 94.6, 95.2, 95.2, 77.4, 0, 0}};
    A380XThrustInputs in;
    A380XThrust t;
    double worst = 0.0, last;
    int k, where, n;
    a380x_thrust_init(&t, NULL);
    memset(&in, 0, sizeof in);
    in.engine_running[0] = in.engine_running[1] = 1;
    for (k = 0; k < 3; ++k) for (where = 0; where < 3; ++where) for (n = 0; n <= 90; ++n) {
        double ratio, shown;
        in.limits = at[k]; in.on_ground = where < 2; in.ias_knots = where == 1 ? 20.0 : 0.0; in.ground_plant_weight = where == 1;
        idle_n2 = 68.4 + 0.3 * k + 0.9 * where;
        a380x_detent_lever_set(&t.lever[0], 0.5 * n);
        a380x_thrust_update(&t, &in, 0.02);
        ratio = a380x_thrust_engine_command(&t, 0, &in, 0.02);
        shown = a380x_thrust_shown_n1(&t, 0, &in, 100.0 * pow(0.01 * n2_for(ratio), 3.6), 0.0, idle_n2);
        worst = fmax(worst, fabs(shown - t.n1_command[0]));
        CHECK(fabs(shown - t.n1_command[0]) < 0.05, "limits %d, case %d, lever %.1f: %.2f shown, %.2f ordered", k, where, 0.5 * n, shown, t.n1_command[0]);
    }
    in.limits = at[0]; in.on_ground = 1; idle_n2 = 69.1;
    for (k = 0; k < 4; ++k) {                                       /* never backwards, no jump: speed, weather, reversers */
        in.ground_plant_weight = k & 1; in.ias_knots = k & 2 ? 59.9 : 10.0; last = -1.0;
        for (n = 0; n <= 1100; ++n) {
            const double v = a380x_thrust_shown_n1(&t, 1, &in, 0.1 * n, 0.0, idle_n2);
            CHECK(v >= last - 1e-3 && v < last + 1.5, "case %d at %.1f: %.3f after %.3f", k, 0.1 * n, v, last);
            last = v;
        }
    }
    in.ground_plant_weight = 1.0; last = NAN;
    for (n = 0; n <= 200; ++n) {
        double v;
        in.ias_knots = 50.0 + 0.1 * n;
        v = a380x_thrust_shown_n1(&t, 1, &in, 80.0, 0.0, idle_n2);
        CHECK(!(fabs(v - last) > 0.15), "at %.1f kt: %.3f after %.3f", in.ias_knots, v, last);
        last = v;
    }
    in.ground_plant_weight = 0.0; last = NAN;
    for (n = 0; n <= 100; ++n) {
        const double v = a380x_thrust_shown_n1(&t, 1, &in, 100.0, 0.01 * n, idle_n2);
        CHECK(!(fabs(v - last) > 0.2), "reverser %.2f: %.3f after %.3f", 0.01 * n, v, last);
        last = v;
    }
    CHECK(fabs(last - 68.16) < 0.05 && fabs(a380x_thrust_shown_n1(&t, 1, &in, 0.0, 0.0, idle_n2)) < 1e-9, "full reverse %.2f", last);
    in.limits.valid = 0;
    CHECK(isnan(a380x_thrust_shown_n1(&t, 1, &in, 50.0, 0.0, idle_n2)), "no limits, no value");
    in.limits.valid = 1; t.fadec_mode = A380X_FADEC_N1_LOOP;
    CHECK(a380x_thrust_shown_n1(&t, 1, &in, 50.0, 0.0, idle_n2) == 50.0, "the N1 loop has X-Plane's scale");
}

/* No healthy engine reaches the amber 850 C or a strange number anywhere. */
static void test_every_weather(double *hottest)
{
    int day, a, p, cold;
    *hottest = 0.0;
    for (day = -40; day <= 35; day += 25) for (a = 0; a <= 43; a += 1) for (cold = 0; cold < 2; ++cold) {
        const double isa = fmax(15.0 - 1.98 * a, -56.5), mach = fmin(0.2 + 0.02 * a, 0.87);
        A380XEngineLife s;
        A380XEngineLifeInputs in;
        A380XEngineLifeValues v;
        memset(&s, 0, sizeof s); memset(&in, 0, sizeof in);
        in.sat_c = isa + day; in.mach = mach; in.altitude_ft = 1000.0 * a; in.nz = 1.0;
        in.idle_n1 = 18.6 + 0.35 * a; in.toga_n1 = 83.8 + 0.12 * day + 0.25 * a;
        for (p = 0; p < 4; ++p) { in.burning[p] = 1; in.n1[p] = in.idle_n1; in.n2[p] = 69.5; in.xp_egt_c[p] = 460.0; }
        a380x_life_step(&s, &in, 0.05, &v);
        if (cold) for (p = 0; p < 4; ++p) s.oil_c[p] = 40.0;
        for (p = 0; p < 400; ++p) {
            int e;
            const double up = fmin(p / 160.0, 1.0);
            for (e = 0; e < 4; ++e) { in.n1[e] = in.idle_n1 + up * (in.toga_n1 - in.idle_n1); in.n2[e] = 69.5 + 30.5 * up; }
            a380x_life_step(&s, &in, 0.05, &v);
            for (e = 0; e < 4; ++e) {
                *hottest = fmax(*hottest, v.egt_c[e]);
                CHECK(v.egt_c[e] > 200.0 && v.egt_c[e] < 850.0 && v.oil_c[e] > -80.0 && v.oil_c[e] < 170.0 && v.oil_psi[e] > 25.0 && v.oil_psi[e] < 140.0
                      && v.nacelle_c[e] > 40.0 && v.nacelle_c[e] < 300.0 && v.vibration[0][e] < 2.0 && v.vibration[1][e] < 2.0 && v.vibration[2][e] < 2.0,
                      "ISA%+d, FL%d0: EGT %.0f, oil %.0f C %.0f psi, nacelle %.0f, vibration %.1f", day, a, v.egt_c[e], v.oil_c[e], v.oil_psi[e], v.nacelle_c[e], v.vibration[0][e]);
            }
        }
    }
}

int main(void)
{
    static const char *const needed[] = {"sim/cockpit2/engine/indicators/N1_percent", "sim/cockpit2/engine/indicators/N2_percent",
        "sim/flightmodel2/engines/engine_is_burning_fuel", "sim/flightmodel/engine/ENGN_thro_use", "sim/weather/aircraft/temperature_ambient_deg_c",
        "sim/flightmodel/misc/machno", "sim/flightmodel2/position/pressure_altitude"};
    double t, peak = 0.0, peak_at = 0.0, cold_peak, warm = 0.0, hottest, first, idle_egt, toga_egt;
    int e, k, differs;
    test_fan_speed();
    test_every_weather(&hottest);
    idle_n2 = 69.1;

    /* ---- a cold engine is started, warms up at idle ---- */
    start_plugin();
    CHECK(registered == 10 && !log_text[0], "%d datarefs, %s", registered, log_text);
    { float fans[4] = {7.f, 7.f, 7.f, 7.f}; CHECK(!life_n1(fans) && fans[0] == 7.f, "the fans before the first frame"); }
    all(0, 0, 0, 0); pass(1, 0.05);
    { float fans[4] = {7.f, 7.f, 7.f, 7.f}; CHECK(life_n1(fans) && fans[0] == 0.f && fans[3] == 0.f, "the fans of a standing aircraft"); }
    CHECK(EGT(0) == 15.0 && N1(0) == 0.0 && OIL(0) == 15.0 && PSI(0) == 0.0 && VIB(1, 0) < 1e-6 && VIB(3, 2) < 1e-6, "standing: %.1f C, %.1f %%", EGT(0), N1(0));
    for (t = 0.0; t < 65.0; t += 0.05) {                                        /* 2 % N2 per second to 50 %, then 0.7 */
        const double n2 = fmin(t < 25.0 ? 2.0 * t : 50.0 + 0.7 * (t - 25.0), idle_n2);
        all(n2, n2 > 20.0, t < 25.0, 0.0); frame(0.05);
        if (n2 < 19.9) CHECK(EGT(0) < 16.0, "no light-up before the fuel: %.0f C at %.0f %%", EGT(0), n2);
        if (EGT(0) > peak) { peak = EGT(0); peak_at = n2; }
    }
    CHECK(peak > 430.0 && peak < 500.0 && peak_at > 58.0 && peak_at < 68.0, "start peak %.0f C at %.0f %% N2", peak, peak_at);
    pass(20, 0.05);
    cold_peak = peak;
    idle_egt = EGT(0);
    { float fans[4]; CHECK(life_n1(fans) && fabs(fans[0] - N1(0)) < 1e-4 && fabs(fans[2] - N1(2)) < 1e-4, "the fans at idle: %.2f", fans[0]); }
    CHECK(fabs(N1(0) - 18.6) < 0.1 && idle_egt > 360.0 && idle_egt < 385.0 && peak - idle_egt > 60.0, "idle: N1 %.2f, %.0f C", N1(0), idle_egt);
    for (warm = 85.0; OIL(0) < 40.0 && warm < 600.0; warm += 1.0) pass(1, 0.05);
    CHECK(warm > 100.0 && warm < 240.0 && PSI(0) > 45.0 && PSI(0) < 70.0, "oil at 40 C after %.0f s, %.0f psi", warm, PSI(0));
    differs = (int)lround(EGT(0)) != (int)lround(EGT(1)) && (int)lround(EGT(1)) != (int)lround(EGT(2)) && (int)lround(EGT(2)) != (int)lround(EGT(3));
    CHECK(differs, "four engines: %.1f %.1f %.1f %.1f", EGT(0), EGT(1), EGT(2), EGT(3));

    /* ---- take-off, climb out, back to idle ---- */
    for (t = 0.0; t < 20.0; t += 0.05) { all(n2_for(fmin(t / 7.5, 1.0)), 1, 0, fmin(t / 7.0, 1.0)); frame(0.05); }
    first = EGT(0);
    CHECK(fabs(N1(0) - 83.83) < 0.1 && first > 750.0 && first < 800.0, "TOGA: N1 %.2f, %.0f C", N1(0), first);
    CHECK(VIB(1, 0) > 0.2 && VIB(1, 0) < 1.0 && fabs(VIB(1, 0) - VIB(1, 1)) > 0.05, "vibration %.2f %.2f", VIB(1, 0), VIB(1, 1));
    pass(240, 0.05);
    toga_egt = EGT(0);
    CHECK(first - toga_egt > 8.0 && first - toga_egt < 35.0, "the turbine soaks: %.0f C, then %.0f", first, toga_egt);
    CHECK(OIL(0) > 90.0 && OIL(0) < 125.0 && NACELLE(0) > 180.0, "oil %.0f C, nacelle %.0f C", OIL(0), NACELLE(0));
    all(n2_for(0.76), 1, 0, 0.76); pass(1, 0.05);                              /* the band the FADEC keeps out of on the ground */
    first = VIB(1, 0);
    all(n2_for(0.60), 1, 0, 0.60); pass(1, 0.05);
    CHECK(first > 1.15 * VIB(1, 0), "the fan's own speed: %.2f at 68 %%, %.2f at 58 %%", first, VIB(1, 0));
    all(idle_n2, 1, 0, 0.0); pass(60, 0.05);
    CHECK(fabs(EGT(0) - idle_egt) < 25.0 && fabs(N1(0) - 18.6) < 0.1, "idle again: %.0f C", EGT(0));

    /* ---- the throttles stand a little open at idle, each its own (a380x_spool.h): that is to be seen ---- */
    for (e = 0; e < 4; ++e) engine(e, n2_for(0.0015 * e), 1, 0, 0.0015 * e);
    pass(20, 0.05);
    CHECK(fabs(N1(0) - 18.60) < 0.02 && fabs(N1(1) - 18.70) < 0.02 && fabs(N1(3) - 18.89) < 0.02, "four engines at idle: %.2f %.2f %.2f %.2f", N1(0), N1(1), N1(2), N1(3));

    /* ---- the idle moves with speed and height: what is shown stays the FADEC's idle ---- */
    all(70.96, 1, 0, 0.0); pass(20, 0.05);
    CHECK(fabs(N1(0) - 18.6) < 0.1, "another idle: N1 %.2f", N1(0));

    for (t = 0.0; t < 30.0; t += 0.05) { all(70.96 - 1.86 * t / 30.0, 1, 0, 0.0); frame(0.05); CHECK(fabs(EGT(0) - idle_egt) < 15.0 && fabs(N1(0) - 18.6) < 0.6, "the roll-out: %.0f C, N1 %.2f", EGT(0), N1(0)); }

    /* ---- thrust by hand in the air before the engines were once at idle there: the gauge stands on the ring of the lever ---- */
    start_plugin();
    all(idle_n2, 1, 0, 0.0); pass(20, 0.05);
    for (k = 0; k < 4; ++k) {
        static const double hand[4] = {0.20, 0.45, 0.70, 0.45};
        const double air_idle = k < 3 ? 71.0 : 71.6, goal = air_idle + (100.0 - air_idle) * hand[k], from = k ? 71.0 + 29.0 * hand[k - 1] : 69.1;
        for (t = 0.0; t < 20.0; t += 0.05) { all(goal + (from - goal) * exp(-t / 1.2), 1, 0, hand[k]); frame(0.05); }
        CHECK(fabs(N1(0) - (18.6 + 65.23 * hand[k])) < 0.4, "throttle %.2f in the air: N1 %.1f, ordered %.1f", hand[k], N1(0), 18.6 + 65.23 * hand[k]);
    }
    all(NAN, 1, 0, 0.45); pass(0.1, 0.05); all(71.6 + 28.4 * 0.45, 1, 0, 0.45); pass(5, 0.05);
    CHECK(fabs(N1(0) - 47.95) < 0.4, "after a bad number: N1 %.1f", N1(0));
    /* A core that is still on its way must not teach a wrong idle: what is shown while it comes up belongs to its speed. */
    start_plugin();
    all(idle_n2, 1, 0, 0.0); pass(20, 0.05);
    for (t = 0.0, first = idle_n2; t < 30.0; t += 0.05) {
        const double order = fmin(0.6, 0.02 * t);
        first += (n2_for(order) - first) * 0.05 / 1.2;
        all(first, 1, 0, order); frame(0.05);
        CHECK(fabs(N1(0) - (18.6 + 65.23 * (first - idle_n2) / (100.0 - idle_n2))) < 0.5, "on the way at %.1f %% N2: N1 %.1f", first, N1(0));
    }
    all(idle_n2, 1, 0, 0.0); pass(1, 0.05);
    CHECK(fabs(N1(0) - 18.6) < 0.4, "and at idle: N1 %.2f", N1(0));
    ref("sim/flightmodel2/engines/thrust_reverser_deploy_ratio")->f[1] = 1.0f; all(80.0, 1, 0, 0.3); pass(10, 0.05);
    ref("sim/flightmodel2/engines/thrust_reverser_deploy_ratio")->f[1] = 0.0f; all(idle_n2, 1, 0, 0.0); pass(0.1, 0.05);
    CHECK(fabs(N1(1) - 18.6) < 0.4, "reverse thrust teaches nothing: N1 %.2f", N1(1));

    /* ---- the stop, the slow cooling, the motoring ---- */
    start_plugin(); all(idle_n2, 1, 0, 0.0); pass(20, 0.05);
    for (t = 0.0; t < 100.0; t += 0.05) { all(69.1 * exp(-t / 35.0), 0, 0, 0.0); frame(0.05); }
    CHECK(EGT(0) > 140.0 && EGT(0) < 200.0 && N1(0) < 1.0, "100 s after the stop: %.0f C, N1 %.2f", EGT(0), N1(0));
    pass(900, 0.05);
    CHECK(EGT(0) > 60.0 && EGT(0) < 130.0 && OIL(0) > 60.0, "a quarter of an hour later: %.0f C, oil %.0f C", EGT(0), OIL(0));
    all(26.0, 0, 1, 0.0); pass(60, 0.05);
    CHECK(EGT(0) < 45.0, "blown out by the starter: %.0f C", EGT(0));
    all(idle_n2, 1, 0, 0.0); pass(60, 0.05); all(0, 0, 0, 0.0); pass(400, 0.05);                /* started again while it is warm */
    first = EGT(0); peak = 0.0;
    for (t = 0.0; t < 40.0; t += 0.05) {
        const double was = EGT(0), n2 = fmin(2.0 * t, idle_n2);
        all(n2, n2 > 20.0, n2 < 50.0, 0.0); frame(0.05);
        CHECK(n2 > 60.0 || EGT(0) > was - 1.0, "no fall at %.0f %%: %.1f after %.1f C", n2, EGT(0), was);
        if (n2 < 27.0) CHECK(EGT(0) > 60.0, "still warm at %.0f %%: %.0f C", n2, EGT(0));
        peak = fmax(peak, EGT(0));
    }
    CHECK(first > 120.0 && peak > 430.0 && peak < 500.0, "a warm start: from %.0f to %.0f C", first, peak);

    /* ---- X-Plane's failures show ---- */
    all(n2_for(0.8), 1, 0, 0.8); pass(10, 0.05);
    ref("sim/flightmodel2/engines/EGT_deg_cel")->f[2] = 960.0f; pass(10, 0.05);
    CHECK(EGT(2) > 930.0 && EGT(1) < 800.0, "engine 3 burns: %.0f C, engine 2 %.0f", EGT(2), EGT(1));
    ref("sim/flightmodel2/engines/EGT_deg_cel")->f[2] = 0.0f;
    first = PSI(1);
    ref("sim/operation/failures/rel_oilpmp1")->i[0] = 6; pass(10, 0.05);
    CHECK(first > 60.0 && PSI(1) < 2.0 && PSI(0) > 60.0, "the oil pump of engine 2: %.0f psi, then %.0f, engine 1 %.0f", first, PSI(1), PSI(0));
    ref("sim/operation/failures/rel_oilpmp1")->i[0] = 0; pass(10, 0.05);
    CHECK(fabs(PSI(1) - first) < 2.0, "the pump again: %.0f psi", PSI(1));

    /* ---- pause, another flight, five frames per second ---- */
    ref("sim/time/paused")->i[0] = 1; first = EGT(0); all(idle_n2, 1, 0, 0.0); pass(5, 0.05);
    CHECK(EGT(0) == first, "a pause: %.2f, %.2f", first, EGT(0));
    ref("sim/time/paused")->i[0] = 0;
    life_new_flight();
    CHECK(isnan(EGT(0)) && isnan(N1(0)), "nothing between two flights");
    all(idle_n2, 1, 0, 0.0); frame(0.02);
    CHECK(fabs(EGT(0) - idle_egt) < 15.0 && OIL(0) > 70.0 && OIL(0) < 90.0, "a flight that starts with running engines: %.0f C, oil %.0f C", EGT(0), OIL(0));
    for (k = 0; k < 2; ++k) {
        const double dt = k ? 0.2 : 1.0 / 60.0;
        double seen;
        life_new_flight(); all(idle_n2, 1, 0, 0.0); pass(5, dt);
        for (t = 0.0; t < 8.0; t += dt) { all(n2_for(fmin(t / 7.5, 1.0)), 1, 0, 1.0); frame(dt); }
        seen = EGT(3);
        if (!k) first = seen; else CHECK(fabs(first - seen) < 8.0, "60 and 5 frames per second: %.0f and %.0f C", first, seen);
    }

    /* ---- a replay: recorded speeds above the levers of now; whether X-Plane calls it paused is not known ---- */
    for (k = 0; k < 2; ++k) {
        double egt, oil;
        start_plugin();
        all(0, 0, 0, 0.0); pass(1, 0.05); all(idle_n2, 1, 0, 0.0); pass(60, 0.05);              /* the oil is still cold */
        egt = EGT(1); oil = OIL(1);
        CHECK(oil > 20.0 && oil < 40.0, "a minute after the start: oil %.0f C", oil);
        ref("sim/time/is_in_replay")->i[0] = 1; ref("sim/time/paused")->i[0] = k;
        all(n2_for(0.9), 1, 0, 0.0); pass(20, 0.05);
        CHECK(fabs(N1(1) - (18.6 + 0.9 * 65.23)) < 0.3 && EGT(1) > 660.0 && OIL(1) > 60.0, "replay %d, the take-off: N1 %.1f, %.0f C, oil %.0f C", k, N1(1), EGT(1), OIL(1));
        all(75.0, 1, 0, 0.0); pass(20, 0.05);                                                   /* an approach, not the idle */
        CHECK(fabs(N1(1) - (18.6 + 65.23 * (75.0 - 69.1) / 30.9)) < 0.3, "replay %d, the approach: N1 %.1f", k, N1(1));
        all(0, 0, 0, 0.0); pass(20, 0.05);
        CHECK(N1(1) == 0.0, "replay %d, before the start: N1 %.1f", k, N1(1));
        ref("sim/time/is_in_replay")->i[0] = 0; ref("sim/time/paused")->i[0] = 0;
        all(idle_n2, 1, 0, 0.0); pass(0.1, 0.05);
        CHECK(fabs(EGT(1) - egt) < 3.0 && fabs(OIL(1) - oil) < 0.2 && fabs(N1(1) - 18.6) < 0.1, "back from replay %d: %.0f C (%.0f), oil %.1f C (%.1f), N1 %.2f", k, EGT(1), egt, OIL(1), oil, N1(1));
    }

    /* ---- what is missing ---- */
    for (k = 0; k < (int)(sizeof needed / sizeof needed[0]); ++k) {
        absent = needed[k];
        start_plugin(); all(idle_n2, 1, 0, 0.0); pass(1, 0.05);
        CHECK(isnan(N1(0)) && isnan(EGT(3)) && isnan(VIB(2, 1)) && strstr(log_text, needed[k]), "without %s: %s", needed[k], log_text);
    }
    absent = "sim/flightmodel/forces/g_nrml";
    start_plugin(); all(idle_n2, 1, 0, 0.0); pass(1, 0.05);
    CHECK(EGT(0) > 300.0 && !log_text[0], "the load factor is not needed");
    absent = NULL;
    start_plugin(); all(idle_n2, 1, 0, 0.0); pass(1, 0.05);
    levers.limits.valid = 0; pass(1, 0.05);
    CHECK(isnan(N1(0)), "no limits: X-Plane's values again");
    levers.limits.valid = 1; pass(1, 0.05);
    CHECK(N1(0) > 17.0, "and back");
    life_update(0.05f, NULL, &levers, 2);
    CHECK(isnan(N1(0)) && XPLMGetDatai(XPLMFindDataRef("a380x/xp12/engine/autothrust_status")) == 2, "levers not ready; the A/THR status is there");
    ref("sim/cockpit2/engine/indicators/N1_percent")->f[1] = NAN; pass(1, 0.05);
    CHECK(isnan(N1(0)), "a broken number: X-Plane's values");
    start_plugin(); all(0, 0, 0, 0.0); pass(1, 0.05); all(idle_n2, 1, 0, 0.0); pass(30, 0.05);
    first = OIL(2);
    levers.limits.valid = 0; pass(1, 0.05); levers.limits.valid = 1; pass(0.1, 0.05);
    CHECK(first < 30.0 && fabs(OIL(2) - first) < 0.5, "a gap does not warm the oil: %.1f C, then %.1f", first, OIL(2));
    ref("sim/time/is_in_replay")->i[0] = 1; pass(1, 0.05); life_new_flight(); ref("sim/time/is_in_replay")->i[0] = 0; pass(0.1, 0.05);
    CHECK(OIL(2) > 70.0, "a new flight out of a replay: oil %.1f C", OIL(2));
    for (e = 0; e < 4; ++e) { float v[6] = {0}; CHECK(life_get((void *)0, v, 4 + e, 2) == 0, "beyond the fourth engine"); }
    life_shutdown();
    CHECK(registered == 0, "%d left behind", registered);
    life_init(); pass(1, 0.05);
    CHECK(registered == 10 && N1(0) > 17.0, "started again: %d datarefs, N1 %.1f", registered, N1(0));
    life_shutdown();
    ref("a380x/xp12/engine/egt_c")->refcon = &checks; life_init();
    CHECK(registered == 9 && !life.out[LIFE_OUT_EGT], "one that another plugin gives is left to it: %d", registered);
    life_shutdown();
    CHECK(registered == 0 && ref("a380x/xp12/engine/egt_c")->refcon == &checks, "and not taken from it: %d", registered);
    printf("engine readings: %d checks, %d failed (start peak %.0f C at %.0f %% N2, idle %.0f, take-off %.0f falling to %.0f, never above %.0f; oil at 40 C after %.0f s)\n",
           checks, failed, cold_peak, peak_at, idle_egt, toga_egt + 15, toga_egt, hottest, warm);
    return failed != 0;
}
