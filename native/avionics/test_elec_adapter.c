/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380 electrical network adapter (a380x_elec_adapter.inc) with the production ELEC panel
 * adapter against a mock XPLM (spec 11.2): registry contract, spawn decision, the manual
 * cold & dark power-up, stock slaving (battery / charge pin / GPU / generators / avionics),
 * hardware command interception, failure mapping to FAULT lamps, pause, APU ECB, presets,
 * reload and shutdown.
 */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMDisplay.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMSound.h"
#include "XPLMUtilities.h"
#include "a380x_adirs.h"
#ifndef ELEC_TEST_ROOT
#define ELEC_TEST_ROOT "."
#endif

typedef struct {
    char name[128];
    int registered, writable, type, vi[16];
    double value;
    float vf[16];
    XPLMGetDatai_f get_i; XPLMSetDatai_f set_i;
    XPLMGetDataf_f get_f; XPLMSetDataf_f set_f;
    XPLMGetDatad_f get_d; XPLMSetDatad_f set_d;
    XPLMGetDatavi_f get_vi; XPLMGetDatavf_f get_vf; XPLMSetDatavf_f set_vf; XPLMGetDatab_f get_b;
    void *read_context, *write_context;
} MockRef;
typedef struct { char name[128]; XPLMCommandCallback_f callback; void *context; int begun; } MockCommand;
static MockRef mock_refs[2048];
static MockCommand mock_commands[256];
static int ref_count, command_count, plays, mouse_y = 500, plugin_enabled = 1, fail_registration_after = -1;
static float clock_now;

static MockRef *new_ref(const char *name)
{
    MockRef *r;
    assert(ref_count < (int)(sizeof(mock_refs) / sizeof(mock_refs[0])));
    r = &mock_refs[ref_count++];
    memset(r, 0, sizeof(*r));
    snprintf(r->name, sizeof(r->name), "%s", name);
    r->registered = 1;
    return r;
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
    int n;
    for (n = 0; n < ref_count; ++n) if (mock_refs[n].registered && !strcmp(name, mock_refs[n].name)) return &mock_refs[n];
    return !strncmp(name, "sim/", 4) ? new_ref(name) : NULL;
}
static MockRef *raw(const char *name) { return (MockRef *)XPLMFindDataRef(name); }
int XPLMGetDatai(XPLMDataRef h) { MockRef *r = h; assert(r && r->registered); return r->get_i ? r->get_i(r->read_context) : (int)r->value; }
float XPLMGetDataf(XPLMDataRef h) { MockRef *r = h; assert(r && r->registered); return r->get_f ? r->get_f(r->read_context) : (float)r->value; }
double XPLMGetDatad(XPLMDataRef h) { MockRef *r = h; assert(r && r->registered); return r->get_d ? r->get_d(r->read_context) : r->value; }
void XPLMSetDatai(XPLMDataRef h, int v)
{
    MockRef *r = h; assert(r && r->registered);
    if (r->set_i) { assert(r->writable); r->set_i(r->write_context, v); } else { assert(!r->get_i); r->value = v; }
}
void XPLMSetDataf(XPLMDataRef h, float v)
{
    MockRef *r = h; assert(r && r->registered);
    if (r->set_f) { assert(r->writable); r->set_f(r->write_context, v); } else { assert(!r->get_f); r->value = v; }
}
int XPLMGetDatavi(XPLMDataRef h, int *values, int offset, int count)
{
    MockRef *r = h; assert(r && r->registered && offset >= 0 && offset + count <= 16);
    if (r->get_vi) return r->get_vi(r->read_context, values, offset, count);
    memcpy(values, r->vi + offset, (size_t)count * sizeof(int)); return count;
}
int XPLMGetDatavf(XPLMDataRef h, float *values, int offset, int count)
{
    MockRef *r = h; assert(r && r->registered && offset >= 0 && offset + count <= 16);
    if (r->get_vf) return r->get_vf(r->read_context, values, offset, count);
    memcpy(values, r->vf + offset, (size_t)count * sizeof(float)); return count;
}
void XPLMSetDatavi(XPLMDataRef h, int *values, int offset, int count)
{
    MockRef *r = h; assert(r && r->registered && offset >= 0 && offset + count <= 16 && !r->get_vi);
    memcpy(r->vi + offset, values, (size_t)count * sizeof(int));
}
void XPLMSetDatavf(XPLMDataRef h, float *values, int offset, int count)
{
    MockRef *r = h; assert(r && r->registered && offset >= 0 && offset + count <= 16);
    if (r->set_vf) { r->set_vf(r->write_context, values, offset, count); return; }
    assert(!r->get_vf);
    memcpy(r->vf + offset, values, (size_t)count * sizeof(float));
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable,
    XPLMGetDatai_f get_i, XPLMSetDatai_f set_i, XPLMGetDataf_f get_f, XPLMSetDataf_f set_f,
    XPLMGetDatad_f get_d, XPLMSetDatad_f set_d, XPLMGetDatavi_f get_vi, XPLMSetDatavi_f set_vi,
    XPLMGetDatavf_f get_vf, XPLMSetDatavf_f set_vf, XPLMGetDatab_f get_b, XPLMSetDatab_f set_b,
    void *read_context, void *write_context)
{
    MockRef *r;
    assert(!XPLMFindDataRef(name) && !set_vi && !set_b);
    if (type == xplmType_Int) assert(get_i && !get_f && !get_d);
    else if (type == (xplmType_Float | xplmType_Double)) assert(get_f && get_d);
    else if (type == xplmType_IntArray) assert(get_vi && !writable);
    else if (type == xplmType_FloatArray) assert(get_vf);
    else assert(type == xplmType_Data && get_b && !writable);
    assert(writable ? write_context != NULL : (!set_i && !set_f && !set_d && !set_vf && !write_context));
    if (fail_registration_after == 0) return NULL;
    if (fail_registration_after > 0) --fail_registration_after;
    r = new_ref(name);
    r->type = type; r->writable = writable; r->get_i = get_i; r->set_i = set_i; r->get_f = get_f; r->set_f = set_f;
    r->get_d = get_d; r->set_d = set_d; r->get_vi = get_vi; r->get_vf = get_vf; r->set_vf = set_vf; r->get_b = get_b;
    r->read_context = read_context; r->write_context = write_context;
    return r;
}
int XPLMGetDatab(XPLMDataRef h, void *values, int offset, int max)
{
    MockRef *r = h; assert(r && r->registered && r->get_b); return r->get_b(r->read_context, values, offset, max);
}
void XPLMUnregisterDataAccessor(XPLMDataRef h) { MockRef *r = h; assert(r && r->registered); r->registered = 0; }
XPLMCommandRef XPLMFindCommand(const char *name)
{
    int n;
    for (n = 0; n < command_count; ++n) if (!strcmp(name, mock_commands[n].name)) return &mock_commands[n];
    return NULL;
}
XPLMCommandRef XPLMCreateCommand(const char *name, const char *description)
{
    MockCommand *c = XPLMFindCommand(name);
    (void)description;
    if (c) return c;
    assert(command_count < (int)(sizeof(mock_commands) / sizeof(mock_commands[0])));
    c = &mock_commands[command_count++];
    memset(c, 0, sizeof(*c));
    snprintf(c->name, sizeof(c->name), "%s", name);
    return c;
}
void XPLMRegisterCommandHandler(XPLMCommandRef h, XPLMCommandCallback_f callback, int before, void *context)
{
    MockCommand *c = h; assert(c && !c->callback && callback && before); c->callback = callback; c->context = context;
}
void XPLMUnregisterCommandHandler(XPLMCommandRef h, XPLMCommandCallback_f callback, int before, void *context)
{
    MockCommand *c = h; assert(c && c->callback == callback && c->context == context && before);
    c->callback = NULL; c->context = NULL;
}
static int own_gpu_requests;
void XPLMCommandOnce(XPLMCommandRef h)
{
    MockCommand *c = h; assert(c);
    if (!strcmp(c->name, "sim/ground_ops/toggle_gpu_request")) ++own_gpu_requests;
    if (c->callback) c->callback(c, xplm_CommandBegin, c->context), c->callback(c, xplm_CommandEnd, c->context);
}
void XPLMCommandBegin(XPLMCommandRef h) { MockCommand *c = h; assert(c && !c->begun); c->begun = 1; }
void XPLMCommandEnd(XPLMCommandRef h) { MockCommand *c = h; assert(c && c->begun); c->begun = 0; }
static char log_text[65536];
void XPLMDebugString(const char *text) { strncat(log_text, text, sizeof(log_text) - strlen(log_text) - 1); }
float XPLMGetElapsedTime(void) { return clock_now; }
void XPLMGetMouseLocationGlobal(int *x, int *y) { if (x) *x = 100; if (y) *y = mouse_y; }
XPLMPluginID XPLMGetMyID(void) { return 7; }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *signature, char *description)
{
    (void)id; (void)name; (void)signature; (void)description;
    if (path) snprintf(path, 256, "%s/mac_x64/A380XAvionics.xpl", ELEC_TEST_ROOT);
}
static int fake_channel;
FMOD_CHANNEL *XPLMPlayPCMOnBus(void *buffer, uint32_t size, FMOD_SOUND_FORMAT format, int rate, int channels,
                               int loop, XPLMAudioBus bus, XPLMPCMComplete_f callback, void *refcon)
{
    (void)buffer; (void)size; (void)format; (void)rate; (void)channels; (void)loop; (void)bus; (void)callback; (void)refcon;
    ++plays; return (FMOD_CHANNEL *)&fake_channel;
}
FMOD_RESULT XPLMSetAudioPosition(FMOD_CHANNEL *channel, FMOD_VECTOR *position, FMOD_VECTOR *velocity)
{ (void)channel; (void)position; (void)velocity; return FMOD_OK; }
FMOD_RESULT XPLMSetAudioFadeDistance(FMOD_CHANNEL *channel, float min_distance, float max_distance)
{ (void)channel; (void)min_distance; (void)max_distance; return FMOD_OK; }
FMOD_RESULT XPLMSetAudioVolume(FMOD_CHANNEL *channel, float volume) { (void)channel; (void)volume; return FMOD_OK; }

