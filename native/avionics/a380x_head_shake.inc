/* SPDX-License-Identifier: GPL-3.0-or-later
 * Head shake in the 3-D cockpit: X-Plane's numbers for a380x_head_shake.h and its offset on the pilot's head (docs/HEAD_SHAKE.md).
 * flyPad Settings > X-Plane Options > Head Shake: CONFIG_HEAD_SHAKE = AUTO (default), OFF, LOW, NORMAL, HIGH; the command
 * a380x/xp12/headshake/toggle switches it off and on again. AUTO is NORMAL, and off while SimCoders HeadShake or XPRealistic runs.
 * The head is written only in the cockpit view, while the simulation runs and something shakes. Unity-build include of
 * a380x_avionics.c. */
#include "XPLMCamera.h"
#include "XPLMPlugin.h"
#include "a380x_efb.h"
#include "a380x_head_shake.h"

enum { HSR_VIEW, HSR_PAUSED, HSR_HEAD, HSR_AXIL = HSR_HEAD + 6, HSR_SIDE, HSR_NRML, HSR_ON_GROUND, HSR_NEEDED,       /* without these: no effect */
       HSR_VR = HSR_NEEDED, HSR_REPLAY, HSR_SIM_G, HSR_TRACKIR, HSR_TOBII, HSR_Q_DOT, HSR_R_DOT, HSR_Q, HSR_VY, HSR_GS, HSR_IAS, HSR_MACH,
       HSR_SURFACE, HSR_GRASS, HSR_GEAR, HSR_N1, HSR_REVERSER, HSR_COUNT };                                          /* without one of these: 0 */
static const char *const hsh_names[HSR_COUNT] = {
    "sim/graphics/view/view_type", "sim/time/paused",
    "sim/graphics/view/pilots_head_x", "sim/graphics/view/pilots_head_y", "sim/graphics/view/pilots_head_z",
    "sim/graphics/view/pilots_head_psi", "sim/graphics/view/pilots_head_the", "sim/graphics/view/pilots_head_phi",
    "sim/flightmodel/forces/g_axil", "sim/flightmodel/forces/g_side", "sim/flightmodel/forces/g_nrml", "sim/flightmodel2/gear/on_ground",
    "sim/graphics/VR/enabled", "sim/time/is_in_replay", "sim/graphics/view/gloaded_internal_cam", "sim/graphics/view/eq_trackir",
    "sim/graphics/view/eq_tobii_eyetracker", "sim/flightmodel/position/Q_dot", "sim/flightmodel/position/R_dot", "sim/flightmodel/position/Q",
    "sim/flightmodel/position/local_vy", "sim/flightmodel/position/groundspeed", "sim/flightmodel/position/indicated_airspeed",
    "sim/flightmodel/misc/machno", "sim/flightmodel/ground/surface_texture_type", "sim/flightmodel2/gear/on_grass", "sim/flightmodel2/gear/deploy_ratio",
    "sim/flightmodel2/engines/N1_percent", "sim/flightmodel2/engines/thrust_reverser_deploy_ratio"};
static const double hsh_nose_arm = 25.36;                     /* m: the nose wheels ahead of the CG */
enum { HSH_COCKPIT = 1026 };                                  /* sim/graphics/view/view_type: 3-D cockpit */

/* X-Plane moves the head to a stored place with these, remembers where it is, or leaves the cockpit: our offset has to be off
 * the head before. Panning needs no list: the head then moves, and a380x_head_mount waits. */
