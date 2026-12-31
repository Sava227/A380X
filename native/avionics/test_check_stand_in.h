/* SPDX-License-Identifier: GPL-3.0-or-later
 * test_check_stand_in.h: the rest of A380XAvionics as far as the Aircraft Check (a380x_check.inc) asks it, all in order after
 * check_all_well(). For its own test (test_part_check_adapter.c) and, with CHECK_SESSION, for the tablet's test
 * (test_efb_adapter.c), where the page meets the real a380x_check.inc and a small X-Plane folder of its own. */
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMPlugin.h"
#include "a380x_navdata.h"
#include "a380x_wasm_link.h"
#include "a380x_xpkit_supervisor.h"

static struct { XPLMPluginID plugin; uint32_t mask; } wasm_owns;
static int wasm_owned(uint32_t bit) { return (wasm_owns.mask & bit) != 0; }
enum { FCTLR_PAUSED, FCTLR_REPLAY, FCTLR_OVR_STEER, FCTLR_COUNT };
enum { FCTL_WAY_ARTSTAB, FCTL_WAY_SUMS, FCTL_WAY_NONE };
static struct { int ready, laws_on, channel_free, own_steer, way, raw[FCTLR_COUNT]; } fctl;
static int fctl_rawi(int k) { return fctl.raw[k]; }
static struct { XPLMDataRef override_throttle; int own_throttle; } fcu;
static struct { int lease; } fcu_thrust_link;
static struct { int calibrated; } fcu_thrust;
static struct { int present, refused_logged, athr; } afsl;
static int afsl_active(void) { return afsl.present; }
static int afsl_athr_driving(void) { return afsl.athr; }
static int xpap_athr_driving(void) { return 0; }
enum { XPKIT_WEB_NONE, XPKIT_WEB_RUNNING, XPKIT_WEB_RESTARTING };
static int xpkit_web, xpkit_native_selected;
static A380XXpKitSupervisor xpkit_sup;
static const char *xpkit_advice, *xpkit_advised;
static A380XNavdata *fmsa_nav;
static int fmsa_nav_loaded;
static A380XNavStats nav_stats;
static A380XNavCycle nav_cycle;
void a380x_nav_stats(A380XNavdata *nav, A380XNavStats *out) { *out = *(A380XNavStats *)(void *)nav; }
const A380XNavCycle *a380x_nav_cycle(A380XNavdata *nav) { return nav ? &nav_cycle : NULL; }
enum { AUR_TERRAIN_AHEAD = 3, AUR_COUNT = 31 };
static struct { int loaded; struct { void *data; } sample[AUR_COUNT]; } aur;
static struct { struct { int nclip; } pack; struct { void *data; } clip[400]; } fbs;
static struct { enum { TEXSET_UNKNOWN, TEXSET_FULL, TEXSET_2K } set; int mb; } texset;
static struct { char code[2][80], callsign[12]; } cpda;
#ifndef A380X_CRASH_PARTS_INC
#define A380X_CRASH_PARTS_INC
enum { CM_NOTHING, CM_NORMAL, CM_NOT_OURS, CM_OURS };
static struct { struct { int end; char part[28]; float seconds; } last; } crash;
#endif
#ifndef CHECK_SESSION
static const char *fpst_line(void) { return "cabin Always 31.0 31.2, Automatic 37.5 37.6: +21 %"; }
#endif

static void check_all_well(XPLMPluginID modules)     /* modules: the number of A380XWasm */
{
    memset(&fctl, 0, sizeof fctl); fctl.ready = fctl.laws_on = fctl.channel_free = 1;
    fcu.own_throttle = fcu_thrust_link.lease = 0; fcu_thrust.calibrated = 1;
    fcu.override_throttle = XPLMFindDataRef("sim/operation/override/override_throttles");
    memset(&afsl, 0, sizeof afsl); afsl.present = 1;
    xpkit_web = XPKIT_WEB_RUNNING; xpkit_native_selected = 0; memset(&xpkit_sup, 0, sizeof xpkit_sup); xpkit_sup.first_frame_at = 1.; xpkit_advice = xpkit_advised = NULL;
    wasm_owns.plugin = modules; wasm_owns.mask = A380X_WASM_OWNS_HYDRAULICS;
    fmsa_nav = (A380XNavdata *)(void *)&nav_stats; fmsa_nav_loaded = 1;
    memset(&nav_stats, 0, sizeof nav_stats); nav_stats.waypoints = 200000; nav_stats.navaids = 14000;
    memset(&nav_cycle, 0, sizeof nav_cycle); nav_cycle.valid = 1; strcpy(nav_cycle.airac, "9912"); nav_cycle.exp_year = 2099; nav_cycle.exp_month = 12; nav_cycle.exp_day = 30;
    memset(aur.sample, 0, sizeof aur.sample); aur.loaded = AUR_COUNT - 1;                 /* the voice that is no part of the aircraft is missing */
    fbs.pack.nclip = 335; for (int i = 0; i < fbs.pack.nclip; ++i) fbs.clip[i].data = &fbs;
    texset.set = TEXSET_FULL; texset.mb = 1250;
    memset(&cpda, 0, sizeof cpda);
    crash.last.end = CM_NORMAL; crash.last.seconds = 5700.f; strcpy(crash.last.part, "ADIRS and overhead panel");
}