/* ---- the unity-build neighbours the adapter talks to ---- */
static struct { XPLMDataRef n1; } refs;
static A380XAdirsState adirs;
static struct { int locked; } cockpit_door;
static struct { int rto_arm; } center_right;
static int spawn_changes, align_now_calls;
static int adirs_set_mode(int unit, int mode) { adirs.unit[unit].mode = mode; adirs.unit[unit].adr_valid = mode != 0; return 1; }
static int adirs_align_now(void) { int i; ++align_now_calls; for (i = 0; i < 3; ++i) adirs.unit[i].aligned = 1; return 1; }
#include "test_flypad_settings.h"
static int failed_id;   /* the failure table (a380x_failures.c in the plugin): one active failure */
static int a380x_failed(int id) { return id == failed_id; }
static int fbw_owns;          /* A380XWasm with FlyByWire's electrics: every bus of its network on or off */
static double fbw_bus;
#define A380X_WASM_STUB_H
#include "a380x_wasm_link.h"
static int wasm_owned(uint32_t bit) { return fbw_owns && bit == A380X_WASM_OWNS_ELECTRICS; }
static double wasm_get_lvar(const char *name, double fallback) { return fbw_owns && strstr(name, "_BUS_IS_POWERED") ? fbw_bus : fallback; }
#include "a380x_elec_panel.inc"
#include "a380x_elec_adapter.inc"
static void elec_spawn_changed(void) { ++spawn_changes; }
static int cds_overlay(int du, float x, float y, float w, float h) { (void)du; (void)x; (void)y; (void)w; (void)h; return 0; }

static MockCommand *cmd(const char *name) { MockCommand *c = XPLMFindCommand(name); assert(c && c->callback); return c; }
static int fire(const char *name)
{
    MockCommand *c = cmd(name);
    int r = c->callback(c, xplm_CommandBegin, c->context);
    c->callback(c, xplm_CommandEnd, c->context);
    return r;
}
static void click(const char *suffix) { char n[128]; snprintf(n, sizeof(n), "a380x/xp12/elec/%s", suffix); fire(n); }
static MockRef *pub(const char *name)
{
    char full[128]; MockRef *r;
    snprintf(full, sizeof(full), strncmp(name, "a380x/", 6) ? "a380x/xp12/elec/%s" : "%s", name);
    r = (MockRef *)XPLMFindDataRef(full); assert(r && r->registered); return r;
}
static int geti(const char *name) { return XPLMGetDatai(pub(name)); }
static float getf(const char *name) { return XPLMGetDataf(pub(name)); }
static float brightness[A380X_ELN_DU_COUNT] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
static void frames(float seconds)
{
    while (seconds > 0.0f) {
        clock_now += 0.05f; seconds -= 0.05f;
        elec_update(0.05f);
        eln_update(0.05f, brightness);
    }
}
static void engines(float n1, float n2, int running)
{
    int i;
    for (i = 0; i < 4; ++i) {
        raw("sim/cockpit2/engine/indicators/N1_percent")->vf[i] = n1;
        raw("sim/flightmodel/engine/ENGN_N2_")->vf[i] = n2;
        raw("sim/flightmodel/engine/ENGN_running")->vi[i] = running;
    }
}
static void stock_world(void)
{
    static const char *const commands[] = {
        "sim/ground_ops/toggle_gpu_request", "sim/electrical/battery_1_toggle", "sim/electrical/battery_1_on",
        "sim/electrical/battery_1_off", "sim/electrical/battery_2_toggle", "sim/electrical/generator_1_off",
        "sim/electrical/GPU_on", "sim/electrical/GPU_off", "sim/electrical/APU_start", "sim/systems/avionics_on",
        "sim/starters/engage_starter_1", "sim/starters/engage_starter_2", "sim/starters/engage_starter_3",
        "sim/starters/engage_starter_4", "sim/flight_controls/flaps_down", "a380x/xp12/cockpit_door/lock",
        "a380x/xp12/center_right/rto_toggle"
    };
    int i;
    raw("sim/aircraft/electrical/num_batteries")->value = 1;
    raw("sim/aircraft/electrical/battery_watt_hr_max")->value = 1272.0;
    raw("sim/flightmodel/failures/onground_any")->value = 1;
    raw("sim/time/sim_speed_actual")->value = 1.0;
    raw("sim/cockpit2/electrical/battery_on")->vi[0] = 1;   /* X-Plane cold: battery switch left on */
    raw("sim/cockpit2/electrical/generator_on")->vi[0] = 1;
    for (i = 0; i < (int)(sizeof(commands) / sizeof(commands[0])); ++i) XPLMCreateCommand(commands[i], "");
    refs.n1 = raw("sim/cockpit2/engine/indicators/N1_percent");
}

