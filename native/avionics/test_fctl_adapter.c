/* SPDX-License-Identifier: GPL-3.0-or-later
 * Production flight-control adapter (a380x_fctl.inc) against a mock XPLM: registry contract, gear
 * identification (nose / body), steering through override_wheel_steer (hardware and keyboard tiller),
 * BetterPushback and foreign-override stand-down, the flyPad's tiller setting and pushback tug, FlyByWire's
 * steering through A380XWasm, the artstab channel in the flight law, whether X-Plane follows the orders and what
 * happens when it does not, X-Plane's own Airbus law at rest, the orders of A380XAFS, the simulated clock, the gain datarefs, the flight recorder, the AP bypass, auto-trim range conversion,
 * the A.FLOOR link, the crew toggles, replay, disable and shutdown.
 *
 * The mock does X-Plane's part of a frame (xplane_step): it adds up yoke and artificial stability, or ignores the
 * orders as X-Plane does with its own Airbus law, and turns the wheels to the steering command. What the plugin writes
 * into the angle reached is lost, as in the simulator.
 *
 *   ./test_fctl_adapter [folder]     run the tests (folder/Output: where the flight recorder is tried)
 *   ./test_fctl_adapter --contracts  C commands, D datarefs, R raw datarefs
 */
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#include "XPLMScenery.h"
#include "a380x_guidance.h"
#include "../afs/a380x_afs_wire.h"
#define ARRAY_LEN(a) ((int)(sizeof(a)/sizeof((a)[0])))

/* ---------------------------------------------------------------- mock XPLM */
typedef struct {
    char name[160];
    int registered, type, writes;
    double value;
    float af[128];
    int ai[128];
    XPLMGetDatai_f get_i; XPLMGetDataf_f get_f; XPLMGetDatad_f get_d;
    XPLMSetDatai_f set_i; XPLMSetDataf_f set_f;
    void *refcon;
} MockRef;
typedef struct { char name[160]; XPLMCommandCallback_f callback; void *refcon; } MockCommand;
static MockRef refs_mock[160];
static MockCommand commands_mock[16];
static int ref_count, command_count;

static MockRef *new_ref(const char *name, int type)
{
    MockRef *r;
    assert(ref_count < ARRAY_LEN(refs_mock));
    r = &refs_mock[ref_count++];
    memset(r, 0, sizeof(*r));
    snprintf(r->name, sizeof(r->name), "%s", name);
    r->registered = 1; r->type = type;
    return r;
}
static int sim_type(const char *name)
{
    if (strstr(name, "joy_mapped_axis_avail") || strstr(name, "acf_gear_type") || strstr(name, "gear/on_ground")) return xplmType_IntArray;
    if (strstr(name, "joy_mapped_axis_value") || strstr(name, "tire_steer") || strstr(name, "gear_xnodef")
        || strstr(name, "gear_znodef") || strstr(name, "flightmodel2/wing/")) return xplmType_FloatArray;
    if (strstr(name, "override") || strstr(name, "paused") || strstr(name, "replay") || strstr(name, "onground")
        || strstr(name, "auto_trimEQ") || strstr(name, "rel_airbus_direct"))
        return xplmType_Int;
    return xplmType_Float;
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
    int i;
    for (i = 0; i < ref_count; ++i) if (refs_mock[i].registered && !strcmp(refs_mock[i].name, name)) return &refs_mock[i];
    return !strncmp(name, "sim/", 4) ? new_ref(name, sim_type(name)) : NULL;
}
static MockRef *ref(const char *name) { MockRef *r = XPLMFindDataRef(name); assert(r); return r; }
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef h) { return ((MockRef *)h)->type; }
int XPLMGetDatai(XPLMDataRef h) { MockRef *r = h; assert(r->registered); return r->get_i ? r->get_i(r->refcon) : (int)r->value; }
float XPLMGetDataf(XPLMDataRef h) { MockRef *r = h; assert(r->registered); return r->get_f ? r->get_f(r->refcon) : (float)r->value; }
double XPLMGetDatad(XPLMDataRef h) { MockRef *r = h; assert(r->registered); return r->get_d ? r->get_d(r->refcon) : r->value; }
static int contact_reads;
static int probe_token, probe_creates, probe_destroys, probe_queries, probe_fault;
static float probe_floor;
XPLMProbeRef XPLMCreateProbe(XPLMProbeType type)
{
    assert(type == xplm_ProbeY);
    ++probe_creates;
    return &probe_token;
}
void XPLMDestroyProbe(XPLMProbeRef h)
{
    assert(h == &probe_token);
    ++probe_destroys;
}
XPLMProbeResult XPLMProbeTerrainXYZ(XPLMProbeRef h, float x, float y, float z, XPLMProbeInfo_t *out)
{
    assert(h == &probe_token && out->structSize == sizeof(*out));
    assert(isfinite(x) && isfinite(y) && isfinite(z));
    ++probe_queries;
    if (probe_fault == 1 && (probe_queries%5)==3) return xplm_ProbeMissed;
    out->locationY = probe_fault == 3 ? NAN : probe_floor;
    out->is_wet = probe_fault == 2;
    return xplm_ProbeHitTerrain;
}
static char acf_path[1100];      /* the aircraft file X-Plane has loaded; empty: none to read */
void XPLMGetNthAircraftModel(int index, char *name, char *path)
{
    assert(index == 0);
    strcpy(name, "A380X-XP12.acf"); snprintf(path, 1024, "%s", acf_path);
}
void XPLMSetDatai(XPLMDataRef h, int v) { MockRef *r = h; if (r->set_i) { r->set_i(r->refcon, v); return; } assert(r->registered && !r->get_i && r->type == xplmType_Int); r->value = v; ++r->writes; }
void XPLMSetDataf(XPLMDataRef h, float v) { MockRef *r = h; if (r->set_f) { r->set_f(r->refcon, v); return; } assert(r->registered && !r->get_f && r->type == xplmType_Float); r->value = v; ++r->writes; }
int XPLMGetDatavf(XPLMDataRef h, float *v, int o, int n)
{
    MockRef *r = h;
    assert(r->registered && r->type == xplmType_FloatArray);
    if (!v) return 10;
    memcpy(v, r->af + o, (size_t)n * sizeof(*v));
    return n;
}
int XPLMGetDatavi(XPLMDataRef h, int *v, int o, int n)
{
    MockRef *r = h;
    assert(r->registered && r->type == xplmType_IntArray);
    if (!strcmp(r->name, "sim/flightmodel2/gear/on_ground")) ++contact_reads;
    memcpy(v, r->ai + o, (size_t)n * sizeof(*v));
    return n;
}
void XPLMSetDatavf(XPLMDataRef h, float *v, int o, int n)
{
    MockRef *r = h;
    assert(r->registered && r->type == xplmType_FloatArray && o + n <= 128);
    memcpy(r->af + o, v, (size_t)n * sizeof(*v)); ++r->writes;
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable,
    XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf, XPLMGetDatad_f rd, XPLMSetDatad_f wd,
    XPLMGetDatavi_f rvi, XPLMSetDatavi_f wvi, XPLMGetDatavf_f rvf, XPLMSetDatavf_f wvf, XPLMGetDatab_f rb,
    XPLMSetDatab_f wb, void *rr, void *wr)
{
    MockRef *r;
    /* Only the gains and the recorder switch can be written. */
    const int gain = strstr(name, "/fbw/gain/") != NULL, recorder = strstr(name, "/fbw/recorder") != NULL;
    assert(!wd && !rvi && !wvi && !rvf && !wvf && !rb && !wb);
    if (gain) assert(writable && type == xplmType_Float && rf && wf && !ri && !wi && !rd && wr == rr);
    else if (recorder) assert(writable && type == xplmType_Int && ri && wi && !rf && !wf && !rd);
    else {
        assert(!writable && !wi && !wf && !wr);
        assert(type == xplmType_Int ? (ri && !rf && !rd) : (type == (xplmType_Float | xplmType_Double) && rf && rd && !ri));
    }
    assert(!XPLMFindDataRef(name));
    r = new_ref(name, type);
    r->get_i = ri; r->get_f = rf; r->get_d = rd; r->refcon = rr; r->set_i = wi; r->set_f = wf;
    return r;
}
void XPLMUnregisterDataAccessor(XPLMDataRef h) { MockRef *r = h; assert(r->registered); r->registered = 0; }
XPLMCommandRef XPLMCreateCommand(const char *name, const char *description)
{
    MockCommand *c;
    assert(description && *description && command_count < ARRAY_LEN(commands_mock));
    c = &commands_mock[command_count++];
    memset(c, 0, sizeof(*c));
    snprintf(c->name, sizeof(c->name), "%s", name);
    return c;
}
void XPLMRegisterCommandHandler(XPLMCommandRef h, XPLMCommandCallback_f cb, int before, void *refcon)
{ MockCommand *c = h; assert(before && !c->callback); c->callback = cb; c->refcon = refcon; }
void XPLMUnregisterCommandHandler(XPLMCommandRef h, XPLMCommandCallback_f cb, int before, void *refcon)
{ MockCommand *c = h; assert(before && c->callback == cb && c->refcon == refcon); c->callback = NULL; }
static char system_path[1024];   /* the recorder's folder */
void XPLMGetSystemPath(char *out) { snprintf(out, 512, "%s", system_path); }
static char debug_text[8192];
void XPLMDebugString(const char *s) { size_t n = strlen(debug_text); snprintf(debug_text + n, sizeof(debug_text) - n, "%s", s); }
static MockCommand *command(const char *name)
{
    int i;
    for (i = 0; i < command_count; ++i) if (!strcmp(commands_mock[i].name, name)) return &commands_mock[i];
    assert(!"command");
    return NULL;
}
static void press(const char *name, XPLMCommandPhase phase) { MockCommand *c = command(name); c->callback(c, phase, c->refcon); }

