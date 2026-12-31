/* SPDX-License-Identifier: GPL-3.0-or-later
 * Loads the real A380XWasm.xpl (macOS) the way X-Plane does, with the XPLM functions it imports provided here,
 * a dataref store (an A380 airborne at 250 kt / 10,000 ft, engines running) and a stand-in for A380XAvionics'
 * flight law (a380x/xp12/fbw/enabled + the a380x/xp12/fbw/toggle command, which releases override_artstab when
 * switched off and runs again when FlyByWire's flight-control bit falls, as the C plugin does).
 * Checks: the plugin starts the four modules, FlyByWire takes the flight controls (C law off, override_artstab
 * owned), half right stick makes X-Plane's roll order (yoke + artstab) positive = right roll through the real
 * simvars.lua mapping, the L:var datarefs work, and on disable everything is handed back (C law on, override 0).
 * The takeover (config.json "owns", systems.lua, docs/WASM_TAKEOVER_PLAN.md): a380x/wasm/owns publishes the configured
 * systems once the modules run; FlyByWire's throttle reaches X-Plane (override_throttles, ENGN_thro_use); X-Plane's fuel
 * load becomes FlyByWire's and comes back (no jump to the flight file's levels); the brake and trim outputs are written;
 * the link messages (L:var get / delta) answer; systems.lua and simvars.lua run without errors. The overhead's switches
 * (docs/SWITCH_EFFECTS.md): knob, X BLEED, FIRE pushbutton, manual cabin V/S and a fuel transfer reach FlyByWire's systems.
 * Fuel that the flyPad, a situation or X-Plane's menu loads stays on board, at once and in the small steps of a refuelling.
 *   cc -o test_plugin_host test_plugin_host.c -Wl,-export_dynamic
 *   ./test_plugin_host <A380XWasm.xpl> <aircraft folder holding plugins/A380XWasm>
 */
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *XPLMDataRef;
typedef int (*geti_f)(void *);
typedef float (*getf_f)(void *);
typedef double (*getd_f)(void *);
typedef void (*setd_f)(void *, double);
typedef float (*loop_f)(float, float, int, void *);
typedef int (*cmd_f)(void *, int, void *);
typedef struct { int size, phase; loop_f cb; void *refcon; } FlightLoopParams;

static const char *aircraft;
static loop_f loop_cb;
static void *loop_refcon;
static int loops_created, loops_destroyed;
static double now;

/* ---- datarefs owned by "X-Plane" ---- */
#define MAX_REF 1024
typedef struct { char name[128]; int array; float v[32]; } Ref;
static Ref refs[MAX_REF];
static int nrefs;
static Ref *ref(const char *name) {
    for (int i = 0; i < nrefs; ++i) if (!strcmp(refs[i].name, name)) return &refs[i];
    if (nrefs >= MAX_REF) return NULL;
    Ref *r = &refs[nrefs++];
    snprintf(r->name, sizeof(r->name), "%s", name);
    r->array = strstr(name, "ENGN_") || strstr(name, "engines/") || strstr(name, "indicators/") || strstr(name, "gear/") ||
               strstr(name, "actuators/") || strstr(name, "acf_tank") || strstr(name, "m_fuel") || strstr(name, "POINT_") ||
               strstr(name, "engine/fire_pushbutton") || strstr(name, "xp12/fuel/");
    return r;
}
static void set(const char *name, float v) { Ref *r = ref(name); for (int i = 0; i < 32; ++i) r->v[i] = v; }

/* ---- datarefs the plugin registers ---- */
#define MAX_ACC 8192
static struct { char name[160]; geti_f gi; getf_f gf; getd_f gd; setd_f sd; void *ref; int live; } acc[MAX_ACC];
static int nacc, unregistered;
static int find_acc(const char *name) {
    for (int i = 0; i < nacc; ++i) if (acc[i].live && !strcmp(acc[i].name, name)) return i;
    return -1;
}