static void test_cold_dark_power_up(void)
{
    MockRef *battery = raw("sim/cockpit2/electrical/battery_on"), *charge = raw("sim/cockpit/electrical/battery_charge_watt_hr");
    MockRef *gpu = raw("sim/cockpit2/electrical/GPU_generator_on"), *avionics = raw("sim/cockpit2/switches/avionics_power_on");
    MockRef *apu = raw("sim/cockpit2/electrical/APU_starter_switch");
    assert(elec_init() && eln_init());
    assert(geti("network_active") && geti("external_logic") && geti("spawn_mode") == A380X_ELN_SPAWN_COLD_DARK);
    frames(0.5f);
    /* 0. cold & dark: everything dark, stock battery off, only the hot buses live */
    assert(!geti("pb/bat1") && !geti("pb/bat_ess") && !geti("pb/bat2") && !geti("pb/bat_apu") && geti("pb/gen1"));
    assert(battery->vi[0] == 0 && avionics->value == 0 && geti("bus/hot1_powered") && !geti("bus/dc_ess_powered"));
    assert(geti("du/ewd_state") == A380X_ELN_DU_OFF && geti("du/capt_pfd_state") == A380X_ELN_DU_OFF);
    assert(getf("lamp/bat1_lower") == 0.0f && getf("lamp/gen1_upper") == 0.0f && a380x_power.available);
    assert(!a380x_power_bus(A380X_ELN_DC_ESS, 1) && a380x_power_bus(A380X_ELN_HOT1, 0) && !a380x_power_isis(1));
    /* 1. BAT 1: nothing new (ELC needs ESS) */
    click("bat1_toggle"); frames(0.5f);
    assert(geti("pb/bat1") && !geti("bus/dc_ess_powered") && battery->vi[0] == 0);
    /* 2. ESS: DC ESS on batteries, AC EMER via the static inverter, EWD + CAPT MFD boot, ISIS */
    click("bat_ess_toggle"); frames(0.6f);
    assert(geti("bus/dc_ess_powered") && geti("bus/ac_emer_powered") && !geti("bus/dc_ess_inflt_powered"));
    assert(geti("contactor/7XB") && geti("contactor/3XB_2") && getf("stat_inv/potential") > 100.0f);
    assert(battery->vi[0] == 1 && avionics->value == 1);                 /* stock slaved to native DC */
    assert(geti("du/ewd_state") == A380X_ELN_DU_SELFTEST && geti("du/capt_mfd_state") == A380X_ELN_DU_SELFTEST);
    assert(geti("du/capt_pfd_state") == A380X_ELN_DU_OFF && geti("du/sd_state") == A380X_ELN_DU_OFF);
    assert(a380x_power_isis(0) && !a380x_power_fcu(1));
    assert(getf("lamp/gen1_upper") == 1.0f && getf("lamp/gen3_upper") == 0.0f);   /* GEN 1/2 on DC ESS, 3/4 on DC 2 */
    assert(getf("lamp/bat2_lower") == 0.0f && getf("lamp/ac_ess_feed_upper") == 0.0f);
    /* stock battery charge pinned while native DC is live */
    charge->vf[0] = 100.0f; frames(0.1f); assert(charge->vf[0] == 1272.0f);
    /* 3./4. BAT 2 and APU BAT: DC APU from the APU battery */
    click("bat2_toggle"); click("bat_apu_toggle"); frames(0.2f);
    assert(!geti("bus/dc2_powered") && geti("bus/dc_apu_powered"));
    frames(40.5f);   /* 40 s display self-test */
    assert(geti("du/ewd_state") == A380X_ELN_DU_ON && geti("du/capt_mfd_state") == A380X_ELN_DU_ON);
    /* 5. ground power: EXT 1-4 AVAIL; 6. EXT 2 ON: AC 1/2, 108PH, CAPT PFD + F/O side boot */
    click("gpu_connect_toggle"); frames(0.1f);
    assert(geti("ext/connected") && getf("lamp/ext1_upper") == 1.0f && getf("lamp/ext4_upper") == 1.0f && gpu->value == 0);
    click("ext2_press"); frames(0.2f);
    assert(geti("bus/ac1_powered") && geti("bus/ac2_powered") && !geti("bus/ac3_powered") && gpu->value == 1);
    assert(geti("bus/dc_ess_inflt_powered") && geti("bus/dc2_powered") && geti("contactor/980PC"));
    assert(getf("lamp/ext2_lower") == 1.0f && getf("lamp/ext2_upper") == 0.0f && a380x_power_fcu(0));
    assert(geti("du/capt_pfd_state") == A380X_ELN_DU_BOOT || geti("du/capt_pfd_state") == A380X_ELN_DU_SELFTEST);
    assert(geti("du/sd_state") != A380X_ELN_DU_OFF && geti("ac_main_powered"));
    /* 7. EXT 3: right side, TR 2, TR APU */
    click("ext3_press"); frames(0.5f);
    assert(geti("bus/ac4_powered") && !geti("contactor/980PC") && geti("contactor/7PU"));
    frames(41.0f);
    assert(geti("du/capt_pfd_state") == A380X_ELN_DU_ON && geti("du/fo_nd_state") == A380X_ELN_DU_ON && a380x_power_du_on(A380X_ELN_DU_SD, 0));
    /* 10.-11. APU: MASTER (stock switch, cockpit manipulator) -> flap -> START -> starter switch 2 */
    apu->value = 1; frames(0.5f);
    assert(geti("a380x/xp12/apu/ecb_powered") && getf("a380x/xp12/apu/flap_open_ratio") > 0.0f);
    assert(fire("sim/electrical/APU_start") == 0 && geti("a380x/xp12/apu/start_on"));   /* intercepted */
    frames(8.5f); assert(apu->value == 2 && geti("contactor/10KA_5KA"));
    /* FBW PW980 from the start contactor: N 55 % (starter cut-out) at 34.2 s, AVAIL 2 s after 95 % (42.3 s) */
    frames(32.0f); assert(geti("contactor/10KA_5KA") && getf("a380x/xp12/apu/n_percent") < 55.0f);
    frames(2.0f);
    assert(apu->value == 2 && !geti("contactor/10KA_5KA"));                     /* stock start held */
    raw("sim/cockpit2/electrical/APU_running")->value = 1; frames(0.1f); assert(apu->value == 1);
    frames(5.0f); assert(!geti("a380x/xp12/apu/avail"));
    frames(3.0f);
    assert(geti("a380x/xp12/apu/avail") && !geti("a380x/xp12/apu/start_on"));
    assert(getf("a380x/xp12/apu/generator_volts") > 100.0f);
    /* EXT 2 + 3 + APU (spec 3.2): AC 1 APU A, AC 2 EXT 2, AC 3 EXT 3, AC 4 APU B */
    assert(geti("contactor/990XG2") && geti("contactor/990XG3") && geti("contactor/990XS1") && geti("contactor/990XS2"));
}

