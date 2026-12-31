/* SPDX-License-Identifier: GPL-3.0-or-later
 * The ENG switches and the brake key of hardware (a380x_hw_keys.h/.inc) together with the aircraft's own engine start
 * (a380x_eng_start.inc), which turns X-Plane's starters with the same commands. X-Plane's side is a small model: a held
 * command continues in every frame, its starter turns while it has the command, and every device and plugin gives a begin and
 * an end of its own (XPLMUtilities.h). `merged`: only the first begin and the last end are told; that must work as well.
 * `deaf`: a plugin that is switched off hears nothing of its commands; the SDK does not say whether it does. */
#include "XPLMDataAccess.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { COMMANDS = 16, REFS = 24 };
static struct Command { char name[64]; XPLMCommandCallback_f f; void *ref; int held, begins, ends, continues, turning, turns; } cmd[COMMANDS];
static struct Ref { char name[80]; float f[4]; int i[4]; } refs[REFS];
static int merged, deaf, plugin_enabled = 1, checks, errors, cycle, speeches;
static float elapsed;
static char lost[64] = "", logged[256], spoken[256];      /* lost: a command or dataref X-Plane does not have */
#define CHECK(c) do { ++checks; if (!(c)) { ++errors; fprintf(stderr, "line %d%s: %s\n", __LINE__, merged ? " (merged)" : "", #c); } } while (0)

XPLMCommandRef XPLMFindCommand(const char *name)
{
    int i = 0;
    if (!strcmp(name, lost)) return NULL;
    while (i < COMMANDS && cmd[i].name[0] && strcmp(cmd[i].name, name)) ++i;
    if (i == COMMANDS) { fprintf(stderr, "too many commands\n"); exit(1); }
    snprintf(cmd[i].name, sizeof(cmd[i].name), "%s", name);
    return &cmd[i];
}
/* The parking brake of this aircraft has a valve that keeps the pressure ("park_brake_valve" in DataRefs.txt, _hyd_park_brake_trap
 * in the aircraft file): the wheels are free when nothing is asked for and the valve is open. late: the two commands of the
 * handle move the valve alone, and a frame later; nothing X-Plane ships says what they do at once. */
