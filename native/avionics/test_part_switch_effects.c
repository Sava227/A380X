/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_switch_effects.inc against a mock of X-Plane that counts every write: what the AIR, CABIN PRESS, CARGO, FUEL and FIRE
 * panels publish, that nothing of X-Plane's is touched before the pilot asks for it and everything is given back, FlyByWire's
 * ownership of the fuel, pause and time acceleration, missing datarefs, a new flight, "Repair all" and the plugin's end.
 * The models themselves: test_part_air.c, test_part_fuel_panel.c, test_part_fire_panel.c. */
/* with: a380x_failures.c */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#include "a380x_elec_power.h"
#include "a380x_failures.h"
#include "a380x_ovhd_lamps.h"

static int checks, failures;
#define CHECK(ok) do { ++checks; if (!(ok)) { ++failures; printf("FAILED line %d: %s\n", __LINE__, #ok); } } while (0)
#define NEAR(a, b, by) CHECK(fabs((double)(a) - (double)(b)) <= (by))

/* ---- X-Plane: typed datarefs, as its DataRefs.txt has them; a wrong access is a failed check */
enum { I = xplmType_Int, F = xplmType_Float, VI = xplmType_IntArray, VF = xplmType_FloatArray };
typedef struct {
    const char *name;
    int type, n, writes;
    int i[16];
    float f[16];
    XPLMGetDatai_f gi; XPLMGetDataf_f gf; XPLMGetDatavi_f gvi; XPLMGetDatavf_f gvf; XPLMSetDatavf_f svf;
    void *context;
} Ref;
static Ref refs[512];
static int ref_count, accessors, refuse_after = -1, all_absent, reads, sim_writes;
static char said[4000];

static Ref *find(const char *name)
{
    int k;
    for (k = 0; k < ref_count; ++k) if (refs[k].name && !strcmp(refs[k].name, name)) return &refs[k];
    return NULL;
}
static Ref *add(const char *name, int type, int n)
{
    Ref *r = find(name);
    int k = 0;
    if (r) return r;
    while (k < ref_count && refs[k].name) ++k;               /* the place of one that was taken back */
    if (k == ref_count) ++ref_count;
    if (k >= (int)(sizeof(refs) / sizeof(refs[0]))) { puts("too many datarefs"); exit(2); }
    r = &refs[k];
    memset(r, 0, sizeof(*r));
    r->name = name; r->type = type; r->n = n;
    return r;
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
    Ref *r = find(name);
    if (all_absent && !strncmp(name, "sim/", 4)) return NULL;
    if (r) return r;
    return strncmp(name, "sim/operation/failures/", 23) && strncmp(name, "a380x/xp12/ovhd/fail/", 21) ? NULL : add(strdup(name), I, 1);     /* a380x_failures.c */
}
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef r) { return ((Ref *)r)->type; }
int XPLMCanWriteDataRef(XPLMDataRef r) { return !((Ref *)r)->context; }
int XPLMGetDatai(XPLMDataRef h) { Ref *r = h; ++reads; CHECK(r->type == I); return r->gi ? r->gi(r->context) : r->i[0]; }
float XPLMGetDataf(XPLMDataRef h) { Ref *r = h; ++reads; CHECK(r->type == F); return r->gf ? r->gf(r->context) : r->f[0]; }
int XPLMGetDatavi(XPLMDataRef h, int *v, int at, int n)
{
    Ref *r = h;
    int k;
    ++reads; CHECK(r->type == VI);
    if (r->gvi) return r->gvi(r->context, v, at, n);
    for (k = 0; k < n && at + k < r->n; ++k) v[k] = r->i[at + k];
    return k;
}
int XPLMGetDatavf(XPLMDataRef h, float *v, int at, int n)
{
    Ref *r = h;
    int k;
    ++reads; CHECK(r->type == VF);
    if (r->gvf) return r->gvf(r->context, v, at, n);
    for (k = 0; k < n && at + k < r->n; ++k) v[k] = r->f[at + k];
    return k;
}
static void wrote(Ref *r) { ++r->writes; if (!strncmp(r->name, "sim/", 4) && strncmp(r->name, "sim/operation/failures/", 23)) ++sim_writes; }
void XPLMSetDatai(XPLMDataRef h, int v) { Ref *r = h; CHECK(r->type == I); wrote(r); r->i[0] = v; }
void XPLMSetDataf(XPLMDataRef h, float v) { Ref *r = h; CHECK(r->type == F); wrote(r); r->f[0] = v; }
void XPLMSetDatavi(XPLMDataRef h, int *v, int at, int n) { Ref *r = h; int k; CHECK(r->type == VI); wrote(r); for (k = 0; k < n; ++k) r->i[at + k] = v[k]; }
void XPLMSetDatavf(XPLMDataRef h, float *v, int at, int n)
{
    Ref *r = h;
    int k;
    CHECK(r->type == VF); wrote(r);
    if (r->svf) { r->svf(r->context, v, at, n); return; }
    for (k = 0; k < n; ++k) r->f[at + k] = v[k];
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f gi, XPLMSetDatai_f si, XPLMGetDataf_f gf, XPLMSetDataf_f sf,
    XPLMGetDatad_f gd, XPLMSetDatad_f sd, XPLMGetDatavi_f gvi, XPLMSetDatavi_f svi, XPLMGetDatavf_f gvf, XPLMSetDatavf_f svf, XPLMGetDatab_f gb, XPLMSetDatab_f sb, void *rc, void *wc)
{
    Ref *r;
    (void)wc;
    CHECK(!si && !sf && !gd && !sd && !svi && !gb && !sb && !strncmp(name, "a380x/xp12/", 11) && !find(name));
    CHECK((type == I && gi) || (type == F && gf) || (type == VI && gvi) || (type == VF && gvf));
    CHECK(writable == (svf != NULL) && writable == !strcmp(name, "a380x/xp12/fuel/fbw_tank_kg"));
    if (refuse_after == 0) return NULL;
    if (refuse_after > 0) --refuse_after;
    r = add(strdup(name), type, 0);
    r->gi = gi; r->gf = gf; r->gvi = gvi; r->gvf = gvf; r->svf = svf; r->context = rc;
    ++accessors;
    return r;
}
void XPLMUnregisterDataAccessor(XPLMDataRef h) { Ref *r = h; r->name = NULL; --accessors; }
XPLMCommandRef XPLMFindCommand(const char *name) { (void)name; return NULL; }                  /* X-Plane's own "fix all systems" */
void XPLMCommandOnce(XPLMCommandRef c) { (void)c; }
void XPLMDebugString(const char *text) { strncat(said, text, sizeof(said) - strlen(said) - 1); }

