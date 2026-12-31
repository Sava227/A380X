/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_check.inc against an X-Plane made of a few files in an empty folder: the page's rows, what it costs with the page closed,
 * the one line about different versions, and the report with a made-up account, codes and paths, of which nothing may get into
 * the file. The sentences and the filter themselves: test_part_check.c. */
/* with: a380x_efb_core.c */
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include "XPLMDataAccess.h"
#include "XPLMMenus.h"
#include "XPLMPlanes.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"
#include "test_flypad_settings.h"

/* ---- X-Plane ---- */
#define ACCOUNT "fred.flug"
static char root[700], aircraft[900], log_text[8000], spoken[400], told_text[400];
typedef struct { char name[90]; int type; double v[4]; } Ref;
static Ref refs[200];
static int ref_count, no_refs, calls, finds, speeches, tells, touches, disabled_menu;
static A380XEfbTell told_kind;
static double clock_s;

static Ref *ref(const char *name)
{
    int k = 0;
    while (k < ref_count && strcmp(refs[k].name, name)) ++k;
    if (k == ref_count) { assert(k < 200); snprintf(refs[ref_count].name, sizeof refs->name, "%s", name); refs[ref_count++].type = xplmType_Int; }
    return &refs[k];
}
static void put(const char *name, int type, double v) { Ref *r = ref(name); r->type = type; for (int i = 0; i < 4; ++i) r->v[i] = v + (type & xplmType_FloatArray ? i : 0); }
XPLMDataRef XPLMFindDataRef(const char *name)
{
    ++finds;
    if (no_refs) return NULL;
    for (int k = 0; k < ref_count; ++k) if (!strcmp(refs[k].name, name)) return &refs[k];
    return NULL;
}
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef r) { return ((Ref *)r)->type; }
int XPLMGetDatai(XPLMDataRef r) { ++calls; return (int)((Ref *)r)->v[0]; }
float XPLMGetDataf(XPLMDataRef r) { ++calls; return (float)((Ref *)r)->v[0]; }
double XPLMGetDatad(XPLMDataRef r) { ++calls; return ((Ref *)r)->v[0]; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int at, int n) { for (int i = 0; i < n; ++i) v[i] = (float)((Ref *)r)->v[at + i]; return n; }
int XPLMGetDatavi(XPLMDataRef r, int *v, int at, int n) { for (int i = 0; i < n; ++i) v[i] = (int)((Ref *)r)->v[at + i]; return n; }
void XPLMDebugString(const char *text) { size_t n = strlen(log_text); snprintf(log_text + n, sizeof log_text - n, "%s", text); }
void XPLMSpeakString(const char *text) { ++speeches; snprintf(spoken, sizeof spoken, "%s", text); }
void XPLMGetSystemPath(char *path) { strcpy(path, root); }
void XPLMGetPrefsPath(char *path) { sprintf(path, "%sOutput/preferences/X-Plane.prf", root); }
void XPLMGetVersions(int *xplane, int *sdk, XPLMHostApplicationID *host) { *xplane = 12441; *sdk = 411; *host = 1; }
float XPLMGetElapsedTime(void) { return (float)clock_s; }

typedef struct { const char *signature, *name, *text; int on; } Plugin;
static Plugin plugins[24];
static int plugin_count;
XPLMPluginID XPLMGetMyID(void) { return 0; }
int XPLMCountPlugins(void) { return plugin_count; }
XPLMPluginID XPLMGetNthPlugin(int k) { return k; }
XPLMPluginID XPLMFindPluginBySignature(const char *s) { ++calls; for (int k = 0; k < plugin_count; ++k) if (!strcmp(plugins[k].signature, s)) return k; return XPLM_NO_PLUGIN_ID; }
int XPLMIsPluginEnabled(XPLMPluginID id) { return plugins[id].on; }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *signature, char *text)
{
    if (name) strcpy(name, plugins[id].name);
    if (path) sprintf(path, "%s/plugins/A380XAvionics/mac_x64/A380XAvionics.xpl", aircraft);
    if (signature) strcpy(signature, plugins[id].signature);
    if (text) strcpy(text, plugins[id].text);
}

static struct { char name[80], text[120]; XPLMCommandCallback_f call; } command;
static struct { char item[40]; XPLMCommandRef command; int index; } menu;
XPLMCommandRef XPLMCreateCommand(const char *name, const char *text) { snprintf(command.name, sizeof command.name, "%s", name); snprintf(command.text, sizeof command.text, "%s", text); return &command; }
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f call, int before, void *r) { assert(c == &command && !command.call && before == 1 && !r); command.call = call; }
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f call, int before, void *r) { assert(c == &command && command.call == call && before == 1 && !r); command.call = NULL; }
XPLMMenuID XPLMFindAircraftMenu(void) { return disabled_menu ? NULL : &menu; }
int XPLMAppendMenuItemWithCommand(XPLMMenuID m, const char *item, XPLMCommandRef c) { assert(m == &menu && !menu.command); snprintf(menu.item, sizeof menu.item, "%s", item); menu.command = c; return menu.index = 4; }
void XPLMRemoveMenuItem(XPLMMenuID m, int item) { assert(m == &menu && menu.command && item == menu.index); menu.command = NULL; }

/* ---- The other parts of the plugin ---- */
#include "test_check_stand_in.h"
static struct { struct { int on; } used; int saved, unreadable, count, assigned[8]; float raw[8]; } tcal;
static int lever_trouble;
static int tcal_trouble(void) { return lever_trouble; }
static struct { const char *other; } hsh;
static char simbrief[16];
const char *a380x_simbrief_pilot_id(void) { return simbrief; }