/* ---------------------------------------------------------------- plugin context stand-ins */
static int plugin_enabled = 1;
static A380XGuidanceState guidance;
static A380XGuidanceInputs guidance_inputs;
static struct { int own_pitch, own_roll, own_yaw; } fcu;
typedef struct { int air_valid, attitude_valid, radio_altitude_valid; float radio_altitude_value; } Side;
static struct { Side side[2]; } refs;
static struct { struct { int adr_valid, attitude_valid; } unit[3]; } adirs;
typedef struct { double ias, mach, alpha; } AdirsSample;
static AdirsSample adirs_sample[3];
static struct { int flap_handle_index; } pfd_aircraft;
static struct { int ready, alpha_floor, alpha_prot; } fctl_link;
static char afs_text[16384];
static void afs_log(const char *format, ...)
{
    size_t n = strlen(afs_text);
    va_list a;
    va_start(a, format);
    vsnprintf(afs_text + n, sizeof(afs_text) - n, format, a);
    va_end(a);
    n = strlen(afs_text);
    snprintf(afs_text + n, sizeof(afs_text) - n, "\n");
}

/* the flyPad's saved settings (a380x_efb.h) */
static const char *tiller_setting;
static unsigned settings_revision;
static int setting_reads;
const char *a380x_efb_setting(const char *key, const char *fallback)
{
    assert(!strcmp(key, "REALISTIC_TILLER_ENABLED"));
    ++setting_reads;
    return tiller_setting ? tiller_setting : fallback;
}
unsigned a380x_efb_settings_revision(void) { return settings_revision; }

/* A380XWasm's link (a380x_wasm_owns.inc in the plugin): down until test_wasm_steering */
#define A380X_WASM_OWNS_INC 1
#include "a380x_wasm_link.h"
static uint32_t wasm_mask;
static int wasm_gives;          /* A380XWasm clears its flight-control bit in this frame */
static double wasm_nose = 0.5, wasm_separate = -1, wasm_tiller = 9;
static int wasm_lvars, wasm_events;
static int wasm_owned(uint32_t bit) { return (wasm_mask & bit) != 0; }
static int wasm_gave(uint32_t bit) { return wasm_gives && bit == A380X_WASM_OWNS_FLIGHT_CONTROLS; }
static int wasm_link_up(void) { return wasm_mask != 0; }
static void wasm_send_lvar(const char *name, double value)
{
    assert(wasm_mask && !strcmp(name, "A32NX_REALISTIC_TILLER_ENABLED"));
    wasm_separate = value; ++wasm_lvars;
}
static void wasm_send_event(const char *name, uint32_t d0, uint32_t d1)
{
    assert(wasm_mask && !strcmp(name, "AXIS_STEERING_SET") && d1 == 0);
    wasm_tiller = -(int32_t)d0 / 16384.0; ++wasm_events;
}
static double wasm_get_lvar(const char *name, double fallback)
{
    return wasm_mask && !strcmp(name, "A32NX_NOSE_WHEEL_POSITION") ? wasm_nose : fallback;
}

/* A380XAFS's state wire (a380x_afs_link.inc in the plugin) */
#define A380X_AFS_LINK_INC 1
static A380XAfsStateWire afs_wire;
static int afs_up;
static int afsl_active(void) { return afs_up; }
static const A380XAfsStateWire *afsl_state(void) { return &afs_wire; }

/* the overhead's PRIM / SEC pushbuttons and failures (a380x_ovhd_lamps.inc in the plugin) */
#include "a380x_ovhd_lamps.h"
static A380XOvhdInputs ovhd_in;
/* the flyPad's line for the pilot */
#include "a380x_efb.h"
static int told; static char told_text[200];
void a380x_efb_tell(A380XEfbTell kind, const char *text) { assert(kind == A380X_EFB_NOTICE); ++told; snprintf(told_text, sizeof(told_text), "%s", text); }
#include "a380x_fctl.inc"

static int takeoff_power_mock, thrust_uneven_mock;

/* X-Plane's part of a frame, after the plugins. XP_SUM: an aircraft file without X-Plane's own Airbus law. XP_AIRBUS: with
 * it, as measured in 12.4.4: the artificial stability counts only in the air and not in direct law, and a sum written
 * by a plugin moves back to the yoke at 2 per second. XP_DEAF: takes written sums only. XP_DEAD: takes nothing. */
enum { XP_SUM, XP_AIRBUS, XP_DEAF, XP_DEAD };
static int xp_law;
static void xplane_step(double dt)
{
    static const char *const yoke[3] = {"sim/joystick/yoke_pitch_ratio", "sim/joystick/yoke_roll_ratio", "sim/joystick/yoke_heading_ratio"};
    static const char *const art[3] = {"sim/joystick/artstab_pitch_ratio", "sim/joystick/artstab_roll_ratio", "sim/joystick/artstab_heading_ratio"};
    static const char *const sum[3] = {"sim/joystick/FC_ptch", "sim/joystick/FC_roll", "sim/joystick/FC_hdng"};
    const int ground = ref("sim/flightmodel/failures/onground_any")->value != 0, direct = ref("sim/operation/failures/rel_airbus_direct")->value == 6;
    const int adds = xp_law == XP_SUM || (xp_law == XP_AIRBUS && !ground && !direct);
    int k;
    if (!(dt > 0)) return;
    for (k = 0; k < 3; ++k) {
        const double hand = ref(yoke[k])->value, extra = ref("sim/operation/override/override_artstab")->value ? ref(art[k])->value : 0;
        MockRef *s = ref(sum[k]);
        if (adds) s->value = a380x_fctl_rate(s->value, a380x_fctl_clamp(hand + extra, -1, 1), 2.0, dt);
        else if (xp_law == XP_DEAD) s->value = hand;
        else s->value = a380x_fctl_rate(s->value, hand, 2.0, dt);
    }
    ref("sim/flightmodel2/wing/elevator1_deg")->af[8] = ref("sim/flightmodel2/wing/elevator1_deg")->af[9] = (float)(-30 * ref(sum[0])->value);
    if (ref("sim/operation/override/override_wheel_steer")->value)
        memcpy(ref("sim/flightmodel2/gear/tire_steer_actual_deg")->af, ref("sim/flightmodel2/gear/tire_steer_command_deg")->af, 10 * sizeof(float));
}
static void tick_at(int frames, double sim_seconds)
{
    MockRef *clock = ref("sim/time/total_flight_time_sec");
    int i;
    for (i = 0; i < frames; ++i) {
        clock->value += sim_seconds;
        fctl_update(0.05f, takeoff_power_mock, thrust_uneven_mock);
        xplane_step(ref("sim/time/paused")->value ? 0 : sim_seconds);
    }
}
static double sum_of(int axis)      /* what X-Plane moves the surfaces by */
{ return ref(axis == 0 ? "sim/joystick/FC_ptch" : axis == 1 ? "sim/joystick/FC_roll" : "sim/joystick/FC_hdng")->value; }
static void tick(int frames) { tick_at(frames, 0.05); }
static float steer(int i) { return ref("sim/flightmodel2/gear/tire_steer_actual_deg")->af[i]; }
static int ovr(const char *what) { return (int)ref(what)->value; }
#define OVR_STEER "sim/operation/override/override_wheel_steer"
#define OVR_ART "sim/operation/override/override_artstab"

static void setup_sim(void)
{
    static const float x[5] = {0.0f, -6.17f, 6.17f, -2.63f, 2.63f}, z[5] = {-30.0f, 3.0f, 3.0f, 6.5f, 6.5f};
    int i;
    for (i = 0; i < 5; ++i) {
        ref("sim/aircraft/parts/acf_gear_xnodef")->af[i] = x[i];
        ref("sim/aircraft/parts/acf_gear_znodef")->af[i] = z[i];
        ref("sim/aircraft/parts/acf_gear_type")->ai[i] = i == 0 ? 3 : 5;
    }
    ref("sim/aircraft/controls/acf_hstb_trim_up")->value = 2.0;
    ref("sim/aircraft/controls/acf_hstb_trim_dn")->value = 12.0;
    ref("sim/aircraft/view/acf_Vno")->value = 340; ref("sim/aircraft/view/acf_Mmo")->value = 0.89;
    ref("sim/flightmodel/failures/onground_any")->value = 1;
    ref("sim/flightmodel/forces/g_nrml")->value = 1;
    guidance_inputs.powered = 1;
    refs.side[0].air_valid = refs.side[0].attitude_valid = refs.side[0].radio_altitude_valid = 1;
    refs.side[0].radio_altitude_value = 0;
    adirs.unit[0].adr_valid = adirs.unit[0].attitude_valid = 1;
    adirs_sample[0] = (AdirsSample){250, .45, 3};
}

static void test_registry_and_gears(void)
{
    int i;
    for (i = 0; i < FCTLD_COUNT; ++i) assert(ref(fctl_dataref_names[i]));
    for (i = 0; i < FCTLC_COUNT; ++i) assert(command(fctl_command_names[i]));
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/enabled")) == 1);
    assert(fctl.gears_known && fctl.nose == 0 && fctl.body_count == 2 && fctl.body[0] == 3 && fctl.body[1] == 4);
}