/* ---- what the unity build has around the file: the overhead, the hydraulics' repair hook, FlyByWire's plugin */
static A380XOvhdInputs ovhd_in;
static struct { int ready; } ovhd;
static int hyd_repairs;
static void hyda_repaired(int id) { (void)id; ++hyd_repairs; }
#define A380X_WASM_OWNS_INC 1
#define A380X_WASM_OWNS_FUEL 1u
static uint32_t owns;
static const char *shown_name;                          /* one L:var that FlyByWire shows */
static double shown_value;
static int wasm_owned(uint32_t bit) { return (owns & bit) != 0; }
static int wasm_display_value(const char *name, double *out) { if (!shown_name || strcmp(name, shown_name)) return 0; *out = shown_value; return 1; }
static void wasm_display_word(double raw, double *value, int *valid) { *value = raw; *valid = 1; }
#include "a380x_switch_effects.inc"

/* ---- the aircraft: airborne at 10,000 ft, four engines, everything as in a normal flight */
static float frame_s = 0.05f;
static float *vf(const char *name) { return find(name)->f; }
static int *vi(const char *name) { return find(name)->i; }
static void fill_i(const char *name, int v) { int k; for (k = 0; k < 16; ++k) vi(name)[k] = v; }
static void fill_f(const char *name, float v) { int k; for (k = 0; k < 16; ++k) vf(name)[k] = v; }
static double own(const char *name, int k)
{
    char full[96];
    Ref *r;
    int i = 0;
    float f = 0.0f;
    snprintf(full, sizeof(full), "a380x/xp12/%s", name);
    r = find(full);
    if (!r) { CHECK(r != NULL); return -1e9; }
    if (r->type == I || r->type == VI) { if (r->type == I) i = r->gi(r->context); else r->gvi(r->context, &i, k, 1); return i; }
    if (r->type == F) f = r->gf(r->context); else r->gvf(r->context, &f, k, 1);
    return f;
}
static void world(void)
{
    static const struct { const char *name; int type; } own_names[] = {
        {"a380x/xp12/apu/master_on", I}, {"a380x/xp12/apu/avail", I}, {"a380x/xp12/engine/fire_pushbutton", VI}, {"a380x/xp12/fire/apu_pb", F},
        {"a380x/xp12/fire/apu_guard", F}, {"a380x/xp12/fire/eng1_pb", F}, {"a380x/xp12/fire/eng1_guard", F}, {"a380x/xp12/fire/eng4_pb", F}, {"a380x/xp12/fire/eng4_guard", F},
        {"a380x/xp12/fire/test_pressed", F}, {"a380x/xp12/cockpit/cargo_smoke_test_pressed", F}, {"a380x/xp12/cockpit/cockpit_temp", F},
        {"a380x/xp12/cockpit/fwd_cabin_temp", F}, {"a380x/xp12/cockpit/fwd_cargo_temp", F}, {"a380x/xp12/cockpit/bulk_temp", F},
        {"a380x/xp12/cockpit/pack_flow", F}, {"a380x/xp12/cockpit/xbleed", F}, {"a380x/xp12/cockpit/ldg_elev", F}, {"a380x/xp12/cockpit/man_vs_ctl", F}};
    static const float load[8] = {30000, 20000, 60000, 60000, 20000, 6000, 6000, 9000};
    int k;
    for (k = 0; k < SW_REFS; ++k) {
        static const int ints[] = {SW_PAUSED, SW_REPLAY, SW_ONGROUND, SW_APU_BLEED, SW_GPU_BLEED, SW_PACK_L, SW_PACK_R, SW_MIX_OVERRIDE, SW_APU_FIRE};
        static const int int_arrays[] = {SW_RUNNING, SW_STARTER, SW_BLEED, SW_TANK_PUMP, SW_FEED_PUMP, SW_FIRES};
        static const int float_arrays[] = {SW_N2, SW_FF, SW_MIXTURE, SW_FUEL, SW_ENGN_MIXT};
        int type = F, j;
        for (j = 0; j < (int)(sizeof(ints) / sizeof(ints[0])); ++j) if (ints[j] == k) type = I;
        for (j = 0; j < (int)(sizeof(int_arrays) / sizeof(int_arrays[0])); ++j) if (int_arrays[j] == k) type = VI;
        for (j = 0; j < (int)(sizeof(float_arrays) / sizeof(float_arrays[0])); ++j) if (float_arrays[j] == k) type = VF;
        if (!strncmp(swfx_names[k], "sim/", 4)) add(swfx_names[k], type, type == I || type == F ? 1 : 16);
    }
    for (k = 0; k < (int)(sizeof(own_names) / sizeof(own_names[0])); ++k) add(own_names[k].name, own_names[k].type, own_names[k].type == VI ? 4 : 1);
    for (k = 0; k < ref_count; ++k) if (refs[k].name && !refs[k].context) { memset(refs[k].i, 0, sizeof(refs[k].i)); memset(refs[k].f, 0, sizeof(refs[k].f)); refs[k].writes = 0; }
    vf("sim/time/sim_speed_actual")[0] = 1.0f;
    vf("sim/weather/aircraft/temperature_ambient_deg_c")[0] = -4.8f; vf("sim/weather/aircraft/temperature_leadingedge_deg_c")[0] = 8.0f;
    vf("sim/weather/aircraft/barometer_current_pas")[0] = 69682.0f;
    fill_f("sim/cockpit2/engine/indicators/N2_percent", 85.0f); fill_i("sim/flightmodel/engine/ENGN_running", 1);
    fill_f("sim/cockpit2/engine/indicators/fuel_flow_kg_sec", 1.0f); fill_f("sim/cockpit2/engine/actuators/mixture_ratio", 1.0f);
    fill_i("sim/cockpit2/bleedair/actuators/engine_bleed_sov", 1);
    vi("sim/cockpit2/bleedair/actuators/pack_left")[0] = vi("sim/cockpit2/bleedair/actuators/pack_right")[0] = 1;
    vf("sim/cockpit2/pressurization/indicators/cabin_altitude_ft")[0] = 2000.0f; vf("sim/cockpit2/pressurization/indicators/cabin_vvi_fpm")[0] = 300.0f;
    vf("sim/cockpit2/pressurization/indicators/pressure_diffential_psi")[0] = 3.6f; vf("sim/cockpit2/pressurization/indicators/outflow_valve")[0] = 0.2f;
    vf("sim/cockpit2/pressurization/actuators/cabin_altitude_ft")[0] = 1500.0f;
    for (k = 0; k < 8; ++k) vf("sim/flightmodel/weight/m_fuel")[k] = load[k];
    fill_i("sim/cockpit2/fuel/fuel_tank_pump_on", 1); fill_i("sim/cockpit2/engine/actuators/fuel_pump_on", 1);
    vf("a380x/xp12/cockpit/cockpit_temp")[0] = vf("a380x/xp12/cockpit/fwd_cabin_temp")[0] = vf("a380x/xp12/cockpit/fwd_cargo_temp")[0] = 0.5f;
    vf("a380x/xp12/cockpit/bulk_temp")[0] = 3.0f / 7.0f; vf("a380x/xp12/cockpit/pack_flow")[0] = 2.0f / 3.0f; vf("a380x/xp12/cockpit/xbleed")[0] = 1.0f;
    memset(&ovhd_in, 0, sizeof(ovhd_in));
    for (k = 0; k < A380X_OVHD_PB_COUNT; ++k) ovhd_in.pb[k] = (unsigned char)a380x_ovhd_pb_default(k);
    ovhd_in.ann_lt = A380X_OVHD_ANN_BRT;
    ovhd.ready = 1;
    memset(&a380x_power, 0, sizeof(a380x_power));
    a380x_power.available = 1; a380x_power.bus = 0xFFFFFFFFu;
    owns = 0; shown_name = NULL; all_absent = 0; frame_s = 0.05f; said[0] = 0;
    a380x_failures_plane_loaded();
}
static void run(double seconds) { int k, n = (int)lround(seconds / frame_s); for (k = 0; k < n; ++k) swfx_update(frame_s); }
static void begin(void) { world(); CHECK(swfx_init()); a380x_failures_on_repair(swfx_repaired); run(1.0); sim_writes = 0; }
static double total_fuel(void) { double kg = 0.0; int k; for (k = 0; k < 8; ++k) kg += vf("sim/flightmodel/weight/m_fuel")[k]; return kg; }
static void burn(double seconds)                         /* X-Plane's engines empty the feed tanks meanwhile */
{
    int k, n = (int)lround(seconds / 0.1), e;
    for (k = 0; k < n; ++k) { for (e = 1; e < 5; ++e) vf("sim/flightmodel/weight/m_fuel")[e] -= 0.1f; run(0.1); }
}
static void fail(int id, int on) { a380x_failure_set(a380x_failure_find(id), on); }
static void click(const char *knob, int up)
{
    float *v = &vf(knob)[0];
    *v += up ? 0.05f : -0.05f;
    if (*v > 1.0001f) *v -= 1.0f;
    if (*v < -0.0001f) *v += 1.0f;
}

