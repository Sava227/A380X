/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_head_shake.inc against a mock of X-Plane that counts every write to the pilot's head: when it is written and when not,
 * the setting, "Auto" and the other plugins, the key, stored views, the plugin's end and a new flight with the offset on the
 * head, missing and broken datarefs, 5 frames per second. How far the head moves: test_part_head_shake.c. */
/* with: a380x_efb_core.c */
#include <time.h>
#include "XPLMCamera.h"
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#include "test_flypad_settings.h"

/* ---- X-Plane ---- */
typedef struct { char name[80]; float f[16]; int i[16]; } Ref;
typedef struct { char name[48]; XPLMCommandCallback_f call; int before; } Command;
static Ref refs[64];
static Command commands[128];
static const char *absent, *running, *stopped;                                    /* a dataref X-Plane does not have; plugins that run, that are switched off */
static int ref_count, command_count, reads, writes, heading_writes, other_writes, lookups, controlled, accessors;
static XPLMGetDatai_f status_of;
static char log_text[4000];

static Ref *ref(const char *name)
{
    int k = 0;
    while (k < ref_count && strcmp(refs[k].name, name)) ++k;
    if (k == ref_count) { assert(k < 64); snprintf(refs[ref_count++].name, sizeof refs->name, "%s", name); }
    return &refs[k];
}
XPLMDataRef XPLMFindDataRef(const char *name) { return absent && !strcmp(absent, name) ? NULL : ref(name); }
float XPLMGetDataf(XPLMDataRef r) { ++reads; return ((Ref *)r)->f[0]; }
int XPLMGetDatai(XPLMDataRef r) { ++reads; return ((Ref *)r)->i[0]; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int at, int n) { ++reads; memcpy(v, ((Ref *)r)->f + at, sizeof(float) * (size_t)n); return n; }
int XPLMGetDatavi(XPLMDataRef r, int *v, int at, int n) { ++reads; memcpy(v, ((Ref *)r)->i + at, sizeof(int) * (size_t)n); return n; }
void XPLMSetDataf(XPLMDataRef r, float v)
{
    Ref *d = r;
    if (strncmp(d->name, "sim/graphics/view/pilots_head_", 30)) ++other_writes; else if (!strcmp(d->name + 30, "psi")) ++heading_writes; else ++writes;
    d->f[0] = v;
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf,
    XPLMGetDatad_f rd, XPLMSetDatad_f wd, XPLMGetDatavi_f rvi, XPLMSetDatavi_f wvi, XPLMGetDatavf_f rvf, XPLMSetDatavf_f wvf, XPLMGetDatab_f rb, XPLMSetDatab_f wb, void *r, void *w)
{
    (void)wi; (void)rf; (void)wf; (void)rd; (void)wd; (void)rvi; (void)wvi; (void)rvf; (void)wvf; (void)rb; (void)wb; (void)r; (void)w;
    assert(!strcmp(name, "a380x/xp12/headshake/status") && type == xplmType_Int && !writable && ri);
    status_of = ri; ++accessors;
    return &status_of;
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { assert(r == &status_of); --accessors; }
static Command *command(const char *name)
{
    int k = 0;
    while (k < command_count && strcmp(commands[k].name, name)) ++k;
    if (k == command_count) { assert(k < 128); snprintf(commands[command_count++].name, sizeof commands->name, "%s", name); }
    return &commands[k];
}
XPLMCommandRef XPLMFindCommand(const char *name) { return command(name); }
XPLMCommandRef XPLMCreateCommand(const char *name, const char *text) { assert(text && *text); return command(name); }
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f call, int before, void *r) { Command *k = c; assert(!k->call && !r); k->call = call; k->before = before; }
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f call, int before, void *r) { Command *k = c; assert(k->call == call && k->before == before && !r); k->call = NULL; }
XPLMPluginID XPLMFindPluginBySignature(const char *s) { ++lookups; return running && !strcmp(s, running) ? 7 : stopped && !strcmp(s, stopped) ? 8 : XPLM_NO_PLUGIN_ID; }
int XPLMIsPluginEnabled(XPLMPluginID id) { return id == 7; }
int XPLMIsCameraBeingControlled(XPLMCameraControlDuration *d) { assert(!d); return controlled; }
void XPLMDebugString(const char *text) { size_t n = strlen(log_text); snprintf(log_text + n, sizeof log_text - n, "%s", text); }

/* ---- the tablets ---- */
static const A380XEfbPart *part;
static int touches, told;
static char told_text[120];
int a380x_efb_add_part(const A380XEfbPart *p) { part = p; return 1; }
void a380x_efb_touch(void) { ++touches; }
void a380x_efb_tell(A380XEfbTell kind, const char *text) { assert(kind == A380X_EFB_NOTICE); ++told; snprintf(told_text, sizeof told_text, "%s", text); }

#include "a380x_head_shake.inc"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("%d: %s\n", __LINE__, #c); ++failures; } } while (0)
#define LOGGED(text) (strstr(log_text, text) != NULL)