static struct { float *ratio, pressure; int valve, late, asked; } brake;
static void brake_handle(int set) { brake.valve = set; if (!brake.late) *brake.ratio = (float)set; }
static void phase(struct Command *c, XPLMCommandPhase p)
{
    if (c->f && !(deaf && !plugin_enabled) && !c->f(c, p, c->ref)) return;
    if (p == xplm_CommandEnd) { ++c->ends; c->turning = c->begins > c->ends; return; }
    if (p == xplm_CommandContinue) ++c->continues;
    if (p == xplm_CommandBegin) {
        ++c->begins; if (!c->turning) ++c->turns;
        if (brake.ratio && strstr(c->name, "/park_brake_")) { if (brake.late) brake.asked = strstr(c->name, "_set") ? 2 : 1; else brake_handle(strstr(c->name, "_set") != NULL); }
        if (brake.ratio && strstr(c->name, "/brakes_toggle_regular")) *brake.ratio = *brake.ratio > 0 ? 0 : .5f;
    }
    c->turning = 1;
}
static float braked(void) { return brake.pressure = brake.valve ? fmaxf(brake.pressure, *brake.ratio) : *brake.ratio; }
void XPLMCommandBegin(XPLMCommandRef r) { struct Command *c = r; if (!c->held++ || !merged) phase(c, xplm_CommandBegin); }
void XPLMCommandEnd(XPLMCommandRef r) { struct Command *c = r; if (!--c->held || !merged) phase(c, xplm_CommandEnd); }
void XPLMCommandOnce(XPLMCommandRef r) { XPLMCommandBegin(r); XPLMCommandEnd(r); }
void XPLMRegisterCommandHandler(XPLMCommandRef r, XPLMCommandCallback_f f, int before, void *ref)
{
    struct Command *c = r;
    CHECK(before && !c->f); c->f = f; c->ref = ref;
}
void XPLMUnregisterCommandHandler(XPLMCommandRef r, XPLMCommandCallback_f f, int before, void *ref)
{
    struct Command *c = r;
    CHECK(before && c->f == f && c->ref == ref); c->f = NULL;
}
static struct Ref *R(const char *part)
{
    for (int i = 0; i < REFS; ++i) if (strstr(refs[i].name, part)) return &refs[i];
    fprintf(stderr, "no dataref %s\n", part); exit(1);
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
    int i = 0;
    if (!strcmp(name, lost) || !strncmp(name, "a380x/", 6)) return NULL;
    while (i < REFS && refs[i].name[0] && strcmp(refs[i].name, name)) ++i;
    if (i == REFS) { fprintf(stderr, "too many datarefs\n"); exit(1); }
    snprintf(refs[i].name, sizeof(refs[i].name), "%s", name);
    return &refs[i];
}
float XPLMGetDataf(XPLMDataRef r) { return ((struct Ref *)r)->f[0]; }
int XPLMGetDatai(XPLMDataRef r) { return ((struct Ref *)r)->i[0]; }
void XPLMSetDataf(XPLMDataRef r, float v) { ((struct Ref *)r)->f[0] = v; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int at, int n) { memcpy(v, ((struct Ref *)r)->f + at, sizeof(*v) * (size_t)n); return n; }
int XPLMGetDatavi(XPLMDataRef r, int *v, int at, int n) { memcpy(v, ((struct Ref *)r)->i + at, sizeof(*v) * (size_t)n); return n; }
void XPLMSetDatavf(XPLMDataRef r, float *v, int at, int n) { memcpy(((struct Ref *)r)->f + at, v, sizeof(*v) * (size_t)n); }
void XPLMSetDatavi(XPLMDataRef r, int *v, int at, int n) { memcpy(((struct Ref *)r)->i + at, v, sizeof(*v) * (size_t)n); }
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f a, XPLMSetDatai_f b,
    XPLMGetDataf_f c, XPLMSetDataf_f d, XPLMGetDatad_f e, XPLMSetDatad_f f, XPLMGetDatavi_f g, XPLMSetDatavi_f h, XPLMGetDatavf_f i,
    XPLMSetDatavf_f j, XPLMGetDatab_f k, XPLMSetDatab_f l, void *m, void *n)
{
    (void)name; (void)type; (void)writable; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i;
    (void)j; (void)k; (void)l; (void)m; (void)n;
    return NULL;
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { (void)r; }
void XPLMDebugString(const char *text) { snprintf(logged, sizeof(logged), "%s", text); }
void XPLMSpeakString(const char *text) { snprintf(spoken, sizeof(spoken), "%s", text); ++speeches; }
static struct { XPLMFlightLoop_f f; float due; } timer;       /* due 0: it sleeps */
void XPLMRegisterFlightLoopCallback(XPLMFlightLoop_f f, float interval, void *ref) { CHECK(!timer.f && interval == 0 && !ref); timer.f = f; timer.due = 0; }
void XPLMUnregisterFlightLoopCallback(XPLMFlightLoop_f f, void *ref) { CHECK(timer.f == f && !ref); timer.f = NULL; }
void XPLMSetFlightLoopCallbackInterval(XPLMFlightLoop_f f, float interval, int from_now, void *ref) { CHECK(timer.f == f && interval > 0 && from_now == 1 && !ref); timer.due = elapsed + interval; }
int XPLMGetCycleNumber(void) { return cycle; }
float XPLMGetElapsedTime(void) { return elapsed; }

/* ---- what the engine start and the throttle calibration have in the plugin ---- */
static struct { struct { int position; } position[1]; } cfb;
static struct { int apu_avail, apu_bleed, pb[4]; } ovhd_in;
static struct { struct { int on, axes; } used; } tcal;
static int cfb_index(const char *name) { return strcmp(name, "eng_start/selector") ? -1 : 0; }
static int a380x_ovhd_find(const char *name) { return name[9] - '1'; }
#include "a380x_efb.h"
int a380x_efb_shown(void) { return 0; }                   /* the engine start may speak to the tablet, and has functions for other parts */
void a380x_efb_tell(A380XEfbTell kind, const char *text) { (void)kind; (void)text; }
#pragma GCC diagnostic ignored "-Wunused-function"
#ifndef ENG_START_SOURCE
#define ENG_START_SOURCE "a380x_eng_start.inc"
#endif
#include ENG_START_SOURCE
#include "a380x_hw_keys.inc"

enum { CRANK, NORM, IGN_START };
static float *master, *n2;
static int *running;
static struct Command *engage(int engine) { char n[64]; snprintf(n, sizeof(n), "sim/starters/engage_starter_%d", engine); return XPLMFindCommand(n); }
static struct Command *shut(int engine) { char n[64]; snprintf(n, sizeof(n), "sim/starters/shut_down_%d", engine); return XPLMFindCommand(n); }
static void tap(XPLMCommandRef c) { XPLMCommandBegin(c); XPLMCommandEnd(c); }
static int masters(void) { return (master[0] > .5f) | (master[1] > .5f) << 1 | (master[2] > .5f) << 2 | (master[3] > .5f) << 3; }
static int balanced(void) { for (int i = 0; i < COMMANDS; ++i) if (cmd[i].held || cmd[i].begins != cmd[i].ends) return 0; return 1; }

/* X-Plane's frames of 0.05 s, then the plugin's */
static void fly(double seconds)
{
    const float dt = 0.05f;
    for (int k = (int)lround(seconds / dt); k > 0; --k) {
        ++cycle; elapsed += dt;
        if (brake.asked) { brake_handle(brake.asked - 1); brake.asked = 0; }
        if (timer.due > 0 && elapsed > timer.due - .001f && plugin_enabled) { timer.due = 0; CHECK(timer.f(dt, dt, cycle, NULL) == 0); }
        for (int i = 0; i < COMMANDS; ++i) {
            const int was = cmd[i].turning;
            cmd[i].turning = cmd[i].begins > cmd[i].ends;
            if (cmd[i].held) phase(&cmd[i], xplm_CommandContinue);
            cmd[i].turns += cmd[i].turning && !was;
        }
        for (int e = 0; e < 4; ++e) {
            const int starter = engage(e + 1)->turning, fuel = master[e] > .5f;
            running[e] = fuel && (running[e] ? n2[e] > 25 : R("igniter_on")->i[e] && n2[e] > 20);
            if (running[e]) n2[e] = fminf(70, n2[e] + (n2[e] < 50 && !starter ? -2 : 4) * dt);
            else if (starter) n2[e] = n2[e] > 28 ? n2[e] - 2 * dt : n2[e] + 4 * dt;
            else n2[e] = fmaxf(0, n2[e] - 6 * dt);
        }
        R("total_flight_time")->f[0] += dt;
        engs_update();
    }
}
static void start(void)
{
    memset(cmd, 0, sizeof(cmd)); memset(refs, 0, sizeof(refs)); memset(&tcal, 0, sizeof(tcal)); memset(&ovhd_in, 0, sizeof(ovhd_in));
    memset(&engs, 0, sizeof(engs)); memset(&brake, 0, sizeof(brake)); logged[0] = spoken[0] = 0;
    plugin_enabled = 1; elapsed = 100;
    cfb.position[0].position = NORM;
    CHECK(engs_init());
    hwk_init();
    master = R("mixture_ratio")->f; n2 = R("N2_percent")->f; running = R("ENGN_running")->i;
    if (!strcmp(lost, "")) R("onground_any")->i[0] = 1;
    if (!strstr(lost, "parkbrake")) brake.ratio = R("parkbrake")->f;
    ovhd_in.apu_avail = ovhd_in.apu_bleed = 1; R("APU_N1")->f[0] = 100; R("bleed_available_center")->f[0] = .9f;
    fly(.1);
}
static void stop(void) { hwk_shutdown(); engs_shutdown(); CHECK(!timer.f); for (int i = 0; i < COMMANDS; ++i) CHECK(!cmd[i].f); }

/* A Thrustmaster quadrant: its ENG switch stays pressed as long as it is ON, OFF is the release and shut_down_N */
static void test_quadrant(void)
{
    struct Command *on, *off;
    start();
    on = engage(1); off = shut(1);
    XPLMCommandBegin(on); fly(20);                        /* the selector is at NORM */
    CHECK(masters() == 1 && !on->turns && n2[0] == 0);    /* X-Plane's starter does not turn by itself */
    cfb.position[0].position = IGN_START; fly(5);
    CHECK(on->turning && on->turns == 1 && n2[0] > 5);    /* the engine start turns it, once */
    fly(60);
    CHECK(running[0] && n2[0] == 70 && on->turns == 1);
    CHECK(!on->turning && on->held == 1 && !engs_start_fault(0));   /* ... and stops it with the switch still ON */
    XPLMCommandEnd(on); tap(off);
    CHECK(masters() == 0 && !off->begins); fly(20);
    CHECK(!running[0] && n2[0] == 0 && balanced());
    /* started with the mouse, then the switch goes ON while the starter turns, and stays */
    master[0] = 1; fly(5); CHECK(on->turning);
    XPLMCommandBegin(on); fly(60); CHECK(running[0] && (!on->turning || merged) && masters() == 1);
    XPLMCommandEnd(on); CHECK(running[0] && masters() == 1);   /* only shut_down_N switches off, not a device pulled out */
    fly(1); CHECK(balanced());
    /* engines 3 and 4 of the second quadrant, one after the other: a starter at a time */
    XPLMCommandBegin(engage(3)); XPLMCommandBegin(engage(4)); CHECK(masters() == 13); fly(120);
    CHECK(running[2] && running[3] && !engage(3)->turning && !engage(4)->turning && !running[1]);
    XPLMCommandEnd(engage(3)); XPLMCommandEnd(engage(4)); CHECK(balanced());
    stop();
}
/* MAN START turns an engine without ENG MASTER; the switch then lights it */
static void test_manual(void)
{
    start();
    cfb.position[0].position = CRANK; ovhd_in.pb[1] = 1; fly(5);
    CHECK(engage(2)->turning && !masters());              /* the engine start's own command moves no switch */
    cfb.position[0].position = IGN_START; fly(5); CHECK(engage(2)->turning && !masters() && !running[1]);
    if (!merged) { XPLMCommandBegin(engage(2)); CHECK(masters() == 2 && engage(2)->turning); fly(60); CHECK(running[1] && !engage(2)->turning); XPLMCommandEnd(engage(2)); }
    ovhd_in.pb[1] = 0; fly(1); CHECK(!engage(2)->turning && balanced());
    stop();
}
static void test_other_devices(void)
{
    struct Command *c;
    start();
    tap(engage(4)); CHECK(masters() == 8); fly(5); CHECK(!engage(4)->turns);              /* a button that springs back */
    tap(XPLMFindCommand("sim/engines/engage_starters")); CHECK(masters() == 15 && balanced());
    for (int e = 1; e <= 4; ++e) tap(shut(e));
    CHECK(!masters());
    /* two devices with one command, one of them pressed while the plugin was off: X-Plane has one begin and one end */
    for (int order = 0; order < 2 && !merged; ++order) {
        plugin_enabled = order; XPLMCommandBegin(engage(2)); plugin_enabled = !order; XPLMCommandBegin(engage(2)); plugin_enabled = 1;
        CHECK(engage(2)->begins == order + 1 && masters() == 2); fly(.1);
        XPLMCommandEnd(engage(2)); XPLMCommandEnd(engage(2)); CHECK(engage(2)->ends == order + 1 && balanced());
        tap(shut(2)); fly(.1); CHECK(!engage(2)->turning);
    }
    /* the plugin is switched off in X-Plane's list and on again. ON in the meantime: X-Plane has the press and turns the starter;
     * with the plugin on, the switch does not turn it any more, and the engine start works as always */
    for (deaf = 0; deaf < 2; ++deaf) {
        int seen;
        plugin_enabled = 0; XPLMCommandBegin(engage(2)); fly(.1); CHECK(!masters() && engage(2)->continues > 0);
        plugin_enabled = 1; seen = engage(2)->continues; fly(1); CHECK(engage(2)->continues == seen && !masters());
        XPLMCommandEnd(engage(2)); tap(shut(2)); CHECK(balanced());
        XPLMCommandBegin(engage(2)); plugin_enabled = 0; fly(.1); plugin_enabled = 1; fly(.1); CHECK(masters() == 2);
        XPLMCommandEnd(engage(2)); tap(shut(2)); CHECK(balanced() && !masters());
    }
    deaf = 0;
    /* the switch was ON before the aircraft was loaded: X-Plane has the begin, so it gets the end, and no starter turns between */
    c = engage(1); c->held = c->begins = 1; c->f = NULL; memset(&hwk.row[0], 0, sizeof(hwk.row[0])); c->f = hwk_handler; c->ref = NULL;
    c->ends = 0; phase(c, xplm_CommandContinue); CHECK(!masters()); XPLMCommandEnd(c); CHECK(balanced() && !masters());
    hwk.row[0].handle = c;
    /* no engine start in this aircraft, or the plugin off: X-Plane's own again */
    engs.initialized = 0; tap(engage(1)); tap(shut(1)); CHECK(engage(1)->begins == 2 && shut(1)->begins == 1 && !masters());
    engs.initialized = 1; plugin_enabled = 0; tap(engage(1)); CHECK(engage(1)->begins == 3 && !masters() && balanced());
    plugin_enabled = 1;
    stop();
}
/* Two levers for four engines (flyPad): the switches below them go with the levers, on the ground */
static void test_two_levers(void)
{
    start();
    tcal.used.axes = 2; tap(engage(1)); CHECK(masters() == 1); tap(shut(1));               /* the calibration is off */
    tcal.used.on = 1;
    tap(engage(1)); CHECK(masters() == 3); tap(engage(2)); CHECK(masters() == 15);
    tap(shut(1)); CHECK(masters() == 12); tap(shut(3)); CHECK(masters() == 8); tap(engage(3)); CHECK(masters() == 12 && !spoken[0]);
    R("onground_any")->i[0] = 0; R("groundspeed")->f[0] = 100; speeches = 0;
    tap(shut(2)); CHECK(masters() == 12 && strstr(spoken, "two engines") && strstr(logged, "on the ground only") && speeches == 1);
    fly(6); CHECK(masters() == 12);
    tap(engage(2)); fly(6); CHECK(masters() == 12 && speeches == 1);                      /* back to where ENG MASTER is: nothing to say */
    tap(engage(1)); fly(1); CHECK(masters() == 12 && speeches == 2);
    logged[0] = 0;
    for (int k = 0; k < 35; ++k) { tap(engage(1)); fly(.05); tap(shut(2)); fly(.05); }
    CHECK(masters() == 12 && speeches == 2 && !logged[0]);                                /* a contact that trembles: not every time */
    fly(1); tap(shut(1)); tap(shut(2)); fly(1); CHECK(masters() == 12 && speeches == 3 && logged[0]);   /* a plug comes out: once, for the engines that run */
    tap(shut(4)); fly(1); CHECK(masters() == 4);                                          /* this one has one engine */
    tcal.used.axes = 4; tap(shut(3)); fly(1); CHECK(!masters()); tap(engage(2)); CHECK(masters() == 2 && balanced());
    /* a loose contact in the moment of the lift-off: OFF on the ground, ON in the air */
    tcal.used.axes = 2; R("onground_any")->i[0] = 1; tap(engage(1)); CHECK(masters() == 3);
    tap(shut(1)); fly(.1); R("onground_any")->i[0] = 0; tap(engage(1)); fly(3); CHECK(masters() == 3);
    stop();
}
/* Faster than 5 kt: an OFF has to last, and several at once are no hand. The switches of two quadrants, all ON. */
static void off(int engine) { XPLMCommandEnd(engage(engine)); tap(shut(engine)); }
static void test_moving(void)
{
    float *speed;
    start();
    speed = R("groundspeed")->f;
    for (int e = 1; e <= 4; ++e) XPLMCommandBegin(engage(e));
    CHECK(masters() == 15); fly(1);
    for (int on_ground = 1; on_ground >= 0; --on_ground) {
        *speed = on_ground ? 40 : 250; R("onground_any")->i[0] = on_ground; speeches = 0;
        off(1); CHECK(masters() == 15); fly(.05); CHECK(masters() == 15);                   /* a loose contact: no OFF for one frame */
        XPLMCommandBegin(engage(1)); fly(3); CHECK(masters() == 15 && !speeches);
        for (int k = 0; k < 9; ++k) { off(1); fly(.1); XPLMCommandBegin(engage(1)); fly(.1); CHECK(masters() == 15); }
        off(1); fly(.4); CHECK(masters() == 15); fly(.2); CHECK(masters() == 14); fly(3);   /* the pilot's hand */
        XPLMCommandBegin(engage(1)); CHECK(masters() == 15);                                /* ON is ON at once */
        off(1); fly(1); master[0] = 1; off(2); fly(1); CHECK(masters() == 13);              /* 1 is ON again with the mouse: only 2 goes OFF */
        XPLMCommandBegin(engage(1)); XPLMCommandBegin(engage(2)); CHECK(masters() == 15);
        off(1); fly(.05); off(2); fly(.4); CHECK(masters() == 15); fly(.2); CHECK(masters() == 12);   /* one after the other */
        XPLMCommandBegin(engage(1)); XPLMCommandBegin(engage(2)); fly(1); CHECK(masters() == 15 && !speeches);
        off(1); off(2); fly(3); CHECK(masters() == 15);                                     /* a plug comes out */
        CHECK(speeches == 1 && strstr(spoken, "at once") && strstr(logged, "plug"));
        XPLMCommandBegin(engage(1)); XPLMCommandBegin(engage(2)); fly(3);                   /* ... and goes in again */
        for (int e = 1; e <= 4; ++e) off(e);
        fly(3); CHECK(masters() == 15 && speeches == 2);                                    /* both plugs */
        for (int e = 1; e <= 4; ++e) XPLMCommandBegin(engage(e));
        master[1] = 0; off(1); off(2); fly(3); CHECK(masters() == 13); master[1] = 1;       /* also when only one of its engines runs */
        XPLMCommandBegin(engage(1)); XPLMCommandBegin(engage(2)); fly(3); speeches = 2;
        off(4); fly(.05); off(1); off(2); fly(3); CHECK(masters() == 7 && speeches == 3);   /* a hand, and a plug a moment later */
        XPLMCommandBegin(engage(1)); XPLMCommandBegin(engage(2)); XPLMCommandBegin(engage(4)); fly(1); CHECK(masters() == 15);
        off(3); tap(shut(3)); fly(1); CHECK(masters() == 11); XPLMCommandBegin(engage(3)); fly(1); CHECK(masters() == 15);   /* the same engine twice */
    }
    /* switched off while an OFF waits, and on again much later: forgotten. A switch goes OFF and the aircraft is left: nothing stays */
    off(1); plugin_enabled = 0; fly(20); plugin_enabled = 1; fly(1); CHECK(masters() == 15);
    XPLMCommandBegin(engage(1)); fly(1);
    fly(5); speeches = 0; memset(master, 0, 4 * sizeof(*master)); off(1); off(2); fly(1); CHECK(!masters() && !speeches);   /* towed, all engines off: nothing to say */
    XPLMCommandBegin(engage(1)); XPLMCommandBegin(engage(2)); master[2] = master[3] = 1; CHECK(masters() == 15);
    *speed = 2; off(1); CHECK(masters() == 14); off(2); CHECK(masters() == 12);             /* at the gate at once, also two */
    *speed = NAN; off(3); CHECK(masters() == 12); fly(1); CHECK(masters() == 8);            /* nobody knows whether it moves */
    *speed = 250; off(4); CHECK(balanced());
    stop(); CHECK(masters() == 8);
}
static void test_brake_key(void)
{
    struct Command *key, *handle_set, *handle_release;
    float *speed;
    start();
    speed = R("groundspeed")->f; key = XPLMFindCommand("sim/flight_controls/brakes_toggle_regular");
    handle_set = XPLMFindCommand("sim/flight_controls/park_brake_set"); handle_release = XPLMFindCommand("sim/flight_controls/park_brake_release");
    XPLMCommandBegin(key); CHECK(*brake.ratio == 1); fly(1); CHECK(braked() == 1 && !key->turns); XPLMCommandEnd(key);   /* once per press */
    tap(key); CHECK(*brake.ratio == 0 && braked() == 0);
    tap(handle_set); CHECK(braked() == 1); tap(key); CHECK(*brake.ratio == 0 && braked() == 0);        /* set with the handle, released with the key */
    tap(key); CHECK(braked() == 1 && brake.valve); tap(handle_release); CHECK(braked() == 0);          /* and the other way round */
    *speed = 2; tap(key); CHECK(braked() == 1); tap(key); CHECK(braked() == 0);
    *speed = 20; tap(key); CHECK(*brake.ratio == .5f && key->begins == 1);                 /* X-Plane brakes as before */
    *speed = 2; tap(key); CHECK(braked() == 0 && key->begins == 1);                        /* slow again: what X-Plane's own key has set is released */
    *speed = 20; XPLMCommandBegin(key); *speed = 0; fly(.1); XPLMCommandEnd(key); CHECK(balanced() && key->begins == 2);
    *speed = NAN; tap(key); CHECK(braked() == 0 && key->begins == 3 && !masters());
    *speed = 0; brake.late = 1;
    for (int k = 0; k < 3; ++k) {
        tap(key); CHECK(*brake.ratio == 1); fly(.1); CHECK(braked() == 1 && brake.valve);
        tap(key); CHECK(*brake.ratio == 0); fly(.1); CHECK(braked() == 0 && !brake.valve);
    }
    CHECK(key->begins == 3 && balanced());
    stop();
}
static void test_missing(void)
{
    snprintf(lost, sizeof(lost), "sim/starters/shut_down_3"); start();
    CHECK(strstr(logged, "does not have 1 of the 13")); tap(engage(3)); CHECK(masters() == 4);
    stop();
    for (int k = 0; k < 2; ++k) {                         /* no value: then the brake key is X-Plane's own; no command of the handle: the value alone */
        struct Command *key;
        snprintf(lost, sizeof(lost), k ? "sim/flight_controls/park_brake_release" : "sim/flightmodel/controls/parkbrake"); start();
        key = XPLMFindCommand("sim/flight_controls/brakes_toggle_regular");
        CHECK(strstr(logged, "does not have 1") != NULL); tap(key); CHECK(key->begins == !k && balanced() && (!k || *brake.ratio == 1));
        tap(key); CHECK(key->begins == 2 * !k && balanced() && (!k || *brake.ratio == 0));
        stop();
    }
    lost[0] = 0;
}

int main(void)
{
    for (merged = 0; merged < 2; ++merged) {
        test_quadrant(); test_manual(); test_other_devices(); test_two_levers(); test_moving(); test_brake_key(); test_missing();
    }
    printf("Hardware switches: %d checks, %d failed (ENG switches of a quadrant with the engine start, two levers, loose contacts and plugs, brake key)\n", checks, errors);
    return errors ? EXIT_FAILURE : EXIT_SUCCESS;
}
