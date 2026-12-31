/* SPDX-License-Identifier: GPL-3.0-or-later
 * flyPad, Settings > X-Plane Options > Frame Rate Test (docs/FRAME_RATE_TEST.md): X-Plane's side of a380x_fps_test.h.
 * Nothing is saved: while it runs, the cabin and the screens are asked in every frame to be drawn as with the other setting (hide_trial,
 * screen_rate_trial). Whatever ends it, nobody asks any more, and the pilot's own settings count again. Idle, it reads nothing.
 * Unity-build include of a380x_avionics.c after a380x_hide.inc, a380x_screen_rate.inc, the terrain's clock and the display helper, and before
 * the check, which puts its line into the report. */
#ifndef A380X_FPS_TEST_INC
#define A380X_FPS_TEST_INC
#include "XPLMCamera.h"
#include "a380x_efb.h"
#include "a380x_fps_test.h"
#ifndef FPST_NOW                                  /* the tests have a clock of their own */
#define FPST_NOW() terrain_clock()
#endif

enum { FPSR_VIEW, FPSR_VR, FPSR_PAUSED, FPSR_REPLAY, FPSR_SCENERY, FPSR_ON_GROUND, FPSR_SPEED, FPSR_HEIGHT, FPSR_BANK, FPSR_CLIMB, FPSR_HEAD,
       FPSR_GPU = FPSR_HEAD + 6, FPSR_COUNT };
static const char *const fpst_names[FPSR_COUNT] = {
    "sim/graphics/view/view_type", "sim/graphics/VR/enabled", "sim/time/paused", "sim/time/is_in_replay",
    "sim/graphics/scenery/async_scenery_load_in_progress", "sim/flightmodel/failures/onground_any", "sim/flightmodel/position/groundspeed",
    "sim/flightmodel/position/y_agl", "sim/flightmodel/position/phi", "sim/flightmodel/position/vh_ind_fpm",
    "sim/graphics/view/pilots_head_x", "sim/graphics/view/pilots_head_y", "sim/graphics/view/pilots_head_z",
    "sim/graphics/view/pilots_head_psi", "sim/graphics/view/pilots_head_the", "sim/graphics/view/pilots_head_phi",
    "sim/time/gpu_time_per_frame_sec_approx"};
enum { FPST_COCKPIT = 1026, FPST_FEWER = 20 };    /* sim/graphics/view/view_type: 3-D cockpit; pictures a second */
static const char *const fpst_settings[FPS_PAIRS] = {"XP_CABIN", "CONFIG_A380X_DISPLAY_RATE"};

static struct {
    FpsTest test;
    XPLMDataRef ref[FPSR_COUNT];
    int loading, screens, dark;                   /* of this frame: a situation is on its way; the helper's PFD or ND can be seen; they could if they had power */
    int skipped;                                  /* they were dark when the test began: it is about the cabin alone */
    int second;                                   /* the one the page shows */
    const char *why;                              /* why it cannot begin or has ended early, as patches/frametest.mjs knows it; "": it has not */
    double head[7];                               /* where the pilot looks from and to, and how much is zoomed */
    char had[FPS_PAIRS][16];                      /* the pilot's own settings when it began */
    unsigned revision;
    char line[420];                               /* for Log.txt and the report */
} fpst;

static double fpst_f(int k) { return fpst.ref[k] ? (double)XPLMGetDataf(fpst.ref[k]) : 0.0; }
static int fpst_i(int k) { return fpst.ref[k] ? XPLMGetDatai(fpst.ref[k]) : 0; }

/* What is in the way, or NULL. slack 1: it may begin, 2: it may go on. The scenery that is loaded in flight does not end it: the halves show
 * whether that has changed anything */
