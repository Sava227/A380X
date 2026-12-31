/* SPDX-License-Identifier: GPL-3.0-or-later
 * The cockpit windows: a380x_windows.h (which heater is on, the wiper's crank) and a380x_windows.inc against a mock of X-Plane that
 * counts every write: the pushbutton, X-Plane's own keys, supply, failures, the glass on the flyPad and on its key, missing datarefs. */
/* with: a380x_efb_core.c */
#include <stdlib.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#include "test_flypad_settings.h"
#include "a380x_ovhd_lamps.h"
#include "a380x_elec_power.h"

/* ---- X-Plane ---- */
typedef struct { char name[80]; int i[4]; XPLMGetDatai_f get; XPLMSetDatai_f set; void *r; } Ref;
typedef struct { char name[64], text[80]; XPLMCommandCallback_f call; void *r; } Command;
static Ref refs[48];
static Command commands[16];
static const char *absent;                                                        /* a dataref X-Plane does not have */
static int ref_count, command_count, writes, reads;
static char log_text[2000];

static Ref *ref(const char *name)
{
    int k = 0;
    while (k < ref_count && strcmp(refs[k].name, name)) ++k;
    if (k == ref_count) { assert(k < 48); snprintf(refs[ref_count++].name, sizeof refs->name, "%s", name); }
    return &refs[k];
}
XPLMDataRef XPLMFindDataRef(const char *name) { return absent && !strcmp(absent, name) ? NULL : ref(name); }
int XPLMGetDatai(XPLMDataRef r) { Ref *d = r; ++reads; return d->get ? d->get(d->r) : d->i[0]; }
void XPLMSetDatai(XPLMDataRef r, int v) { Ref *d = r; ++writes; if (d->set) d->set(d->r, v); else d->i[0] = v; }
int XPLMGetDatavi(XPLMDataRef r, int *v, int at, int n) { ++reads; assert(at + n <= 4); memcpy(v, ((Ref *)r)->i + at, sizeof(int) * (size_t)n); return n; }
void XPLMSetDatavi(XPLMDataRef r, int *v, int at, int n) { ++writes; assert(at + n <= 4); memcpy(((Ref *)r)->i + at, v, sizeof(int) * (size_t)n); }
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf,
    XPLMGetDatad_f rd, XPLMSetDatad_f wd, XPLMGetDatavi_f rvi, XPLMSetDatavi_f wvi, XPLMGetDatavf_f rvf, XPLMSetDatavf_f wvf, XPLMGetDatab_f rb, XPLMSetDatab_f wb, void *r, void *w)
{
    Ref *d = ref(name);
    (void)rf; (void)wf; (void)rd; (void)wd; (void)rvi; (void)wvi; (void)rvf; (void)wvf; (void)rb; (void)wb;
    assert(type == xplmType_Int && ri && writable == (wi != NULL) && r == w && !d->get);
    d->get = ri; d->set = wi; d->r = r;
    return d;
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { Ref *d = r; assert(d->get); d->get = NULL; d->set = NULL; }
static Command *command(const char *name)
{
    int k = 0;
    while (k < command_count && strcmp(commands[k].name, name)) ++k;
    if (k == command_count) { assert(k < 16); snprintf(commands[command_count++].name, sizeof commands->name, "%s", name); }
    return &commands[k];
}
XPLMCommandRef XPLMFindCommand(const char *name) { return command(name); }
XPLMCommandRef XPLMCreateCommand(const char *name, const char *text) { Command *c = command(name); snprintf(c->text, sizeof c->text, "%s", text); return c; }
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f call, int before, void *r) { Command *k = c; assert(!k->call && before); k->call = call; k->r = r; }
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f call, int before, void *r) { Command *k = c; assert(k->call == call && k->r == r && before); k->call = NULL; }
void XPLMDebugString(const char *text) { size_t n = strlen(log_text); snprintf(log_text + n, sizeof log_text - n, "%s", text); }