static void test_hardware_failures_pause(void)
{
    MockRef *battery = raw("sim/cockpit2/electrical/battery_on"), *gen = raw("sim/cockpit2/electrical/generator_on");
    int before = plays;
    /* hardware bindings act on the native pbs and are consumed */
    assert(fire("sim/electrical/battery_2_toggle") == 0 && !geti("pb/bat2") && plays > before);
    assert(fire("sim/electrical/battery_2_toggle") == 0 && geti("pb/bat2"));
    assert(fire("sim/electrical/generator_1_off") == 0 && !geti("pb/gen1"));
    frames(0.1f); assert(gen->vi[0] == 0);
    click("gen1_on"); frames(0.1f); assert(gen->vi[0] == 1);
    assert(fire("sim/systems/avionics_on") == 0);
    assert(fire("sim/electrical/GPU_off") == 0 && !geti("pb/ext2") && !geti("pb/ext3"));
    frames(0.2f); assert(raw("sim/cockpit2/electrical/GPU_generator_on")->value == 0);
    assert(geti("contactor/990XS1") && geti("bus/ac1_powered"));                       /* APU takes over */
    assert(fire("sim/electrical/GPU_on") == 0 && geti("pb/ext1") && geti("pb/ext4"));
    frames(0.2f);
    /* stock failure inputs map to FAULT lamps; native-only failures are writable */
    raw("sim/operation/failures/rel_genera1")->value = 6; frames(0.1f);
    assert(getf("lamp/gen2_upper") == 1.0f);                                           /* lit anyway: engine off */
    raw("sim/operation/failures/rel_batter0")->value = 6; frames(0.1f);
    assert(getf("lamp/bat1_upper") == 1.0f && !geti("contactor/990PB1"));
    raw("sim/operation/failures/rel_batter0")->value = 0; raw("sim/operation/failures/rel_genera1")->value = 0;
    XPLMSetDatai(pub("fail/tr_ess"), 1); frames(6.0f);
    assert(geti("bus/dc_ess_powered") && geti("contactor/6PC2") && !geti("contactor/6PE"));
    XPLMSetDatai(pub("fail/tr_ess"), 0);
    XPLMSetDatai(pub("fail/drive1"), 1); frames(0.1f); assert(getf("lamp/drive1_upper") == 1.0f);
    XPLMSetDatai(pub("fail/drive1"), 0);
    /* the flyPad's other failures: AC ESS and AC EMER buses, one display unit, the APU */
    assert(a380x_eln_powered(&eln.st, A380X_ELN_AC_ESS) && a380x_eln_powered(&eln.st, A380X_ELN_AC_EMER));
    XPLMSetDatai(pub("fail/ac_ess_bus"), 1); frames(0.2f);
    assert(!a380x_eln_powered(&eln.st, A380X_ELN_AC_ESS) && a380x_eln_powered(&eln.st, A380X_ELN_AC1));
    XPLMSetDatai(pub("fail/ac_ess_bus"), 0); XPLMSetDatai(pub("fail/ac_emer_bus"), 1); frames(0.2f);
    assert(a380x_eln_powered(&eln.st, A380X_ELN_AC_ESS) && !a380x_eln_powered(&eln.st, A380X_ELN_AC_EMER));
    XPLMSetDatai(pub("fail/ac_emer_bus"), 0); frames(0.2f);
    assert(a380x_eln_powered(&eln.st, A380X_ELN_AC_EMER));
    failed_id = 31500 + A380X_ELN_DU_CAPT_ND; frames(0.2f);
    assert(eln.st.du[A380X_ELN_DU_CAPT_ND].state == A380X_ELN_DU_OFF && eln.st.du[A380X_ELN_DU_CAPT_PFD].state != A380X_ELN_DU_OFF);
    failed_id = 0; frames(0.2f);
    assert(eln.st.du[A380X_ELN_DU_CAPT_ND].state != A380X_ELN_DU_OFF);
    {
        A380XPw980 before = eln.apu;
        failed_id = 49500; frames(1.0f);
        assert(before.n > 90.0 && eln.apu.n < before.n && eln.apu.state == A380X_PW980_STOPPING);
        failed_id = 0; eln.apu = before; frames(0.2f);
    }
    XPLMSetDatai(pub("ann_lt"), 0); frames(0.1f); assert(getf("lamp/bus_tie_lower") == 1.0f);
    XPLMSetDatai(pub("ann_lt"), 1);
    /* pause freezes the network timers: AC lost while paused does not shed 108PH */
    assert(fire("sim/electrical/GPU_off") == 0);
    raw("sim/cockpit2/electrical/APU_starter_switch")->value = 0;
    eln.apu.state = A380X_PW980_SHUTDOWN; eln.apu.n = eln.apu.n2 = 0.0;   /* past FBW's 60 s cooldown */
    raw("sim/time/paused")->value = 1; frames(30.0f);
    assert(geti("bus/dc_ess_inflt_powered") && !geti("ac_main_powered"));
    raw("sim/time/paused")->value = 0; frames(10.5f);
    assert(!geti("bus/dc_ess_inflt_powered") && geti("bus/dc_ess_powered"));
    /* BAT selector / voltmeter */
    XPLMSetDatai(pub("bat/selector"), 3); assert(getf("bat/display_volts") > 20.0f);
    XPLMSetDatai(pub("bat/selector"), 2); assert(getf("bat/display_volts") < 0.0f);
    /* NOSE switch OFF / TAXI / T.O.: TAXI lights the taxi light, T.O. also the T.O. lights (generic light 0);
     * a taxi light switched elsewhere moves the switch */
    {
        MockRef *taxi = raw("sim/cockpit2/switches/taxi_light_on"), *gen = raw("sim/cockpit2/switches/generic_lights_switch");
        click("lights/nose_up"); frames(0.1f);
        assert(geti("lights/nose_switch") == 1 && (int)taxi->value == 1 && gen->vf[A380X_ELN_TO_LIGHT] == 0.0f);
        click("lights/nose_up"); frames(0.1f);
        assert(geti("lights/nose_switch") == 2 && (int)taxi->value == 1 && gen->vf[A380X_ELN_TO_LIGHT] == 1.0f);
        click("lights/nose_up"); frames(0.1f); assert(geti("lights/nose_switch") == 2);
        click("lights/nose_down"); click("lights/nose_down"); frames(0.1f);
        assert(geti("lights/nose_switch") == 0 && (int)taxi->value == 0 && gen->vf[A380X_ELN_TO_LIGHT] == 0.0f);
        taxi->value = 1; frames(0.1f); assert(geti("lights/nose_switch") == 1);
        taxi->value = 0; frames(0.1f); assert(geti("lights/nose_switch") == 0);
    }
    /* RWY TURN OFF, WING and LOGO (feedback switches, 0 = bottom): generic lights 1-3; LOGO AUTO only on the
     * ground or with flaps out */
    {
        MockRef *gen = raw("sim/cockpit2/switches/generic_lights_switch"), *ground = raw("sim/flightmodel/failures/onground_any");
        MockRef *rwy = new_ref("a380x/xp12/cockpit/rwy_turn_off"), *wing = new_ref("a380x/xp12/cockpit/wing_lt"),
                *logo = new_ref("a380x/xp12/cockpit/logo_lt"), *flaps = raw("sim/cockpit2/controls/flap_handle_request_ratio");
        double was_ground = ground->value, was_flaps = flaps->value;
        int was_ext = elec_io.ext_connected;   /* airborne for a moment unplugs ground power */
        frames(0.1f);
        assert(gen->vf[A380X_ELN_RWY_LIGHT] == 0.0f && gen->vf[A380X_ELN_WING_LIGHT] == 0.0f && gen->vf[A380X_ELN_LOGO_LIGHT] == 0.0f);
        rwy->value = 1; wing->value = 1; logo->value = 2; frames(0.1f);
        assert(gen->vf[A380X_ELN_RWY_LIGHT] == 1.0f && gen->vf[A380X_ELN_WING_LIGHT] == 1.0f && gen->vf[A380X_ELN_LOGO_LIGHT] == 1.0f);
        logo->value = 1; ground->value = 1; frames(0.1f); assert(gen->vf[A380X_ELN_LOGO_LIGHT] == 1.0f);
        ground->value = 0; flaps->value = 0; frames(0.1f); assert(gen->vf[A380X_ELN_LOGO_LIGHT] == 0.0f);
        flaps->value = 0.3; frames(0.1f); assert(gen->vf[A380X_ELN_LOGO_LIGHT] == 1.0f);
        assert(eln_preset_get(NULL, A380X_PI_RWY_TURNOFF, 0) == 1);
        eln_preset_set(NULL, A380X_PI_RWY_TURNOFF, 0, 0); assert((int)rwy->value == 0);
        rwy->value = wing->value = logo->value = 0; ground->value = was_ground; flaps->value = was_flaps;
        elec_io.ext_connected = was_ext; frames(0.1f);
    }
    /* Pedestal light knobs: MAIN PNL FLOOD LT raises both main panel floods (the brighter of it and the FLOOD knob),
     * PEDESTAL FLOOD LT and AMBIENT LT their own lamps; STORM = everything but the ambient light at full */
    {
        MockRef *gen = raw("sim/cockpit2/switches/generic_lights_switch");
        MockRef *mip = new_ref("a380x/xp12/cockpit/pedestal_glareshield_lt"), *ped = new_ref("a380x/xp12/cockpit/pedestal_flood_lt"),
                *amb = new_ref("a380x/xp12/cockpit/pedestal_ambient_lt"), *flood = new_ref("a380x/xp12/lighting/captain_flood"),
                *storm = new_ref("a380x/xp12/cockpit/storm_lt");
        mip->value = ped->value = amb->value = flood->value = storm->value = 0; frames(0.1f);
        assert(gen->vf[A380X_ELN_FLOOD_CAPT_LIGHT] == 0.0f && gen->vf[A380X_ELN_FLOOD_FO_LIGHT] == 0.0f &&
               gen->vf[A380X_ELN_PEDESTAL_LIGHT] == 0.0f && gen->vf[A380X_ELN_AMBIENT_LIGHT] == 0.0f);
        mip->value = 0.5; flood->value = 0.75; ped->value = 0.25; amb->value = 1; frames(0.1f);
        assert(gen->vf[A380X_ELN_FLOOD_CAPT_LIGHT] == 0.75f && gen->vf[A380X_ELN_FLOOD_FO_LIGHT] == 0.5f &&
               gen->vf[A380X_ELN_PEDESTAL_LIGHT] == 0.25f && gen->vf[A380X_ELN_AMBIENT_LIGHT] == 1.0f && gen->vf[A380X_ELN_DOME_LIGHT] == 0.0f);
        amb->value = 0; storm->value = 1; frames(0.1f);
        assert(gen->vf[A380X_ELN_FLOOD_FO_LIGHT] == 1.0f && gen->vf[A380X_ELN_PEDESTAL_LIGHT] == 1.0f &&
               gen->vf[A380X_ELN_DOME_LIGHT] == 1.0f && gen->vf[A380X_ELN_AMBIENT_LIGHT] == 0.0f);
        mip->value = ped->value = amb->value = flood->value = storm->value = 0; frames(0.1f);
    }
    (void)battery;
}