/* ---- The tablets ---- */
static const A380XEfbPart *part;
int a380x_efb_add_part(const A380XEfbPart *p) { part = p; return 1; }
void a380x_efb_touch(void) { ++touches; }
void a380x_efb_tell(A380XEfbTell kind, const char *text) { ++tells; told_kind = kind; snprintf(told_text, sizeof told_text, "%s", text); }

#undef A380X_VERSION
#define A380X_VERSION "7.8.9-test.20990101"
#define A380X_XPKIT 1
#include "a380x_check.inc"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("%d: %s\n", __LINE__, #c); ++failures; } } while (0)

/* ---- The folder ---- */
static char *path_of(const char *name) { static char path[1400]; snprintf(path, sizeof path, "%s%s", root, name); return path; }
static void write_file(const char *path, const char *text) { FILE *f = fopen(path, "wb"); assert(f); fputs(text, f); fclose(f); }
static char *read_file(const char *path)
{
    static char text[400000];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    return text;
}
static void folder(const char *path) { char part_of[1400]; snprintf(part_of, sizeof part_of, "%s", path); for (char *s = part_of + 1; *s; ++s) if (*s == '/') { *s = 0; mkdir(part_of, 0755); *s = '/'; } mkdir(part_of, 0755); }
static char *report(void) { return read_file(path_of(CHK_REPORT)); }

static void write_log(void)                /* its paths are below the root that the plugin hears of */
{
    static const char start[] =
    "Log.txt for X-Plane 12.4.4-r2-e8642cec (build 124419 Apple Silicon, Metal 0123456789abcdef0123456789abcdef01234567)\n"
    "macOS: Version 26.4.1 (Build 25E253)\nCPU type: Apple M1 Pro - Speed: 0.0-0.4 GHz - Cores: 10 Bus speed (mhz): 0 RAM (MB): 16384\n"
    "Metal Device        : Apple M1 Pro\nDevice memory       : 12713115648\n"
    "0:01:40.399 I/TEX: Target scale moved to 1.000000. Texture usage is 25.35 mb out of 7.23 gb available.\n"
    "A380X version: 7.8.9-test.20990101 (A380XGround)\n"
    "A380X WASM: loaded precompiled %sAircraft/A380X/plugins/A380XWasm/cache/fbw.cwasm\n"
    "A380X FMS: SimBrief plan of 7654321 for KFZ88Q, mail fred@example.org\n"
    "A380X ACARS: logon Geheim-42.x refused at /private/var/fred/x.txt: no such file\n"
    "0:04:02.761 E/PLG: A380X Ground Equipment created an instance for %sAircraft/a.obj\n";
    FILE *f = fopen(path_of("Log.txt"), "wb");
    assert(f); fprintf(f, start, root, root); fclose(f);
}

/* A computer and an aircraft in order, X-Plane in the folder of a made-up account */
static void all_well(const char *folder_of_test)
{
    static const Plugin good[] = {{"org.a380x.xp12.fbw-avionics.v1", "A380X FBW Avionics", "The displays. Version 7.8.9-test.20990101", 1},
        {"a380x.afs", "A380X AFS", "Autopilot. Version 7.8.9-test.20990101", 1}, {"org.a380x.xp12.ground", "A380X Ground Equipment", "Ground. Version 7.8.9-test.20990101", 1},
        {"org.a380x.xp12.trim.v1", "A380X Trim", "Trim. Version 7.8.9-test.20990101", 1}, {"org.a380x.xp12.door-timing", "A380X Doors", "Doors. Version 7.8.9-test.20990101", 1},
        {"org.a380x.xp12.oit", "A380X OIT", "OIT. Version 7.8.9-test.20990101", 1},
        {"org.a380x.xp12.aileron-visual-datarefs.v1", "A380X Surfaces", "Old Version 2 of the text. Version 7.8.9-test.20990101", 1},
        {"org.a380x.xp12.wasm", "A380X FlyByWire WASM", "Modules", 1}, {"CarstenLynker.FlyWithLuaNG+", "FlyWithLua NG+", "Lua", 1}, {"xplanesdk.examples.DataRefEditor", "DataRef Editor", "x", 1}};
    char path[1400];
    snprintf(root, sizeof root, "%s/Users/" ACCOUNT "/X-Plane 12/", folder_of_test);
    snprintf(aircraft, sizeof aircraft, "%sAircraft/A380X", root);
    memset(refs, 0, sizeof refs); ref_count = no_refs = disabled_menu = 0; memset(log_text, 0, sizeof log_text);
    memcpy(plugins, good, sizeof good); plugin_count = sizeof good / sizeof *good;
    snprintf(path, sizeof path, "%s/plugins/A380XAvionics/mac_x64", aircraft); folder(path);
    snprintf(path, sizeof path, "%s/plugins/A380XWasm/mac_x64", aircraft); folder(path);
    folder(path_of("Output/preferences")); folder(path_of("Resources/plugins/FlyWithLua/Scripts"));
    write_log();
    write_file(path_of("Aircraft/A380X/plugins/A380XAvionics/mac_x64/A380XDisplayHost"), "\x7f\x01 AAA A380X version A380X version: 7.8.9-test.20990101");
    write_file(path_of("Aircraft/A380X/plugins/A380XAvionics/mac_x64/display-host.log"), "A380X version: 7.8.9-test.20990101 (A380XDisplayHost)\n");
    write_file(path_of("Aircraft/A380X/plugins/A380XWasm/mac_x64/A380XWasm.xpl"), "x");
    write_file(path_of("Aircraft/A380X/fcu-calibration.ini"), "cl_detent_ratio=0.5555555555555556\r\nflx_detent_ratio=0.7777777777777778\r\n");
    write_file(path_of("Output/A380X-XP12_AFS.log"), "first\nAP1 engaged\nlast line of the autopilot\n");
    remove(path_of(CHK_REPORT)); remove(path_of("Output/preferences/A380X-XP12_throttle.prf")); remove(path_of(CHK_SCRIPTS "A380X_XP12_EFB.lua"));

    put("sim/operation/override/override_throttles", xplmType_Int, 0.);
    check_all_well(7);
    memset(&tcal, 0, sizeof tcal); tcal.used.on = 1; lever_trouble = 0; hsh.other = NULL;
    strcpy(cpda.code[0], "Geheim-42.x"); strcpy(cpda.callsign, "KFZ88Q"); strcpy(simbrief, "7654321");
    flypad_entries = 0; flypad_save("EFB_UI_THEME", "%22blue%22"); flypad_save("CONFIG_OVERRIDE_SIMBRIEF_USERID", "%22fred_the_pilot%22"); flypad_save("LIGHT_PRESET_NAMES", "%22Fred%22");

    put("sim/time/total_flight_time_sec", xplmType_Float, 0.); put("sim/operation/sound/sound_on", xplmType_Int, 1.);
    put("a380x/wasm/running", xplmType_Int, 4.); put("sim/flightmodel2/engines/N1_percent", xplmType_FloatArray, 20.);
    put("sim/flightmodel/position/latitude", xplmType_Double | xplmType_Float, 25.252777); put("sim/flightmodel/position/elevation", xplmType_Double, 10.);
    put("a380x/xp12/avionics/flight_phase", xplmType_Int, 2.);
    clock_s = 600.;
}
static void begin(const char *folder_of_test) { all_well(folder_of_test); chk_init(); speeches = tells = touches = calls = finds = 0; log_text[0] = 0; }
static void end(void) { chk_shutdown(); CHECK(!command.call && !menu.command && !chk.file); }