static void test_registration(void)
{
    int k, all;
    world();
    CHECK(swfx_init());
    all = accessors;
    CHECK(all == 36 && swfx.pub_count == all && swfx.pub_count < SWFX_MAX_VARS);
    CHECK(own("air/zone_c", 0) == 0.0 && find("a380x/xp12/air/zone_c")->gvf(find("a380x/xp12/air/zone_c")->context, NULL, 0, 0) == A380X_AIR_ZONES);
    CHECK(find("a380x/xp12/fuel/valve_open")->gvf(find("a380x/xp12/fuel/valve_open")->context, NULL, 0, 0) == 60);
    {
        float v[4] = {1, 2, 3, 4};                        /* the edges of an array */
        Ref *r = find("a380x/xp12/fuel/fbw_tank_kg");
        CHECK(r->gvf(r->context, v, 10, 4) == 1 && r->gvf(r->context, v, 11, 4) == 0 && r->gvf(r->context, v, -1, 4) == 0);
        v[0] = 7.0f; v[1] = NAN; v[2] = 9.0f; v[3] = 1.0f;
        r->svf(r->context, v, 8, 4);
        CHECK(own("fuel/fbw_tank_kg", 8) == 7.0 && own("fuel/fbw_tank_kg", 9) == 0.0 && own("fuel/fbw_tank_kg", 10) == 9.0);
    }
    swfx_shutdown();
    CHECK(accessors == 0);
    for (k = 0; k < all; k += 7) {                        /* X-Plane refuses one: nothing stays behind, nothing runs */
        refuse_after = k;
        CHECK(!swfx_init() && accessors == 0);
        sim_writes = 0; reads = 0;
        run(1.0);
        CHECK(sim_writes == 0 && reads == 0);
    }
    refuse_after = -1;
}

static void test_normal_flight(void)
{
    int k;
    begin();
    for (k = 0; k < 4; ++k) CHECK(own("air/prv_open", k) == 1.0 && own("air/hpv_open", k) == 0.0 && own("air/duct_psi", k) > 35.0 && own("air/pack_valve_open", k) == 1.0);
    for (k = 0; k < 3; ++k) CHECK(own("air/crossbleed_open", k) == 0.0);
    for (k = 0; k < 4; ++k) CHECK(own("fuel/valve_open", 1 + k) == 1.0 && own("fuel/valve_open", 46 + k) == 0.0 && own("fuel/pump_running", 2 * k) == 1.0 && own("fuel/pump_running", 2 * k + 1) == 0.0);
    NEAR(own("air/zone_c", 0), 24.0, 1.0); NEAR(own("air/zone_c", 4), 24.0, 1.5); NEAR(own("air/zone_c", 16), 15.0, 2.0);
    CHECK(own("air/cabin_manual", 0) == 0.0 && own("air/cabin_altitude_ft", 0) == 2000.0 && own("air/cabin_vs_fpm", 0) == 300.0 && own("air/cabin_alt_target_ft", 0) == 1500.0);
    NEAR(own("air/cabin_diff_psi", 0), 3.6, 0.001); NEAR(own("air/outflow_open", 0), 0.2, 0.001);
    NEAR(own("fuel/tank_kg", A380X_FT_FEED2) + own("fuel/tank_kg", A380X_FT_INR_L), 60000.0, 1.0);
    NEAR(own("fuel/tank_kg", A380X_FT_MID_L), 15000.0, 1.0);
    burn(600.0);
    CHECK(sim_writes == 0);                               /* ten minutes of flight: X-Plane is left alone */
    CHECK(own("fuel/jettison", 0) == 0.0 && !swfx_s.fuel.outer_xfr && !swfx_s.fuel.fwd_xfr);
    for (k = 0; k < A380X_OVHD_PB_COUNT; ++k) CHECK(!ovhd_in.lit[k]);
    swfx_shutdown();
    CHECK(accessors == 0 && sim_writes == 0);
}