/* Cold & dark, then the batteries: seconds until the E/WD shows its page; *tested = its test picture was shown. */
static float du_start_s(int *tested)
{
    float t = 0.0f;
    *tested = 0;
    elec_plane_loaded(); eln_plane_loaded(); frames(0.2f);
    assert(geti("du/ewd_state") == A380X_ELN_DU_OFF);
    click("bat1_toggle"); click("bat_ess_toggle");
    while (geti("du/ewd_state") != A380X_ELN_DU_ON && t < 70.0f) {
        frames(0.05f); t += 0.05f;
        if (geti("du/ewd_state") == A380X_ELN_DU_SELFTEST) *tested = 1;
    }
    return t;
}
/* DMC Self Test Time of the flyPad's Realism page */
static void test_saved_selftest(void)
{
    int tested;
    float t = du_start_s(&tested);                              /* nothing saved: 40 s as before */
    assert(getf("settings/du_selftest_s") == 40.0f && tested && t > 40.2f && t < 40.9f);
    flypad_save("CONFIG_SELF_TEST_TIME", "0"); t = du_start_s(&tested);
    assert(getf("settings/du_selftest_s") == 0.0f && !tested && t < 0.9f);
    flypad_save("CONFIG_SELF_TEST_TIME", "5"); t = du_start_s(&tested);
    assert(getf("settings/du_selftest_s") == 5.0f && tested && t > 5.2f && t < 5.9f);
    flypad_save("CONFIG_SELF_TEST_TIME", "12"); t = du_start_s(&tested);
    assert(getf("settings/du_selftest_s") == 40.0f && tested && t > 40.2f && t < 40.9f);
    /* another writer of the dataref keeps its value until the pilot chooses another time; other texts do nothing */
    XPLMSetDataf(pub("settings/du_selftest_s"), 20.0f);
    flypad_save("EFB_LANGUAGE", "en"); frames(0.1f); assert(getf("settings/du_selftest_s") == 20.0f);
    flypad_save("CONFIG_SELF_TEST_TIME", "7"); frames(0.1f); assert(getf("settings/du_selftest_s") == 20.0f);
    flypad_save("CONFIG_SELF_TEST_TIME", "5"); frames(0.1f); assert(getf("settings/du_selftest_s") == 5.0f);
    /* a running self-test is not cut short */
    elec_plane_loaded(); eln_plane_loaded(); frames(0.2f);
    click("bat1_toggle"); click("bat_ess_toggle"); frames(2.0f);
    flypad_save("CONFIG_SELF_TEST_TIME", "0"); frames(3.0f); assert(geti("du/ewd_state") == A380X_ELN_DU_SELFTEST);
    frames(1.0f); assert(geti("du/ewd_state") == A380X_ELN_DU_ON);
    flypad_save("CONFIG_SELF_TEST_TIME", "12"); frames(0.1f); assert(getf("settings/du_selftest_s") == 40.0f);
    assert(!flypad_saves);
}