static const char *const hsh_view_commands[] = {
    "view/default_view", "view/3d_cockpit_cmnd_look", "view/3d_cockpit_toggle", "view/glance_left", "view/glance_right", "view/up_left",
    "view/up_right", "view/straight_up", "view/straight_down", "view/left_45", "view/right_45", "view/left_90", "view/right_90",
    "view/left_135", "view/right_135", "view/back", "view/rot_cockpit_left_45", "view/rot_cockpit_right_45", "view/rot_cockpit_up_30",
    "view/rot_cockpit_down_30", "view/track-ir_toggle", "view/tobii_eyetracker_toggle", "view/tobii_eyetracker_pause",
    "operation/eyepoint_pilot", "operation/eyepoint_copilot", "operation/eyepoint_toggle",
    "view/free_camera", "view/forward_with_2d_panel", "view/forward_with_hud", "view/forward_with_nothing", "view/linear_spot",
    "view/still_spot", "view/runway", "view/circle", "view/tower", "view/ridealong", "view/track_weapon", "view/chase", "view/wingman",
    "view/lock_geo", "general/track_p0", "general/track_p_next", "general/track_p_prev", "VR/toggle_vr", "VR/enable_vr",
    "replay/replay_toggle", "replay/rep_begin", "replay/rep_end", "replay/rep_pause", "replay/rep_play_fr", "replay/rep_play_rr",
    "replay/rep_play_sr", "replay/rep_play_sf", "replay/rep_play_rf", "replay/rep_play_ff"};
enum { HSH_FIXED = sizeof hsh_view_commands / sizeof *hsh_view_commands, HSH_COMMANDS = HSH_FIXED + 40 };      /* and quick_look_0..19, ..._mem */

static const struct { const char *name; double level; } hsh_levels[] = {{"AUTO", 1.}, {"OFF", 0.}, {"LOW", 0.5}, {"NORMAL", 1.}, {"HIGH", 1.7}};
enum { HSH_AUTO, HSH_OFF, HSH_LEVELS = sizeof hsh_levels / sizeof *hsh_levels };
static const struct { const char *signature, *name; } hsh_others[] = {
    {"com.simcoders.headshake", "HeadShake"}, {"com.rkApps.xprealistic", "XPRealistic"}};
enum { HSH_STILL, HSH_SHAKING, HSH_WAITING, HSH_NOT_HERE, HSH_OTHER };       /* a380x/xp12/headshake/status */

static struct {
    A380XHeadShake model;
    A380XHeadMount mount;
    XPLMDataRef ref[HSR_COUNT], status_ref;
    XPLMCommandRef command[HSH_COMMANDS], toggle;
    unsigned revision;                        /* of the flyPad's settings */
    double level, look, sink[2], waited;
    const char *other;                        /* the plugin AUTO stands back for */
    int ready, read, saved, choice, on_again; /* choice: HSH_*, on_again: the one before HSH_OFF, saved: as the flyPad has it */
    int fresh, status, told_bad, told_moved;
} hsh;

static double hsh_f(int k) { return hsh.ref[k] ? (double)XPLMGetDataf(hsh.ref[k]) : 0.; }
static int hsh_i(int k) { return hsh.ref[k] ? XPLMGetDatai(hsh.ref[k]) : 0; }
static void hsh_floats(int k, double *out, int n, double scale)
{
    float v[HS_WHEELS] = {0};
    if (hsh.ref[k]) XPLMGetDatavf(hsh.ref[k], v, 0, n);
    for (int i = 0; i < n; ++i) out[i] = v[i] * scale;
}
static void hsh_read(double h[6]) { for (int i = 0; i < 6; ++i) h[i] = hsh_f(HSR_HEAD + i); }
static void hsh_write(const double h[6])                      /* never the heading */
{
    for (int i = 0; i < 6; ++i) if (i != 3) XPLMSetDataf(hsh.ref[HSR_HEAD + i], (float)h[i]);
}
/* The head is the pilot's again, with one write if our offset is on it. */
static void hsh_release(void)
{
    double head[6], out[6];
    if (!hsh.ready || !a380x_head_on(&hsh.mount)) return;
    hsh_read(head);
    if (a380x_head_release(&hsh.mount, head, out)) hsh_write(out);
}
static int hsh_in_cockpit(void) { return hsh_i(HSR_VIEW) == HSH_COCKPIT && !hsh_i(HSR_VR); }
static void hsh_view_changes(void) { if (hsh.ready && a380x_head_on(&hsh.mount) && hsh_in_cockpit()) hsh_release(); }
/* Also when a held view key is let go: X-Plane then puts the head back to where it was. */
static int hsh_view_command(XPLMCommandRef c, XPLMCommandPhase phase, void *r)
{
    (void)c; (void)r;
    if (phase != xplm_CommandContinue) hsh_view_changes();
    return 1;
}
static int hsh_get_status(void *r) { (void)r; return hsh.status; }