static void test_steering(void)
{
    ref("sim/flightmodel/position/groundspeed")->value = 10 / 1.9438444924;
    ref("sim/joystick/joy_mapped_axis_avail")->ai[37] = 1;
    ref("sim/joystick/joy_mapped_axis_value")->af[37] = 1.0f;
    tick(100);
    assert(ovr(OVR_STEER) == 1 && fctl.own_steer);
    assert(fabsf(steer(0) - 70.0f) < 1e-3f && fabsf(steer(3) + 15.0f) < 1e-3f && fabsf(steer(4) + 15.0f) < 1e-3f);
    assert(steer(1) == 0.0f && steer(2) == 0.0f);
    assert(fabsf(XPLMGetDataf(ref("a380x/xp12/steering/nose_deg")) - 70.0f) < 1e-3f);
    /* An engine fails on the take-off roll: the pedals steer 8° at every speed, with take-off power only. */
    ref("sim/joystick/joy_mapped_axis_value")->af[37] = 0; ref("sim/joystick/yoke_heading_ratio")->value = 1;
    ref("sim/flightmodel/position/groundspeed")->value = 145 / 1.9438444924;
    takeoff_power_mock = 1; tick(100);
    assert(steer(0) == 0);
    thrust_uneven_mock = 1; tick(20);
    assert(fabsf(steer(0) - 8.0f) < 1e-3f && steer(3) == 0);
    takeoff_power_mock = 0; tick(20);
    assert(steer(0) == 0);
    thrust_uneven_mock = 0; ref("sim/joystick/yoke_heading_ratio")->value = 0;
    ref("sim/flightmodel/position/groundspeed")->value = 10 / 1.9438444924;
    /* keyboard tiller, no hardware */
    ref("sim/joystick/joy_mapped_axis_avail")->ai[37] = 0;
    press("a380x/xp12/steering/tiller_left", xplm_CommandBegin); tick(20);
    assert(fctl.tiller_key_value < -0.99);                    /* 1.5/s to full */
    tick(140);                                                /* the nose gear slews at 20°/s */
    assert(fabsf(steer(0) + 70.0f) < 1e-3f && fabsf(steer(3) - 15.0f) < 1e-3f);
    press("a380x/xp12/steering/tiller_left", xplm_CommandEnd); tick(20);
    assert(fabs(fctl.tiller_key_value) < 1e-9);
    /* BetterPushback connected: stand down */
    {
        MockRef *bp = new_ref("bp/connected", xplmType_Int);
        bp->value = 1; tick(1);
        assert(ovr(OVR_STEER) == 0 && !fctl.own_steer);
        bp->value = 0; tick(1);
        assert(ovr(OVR_STEER) == 1 && fctl.own_steer);
    }
    /* another plugin owns the steering override: never taken over */
    fctl_release_steering(); ref(OVR_STEER)->value = 1; tick(5);
    assert(!fctl.own_steer);
    ref(OVR_STEER)->value = 0; tick(1);
    assert(fctl.own_steer);
    press("a380x/xp12/steering/toggle", xplm_CommandBegin); tick(1);
    assert(ovr(OVR_STEER) == 0 && !fctl.own_steer && strstr(afs_text, "steering"));
    press("a380x/xp12/steering/toggle", xplm_CommandBegin); tick(1);
    assert(fctl.own_steer);
}

/* Nose and body wheels after `frames`, which never move faster than the steering does. */
static void steer_to(int frames, double nose, double body)
{
    while (frames-- > 0) {
        float n = steer(0), b = steer(3);
        tick(1);
        assert(fabsf(steer(0) - n) <= 1.001f && fabsf(steer(3) - b) <= 0.251f && steer(4) == steer(3));
    }
    assert(fabs(steer(0) - nose) < 0.011 && fabs(steer(3) - body) < 0.011);
}

static void test_tiller_setting(void)
{
    MockRef *pedals = ref("sim/joystick/yoke_heading_ratio");
    int reads;
    ref("sim/joystick/joy_mapped_axis_avail")->ai[37] = 0;
    steer_to(100, 0, 0);
    pedals->value = 1;
    steer_to(100, 70, -15);                                   /* setting never saved: the pedals steer */
    reads = setting_reads;
    tiller_setting = "1"; tick(20);
    assert(setting_reads == reads && steer(0) == 70.0f);      /* looked up only when a setting changes */
    ++settings_revision;
    steer_to(100, 6, 0);
    assert(setting_reads == reads + 1 && fctl.separate_tiller && strstr(afs_text, "Nose wheel steering"));
    press("a380x/xp12/steering/tiller_right", xplm_CommandBegin);
    steer_to(100, 70, -15);                                   /* no axis: the commands are the tiller */
    press("a380x/xp12/steering/tiller_right", xplm_CommandEnd);
    steer_to(100, 6, 0);
    tiller_setting = "true"; ++settings_revision;
    steer_to(20, 6, 0);
    ref("sim/joystick/joy_mapped_axis_avail")->ai[37] = 1;
    ref("sim/joystick/joy_mapped_axis_value")->af[37] = -1.0f;
    steer_to(100, -64, 13.2);
    tiller_setting = "0"; ++settings_revision;
    steer_to(20, -64, 13.2);                                  /* an axis is assigned: the pedals steer 6 deg as before */
    ref("sim/joystick/joy_mapped_axis_avail")->ai[37] = 0;
    steer_to(200, 70, -15);
    tiller_setting = NULL; pedals->value = 0;
    steer_to(100, 0, 0);
}

static void test_pushback_tug(void)
{
    MockRef *pedals = ref("sim/joystick/yoke_heading_ratio"), *pin, *angle, *bp = ref("bp/connected");
    ref("sim/flightmodel/position/groundspeed")->value = 1;
    pedals->value = 1;
    steer_to(100, 70, -15);
    pin = new_ref("a380x/xp12/pushback/nw_strg_disc", xplmType_Int);
    angle = new_ref("a380x/xp12/pushback/steer_deg", xplmType_Float);
    steer_to(5, 70, -15);                                     /* no tug: the pedals steer */
    pin->value = 1;
    steer_to(72, 0, 0);                                       /* pin in: the wheels straighten on the tow bar */
    angle->value = -30;
    steer_to(40, -30, 0);
    press("a380x/xp12/steering/tiller_left", xplm_CommandBegin);
    steer_to(60, -30, 0);                                     /* neither tiller nor pedals steer */
    press("a380x/xp12/steering/tiller_left", xplm_CommandEnd);
    assert(fabsf(XPLMGetDataf(ref("a380x/xp12/steering/nose_deg")) + 30.0f) < 1e-3f && ovr(OVR_STEER) == 1);
    ref("sim/time/paused")->value = 1; angle->value = 10;
    steer_to(20, -30, 0);
    ref("sim/time/paused")->value = 0;
    steer_to(45, 10, 0);
    angle->value = 0; pin->value = 0;
    steer_to(110, 70, -15);                                   /* tug gone: back to the pedals */
    assert(!fctl.tug.active);
    /* the crew steers with X-Plane's own steering, or the aircraft is not powered: the tug steers all the same */
    pin->value = 1; angle->value = 20; pedals->value = 0;
    press("a380x/xp12/steering/toggle", xplm_CommandBegin);
    steer_to(80, 20, 0);
    assert(ovr(OVR_STEER) == 1);
    press("a380x/xp12/steering/toggle", xplm_CommandBegin);
    guidance_inputs.powered = 0;
    steer_to(20, 20, 0);
    assert(ovr(OVR_STEER) == 1 && fctl.out.law == A380X_FCTL_LAW_OFF);
    pin->value = 0;
    steer_to(30, 0, 0);
    assert(ovr(OVR_STEER) == 0);                              /* straight, then X-Plane's */
    guidance_inputs.powered = 1;
    /* BetterPushback takes over: ours lets go, and starts from the wheels it finds afterwards */
    pin->value = 1; angle->value = 40;
    steer_to(60, 40, 0);
    bp->value = 1; tick(1);
    assert(ovr(OVR_STEER) == 0 && !fctl.tug.active);
    ref("sim/flightmodel2/gear/tire_steer_actual_deg")->af[0] = -10;
    bp->value = 0;
    steer_to(60, 40, 0);
    /* never in flight, and not in a replay */
    ref("sim/flightmodel/failures/onground_any")->value = 0;
    steer_to(60, 0, 0);
    assert(!fctl.tug.active);
    ref("sim/flightmodel/failures/onground_any")->value = 1;
    steer_to(60, 40, 0);
    ref("sim/time/is_in_replay")->value = 1; tick(1);
    assert(ovr(OVR_STEER) == 0 && !fctl.tug.active);
    ref("sim/time/is_in_replay")->value = 0;
    angle->value = NAN;                                       /* a bad angle is none */
    steer_to(60, 0, 0);
    pin->value = 0; angle->value = 0; tick(2);
    assert(!fctl.tug.active && ovr(OVR_STEER) == 1);
}