static const char *const axis[6] = {"x", "y", "z", "psi", "the", "phi"};
static const float home[6] = {-0.5304f, 2.34696f, -27.12964f, -1.9f, -3.9f, 0.f};
static double fps = 30.;
static float *headf(int i) { char n[48]; snprintf(n, sizeof n, "sim/graphics/view/pilots_head_%s", axis[i]); return ref(n)->f; }
static void put_head(const float at[6]) { for (int i = 0; i < 6; ++i) *headf(i) = at[i]; }
static double from(const float at[6])                                            /* mm; 0.01 deg counts as 0.1 mm */
{
    double e = 0.;
    for (int i = 0; i < 6; ++i) e = fmax(e, fabs((double)*headf(i) - (double)at[i]) * (i < 3 ? 1000. : 10.));
    return e;
}
static int status(void) { return status_of(NULL); }
static void frames(int n) { while (n-- > 0) hsh_update(1. / fps, 0., 0., 0.); }
static void seconds(double s) { frames((int)(s * fps + 0.5)); }
static void view(int type) { ref("sim/graphics/view/view_type")->i[0] = type; }
/* The aircraft, in the cockpit view: parked with idling engines, or rolling */
static void taxi(double kt)
{
    ref("sim/flightmodel/position/groundspeed")->f[0] = (float)(kt * 0.5144); ref("sim/flightmodel/position/indicated_airspeed")->f[0] = (float)kt;
    ref("sim/flightmodel/forces/g_nrml")->f[0] = 1.f; ref("sim/flightmodel/ground/surface_texture_type")->i[0] = 3;
    ref("sim/flightmodel/position/local_vy")->f[0] = 0.f;
    for (int i = 0; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 1, ref("sim/flightmodel2/gear/deploy_ratio")->f[i] = 1.f;
    for (int i = 0; i < 4; ++i) ref("sim/flightmodel2/engines/N1_percent")->f[i] = 22.f;
}
/* A new X-Plane, the plugin just started with this setting (NULL: none saved) */
static void start(const char *setting)
{
    if (status_of && accessors) hsh_shutdown();
    memset(refs, 0, sizeof refs); ref_count = 0; memset(log_text, 0, sizeof log_text);
    controlled = 0; running = stopped = NULL; fps = 30.; flypad_full = 0; flypad_entries = 0; ++flypad_revision;
    if (setting) flypad_save("CONFIG_HEAD_SHAKE", setting);
    view(1026); put_head(home); taxi(0.);
    hsh_init();
    reads = writes = touches = told = lookups = 0;
}
static void start_rolling(const char *setting) { start(setting); taxi(60.); seconds(2.); writes = 0; }
static int only_the_pilots_place(void) { return from(home) == 0. && !a380x_head_on(&hsh.mount); }
static const char *other(void)
{
    static char text[100];
    A380XEfbJson j;
    a380x_efbj_init(&j, text, sizeof text); a380x_efbj_object(&j, NULL); part->json(&j, 0); a380x_efbj_end(&j, '}'); assert(a380x_efbj_finish(&j) > 0);
    return text;
}
static int press(const char *name)                                                /* begin, held, let go; what the first of them answers */
{
    Command *c = command(name);
    int go_on;
    assert(c->call && c->before == 1);
    go_on = c->call(c, xplm_CommandBegin, NULL); c->call(c, xplm_CommandContinue, NULL); c->call(c, xplm_CommandEnd, NULL);
    return go_on;
}

/* ---- When the head is written ---- */
static void test_cockpit(void)
{
    double worst = 0.;
    start_rolling(NULL);
    for (int i = 0; i < 3000; ++i) { frames(1); worst = fmax(worst, from(home)); }
    CHECK(status() == HSH_SHAKING && writes == 5 * 3000 && worst > 3. && worst < 9.);
    CHECK(!heading_writes && !other_writes && !*log_text);
    CHECK(*headf(3) == home[3]);
    /* parked: from the first frame on nothing is written, though the gear trembles */
    start(NULL);
    for (int i = 0; i < 3000; ++i) {
        ref("sim/flightmodel/forces/g_nrml")->f[0] = 1.f + 0.04f * (float)sin(i); ref("sim/flightmodel/forces/g_axil")->f[0] = 0.02f * (float)cos(i);
        ref("sim/flightmodel/position/groundspeed")->f[0] = 0.05f; frames(1);
    }
    CHECK(!writes && status() == HSH_STILL && only_the_pilots_place());
    /* it stops: the head comes back to the pilot's place, then nothing is written any more */
    start_rolling(NULL); taxi(0.); seconds(20.); writes = 0; seconds(60.);
    CHECK(!writes && status() == HSH_STILL && only_the_pilots_place());
    /* smooth cruise */
    start(NULL); taxi(0.); ref("sim/flightmodel/position/indicated_airspeed")->f[0] = 280.f;
    ref("sim/flightmodel/position/groundspeed")->f[0] = 250.f; ref("sim/flightmodel/misc/machno")->f[0] = 0.85f;
    for (int i = 0; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 0, ref("sim/flightmodel2/gear/deploy_ratio")->f[i] = 0.f;
    for (int i = 0; i < 4; ++i) ref("sim/flightmodel2/engines/N1_percent")->f[i] = 88.f;
    seconds(60.); CHECK(!writes && status() == HSH_STILL);
}

/* A landing that bounces, at High, while he looks around all the time: the head stays within the limits of docs/HEAD_SHAKE.md */
static void test_limits(void)
{
    static const double limit[6] = {12., 25., 20., 0., 1.2, 0.8};
    double beyond = 0., most = 0.;
    start("HIGH"); taxi(140.);
    for (int i = 0; i < 12000; ++i) {
        int down = i / 40 & 1;
        for (int k = 0; k < 5; ++k) ref("sim/flightmodel2/gear/on_ground")->i[k] = down;
        ref("sim/flightmodel/position/local_vy")->f[0] = down ? 0.f : -3.f; ref("sim/flightmodel/forces/g_nrml")->f[0] = down ? 1.8f : 0.6f;
        ref("sim/flightmodel/forces/g_axil")->f[0] = down ? 0.4f : -0.4f; ref("sim/flightmodel/forces/g_side")->f[0] = down ? 0.3f : -0.3f;
        if (i % 23 < 3) *headf(3) += 1.f;
        frames(1);
        for (int k = 0; k < 6; ++k) if (k != 3) {
            double e = fabs((double)*headf(k) - (double)home[k]) * (k < 3 ? 1000. : 1.);
            most = fmax(most, e); beyond = fmax(beyond, e - limit[k]);
        }
    }
    CHECK(beyond < 0.01 && most > 15.);
}

enum { EXTERNAL, IN_VR, IN_REPLAY, PAUSED, CONTROLLED, ELSEWHERE };
static void go(int where, int there)
{
    if (where == EXTERNAL) view(there ? 1017 : 1026);
    if (where == IN_VR) ref("sim/graphics/VR/enabled")->i[0] = there;
    if (where == IN_REPLAY) ref("sim/time/is_in_replay")->i[0] = there;
    if (where == PAUSED) ref("sim/time/paused")->i[0] = there;
    if (where == CONTROLLED) controlled = there;
}
static void test_elsewhere(void)
{
    static const float moved[6] = {0.2f, 2.5f, -26.f, 70.f, -20.f, 0.f};
    for (int where = 0; where < ELSEWHERE; ++where) {
        double before;
        /* it goes there with the offset on the head, which stays as it is; back, and it goes on without a jump */
        start_rolling(NULL); before = from(home); CHECK(before > 0. && a380x_head_on(&hsh.mount));
        go(where, 1); seconds(20.);
        CHECK(!writes && from(home) == before && status() == (where == PAUSED ? HSH_SHAKING : HSH_NOT_HERE));
        go(where, 0); frames(1); CHECK(where == PAUSED ? writes == 5 : !writes && from(home) == before);
        seconds(5.); CHECK(writes > 100 && status() == HSH_SHAKING);
        flypad_save("CONFIG_HEAD_SHAKE", "OFF"); frames(1); CHECK(only_the_pilots_place());
        /* meanwhile the head is moved: panned from where it was (pause, replay), or put somewhere (all others) */
        start_rolling(NULL); go(where, 1); frames(10);
        if (where == PAUSED || where == IN_REPLAY) for (int i = 0; i < 6; ++i) *headf(i) += moved[i] - home[i]; else put_head(moved);
        seconds(5.); CHECK(!writes); go(where, 0); seconds(5.); CHECK(writes > 100);
        flypad_save("CONFIG_HEAD_SHAKE", "OFF"); frames(1); CHECK(from(moved) < 0.005 && !a380x_head_on(&hsh.mount));
        /* started there: not one write, and none for a while after it either */
        start(NULL); taxi(60.); go(where, 1); seconds(20.); CHECK(!writes && only_the_pilots_place()); go(where, 0); frames(4); CHECK(!writes); seconds(2.); CHECK(writes > 0);
        /* switched off there: the offset is taken off when the pilot is back, with one write */
        start_rolling(NULL); go(where, 1); frames(1); flypad_save("CONFIG_HEAD_SHAKE", "OFF"); seconds(5.); CHECK(!writes && status() == HSH_STILL);
        go(where, 0); seconds(5.); CHECK(writes == 5 && only_the_pilots_place());
    }
    /* paused, a look from outside, back to a stored place, and only then it goes on: that place is the pilot's */
    for (int where = 0; where < ELSEWHERE; ++where) if (where != PAUSED && where != IN_REPLAY) {
        start_rolling(NULL); go(PAUSED, 1); go(where, 1); frames(10); CHECK(status() == HSH_NOT_HERE);
        put_head(moved); frames(10); go(where, 0); frames(10); CHECK(!writes); go(PAUSED, 0); seconds(5.); CHECK(writes > 100);
        flypad_save("CONFIG_HEAD_SHAKE", "OFF"); frames(1); CHECK(from(moved) < 0.005 && !a380x_head_on(&hsh.mount));
    }
    /* the same look from outside, but back to where he was, and he pans before it and after it: that is his movement from there */
    for (int k = 0; k < 2; ++k) for (int where = 0; where < ELSEWHERE; ++where) if (where != PAUSED && where != IN_REPLAY) {
        start_rolling(NULL); go(k ? IN_REPLAY : PAUSED, 1);
        for (int half = 0; half < 2; ++half) {
            for (int i = 0; i < 6; ++i) *headf(i) += 0.5f * (moved[i] - home[i]);
            frames(1); go(where, 1); frames(10); go(where, 0); frames(1);
        }
        CHECK(!writes); go(k ? IN_REPLAY : PAUSED, 0); seconds(5.); CHECK(writes > 100);
        flypad_save("CONFIG_HEAD_SHAKE", "OFF"); frames(1); CHECK(from(moved) < 0.005 && !a380x_head_on(&hsh.mount));
    }
    /* parked in an external view: "not in the cockpit"; all other views of X-Plane count as that, the 2-D panel too */
    for (int v = 1000; v < 1040; ++v) if (v != 1026) { start(NULL); taxi(60.); view(v); seconds(1.); CHECK(!writes && status() == HSH_NOT_HERE); }
}

/* ---- The setting, the key and the other plugins ---- */
static double offset_after(const char *setting) { start(setting); taxi(60.); seconds(10.); return (double)*headf(1) - (double)home[1]; }
static void test_setting(void)
{
    /* a saved value that is none of the five: Auto, and one line that says so, not again whenever the flyPad saves something */
    start_rolling("MEDIUM"); CHECK(status() == HSH_SHAKING && hsh.choice == HSH_AUTO && LOGGED("CONFIG_HEAD_SHAKE") && strchr(log_text, '\n') == strrchr(log_text, '\n'));
    flypad_save("CONFIG_OTHER", "1"); frames(2); CHECK(strchr(log_text, '\n') == strrchr(log_text, '\n'));
    double normal = offset_after("NORMAL");
    CHECK(fabs(normal) > 1e-4);
    CHECK(fabs(offset_after("LOW") - 0.5 * normal) < 1e-6 && fabs(offset_after("HIGH") - 1.7 * normal) < 1e-6);
    CHECK(offset_after(NULL) == normal && offset_after("AUTO") == normal && offset_after("SOMETHING") == normal && offset_after("%") == normal);
    CHECK(offset_after("OFF") == 0. && !writes && status() == HSH_STILL);
    /* off: one write at the most, then no dataref is even read */
    start_rolling("HIGH"); flypad_save("CONFIG_HEAD_SHAKE", "OFF"); frames(1); CHECK(writes == 5 && only_the_pilots_place());
    reads = writes = lookups = 0; seconds(60.); CHECK(!reads && !writes && !lookups);
    flypad_save("CONFIG_HEAD_SHAKE", "LOW"); seconds(2.); CHECK(writes > 0 && status() == HSH_SHAKING);
}
static void test_key(void)
{
    const char *key = "a380x/xp12/headshake/toggle";
    start_rolling("HIGH");
    CHECK(press(key) == 0 && told == 1 && !strcmp(told_text, "Head shake: off") && !strcmp(a380x_efb_setting("CONFIG_HEAD_SHAKE", ""), "OFF"));
    frames(1); CHECK(only_the_pilots_place() && status() == HSH_STILL);
    press(key); CHECK(told == 2 && !strcmp(told_text, "Head shake: high") && !strcmp(a380x_efb_setting("CONFIG_HEAD_SHAKE", ""), "HIGH")); seconds(1.); CHECK(status() == HSH_SHAKING);
    flypad_save("CONFIG_HEAD_SHAKE", "LOW"); press(key); press(key); CHECK(!strcmp(told_text, "Head shake: low"));
    start("OFF"); press(key); CHECK(!strcmp(told_text, "Head shake: auto") && !strcmp(a380x_efb_setting("CONFIG_HEAD_SHAKE", ""), "AUTO"));
    start("NORMAL"); press(key); press(key); CHECK(!strcmp(told_text, "Head shake: normal"));
    /* before the first frame, and while paused: the head is written when the simulation goes on */
    start_rolling(NULL); go(PAUSED, 1); press(key); seconds(1.); CHECK(!writes && a380x_head_on(&hsh.mount)); go(PAUSED, 0); frames(1); CHECK(writes == 5 && only_the_pilots_place());
    /* the settings cannot be saved: it works for this flight, and the tablet still has the last word */
    start_rolling("NORMAL"); flypad_full = 1; press(key); seconds(5.); CHECK(only_the_pilots_place() && !strcmp(a380x_efb_setting("CONFIG_HEAD_SHAKE", ""), "NORMAL"));
    flypad_save("SOMETHING_ELSE", "1"); seconds(5.); CHECK(only_the_pilots_place());
    flypad_save("CONFIG_HEAD_SHAKE", "HIGH"); seconds(5.); CHECK(status() == HSH_SHAKING && hsh.level == 1.7);
}
static void test_auto(void)
{
    static const char *const key = "a380x/xp12/headshake/toggle", *const nobody = "{\"other\":\"\"}";
    static const char *const signature[2] = {"com.simcoders.headshake", "com.rkApps.xprealistic"}, *const name[2] = {"HeadShake", "XPRealistic"};
    for (int k = 0; k < 2; ++k) {
        char frame[60], line[60];
        snprintf(frame, sizeof frame, "{\"other\":\"%s\"}", name[k]); snprintf(line, sizeof line, "%s is running", name[k]);
        start_rolling(NULL); CHECK(!strcmp(other(), nobody)); touches = 0;
        running = signature[k]; seconds(2.1);                                     /* it is looked for every two seconds */
        CHECK(status() == HSH_OTHER && only_the_pilots_place() && !strcmp(other(), frame) && touches == 1 && LOGGED(line));
        writes = lookups = reads = 0; seconds(20.); CHECK(!writes && !reads && lookups > 0 && lookups <= 22 && touches == 1);
        press(key); CHECK(!strcmp(told_text, "Head shake: off") && !strcmp(other(), nobody)); frames(1); CHECK(status() == HSH_STILL);
        snprintf(line, sizeof line, "Head shake: auto, off while %s runs", name[k]);
        press(key); CHECK(!strcmp(told_text, line)); frames(1); CHECK(status() == HSH_OTHER);
        flypad_save("CONFIG_HEAD_SHAKE", "NORMAL"); touches = 0; seconds(1.);      /* chosen by hand: obeyed */
        CHECK(status() == HSH_SHAKING && !strcmp(other(), nobody) && touches == 1);
        flypad_save("CONFIG_HEAD_SHAKE", "AUTO"); frames(1); CHECK(status() == HSH_OTHER && only_the_pilots_place());      /* at once */
        running = NULL; stopped = signature[k]; seconds(2.2); CHECK(!strcmp(other(), nobody));      /* installed, but switched off */
        seconds(1.); CHECK(status() == HSH_SHAKING);
    }
    /* the setting's page shows it while X-Plane is paused, too */
    start(NULL); go(PAUSED, 1); running = signature[0]; seconds(2.1); CHECK(!strcmp(other(), "{\"other\":\"HeadShake\"}") && !writes);
}

/* ---- Views that X-Plane stores and calls ---- */
static float stored[6];
static void quick_look(const char *name, int store)                               /* X-Plane's own part comes after our handler */
{
    Command *c = command(name);
    int go_on = c->call(c, xplm_CommandBegin, NULL);
    for (int i = 0; go_on && i < 6; ++i) *(store ? &stored[i] : headf(i)) = store ? *headf(i) : stored[i];
    c->call(c, xplm_CommandEnd, NULL);
}
static void test_views(void)
{
    static const float seat[6] = {0.1f, 2.2f, -26.9f, 20.f, -30.f, 0.f};
    char name[48];
    float panned[6];
    int handled = 0;
    double worst = 0.;
    start_rolling(NULL);
    for (int k = 0; k < command_count; ++k) {
        Command *c = &commands[k];
        if (!c->call || !strncmp(c->name, "a380x/", 6)) continue;
        ++handled; CHECK(c->before == 1);
        start_rolling(NULL); CHECK(a380x_head_on(&hsh.mount));
        CHECK(c->call(c, xplm_CommandBegin, NULL) == 1 && writes == 5 && only_the_pilots_place());
        seconds(1.); CHECK(a380x_head_on(&hsh.mount)); writes = 0;                 /* held: it shakes around the view called */
        CHECK(c->call(c, xplm_CommandContinue, NULL) == 1 && !writes);
        CHECK(c->call(c, xplm_CommandEnd, NULL) == 1 && writes == 5 && only_the_pilots_place());
        writes = 0; press(c->name); CHECK(!writes);                                /* nothing on the head, nothing to do */
    }
    CHECK(handled == HSH_COMMANDS && handled == 95);
    for (int i = 0; i < 20; ++i) for (int s = 0; s < 2; ++s) { snprintf(name, sizeof name, "sim/view/quick_look_%d%s", i, s ? "_mem" : ""); CHECK(command(name)->call != NULL); }
    for (int k = 0; k < 3; ++k) {                                                 /* he changes seats: X-Plane's eye points of our aircraft */
        static const char *const eyepoint[3] = {"sim/operation/eyepoint_pilot", "sim/operation/eyepoint_copilot", "sim/operation/eyepoint_toggle"};
        start_rolling("HIGH"); CHECK(command(eyepoint[k])->call != NULL); if (!command(eyepoint[k])->call) continue;
        memcpy(stored, seat, sizeof seat); quick_look(eyepoint[k], 0); seconds(5.); taxi(0.); seconds(25.); CHECK(from(seat) == 0.);
    }
    /* while paused the pilot calls and stores views as well; elsewhere the head is not ours */
    start_rolling(NULL); go(PAUSED, 1); quick_look("sim/view/quick_look_3_mem", 1); CHECK(writes == 5 && only_the_pilots_place() && !memcmp(stored, home, sizeof home));
    for (int where = 0; where < 2; ++where) {
        start_rolling(NULL); go(where ? IN_VR : EXTERNAL, 1);
        press("sim/view/default_view"); frames(1); press("sim/view/default_view"); CHECK(!writes);
    }
    /* two hundred stored and called views, and none is a hair beside the pilot's */
    start_rolling("HIGH");
    for (int k = 0; k < 200; ++k) {
        float want[6];
        press("sim/view/default_view"); put_head(k & 1 ? home : seat); frames(20 + k % 7);
        quick_look("sim/view/quick_look_5_mem", 1);
        for (int i = 0; i < 6; ++i) want[i] = k & 1 ? home[i] : seat[i], worst = fmax(worst, fabs(stored[i] - want[i]));
        frames(k % 11); *headf(3) += 30.f; frames(k % 5); quick_look("sim/view/quick_look_5", 0); frames(15); press("sim/view/glance_left");
        worst = fmax(worst, from(want) / 1000.);
    }
    CHECK(worst == 0.);
    /* the preferences are saved */
    start_rolling(NULL); hsh_view_changes(); CHECK(writes == 5 && only_the_pilots_place()); seconds(1.); CHECK(status() == HSH_SHAKING);
    start_rolling(NULL); go(EXTERNAL, 1); frames(1); hsh_view_changes(); CHECK(!writes);
    /* a held mouse pan: never written, and nothing lost */
    start_rolling(NULL); memcpy(panned, home, sizeof panned);
    for (int i = 0; i < 90; ++i) { *headf(3) += 0.7f; panned[3] += 0.7f; *headf(4) += 0.2f; panned[4] += 0.2f; frames(1); }
    CHECK(!writes && status() == HSH_WAITING); seconds(1.); CHECK(status() == HSH_SHAKING);
    press("a380x/xp12/headshake/toggle"); frames(1); CHECK(from(panned) < 0.005);
}

/* ---- The end of the plugin, a new flight ---- */
static void test_end(void)
{
    static const float moved[6] = {0.2f, 2.5f, -26.f, 70.f, -20.f, 0.f};
    double before, worst = 0.;
    /* XPluginDisable, XPluginEnable */
    start_rolling(NULL); hsh_disable(); CHECK(writes == 5 && only_the_pilots_place()); hsh_disable(); CHECK(writes == 5); seconds(1.); CHECK(status() == HSH_SHAKING);
    start_rolling(NULL); go(PAUSED, 1); hsh_disable(); CHECK(only_the_pilots_place());                           /* also while paused: it is the last chance */
    start_rolling(NULL); go(EXTERNAL, 1); frames(10); hsh_disable(); CHECK(only_the_pilots_place());              /* and with an external view on the screen, ... */
    start_rolling(NULL); go(IN_VR, 1); frames(10); put_head(moved); hsh_disable(); CHECK(!writes && from(moved) == 0.);      /* ... but not when it was moved there */
    start_rolling(NULL); for (int i = 0; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 0;               /* switched off in the air, on again at the gate */
    ref("sim/flightmodel/position/local_vy")->f[0] = -3.f; seconds(5.); hsh_disable(); taxi(0.); writes = 0; seconds(5.); CHECK(!writes && status() == HSH_STILL);
    /* XPluginStop: nothing of ours is left */
    start_rolling(NULL); hsh_shutdown(); CHECK(from(home) == 0. && writes == 5 && !accessors);
    for (int k = 0; k < command_count; ++k) CHECK(!commands[k].call);
    writes = 0; hsh_update(1. / 30., 0., 0., 0.); hsh_release(); hsh_view_changes(); hsh_new_flight(); CHECK(!writes);

    /* a new flight (or our aircraft loaded again) with the offset on the head: X-Plane leaves the head alone, ... */
    start_rolling(NULL); taxi(0.); hsh_new_flight(); seconds(5.); CHECK(only_the_pilots_place());
    /* ... or puts it to a place: that one is the pilot's then */
    start_rolling(NULL); put_head(moved); taxi(0.); hsh_new_flight(); seconds(5.); CHECK(!writes && from(moved) == 0. && status() == HSH_STILL);
    /* ... and a few frames later is not too late for it, whatever is on the screen and also while paused */
    for (int k = 0; k < 3; ++k) {
        start_rolling(NULL); if (k == 1) go(PAUSED, 1); if (k == 2) { go(EXTERNAL, 1); frames(1); }
        taxi(0.); hsh_new_flight(); if (k < 2) CHECK(only_the_pilots_place()); else CHECK(!writes);
        frames(2); put_head(moved); frames(2); if (k == 2) go(EXTERNAL, 0); if (k == 1) go(PAUSED, 0);
        writes = 0; seconds(5.); CHECK(!writes && from(moved) == 0. && status() == HSH_STILL);
    }
    /* out of the air onto the gate: no touchdown, and nothing from what the accelerations do in between */
    start_rolling(NULL); for (int i = 0; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 0;
    ref("sim/flightmodel/position/local_vy")->f[0] = -8.f; ref("sim/flightmodel/forces/g_nrml")->f[0] = 1.4f; seconds(5.);
    hsh_new_flight(); taxi(0.); ref("sim/flightmodel/forces/g_nrml")->f[0] = 3.f;
    before = from(home); frames(1); ref("sim/flightmodel/forces/g_nrml")->f[0] = 1.f;
    for (int i = 0; i < 300; ++i) { frames(1); worst = fmax(worst, from(home)); }
    CHECK(worst <= before && only_the_pilots_place());
}

/* ---- What X-Plane gives us ---- */
static void test_inputs(void)
{
    static const float at[6] = {-0.5f, 2.3f, -27.f, 0.f, 0.f, 0.f};
    double head[6], y, lowest = 0.;
    A380XHeadShakeIn in;
    start(NULL); taxi(20.);
    ref("sim/flightmodel/forces/g_axil")->f[0] = 0.2f; ref("sim/flightmodel/forces/g_side")->f[0] = 0.1f; ref("sim/flightmodel/forces/g_nrml")->f[0] = 1.1f;
    ref("sim/flightmodel/position/Q_dot")->f[0] = 2.f; ref("sim/flightmodel/position/R_dot")->f[0] = 1.f;
    ref("sim/flightmodel/position/local_vy")->f[0] = -1.5f; ref("sim/flightmodel/position/Q")->f[0] = -2.f;
    ref("sim/flightmodel/misc/machno")->f[0] = 0.2f; ref("sim/graphics/view/gloaded_internal_cam")->i[0] = 1; ref("sim/flightmodel/ground/surface_texture_type")->i[0] = 2;
    ref("sim/flightmodel2/engines/thrust_reverser_deploy_ratio")->f[2] = 0.5f; ref("sim/flightmodel2/gear/deploy_ratio")->f[4] = 0.25f;
    put_head(at); hsh_read(head); hsh_inputs(&in, head);
    CHECK(fabs(in.accel[0] + 1.962) < 1e-5 && fabs(in.accel[1] - 0.981 - 0.471239) < 1e-5 && fabs(in.accel[2] - 0.981 - 0.942478) < 1e-5);
    CHECK(fabs(in.ground_speed - 10.288) < 1e-5 && in.cas_kt == 20. && fabs(in.mach - 0.2) < 1e-6 && in.sim_g_camera && in.concrete && !in.rough);
    CHECK(fabs(in.n1[3] - 0.22) < 1e-6 && in.reverser[2] == 0.5 && in.reverser[1] == 0. && in.gear[4] == 0.25 && in.gear[0] == 1. && in.on_ground[4] == 1);
    CHECK(in.sink[0] == 0. && in.sink[1] == 0.);                                  /* the wheels are down */
    ref("sim/flightmodel2/gear/on_ground")->i[0] = 0; hsh_inputs(&in, head); CHECK(in.sink[0] == 0. && fabs(in.sink[1] - 1.5 - 0.885246) < 1e-4);
    for (int i = 0; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 0;
    hsh_inputs(&in, head); CHECK(in.sink[0] == 1.5);
    ref("sim/flightmodel2/gear/on_ground")->i[3] = 1; ref("sim/flightmodel/position/local_vy")->f[0] = -0.2f;
    hsh_inputs(&in, head); CHECK(in.sink[0] == 1.5);      /* the last value in the air */
    for (int s = 0; s < 13; ++s) {
        ref("sim/flightmodel/ground/surface_texture_type")->i[0] = s; hsh_inputs(&in, head);
        CHECK(in.concrete == (s == 2) && in.rough == (s >= 4 && s <= 6));
    }
    ref("sim/flightmodel2/gear/on_grass")->i[0] = 1; hsh_inputs(&in, head); CHECK(in.rough);

    /* a landing with 300 ft/min, then the brakes: down, then forward */
    start(NULL); taxi(136.); for (int i = 0; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 0;
    ref("sim/flightmodel/position/local_vy")->f[0] = -1.524f; fps = 60.; seconds(5.);
    ref("sim/flightmodel/position/local_vy")->f[0] = 0.f; for (int i = 1; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 1;
    for (int i = 0; i < 30; ++i) { frames(1); y = 1000. * ((double)*headf(1) - (double)home[1]); lowest = fmin(lowest, y); }
    CHECK(lowest < -9. && lowest > -15.);
    ref("sim/flightmodel2/gear/on_ground")->i[0] = 1; ref("sim/flightmodel/forces/g_axil")->f[0] = 0.25f; seconds(0.5); CHECK(1000. * ((double)*headf(2) - (double)home[2]) < -8.);
    /* from our own systems */
    start(NULL); for (int i = 0; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 0, ref("sim/flightmodel2/gear/deploy_ratio")->f[i] = 0.f;
    ref("sim/flightmodel/position/indicated_airspeed")->f[0] = 250.f; seconds(5.); CHECK(!writes);
    for (int k = 0; k < 3; ++k) {
        for (int i = 0; i < 90; ++i) hsh_update(1. / 30., k == 0, k == 1, k == 2);
        CHECK(status() == HSH_SHAKING); seconds(20.); CHECK(status() == HSH_STILL && only_the_pilots_place());
    }
}
static int is_finite(void) { for (int i = 0; i < 6; ++i) if (!isfinite(*headf(i))) return 0; return 1; }
static void test_bad_numbers(void)
{
    char line[160];
    for (int k = HSR_AXIL; k < HSR_COUNT; ++k) for (int odd = 0; odd < 2; ++odd) {
        Ref *r;
        float kept[16];
        if (k == HSR_ON_GROUND || (k >= HSR_VR && k <= HSR_TOBII) || k == HSR_SURFACE || k == HSR_GRASS) continue;      /* int */
        start_rolling(NULL); r = ref(hsh_names[k]); memcpy(kept, r->f, sizeof kept);
        for (int i = 0; i < 16; ++i) r->f[i] = odd ? INFINITY : NAN;
        for (int i = 0; i < 300; ++i) { frames(1); if (!is_finite() || from(home) > 26.) { CHECK(!"a head in the cockpit"); break; } }
        CHECK(status() == HSH_SHAKING || k == HSR_GS);                             /* without the ground speed nothing rolls */
        if (k == HSR_VY || k == HSR_Q) { for (int i = 0; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 0; frames(9); }       /* they count in the air */
        snprintf(line, sizeof line, "%s is not a number", hsh_names[k]);
        if (k < HSR_SURFACE) CHECK(LOGGED(line)); else CHECK(LOGGED("a value is not a number"));
        { char *first = strstr(log_text, "not a number"); CHECK(first && !strstr(first + 1, "not a number")); }     /* once */
        memcpy(r->f, kept, sizeof kept); taxi(0.); seconds(25.); CHECK(status() == HSH_STILL && only_the_pilots_place());
    }
    /* our own values */
    for (int k = 0; k < 3; ++k) {
        start_rolling(NULL); for (int i = 0; i < 90; ++i) hsh_update(1. / 30., k == 0 ? NAN : 0., k == 1 ? NAN : 0., k == 2 ? NAN : 0.);
        CHECK(is_finite() && status() == HSH_SHAKING && LOGGED("a value is not a number"));
    }
    /* the head itself: we touch it only when it is somewhere again */
    for (int k = 0; k < 6; ++k) {
        start_rolling(NULL); *headf(k) = NAN; seconds(5.); CHECK(!writes && status() == HSH_WAITING);
        press("sim/view/default_view"); CHECK(!writes); put_head(home); seconds(5.); CHECK(status() == HSH_SHAKING && is_finite());
        flypad_save("CONFIG_HEAD_SHAKE", "OFF"); frames(1); CHECK(is_finite() && from(home) < 13.);
    }
    /* no time, or a broken one */
    start_rolling(NULL); reads = 0; hsh_update(0., 0., 0., 0.); hsh_update(-1., 0., 0., 0.); hsh_update(NAN, 0., 0., 0.); CHECK(!writes && !reads);
}
static void test_missing(void)
{
    char line[200];
    for (int k = 0; k < HSR_COUNT; ++k) {
        absent = hsh_names[k]; start(NULL); absent = NULL; taxi(60.);
        snprintf(line, sizeof line, "A380X head shake: X-Plane has no %s; %s\n", hsh_names[k], k < HSR_NEEDED ? "no effect" : "what depends on it does not shake");
        CHECK(!strcmp(log_text, line)); seconds(5.);
        if (k < HSR_NEEDED) {
            CHECK(!writes && !reads && status() == HSH_STILL);
            press("sim/view/default_view"); press("a380x/xp12/headshake/toggle"); hsh_release(); hsh_new_flight(); hsh_view_changes(); CHECK(!writes);
        } else { CHECK(status() == (k == HSR_GS ? HSH_STILL : HSH_SHAKING)); taxi(0.); seconds(25.); CHECK(only_the_pilots_place()); }
    }
}

/* ---- Somebody else moves the head all the time; slow computers; what it costs ---- */
static void test_tracker(void)
{
    static const char *const who[3] = {NULL, "sim/graphics/view/eq_trackir", "sim/graphics/view/eq_tobii_eyetracker"};
    for (int k = 0; k < 3; ++k) {
        start(NULL); taxi(60.); if (who[k]) ref(who[k])->i[0] = 1;
        for (int i = 0; i < 30 * 60; ++i) {
            float at[6];
            for (int j = 0; j < 6; ++j) at[j] = home[j] + 0.01f * (float)sin(0.1 * i + j);
            put_head(at); frames(1); if (from(at) != 0.) { CHECK(!"the tracker's place"); break; }
            if (i == 30 * 9) CHECK(!*log_text);
        }
        CHECK(!writes && status() == HSH_WAITING);
        if (who[k]) CHECK(!*log_text);
        else { char *first = strstr(log_text, "moves the pilot's head all the time"); CHECK(first && !strstr(first + 1, "moves the pilot's head")); }
        seconds(1.); CHECK(status() == HSH_SHAKING);                               /* it lets go */
    }
    /* a pilot who looks around now and then is no tracker */
    start(NULL); taxi(60.);
    for (int i = 0; i < 60; ++i) { for (int j = 0; j < 30; ++j) { *headf(3) += i & 1 ? 1.f : -1.f; frames(1); } seconds(2.); }
    CHECK(!*log_text && status() == HSH_SHAKING);
}
static void test_slow(void)
{
    static const double rate[3] = {5., 2., 0.5};
    for (int k = 0; k < 3; ++k) {
        float want[6];
        double worst = 0.;
        start(NULL); fps = rate[k]; taxi(60.); ref("sim/flightmodel/ground/surface_texture_type")->i[0] = 2;
        frames(3); CHECK(!writes);                                                /* it looks for three frames, however long they are */
        for (int i = 0; i < 1000; ++i) { frames(1); worst = fmax(worst, from(home)); }
        CHECK(status() == HSH_SHAKING && worst > 1. && worst < 12.);
        memcpy(want, home, sizeof want); *headf(3) += 20.f; want[3] += 20.f; writes = 0; frames(3); CHECK(!writes); frames(10); CHECK(writes > 0);
        ref("sim/flightmodel/position/local_vy")->f[0] = -2.f; for (int i = 0; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 0;
        frames(20); for (int i = 0; i < 5; ++i) ref("sim/flightmodel2/gear/on_ground")->i[i] = 1;
        worst = 0.; for (int i = 0; i < 50; ++i) { frames(1); worst = fmax(worst, from(want)); } CHECK(worst > 3. && worst < 26. && is_finite());
        hsh_release(); CHECK(from(want) < 0.005);
        seconds(5.); taxi(0.); frames(300); writes = 0; frames(100); CHECK(!writes && from(want) < 0.005 && status() == HSH_STILL);
    }
}
static double cost(int n) { clock_t t = clock(); frames(n); return 1e6 * (double)(clock() - t) / CLOCKS_PER_SEC / n; }

int main(void)
{
    double on, off;
    int on_reads;
    test_cockpit(); test_limits(); test_elsewhere(); test_setting(); test_key(); test_auto(); test_views(); test_end(); test_inputs(); test_bad_numbers(); test_missing(); test_tracker(); test_slow();
    CHECK(!heading_writes && !other_writes);
    start_rolling(NULL); reads = 0; frames(1); on_reads = reads; on = cost(200000);
    flypad_save("CONFIG_HEAD_SHAKE", "OFF"); frames(2); off = cost(200000);
    CHECK(on_reads <= 32 && on < 100. && off < 5.);
    hsh_shutdown();
    printf("head shake in X-Plane: views, setting, key, other plugins, end, new flight, bad data, 5 fps: %d checks, %d failures "
           "(%d datarefs a frame, %.1f us on, %.2f us off)\n", checks, failures, on_reads, on, off);
    return failures != 0;
}