static void test_air_panel(void)
{
    float ft, psi;
    double before;
    int k;
    begin();
    vf("a380x/xp12/cockpit/xbleed")[0] = 2.0f; run(2.0);
    for (k = 0; k < 3; ++k) CHECK(own("air/crossbleed_open", k) == 1.0);
    vf("a380x/xp12/cockpit/xbleed")[0] = 1.0f; run(2.0);
    CHECK(own("air/crossbleed_open", 0) == 0.0);
    vi("sim/cockpit2/bleedair/actuators/engine_bleed_sov")[0] = 0; run(3.0);
    CHECK(own("air/prv_open", 0) == 0.0 && own("air/crossbleed_open", 0) == 1.0 && own("air/duct_psi", 0) > 25.0);
    vi("sim/cockpit2/bleedair/actuators/engine_bleed_sov")[0] = 1;
    vi("sim/cockpit2/bleedair/actuators/pack_left")[0] = 0; run(3.0);
    CHECK(own("air/pack_valve_open", 0) == 0.0 && own("air/pack_valve_open", 2) == 1.0 && !((int)own("air/ags_word", 0) & 1 << 12) && ((int)own("air/ags_word", 0) & 1 << 13));
    vi("sim/cockpit2/bleedair/actuators/pack_left")[0] = 1;
    before = own("air/zone_c", 0);
    vf("a380x/xp12/cockpit/cockpit_temp")[0] = 1.0f; run(240.0);
    CHECK(own("air/zone_c", 0) > before + 4.0 && fabs(own("air/zone_c", 4) - 24.0) < 1.5);     /* the cockpit only */
    ovhd_in.pb[A380X_OVHD_PB_RAM_AIR] = 1; ovhd_in.pb[A380X_OVHD_PB_HOT_AIR1] = 0; ovhd_in.pb[A380X_OVHD_PB_CARGO_FWD_ISOL] = 0; run(6.0);
    CHECK(own("air/ram_air_open", 0) == 1.0 && own("air/hot_air_open", 0) == 0.0 && own("air/hot_air_open", 1) == 1.0 && !((int)own("air/vcs_word", 0) & 1 << 13));
    fail(21501, 1); run(3.0);
    CHECK(own("air/pack_valve_open", 0) == 0.0);
    fail(21501, 0);
    CHECK(swfx_cabin(&ft, &psi) && ft == 2000.0f);
    shown_name = "L:A32NX_PRESS_CABIN_ALTITUDE_B1"; shown_value = 3456.0;                      /* the ECAM warns about the cabin of the page */
    CHECK(swfx_cabin(&ft, &psi) && ft == 3456.0f && fabsf(psi - 3.6f) < 0.01f);
    shown_name = "L:A32NX_APU_BLEED_AIR_VALVE_OPEN"; shown_value = 1.0;
    CHECK(swfx_apu_bleed_open() == 1);
    shown_name = NULL;
    CHECK(swfx_apu_bleed_open() == 0);
    CHECK(sim_writes == 0);
    swfx_shutdown();
    CHECK(!swfx_cabin(&ft, &psi));
}

static void test_cabin_pressure(void)
{
    const char *alt = "a380x/xp12/cockpit/ldg_elev", *vs = "a380x/xp12/cockpit/man_vs_ctl";
    double was;
    int k;
    begin();
    click(alt, 1); run(1.0);
    CHECK(own("air/cabin_alt_target_ft", 0) == 1500.0);                    /* AUTO: the knob does nothing */
    ovhd_in.pb[A380X_OVHD_PB_PRESS_MAN_ALT] = 1; run(1.0);
    CHECK(own("air/cabin_manual", 0) == 1.0 && own("air/cabin_alt_target_ft", 0) == 2000.0);   /* from where the cabin is */
    for (k = 0; k < 3; ++k) { click(alt, 1); run(0.5); }
    NEAR(own("air/cabin_alt_target_ft", 0), 2300.0, 0.5);
    for (k = 0; k < 4; ++k) { click(alt, 1); run(0.1); }                   /* turned quickly: the first as before, then five times */
    NEAR(own("air/cabin_alt_target_ft", 0), 2300.0 + 100.0 + 3 * 500.0, 0.5);
    vf(alt)[0] = 1.0f; run(1.0); was = own("air/cabin_alt_target_ft", 0);
    vf(alt)[0] = 0.05f; run(1.0);                                          /* over the seam of the knob: one click */
    NEAR(own("air/cabin_alt_target_ft", 0), was + 100.0, 0.5);
    vf(alt)[0] = 0.55f; run(1.0);                                          /* a loaded situation, not a hand */
    NEAR(own("air/cabin_alt_target_ft", 0), was + 100.0, 0.5);
    was = own("air/cabin_altitude_ft", 0); run(60.0);
    CHECK(own("air/cabin_altitude_ft", 0) > was + 300.0 && own("air/cabin_altitude_ft", 0) < was + 600.0);
    ovhd_in.pb[A380X_OVHD_PB_PRESS_MAN_VS] = 1; run(1.0);
    for (k = 0; k < 6; ++k) { click(vs, 0); run(0.5); }
    run(10.0);
    NEAR(own("air/cabin_vs_target_fpm", 0), 200.0, 1.0); NEAR(own("air/cabin_vs_fpm", 0), 200.0, 5.0);         /* 500 when MAN began, six clicks down */
    CHECK(own("air/cabin_diff_psi", 0) > 1.0 && own("air/cabin_diff_psi", 0) < 3.6);
    vf("sim/cockpit2/pressurization/indicators/cabin_vvi_fpm")[0] = 0.0f;
    ovhd_in.pb[A380X_OVHD_PB_PRESS_MAN_ALT] = ovhd_in.pb[A380X_OVHD_PB_PRESS_MAN_VS] = 0; run(600.0);
    CHECK(own("air/cabin_manual", 0) == 0.0 && own("air/cabin_altitude_ft", 0) == 2000.0);     /* back at X-Plane's cabin */
    ovhd_in.pb[A380X_OVHD_PB_CAB_AIR_EXTRACT] = 1; run(5.0);
    CHECK(own("air/extract_open", 0) == 1.0 && own("air/cabin_manual", 0) == 1.0 && own("air/cabin_vs_fpm", 0) > 3000.0);
    ovhd_in.pb[A380X_OVHD_PB_DITCHING] = 1; run(15.0);                     /* DITCHING shuts that valve, too: without packs the cabin only leaks */
    CHECK(own("air/extract_open", 0) == 0.0 && own("air/cabin_vs_fpm", 0) < 300.0);
    ovhd_in.pb[A380X_OVHD_PB_CAB_AIR_EXTRACT] = ovhd_in.pb[A380X_OVHD_PB_DITCHING] = 0; run(600.0);
    CHECK(own("air/cabin_manual", 0) == 0.0);
    fail(21500, 1); ovhd_in.pb[A380X_OVHD_PB_PRESS_MAN_ALT] = 1; run(5.0);
    CHECK(own("air/cabin_manual", 0) == 0.0);                              /* a hole: only the real cabin is shown */
    fail(21500, 0);
    CHECK(sim_writes == 0);
    swfx_shutdown();
}