static int told, plugin_enabled = 1;
static char told_text[80];
void a380x_efb_tell(A380XEfbTell kind, const char *text) { assert(kind == A380X_EFB_NOTICE); ++told; snprintf(told_text, sizeof told_text, "%s", text); }
static A380XOvhdInputs ovhd_in;

#include "a380x_windows.inc"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("%d: %s\n", __LINE__, #c); ++failures; } } while (0)

static int value(const char *name) { return XPLMGetDatai(ref(name)); }
static int shown(void) { int s = value("a380x/xp12/windows/glass_shown"); CHECK(value("a380x/xp12/windows/glass_hidden") == !s); return s; }
static int position(void) { return value("a380x/xp12/ovhd/pb/probes_window_heat"); }
static int press(const char *name)                                                /* begin, held, let go; does X-Plane get it too? */
{
    Command *c = command(name);
    int more = 1, ice = !strncmp(name, "sim/ice/window_heat_", 20);
    assert(c->call);
    more &= c->call(c, xplm_CommandBegin, c->r); more &= c->call(c, xplm_CommandContinue, c->r); more &= c->call(c, xplm_CommandEnd, c->r);
    if (more && ice) { int *w = ref("sim/cockpit2/ice/ice_window_heat_on_window")->i; w[0] = strstr(name, "tog") ? !w[0] : strstr(name, "_on") != NULL; }
    return more;
}
static int engine, flying;
static void run(float seconds) { for (int k = 0; k < (int)(seconds * 40.f + .5f); ++k) win_update(.025f, engine, flying); }
/* which heaters X-Plane has on: windows 0..3, pitot 4..6, static 7..9, AOA 10..12, TAT 13..15 */
static unsigned heaters(void)
{
    unsigned on = 0;
    for (int i = 0; i < A380X_HEATERS; ++i) on |= (unsigned)(ref(a380x_heaters[i].name)->i[a380x_heaters[i].index < 0 ? 0 : a380x_heaters[i].index] != 0) << i;
    return on;
}
static void start(const char *setting)
{
    if (win.shown_ref) win_shutdown();
    memset(refs, 0, sizeof refs); ref_count = 0; memset(log_text, 0, sizeof log_text); memset(&ovhd_in, 0, sizeof ovhd_in);
    flypad_full = 0; flypad_entries = 0; ++flypad_revision; engine = flying = 0; plugin_enabled = 1;
    a380x_power.available = 1; a380x_power.bus = A380X_ELN_BIT(A380X_ELN_AC1) | A380X_ELN_BIT(A380X_ELN_AC2) | A380X_ELN_BIT(A380X_ELN_AC_ESS);
    if (setting) flypad_save("CONFIG_WINDOW_GLASS", setting);
    win_init();
    told = writes = 0;
}
enum { WINDOWS = 0xF, PITOT = 0x70, STATIC = 0x380, AOA = 0x1C00, TAT = 0xE000, GROUND = WINDOWS | PITOT | STATIC | AOA, ALL = GROUND | TAT,
       LEFT = 1 << 0 | 1 << 2 | 1 << 4 | 1 << 7 | 1 << 10 | 1 << 13, RIGHT = 1 << 1 | 1 << 3 | 1 << 5 | 1 << 8 | 1 << 11 | 1 << 14 };