/* ---- commands ---- */
typedef struct { char name[128]; cmd_f h; void *refcon; } Cmd;
static Cmd cmds[16];
static int ncmds;
static int c_law_toggles, c_law_on = 1;      /* a380x/xp12/fbw/enabled says that the C laws exist: it stays 1 when they are off */

static int lua_errors, log_lines;
void XPLMDebugString(const char *s) {
    fputs(s, stdout); ++log_lines;
    if (strstr(s, "systems.lua inputs") || strstr(s, "systems.lua outputs") || strstr(s, "systems.lua events.") ||
        strstr(s, "simvars.lua ") || strstr(s, "systems.lua not loaded")) ++lua_errors;
}
void XPLMEnableFeature(const char *f, int on) { (void)f; (void)on; }
/* X-Plane's datarefs always exist here; the aircraft's own (a380x/...) only when the test set them */
XPLMDataRef XPLMFindDataRef(const char *name) {
    if (!strncmp(name, "a380x/", 6)) {
        for (int i = 0; i < nrefs; ++i) if (!strcmp(refs[i].name, name)) return &refs[i];
        return NULL;
    }
    return ref(name);
}
int XPLMGetDataRefTypes(XPLMDataRef r) { return ((Ref *)r)->array ? 8 : 2; }
int XPLMGetDatai(XPLMDataRef r) { return (int)((Ref *)r)->v[0]; }
float XPLMGetDataf(XPLMDataRef r) { return ((Ref *)r)->v[0]; }
double XPLMGetDatad(XPLMDataRef r) { return ((Ref *)r)->v[0]; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int o, int n) { if (!v) return 32; for (int i = 0; i < n && o + i < 32; ++i) v[i] = ((Ref *)r)->v[o + i]; return n; }
int XPLMGetDatavi(XPLMDataRef r, int *v, int o, int n) { if (!v) return 32; for (int i = 0; i < n && o + i < 32; ++i) v[i] = (int)((Ref *)r)->v[o + i]; return n; }
void XPLMSetDatai(XPLMDataRef r, int v) { ((Ref *)r)->v[0] = (float)v; }
void XPLMSetDataf(XPLMDataRef r, float v) { ((Ref *)r)->v[0] = v; }
void XPLMSetDatad(XPLMDataRef r, double v) { ((Ref *)r)->v[0] = (float)v; }
void XPLMSetDatavf(XPLMDataRef r, float *v, int o, int n) { for (int i = 0; i < n && o + i < 32; ++i) ((Ref *)r)->v[o + i] = v[i]; }
void XPLMSetDatavi(XPLMDataRef r, int *v, int o, int n) { for (int i = 0; i < n && o + i < 32; ++i) ((Ref *)r)->v[o + i] = (float)v[i]; }
float XPLMGetElapsedTime(void) { return (float)now; }
void XPLMGetNthAircraftModel(int i, char *file, char *path) {
    (void)i;
    strcpy(file, "A380X-XP12.acf");
    snprintf(path, 512, "%s/A380X-XP12.acf", aircraft);
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, int types, int writable, geti_f gi, void *si, getf_f gf, void *sf, getd_f gd,
                                     setd_f sd, void *a, void *b, void *c, void *d, void *e, void *f, void *rr, void *wr) {
    (void)types; (void)writable; (void)si; (void)sf; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)wr;
    if (nacc >= MAX_ACC) return NULL;
    snprintf(acc[nacc].name, sizeof(acc[nacc].name), "%s", name);
    acc[nacc].gi = gi; acc[nacc].gf = gf; acc[nacc].gd = gd; acc[nacc].sd = sd; acc[nacc].ref = rr; acc[nacc].live = 1;
    ++nacc;
    return &acc[nacc - 1];
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { ((typeof(&acc[0]))r)->live = 0; ++unregistered; }
void *XPLMCreateFlightLoop(FlightLoopParams *p) { loop_cb = p->cb; loop_refcon = p->refcon; ++loops_created; return (void *)0x2000; }
void XPLMScheduleFlightLoop(void *id, float interval, int rel) { (void)id; (void)interval; (void)rel; }
void XPLMDestroyFlightLoop(void *id) { (void)id; ++loops_destroyed; loop_cb = NULL; }
void *XPLMFindCommand(const char *name) {
    for (int i = 0; i < ncmds; ++i) if (!strcmp(cmds[i].name, name)) return &cmds[i];
    if (!strcmp(name, "a380x/xp12/fbw/toggle")) { snprintf(cmds[ncmds].name, 128, "%s", name); return &cmds[ncmds++]; }
    return NULL;
}
void *XPLMCreateCommand(const char *name, const char *desc) { (void)desc; snprintf(cmds[ncmds].name, 128, "%s", name); return &cmds[ncmds++]; }
void XPLMRegisterCommandHandler(void *c, cmd_f h, int before, void *refcon) { (void)before; ((Cmd *)c)->h = h; ((Cmd *)c)->refcon = refcon; }
void XPLMUnregisterCommandHandler(void *c, cmd_f h, int before, void *refcon) { (void)h; (void)before; (void)refcon; ((Cmd *)c)->h = NULL; }
void XPLMCommandBegin(void *c) { (void)c; }
void XPLMCommandEnd(void *c) { (void)c; }
void XPLMCommandOnce(void *c) {
    Cmd *k = c;
    if (!strcmp(k->name, "a380x/xp12/fbw/toggle")) {   /* the C law: toggled; releases its override when off */
        c_law_on = !c_law_on;
        if (!c_law_on) set("sim/operation/override/override_artstab", 0);
        ++c_law_toggles;
    } else if (k->h) { k->h(c, 0, k->refcon); k->h(c, 2, k->refcon); }
}

