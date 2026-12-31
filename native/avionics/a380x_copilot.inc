/* SPDX-License-Identifier: GPL-3.0-or-later
 * The co-pilot's callouts in X-Plane (docs/COPILOT_CALLOUTS.md): what the captain's screens show goes into a380x_copilot.h, its words come
 * out through X-Plane's text-to-speech; there is no recording. flyPad Settings > Realism > Co-Pilot Callouts: CONFIG_COPILOT_CALLOUTS
 * = 0 (default) or 1. Switched off it compares one number in a frame. It only reads and speaks. Unity-build include of a380x_avionics.c. */
#ifndef A380X_COPILOT_INC
#define A380X_COPILOT_INC
#include "a380x_copilot.h"
#include "a380x_efb.h"

enum { COP_SURFACES = 3 };
#define COP_SPOILERS_DEG 15.          /* of 50: they are on their way up, not only ordered */
#define COP_PEDAL 0.1

static struct {
    Copilot core;
    unsigned revision;                /* of the flyPad's settings */
    int read, on, looked;
    XPLMDataRef surface[COP_SURFACES];
} cop;

/* The less extended wing in degrees, from X-Plane's own surfaces (the SD's F/CTL page draws the same ones). Of each wing the group that
 * is out furthest: how much of the speed brakes X-Plane counts into its two roll spoiler groups is not sure, nor the sign, and a wrong
 * "No ground spoilers" at every landing would be worse than none for a single panel. */
static double cop_spoilers_deg(void)
{
    static const char *const names[COP_SURFACES] = {"sim/flightmodel2/wing/speedbrake1_deg", "sim/flightmodel2/wing/spoiler1_deg", "sim/flightmodel2/wing/spoiler2_deg"};
    static const struct { int surface, left; } panels[4] = {{0, 0}, {1, 0}, {1, 2}, {2, 4}};        /* the right wing's follows the left one's */
    float deg[COP_SURFACES][6] = {{0.f}};
    double wing[2] = {0., 0.};
    int i, w, there = 1;
    for (i = 0; i < COP_SURFACES; ++i) {
        if (!cop.looked) cop.surface[i] = XPLMFindDataRef(names[i]);
        there &= cop.surface[i] && XPLMGetDatavf(cop.surface[i], deg[i], 0, 6) == 6;
    }
    if (!there && !cop.looked) XPLMDebugString("A380X co-pilot: X-Plane does not tell where the spoilers are, so he goes by what the PRIMs order.\n");
    cop.looked = 1;
    for (w = 0; w < 2; ++w) for (i = 0; i < 4; ++i) {
        const double out = fabs(deg[panels[i].surface][panels[i].left + w]);
        there &= isfinite(out) != 0; wing[w] = fmax(wing[w], out);
    }
    return there ? fmin(wing[0], wing[1]) : speedbrake_feed.ground_spoiler_deg;
}
/* The aircraft's own voice is heard, waits for its turn or goes on until something is done; or X-Plane's reads a sentence of the autopilot. */
static int cop_voice(void)
{
    const Aurals *a = &aur.core;
    return (a->voice >= 0 && a->clock < a->voice_until) || a->pending >= 0 || a->retard_active || a->gpws_pull_up || a->port_stall
        || fwsa_fws.out.stall_warning || XPLMGetElapsedTime() < afs_spoken_until;
}
static double cop_faster(double x) { return x > 1. ? x : 1.; }          /* also for a number that is none */