static void test_presets_and_reload(void)
{
    MockRef *strobe = raw("sim/cockpit2/switches/strobe_lights_on"), *pumps = raw("sim/cockpit2/engine/actuators/fuel_pump_on");
    char text[64];
    int frames_run;
    /* reload with engines stopped: cold & dark again (panel reset + network spawn) */
    elec_plane_loaded(); eln_plane_loaded(); frames(0.2f);
    assert(geti("spawn_mode") == A380X_ELN_SPAWN_COLD_DARK && !geti("pb/bat1") && !geti("ext/connected"));
    assert(geti("external_logic") && !geti("bus/dc_ess_powered"));
    /* flyPad TURNAROUND, expedited: batteries, GPU, EXT, APU, ADIRS, lights, fuel pumps */
    XPLMSetDatai(pub("preset/expedited"), 1);
    {   /* the overhead pushbuttons of the other pumps, RCDR GND CTL and the EMER EXIT LT switch (other modules') */
        int i;
        for (i = 0; i < A380X_PF_COUNT; ++i) new_ref(eln_fuel_pbs[i]);
        new_ref("a380x/xp12/ovhd/pb/rcdr_gnd_ctl"); new_ref("a380x/xp12/cockpit/emer_exit_lt");
        XPLMCreateCommand("a380x/xp12/fire/test", "");
    }
    click("preset/2");
    assert(geti("preset/active") == 2 && geti("preset/step_count") > 20);
    for (frames_run = 0; frames_run < 400 && geti("preset/active"); ++frames_run) {
        frames(0.05f);
        if (raw("sim/cockpit2/electrical/APU_starter_switch")->value == 2) raw("sim/cockpit2/electrical/APU_N1_percent")->value = 100.0;
    }
    assert(!geti("preset/active") && geti("preset/done") == 2);
    assert(geti("pb/bat1") && geti("pb/bat_apu") && geti("ext/connected") && geti("pb/ext1") && geti("pb/ext4"));
    assert(adirs.unit[0].mode == A380X_ADIRS_NAV && adirs.unit[2].mode == A380X_ADIRS_NAV);
    assert(pumps->vi[0] == 1 && pumps->vi[3] == 1 && strobe->vi[0] == 0 && geti("a380x/xp12/apu/avail"));
    {   /* all of them, EMER EXIT LT ARM, RCDR GND CTL ON, the logo light's switch AUTO; off again with COLD & DARK */
        MockCommand *test = XPLMFindCommand("a380x/xp12/fire/test");
        int i, on = 0;
        for (i = 0; i < A380X_PF_COUNT; ++i) on += (int)raw(eln_fuel_pbs[i])->value;
        assert(on == 16 && raw("a380x/xp12/ovhd/pb/rcdr_gnd_ctl")->value == 1 && raw("a380x/xp12/cockpit/emer_exit_lt")->value == 1);
        assert(raw("a380x/xp12/cockpit/logo_lt")->value == 1 && raw("sim/cockpit2/switches/navigation_lights_on")->value == 1);
        raw("a380x/xp12/cockpit/logo_lt")->value = 0; assert(eln_preset_get(NULL, A380X_PI_NAV_LOGO, 0) == -1);
        raw("a380x/xp12/cockpit/logo_lt")->value = 2; eln_preset_set(NULL, A380X_PI_NAV_LOGO, 0, 1);
        assert(raw("a380x/xp12/cockpit/logo_lt")->value == 2);   /* ON stays ON */
        assert(!test->begun);   /* expedited: no fire test */
        click("preset/1");
        for (frames_run = 0; frames_run < 1600 && geti("preset/active"); ++frames_run) frames(0.05f);   /* the APU cools down for 60 s */
        for (on = i = 0; i < A380X_PF_COUNT; ++i) on += (int)raw(eln_fuel_pbs[i])->value;
        assert(!geti("preset/active") && geti("preset/done") == 1 && on == 0 && pumps->vi[0] == 0 && pumps->vi[3] == 0);
        assert(raw("a380x/xp12/ovhd/pb/rcdr_gnd_ctl")->value == 0 && raw("a380x/xp12/cockpit/emer_exit_lt")->value == 0);
        assert(raw("a380x/xp12/cockpit/logo_lt")->value == 0 && raw("sim/cockpit2/switches/navigation_lights_on")->value == 0);
        /* normal loading tests the fire detection once; stopping the preset lets the pushbutton go */
        XPLMSetDatai(pub("preset/expedited"), 0);
        eln_preset_set(NULL, A380X_PI_FIRE_TEST, A380X_PFT_PRESS, 1); assert(test->begun && eln_preset_get(NULL, A380X_PI_FIRE_TEST, A380X_PFT_PRESS) == 1);
        frames(0.05f); assert(!test->begun && eln_preset_get(NULL, A380X_PI_FIRE_TEST, A380X_PFT_PRESS) == 0);
        eln_preset_set(NULL, A380X_PI_FIRE_TEST, A380X_PFT_PRESS, 1); eln_preset_set(NULL, A380X_PI_FIRE_TEST, A380X_PFT_RELEASE, 0);
        assert(!test->begun && eln_preset_get(NULL, A380X_PI_FIRE_TEST, A380X_PFT_PRESS) == 1);
        eln_preset_set(NULL, A380X_PI_FIRE_TEST, A380X_PFT_DONE, 0); assert(eln_preset_get(NULL, A380X_PI_FIRE_TEST, A380X_PFT_PRESS) == 0);
        /* another preset is tapped during the test: let go at once */
        click("preset/2"); eln_preset_set(NULL, A380X_PI_FIRE_TEST, A380X_PFT_PRESS, 1); assert(geti("preset/active") == 2 && test->begun);
        click("preset/1"); assert(geti("preset/active") == 1 && !test->begun);
        click("preset/1"); assert(!geti("preset/active"));
        /* "Fast loading" switched on while a preset runs: that one gets faster */
        click("preset/2");
        for (i = 0; i < 40; ++i) frames(0.05f);
        assert(geti("preset/active") == 2);
        XPLMSetDatai(pub("preset/expedited"), 1);
        for (frames_run = 0; frames_run < 40 && geti("preset/active"); ++frames_run) {
            frames(0.05f);
            if (raw("sim/cockpit2/electrical/APU_starter_switch")->value == 2) raw("sim/cockpit2/electrical/APU_N1_percent")->value = 100.0;
        }
        assert(!geti("preset/active") && geti("preset/done") == 2);
    }
    /* and powered again, as the checks below expect */
    click("preset/2");
    for (frames_run = 0; frames_run < 400 && geti("preset/active"); ++frames_run) {
        frames(0.05f);
        if (raw("sim/cockpit2/electrical/APU_starter_switch")->value == 2) raw("sim/cockpit2/electrical/APU_N1_percent")->value = 100.0;
    }
    assert(!geti("preset/active") && geti("preset/done") == 2);
    assert(raw("sim/cockpit2/bleedair/actuators/apu_bleed")->value == 1);
    assert(XPLMGetDatab(pub("preset/step_name"), text, 0, sizeof(text)) > 0 && strstr(text, "DONE"));
    /* presets are refused in flight */
    raw("sim/flightmodel/failures/onground_any")->value = 0; click("preset/1"); assert(!geti("preset/active"));
    raw("sim/flightmodel/failures/onground_any")->value = 1;
    /* reload with the engines running: READY spawn (late detection after the load message) */
    engines(0.0f, 0.0f, 0);
    elec_plane_loaded(); eln_plane_loaded();
    assert(geti("spawn_mode") == A380X_ELN_SPAWN_COLD_DARK);
    engines(25.0f, 70.0f, 1); frames(0.2f);
    assert(geti("spawn_mode") == A380X_ELN_SPAWN_READY && spawn_changes == 1);
    /* every engine reads its own element (READY FOR TAXI waits on ENG 2-4 too) */
    raw("sim/flightmodel/engine/ENGN_running")->vi[2] = 0;
    assert(eln_eng_running(0) && eln_eng_running(1) && !eln_eng_running(2) && eln_eng_running(3));
    raw("sim/flightmodel/engine/ENGN_running")->vi[2] = 1;
    assert(geti("pb/bat1") && geti("pb/bat2") && geti("bus/ac1_powered") && geti("contactor/990XU1"));
    assert(geti("du/capt_pfd_state") == A380X_ELN_DU_ON && geti("du/ewd_state") == A380X_ELN_DU_ON);
    assert(!getf("lamp/gen1_upper") && raw("sim/cockpit2/electrical/generator_on")->vi[3] == 1);
    /* ready spawn directly from the load message */
    elec_plane_loaded(); eln_plane_loaded();
    assert(geti("spawn_mode") == A380X_ELN_SPAWN_READY && a380x_power_du_on(A380X_ELN_DU_FO_PFD, 0));
    /* new flight: plugins load before X-Plane puts the aircraft on the ground -> READY at load, then cold &
     * dark (batteries OFF) once the spawn checks end on the ground with the engines stopped */
    engines(0.0f, 0.0f, 0);
    raw("sim/flightmodel/failures/onground_any")->value = 0;
    spawn_changes = 0;
    elec_plane_loaded(); eln_plane_loaded();
    assert(geti("spawn_mode") == A380X_ELN_SPAWN_READY && geti("pb/bat1"));
    raw("sim/flightmodel/failures/onground_any")->value = 1;
    frames(1.0f);
    assert(geti("spawn_mode") == A380X_ELN_SPAWN_READY && !spawn_changes);
    frames(4.0f);
    assert(geti("spawn_mode") == A380X_ELN_SPAWN_COLD_DARK && spawn_changes == 1);
    assert(!geti("pb/bat1") && !geti("pb/bat2") && !geti("pb/bat_ess") && !geti("pb/bat_apu") && !geti("ext/connected"));
    /* disable stops a running preset; the CDS overlay hook is the renderer's (stubbed here) */
    click("preset/3"); assert(geti("preset/active") == 3); eln_disable(); assert(!geti("preset/active"));
    assert(!cds_overlay(A380X_ELN_DU_EWD, 0, 0, 768, 1024));
    /* shutdown releases everything and hands the panel back */
    eln_shutdown();
    assert(!a380x_power.available && !geti("external_logic") && !XPLMFindDataRef("a380x/xp12/elec/bus/ac1_powered"));
    assert(!((MockCommand *)XPLMFindCommand("sim/electrical/battery_1_toggle"))->callback);
    elec_shutdown();
}