/* ---- The setting ---- */
static void hsh_choose(int choice)
{
    hsh.choice = choice;
    if (choice != HSH_OFF) hsh.on_again = choice;
    hsh.look = 0.;
}
static void hsh_settings(double dt)
{
    unsigned revision = a380x_efb_settings_revision();
    const char *before = hsh.other;
    char line[160];
    if (!hsh.read || revision != hsh.revision) {
        const char *text = a380x_efb_setting("CONFIG_HEAD_SHAKE", "AUTO");
        int saved = HSH_LEVELS - 1;
        while (saved > HSH_AUTO && strcmp(text, hsh_levels[saved].name)) --saved;
        if (!hsh.read || saved != hsh.saved) {                         /* what the key chose stays when it could not be saved */
            hsh_choose(saved);
            if (strcmp(text, hsh_levels[saved].name)) XPLMDebugString("A380X head shake: the saved CONFIG_HEAD_SHAKE is none of its settings, so it is Auto.\n");
        }
        hsh.saved = saved; hsh.revision = revision; hsh.read = 1;
    }
    if (hsh.choice != HSH_AUTO) hsh.other = NULL;
    else if ((hsh.look -= dt) <= 0.) {
        hsh.look = 2.; hsh.other = NULL;
        for (int i = 0; i < (int)(sizeof hsh_others / sizeof *hsh_others) && !hsh.other; ++i) {
            XPLMPluginID p = XPLMFindPluginBySignature(hsh_others[i].signature);
            if (p != XPLM_NO_PLUGIN_ID && XPLMIsPluginEnabled(p)) hsh.other = hsh_others[i].name;
        }
    }
    hsh.level = hsh.other ? 0. : hsh_levels[hsh.choice].level;
    if (hsh.other == before) return;
    if (hsh.other) {
        snprintf(line, sizeof line, "A380X head shake: %s is running, so ours rests (flyPad: Settings > X-Plane Options > Head Shake).\n", hsh.other);
        XPLMDebugString(line);
    }
    a380x_efb_touch();
}
static int hsh_toggle(XPLMCommandRef c, XPLMCommandPhase phase, void *r)
{
    static const char *const text[HSH_LEVELS] = {"Head shake: auto", "Head shake: off", "Head shake: low", "Head shake: normal", "Head shake: high"};
    char line[80];
    (void)c; (void)r;
    if (phase != xplm_CommandBegin) return 0;
    hsh_settings(0.);
    hsh_choose(hsh.choice == HSH_OFF ? hsh.on_again : HSH_OFF);
    (void)a380x_efb_set_setting("CONFIG_HEAD_SHAKE", hsh_levels[hsh.choice].name);
    hsh_settings(0.);
    if (hsh.other) snprintf(line, sizeof line, "%s, off while %s runs", text[hsh.choice], hsh.other);
    else snprintf(line, sizeof line, "%s", text[hsh.choice]);
    a380x_efb_tell(A380X_EFB_NOTICE, line);
    return 0;
}
static void hsh_json(A380XEfbJson *j, int tablet) { (void)tablet; a380x_efbj_string(j, "other", hsh.other ? hsh.other : ""); }