static void frame(double dt) { clock_s += dt; ref("sim/time/total_flight_time_sec")->v[0] += dt; chk_update(dt); }
static void seconds(double s) { for (int n = (int)(s * 40. + 0.5); n-- > 0;) frame(0.025); }
static int act(int tablet, const char *word)
{
    A380XEfbAction a;
    memset(&a, 0, sizeof a);
    snprintf(a.verb, sizeof a.verb, "check"); snprintf(a.arg[0], sizeof a.arg[0], "%s", word); a.argc = 1;
    return part->action(tablet, &a);
}
static void look(int tablet, double s) { while (s > 0.) { CHECK(act(tablet, "open") == 1); seconds(s < 2. ? s : 2.); s -= 2.; } }
static const char *json(int tablet)
{
    static char text[8000];
    A380XEfbJson j;
    a380x_efbj_init(&j, text, sizeof text); a380x_efbj_object(&j, NULL); part->json(&j, tablet); a380x_efbj_end(&j, '}'); assert(a380x_efbj_finish(&j) > 0);
    return text;
}
static int has(int k, ChkState state, const char *piece)
{
    if (chk.row[k].state == state && strstr(chk.row[k].text, piece)) return 1;
    printf("%s: %s, %s\n", chk_row_names[k], chk_state_names[chk.row[k].state], chk.row[k].text);
    return 0;
}

/* ---- The page ---- */
static void test_page(const char *f)
{
    begin(f);
    CHECK(!strcmp(part->key, "check") && !strcmp(command.name, "a380x/xp12/check/report") && !strcmp(menu.item, "Write Fault Report") && menu.command == &command);
    seconds(60.);
    CHECK(!chk.file && !speeches && !tells && !*log_text && !chk.at);
    CHECK(calls < 61 * 3 && finds == 1);                                /* once a second two values, and the flight's clock at first */
    CHECK(!strcmp(json(0), "{\"version\":\"7.8.9-test.20990101\",\"report\":0,\"when\":\"\",\"mixed\":false}"));

    touches = 0;
    CHECK(act(0, "open") == 1); frame(0.025);
    CHECK(touches == 1 && strstr(json(0), "\"rows\":[{\"name\":\"Version and Parts\",\"state\":1,\"text\":\"Version 7.8.9-test.20990101. All parts run and belong together.\"}"));
    CHECK(!strstr(json(1), "rows"));                                     /* the other tablet shows another page */
    for (int k = 0; k < CHKR_COUNT; ++k) CHECK(chk.row[k].state == CHK_OK);
    CHECK(has(CHKR_NAV, CHK_OK, "AIRAC 9912 from X-Plane, valid until 30 Dec 2099.") && has(CHKR_MEMORY, CHK_OK, "(12 GB)") && has(CHKR_FRAMES, CHK_OK, "40 frames") && has(CHKR_ADDONS, CHK_OK, "2 other plugins run."));
    CHECK(has(CHKR_SOUNDS, CHK_OK, "30 callouts and warnings, 335 engine"));

    /* the log grows while the page is open; closed after five seconds without a word from it */
    { FILE *g = fopen(path_of("Log.txt"), "ab"); assert(g); fputs("0:15:35.075 I/TEX: Target scale moved to 0.062500. Texture usage", g); fclose(g); }
    look(0, 2.); CHECK(has(CHKR_MEMORY, CHK_OK, "fit"));
    { FILE *g = fopen(path_of("Log.txt"), "ab"); assert(g); fputs(" is 1 mb\n", g); fclose(g); }
    look(0, 2.); CHECK(has(CHKR_MEMORY, CHK_LOOK, "Choose 2K") && chk.file);
    seconds(6.); CHECK(!chk.file && !strstr(json(0), "rows") && chk.open[0] <= 0.);
    look(1, 1.); CHECK(has(CHKR_MEMORY, CHK_LOOK, "Choose 2K") && strstr(json(1), "rows") && !strstr(json(0), "rows"));          /* it goes on where it was */
    CHECK(chk.log.lines == 12);
    CHECK(!act(0, "close") && !act(0, "") && !command.call(&command, xplm_CommandContinue, NULL) && !chk.wanted);
    end();

    /* no aircraft menu, no dataref at all: the page is there all the same */
    all_well(f); disabled_menu = 1; no_refs = 1; chk_init(); menu.command = NULL;
    look(0, 12.);
    CHECK(has(CHKR_SYSTEMS, CHK_UNKNOWN, "starting") && has(CHKR_PARTS, CHK_OK, "") && has(CHKR_SOUNDS, CHK_OK, "All"));
    chk_shutdown(); CHECK(!command.call);
}