/* A380XWasm owns the steering: the wheels follow FlyByWire's, the setting and the tiller reach it, and the tug comes first. */
static void test_wasm_steering(void)
{
    MockRef *pin = ref("a380x/xp12/pushback/nw_strg_disc"), *angle = ref("a380x/xp12/pushback/steer_deg");
    ref("sim/joystick/yoke_heading_ratio")->value = 1;
    tiller_setting = "1"; ++settings_revision;
    tick(2);
    assert(wasm_lvars == 0 && wasm_events == 0);
    wasm_mask = A380X_WASM_OWNS_STEERING;
    tick(5);
    assert(wasm_lvars == 1 && wasm_separate == 1 && wasm_events == 1 && wasm_tiller == 0);
    tiller_setting = "0"; ++settings_revision; tick(5);
    assert(wasm_lvars == 2 && wasm_separate == 0);
    press("a380x/xp12/steering/tiller_right", xplm_CommandBegin); tick(20);
    assert(wasm_tiller == 1);
    press("a380x/xp12/steering/tiller_right", xplm_CommandEnd); tick(20);
    assert(wasm_tiller == 0 && wasm_lvars == 2);
    wasm_nose = 0.75; tick(1);
    assert(fabsf(steer(0) - 35.0f) < 1e-3f && fabsf(steer(3) + 4.5f) < 1e-3f);
    pin->value = 1;
    steer_to(40, 0, 0);
    angle->value = -12;
    steer_to(15, -12, 0);
    pin->value = 0; angle->value = 0;
    steer_to(60, 35, -4.5);
    assert(!fctl.tug.active);
    wasm_mask = 0; tick(1);
    wasm_mask = A380X_WASM_OWNS_STEERING; tick(1);            /* A380XWasm was restarted: it is told again */
    assert(wasm_lvars == 3 && wasm_separate == 0);
    /* As the aircraft has it (config.json "owns" without steering): FlyByWire's modules run, this law steers. Full pedal on
     * the runway stays small, and the angle FlyByWire keeps after a pushback (-2.8 deg) reaches no wheel. */
    wasm_mask = 0x11f2u; assert(!(wasm_mask & A380X_WASM_OWNS_STEERING) && (wasm_mask & A380X_WASM_OWNS_HYDRAULICS));
    wasm_nose = 0.48;
    {
        static const double kt[] = {60, 80, 100}, most[] = {4.7, 3.4, 2.1}; int k;
        for (k = 0; k < 3; ++k) {
            ref("sim/flightmodel/position/groundspeed")->value = kt[k] / 1.9438444924; tick(100);
            printf("   full pedal at %.0f kt with FlyByWire's modules: nose wheel %.2f deg\n", kt[k], steer(0));
            assert(steer(0) > 0.5 && steer(0) <= most[k] && steer(3) == 0);
        }
        ref("sim/joystick/yoke_heading_ratio")->value = 0; tick(100);
        assert(fabsf(steer(0)) < 1e-3f);
        ref("sim/flightmodel/position/groundspeed")->value = 10 / 1.9438444924; tick(20);
        assert(fabsf(steer(0)) < 1e-3f && wasm_lvars == 3);
    }
    wasm_mask = 0; tiller_setting = NULL; ++settings_revision;
    tick(100);
}

static void test_flight_law_channel(void)
{
    /* ground mode: the artstab channel is owned but carries no correction */
    tick(2);
    assert(fctl.way == FCTL_WAY_ARTSTAB && fctl.way_proved && strstr(afs_text, "follow the law's orders"));
    assert(ovr(OVR_ART) == 1 && XPLMGetDataf(ref("sim/joystick/artstab_pitch_ratio")) == 0.0f);
    /* airborne, 250 kt: the law corrects the pilot's stick through artstab */
    ref("sim/flightmodel/failures/onground_any")->value = 0;
    ref("sim/flightmodel/position/indicated_airspeed")->value = 250;
    ref("sim/flightmodel/position/true_airspeed")->value = 250 / 1.9438444924;
    ref("sim/flightmodel/position/groundspeed")->value = 250 / 1.9438444924;
    refs.side[0].radio_altitude_value = 5000;
    ref("sim/joystick/yoke_pitch_ratio")->value = 0.5;
    tick(150);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/mode")) == A380X_FCTL_FLIGHT && XPLMGetDatai(ref("a380x/xp12/fbw/normal_law")) == 1);
    assert(fctl.out.flying && fctl.out.nz_cmd > 1.2 && fabsf(XPLMGetDataf(ref("sim/joystick/artstab_pitch_ratio"))) > 0.02f);
    assert(fabs(fctl.out.pitch - (0.5 + XPLMGetDataf(ref("sim/joystick/artstab_pitch_ratio")))) < 1e-6);
    assert(fabs(sum_of(0) - fctl.out.pitch) < 1e-6 && fabs(sum_of(1) - fctl.out.roll) < 1e-6 && fabs(sum_of(2) - fctl.out.yaw) < 1e-6);
    assert(fabs(sum_of(0) - 0.5) > 0.02 && ref("sim/operation/failures/rel_airbus_direct")->writes == 0);
    assert(steer(0) == 0.0f);                                   /* nose wheel centred in flight */
    /* the AP flies: no pitch/roll correction */
    guidance.ap1 = 1; fcu.own_pitch = fcu.own_roll = 1; guidance.pitch_servo = 0.1;
    tick(1);
    assert(XPLMGetDataf(ref("sim/joystick/artstab_pitch_ratio")) == 0.0f && XPLMGetDataf(ref("sim/joystick/artstab_roll_ratio")) == 0.0f);
    guidance.ap1 = 0; fcu.own_pitch = fcu.own_roll = 0;
    ref("sim/joystick/yoke_pitch_ratio")->value = 0;
    /* auto-trim: nose-up elevator unloads into nose-up trim within the 2° up range */
    {
        float before = XPLMGetDataf(ref("sim/cockpit2/controls/elevator_trim"));
        tick(1); fctl.core.fly.de_trim = 3.0; tick(1);
        assert(XPLMGetDatai(ref("a380x/xp12/fbw/auto_trim")) == 1);
        assert(XPLMGetDataf(ref("sim/cockpit2/controls/elevator_trim")) > before);
    }
    /* high AoA: protection and the A.FLOOR link */
    ref("sim/flightmodel/position/indicated_airspeed")->value = 150;
    ref("sim/flightmodel/misc/machno")->value = 0.25;
    ref("sim/flightmodel/position/alpha")->value = ref("sim/flightmodel/position/theta")->value=ref("sim/flightmodel/position/true_theta")->value = 13;
    tick(60);
    assert(fctl_link.ready && fctl_link.alpha_floor && fctl_link.alpha_prot);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/protections")) & A380X_FCTL_PROT_ALPHA);
    assert(strstr(afs_text, "angle-of-attack"));
    ref("sim/flightmodel/position/alpha")->value = ref("sim/flightmodel/position/theta")->value=ref("sim/flightmodel/position/true_theta")->value = 3;
    ref("sim/flightmodel/position/indicated_airspeed")->value = 250;
    ref("sim/joystick/yoke_pitch_ratio")->value = -0.8; tick(5);
    ref("sim/joystick/yoke_pitch_ratio")->value = 0; tick(20);
    assert(!fctl_link.alpha_prot);
    /* IR lost: direct law, channel released */
    adirs.unit[0].attitude_valid = 0; tick(1);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/law")) == A380X_FCTL_LAW_DIRECT && ovr(OVR_ART) == 0
           && XPLMGetDatai(ref("a380x/xp12/fbw/normal_law")) == 0);
    adirs.unit[0].attitude_valid = 1; tick(1);
    assert(ovr(OVR_ART) == 1);
    /* PRIM 1 and 2 lost: PRIM 3 flies on; all three (failed or OFF): direct law; the SECs too: no law at all */
    ovhd_in.fault[A380X_OVHD_PB_PRIM1] = 1; ovhd_in.pb[A380X_OVHD_PB_PRIM1 + 1] = 0; tick(1);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/law")) == A380X_FCTL_LAW_NORMAL);
    ovhd_in.fault[A380X_OVHD_PB_PRIM1 + 2] = 1; tick(1);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/law")) == A380X_FCTL_LAW_DIRECT && ovr(OVR_ART) == 0);
    memset(&ovhd_in.fault[A380X_OVHD_PB_SEC1], 1, 3); tick(1);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/law")) == A380X_FCTL_LAW_OFF);
    memset(ovhd_in.fault, 0, sizeof(ovhd_in.fault)); memset(ovhd_in.pb, 1, sizeof(ovhd_in.pb)); tick(1);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/law")) == A380X_FCTL_LAW_NORMAL && ovr(OVR_ART) == 1);
    /* on the RAT (DC ESS alone) PRIM 1 and SEC 1 fly on; with PRIM 1 OFF too there is no PRIM left; no bus at all: no law */
    a380x_power.available = 1; a380x_power.bus = A380X_ELN_BIT(A380X_ELN_DC_ESS); tick(1);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/law")) == A380X_FCTL_LAW_NORMAL && ovr(OVR_ART) == 1);
    ovhd_in.pb[A380X_OVHD_PB_PRIM1] = 0; tick(1);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/law")) == A380X_FCTL_LAW_DIRECT);
    ovhd_in.pb[A380X_OVHD_PB_PRIM1] = 1; a380x_power.bus = 0; tick(1);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/law")) == A380X_FCTL_LAW_OFF);
    memset(&a380x_power, 0, sizeof(a380x_power)); tick(1);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/law")) == A380X_FCTL_LAW_NORMAL && ovr(OVR_ART) == 1);
    /* a foreign artstab owner is never overridden */
    fctl_release_artstab(); ref(OVR_ART)->value = 1; tick(3);
    assert(!fctl.own_artstab);
    ref(OVR_ART)->value = 0; tick(1);
    assert(fctl.own_artstab);
    /* crew toggle */
    press("a380x/xp12/fbw/toggle", xplm_CommandBegin); tick(1);
    assert(ovr(OVR_ART) == 0 && XPLMGetDatai(ref("a380x/xp12/fbw/law")) == A380X_FCTL_LAW_OFF);
    press("a380x/xp12/fbw/toggle", xplm_CommandBegin); tick(1);
    assert(ovr(OVR_ART) == 1);
}