#ifdef CHECK_SESSION
/* The tablet's session: an X-Plane of a few files in the folder of its settings; its Output/A380X-XP12_report.txt is a real one.
 * "set mock/check/trouble -1 <n>": 0 all in order, 1 some rows look here, 2 the longest sentence of every row. */
#include <sys/stat.h>
#include "XPLMMenus.h"
#include "XPLMProcessing.h"
#ifndef A380X_VERSION
#define A380X_VERSION "0.2.0-beta.20261231"
#endif
#ifndef A380X_XPKIT
#define A380X_XPKIT 1
#endif
static struct { const char *signature, *name, *version; int on; } check_plugin[] = {
    {"org.a380x.xp12.fbw-avionics.v1", "A380X FBW Avionics", A380X_VERSION, 1}, {"a380x.afs", "A380X AFS", A380X_VERSION, 1},
    {"org.a380x.xp12.ground", "A380X Ground Equipment", A380X_VERSION, 1}, {"org.a380x.xp12.trim.v1", "A380X Trim", A380X_VERSION, 1},
    {"org.a380x.xp12.door-timing", "A380X Doors", A380X_VERSION, 1}, {"org.a380x.xp12.oit", "A380X OIT", A380X_VERSION, 1},
    {"org.a380x.xp12.aileron-visual-datarefs.v1", "A380X Surfaces", A380X_VERSION, 1}, {"org.a380x.xp12.wasm", "A380X FlyByWire WASM", "", 1},
    {"CarstenLynker.FlyWithLuaNG+", "FlyWithLua NG+", "", 1}, {"some.weather", "A Weather Add-on", "", 1}, {"some.other", "Another Add-on", "", 0}};
enum { CHECK_PLUGINS = sizeof check_plugin / sizeof *check_plugin, CHECK_FIRST_ID = 40 };
static int check_trouble;
static double check_clock;
static int check_id_there(int k) { return k < 6 || check_trouble < 2 || k > 6; }           /* trouble 2: the control surfaces' plugin is missing */
static int check_plugins(void) { return CHECK_PLUGINS; }
static XPLMPluginID check_plugin_at(int k) { return CHECK_FIRST_ID + k; }
static XPLMPluginID check_plugin_by(const char *signature)
{
    for (int k = 0; k < CHECK_PLUGINS; ++k) if (!strcmp(check_plugin[k].signature, signature) && check_id_there(k)) return CHECK_FIRST_ID + k;
    return XPLM_NO_PLUGIN_ID;
}
static int check_plugin_on(XPLMPluginID id) { return id >= CHECK_FIRST_ID && check_plugin[id - CHECK_FIRST_ID].on; }
static void check_root(char *path) { snprintf(path, 1024, "%.*s/", (int)(strrchr(mock_prefs, '/') - mock_prefs), mock_prefs); }
static void check_plugin_info(XPLMPluginID id, char *name, char *path, char *signature, char *text)
{
    if (path) { check_root(path); strcat(path, "Aircraft/A380X/plugins/A380XAvionics/mac_x64/A380XAvionics.xpl"); }
    if (id < CHECK_FIRST_ID) return;
    if (name) strcpy(name, check_plugin[id - CHECK_FIRST_ID].name);
    if (signature) strcpy(signature, check_plugin[id - CHECK_FIRST_ID].signature);
    if (text) sprintf(text, "A part of the aircraft. Version %s", check_plugin[id - CHECK_FIRST_ID].version);
}
static XPLMMenuID check_no_menu(void) { return NULL; }
static int check_no_item(XPLMMenuID menu, const char *item, XPLMCommandRef command) { (void)menu; (void)item; (void)command; return -1; }
static void check_no_removal(XPLMMenuID menu, int item) { (void)menu; (void)item; }
static float check_elapsed(void) { return (float)check_clock; }
#include "test_fps_session.h"          /* its line in the report is the real one */
#define XPLMCountPlugins check_plugins
#define XPLMGetNthPlugin check_plugin_at
#define XPLMFindPluginBySignature check_plugin_by
#define XPLMIsPluginEnabled check_plugin_on
#define XPLMGetPluginInfo check_plugin_info
#define XPLMGetSystemPath check_root
#define XPLMFindAircraftMenu check_no_menu
#define XPLMAppendMenuItemWithCommand check_no_item
#define XPLMRemoveMenuItem check_no_removal
#define XPLMGetElapsedTime check_elapsed
#include "a380x_check.inc"
#undef XPLMCountPlugins
#undef XPLMGetNthPlugin
#undef XPLMFindPluginBySignature
#undef XPLMIsPluginEnabled
#undef XPLMGetPluginInfo
#undef XPLMGetSystemPath
#undef XPLMFindAircraftMenu
#undef XPLMAppendMenuItemWithCommand
#undef XPLMRemoveMenuItem
#undef XPLMGetElapsedTime