static CopIn cop_inputs(double dt, int loading)
{
    const Side *side = &refs.side[0];
    CopIn in;
    int i;
    memset(&in, 0, sizeof in);
    in.dt = dt;
    in.rate = cop_faster(adirs_raw[AR_SPEED] ? XPLMGetDataf(adirs_raw[AR_SPEED]) : 1.) * cop_faster(aur.ground_speed ? XPLMGetDatai(aur.ground_speed) : 1);
    in.live = !loading && thr.ready && cockpit_sound_value(CS_REPLAY) == 0.;
    in.paused = cockpit_sound_value(CS_PAUSED) != 0.;
    in.heard = aural_cockpit_view(); in.voice = cop_voice();
    in.ias = side->ias_value; in.ias_valid = side->air_valid && isfinite(side->ias_value);
    in.ra = side->radio_altitude_value; in.ra_valid = side->radio_altitude_valid && isfinite(side->radio_altitude_value);
    in.vs = side->vertical_speed_value; in.vs_valid = side->vertical_speed_valid && isfinite(side->vertical_speed_value);
    if (fms_feed.valid) {
        in.vr = fms_feed.vr_knots;
        /* The FWS says V1 above V1 - 4 kt (a380x_fws_signals.c), when it can. */
        if (fms_feed.v1_knots > 0. && aur.core.seconds[AUR_V1] > 0. && fwsa_available() && fwsa_fws.powered) in.v1_voice = fms_feed.v1_knots - 4.;
    }
    in.wheels_kt = ground_speed_knots; in.on_ground = XPLMGetDatai(refs.on_ground) != 0; in.gear_lever_down = center_right.gear_lever;
    for (i = 0; i < 4; ++i) {
        in.running[i] = thr.in.engine_running[i]; in.tla[i] = thr.core.tla[i];
        in.n1[i] = life.valid ? (double)life.value[LIFE_OUT_N1][i] : 0.;      /* X-Plane's own N1 stands above what the lever asks for: no call then */
        in.n1_asked[i] = thr.in.limits.valid ? thr.core.n1_lever[i] : 0.;
    }
    in.spoilers_set = speedbrake_feed.ready && (speedbrake_feed.armed || speedbrake_feed.lever_out);
    in.spoilers_out = speedbrake_feed.ready && speedbrake_feed.ground_spoilers_out && cop_spoilers_deg() >= COP_SPOILERS_DEG;
    in.reverse_known = ewd.powered && ewd.engine[1].reverse_valid && ewd.engine[2].reverse_valid;
    for (i = 0; i < 2; ++i) in.reverse_green[i] = ewd.engine[i + 1].reverse && ewd.engine[i + 1].reverse_deployed;
    in.autobrake = center_right.autobrake_armed; in.braking = center_right.autobrake_active; in.decel_light = center_right.autobrake_decel;
    for (i = 0; i < 2; ++i) in.pedals |= a380x_ab_crew_pedal(center_right_ratio(XPLMGetDataf(center_right.pedal_ref[i])), center_right.brake_add_value) > COP_PEDAL;
    in.slowing = -center_right_long_accel();
    return in;
}

/* He says that he is there when he is switched on: so the pilot knows at once whether X-Plane's voice works. */
static void cop_hello(void)
{
    XPLMDataRef can = XPLMFindDataRef("sim/operation/sound/has_speech_synth"), on = XPLMFindDataRef("sim/operation/sound/speech_on");
    if ((can && !XPLMGetDatai(can)) || (on && !XPLMGetDatai(on))) {
        XPLMDebugString("A380X co-pilot: X-Plane's text-to-speech seems to be off or not installed, so his callouts are not heard.\n");
        a380x_efb_tell(A380X_EFB_NOTICE, "The co-pilot is not heard: X-Plane's text-to-speech seems to be off");
    }
    if (cop_voice()) return;
    XPLMSpeakString("Co-pilot callouts on"); cop.core.busy = 2.;
}
static void cop_settings(void)
{
    const unsigned revision = a380x_efb_settings_revision();
    int on;
    if (cop.read && revision == cop.revision) return;
    on = !strcmp(a380x_efb_setting("CONFIG_COPILOT_CALLOUTS", "0"), "1");
    if (on != cop.on) a380x_copilot_reset(&cop.core);
    if (on && !cop.on && cop.read) cop_hello();
    cop.on = on; cop.revision = revision; cop.read = 1;
}
static void cop_new_flight(void) { a380x_copilot_reset(&cop.core); }

/* Every frame after the aircraft's own voices; dt is the wall's clock. */
static void cop_update(double dt, int loading)
{
    CopIn in;
    int call;
    cop_settings();
    if (!cop.on) return;
    in = cop_inputs(dt, loading);
    if ((call = a380x_copilot_update(&cop.core, &in)) != COP_SILENT) XPLMSpeakString(cop_calls[call].words);
}
#endif