/* ---- Facts that take their time or have more than one source ---- */
static void test_facts(const char *f)
{
    begin(f);
    look(0, 2.);
    fctl.channel_free = 0; look(0, 1.); CHECK(has(CHKR_CONTROLS, CHK_OK, "moves them")); look(0, 2.); CHECK(has(CHKR_CONTROLS, CHK_UNKNOWN, "just"));
    look(0, 4.); CHECK(has(CHKR_CONTROLS, CHK_LOOK, "no fly-by-wire"));
    fctl.channel_free = 1; look(0, 2.); fctl.channel_free = 0; ref("sim/operation/override/override_throttles")->v[0] = 1;
    for (int i = 0; i < 20; ++i) { command.call(&command, xplm_CommandBegin, NULL); act(0, "report"); frame(0.025); }
    CHECK(has(CHKR_CONTROLS, CHK_UNKNOWN, "just"));                     /* twenty presses in half a second are half a second */
    ref("sim/operation/override/override_throttles")->v[0] = 0; look(0, 8.); CHECK(has(CHKR_CONTROLS, CHK_LOOK, "no fly-by-wire"));
    fctl.raw[FCTLR_REPLAY] = 1; look(0, 2.); CHECK(has(CHKR_CONTROLS, CHK_UNKNOWN, "replay")); fctl.raw[FCTLR_REPLAY] = 0;
    fctl.channel_free = 1; look(0, 2.); CHECK(has(CHKR_CONTROLS, CHK_OK, "No other add-on"));
    fctl.channel_free = 0; fctl.laws_on = 0; wasm_owns.mask |= A380X_WASM_OWNS_FLIGHT_CONTROLS; look(0, 10.);
    CHECK(has(CHKR_CONTROLS, CHK_OK, "moves them"));                    /* FlyByWire's module flies: nobody else holds anything */
    wasm_owns.mask = A380X_WASM_OWNS_HYDRAULICS; fctl.channel_free = fctl.laws_on = 1;
    ref("sim/operation/override/override_throttles")->v[0] = 1; look(0, 10.); CHECK(has(CHKR_CONTROLS, CHK_LOOK, "throttles"));
    fcu.own_throttle = 1; look(0, 2.); CHECK(has(CHKR_CONTROLS, CHK_OK, "")); fcu.own_throttle = 0;
    afsl.athr = 1; look(0, 10.); CHECK(has(CHKR_CONTROLS, CHK_OK, "")); afsl.athr = 0;
    fcu_thrust_link.lease = 1; look(0, 10.); CHECK(has(CHKR_CONTROLS, CHK_OK, "")); fcu_thrust_link.lease = 0;
    wasm_owns.mask = A380X_WASM_OWNS_ENGINES; look(0, 10.); CHECK(has(CHKR_CONTROLS, CHK_OK, "")); wasm_owns.mask = A380X_WASM_OWNS_HYDRAULICS;
    ref("sim/operation/override/override_throttles")->v[0] = 0;
    fctl.raw[FCTLR_OVR_STEER] = 1; look(0, 8.); CHECK(has(CHKR_CONTROLS, CHK_OK, "nose wheel")); fctl.own_steer = 1; look(0, 2.); CHECK(has(CHKR_CONTROLS, CHK_OK, "No other"));
    fctl.way = FCTL_WAY_NONE; look(0, 2.); CHECK(has(CHKR_CONTROLS, CHK_LOOK, "does not follow")); fctl.way = FCTL_WAY_SUMS;
    fctl.laws_on = 0; look(0, 2.); CHECK(has(CHKR_CONTROLS, CHK_LOOK, "switched off")); fctl.laws_on = 1;

    /* FlyByWire's modules: one stops, all are silent, switched off, not loaded, not there */
    ref("a380x/wasm/running")->v[0] = 3; look(0, 3.); CHECK(has(CHKR_SYSTEMS, CHK_OK, "")); look(0, 5.); CHECK(has(CHKR_SYSTEMS, CHK_LOOK, "3 of 4"));
    ref("a380x/wasm/running")->v[0] = 4; wasm_owns.mask = 0; look(0, 2.); CHECK(has(CHKR_SYSTEMS, CHK_OK, "are chosen"));
    ref("a380x/wasm/running")->v[0] = 0; fctl.raw[FCTLR_PAUSED] = 1; look(0, 120.); CHECK(has(CHKR_SYSTEMS, CHK_UNKNOWN, "starting"));
    fctl.raw[FCTLR_PAUSED] = 0; look(0, 100.); CHECK(has(CHKR_SYSTEMS, CHK_LOOK, "not started"));
    plugins[7].on = 0; look(0, 2.); CHECK(has(CHKR_SYSTEMS, CHK_LOOK, "switched off"));
    wasm_owns.plugin = XPLM_NO_PLUGIN_ID; look(0, 2.); CHECK(has(CHKR_SYSTEMS, CHK_LOOK, "could not be loaded"));
    chk.modules_here = 0; look(0, 2.); CHECK(has(CHKR_SYSTEMS, CHK_OK, "not part of this copy"));

    afsl.present = 0; look(0, 2.); CHECK(has(CHKR_AUTOPILOT, CHK_UNKNOWN, "")); afsl.refused_logged = 1; look(0, 2.); CHECK(has(CHKR_AUTOPILOT, CHK_LOOK, "another version"));
    plugins[1].on = 0; look(0, 2.); CHECK(has(CHKR_AUTOPILOT, CHK_LOOK, "switched off") && has(CHKR_PARTS, CHK_LOOK, "Switched off: autopilot"));
    xpkit_sup.first_frame_at = 0.; look(0, 2.); CHECK(has(CHKR_DISPLAYS, CHK_UNKNOWN, "still starting"));                  /* its program runs, but no picture has come */
    xpkit_sup.lost_at = 5.; xpkit_sup.restarts = 1; look(0, 2.); CHECK(has(CHKR_DISPLAYS, CHK_UNKNOWN, "being started again"));
    xpkit_web = XPKIT_WEB_RESTARTING; look(0, 2.); CHECK(has(CHKR_DISPLAYS, CHK_UNKNOWN, "again"));
    xpkit_sup.restarts = XPKIT_MAX_RESTARTS; xpkit_sup.retries = 1; look(0, 2.); CHECK(has(CHKR_DISPLAYS, CHK_LOOK, "stops again and again"));
    xpkit_web = XPKIT_WEB_RUNNING; look(0, 2.); CHECK(has(CHKR_DISPLAYS, CHK_LOOK, "stops again and again"));                 /* the next try has no picture either */
    xpkit_sup.first_frame_at = 9.; xpkit_sup.lost_at = 0.; look(0, 2.); CHECK(has(CHKR_DISPLAYS, CHK_OK, "restarted")); xpkit_sup.retries = xpkit_sup.restarts = 0;
    xpkit_web = XPKIT_WEB_NONE; xpkit_advised = "The helper is blocked."; look(0, 2.); CHECK(has(CHKR_DISPLAYS, CHK_LOOK, "The helper is blocked."));
    xpkit_native_selected = 1; look(0, 2.); CHECK(has(CHKR_DISPLAYS, CHK_OK, "simple PFD"));
    xpkit_native_selected = 0; xpkit_web = XPKIT_WEB_RUNNING; xpkit_sup.retries = 1; look(0, 2.); CHECK(has(CHKR_DISPLAYS, CHK_OK, "restarted"));

    nav_stats.custom_nav = 1; look(0, 2.); CHECK(has(CHKR_NAV, CHK_UNKNOWN, "Only a part")); nav_stats.custom_fix = nav_stats.custom_awy = 1; nav_cycle.from_custom_data = 1;
    look(0, 2.); CHECK(has(CHKR_NAV, CHK_OK, "from Custom Data"));
    nav_cycle.exp_year = 2020; look(0, 2.); CHECK(has(CHKR_NAV, CHK_OK, "It ended on 30 Dec 2020"));
    nav_stats.waypoints = 0; look(0, 2.); CHECK(has(CHKR_NAV, CHK_LOOK, "None was found")); fmsa_nav_loaded = 0; look(0, 2.); CHECK(has(CHKR_NAV, CHK_UNKNOWN, ""));
    fmsa_nav = NULL; fmsa_nav_loaded = 1; look(0, 2.); CHECK(has(CHKR_NAV, CHK_UNKNOWN, ""));

    tcal.used.on = 0; tcal.count = 3; tcal.raw[0] = -1.f; tcal.assigned[0] = 4; tcal.assigned[1] = 1; tcal.assigned[2] = 7;
    look(0, 2.); CHECK(has(CHKR_LEVERS, CHK_OK, "keys and mouse"));                     /* the lever is assigned, but its device is not there */
    tcal.saved = 1; look(0, 2.); CHECK(has(CHKR_LEVERS, CHK_OK, "switched off"));
    tcal.unreadable = 1; tcal.used.on = 1; look(0, 2.); CHECK(has(CHKR_LEVERS, CHK_OK, "is in use"));                            /* it could not be read, and has been made again since */
    tcal.saved = tcal.used.on = 0; look(0, 2.); CHECK(has(CHKR_LEVERS, CHK_LOOK, "cannot be read")); tcal.unreadable = 0;
    tcal.raw[0] = 0.5f; look(0, 2.); CHECK(has(CHKR_LEVERS, CHK_UNKNOWN, "Not calibrated")); lever_trouble = 2; look(0, 2.); CHECK(has(CHKR_LEVERS, CHK_LOOK, "Engines 3 and 4"));
    aur.loaded = 29; look(0, 2.); CHECK(has(CHKR_SOUNDS, CHK_LOOK, "1 of 30 callouts")); aur.sample[AUR_TERRAIN_AHEAD].data = root; aur.loaded = 31; fbs.clip[1].data = NULL;
    look(0, 2.); CHECK(has(CHKR_SOUNDS, CHK_LOOK, "1 of 335 engine")); fbs.pack.nclip = 0; ref("sim/operation/sound/sound_on")->v[0] = 0; look(0, 2.); CHECK(has(CHKR_SOUNDS, CHK_OK, "switched off in X-Plane"));
    texset.set = TEXSET_UNKNOWN; look(0, 2.); CHECK(has(CHKR_TEXTURES, CHK_UNKNOWN, "")); texset.set = TEXSET_2K; look(0, 2.); CHECK(has(CHKR_TEXTURES, CHK_OK, "2K"));
    hsh.other = "XPRealistic"; look(0, 2.); CHECK(has(CHKR_ADDONS, CHK_OK, "XPRealistic"));

    CHECK(has(CHKR_LAST, CHK_OK, "as it should")); crash.last.end = CM_OURS; look(0, 2.); CHECK(has(CHKR_LAST, CHK_LOOK, "after 95 minutes, while this part of the aircraft was at work: ADIRS and overhead panel."));
    CHECK(strstr(json(0), "Last Session") && strlen(json(0)) < 4096);       /* every part shares one frame of the tablet */
    crash.last.end = CM_NOT_OURS; look(0, 2.); CHECK(has(CHKR_LAST, CHK_UNKNOWN, "None of the watched parts"));
    crash.last.end = CM_NOTHING; look(0, 2.); CHECK(!strstr(json(0), "Last Session") && strstr(json(0), "Other Add-ons")); crash.last.end = CM_NORMAL;

    /* 12 frames a second; one long load of scenery does not count */
    for (int i = 0; i < 400; ++i) { if (i % 10 == 0) act(0, "open"); frame(1. / 12.); if (i == 200) frame(9.); }
    CHECK(has(CHKR_FRAMES, CHK_LOOK, "12 frames"));
    end();

    /* old scripts, but only while FlyWithLua runs */
    all_well(f); write_file(path_of(CHK_SCRIPTS "A380X_XP12_EFB.lua"), "x"); chk_init();
    look(0, 2.); CHECK(has(CHKR_ADDONS, CHK_LOOK, "A380X_XP12_EFB.lua.")); plugins[8].on = 0; look(0, 2.); CHECK(has(CHKR_ADDONS, CHK_OK, "1 other plugin runs"));
    end();
}