static const char *fpst_obstacle(double slack)
{
    if (fpst.loading || (slack < 2.0 && fpst_i(FPSR_SCENERY))) return "Loading";
    if (fpst_i(FPSR_VR)) return "Vr";
    if (fpst_i(FPSR_VIEW) != FPST_COCKPIT) return "View";
    if (fpst_i(FPSR_REPLAY)) return "Replay";
    if (fpst_i(FPSR_PAUSED)) return "Paused";
    if (fpst_i(FPSR_ON_GROUND) ? !(fabs(fpst_f(FPSR_SPEED)) < 0.5 * slack)
        : !(fpst_f(FPSR_HEIGHT) * 3.28084 > 3500.0 - 500.0 * slack && fabs(fpst_f(FPSR_BANK)) < 5.0 * slack && fabs(fpst_f(FPSR_CLIMB)) < 500.0 * slack)) return "Moving";
    return NULL;
}
/* The pilot looks somewhere else, or has zoomed: other things are in the picture. The head shake moves the head by 3 cm and 1.2 degrees at most */
static int fpst_moved(void)
{
    XPLMCameraPosition_t camera;
    double head[7];
    int i, moved = 0;
    memset(&camera, 0, sizeof camera);
    XPLMReadCameraPosition(&camera);
    for (i = 0; i < 6; ++i) head[i] = fpst_f(FPSR_HEAD + i);
    head[6] = camera.zoom;
    if (fps_leading(&fpst.test)) { memcpy(fpst.head, head, sizeof head); return 0; }      /* he still looks for his place */
    for (i = 0; i < 3; ++i) moved |= fabs(head[i] - fpst.head[i]) > 0.15 || fabs(remainder(head[i + 3] - fpst.head[i + 3], 360.0)) > 5.0;
    return moved || fabs(head[6] - fpst.head[6]) > 0.03 * fabs(fpst.head[6]);
}
static int fpst_setting_changed(void)
{
    char now[16];
    int i, changed = 0;
    if (fpst.revision == a380x_efb_settings_revision()) return 0;
    fpst.revision = a380x_efb_settings_revision();
    for (i = 0; i < FPS_PAIRS; ++i) { snprintf(now, sizeof now, "%s", a380x_efb_setting(fpst_settings[i], "")); changed |= strcmp(now, fpst.had[i]) != 0; }
    return changed;
}

static void fpst_begin(void)
{
    const char *why = fpst_obstacle(1.0);
    const int wanted = hide_asked() << FPS_CABIN | (fpst.screens != 0) << FPS_SCREENS;
    int i;
    fpst.why = why ? why : wanted ? "" : "Nothing";           /* the last result stays when no test begins */
    a380x_efb_touch();
    if (*fpst.why) return;
    for (i = 0; i < FPS_PAIRS; ++i) snprintf(fpst.had[i], sizeof fpst.had[i], "%s", a380x_efb_setting(fpst_settings[i], ""));
    fpst.revision = a380x_efb_settings_revision();
    fpst.skipped = !fpst.screens && fpst.dark;
    fps_start(&fpst.test, wanted, FPST_NOW());
}
static void fpst_end(const char *why)
{
    char text[480];
    fpst.test.on = 0;
    fpst.why = why;
    fps_line(&fpst.test, fpst.line, sizeof fpst.line - 40);
    if (*why) snprintf(fpst.line + strlen(fpst.line), 40, "; ended early: %s", why);
    snprintf(text, sizeof text, "A380X frame rate test: %s\n", fpst.line);
    XPLMDebugString(text);
    a380x_efb_touch();
}