/* ---- Start and end ---- */
static void hsh_init(void)
{
    static const A380XEfbPart part = {"headshake", hsh_json, NULL};
    char name[48];
    int missing = 0;
    memset(&hsh, 0, sizeof hsh);
    hsh.ready = hsh.fresh = 1;
    for (int i = 0; i < HSR_COUNT; ++i) if (!(hsh.ref[i] = XPLMFindDataRef(hsh_names[i]))) {
        XPLMDebugString(missing++ ? ", " : "A380X head shake: X-Plane has no ");
        XPLMDebugString(hsh_names[i]);
        if (i < HSR_NEEDED) hsh.ready = 0;
    }
    if (missing) XPLMDebugString(hsh.ready ? "; what depends on it does not shake\n" : "; no effect\n");
    for (int i = 0; i < HSH_COMMANDS; ++i) {
        if (i < HSH_FIXED) snprintf(name, sizeof name, "sim/%s", hsh_view_commands[i]);
        else snprintf(name, sizeof name, (i - HSH_FIXED) & 1 ? "sim/view/quick_look_%d_mem" : "sim/view/quick_look_%d", (i - HSH_FIXED) / 2);
        if ((hsh.command[i] = XPLMFindCommand(name))) XPLMRegisterCommandHandler(hsh.command[i], hsh_view_command, 1, NULL);
    }
    if ((hsh.toggle = XPLMCreateCommand("a380x/xp12/headshake/toggle", "Head shake off / on again (flyPad: Settings > X-Plane Options)")))
        XPLMRegisterCommandHandler(hsh.toggle, hsh_toggle, 1, NULL);
    hsh.status_ref = XPLMRegisterDataAccessor("a380x/xp12/headshake/status", xplmType_Int, 0, hsh_get_status, NULL, NULL, NULL, NULL,
                                              NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    (void)a380x_efb_add_part(&part);
}
static void hsh_shutdown(void)
{
    hsh_release();
    for (int i = 0; i < HSH_COMMANDS; ++i) if (hsh.command[i]) XPLMUnregisterCommandHandler(hsh.command[i], hsh_view_command, 1, NULL);
    if (hsh.toggle) XPLMUnregisterCommandHandler(hsh.toggle, hsh_toggle, 1, NULL);
    if (hsh.status_ref) XPLMUnregisterDataAccessor(hsh.status_ref);
    memset(&hsh, 0, sizeof hsh);
}
/* The aircraft is loaded or stands somewhere else: no jolt from that, and X-Plane has put the head to its first place, or will. */
static inline void hsh_new_flight(void) { hsh.fresh = 1; a380x_head_away(&hsh.mount); hsh_view_changes(); }
/* The plugin is switched off: the head is the pilot's again. A landing until it is switched on again gives no jolt then. */
static inline void hsh_disable(void) { hsh_release(); hsh.fresh = 1; }

/* ---- Every frame ---- */
static double hsh_down(double v) { return isfinite(v) ? fmax(0., v) : v; }     /* a bad number goes on: the model counts it */
static void hsh_inputs(A380XHeadShakeIn *in, const double head[6])
{
    double arm = hs_clamp(-head[2], -40., 40.), vy = hsh_f(HSR_VY);             /* m ahead of the CG */
    int surface = hsh_i(HSR_SURFACE), grass = 0;
    memset(in, 0, sizeof *in);
    XPLMGetDatavi(hsh.ref[HSR_ON_GROUND], in->on_ground, 0, HS_WHEELS);
    if (hsh.ref[HSR_GRASS]) XPLMGetDatavi(hsh.ref[HSR_GRASS], &grass, 0, 1);
    hsh_floats(HSR_GEAR, in->gear, HS_WHEELS, 1.); hsh_floats(HSR_N1, in->n1, 4, 0.01); hsh_floats(HSR_REVERSER, in->reverser, 4, 1.);
    in->accel[0] = -hsh_f(HSR_AXIL) * 9.81;                                     /* g_axil: + backward (as a380x_fcu_adapter.inc) */
    in->accel[1] = hsh_f(HSR_SIDE) * 9.81 + hsh_f(HSR_R_DOT) * M_PI / 180. * arm;
    in->accel[2] = (hsh_f(HSR_NRML) - 1.) * 9.81 + hsh_f(HSR_Q_DOT) * M_PI / 180. * arm;
    in->ground_speed = hsh_f(HSR_GS); in->cas_kt = hsh_f(HSR_IAS); in->mach = hsh_f(HSR_MACH);
    in->concrete = surface == 2; in->rough = grass || surface == 4 || surface == 5 || surface == 6;             /* grass, dirt, gravel */
    in->sim_g_camera = hsh_i(HSR_SIM_G) != 0;
    /* how fast the wheels come down, from the last frame before they touch */
    if (!in->on_ground[1] && !in->on_ground[2] && !in->on_ground[3] && !in->on_ground[4]) hsh.sink[0] = hsh_down(-vy);
    if (!in->on_ground[0]) hsh.sink[1] = hsh_down(-vy - hsh_f(HSR_Q) * M_PI / 180. * hsh_nose_arm);
    in->sink[0] = hsh.sink[0]; in->sink[1] = hsh.sink[1];
}
static void hsh_tell_bad(void)
{
    const char *name = "a value";
    char line[160];
    for (int i = HSR_HEAD; i < HSR_SURFACE; ++i) if (!isfinite(hsh_f(i))) name = hsh_names[i];
    snprintf(line, sizeof line, "A380X head shake: %s is not a number and counts as nothing.\n", name);
    XPLMDebugString(line);
    hsh.told_bad = 1;
}
/* Last of all that moves; stall 0 at alpha protection .. 1 at alpha max, spoilers 0..1, flaps 0..1 */
static void hsh_update(double dt, double stall, double spoilers, double flaps)
{
    A380XHeadShakeIn in;
    double offset[6], head[6], out[6];
    int away, paused, replay, way;
    if (!hsh.ready || !(dt > 0.)) return;
    hsh_settings(dt);
    if (hsh.level <= 0.) {
        hsh.status = hsh.other ? HSH_OTHER : HSH_STILL;
        hsh.fresh = 1;
        if (!a380x_head_on(&hsh.mount)) return;                                 /* off costs nothing */
    }
    away = !hsh_in_cockpit() || XPLMIsCameraBeingControlled(NULL); paused = hsh_i(HSR_PAUSED); replay = hsh_i(HSR_REPLAY);
    if (away) a380x_head_away(&hsh.mount);
    else if (paused || replay) { hsh_read(head); a380x_head_look(&hsh.mount, head); }
    if (away || replay) { hsh.fresh = 1; if (hsh.level > 0.) hsh.status = HSH_NOT_HERE; return; }
    if (paused) return;                                                         /* the picture stands, the head with it; panning works */
    if (hsh.level <= 0.) { hsh_release(); return; }
    if (hsh.fresh) { a380x_head_shake_reset(&hsh.model); a380x_head_hold(&hsh.mount); hsh.fresh = 0; }
    hsh_read(head);
    hsh_inputs(&in, head);
    in.stall = stall; in.speedbrake = spoilers; in.flaps = flaps;
    if (a380x_head_shake_update(&hsh.model, &in, hsh.level, dt, offset) && !hsh.told_bad) hsh_tell_bad();
    way = a380x_head_mount(&hsh.mount, head, offset, dt, out);
    if (way == HS_SHAKE) hsh_write(out);
    hsh.status = way == HS_SHAKE ? HSH_SHAKING : way == HS_WAIT ? HSH_WAITING : HSH_STILL;
    if (way == HS_WAIT) hsh.waited += dt;
    else if (way == HS_REST || hsh.mount.ran >= 1.) hsh.waited = 0.;
    if (hsh.waited > 10. && !hsh.told_moved && !hsh_i(HSR_TRACKIR) && !hsh_i(HSR_TOBII)) {
        hsh.told_moved = 1;
        XPLMDebugString("A380X head shake: something moves the pilot's head all the time, a camera plugin or a head tracker. Ours waits.\n");
    }
}