static void check_file(const char *name, const char *mode, const char *text)              /* below the session's X-Plane folder, with the folders to it */
{
    char path[1300];
    FILE *f;
    check_root(path);
    for (char *s = path + strlen(path); (*s = *name); ++s, ++name) if (*s == '/') { *s = 0; mkdir(path, 0755); *s = '/'; }
    if (*mode && (f = fopen(path, mode)) != NULL) { fputs(text, f); fclose(f); }
}
static void check_facts(void)
{
    const int t = check_trouble;
    char report[1300];
    check_root(report);
    strcat(report, CHK_REPORT);
    remove(report);
    if (t == 2) mkdir(report, 0755);                                                     /* a folder in its place: it cannot be written */
    check_all_well(CHECK_FIRST_ID + 7);
    data_named("a380x/wasm/running")->value = t == 2 ? 3 : 4;
    check_plugin[2].version = t ? "0.1.0-alpha.20261220" : A380X_VERSION;
    check_plugin[1].on = t != 2;
    check_file("Log.txt", "ab", t ? "0:15:35.075 I/TEX: Target scale moved to 0.062500. Texture usage is 5.74 gb out of 5.40 gb available.\n" : "0:15:36.075 I/TEX: Target scale moved to 1.000000. Texture usage is 3.74 gb out of 7.40 gb available.\n");
    if (t) { fctl.channel_free = 0; nav_cycle.exp_year = 2026; xpkit_sup.restarts = 1; }
    chk.scripts[0] = 0;
    if (t < 2) return;
    fctl.channel_free = 1; fcu.override_throttle = data_named("mock/check/trouble");         /* it is not 0: somebody holds them */
    xpkit_web = XPKIT_WEB_NONE; xpkit_advised = a380x_xpkit_sup_advice(1, 0);
    nav_stats.custom_nav = 1; fbs.clip[0].data = NULL; texset.set = TEXSET_UNKNOWN; crash.last.end = CM_OURS; data_named("sim/operation/sound/sound_on")->value = 0;
    snprintf(chk.scripts, sizeof chk.scripts, "A380X_XP12_Avionics.lua, A380X_XP12_Autopilot.lua, A380X_XP12_EFB.lua");
}
static void check_begin(void)
{
    static const char system[] = "Log.txt for X-Plane 12.4.4-r2-e8642cec (build 124419 Apple Silicon, Metal 0123456789abcdef0123456789abcdef01234567)\n"
        "macOS: Version 26.4.1 (Build 25E253)\nCPU type: Apple M1 Pro - Speed: 0.0-0.4 GHz - Cores: 10 Bus speed (mhz): 0 RAM (MB): 16384\n"
        "Metal Device        : Apple M1 Pro\nDevice memory       : 12713115648\nA380X version: " A380X_VERSION " (A380XGround)\n";
    check_file("Log.txt", "wb", system);
    check_file("Output/", "", "");
    check_file("Aircraft/A380X/plugins/A380XAvionics/mac_x64/A380XDisplayHost", "wb", A380X_VERSION_MARK A380X_VERSION);
    data_named("sim/operation/sound/sound_on")->value = 1;
    chk_init();
    check_facts();
}
static void check_frame(double dt)
{
    const int trouble = (int)data_named("mock/check/trouble")->value;
    static int turn;
    check_clock += dt;
    if (trouble != check_trouble) { check_trouble = trouble; check_facts(); }
    if (trouble < 2) chk_update(dt); else if (!(turn = (turn + 1) % 3)) chk_update(3. * dt);      /* a third of the frames: 13 a second */
}
#endif