static void test_fuel_panel(void)
{
    double was, outer;
    int *pump = vi("sim/cockpit2/fuel/fuel_tank_pump_on"), k;
    begin();
    vi("sim/cockpit2/engine/actuators/fuel_pump_on")[0] = 0; run(1.0);
    CHECK(own("fuel/pump_running", 0) == 0.0 && own("fuel/pump_running", 1) == 1.0 && own("fuel/pump_on", 0) == 0.0);          /* standby takes over */
    vi("sim/cockpit2/engine/actuators/fuel_pump_on")[0] = 1;
    ovhd_in.pb[A380X_OVHD_PB_XFEED1 + 2] = 1; run(4.0);
    CHECK(own("fuel/valve_open", 48) == 1.0 && ovhd_in.lit[A380X_OVHD_PB_XFEED1 + 2] && !ovhd_in.lit[A380X_OVHD_PB_XFEED1]);
    ovhd_in.pb[A380X_OVHD_PB_XFEED1 + 2] = 0; run(4.0);
    CHECK(!ovhd_in.lit[A380X_OVHD_PB_XFEED1 + 2]);
    CHECK(sim_writes == 0);

    burn(60.0);                                                            /* room in the feed tanks */
    was = total_fuel(); outer = vf("sim/flightmodel/weight/m_fuel")[5];
    ovhd_in.pb[A380X_OVHD_PB_OUTER_TK_XFR] = 1; run(30.0);
    CHECK(vf("sim/flightmodel/weight/m_fuel")[5] < outer - 20.0 && swfx_s.fuel.outer_xfr && own("fuel/transfer_kgs", A380X_FT_OUTR_L) < 0.0);
    NEAR(total_fuel(), was, 0.5);                                          /* moved, not lost */
    ovhd_in.pb[A380X_OVHD_PB_OUTER_TK_XFR] = 0; run(3.0);
    sim_writes = 0; run(10.0);
    CHECK(sim_writes == 0 && !swfx_s.fuel.outer_xfr);

    was = total_fuel();
    ovhd_in.pb[A380X_OVHD_PB_JETTISON_ARM] = 1; run(5.0);
    CHECK(total_fuel() == was && !ovhd_in.lit[A380X_OVHD_PB_JETTISON_ACTIVE]);
    ovhd_in.pb[A380X_OVHD_PB_JETTISON_ACTIVE] = 1; run(3.0);
    CHECK(own("fuel/jettison", 0) == 1.0 && ovhd_in.lit[A380X_OVHD_PB_JETTISON_ACTIVE]);
    was = total_fuel(); run(60.0);
    NEAR(was - total_fuel(), 2500.0, 25.0);                                /* 150 t an hour */
    ovhd_in.pb[A380X_OVHD_PB_JETTISON_ACTIVE] = 0; run(4.0);
    was = total_fuel(); run(10.0);
    CHECK(total_fuel() == was && own("fuel/jettison", 0) == 0.0 && !ovhd_in.lit[A380X_OVHD_PB_JETTISON_ACTIVE]);

    /* a tank whose pumps are all off keeps its fuel; on again, a new flight, the plugin's end and FlyByWire give it back */
    sim_writes = 0;
    ovhd_in.pb[A380X_OVHD_PB_OUTER_TK_LEFT] = 0; run(1.0);
    CHECK(pump[5] == 0 && pump[6] == 1 && sim_writes == 1);
    run(5.0); CHECK(sim_writes == 1);
    ovhd_in.pb[A380X_OVHD_PB_OUTER_TK_LEFT] = 1; run(1.0);
    CHECK(pump[5] == 1 && sim_writes == 2);
    pump[6] = 0; run(1.0); CHECK(pump[6] == 0);                            /* closed by somebody else: not ours to open */
    pump[6] = 1;
    ovhd_in.pb[A380X_OVHD_PB_TRIM_TK_LEFT] = ovhd_in.pb[A380X_OVHD_PB_TRIM_TK_RIGHT] = 0; run(1.0);
    CHECK(pump[7] == 0);
    owns = A380X_WASM_OWNS_FUEL; run(1.0);
    CHECK(pump[7] == 1);
    owns = 0; run(1.0); CHECK(pump[7] == 0);
    swfx_new_flight(); CHECK(pump[7] == 1);
    run(1.0); CHECK(pump[7] == 0);
    swfx_release(); CHECK(pump[7] == 1);                                   /* XPluginDisable */
    run(1.0); CHECK(pump[7] == 0);
    swfx_shutdown(); CHECK(pump[7] == 1);

    /* one mid tank of X-Plane, two of the aircraft: with the left pumps off only the right side is used, then it is shut */
    begin();
    was = own("fuel/tank_kg", A380X_FT_MID_L); CHECK(was == 15000.0);
    ovhd_in.pb[A380X_OVHD_PB_MID_TK_LEFT_FWD] = ovhd_in.pb[A380X_OVHD_PB_MID_TK_LEFT_AFT] = 0; run(1.0);
    for (k = 0; k < 1400; ++k) { vf("sim/flightmodel/weight/m_fuel")[0] -= 10.0f; run(0.1); }
    NEAR(own("fuel/tank_kg", A380X_FT_MID_L), 15000.0, 0.1); NEAR(own("fuel/tank_kg", A380X_FT_MID_R), 1000.0, 0.1);
    CHECK(pump[0] == 1);
    for (k = 0; k < 100; ++k) { vf("sim/flightmodel/weight/m_fuel")[0] -= 10.0f; run(0.1); }
    run(0.2); CHECK(pump[0] == 0 && own("fuel/tank_kg", A380X_FT_MID_R) < 1.0);
    ovhd_in.pb[A380X_OVHD_PB_MID_TK_LEFT_FWD] = 1; run(0.2); CHECK(pump[0] == 1);
    swfx_shutdown();

    /* fuel that is taken off the aircraft leaves the inner tanks, the feed tanks stay full */
    begin();
    for (k = 0; k < 1000; ++k) { vf("sim/flightmodel/weight/m_fuel")[2] -= 20.0f; vf("sim/flightmodel/weight/m_fuel")[3] -= 20.0f; run(0.1); }
    NEAR(own("fuel/tank_kg", A380X_FT_FEED2), A380X_FUEL_FEED23_KG, 1.0); NEAR(own("fuel/tank_kg", A380X_FT_INR_R), 40000.0 - A380X_FUEL_FEED23_KG, 1.0);
    CHECK(sim_writes == 0);
    swfx_shutdown();

    /* FlyByWire has the fuel: its tanks are shown and what the pilot moves is only ordered */
    begin();
    owns = A380X_WASM_OWNS_FUEL;
    {
        float kg[A380X_FUEL_TANKS] = {5000, 20000, 8000, 9000, 21000, 21000, 9000, 8000, 20000, 5000, 7000};
        XPLMSetDatavf(find("a380x/xp12/fuel/fbw_tank_kg"), kg, 0, A380X_FUEL_TANKS);
        ovhd_in.pb[A380X_OVHD_PB_OUTER_TK_XFR] = 1; run(5.0);
        for (k = 0; k < A380X_FUEL_TANKS; ++k) CHECK(own("fuel/tank_kg", k) == kg[k]);
    }
    CHECK(own("fuel/transfer_kgs", A380X_FT_OUTR_L) < -1.0 && own("fuel/transfer_kgs", A380X_FT_FEED1) > 0.5 && sim_writes == 0);
    /* its plugin stops an hour later: X-Plane's tanks as they are now, and none of it is taken for a transfer */
    ovhd_in.pb[A380X_OVHD_PB_OUTER_TK_XFR] = 0; run(5.0);
    for (k = 0; k < 8; ++k) vf("sim/flightmodel/weight/m_fuel")[k] *= 0.7f;
    owns = 0; run(5.0);
    for (was = 0.0, k = 0; k < A380X_FUEL_TANKS; ++k) { was += own("fuel/tank_kg", k); CHECK(own("fuel/transfer_kgs", k) == 0.0); }
    NEAR(was, total_fuel(), 0.5); NEAR(own("fuel/tank_kg", A380X_FT_FEED2), A380X_FUEL_FEED23_KG, 1.0);
    NEAR(own("fuel/tank_kg", A380X_FT_MID_L), own("fuel/tank_kg", A380X_FT_MID_R), 0.1);
    CHECK(sim_writes == 0 && !swfx_s.fuel.outer_xfr && !swfx_s.fuel.fwd_xfr);
    swfx_shutdown();
}