/* A380XAvionics: its laws run again when the flight-control bit falls (a380x_fctl.inc, wasm_gave) */
static void avionics_frame(int plugin_enabled)
{
    static int owned;
    int k = find_acc("a380x/wasm/owns"), now_owned = plugin_enabled && k >= 0 && (acc[k].gi(acc[k].ref) & 1);
    if (owned && !now_owned) c_law_on = 1;
    owned = now_owned;
}
static void frames(int n)
{
    for (int f = 0; f < n; ++f) {
        avionics_frame(1);
        now += 1.0 / 30; loop_cb(1.0f / 30, 1.0f / 30, f, loop_refcon);
    }
}

/* One L:var of the running modules; ARINC words as their number. */
static double lvar(void (*receive)(int, int, void *), const char *name) {
    struct { unsigned size; int found; const char *name; double value; } q = {sizeof(q), 0, name, 0};
    receive(0, 0x0A380F04, &q);
    if (q.found && q.value >= 4294967296.0) { unsigned bits = (unsigned)(unsigned long long)q.value; float v; memcpy(&v, &bits, sizeof(v)); return v; }
    return q.found ? q.value : -1e9;
}
/* What the overhead's switches do in FlyByWire's systems through systems.lua. */
static int switches_work(void (*receive)(int, int, void *)) {
    Ref *fire = ref("a380x/xp12/engine/fire_pushbutton"), *flow = ref("a380x/xp12/fuel/transfer_kgs"), *tank = ref("a380x/xp12/fuel/fbw_tank_kg");
    double knob, open, closed, gen, gen_back, vs, outer, moved;
    int prv;
    set("a380x/xp12/cockpit/cockpit_temp", 1); frames(3); knob = lvar(receive, "A32NX_OVHD_COND_CKPT_SELECTOR_KNOB");
    set("a380x/xp12/cockpit/xbleed", 2); frames(90); open = lvar(receive, "A32NX_PNEU_XBLEED_VALVE_C_OPEN");
    set("a380x/xp12/cockpit/xbleed", 0); frames(90); closed = lvar(receive, "A32NX_PNEU_XBLEED_VALVE_C_OPEN");
    set("a380x/xp12/cockpit/xbleed", 1);
    fire->v[0] = 1; frames(150);
    gen = lvar(receive, "A32NX_ELEC_ENG_GEN_1_POTENTIAL"); prv = lvar(receive, "A32NX_PNEU_ENG_1_PR_VALVE_OPEN") == 0 && lvar(receive, "A32NX_PNEU_ENG_2_PR_VALVE_OPEN") == 1;
    fire->v[0] = 0; frames(150); gen_back = lvar(receive, "A32NX_ELEC_ENG_GEN_1_POTENTIAL");
    set("a380x/xp12/ovhd/pb/press_man_vs", 1); set("a380x/xp12/air/cabin_vs_target_fpm", -400); frames(300); vs = lvar(receive, "A32NX_PRESS_CABIN_VS_B1");
    set("a380x/xp12/ovhd/pb/press_man_vs", 0);
    outer = tank->v[0]; flow->v[0] = -2; flow->v[1] = 2; frames(300); flow->v[0] = flow->v[1] = 0; moved = outer - tank->v[0];
    printf("switches: CKPT knob %.0f, X BLEED OPEN %.0f CLOSE %.0f, ENG 1 FIRE gen %.0f V (back %.0f V) bleed off %d, cabin V/S %.0f ft/min, outer tank -%.1f kg in 10 s\n",
           knob, open, closed, gen, gen_back, prv, vs, moved);
    return knob == 300 && open == 1 && closed == 0 && gen == 0 && gen_back > 100 && prv && fabs(vs + 400) < 60 && moved > 15 && moved < 25;
}