/* Once a frame, before the screens. loading: a situation is on its way; lit: a PFD or an ND has power */
static void fpst_update(int loading, int lit)
{
    const char *why;
    int go = 0, side;
#if (APL || IBM) && defined(A380X_XPKIT)
    const int helper = xpkit_web == XPKIT_WEB_RUNNING && !xpkit_native_selected;
#else
    const int helper = 0;
#endif
    fpst.loading = loading; fpst.screens = helper && lit; fpst.dark = helper && !lit;
    if (!fpst.test.on) return;
    why = fpst_obstacle(2.0);
    if (!why && fpst_moved()) why = "Moved";
    if (!why && (fpst_setting_changed() || ((fpst.test.wanted >> FPS_SCREENS & 1) && !fpst.screens))) why = "Setting";
    if (!why && (go = fps_frame(&fpst.test, FPST_NOW(), fpst_f(FPSR_GPU), hid.out.hide[HIDE_CABIN])) < 0) why = "Stood";
    if (go <= 0) { fpst_end(why ? why : ""); return; }
    if ((side = fps_side(&fpst.test, FPS_CABIN)) >= 0) hide_trial(side == FPS_ALL ? HIDE_NEVER : HIDE_AUTO);
    if ((side = fps_side(&fpst.test, FPS_SCREENS)) >= 0) screen_rate_trial(side == FPS_ALL ? 0 : FPST_FEWER);
    if (fpst.second != (int)ceil(fps_left(&fpst.test))) { fpst.second = (int)ceil(fps_left(&fpst.test)); a380x_efb_touch(); }
}
/* The aircraft is loaded, or stands somewhere else; the plugin is switched off */
static void fpst_new_flight(void) { if (fpst.test.on) fpst_end("Flight"); }
static void fpst_disable(void) { if (fpst.test.on) fpst_end("Stopped"); }
static const char *fpst_line(void) { return fpst.line[0] ? fpst.line : "not run since the aircraft was loaded (flyPad, Settings, X-Plane Options)"; }

/* frame.fps on both tablets: src/settings/FrameTest.tsx */
static void fpst_json(A380XEfbJson *j, int tablet)
{
    const FpsTest *t = &fpst.test;
    int pair, held;
    const FpsLimit limit = fps_limit(t, &held);
    (void)tablet;
    a380x_efbj_string(j, "why", fpst.why);
    a380x_efbj_int(j, "lead", fps_leading(t) ? (long)ceil(FPS_LEAD_S - t->in) : 0);      /* seconds until it begins */
    a380x_efbj_int(j, "left", (long)ceil(fps_left(t)));                    /* until it is over; 0: no test runs */
    a380x_efbj_int(j, "now", !t->on || fps_leading(t) ? -1 : t->pair * 2 + fps_side_of[t->step]);
    a380x_efbj_array(j, "rows");
    for (pair = 0; pair < FPS_PAIRS; ++pair) {
        const FpsResult r = fps_result(&t->result[pair]);
        const int off = pair == FPS_SCREENS && fpst.skipped && t->result[FPS_CABIN].done;
        if (!t->result[pair].done && !off) continue;
        a380x_efbj_object(j, NULL);
        a380x_efbj_int(j, "pair", pair);
        a380x_efbj_string(j, "says", off ? "off" : fps_verdicts[r.verdict]);
        a380x_efbj_number(j, "all", r.rate[FPS_ALL], 1);
        a380x_efbj_number(j, "less", r.rate[FPS_LESS], 1);
        a380x_efbj_number(j, "from", (r.gain - (r.verdict == FPS_RANGE ? r.error : 0.0)) * 100.0, 0);
        a380x_efbj_number(j, "to", (r.gain + (r.verdict == FPS_RANGE ? r.error : 0.0)) * 100.0, 0);
        a380x_efbj_end(j, '}');
    }
    a380x_efbj_end(j, ']');
    a380x_efbj_string(j, "limit", t->on ? "" : fps_limits[limit]);
    a380x_efbj_int(j, "held", held);
    a380x_efbj_int(j, "card", lround(fps_card(t) * 100.0));
}
static int fpst_action(int tablet, const A380XEfbAction *a)
{
    (void)tablet;
    if (a->argc != 1 || (strcmp(a->arg[0], "start") && strcmp(a->arg[0], "stop"))) return 0;
    if (!strcmp(a->arg[0], "stop")) fpst_disable(); else if (!fpst.test.on) fpst_begin();
    return 1;
}
static void fpst_init(void)
{
    static const A380XEfbPart part = {"fps", fpst_json, fpst_action};
    int i;
    memset(&fpst, 0, sizeof fpst);
    fpst.why = "";
    for (i = 0; i < FPSR_COUNT; ++i) fpst.ref[i] = XPLMFindDataRef(fpst_names[i]);
    if (!a380x_efb_add_part(&part)) XPLMDebugString("A380X frame rate test: the flyPad has no room for it\n");
}
static void fpst_shutdown(void) { memset(&fpst, 0, sizeof fpst); fpst.why = ""; }
#endif