static void test_engine_fire(void)
{
    int *over = vi("sim/operation/override/override_mixture"), *pb = vi("a380x/xp12/engine/fire_pushbutton");
    float *mix = vf("sim/flightmodel/engine/ENGN_mixt"), *master = vf("sim/cockpit2/engine/actuators/mixture_ratio");
    int i, k, held;
    begin();
    vi("sim/cockpit/warnings/annunciators/engine_fires")[0] = 1; swfx_update(frame_s);
    CHECK(own("fire/lamp/eng1", 0) == 1.0 && own("fire/lamp/eng2", 0) == 0.0);                 /* in the next picture */
    ovhd_in.ann_lt = A380X_OVHD_ANN_DIM; swfx_update(frame_s); NEAR(own("fire/lamp/eng1", 0), A380X_OVHD_DIM_LEVEL, 1e-6);
    ovhd_in.ann_lt = A380X_OVHD_ANN_BRT;
    CHECK(!ovhd_in.lit[A380X_OVHD_PB_FIRE_ENG1_AGENT1]);
    ovhd_in.pb[A380X_OVHD_PB_FIRE_ENG1_AGENT1] = 1; swfx_update(frame_s);
    CHECK(!ovhd_in.pb[A380X_OVHD_PB_FIRE_ENG1_AGENT1] && !swfx_s.fire.used[0]);                /* not armed: it springs back */
    pb[0] = 1; swfx_update(frame_s);
    CHECK(ovhd_in.lit[A380X_OVHD_PB_FIRE_ENG1_AGENT1] && ovhd_in.lit[A380X_OVHD_PB_FIRE_ENG1_AGENT2] && !ovhd_in.lit[A380X_OVHD_PB_FIRE_ENG2_AGENT1]);
    CHECK(sim_writes == 0);
    run(3.0);
    CHECK(own("fuel/valve_open", 1) < 0.1 && own("air/prv_open", 0) == 0.0 && over[0] == 0);   /* valve shut, the line still feeds it */
    run(8.0);
    CHECK(over[0] == 1 && mix[0] == 0.0f && mix[1] == 1.0f && mix[2] == 1.0f && mix[3] == 1.0f);
    ovhd_in.pb[A380X_OVHD_PB_FIRE_ENG1_AGENT1] = 1; run(0.5);
    CHECK(ovhd_in.pb[A380X_OVHD_PB_FIRE_ENG1_AGENT1] && ovhd_in.sys_on[A380X_OVHD_PB_FIRE_ENG1_AGENT1] && swfx_s.fire.used[0]);        /* DISCH */
    master[0] = 0.0f; master[1] = 0.0f; run(0.5);
    CHECK(over[0] == 1 && mix[0] == 0.0f && mix[1] == 0.0f && mix[2] == 1.0f);                 /* the other engines follow their MASTER */
    master[0] = master[1] = 1.0f; run(0.5); CHECK(over[0] == 1 && mix[0] == 0.0f && mix[1] == 1.0f);
    for (held = k = 0; k < 90; ++k) {                                                          /* the handle follows the mixture that we set */
        swfx_update(frame_s); held += over[0] && mix[0] == 0.0f;
        for (i = 0; i < 4; ++i) master[i] = mix[i];
    }
    CHECK(held == 90 && mix[1] == 1.0f && mix[3] == 1.0f);                                     /* held without a gap */
    master[0] = 1.0f;
    pb[0] = 0; run(5.0);
    CHECK(over[0] == 0 && own("fuel/valve_open", 1) == 1.0);
    pb[0] = 1; run(12.0); CHECK(over[0] == 1);
    CHECK(own("fire/lamp/eng1", 0) == 1.0);
    swfx_release(); CHECK(over[0] == 0 && own("fire/lamp/eng1", 0) == 0.0);                    /* XPluginDisable: dark like all other lamps */
    run(0.5); CHECK(over[0] == 1 && own("fire/lamp/eng1", 0) == 1.0);
    swfx_new_flight(); CHECK(over[0] == 0 && !swfx_s.fire.used[0]);
    pb[0] = 0; vi("sim/cockpit/warnings/annunciators/engine_fires")[0] = 0; run(1.0);
    CHECK(!ovhd_in.pb[A380X_OVHD_PB_FIRE_ENG1_AGENT1] && own("fire/lamp/eng1", 0) == 0.0);
    pb[0] = 1; run(12.0); CHECK(over[0] == 1);
    ovhd_in.pb[A380X_OVHD_PB_FIRE_ENG1_AGENT1] = 1; swfx_update(frame_s); CHECK(swfx_s.fire.used[0]);
    a380x_failures_repair_all(); run(1.0);
    CHECK(over[0] == 1 && !swfx_s.fire.used[0] && !ovhd_in.pb[A380X_OVHD_PB_FIRE_ENG1_AGENT1]);        /* new bottles; the valve is still shut */
    swfx_shutdown(); CHECK(over[0] == 0);
}