static void test_independent_adirs(void)
{
    int mask, j;
    float trim;
    fctl_plane_loaded();
    ref("sim/flightmodel/failures/onground_any")->value = 0;
    refs.side[0].air_valid = refs.side[1].air_valid = 0;
    refs.side[0].attitude_valid = refs.side[1].attitude_valid = 0;
    ref("sim/flightmodel/position/indicated_airspeed")->value = 250;
    ref("sim/flightmodel/misc/machno")->value = .36;
    ref("sim/flightmodel/position/alpha")->value = 3;
    adirs.unit[0].attitude_valid = 1;
    for (j = 0; j < 3; ++j)
        adirs_sample[j] = (AdirsSample){250 + 15*j, .43 + .02*j, 4.0 + j};
    for (mask = 1; mask <= 7; ++mask) {
        for (j = 0; j < 3; ++j) adirs.unit[j].adr_valid = (mask >> j) & 1;
        tick(1);
        assert(fctl.out.law == A380X_FCTL_LAW_NORMAL && fctl.own_artstab);
        j = (mask & 1) ? 0 : (mask & 2) ? 1 : 2;
        assert(fctl.in.ias_kt == 250 + 15*j && fctl.in.alpha_deg == (j ? 4.0+j : 3.0));
        assert(fabs(fctl.in.mach - (j ? adirs_sample[j].mach : .36)) < 1e-6);
    }
    /* ADR1 wired invalid and ADR2 stale: only the coherent ADR3 tuple is usable. */
    adirs.unit[0].adr_valid = 0; adirs_sample[1].alpha = NAN;
    tick(1);
    assert(fctl.out.law == A380X_FCTL_LAW_NORMAL && fctl.in.ias_kt == 280);
    adirs_sample[2].alpha = 14; adirs_sample[2].ias = 160; adirs_sample[2].mach = .36;
    tick(120);
    assert(fctl_link.alpha_prot && fctl_link.alpha_floor);
    /* Even two valid PFD flags cannot create an independent PRIM source. */
    refs.side[0].air_valid = refs.side[1].air_valid = 1;
    adirs.unit[2].adr_valid = 0;
    trim = XPLMGetDataf(ref("sim/cockpit2/controls/elevator_trim"));
    tick(4);
    assert(fctl.out.law == A380X_FCTL_LAW_DIRECT && !fctl.own_artstab);
    assert(!fctl_link.alpha_prot && !fctl_link.alpha_floor && !fctl.out.protections && !fctl.out.auto_trim);
    assert(XPLMGetDataf(ref("sim/cockpit2/controls/elevator_trim")) == trim);
    adirs_sample[2].alpha = 4;
    adirs.unit[2].adr_valid = 1; adirs.unit[0].attitude_valid = 0;
    tick(1);
    assert(fctl.out.law == A380X_FCTL_LAW_DIRECT && !fctl.own_artstab);
    adirs.unit[2].attitude_valid = 1; tick(1);
    assert(fctl.out.law == A380X_FCTL_LAW_NORMAL && fctl.own_artstab);
    printf("ADIRS source tests: all seven nonempty ADR masks, stale-source fallback, Direct, protections and recovery passed.\n");
    adirs.unit[1].adr_valid = adirs.unit[2].adr_valid = adirs.unit[2].attitude_valid = 0;
    setup_sim();
}

static void test_rotation_channel(void)
{
    const char *wow = "sim/flightmodel/failures/onground_any";
    const char *ias = "sim/flightmodel/position/indicated_airspeed";
    const char *groundspeed = "sim/flightmodel/position/groundspeed";
    const char *stick = "sim/joystick/yoke_pitch_ratio";
    const char *art = "sim/joystick/artstab_pitch_ratio";
    const char *legacy = "sim/joystick/FC_ptch";
    const char *legacy_right = "sim/joystick/FC_ptch_rgt";
    const char *fo = "sim/joystick/yoke_pitch_ratio_copilot";
    const char *surfaces = "sim/operation/override/override_control_surfaces";
    const char *flightcontrol = "sim/operation/override/override_flightcontrol";
    double last_pitch;

    fctl_plane_loaded();
    ref(wow)->value = 1;
    ref(ias)->value = 145;
    ref(groundspeed)->value = 75;
    ref(stick)->value = 0;
    tick(1);

    takeoff_power_mock = 1; ref(stick)->value = 0.68;
    tick(15);
    assert(fctl.out.rotation_active && fctl.out.q_cmd > 0.5);
    assert(fabs(ref(art)->value - (fctl.out.pitch - .68)) < 1e-6 && ref(legacy)->writes == 0 && ref(legacy_right)->writes == 0);
    assert(fabs(sum_of(0) - fctl.out.pitch) < 1e-6);
    assert(strstr(afs_text, "takeoff rotation pitch-rate law ACTIVE"));
    last_pitch = fctl.out.pitch;
    ref("sim/flightmodel2/wing/elevator1_deg")->af[8] = ref("sim/flightmodel2/wing/elevator1_deg")->af[9] = (float)(-30 * last_pitch);
    ref(wow)->value = 0; tick(1);
    /* Lift-off: the flight law starts from the order the controls have. */
    assert(!fctl.out.rotation_active && fctl.out.flying && fctl.core.blend == 1);
    assert(fabs(fctl.out.pitch - last_pitch) < .12);
    assert(fabs(ref(art)->value - (fctl.out.pitch - ref(stick)->value)) < 1e-6);
    tick(60);
    assert(!fctl.own_xp_fbw && ref(legacy)->writes == 0 && ref(legacy_right)->writes == 0 && fctl.way == FCTL_WAY_ARTSTAB);

    fctl_plane_loaded(); ref(wow)->value = 1;
    tick(3); assert(fctl.out.rotation_active);
    takeoff_power_mock = 0; tick(1);
    assert(!fctl.out.rotation_active && XPLMGetDataf(ref(art)) == 0);
    assert(strstr(afs_text, "takeoff rotation pitch-rate law EXIT"));

    fctl_release_artstab();
    ref(OVR_ART)->value = 1; takeoff_power_mock = 1; tick(1);
    assert(!fctl.out.rotation_active && !fctl.own_artstab);
    ref(OVR_ART)->value = 0;
    ref(fo)->value = .2; tick(3);
    assert(!fctl.out.rotation_active && ref(art)->value == 0);
    ref(fo)->value = 0; ref(surfaces)->value = 1; tick(3);
    assert(!fctl.out.rotation_active && ref(art)->value == 0);
    ref(surfaces)->value = 0; ref(flightcontrol)->value = 1; tick(3);
    assert(!fctl.out.rotation_active && ref(art)->value == 0);
    ref(flightcontrol)->value = 0; tick(3);
    assert(fctl.out.rotation_active && ref(art)->value != 0);
    guidance.ap1 = fcu.own_pitch = 1; tick(2);
    assert(!fctl.out.rotation_active && ref(art)->value == 0 && ref(legacy)->writes == 0);
    guidance.ap1 = fcu.own_pitch = 0;
    takeoff_power_mock = 0; ref(stick)->value = 0;
    fctl_plane_loaded(); tick(1);
}

static void test_rotation_clock(void)
{
    const char *wow = "sim/flightmodel/failures/onground_any";
    const char *stick = "sim/joystick/yoke_pitch_ratio";
    MockRef *clock = ref("sim/time/total_flight_time_sec");
    double start, pitch;

    fctl_plane_loaded();
    ref(wow)->value = 1;
    ref("sim/flightmodel/position/indicated_airspeed")->value = 145;
    ref("sim/flightmodel/position/groundspeed")->value = 75;
    ref("sim/flightmodel/position/Q")->value = 0;
    tick(1);
    ref(stick)->value = 0.68;
    takeoff_power_mock = 1;
    tick_at(1, 0.01);
    assert(fctl.out.rotation_active);
    start = fctl.out.q_cmd;
    tick_at(5, 0.01);
    assert(fabs(fctl.out.q_cmd - start - a380x_fctl_tuning.rotation.response.acceleration_deg_s2 * 0.05) < .01);

    start = fctl.out.q_cmd;
    pitch = fctl.out.pitch;
    tick_at(5, 0);
    assert(fctl.out.q_cmd == start && fctl.out.pitch == pitch);
    clock->value = 0;
    tick_at(1, 0);
    assert(fctl.out.q_cmd == start);
    tick_at(1, 0.01);
    assert(fctl.out.q_cmd > start && fctl.out.q_cmd - start <=
           a380x_fctl_tuning.rotation.response.acceleration_deg_s2 * .0101);
    takeoff_power_mock = 0;
    ref(stick)->value = 0;
    fctl_plane_loaded();
    tick(1);
}