/* ---- Different versions are said once ---- */
static void test_versions(const char *f)
{
    begin(f); seconds(60.); CHECK(!speeches && !tells && !*log_text && strstr(json(0), "\"mixed\":false")); end();

    all_well(f); plugins[2].text = "Ground. Version 7.8.8"; plugins[3].text = "Trim"; chk_init(); log_text[0] = 0; speeches = tells = 0;
    seconds(9.); CHECK(!speeches && strstr(json(0), "\"mixed\":false"));
    seconds(120.); CHECK(strstr(json(0), "\"mixed\":true") && strstr(json(1), "\"mixed\":true"));          /* both status bars, with the page closed */
    look(0, 4.);
    CHECK(speeches == 1 && tells == 1 && told_kind == A380X_EFB_NOTICE && !strcmp(spoken, told_text) && strstr(spoken, "press Repair in the A380X Installer."));
    CHECK(!strcmp(log_text, "A380X check: different versions: this plugin 7.8.9-test.20990101, A380XGround 7.8.8, A380XTrim older, without a version\n"));
    CHECK(has(CHKR_PARTS, CHK_LOOK, "From another version: ground equipment, trim panel."));
    plugins[2].text = plugins[3].text = "Repaired. Version 7.8.9-test.20990101"; look(0, 2.); CHECK(strstr(json(0), "\"mixed\":false"));
    end();

    /* the display helper: older, of a build without a version, not there; the displays have already asked for a repair */
    all_well(f); write_file(path_of("Aircraft/A380X/plugins/A380XAvionics/mac_x64/A380XDisplayHost"), "nothing in it"); chk_init(); log_text[0] = 0; speeches = 0;
    seconds(12.); CHECK(speeches == 1 && strstr(log_text, "A380XDisplayHost older, without a version")); end();
    all_well(f); write_file(path_of("Aircraft/A380X/plugins/A380XAvionics/mac_x64/A380XDisplayHost"), "A380X version: unknown"); chk_init(); speeches = 0; seconds(12.); CHECK(!speeches); end();
    all_well(f); remove(path_of("Aircraft/A380X/plugins/A380XAvionics/mac_x64/A380XDisplayHost")); chk_init(); speeches = 0; seconds(12.); look(0, 2.); CHECK(!speeches && has(CHKR_PARTS, CHK_OK, "")); end();
    for (int windows = 0; windows < 2; ++windows) for (int status = 0; status < 10; ++status) {
        const char *said = a380x_xpkit_sup_advice(windows, status);
        const int same = status == 0 || status == 4 || status == 8;     /* that sentence has asked for a repair; about WebView2 or Log.txt it has not */
        all_well(f); plugins[2].text = "Ground"; if (status & 1) xpkit_advice = said; else xpkit_advised = said;
        chk_init(); log_text[0] = 0; speeches = tells = 0; seconds(12.);
        CHECK(speeches == !same && tells == !same && strstr(log_text, "A380XGround older") && strstr(json(0), "\"mixed\":true")); end();
    }
}