/* The ram air turbine (docs/RAT.md) as X-Plane sees it: never by itself on the ground, out in the air without main power,
 * MAN ON a press, stowed on the ground by the command and by every preset, in its bay after another airport is chosen. */
static void test_rat(void)
{
    MockRef *ground = raw("sim/flightmodel/failures/onground_any"), *ias = raw("sim/flightmodel/position/equivalent_airspeed");
    MockRef *gen = raw("sim/cockpit2/switches/generic_lights_switch"), *nav = raw("sim/operation/failures/rel_lites_nav");
    MockRef *beacon = raw("sim/operation/failures/rel_lites_beac"), *storm = raw("a380x/xp12/cockpit/storm_lt") ? raw("a380x/xp12/cockpit/storm_lt") : new_ref("a380x/xp12/cockpit/storm_lt");
    int i;
    float turned;
    /* cold & dark at the gate: the doors stay shut, also in a storm */
    engines(0.0f, 0.0f, 0); ground->value = 1; ias->value = 0.0;
    assert(elec_init() && eln_init());
    log_text[0] = 0;
    frames(8.0f); ias->value = 60.0; frames(8.0f); ias->value = 0.0;
    assert(geti("spawn_mode") == A380X_ELN_SPAWN_COLD_DARK && getf("rat/stow_ratio") == 0.0f && geti("rat/state") == 0 && !geti("rat/can_stow"));
    /* engines running, take-off, cruise */
    engines(70.0f, 85.0f, 1); elec_plane_loaded(); eln_plane_loaded(); frames(6.0f);
    assert(geti("spawn_mode") == A380X_ELN_SPAWN_READY && geti("bus/ac1_powered"));
    ground->value = 0; ias->value = 250.0; frames(20.0f);
    assert(geti("rat/state") == 0 && !strstr(log_text, "RAT"));
    nav->value = 0; beacon->value = 3;   /* the pilot armed a failure of the beacon (at a speed) */
    raw("sim/operation/failures/rel_lites_taxi")->value = 6;   /* and the taxi light has failed */
    storm->value = 1; frames(0.1f);
    assert(gen->vf[A380X_ELN_FLOOD_FO_LIGHT] == 1.0f && gen->vf[A380X_ELN_PEDESTAL_LIGHT] == 1.0f);
    /* all four engines out: it comes out by itself, is faster in faster air, and feeds the essential buses */
    engines(0.0f, 0.0f, 0); frames(3.2f);
    assert(geti("rat/state") >= 1 && getf("rat/stow_ratio") > 0.0f && !geti("rat/can_stow"));
    frames(6.0f);
    assert(geti("rat/state") == 2 && getf("rat/stow_ratio") == 1.0f && strstr(log_text, "RAT extends"));
    assert(geti("bus/ac_ess_powered") && geti("bus/dc_ess_powered") && geti("bus/dc_ess_inflt_powered") && geti("bus/ac_emer_powered"));
    assert(!geti("bus/ac1_powered") && !geti("bus/ac2_powered") && !geti("bus/ac3_powered") && !geti("bus/ac4_powered") && !geti("bus/dc2_powered"));
    assert(a380x_power_du_on(A380X_ELN_DU_CAPT_PFD, 0) && !a380x_power_du_on(A380X_ELN_DU_FO_PFD, 1) && !a380x_power_du_on(A380X_ELN_DU_SD, 1));
    assert(getf("rat/rpm") > 3000.0f && getf("rat/blur_ratio") > 0.6f);
    turned = getf("rat/rotor_deg"); frames(0.05f); assert(getf("rat/rotor_deg") != turned);
    /* lights: the captain's flood and the dome stay, X-Plane's outside lights go dark */
    assert(gen->vf[A380X_ELN_FLOOD_CAPT_LIGHT] == 1.0f && gen->vf[A380X_ELN_DOME_LIGHT] == 1.0f && gen->vf[A380X_ELN_FLOOD_FO_LIGHT] == 0.0f &&
           gen->vf[A380X_ELN_PEDESTAL_LIGHT] == 0.0f && nav->value == 6);
    /* the command does nothing in flight */
    click("rat_stow"); frames(2.0f); assert(geti("rat/state") == 2);
    /* slower air, slower turbine; too slow for its generator */
    ias->value = 100.0; frames(8.0f); i = (int)getf("rat/rpm"); assert(!geti("bus/ac_ess_powered"));
    ias->value = 60.0; frames(8.0f); assert(getf("rat/rpm") < (float)i && getf("rat/rpm") > 0.0f);
    assert(geti("bus/dc_ess_powered"));   /* the batteries take over */
    /* engines again: main power back, lights back, the turbine stays out */
    ias->value = 250.0; engines(70.0f, 85.0f, 1); frames(6.0f);
    assert(geti("bus/ac1_powered") && geti("rat/state") == 2 && nav->value == 0 && gen->vf[A380X_ELN_FLOOD_FO_LIGHT] == 1.0f);
    assert(raw("sim/operation/failures/rel_lites_strobe")->value == 0 && beacon->value == 3 && raw("sim/operation/failures/rel_lites_taxi")->value == 6);
    beacon->value = raw("sim/operation/failures/rel_lites_taxi")->value = 0;
    storm->value = 0;
    /* landed: it stands still; stowed only when the aircraft stands */
    ground->value = 1; ias->value = 0.0; raw("sim/flightmodel/position/groundspeed")->value = 8.0; frames(2.0f);
    click("rat_stow"); frames(2.0f); assert(geti("rat/state") == 2 && !geti("rat/can_stow"));
    raw("sim/flightmodel/position/groundspeed")->value = 0.0; frames(0.1f); assert(geti("rat/can_stow"));
    frames(20.0f); turned = getf("rat/rotor_deg"); frames(1.0f); assert(getf("rat/rotor_deg") == turned && getf("rat/rpm") == 0.0f);
    click("rat_stow"); frames(1.0f); assert(geti("rat/state") == 3 && !geti("rat/can_stow"));
    frames(14.0f); assert(geti("rat/state") == 0 && getf("rat/stow_ratio") == 0.0f && strstr(log_text, "RAT stowed"));
    /* engines off after the flight, batteries off, wind: it stays in */
    engines(0.0f, 0.0f, 0); frames(10.0f);
    assert(geti("rat/state") == 0);
    click("bat1_toggle"); click("bat2_toggle"); click("bat_ess_toggle"); click("bat_apu_toggle"); ias->value = 50.0; frames(10.0f);
    assert(!geti("bus/dc_ess_powered") && geti("rat/state") == 0);
    ias->value = 0.0;
    /* the guarded MAN ON on the ground: the pilot's wish, one press, then a preset takes it in again */
    click("rat_man_on_press"); frames(1.0f); assert(geti("rat/state") == 0);   /* under its guard */
    click("rat_man_on_cover_open"); frames(0.5f); click("rat_man_on_press"); frames(0.1f);
    assert(geti("rat/state") == 1 && !geti("pb/rat_man_on"));
    frames(3.0f); assert(geti("rat/state") == 2 && getf("rat/rpm") == 0.0f && strstr(log_text, "MAN ON on the ground"));
    click("preset/1"); assert(geti("preset/active") == 1 || geti("preset/done") == 1);
    frames(14.0f); assert(geti("rat/state") == 0);
    frames(3.0f); assert(geti("rat/state") == 0);   /* the press is not remembered */
    if (geti("preset/active")) click("preset/1");
    /* another airport chosen with the turbine out: in its bay at once, and it does not come out again */
    click("rat_man_on_press"); frames(3.0f); assert(geti("rat/state") == 2);
    eln_new_flight(); frames(0.1f); assert(geti("rat/state") == 0 && getf("rat/stow_ratio") == 0.0f);
    frames(8.0f); assert(geti("rat/state") == 0);
    /* FlyByWire owns the electrics: its first seconds without power are no loss, a real one is, and power back ends it */
    engines(70.0f, 85.0f, 1); elec_plane_loaded(); eln_plane_loaded();
    fbw_owns = 1; fbw_bus = 0.0; ground->value = 0; ias->value = 250.0;
    frames(12.0f); assert(geti("rat/state") == 0);
    fbw_bus = 1.0; frames(5.0f); assert(geti("rat/state") == 0 && geti("bus/ac1_powered"));
    fbw_bus = 0.0; frames(1.0f); assert(geti("rat/state") == 0);   /* a change-over */
    fbw_bus = 1.0; frames(5.0f); assert(geti("rat/state") == 0);
    fbw_bus = 0.0; frames(8.0f); assert(geti("rat/state") == 2 && geti("bus/dc_ess_powered") && geti("bus/ac_ess_powered") && !geti("bus/ac1_powered"));
    fbw_bus = 1.0; frames(1.0f); assert(geti("bus/ac1_powered") && geti("bus/dc2_powered"));
    fbw_owns = 0;
    /* a flight ends on the turbine and the next one starts at a gate, batteries still AUTO: nothing is left of the emergency */
    engines(0.0f, 0.0f, 0); frames(8.0f); assert(geti("emer/config") && geti("rat/state") == 2);
    ground->value = 1; ias->value = 0.0; eln_new_flight(); frames(15.0f);
    assert(!geti("emer/config") && !geti("emer/tefo") && geti("rat/state") == 0 && nav->value == 0);
    assert(geti("bus/dc_ess_powered") && !geti("bus/dc_ess_inflt_powered") && !geti("contactor/14PH") && !a380x_power_du_on(A380X_ELN_DU_CAPT_PFD, 1));
    ground->value = 0; ias->value = 250.0; engines(70.0f, 85.0f, 1); frames(6.0f); assert(geti("rat/state") == 0);
    /* disabled while dark: X-Plane's lights are given back */
    engines(0.0f, 0.0f, 0); frames(8.0f); assert(nav->value == 6);
    eln_disable(); assert(nav->value == 0);
    eln_shutdown(); elec_shutdown();
    ground->value = 1; ias->value = 0.0;
}