static void test_fire_test_cargo_and_repair(void)
{
    int k;
    begin();
    vf("a380x/xp12/fire/test_pressed")[0] = 1.0f; swfx_update(frame_s);
    for (k = 0; k < A380X_FIRE_UNITS; ++k) CHECK(swfx.red[k] == 1.0f);
    for (k = 0; k < A380X_FIRE_AGENTS; ++k) CHECK(ovhd_in.lit[swfx_agent_pb[k]] && ovhd_in.sys_on[swfx_agent_pb[k]] && !ovhd_in.pb[swfx_agent_pb[k]]);
    vf("a380x/xp12/fire/test_pressed")[0] = 0.0f; swfx_update(frame_s);
    for (k = 0; k < A380X_FIRE_AGENTS; ++k) CHECK(!ovhd_in.lit[swfx_agent_pb[k]] && !ovhd_in.sys_on[swfx_agent_pb[k]]);
    CHECK(own("fire/lamp/apu", 0) == 0.0);
    find("sim/operation/failures/rel_apu_fire")->i[0] = 6; swfx_update(frame_s);
    CHECK(own("fire/lamp/apu", 0) == 1.0 && own("fire/lamp/eng1", 0) == 0.0);
    a380x_power.bus = 0; swfx_update(frame_s); CHECK(own("fire/lamp/apu", 0) == 0.0);          /* no light without electricity */
    a380x_power.bus = 0xFFFFFFFFu;
    ovhd_in.ann_lt = A380X_OVHD_ANN_TEST; swfx_update(frame_s); CHECK(own("fire/lamp/eng3", 0) == 1.0);
    ovhd_in.ann_lt = A380X_OVHD_ANN_BRT; find("sim/operation/failures/rel_apu_fire")->i[0] = 0;

    fail(26501, 1); swfx_update(frame_s);
    CHECK(own("fire/cargo_smoke", 0) == 1.0 && own("fire/cargo_smoke", 1) == 0.0 && ovhd_in.lit[A380X_OVHD_PB_CARGO_SMOKE_FWD] && !ovhd_in.lit[A380X_OVHD_PB_CARGO_SMOKE_AFT]);
    fail(26501, 0); fail(26503, 1); swfx_update(frame_s);
    CHECK(own("fire/cargo_smoke", 2) == 1.0 && own("fire/cargo_smoke", 1) == 0.0 && ovhd_in.lit[A380X_OVHD_PB_CARGO_SMOKE_AFT]);        /* the bulk hold has the AFT light */
    ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_AFT] = 1; run(30.0);
    CHECK(ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_AFT] && !ovhd_in.lit[A380X_OVHD_PB_CARGO_BTL1]);
    run(31.0); CHECK(ovhd_in.lit[A380X_OVHD_PB_CARGO_BTL1] && !ovhd_in.lit[A380X_OVHD_PB_CARGO_BTL2]);
    ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_FWD] = 1; swfx_update(frame_s);
    CHECK(!ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_FWD]);                                         /* both bottles went aft */
    hyd_repairs = 0;
    a380x_failures_repair_all(); swfx_update(frame_s);
    CHECK(!ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_AFT] && !ovhd_in.lit[A380X_OVHD_PB_CARGO_BTL1] && !ovhd_in.lit[A380X_OVHD_PB_CARGO_SMOKE_AFT]);
    CHECK(hyd_repairs > 0);                                                                    /* single repairs still reach the hydraulics */
    ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_FWD] = 1; run(1.0); CHECK(swfx_s.fire.cargo_used[0]);
    swfx_new_flight(); run(1.0); CHECK(!swfx_s.fire.cargo_used[0] && !ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_FWD]);
    vf("a380x/xp12/cockpit/cargo_smoke_test_pressed")[0] = 1.0f; swfx_update(frame_s);
    CHECK(ovhd_in.lit[A380X_OVHD_PB_CARGO_SMOKE_FWD] && ovhd_in.lit[A380X_OVHD_PB_CARGO_BTL2] && own("fire/cargo_smoke", 0) == 0.0);    /* the test is no smoke on the page */
    vf("a380x/xp12/cockpit/cargo_smoke_test_pressed")[0] = 0.0f;
    CHECK(sim_writes == 0);
    swfx_shutdown();
}

static void test_time(void)
{
    double slow, was;
    begin();
    vf("a380x/xp12/cockpit/cockpit_temp")[0] = 1.0f; ovhd_in.pb[A380X_OVHD_PB_JETTISON_ARM] = ovhd_in.pb[A380X_OVHD_PB_JETTISON_ACTIVE] = 1;
    run(160.0); slow = own("air/zone_c", 0); was = total_fuel();
    swfx_shutdown();
    begin();
    vf("a380x/xp12/cockpit/cockpit_temp")[0] = 1.0f; ovhd_in.pb[A380X_OVHD_PB_JETTISON_ARM] = ovhd_in.pb[A380X_OVHD_PB_JETTISON_ACTIVE] = 1;
    vf("sim/time/sim_speed_actual")[0] = 16.0f; frame_s = 0.2f; run(10.0);                     /* 16 times as fast on a slow computer */
    NEAR(own("air/zone_c", 0), slow, 0.5); NEAR(total_fuel(), was, 150.0);
    vf("sim/time/sim_speed_actual")[0] = 1.0f;
    vi("sim/time/paused")[0] = 1; slow = own("air/zone_c", 0); was = total_fuel(); sim_writes = 0;
    vi("sim/cockpit/warnings/annunciators/engine_fires")[1] = 1; run(60.0);
    CHECK(own("air/zone_c", 0) == slow && total_fuel() == was && sim_writes == 0 && own("fire/lamp/eng2", 0) == 1.0);
    vi("sim/time/paused")[0] = 0; vi("sim/time/is_in_replay")[0] = 1; run(10.0);
    CHECK(own("air/zone_c", 0) == slow && total_fuel() == was);
    vi("sim/time/is_in_replay")[0] = 0;
    swfx_update(NAN); swfx_update(-1.0);
    CHECK(own("air/zone_c", 0) == slow);
    /* a picture that took an hour, a computer that was asleep: the flight stood still, so this does too */
    was = total_fuel(); swfx_update(3600.0); run(1.0);
    CHECK(own("fuel/jettison", 0) == 1.0 && was - total_fuel() < 150.0 && fabs(own("air/zone_c", 0) - slow) < 0.5);
    /* a new flight on a cold morning */
    fill_i("sim/flightmodel/engine/ENGN_running", 0); vi("sim/flightmodel/failures/onground_any")[0] = 1; vf("sim/weather/aircraft/temperature_ambient_deg_c")[0] = -15.0f;
    vi("sim/cockpit/warnings/annunciators/engine_fires")[1] = 0; swfx_new_flight(); run(1.0);
    NEAR(own("air/zone_c", 0), -15.0, 1.0);
    swfx_shutdown();
}

/* A new flight with the same aircraft: nothing that the last one left behind stops its engines or takes its fuel. */
static void test_new_flight(void)
{
    static const char *const fire[] = {"a380x/xp12/fire/eng1_pb", "a380x/xp12/fire/eng1_guard", "a380x/xp12/fire/eng4_pb", "a380x/xp12/fire/eng4_guard", "a380x/xp12/fire/apu_pb", "a380x/xp12/fire/apu_guard"};
    double was;
    int k;
    begin();
    for (k = 0; k < 6; ++k) vf(fire[k])[0] = 1.0f;
    ovhd_in.pb[A380X_OVHD_PB_JETTISON_ARM] = ovhd_in.pb[A380X_OVHD_PB_JETTISON_ACTIVE] = 1; run(10.0);
    CHECK(own("fuel/jettison", 0) == 1.0);
    swfx_new_flight();
    for (k = 0; k < 6; ++k) CHECK(vf(fire[k])[0] == 0.0f);                                     /* the FIRE pushbuttons are in, their guards down */
    was = total_fuel(); sim_writes = 0; run(30.0);
    CHECK(total_fuel() == was && sim_writes == 0 && own("fuel/jettison", 0) == 0.0);
    swfx_shutdown();
}