/* ---- The report ---- */
static int has_secret(const char *text)
{
    static const char *const secret[] = {"fred", "flug", "Geheim", "7654321", "KFZ88Q", "/Users", "/private", "example.org", "0123456789abcdef"};
    for (; *text; ++text) for (size_t k = 0; k < sizeof secret / sizeof *secret; ++k) if (chk_alike(text, secret[k])) { printf("in the report: %.60s\n", text); return 1; }
    return 0;
}
static void test_report(const char *f)
{
    static const char *const wanted[] = {"Aircraft          7.8.9-test.20990101\n", "X-Plane           12.4.4-r2-e8642cec (build 124419 Apple Silicon, Metal)\n",
        "System            macOS: Version 26.4.1 (Build 25E253)\n", "Processor         Apple M1 Pro - Speed: 0.0-0.4 GHz - Cores: 10\n", "Graphics card     Apple M1 Pro\n",
        "Memory            16 GB, for graphics 11.8 GB\nFrame rate test   cabin Always 31.0 31.2, Automatic 37.5 37.6: +21 %\n", "\nAIRCRAFT CHECK\n  OK         Version and Parts  Version 7.8.9-test.20990101. All parts run", "  OK         Other Add-ons      1 other plugin runs.",
        "\nPARTS\n  A380XAvionics          on            7.8.9-test.20990101\n", "  A380XDisplayHost       there         7.8.9-test.20990101\n", "  A380XWasm              on\n",
        "  Flight phase of the warning computer, 1 to 12            2\n", "  Position, degrees                                        25.253, -\n",
        "  Height above sea and ground, ft                          33, -\n", "  N1, percent                                              20.0, 21.0, 22.0, 23.0\n",
        "  EFB_UI_THEME                                 blue\n", "SimBrief ID                                  set\n", "ACARS codes: Hoppie, SayIntentions           set, not set\n",
        "the pilot's own calibration\n  no such file\n", "the aircraft's detents\n  cl_detent_ratio=0.5555555555555556\n  flx_detent_ratio=0.7777777777777778\n",
        "\nPLUGINS\n  on  A380X FBW Avionics\n", "  off DataRef Editor\n", "\nX-PLANE ABOUT ITS MEMORY\n  0:01:40.399 I/TEX: Target scale moved to 1.000000.",
        "created an instance for [X-Plane]/Aircraft/a.obj\n", "\nOUR LINES IN LOG.TXT, from the start\n  A380X version: 7.8.9-test.20990101 (A380XGround)\n",
        "loaded precompiled [X-Plane]/Aircraft/A380X/plugins/A380XWasm/cache/fbw.cwasm\n", "SimBrief plan of [code] for [flight number], mail [mail]\n", "logon [code] refused at [path]: no such file\n",
        "\nAUTOPILOT LOG, its end\n  first\n  AP1 engaged\n  last line of the autopilot\n", "\nDISPLAY HELPER LOG, its end\n  A380X version: 7.8.9-test.20990101 (A380XDisplayHost)\n"};
    char *text;

    /* from the page: no word but on the page */
    begin(f); plugins[9].on = 0; look(0, 2.); CHECK(act(0, "report") == 1 && strstr(json(0), "\"report\":2")); frame(0.025);
    CHECK(strstr(json(0), "\"report\":1") && strlen(chk.when) == 5 && chk.when[2] == ':' && !speeches && !tells && strstr(log_text, "A380X check: the report is written: Output/A380X-XP12_report.txt\n"));
    text = report();
    for (size_t k = 0; k < sizeof wanted / sizeof *wanted; ++k) { ++checks; if (!strstr(text, wanted[k])) { ++failures; printf("not in the report: %s\n", wanted[k]); } }
    CHECK(!has_secret(text) && !strstr(text, f) && strlen(text) < 20000 && !chk.out && !chk.wanted);
    for (const char *s = text; *s; ++s) if ((unsigned char)*s < ' ' && *s != '\n') { CHECK(!"a sign that does not belong there"); break; }

    {
        char clean[100];
        chk_clean(&chk.hidden, "by fred_the_pilot, Fred", clean, sizeof clean); CHECK(!strcmp(clean, "by [code], [name]"));      /* a code that was saved with %22 around it */
    }
    end();

    /* by a key or the menu, with every page closed: said aloud, and the file closed again */
    begin(f); seconds(3.);
    CHECK(command.call(&command, xplm_CommandBegin, NULL) == 0); command.call(&command, xplm_CommandEnd, NULL); frame(0.025); frame(0.025);
    CHECK(strstr(report(), "AIRCRAFT CHECK") && speeches == 1 && tells == 1 && told_kind == A380X_EFB_NOTICE && strstr(spoken, "X-Plane's folder, Output/A380X-XP12_report.txt") && !chk.file);
    end();

    /* there is no folder Output: a refusal, nothing else breaks */
    begin(f); { char from[1400], to[1400]; snprintf(from, sizeof from, "%sOutput", root); snprintf(to, sizeof to, "%sOutput2", root); assert(!rename(from, to));
        command.call(&command, xplm_CommandBegin, NULL); frame(0.025);
        CHECK(strstr(json(0), "\"report\":-1") && told_kind == A380X_EFB_REFUSAL && strstr(spoken, "cannot be written") && strstr(log_text, "cannot be written") && !strstr(json(0), "rows"));
        assert(!rename(to, from)); }
    command.call(&command, xplm_CommandBegin, NULL); frame(0.025); CHECK(strstr(json(0), "\"report\":1") && told_kind == A380X_EFB_NOTICE);
    end();

    /* no Log.txt, no datarefs, nothing of ours but this plugin: the report says so */
    begin(f); remove(path_of("Log.txt")); remove(path_of("Output/A380X-XP12_AFS.log")); remove(path_of("Aircraft/A380X/fcu-calibration.ini")); no_refs = 1; plugin_count = 1; wasm_owns.plugin = XPLM_NO_PLUGIN_ID;
    cpda.code[0][0] = simbrief[0] = 0; flypad_entries = 0;
    act(0, "report"); frame(0.025); text = report();
    CHECK(strstr(text, "\nLOG.TXT\n  cannot be read\n") && strstr(text, "X-Plane           12.4.4\n") && strstr(text, "Graphics card     not known\n") && strstr(text, "  A380XAFS               not loaded"));
    CHECK(strstr(text, "changed\n  none\n") && strstr(text, "not set, not set\n") && strstr(text, "AUTOPILOT LOG, its end\n  no such file\n") && strstr(text, "  Position, degrees                                        -, -\n"));
    CHECK(strstr(text, "  Not known  Video Memory"));
    end();
}