int main(int argc, char **argv)
{
    int n;
    stock_world();
    if (argc > 1 && !strcmp(argv[1], "--contracts")) {
        assert(elec_init() && eln_init());
        for (n = 0; n < command_count; ++n)
            if (!strncmp(mock_commands[n].name, "a380x/", 6) && mock_commands[n].callback && mock_commands[n].callback == eln_command_handler)
                printf("C %s\n", mock_commands[n].name);
        for (n = 0; n < eln_ref_count; ++n) printf("D %s\n", eln_refs[n].name);
        for (n = 0; n < ENR_COUNT; ++n) printf("R %s\n", eln_raw_names[n]);
        for (n = 0; n < (int)(sizeof(eln_intercepts) / sizeof(eln_intercepts[0])); ++n) printf("I %s\n", eln_intercepts[n].name);
        eln_shutdown(); elec_shutdown();
        return 0;
    }
    test_cold_dark_power_up();
    test_hardware_failures_pause();
    test_saved_selftest();
    test_presets_and_reload();
    test_rat();
    /* registration failure: the network stays off, the panel keeps working */
    assert(elec_init());
    fail_registration_after = 5; assert(!eln_init()); fail_registration_after = -1;
    assert(!a380x_power.available && !geti("external_logic"));
    elec_shutdown();
    puts("A380 ELEC network adapter: spawn, cold & dark power-up, stock slaving, interception, failures, pause, APU, the flyPad's self-test time, presets, reload and the RAT passed");
    return 0;
}