/* sixteen times faster at so many frames a second: the law works in every frame, also when a frame holds more than a second of flight */
static void test_fast_time(void)
{
    static const double flown[] = {.27, .8, 1.07, 1.3, 1.6};
    MockRef *clock = ref("sim/time/total_flight_time_sec");
    unsigned k; int i;
    for (k = 0; k < sizeof flown / sizeof flown[0]; ++k) {
        fctl_plane_loaded(); tick(20); told = 0;
        for (i = 0; i < 60; ++i) {
            clock->value += flown[k];
            fctl_update((float)(flown[k] / 16), 0, 0);
            assert(fctl.in.dt > 0.2 && fctl.in.dt <= 0.25);
        }
        assert(told == (flown[k] > A380X_MOTION_LONGEST));                              /* once, and only when it is too much */
        for (i = 0; i < 60; ++i) { clock->value += .05; fctl_update(.05f, 0, 0); }        /* normal time again */
        for (i = 0; i < 60; ++i) { clock->value += flown[k]; fctl_update((float)(flown[k] / 16), 0, 0); }
        assert(told == 2 * (flown[k] > A380X_MOTION_LONGEST));                          /* said again at the next time */
    }
    assert(strstr(told_text, "Time runs too fast"));
    fctl_plane_loaded(); tick(1);
}
static void test_tail_scene_channel(void)
{
    MockRef *contacts = ref("sim/flightmodel2/gear/on_ground");
    MockRef *wow = ref("sim/flightmodel/failures/onground_any");
    MockRef *stick = ref("sim/joystick/yoke_pitch_ratio");
    MockRef *alt = ref("sim/flightmodel/position/local_y");
    int queries;
    assert(probe_creates == 1 && probe_destroys == 0);
    fctl_plane_loaded();
    assert(fctl.main_gear_count == 4);
    takeoff_power_mock = 1; wow->value = 1;
    ref("sim/flightmodel/position/indicated_airspeed")->value = 145;
    ref("sim/flightmodel/position/groundspeed")->value = 75;
    ref("sim/flightmodel/position/theta")->value=ref("sim/flightmodel/position/true_theta")->value = 6;
    contacts->ai[0] = contacts->ai[3] = 1;
    alt->value = 6.70;
    stick->value = .88;
    tick(2);
    assert(fctl.tail_history && !fctl.in.tail_geometry_valid && !fctl.out.rotation_tail_limited);
    contacts->ai[0] = 0;
    contact_reads=0;
    tick(1);
    assert(contact_reads==1 && fctl.in.main_on_ground && !fctl.in.nose_on_ground);
    assert(fctl.in.tail_geometry_valid && fctl.in.tail_clearance_m > 1.8 &&
           !fctl.out.rotation_tail_limited && fctl.out.rotation_active);
    alt->value = 6.40; tick(1);
    assert(fctl.in.tail_geometry_valid && fctl.in.tail_closing_m_s > 0);
    alt->value = 6.00; tick(9);
    assert(fctl.in.tail_geometry_valid && fctl.in.tail_clearance_m < 1.4 && fctl.out.rotation_tail_limited);
    assert(fabs(fctl.in.tail_closing_m_s) < 2);
    /* Invalid terrain never becomes a zero height or a hard cut. */
    for (probe_fault = 1; probe_fault <= 3; ++probe_fault) {
        tick(1);
        assert(!fctl.in.tail_geometry_valid && !fctl.out.rotation_tail_limited && fctl.out.rotation_active);
    }
    probe_fault = 0; tick(1);
    assert(!fctl.in.tail_geometry_valid);
    tick(1);
    assert(fctl.in.tail_geometry_valid && fctl.out.rotation_tail_limited);
    ref("sim/flightmodel/position/local_x")->value += 3000;
    tick(1);
    assert(!fctl.in.tail_geometry_valid);
    tick(1);
    assert(fctl.in.tail_geometry_valid);
    queries = probe_queries;
    tick_at(1,0);
    assert(probe_queries == queries && !fctl.in.tail_geometry_valid);
    contacts->ai[3] = 0;
    tick(1);
    assert(probe_queries == queries && !fctl.in.tail_geometry_valid);
    wow->value=0;
    tick(1);
    assert(!fctl.out.rotation_tail_limited);
    wow->value=1; takeoff_power_mock=0; stick->value=0;
    fctl_plane_loaded(); tick(1);
    puts("Tail terrain adapter: supported load, complete dry query, closure, pitch derate, invalid terrain, teleport, pause and liftoff passed.");
}

static void test_flare_contact_channel(void)
{
    MockRef *wow = ref("sim/flightmodel/failures/onground_any");
    MockRef *gears = ref("sim/flightmodel2/gear/on_ground");
    fctl_plane_loaded();
    wow->value = 0;
    ref("sim/flightmodel/position/local_vy")->value = -400 / 196.8504;
    refs.side[0].radio_altitude_value = 90;
    tick(240);
    assert(fctl.out.mode == A380X_FCTL_FLARE && fctl.in.gear_contacts_valid);
    wow->value = gears->ai[3] = 1;
    tick(20);
    assert(fctl.in.gear_contacts_valid && fctl.in.main_on_ground && !fctl.in.nose_on_ground);
    assert(fctl.out.mode == A380X_FCTL_FLARE && !fctl.out.auto_trim && !fctl.out.rotation_active);
    gears->ai[0] = 1;
    tick(2);
    assert(fctl.out.mode == A380X_FCTL_FLARE && fctl.in.nose_on_ground);
    tick(1);
    assert(fctl.out.mode == A380X_FCTL_GROUND && fctl.core.blend > .9);
    gears->ai[0] = gears->ai[3] = 0;
    refs.side[0].radio_altitude_value = 0;
    puts("Flare adapter: main-only capture and confirmed nose-gear handoff passed.");
}

/* An aircraft file, with or without X-Plane's own Airbus law. */
static void aircraft_file(int airbus)
{
    FILE *f;
    snprintf(acf_path, sizeof(acf_path), "%stest_fctl_adapter.acf", system_path);
    f = fopen(acf_path, "w"); assert(f);
    fprintf(f, "I\n1200 Version\nACF\n\nPROPERTIES_BEGIN\nP acf/_airbus_AAA 7\nP acf/_airbus_FBW %d\nP acf/_auto_trim_EQ %d\n", airbus, airbus != 0);
    fclose(f);
}

/* Pedals in flight: sideslip. An aircraft file with X-Plane's own Airbus law: that law rests for exactly as long as ours
 * flies, and the orders go into the sums. */
static void test_yaw_and_stock_law(void)
{
    MockRef *beta=ref("sim/flightmodel/position/beta"), *pedal=ref("sim/joystick/yoke_heading_ratio");
    MockRef *correction=ref("sim/joystick/artstab_heading_ratio"), *surface=ref("sim/operation/override/override_control_surfaces");
    MockRef *wow=ref("sim/flightmodel/failures/onground_any");
    MockRef *direct=ref("sim/operation/failures/rel_airbus_direct"), *xp_trim=ref("sim/aircraft/overflow/acf_auto_trimEQ");
    aircraft_file(0); fctl_plane_loaded();
    wow->value=0; ref("sim/flightmodel/position/indicated_airspeed")->value=260;
    direct->value=0; direct->writes=0; xp_trim->value=1; pedal->value=.18; beta->value=0;
    tick(110);
    assert(!fctl.file_law && !fctl.own_xp_fbw && direct->writes==0 && xp_trim->value==1);
    assert(fctl.out.beta_active && fctl.out.beta_cmd>.8 && fabs(correction->value-(fctl.out.yaw-pedal->value))<1e-6);
    assert(fabs(sum_of(2)-fctl.out.yaw)<1e-6);
    afs_text[0]=0; aircraft_file(2); xp_law=XP_AIRBUS; fctl_plane_loaded();
    assert(fctl.file_law && fctl.way==FCTL_WAY_SUMS && strstr(afs_text,"update the aircraft"));
    tick(110);
    assert(fctl.own_xp_fbw && direct->value==6 && xp_trim->value==0 && correction->value==0);
    assert(fctl.way==FCTL_WAY_SUMS && fctl.way_proved);
    assert(fctl.out.beta_active && fctl.out.beta_cmd>.8 && fabs(sum_of(2)-fctl.out.yaw)<1e-3);
    assert(fabs(sum_of(0)-fctl.out.pitch)<1e-3 && fabs(sum_of(1)-fctl.out.roll)<1e-3);
    xp_trim->value=1; direct->value=0; tick(1);             /* something put them back: held again */
    assert(direct->value==6 && xp_trim->value==0);
    {
        double before=fctl.out.yaw;
        beta->value=4; tick(60);
        assert(fctl.out.beta_active && fctl.out.yaw<before-.05);
    }
    {   /* the law is told where the rudder stands; without that it takes its last order */
        float *rudder=ref("sim/flightmodel2/wing/rudder1_deg")->af;
        rudder[10]=rudder[11]=7; tick(1);
        assert(fctl.in.rudder_deg==7);
        rudder[10]=NAN; tick(1);
        assert(isfinite(fctl.in.rudder_deg) && fctl.in.rudder_deg!=7 && isfinite(fctl.out.yaw));
        rudder[10]=rudder[11]=0; tick(1);
    }
    fcu.own_yaw=1; tick(1);
    assert(!fctl.out.beta_active && correction->value==0);
    fcu.own_yaw=0; tick(1);
    assert(fctl.out.beta_active);
    surface->value=1; tick(1);                              /* another add-on moves the surfaces */
    assert(!fctl.out.beta_active && !XPLMGetDatai(ref("a380x/xp12/fbw/afs_orders")));
    surface->value=0; fctl_release_artstab(); ref(OVR_ART)->value=1; tick(1);
    assert(!fctl.out.beta_active && !fctl.own_artstab && !fctl.own_xp_fbw && direct->value==0 && xp_trim->value==1);
    ref(OVR_ART)->value=0; tick(1);
    assert(fctl.own_xp_fbw && XPLMGetDatai(ref("a380x/xp12/fbw/afs_orders")));
    wow->value=1; pedal->value=beta->value=0; tick(60);     /* on the ground X-Plane's own law is back */
    assert(!fctl.own_xp_fbw && direct->value==0 && xp_trim->value==1);
    remove(acf_path); acf_path[0]=0; xp_law=XP_SUM; xp_trim->value=0; fctl_plane_loaded(); tick(60);
    puts("Yaw adapter: sideslip order, AP, foreign owners, an old aircraft file with X-Plane's own law passed.");
}