/* ---- Lines that do not fit, a full disk, a folder nobody may write to ---- */
static void test_trouble(const char *f)
{
    static char line[30001], was[40000], names[14][256];
    struct rlimit whole, little;
    struct stat st;
    FILE *g;
    begin(f);
    g = fopen(path_of("Output/A380X-XP12_AFS.log"), "wb"); assert(g);
    for (int at = 1000; at < 1030; ++at) {                              /* a code just where a line is cut */
        for (int i = 0; i < at; ++i) line[i] = i % 7 == 6 ? ' ' : 'w';
        line[at - 1] = ' '; line[at] = 0; fprintf(g, "%sGeheim-42.x and more\n", line);
    }
    fclose(g);
    memset(line, 'w', sizeof line - 1); memcpy(line + sizeof line - 1 - 24575 - 3, "Geheim-42.x", 11);                /* one line that is longer than what is read: it begins within the code */
    write_file(path_of("Aircraft/A380X/plugins/A380XAvionics/mac_x64/display-host.log"), line);
    for (int i = 0; i < 14; ++i) {                                      /* plugins with names as long as X-Plane has room for, one behind the other the code at another place */
        memset(names[i], 'w', 255); memcpy(names[i] + 145 + i, " Geheim-42.x ", 13); plugins[plugin_count++] = (Plugin){"some.plugin", names[i], "x", 1};
    }
    act(0, "report"); frame(0.025);
    CHECK(chk.written == 1 && !has_secret(report()) && !strstr(report(), "Geh") && !strstr(report(), "eim-42") && strstr(report(), " wwwwww ...\n"));
    snprintf(was, sizeof was, "%s", report());

    signal(SIGXFSZ, SIG_IGN); assert(!getrlimit(RLIMIT_FSIZE, &whole)); little = whole; little.rlim_cur = 8192; assert(!setrlimit(RLIMIT_FSIZE, &little));
    command.call(&command, xplm_CommandBegin, NULL); frame(0.025); assert(!setrlimit(RLIMIT_FSIZE, &whole));
    CHECK(chk.written == -1 && told_kind == A380X_EFB_REFUSAL && !strcmp(was, report()) && stat(path_of(CHK_REPORT ".tmp"), &st) && !chk.out);              /* the one before is still whole */
    assert(!chmod(path_of("Output"), 0555)); command.call(&command, xplm_CommandBegin, NULL); frame(0.025); assert(!chmod(path_of("Output"), 0755));
    CHECK(chk.written == -1 && !strcmp(was, report()));
    command.call(&command, xplm_CommandBegin, NULL); frame(0.025); CHECK(chk.written == 1 && told_kind == A380X_EFB_NOTICE);
    speeches = 0;
    for (int i = 0; i < 20; ++i) { command.call(&command, xplm_CommandBegin, NULL); act(1, "report"); if (i & 1) frame(0.025); }
    seconds(1.); CHECK(chk.written == 1 && speeches == 10 && !chk.file && !chk.wanted);            /* twenty presses: as many reports as there were frames, and the pilot who asked by key hears it */
    end();
}