static void test_heat(void)
{
    start(NULL); run(1.f);
    CHECK(heaters() == 0 && writes == 0 && position() == 0);                      /* parked, cold and dark: nothing is touched */
    engine = 1; run(.3f);
    CHECK(heaters() == GROUND && writes == 13 && position() == 0);                /* AUTO; the TAT probes wait for the air */
    writes = 0; run(5.f); CHECK(writes == 0);
    flying = 1; run(.3f); CHECK(heaters() == ALL && writes == 3);
    engine = 0; run(1.f); CHECK(heaters() == ALL);                                /* all engines out in the air: heated */
    flying = 0; run(1.f); CHECK(heaters() == 0);
    CHECK(press("a380x/xp12/ovhd/pb/probes_window_heat") && position() == 1);     /* before the engine start */
    run(.05f); CHECK(heaters() == GROUND);                                        /* at once, not after a quarter of a second */
    CHECK(press("sim/ice/window_heat_tog") && position() == 0); run(.3f); CHECK(heaters() == 0);
    press("sim/ice/window_heat_on"); press("sim/ice/window_heat_on"); run(.3f); CHECK(position() == 1 && heaters() == GROUND);
    engine = 1; press("sim/ice/window_heat_off"); run(.3f);
    CHECK(position() == 0 && heaters() == GROUND);                                /* AUTO with an engine: X-Plane's "off" is undone */
    press("sim/ice/pitot_heat0_tog"); CHECK(position() == 1);
    press("sim/ice/pitot_heat0_off"); CHECK(position() == 0);
    press("sim/ice/pitot_heat0_on"); CHECK(position() == 1);
    XPLMSetDatai(ref("a380x/xp12/ovhd/pb/probes_window_heat"), 0); CHECK(position() == 0);
    ref("sim/cockpit2/ice/ice_pitot_heat_on_pilot")->i[0] = 0; run(.3f); CHECK(heaters() == GROUND);
}

static void test_supply_and_failures(void)
{
    start(NULL); engine = flying = 1; run(.3f); CHECK(heaters() == ALL);
    a380x_power.bus = A380X_ELN_BIT(A380X_ELN_AC_ESS); run(.3f); CHECK(heaters() == LEFT);        /* on the ram air turbine */
    a380x_power.bus = A380X_ELN_BIT(A380X_ELN_AC2); run(.3f); CHECK(heaters() == RIGHT);
    a380x_power.bus = 0; run(.3f); CHECK(heaters() == 0);
    a380x_power.available = 0; run(.3f); CHECK(heaters() == ALL);                 /* no network of ours: as if supplied */
    ref("sim/operation/failures/rel_ice_window_heat")->i[0] = 6; ref("sim/operation/failures/rel_ice_window_heat_r_side")->i[0] = 6; run(.3f);
    CHECK(heaters() == (unsigned)(ALL & ~(1 << 0 | 1 << 3)));
    ref("sim/operation/failures/rel_ice_window_heat")->i[0] = 4; run(.3f);        /* only armed */
    CHECK(heaters() == (unsigned)(ALL & ~(1 << 3)));
    for (int i = 0; i < A380X_HEATERS; ++i) {                                     /* every heater has a supply, and only its own switch */
        A380XHeatIn in = {1, 0, 1, a380x_heaters[i].supply, {0}};
        CHECK(a380x_heater_on(&in, i)); in.buses = 0; CHECK(!a380x_heater_on(&in, i));
        for (int k = 0; k < i; ++k) CHECK(strcmp(a380x_heaters[i].name, a380x_heaters[k].name) || a380x_heaters[i].index != a380x_heaters[k].index);
    }
}

static void test_glass(void)
{
    start(NULL); CHECK(shown() == 1);                                             /* on at first, before the first frame */
    start("0"); CHECK(shown() == 0); run(1.f); CHECK(shown() == 0);
    flypad_save("CONFIG_WINDOW_GLASS", "1"); win_update(.01f, 0, 0); CHECK(shown() == 1);         /* the next frame */
    flypad_save("CONFIG_WINDOW_GLASS", "0"); win_update(.01f, 0, 0); CHECK(shown() == 0);
    press("a380x/xp12/windows/glass_toggle");
    CHECK(shown() == 1 && told == 1 && !strcmp(told_text, "Window glass: on") && !strcmp(a380x_efb_setting("CONFIG_WINDOW_GLASS", ""), "1"));
    press("a380x/xp12/windows/glass_toggle");
    CHECK(shown() == 0 && told == 2 && !strcmp(told_text, "Window glass: off") && !strcmp(a380x_efb_setting("CONFIG_WINDOW_GLASS", ""), "0"));
    start(NULL); flypad_full = 1; press("a380x/xp12/windows/glass_toggle"); run(1.f); CHECK(shown() == 0);      /* it works when it cannot be saved */
    start("rubbish"); CHECK(shown() == 1);
    CHECK(strstr(command("a380x/xp12/windows/glass_toggle")->text, "Window glass") && strstr(command("a380x/xp12/ovhd/pb/probes_window_heat")->text, "PROBE & WINDOW HEAT"));
}