/* X-Plane has to follow the orders. When it does not, the law notices it by itself, parked or in the air. */
static void test_ways(void)
{
    MockRef *wow=ref("sim/flightmodel/failures/onground_any"), *nose=ref("sim/joystick/yoke_pitch_ratio");
    MockRef *gs=ref("sim/flightmodel/position/groundspeed"), *art=ref("sim/joystick/artstab_pitch_ratio");
    double most=0; int i, seen=0;
    /* parked: a small order for a moment, two seconds after the law has come on, once */
    wow->value=1; gs->value=0; nose->value=0; xp_law=XP_SUM; afs_text[0]=0; fctl_plane_loaded();
    for (i=0; i<200; ++i) { tick(1); most=fmax(most,fabs(sum_of(0))); seen+=sum_of(0)!=0; if (i<38) assert(sum_of(0)==0); }
    assert(fctl.way_proved && fctl.way==FCTL_WAY_ARTSTAB && most<.0401 && most>.039 && seen<8 && art->value==0);
    assert(strstr(afs_text,"follow the law's orders") && !strstr(afs_text,"NOT"));
    /* rolling: no test order */
    gs->value=10/1.9438444924; fctl_plane_loaded();
    for (i=0; i<200; ++i) { tick(1); assert(art->value==0); }
    assert(!fctl.way_proved);
    /* the artificial stability is ignored: found out before the take-off */
    gs->value=0; xp_law=XP_DEAF; afs_text[0]=0; fctl_plane_loaded(); tick(120);
    assert(fctl.way==FCTL_WAY_SUMS && fctl.way_proved && strstr(afs_text,"trying the flight-control sums"));
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/afs_orders"))==1);
    /* the same in the air: within a second the orders arrive another way */
    wow->value=0; ref("sim/flightmodel/position/indicated_airspeed")->value=250; nose->value=.15; fctl_plane_loaded();
    tick(20);
    assert(fctl.way==FCTL_WAY_SUMS && fctl.out.flying && fabs(fctl.out.pitch-.15)>.03 && fctl.out.pitch<.89 && fabs(sum_of(0)-fctl.out.pitch)<1e-3 && art->value==0);
    /* nothing works: direct law, no autopilot, everything given back; a new aircraft starts afresh */
    xp_law=XP_DEAD; afs_text[0]=0; fctl_plane_loaded(); tick(60);
    assert(fctl.way==FCTL_WAY_NONE && fctl.out.law==A380X_FCTL_LAW_DIRECT && ovr(OVR_ART)==0 && strstr(afs_text,"DIRECT LAW, no autopilot"));
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/afs_orders"))==0 && XPLMGetDatai(ref("a380x/xp12/fbw/normal_law"))==0);
    tick(572); assert(fctl.way!=FCTL_WAY_NONE && strstr(afs_text,"again"));      /* after 30 s once more, in vain ... */
    tick(60); assert(fctl.way==FCTL_WAY_NONE);
    xp_law=XP_SUM; tick(1100); assert(fctl.way==FCTL_WAY_NONE);
    tick(120); assert(fctl.way==FCTL_WAY_ARTSTAB && fctl.way_proved && fctl.out.law==A380X_FCTL_LAW_NORMAL);  /* ... and after a minute with success */
    fctl_plane_loaded(); tick(30);
    assert(fctl.way==FCTL_WAY_ARTSTAB && fctl.way_proved && fctl.out.law==A380X_FCTL_LAW_NORMAL && fabs(sum_of(0)-fctl.out.pitch)<1e-6);
    /* a stick that is thrown about does not look like a deaf X-Plane */
    for (i=0; i<200; ++i) { nose->value=(i&1)?-.9:.9; tick(1); }
    assert(fctl.way==FCTL_WAY_ARTSTAB);
    /* nor a lively roll stick, +-0.4 at 1.5 Hz: the controls move at 2 per second and are always on their way */
    nose->value=0; for (i=0; i<300; ++i) { ref("sim/joystick/yoke_roll_ratio")->value=.4*sin(6.2832*1.5*i/30.); tick_at(1,1/30.); }
    printf("   lively roll stick: way %d (0 = artificial stability), miss time %.2f s\n", fctl.way, fctl.miss_s);
    assert(fctl.way==FCTL_WAY_ARTSTAB); ref("sim/joystick/yoke_roll_ratio")->value=0; tick(60);
    /* nor one that is moved steadily against a small order, for as long as it lasts */
    for (i=0, fctl.miss_s=0; i<60; ++i) {
        fctl.held[0]=1-i/30.; fctl.asked[0]=fctl.held[0]-.05; fctl.held[1]=fctl.asked[1]=0; fctl.asked_valid=1; fctl.asked_dt=.05; fctl.was[0]=fctl.put[0]=ref("sim/joystick/FC_ptch")->value;
        nose->value=1-(i+1)/30.; ref("sim/joystick/FC_ptch")->value=a380x_fctl_clamp(nose->value-.05,-1,1);
        fctl_check_way(.05);
    }
    for (i=0; i<60; ++i) {
        fctl.held[0]=1-i/30.; fctl.asked[0]=a380x_fctl_clamp(fctl.held[0]+.05,-1,1); fctl.held[1]=fctl.asked[1]=0; fctl.asked_valid=1; fctl.asked_dt=.05; fctl.was[0]=fctl.put[0]=ref("sim/joystick/FC_ptch")->value;
        nose->value=1-(i+1)/30.; ref("sim/joystick/FC_ptch")->value=a380x_fctl_clamp(nose->value+.05,-1,1);
        fctl_check_way(.05);
    }
    assert(fctl.way==FCTL_WAY_ARTSTAB && fctl.miss_s==0);
    /* once seen to work, one second without an answer changes nothing */
    fctl.way_proved=1; nose->value=.15; xp_law=XP_DEAF; tick(20); assert(fctl.way==FCTL_WAY_ARTSTAB); xp_law=XP_SUM; tick(60);
    assert(fctl.way==FCTL_WAY_ARTSTAB && fctl.miss_s==0);
    /* the stick fully back and an order nose down: the difference is larger than 1 */
    memset(ref("sim/flightmodel2/wing/elevator1_deg")->af,0,sizeof(ref("sim/flightmodel2/wing/elevator1_deg")->af)); fctl_plane_loaded();
    nose->value=1; memset(&afs_wire,0,sizeof(afs_wire)); afs_wire.ap_controls=afs_wire.law_orders=1;
    afs_wire.law_nz=-.4f; afs_wire.law_nz_rate=1; afs_wire.law_roll_rate=3; afs_wire.law_roll_acc=1.2f; afs_up=1; tick(100);
    assert(fctl.out.pitch<0 && art->value<-1 && fabs(sum_of(0)-fctl.out.pitch)<1e-6);
    afs_up=0;
    nose->value=0; wow->value=1; fctl_plane_loaded(); tick(60);
    puts("Orders to surfaces: check on the parked aircraft, a deaf X-Plane parked and in the air, no way left, full stick passed.");
}

/* The nose wheels do not follow the order: one line in the log. */
static void test_wheels_that_do_not_follow(void)
{
    MockRef *actual=ref("sim/flightmodel2/gear/tire_steer_actual_deg"), *order=ref("sim/flightmodel2/gear/tire_steer_command_deg");
    MockRef *pedals=ref("sim/joystick/yoke_heading_ratio");
    int i, writes=actual->writes;
    fctl_plane_loaded(); afs_text[0]=0;
    ref("sim/joystick/joy_mapped_axis_avail")->ai[37]=0;
    pedals->value=.01; tick(40); assert(fabs(order->af[0])<.07);  /* a twist grip slightly beside its middle */
    pedals->value=1;
    for (i=0; i<140; ++i) { tick(1); assert(actual->af[0]==order->af[0]); }
    assert(order->af[0]==70.0f && !strstr(afs_text,"do not follow"));
    for (i=0; i<140; ++i) { tick(1); memset(actual->af,0,10*sizeof(float)); }
    assert(strstr(afs_text,"do not follow") && actual->writes==writes);
    pedals->value=0; tick(120); assert(actual->af[0]==0.0f);
    puts("Steering: the command turns the wheels, a small pedal offset does not, wheels that stand still are reported.");
}