/* What the flyPad's fuel page does: total kg in X-Plane's tanks, by the tank ratios of the ACF. */
static float loaded(void) { float kg = 0; for (int i = 0; i < 8; ++i) kg += ref("sim/flightmodel/weight/m_fuel")->v[i]; return kg; }
static void load_fuel(float kg) {
    static const float ratio[8] = {0.30f, 0.078f, 0.22f, 0.22f, 0.078f, 0.023f, 0.023f, 0.058f};
    for (int i = 0; i < 8; ++i) ref("sim/flightmodel/weight/m_fuel")->v[i] = kg * ratio[i];
}
static int loading_works(void) {
    float at_once, steps, last;
    int lines = log_lines;
    load_fuel(90000); frames(60); at_once = loaded();
    set("sim/flightmodel2/engines/engine_is_burning_fuel", 0); set("sim/cockpit2/engine/actuators/mixture_ratio", 0); frames(30);
    load_fuel(60000); frames(30);
    for (int k = 0; k < 600; ++k) { load_fuel(loaded() + 0.8f); frames(1); }      /* real time at 60 pictures per second */
    steps = loaded(); load_fuel(60500); frames(30); last = loaded(); lines = log_lines - lines;
    set("sim/flightmodel2/engines/engine_is_burning_fuel", 1); set("sim/cockpit2/engine/actuators/mixture_ratio", 1); frames(30);
    printf("loading: 90000 kg at once -> %.0f, 60000 kg and 600 steps of 0.8 kg -> %.0f, 60500 kg -> %.0f, %d lines in the log\n", at_once, steps, last, lines);
    return fabsf(at_once - 90000) < 50 && fabsf(steps - 60480) < 5 && fabsf(last - 60500) < 5 && lines < 10;
}

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: %s <A380XWasm.xpl> <aircraft folder>\n", argv[0]); return 2; }
    aircraft = argv[2];
    /* an A380 airborne, engines running, C law on and owning the override (as A380XAvionics before we take over) */
    set("sim/flightmodel/position/indicated_airspeed", 250); set("sim/flightmodel/position/true_airspeed", 146.6f);
    set("sim/flightmodel/position/groundspeed", 146.6f); set("sim/flightmodel/misc/machno", 0.44f);
    set("sim/flightmodel/position/elevation", 3048); set("sim/flightmodel/position/y_agl", 3000);
    set("sim/flightmodel/position/theta", 2.5f); set("sim/flightmodel2/misc/AoA_angle_degrees", 2.5f);
    set("sim/flightmodel2/misc/gforce_normal", 1); set("sim/flightmodel/failures/onground_any", 0);
    set("sim/flightmodel/engine/ENGN_N1_", 85); set("sim/flightmodel/engine/ENGN_N2_", 95);
    set("sim/cockpit2/engine/indicators/N1_percent", 85); set("sim/cockpit2/engine/indicators/N2_percent", 95);
    set("sim/flightmodel2/engines/N1_percent", 85); set("sim/flightmodel2/engines/N2_percent", 95);
    set("sim/flightmodel2/engines/engine_is_burning_fuel", 1); set("sim/flightmodel/engine/ENGN_running", 1);
    set("sim/weather/aircraft/barometer_current_pas", 69682); set("sim/weather/aircraft/temperature_ambient_deg_c", -4.8f);
    set("sim/flightmodel/weight/m_total", 400000); set("sim/aircraft/controls/acf_elev_up", 30); set("sim/aircraft/controls/acf_elev_dn", 20);
    set("sim/cockpit2/gauges/indicators/altitude_ft_pilot", 10000); set("sim/cockpit2/gauges/indicators/radio_altimeter_height_ft_pilot", 9840);
    set("a380x/xp12/fbw/enabled", 1); set("sim/operation/override/override_artstab", 1);
    set("sim/cockpit2/engine/actuators/mixture_ratio", 1); set("sim/cockpit2/engine/actuators/throttle_ratio", 0.6f);
    set("sim/cockpit2/engine/actuators/fuel_pump_on", 1);
    /* A380XAvionics' cockpit in flight (systems.lua mirrors these into FlyByWire's pushbuttons) */
    {
        static const char *const on[] = {"elec/pb/bat1", "elec/pb/bat2", "elec/pb/bat_ess", "elec/pb/bat_apu", "elec/pb/gen1",
            "elec/pb/gen2", "elec/pb/gen3", "elec/pb/gen4", "elec/pb/bus_tie", "elec/pb/ac_ess_feed", "elec/pb/galley",
            "elec/pb/pax_sys", "elec/pb/comm1", "elec/pb/comm2", "elec/pb/apu_gen_a", "elec/pb/apu_gen_b",
            "ovhd/pb/hyd_eng1a", "ovhd/pb/hyd_eng1b", "ovhd/pb/hyd_eng2a", "ovhd/pb/hyd_eng2b", "ovhd/pb/hyd_eng3a",
            "ovhd/pb/hyd_eng3b", "ovhd/pb/hyd_eng4a", "ovhd/pb/hyd_eng4b", "ovhd/pb/hyd_g_elec_a", "ovhd/pb/hyd_g_elec_b",
            "ovhd/pb/hyd_y_elec_a", "ovhd/pb/hyd_y_elec_b", "ovhd/pb/prim1", "ovhd/pb/prim2", "ovhd/pb/prim3",
            "ovhd/pb/sec1", "ovhd/pb/sec2", "ovhd/pb/sec3", "adirs/ir1_mode", "adirs/ir2_mode", "adirs/ir3_mode",
            "eng_start/selector"};
        static const char *const off[] = {"ovhd/pb/hyd_g_elec_a_on", "ovhd/pb/hyd_g_elec_b_on", "ovhd/pb/hyd_y_elec_a_on",
            "ovhd/pb/hyd_y_elec_b_on", "ovhd/pb/hyd_eng1_disc", "ovhd/pb/hyd_eng2_disc", "ovhd/pb/hyd_eng3_disc",
            "ovhd/pb/hyd_eng4_disc", "adirs/ir1_off", "adirs/ir2_off", "adirs/ir3_off", "adirs/adr1_off", "adirs/adr2_off",
            "adirs/adr3_off", "apu/master_on", "apu/start_on"};
        char n[96];
        for (unsigned i = 0; i < sizeof(on) / sizeof(on[0]); ++i) { snprintf(n, sizeof(n), "a380x/xp12/%s", on[i]); set(n, 1); }
        for (unsigned i = 0; i < sizeof(off) / sizeof(off[0]); ++i) { snprintf(n, sizeof(n), "a380x/xp12/%s", off[i]); set(n, 0); }
    }
    /* knobs, FIRE pushbuttons and the pilot's fuel transfers (docs/SWITCH_EFFECTS.md) */
    {
        static const char *const middle[] = {"cockpit_temp", "fwd_cabin_temp", "fwd_cargo_temp"};
        char n[96];
        for (unsigned i = 0; i < sizeof(middle) / sizeof(middle[0]); ++i) { snprintf(n, sizeof(n), "a380x/xp12/cockpit/%s", middle[i]); set(n, 0.5f); }
        set("a380x/xp12/cockpit/bulk_temp", 3.0f / 7.0f); set("a380x/xp12/cockpit/xbleed", 1);
        set("a380x/xp12/ovhd/pb/press_man_alt", 0); set("a380x/xp12/ovhd/pb/press_man_vs", 0);
        set("a380x/xp12/air/cabin_alt_target_ft", 2000); set("a380x/xp12/air/cabin_vs_target_fpm", 0);
        set("a380x/xp12/engine/fire_pushbutton", 0); set("a380x/xp12/fire/apu_pb", 0);
        set("a380x/xp12/fuel/transfer_kgs", 0); set("a380x/xp12/fuel/fbw_tank_kg", 0);
        set("sim/cockpit2/bleedair/actuators/engine_bleed_sov", 1);
        set("sim/cockpit2/bleedair/actuators/pack_left", 1); set("sim/cockpit2/bleedair/actuators/pack_right", 1);
    }
    /* X-Plane's fuel load (ACF tanks: 0 centre wing, 1..4 mains, 5/6 outers, 7 trim), kg */
    {
        static const float load[8] = {30000, 18000, 30000, 30000, 18000, 6000, 6000, 9000};
        Ref *r = ref("sim/flightmodel/weight/m_fuel");
        for (int i = 0; i < 8; ++i) r->v[i] = load[i];
    }

    void *h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 3; }
    int (*start)(char *, char *, char *) = dlsym(h, "XPluginStart");
    int (*enable)(void) = dlsym(h, "XPluginEnable");
    void (*disable)(void) = dlsym(h, "XPluginDisable");
    void (*stop)(void) = dlsym(h, "XPluginStop");
    if (!start || !enable || !disable || !stop) { fprintf(stderr, "missing XPlugin entry points\n"); return 4; }
    char name[256], sig[256], desc[256];
    if (!start(name, sig, desc)) { fprintf(stderr, "XPluginStart failed\n"); return 5; }
    printf("plugin: %s (%s)\n", name, sig);
    if (!enable()) { fprintf(stderr, "XPluginEnable failed\n"); return 6; }
    if (!loop_cb) { fprintf(stderr, "no flight loop\n"); return 7; }

    frames(900);   /* systems come alive: power, hydraulics */
    int fc = find_acc("a380x/wasm/flight_controls"), run = find_acc("a380x/wasm/running"), lv = find_acc("a380x/wasm/lvars");
    if (fc < 0 || run < 0 || lv < 0) { fprintf(stderr, "status datarefs missing\n"); return 8; }
    float roll0 = ref("sim/joystick/yoke_roll_ratio")->v[0] + ref("sim/joystick/artstab_roll_ratio")->v[0];
    printf("after 900 frames: %d gauges running, %d L:vars, FlyByWire flies %d, C law %s, override_artstab %.0f, roll order %+.3f\n",
           acc[run].gi(acc[run].ref), acc[lv].gi(acc[lv].ref), acc[fc].gi(acc[fc].ref), c_law_on ? "on" : "off",
           ref("sim/operation/override/override_artstab")->v[0], roll0);
    set("sim/joystick/yoke_roll_ratio", 0.5f);   /* half right stick */
    frames(120);
    float yoke = ref("sim/joystick/yoke_roll_ratio")->v[0], art = ref("sim/joystick/artstab_roll_ratio")->v[0];
    printf("half right stick: yoke %+.2f + artstab %+.3f = roll order %+.3f (FlyByWire's AILERON POSITION)\n", yoke, art, yoke + art);
    set("sim/joystick/yoke_roll_ratio", 0);
    set("sim/joystick/yoke_pitch_ratio", 0.5f);   /* half aft stick */
    frames(120);
    float pitch = ref("sim/joystick/yoke_pitch_ratio")->v[0] + ref("sim/joystick/artstab_pitch_ratio")->v[0];
    printf("half aft stick: pitch order %+.3f\n", pitch);
    set("sim/joystick/yoke_pitch_ratio", 0);
    /* the takeover */
    int ow = find_acc("a380x/wasm/owns");
    int owns = ow >= 0 ? acc[ow].gi(acc[ow].ref) : -1;
    float fuel = 0;
    for (int i = 0; i < 8; ++i) fuel += ref("sim/flightmodel/weight/m_fuel")->v[i];
    float thro = ref("sim/flightmodel/engine/ENGN_thro_use")->v[0], ovr_thr = ref("sim/operation/override/override_throttles")->v[0];
    float trim = ref("sim/cockpit2/controls/elevator_trim")->v[0];
    printf("takeover: a380x/wasm/owns 0x%04x; override_throttles %.0f, ENGN_thro_use[0] %.3f; fuel %.0f kg (loaded 147000); "
           "elevator_trim %+.3f; l_brake_add %.3f; %d Lua errors\n", owns, ovr_thr, thro, fuel, trim,
           ref("sim/flightmodel/controls/l_brake_add")->v[0], lua_errors);
    /* config.json's systems, at least displays and fuel; the throttles only with the engines (installed: they stay with A380XAFS) */
    int takeover = owns > 0 && (owns & 0x12) == 0x12 && ovr_thr == ((owns >> 2) & 1) && thro >= 0 && thro <= 1 && fuel > 0.99f * 147000 && fuel <= 147000.5f
                   && trim >= -1 && trim <= 1 && lua_errors == 0;
    /* the link: an L:var by name, and the changed L:vars as text */
    {
        void (*receive)(int, int, void *) = dlsym(h, "XPluginReceiveMessage");
        struct { unsigned size; int found; const char *name; double value; } g = {sizeof(g), 0, "A32NX_IS_READY", 0};
        struct { unsigned size, more; unsigned long long cursor; char *buf; unsigned cap, len; } d = {sizeof(d), 0, 0, NULL, 0, 0};
        receive(0, 0x0A380F04, &g);
        receive(0, 0x0A380F01, &d);   /* no buffer: asks for the size */
        d.buf = malloc(d.len + 1); d.cap = d.len + 1;
        receive(0, 0x0A380F01, &d);
        int lines = 0;
        for (unsigned i = 0; i < d.len; ++i) lines += d.buf[i] == '\n';
        printf("link: A32NX_IS_READY found %d = %.0f; delta %u bytes, %d L:vars, more %u\n", g.found, g.value, d.len, lines, d.more);
        takeover = takeover && g.found == 1 && g.value == 1 && lines > 1000 && d.more == 0;
        /* what one frame changes (the display feed's per-frame load) */
        {
            unsigned total = 0, worst = 0, changed = 0;
            for (int k = 0; k < 30; ++k) {
                frames(1);
                d.len = 0; d.more = 0;
                receive(0, 0x0A380F01, &d);
                if (d.more) { d.buf = realloc(d.buf, d.len + 1); d.cap = d.len + 1; receive(0, 0x0A380F01, &d); }
                unsigned n = 0;
                for (unsigned i = 0; i < d.len; ++i) n += d.buf[i] == '\n';
                total += d.len; changed += n; if (d.len > worst) worst = d.len;
            }
            printf("per frame: %u L:vars changed, %u bytes (worst %u)\n", changed / 30, total / 30, worst);
        }
        free(d.buf);
        /* the thrust levers to TOGA (A380XAvionics sends the TLA): FlyByWire's throttle on X-Plane's engines */
        static const char *const tla[4] = {"A32NX_AUTOTHRUST_TLA:1", "A32NX_AUTOTHRUST_TLA:2", "A32NX_AUTOTHRUST_TLA:3", "A32NX_AUTOTHRUST_TLA:4"};
        float idle = ref("sim/flightmodel/engine/ENGN_thro_use")->v[0];
        /* the engines here don't respond: hold them at 60 % N1, below the TOGA target */
        set("sim/flightmodel/engine/ENGN_N1_", 60); set("sim/cockpit2/engine/indicators/N1_percent", 60); set("sim/flightmodel2/engines/N1_percent", 60);
        for (int k = 0; k < 90; ++k) {
            for (int e = 0; e < 4; ++e) {
                struct { unsigned size, reserved; const char *name; double value; } st = {sizeof(st), 0, tla[e], 45.0};
                receive(0, 0x0A380F02, &st);
            }
            frames(1);
        }
        float cl = ref("sim/flightmodel/engine/ENGN_thro_use")->v[0];
        {
            static const char *const probe[] = {"A32NX_AUTOTHRUST_TLA:1", "A32NX_AUTOTHRUST_N1_COMMANDED:1", "A32NX_ENGINE_N1:1",
                "A32NX_ENGINE_STATE:1", "A32NX_AUTOTHRUST_STATUS", "A32NX_AUTOTHRUST_MODE", "A32NX_AUTOTHRUST_THRUST_LIMIT_TOGA",
                "A32NX_FADEC_POWERED_ENG1", "A32NX_ENGINE_TLA:1", "A32NX_AUTOTHRUST_TLA_N1:1"};
            for (unsigned k = 0; k < sizeof(probe) / sizeof(probe[0]); ++k) {
                struct { unsigned size; int found; const char *name; double value; } q = {sizeof(q), 0, probe[k], 0};
                receive(0, 0x0A380F04, &q);
                printf("  %s %s %.3f\n", probe[k], q.found ? "=" : "(none)", q.value);
            }
        }
        printf("thrust levers IDLE -> TOGA, N1 held at 60 %% (FlyByWire's N1 loop opens the throttle): ENGN_thro_use[0] %.3f -> %.3f\n", idle, cl);
        takeover = takeover && (owns != 0x3fff || cl > idle + 0.05f);
        takeover = switches_work(receive) && takeover;
        takeover = loading_works() && takeover;
    }
    int flying = acc[fc].gi(acc[fc].ref), c_off = !c_law_on, owned = ref("sim/operation/override/override_artstab")->v[0] == 1;

    /* the off switch: back to the C law */
    int t = -1;
    for (int i = 0; i < ncmds; ++i) if (!strcmp(cmds[i].name, "a380x/wasm/toggle_flight_controls")) t = i;
    if (t >= 0) XPLMCommandOnce(&cmds[t]);
    frames(2);
    int handed_back = acc[fc].gi(acc[fc].ref) == 0 && c_law_on;
    if (t >= 0) XPLMCommandOnce(&cmds[t]);   /* and FlyByWire again */
    frames(30);
    int retaken = acc[fc].gi(acc[fc].ref) == 1 && !c_law_on;

    int l = find_acc("a380x/fbw/L/A32NX_IS_READY");
    double ready = l >= 0 ? acc[l].gd(acc[l].ref) : -1;
    disable();
    avionics_frame(0);
    stop();
    int restored = c_law_on && ref("sim/operation/override/override_artstab")->v[0] == 0;
    printf("A32NX_IS_READY %.0f; toggle: handed back %d, retaken %d; disabled: C law %s, override_artstab %.0f, %d of %d datarefs unregistered, flight loops %d/%d\n",
           ready, handed_back, retaken, c_law_on ? "on" : "off", ref("sim/operation/override/override_artstab")->v[0],
           unregistered, nacc, loops_created, loops_destroyed);
    int ok = takeover && flying && c_off && owned && yoke + art > 0.1 && pitch > 0.1 && handed_back && retaken && restored && ready == 1 && unregistered == nacc;
    puts(ok ? "PLUGIN HOST TEST PASSED" : "PLUGIN HOST TEST FAILED");
    return ok ? 0 : 1;
}