/* A saved situation is loaded: a new flight begins, then the recorder puts swfx_s, knob_was and knobs_valid back. */
static void test_loaded_situation(void)
{
    int *pump = vi("sim/cockpit2/fuel/fuel_tank_pump_on"), pumps[8], valid, again;
    double zone = 0.0, cabin = 0.0, target = 0.0;
    A380XOvhdInputs panel;
    float knobs[2];
    __typeof__(swfx_s) saved;
    memset(&saved, 0, sizeof(saved)); memset(&panel, 0, sizeof(panel)); memset(knobs, 0, sizeof(knobs)); memset(pumps, 0, sizeof(pumps)); valid = 0;
    for (again = 0; again < 2; ++again) {
        begin();
        vf("a380x/xp12/cockpit/cockpit_temp")[0] = 1.0f; vi("a380x/xp12/engine/fire_pushbutton")[1] = 1;
        if (again) {
            swfx_new_flight(); run(0.5);
            memcpy(pump, pumps, sizeof(pumps)); vf("a380x/xp12/cockpit/ldg_elev")[0] = knobs[0]; ovhd_in = panel;
            swfx_s = saved; memcpy(swfx.knob_was, knobs, sizeof(knobs)); swfx.knobs_valid = valid;
            run(1.0);
            NEAR(own("air/zone_c", 0), zone, 0.2); NEAR(own("air/cabin_altitude_ft", 0), cabin, 20.0); CHECK(swfx_s.press.alt_ft == target);
            CHECK(own("air/cabin_manual", 0) == 1.0 && swfx_s.fire.disch[2] && ovhd_in.pb[A380X_OVHD_PB_FIRE_ENG2_AGENT1] && ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_FWD]);
            CHECK(pump[5] == 0); ovhd_in.pb[A380X_OVHD_PB_OUTER_TK_LEFT] = 1; run(1.0); CHECK(pump[5] == 1);
        } else {
            ovhd_in.pb[A380X_OVHD_PB_OUTER_TK_LEFT] = 0; ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_FWD] = 1; ovhd_in.pb[A380X_OVHD_PB_PRESS_MAN_ALT] = 1; run(2.0);
            for (valid = 0; valid < 7; ++valid) { click("a380x/xp12/cockpit/ldg_elev", 1); run(0.5); }
            ovhd_in.pb[A380X_OVHD_PB_FIRE_ENG2_AGENT1] = 1; run(120.0);
            CHECK(own("air/zone_c", 0) > 26.0 && own("air/cabin_manual", 0) == 1.0 && pump[5] == 0 && swfx_s.fire.disch[2]);
            zone = own("air/zone_c", 0); cabin = own("air/cabin_altitude_ft", 0); target = swfx_s.press.alt_ft;
            saved = swfx_s; memcpy(knobs, swfx.knob_was, sizeof(knobs)); valid = swfx.knobs_valid; panel = ovhd_in; memcpy(pumps, pump, sizeof(pumps));
        }
        swfx_shutdown();
    }
}

/* The first pictures of a flight: X-Plane's weather, engines and fuel load may come a moment later than the flight itself. */
static void test_first_moment(void)
{
    static const char *const late[] = {"sim/cockpit2/engine/indicators/N2_percent", "sim/flightmodel/weight/m_fuel", "sim/weather/aircraft/temperature_ambient_deg_c",
                                       "sim/weather/aircraft/temperature_leadingedge_deg_c", "sim/weather/aircraft/barometer_current_pas"};
    float kept[5][16];
    int k, running;
    for (running = 1; running >= 0; --running) {
        begin();
        if (!running) { fill_i("sim/flightmodel/engine/ENGN_running", 0); vi("sim/flightmodel/failures/onground_any")[0] = 1; vf("sim/weather/aircraft/temperature_ambient_deg_c")[0] = 27.0f; }
        for (k = 0; k < 5; ++k) { memcpy(kept[k], vf(late[k]), sizeof(kept[k])); memset(vf(late[k]), 0, sizeof(kept[k])); }
        fill_i("sim/flightmodel/engine/ENGN_running", 0);
        swfx_new_flight(); run(1.0);
        for (k = 0; k < 5; ++k) memcpy(vf(late[k]), kept[k], sizeof(kept[k]));
        fill_i("sim/flightmodel/engine/ENGN_running", running);
        run(1.0);
        if (running) { NEAR(own("air/zone_c", 0), 24.0, 1.0); NEAR(own("air/zone_c", 7), 24.0, 1.5); NEAR(own("air/zone_c", A380X_AIR_FWD), 15.0, 2.0); CHECK(own("air/duct_psi", 0) > 35.0); }
        else { NEAR(own("air/zone_c", 0), 27.0, 0.5); NEAR(own("air/zone_c", A380X_AIR_BULK), 27.0, 0.5); }
        NEAR(own("fuel/tank_kg", A380X_FT_FEED2), A380X_FUEL_FEED23_KG, 1.0);
        vf("a380x/xp12/cockpit/cockpit_temp")[0] = 1.0f; run(60.0); CHECK(running ? own("air/zone_c", 0) > 25.0 : own("air/zone_c", 0) > 26.0);
        swfx_shutdown();
    }
}

static void test_missing_values(void)
{
    int k;
    world(); all_absent = 1;
    CHECK(swfx_init());
    sim_writes = 0; run(5.0);
    for (k = 0; k < A380X_AIR_ZONES; ++k) CHECK(isfinite(own("air/zone_c", k)));
    CHECK(sim_writes == 0 && own("fire/lamp/eng1", 0) == 0.0);
    vi("a380x/xp12/engine/fire_pushbutton")[0] = 1; run(20.0);
    CHECK(sim_writes == 0);
    swfx_shutdown();
    begin();                                                                                   /* broken numbers from X-Plane */
    vf("sim/weather/aircraft/temperature_ambient_deg_c")[0] = NAN; vf("sim/weather/aircraft/temperature_leadingedge_deg_c")[0] = NAN;
    vf("sim/flightmodel/weight/m_fuel")[3] = NAN; vf("sim/cockpit2/engine/indicators/N2_percent")[2] = NAN;
    vf("sim/cockpit2/pressurization/indicators/cabin_altitude_ft")[0] = NAN; vf("sim/weather/aircraft/barometer_current_pas")[0] = NAN;
    ovhd_in.pb[A380X_OVHD_PB_PRESS_MAN_ALT] = 1; run(20.0);
    for (k = 0; k < A380X_AIR_ZONES; ++k) CHECK(isfinite(own("air/zone_c", k)));
    for (k = 0; k < A380X_FUEL_TANKS; ++k) CHECK(isfinite(own("fuel/tank_kg", k)));
    CHECK(own("air/cabin_manual", 0) == 0.0 && sim_writes == 0);
    swfx_shutdown();
    begin(); ovhd.ready = 0; run(5.0);                                                         /* no overhead module: normal positions */
    CHECK(own("air/hot_air_open", 0) == 1.0 && own("fuel/valve_open", 46) == 0.0 && sim_writes == 0);
    swfx_shutdown();
}

int main(void)
{
    clock_t t;
    double us;
    int k;
    world();
    test_registration();
    test_normal_flight();
    test_air_panel();
    test_cabin_pressure();
    test_fuel_panel();
    test_engine_fire();
    test_fire_test_cargo_and_repair();
    test_time();
    test_new_flight();
    test_loaded_situation();
    test_first_moment();
    test_missing_values();
    begin(); reads = 0; frame_s = 1.0f / 60.0f;
    t = clock();
    for (k = 0; k < 60000; ++k) swfx_update(frame_s);
    us = 1e6 * (double)(clock() - t) / CLOCKS_PER_SEC / 60000.0;
    CHECK(reads / 60000 < 30);
    swfx_shutdown();
    printf("test_part_switch_effects: %d checks, %d failed; %.1f microseconds and %d values read a frame\n", checks, failures, us, reads / 60000);
    return failures != 0;
}