static void test_missing(void)
{
    static const char *const names[] = {"sim/cockpit2/ice/ice_window_heat_on_window", "sim/cockpit2/ice/ice_TAT_heat_on_stby", "sim/operation/failures/rel_ice_window_heat"};
    static const unsigned left[] = {ALL & ~WINDOWS, ALL & ~(1 << 15), ALL};
    for (int k = 0; k < 3; ++k) {
        absent = names[k]; start(NULL); engine = flying = 1; run(.5f);
        CHECK(heaters() == left[k] && shown() == 1);
        CHECK(k == 2 ? !*log_text : strstr(log_text, names[k]) && strchr(log_text, '\n') == log_text + strlen(log_text) - 1);
    }
    absent = NULL; start(NULL); CHECK(!*log_text);
    plugin_enabled = 0; press("a380x/xp12/ovhd/pb/probes_window_heat"); XPLMSetDatai(ref("a380x/xp12/ovhd/pb/probes_window_heat"), 1); CHECK(position() == 0);
    press("a380x/xp12/windows/glass_toggle"); CHECK(shown() == 1 && told == 0 && flypad_entries == 0);      /* a plugin that is off does nothing */
    win_shutdown();
    for (int k = 0; k < command_count; ++k) CHECK(!commands[k].call);
    for (int k = 0; k < ref_count; ++k) CHECK(!refs[k].get);
}

/* How often a blade is at rest in a minute, how fast it is at most, where it stops. */
static void test_wiper(void)
{
    static const struct { int mode, strokes; } speeds[] = {{1, 112}, {2, 158}};
    for (int k = 0; k < 2; ++k) for (int fps = 12; fps <= 120; fps += 27) {
        float turn = 0.f, before = 0.f, fastest = 0.f;
        int up = 1, strokes = 0;
        for (int i = 0; i < 60 * fps; ++i) {
            float s = a380x_wiper(&turn, speeds[k].mode, 1.f / (float)fps);
            if ((s > before) != up) { up = !up; ++strokes; }
            CHECK(s >= 0.f && s <= 1.f);
            fastest = fmaxf(fastest, fabsf(s - before) * (float)fps); before = s;
        }
        CHECK(abs(strokes - speeds[k].strokes) <= 1);
        CHECK(fastest < 1.5708f * (k ? 2.64f : 1.88f));
    }
    for (int at = 1; at < 40; ++at) {                                             /* OFF at any moment: once to the end, back, and still */
        float turn = 0.f, s = 0.f, highest;
        int i;
        for (i = 0; i < at; ++i) s = a380x_wiper(&turn, 2, .025f);
        highest = s;
        for (i = 0; i < 60 && turn > 0.f; ++i) { s = a380x_wiper(&turn, 0, .025f); highest = fmaxf(highest, s); }
        CHECK(s == 0.f && turn == 0.f && i <= 43 && highest <= 1.f);
        CHECK(a380x_wiper(&turn, 0, 5.f) == 0.f);
    }
}

int main(void)
{
    test_heat(); test_supply_and_failures(); test_glass(); test_missing(); test_wiper();
    printf(failures ? "windows: %d of %d checks failed\n" : "windows: heat, supply, failures, glass, wipers: %d checks\n", failures ? failures : checks, checks);
    return failures != 0;
}