/* ---- A session of many hours: 6.6 MB of Log.txt, a long autopilot log ---- */
static void test_long(const char *f)
{
    FILE *g;
    double worst = 0.;
    int frames = 0;
    char *text;
    begin(f);
    g = fopen(path_of("Log.txt"), "ab"); assert(g);
    for (int i = 0; i < 54000; ++i)
        if (i % 40) fprintf(g, "%d:%02d:%02d.123 I/SCN: DSF load time: %d for file Custom Scenery/zOrtho/+25+055.dsf (0 tris) and a few more words\n", i / 3600, i / 60 % 60, i % 60, i);
        else fprintf(g, "A380X AFS: line %c%c%c of the flight, flap lever %d\n", 'a' + i / 40 / 100, 'a' + i / 400 % 10, 'a' + i / 40 % 10, i % 5);
    fclose(g);
    g = fopen(path_of("Output/A380X-XP12_AFS.log"), "wb"); assert(g); for (int i = 0; i < 5000; ++i) fprintf(g, "%d: a line of the autopilot's log at %d ft\n", i, i * 7); fclose(g);
    act(0, "open"); act(0, "report");
    while (chk.wanted) {
        const clock_t from = clock();
        frame(0.025);
        const double took = (double)(clock() - from) / CLOCKS_PER_SEC;
        ++frames; if (took > worst) worst = took;
        if (frames == 5) CHECK(has(CHKR_MEMORY, CHK_UNKNOWN, "Being read"));
        assert(frames < 1000);
    }
    CHECK(frames > 40 && frames < 80 && worst < 0.02);
    text = report();
    CHECK(strstr(text, "OUR LINES IN LOG.TXT, the last ones\n  A380X AFS: line ") && strstr(text, "line nej of the flight") && strstr(text, "line aaa of the flight") && !strstr(text, "line fff"));
    CHECK(strstr(text, "AUTOPILOT LOG, its end\n  4920: a line") && strstr(text, "  4999: a line of the autopilot's log at 34993 ft\n") && !strstr(text, "  4919: "));
    CHECK(strlen(text) < 60000 && !has_secret(text));
    printf("a report from 6 MB of Log.txt: %d frames, %.1f ms in the longest\n", frames, worst * 1000.);
    end();
    remove(path_of("Log.txt"));
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    setenv("USER", ACCOUNT, 1); setenv("LOGNAME", ACCOUNT, 1); setenv("HOME", "/Users/" ACCOUNT, 1);
    test_page(argv[1]);
    test_facts(argv[1]);
    test_versions(argv[1]);
    test_report(argv[1]);
    test_trouble(argv[1]);
    test_long(argv[1]);
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("%d checks passed\n", checks);
    return 0;
}