/* A380XAFS flies through this law: no yoke is taken, the stick in the cockpit stays where it is. */
static void test_afs_orders(void)
{
    MockRef *wow=ref("sim/flightmodel/failures/onground_any"), *nose=ref("sim/joystick/yoke_pitch_ratio");
    double level;
    fctl_plane_loaded();
    wow->value=0; nose->value=0; ref("sim/flightmodel/position/indicated_airspeed")->value=250;
    ref("sim/flightmodel/position/theta")->value=ref("sim/flightmodel/position/true_theta")->value=3; ref("sim/flightmodel/position/local_vy")->value=0;
    refs.side[0].radio_altitude_value=5000;
    tick(100);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/afs_orders"))==1 && !XPLMGetDatai(ref("a380x/xp12/fbw/afs_flies")));
    level=fctl.out.nz_cmd;
    memset(&afs_wire,0,sizeof(afs_wire));
    afs_wire.ap_controls=afs_wire.law_orders=1; afs_wire.law_nz=.06f; afs_wire.law_nz_rate=.05f;
    afs_wire.law_bank_deg=20; afs_wire.law_roll_rate=3; afs_wire.law_roll_acc=1.2f;
    tick(5);
    assert(!XPLMGetDatai(ref("a380x/xp12/fbw/afs_flies")));  /* the wire alone does nothing: A380XAFS must be alive */
    afs_up=1; debug_text[0]=afs_text[0]=0;
    tick(40);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/afs_flies")) && strstr(afs_text,"autopilot's orders"));
    assert(fctl.out.nz_cmd>level+.05 && fctl.out.roll>.02 && nose->value==0);
    assert(fabs(fctl.core.fly.p)<=3.0+1e-6);                  /* never faster than the autopilot asked */
    /* The sidestick does not add to the autopilot's orders. */
    { double before=fctl.out.nz_cmd; nose->value=.5; tick(1); assert(fabs(fctl.out.nz_cmd-before)<.01);
      assert(fabs(fctl.out.pitch-(.5+XPLMGetDataf(ref("sim/joystick/artstab_pitch_ratio"))))<1e-5); nose->value=0; }
    afs_wire.law_nz=NAN; tick(1);                             /* a bad order is none */
    assert(!XPLMGetDatai(ref("a380x/xp12/fbw/afs_flies")));
    afs_wire.law_nz=0; tick(1);
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/afs_flies")));
    afs_up=0; tick(1);                                        /* A380XAFS stopped: the pilot has it, wings held */
    assert(!XPLMGetDatai(ref("a380x/xp12/fbw/afs_flies")) && fctl.out.flying);
    press("a380x/xp12/fbw/toggle",xplm_CommandBegin); tick(1);
    assert(!XPLMGetDatai(ref("a380x/xp12/fbw/afs_orders")));
    press("a380x/xp12/fbw/toggle",xplm_CommandBegin); tick(1);
    /* A380XWasm (older builds) switches the laws off when it takes the controls and cannot switch them on when it gives them back */
    press("a380x/xp12/fbw/toggle",xplm_CommandBegin); tick(1);
    assert(!XPLMGetDatai(ref("a380x/xp12/fbw/afs_orders")) && XPLMGetDatai(ref("a380x/xp12/fbw/enabled")));
    wasm_gives=1; tick(1); wasm_gives=0;
    assert(XPLMGetDatai(ref("a380x/xp12/fbw/afs_orders")) && fctl.out.active);
    tick(5); assert(XPLMGetDatai(ref("a380x/xp12/fbw/afs_orders")));
    wow->value=1; fctl_plane_loaded(); tick(1);
    puts("A380XAFS orders: load factor and bank through the law, sidestick still, bad orders and a stopped autopilot passed.");
}

/* The law runs on simulated time: at half speed it integrates half as much per frame. */
static void test_simulated_time(void)
{
    fctl_plane_loaded();
    tick(40); assert(fabs(fctl.in.dt-.05)<.003);
    tick_at(80,.025); assert(fabs(fctl.in.dt-.025)<.002);
    tick_at(1,0); assert(fctl.in.dt==0);
    ref("sim/time/paused")->value=1; tick(1); assert(fctl.in.dt==0);
    ref("sim/time/paused")->value=0; tick(40);
    puts("Simulated time: normal, slow and paused clocks passed.");
}

static void test_gains_and_recorder(void)
{
    MockRef *w=ref("a380x/xp12/fbw/gain/pitch_w"), *rec=ref("a380x/xp12/fbw/recorder"), *wow=ref("sim/flightmodel/failures/onground_any");
    const double was=a380x_law_tuning.pitch_w;
    char path[1200], line[1200]; FILE *f; long size; int columns=0; float row[FREC_COUNT];
    XPLMSetDataf(w,2.5f); assert(fabs(a380x_law_tuning.pitch_w-2.5)<1e-6 && XPLMGetDataf(w)==2.5f);
    XPLMSetDataf(w,99); assert(a380x_law_tuning.pitch_w==4.0);
    XPLMSetDataf(w,NAN); assert(a380x_law_tuning.pitch_w==4.0);
    XPLMSetDataf(w,(float)was); assert(fabs(a380x_law_tuning.pitch_w-was)<1e-6);
    if (!system_path[0]) { puts("Gains passed (no folder given: recorder not tested)."); return; }
    snprintf(path,sizeof(path),"%sOutput",system_path);
    frec_close(); frec.path[0]=0; frec.failed=0; frec.on=1;
    fctl_plane_loaded(); wow->value=0; ref("sim/flightmodel/position/indicated_airspeed")->value=250; tick(100);
    XPLMSetDatai(rec,0); assert(!XPLMGetDatai(rec) && !frec.f);
    f=fopen(frec.path,"rb"); assert(f && fgets(line,sizeof(line),f) && !strncmp(line,"A380X flight data 1 time dt ",28));
    for (char *c=line; *c; ++c) columns+=*c==' ';
    assert(columns-3==FREC_COUNT);                           /* "A380X flight data 1" has three spaces, then one per column */
    assert(fread(row,sizeof(float),FREC_COUNT,f)==FREC_COUNT && row[FREC_ias]==250 && row[FREC_law]==A380X_FCTL_LAW_NORMAL);
    fseek(f,0,SEEK_END); size=ftell(f)-(long)strlen(line); assert(size%(long)(FREC_COUNT*4)==0 && size/(long)(FREC_COUNT*4)>90);
    fclose(f);
    wow->value=1; ref("sim/flightmodel/position/groundspeed")->value=0; fctl_plane_loaded(); tick(1);
    puts("Gains and flight recorder passed.");
}

/* X-Plane sometimes reads Q as exactly 0 while pitching: the law then uses the attitude rate. */
static void test_q_dropout(void)
{
    MockRef *q=ref("sim/flightmodel/position/Q"), *th=ref("sim/flightmodel/position/true_theta");
    fctl_plane_loaded();
    ref("sim/flightmodel/failures/onground_any")->value=0;
    q->value=0; th->value=2; tick(1);
    th->value=2.1; tick(1);                       /* 0.1 deg in one 0.05 s frame = 2 deg/s */
    assert(fabs(fctl.in.q_dps-2.0)<.01);
    q->value=1.5; th->value=2.2; tick(1);
    assert(fctl.in.q_dps==1.5);                   /* a live Q is used as is */
    q->value=0; th->value=0;
    ref("sim/flightmodel/failures/onground_any")->value=1; fctl_plane_loaded(); tick(1);
    puts("Q dropout: attitude-rate fallback passed.");
}

static void test_replay_disable_shutdown(void)
{
    ref("sim/time/is_in_replay")->value = 1; tick(1);
    assert(ovr(OVR_ART) == 0 && ovr(OVR_STEER) == 0);
    ref("sim/time/is_in_replay")->value = 0; tick(1);
    assert(ovr(OVR_ART) == 1);
    fctl_release_controls();
    assert(ovr(OVR_ART) == 0 && ovr(OVR_STEER) == 0 && !fctl_link.alpha_floor);
    fctl_plane_loaded(); assert(fctl.gears_known && fctl.nose == 0);
    tick(1);
    fctl_shutdown();
    assert(probe_destroys == 1 && !fctl.tail_probe);
    assert(ovr(OVR_ART) == 0 && ovr(OVR_STEER) == 0 && !XPLMFindDataRef("a380x/xp12/fbw/enabled") && !fctl.ready);
}

int main(int argc, char **argv)
{
    int i;
    frec.on = 0;
    if (argc > 1 && strcmp(argv[1], "--contracts")) snprintf(system_path, sizeof(system_path), "%s/", argv[1]);
    setup_sim();
    memset(ovhd_in.pb, 1, sizeof(ovhd_in.pb));   /* every computer ON */
    assert(fctl_init());
    if (argc > 1 && !strcmp(argv[1], "--contracts")) {
        for (i = 0; i < FCTLC_COUNT; ++i) printf("C %s\n", fctl_command_names[i]);
        for (i = 0; i < FCTLD_COUNT; ++i) printf("D %s\n", fctl_dataref_names[i]);
        for (i = 0; i < FCTL_GAIN_COUNT; ++i) printf("D %s\n", fctl_gain_names[i]);
        printf("D a380x/xp12/fbw/recorder\n");
        for (i = 0; i < FCTLR_COUNT; ++i) printf("R %s\n", fctl_raw_names[i]);
        fctl_shutdown();
        return 0;
    }
    test_registry_and_gears();
    test_steering();
    test_tiller_setting();
    test_pushback_tug();
    test_wasm_steering();
    test_flight_law_channel();
    test_independent_adirs();
    test_rotation_channel();
    test_rotation_clock();
    test_fast_time();
    test_tail_scene_channel();
    test_flare_contact_channel();
    test_yaw_and_stock_law();
    test_ways();
    test_wheels_that_do_not_follow();
    test_afs_orders();
    test_simulated_time();
    test_gains_and_recorder();
    test_q_dropout();
    test_replay_disable_shutdown();
    puts("Flight-control adapter: registry, nose/body gear identification, tiller + pedal steering, keyboard tiller, "
         "BetterPushback / foreign-override stand-down, tiller setting, pushback tug, A380XWasm's steering, "
         "artstab law channel, AP bypass, auto-trim, A.FLOOR link, "
         "direct law, takeoff rotation, simulator clock, toggles, replay, disable and shutdown passed");
    return 0;
}
