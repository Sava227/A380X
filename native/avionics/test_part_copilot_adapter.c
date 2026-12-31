/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_copilot.inc on a small X-Plane, next to the aircraft's real voices (a380x_aurals.c): a take-off and a landing as the screens
 * and the switches have them and the words that come out; the switch on the flyPad, X-Plane without a voice, spoilers that are ordered
 * and do not come, brakes that are not the pilots' feet, pause, replay, a load, a new flight. The rules: test_part_copilot.c. */
/* with: a380x_aurals.c */
#include "test_xplane.h"
#include "test_flypad_settings.h"
#include "a380x_aurals.h"
#include "a380x_autobrake.h"

/* ---- The other parts of the plugin, as far as he looks at them ---- */
typedef struct { float ias_value, radio_altitude_value, vertical_speed_value; int air_valid, radio_altitude_valid, vertical_speed_valid; } Side;
static struct { XPLMDataRef on_ground; Side side[2]; } refs;
enum { AR_SPEED, AR_COUNT };
static XPLMDataRef adirs_raw[AR_COUNT];
static struct { Aurals core; XPLMDataRef ground_speed; } aur;
static struct { int powered; struct { int stall_warning; } out; } fwsa_fws;
static int fws_runs;
static int fwsa_available(void) { return fws_runs; }
static float afs_spoken_until, ground_speed_knots;
enum { CS_VIEW_EXTERNAL, CS_PAUSED, CS_REPLAY, CS_COUNT };
static double cs[CS_COUNT];
static double cockpit_sound_value(int r) { return cs[r]; }
static int aural_cockpit_view(void) { return cs[CS_VIEW_EXTERNAL] == 0. && cs[CS_PAUSED] == 0. && cs[CS_REPLAY] == 0.; }
static struct { struct { int engine_running[4]; struct { int valid; } limits; } in; struct { double tla[4], n1_lever[4]; } core; int ready; } thr;
enum { LIFE_OUT_N1, LIFE_OUTS };
static struct { int valid; float value[LIFE_OUTS][4]; } life;
static struct { int ready, armed, lever_out, ground_spoilers_out; double ground_spoiler_deg; } speedbrake_feed;
static struct { int powered; struct { int reverse_valid, reverse, reverse_deployed; } engine[4]; } ewd;
static struct { int gear_lever, autobrake_armed, autobrake_active, autobrake_decel; float brake_add_value; XPLMDataRef pedal_ref[2]; } center_right;
static struct { int valid; double v1_knots, vr_knots; } fms_feed;
static double slowing;
static float center_right_ratio(float value) { return isfinite(value) ? fmaxf(0.0f, fminf(1.0f, value)) : 0.0f; }
static double center_right_long_accel(void) { return -slowing; }
static int told;
static char told_text[120];
void a380x_efb_tell(A380XEfbTell kind, const char *text) { assert(kind == A380X_EFB_NOTICE); ++told; snprintf(told_text, sizeof told_text, "%s", text); }

#include "a380x_copilot.inc"

static int failures, checks, loading;
#define CHECK(c) do { ++checks; if (!(c)) { printf("%d: %s (heard: %s)\n", __LINE__, #c, heard); ++failures; } } while (0)
static char heard[600];
static double until;                                     /* the words before are over */
static int v1_pulse, v1_voices;

/* ---- One frame, as the plugin has it: the aircraft's voice, then the co-pilot ---- */
static void frame(double dt)
{
    AurInputs in;
    AurOutputs out;
    const int before = xp_spoken_count;
    xp_now += dt;
    memset(&in, 0, sizeof in); memset(&out, 0, sizeof out);
    in.dt = dt; in.powered = fwsa_fws.powered; in.on_ground = XPLMGetDatai(refs.on_ground);
    in.ra_valid = refs.side[0].radio_altitude_valid; in.ra_ft = refs.side[0].radio_altitude_value; in.ra_off = ~0u;
    in.thrust_above_idle = thr.core.tla[0] > 1.; in.v1 = v1_pulse; in.seatbelt_valid = 0; in.gear_down = 1; in.landing_flaps = 1;
    if (!loading) aurals_update(&aur.core, &in, &out);
    v1_voices += out.start[AUR_V1]; v1_pulse = 0;
    cop_update(dt, loading);
    if (xp_spoken_count == before) return;
    CHECK(xp_spoken_count == before + 1);
    CHECK(aur.core.voice < 0 || aur.core.clock >= aur.core.voice_until);
    CHECK(xp_now >= until);
    until = xp_now + (strstr(xp_spoken[before % 8], "callouts") ? 1.7 : 0.9);
    snprintf(heard + strlen(heard), sizeof heard - strlen(heard), "%s%s", heard[0] ? ", " : "", xp_spoken[before % 8]);
}
static void run(double seconds) { for (int i = 0; i < (int)(seconds * 30. + 0.5); ++i) frame(1. / 30.); }
#define HEARS(want) do { ++checks; if (strcmp(heard, want)) { printf("%d: %s\n   not: %s\n", __LINE__, heard, want); ++failures; } heard[0] = 0; } while (0)

static void levers(double tla, double asked) { for (int i = 0; i < 4; ++i) thr.core.tla[i] = tla, thr.core.n1_lever[i] = asked; }
static void engines(double n1) { for (int i = 0; i < 4; ++i) life.value[LIFE_OUT_N1][i] = (float)n1; }
static void surfaces(double left, double right)
{
    static const char *const name[3] = {"sim/flightmodel2/wing/speedbrake1_deg", "sim/flightmodel2/wing/spoiler1_deg", "sim/flightmodel2/wing/spoiler2_deg"};
    if (xp_missing) return;
    for (int i = 0; i < 6; ++i) for (int k = 0; k < 3; ++k) xp_set_at(name[k], i, i & 1 ? right : left);
}
/* One of the four groups of panels (docs/CONTROL_ANIMATION_NOTES.md) alone, all others lie flat. */
static void one_group(int group, double left, double right)
{
    static const char *const name[4] = {"sim/flightmodel2/wing/speedbrake1_deg", "sim/flightmodel2/wing/spoiler1_deg", "sim/flightmodel2/wing/spoiler1_deg", "sim/flightmodel2/wing/spoiler2_deg"};
    static const int at[4] = {0, 0, 2, 4};
    surfaces(0., 0.); xp_set_at(name[group], at[group], left); xp_set_at(name[group], at[group] + 1, right);
}
static void ground(int on) { xp_set("sim/flightmodel/failures/onground_any", on); }
static void pedals(double left, double right) { xp_set("sim/cockpit2/controls/left_brake_ratio", left); xp_set("sim/cockpit2/controls/right_brake_ratio", right); }
/* An aircraft that is ready to go, or 40 ft above the runway; the setting is as it was saved. */
static void starts(int in_the_air, const char *setting)
{
    memset(&cop, 0, sizeof cop); memset(&refs, 0, sizeof refs); memset(&thr, 0, sizeof thr); memset(&life, 0, sizeof life); memset(&ewd, 0, sizeof ewd);
    memset(&speedbrake_feed, 0, sizeof speedbrake_feed); memset(&center_right, 0, sizeof center_right); memset(&fwsa_fws, 0, sizeof fwsa_fws); memset(cs, 0, sizeof cs);
    aurals_init(&aur.core); aurals_set_length(&aur.core, AUR_V1, 0.85); aurals_set_length(&aur.core, AUR_RETARD, 0.8);
    refs.on_ground = XPLMFindDataRef("sim/flightmodel/failures/onground_any"); adirs_raw[AR_SPEED] = XPLMFindDataRef("sim/time/sim_speed_actual");
    aur.ground_speed = XPLMFindDataRef("sim/time/ground_speed");
    center_right.pedal_ref[0] = XPLMFindDataRef("sim/cockpit2/controls/left_brake_ratio"); center_right.pedal_ref[1] = XPLMFindDataRef("sim/cockpit2/controls/right_brake_ratio");
    xp_set("sim/time/sim_speed_actual", 1.); xp_set("sim/time/ground_speed", 1.); pedals(0., 0.); surfaces(0., 0.);
    if (setting) flypad_save("CONFIG_COPILOT_CALLOUTS", setting); else flypad_entries = 0, ++flypad_revision;
    fws_runs = fwsa_fws.powered = thr.ready = thr.in.limits.valid = life.valid = ewd.powered = speedbrake_feed.ready = center_right.gear_lever = 1;
    for (int i = 0; i < 4; ++i) thr.in.engine_running[i] = ewd.engine[i].reverse_valid = 1;
    refs.side[0] = (Side){0.f, 0.f, 0.f, 1, 1, 1}; fms_feed.valid = 1; fms_feed.v1_knots = 136.; fms_feed.vr_knots = 141.;
    afs_spoken_until = -100.f; slowing = 0.; loading = v1_pulse = v1_voices = told = 0; xp_log[0] = heard[0] = 0; until = 0.; ground_speed_knots = 0.f;
    ground(!in_the_air); assert(xp_get("sim/flightmodel/failures/onground_any") == !in_the_air); levers(0., 20.); engines(20.);
    if (in_the_air) { refs.side[0].radio_altitude_value = 40.f; refs.side[0].vertical_speed_value = -650.f; refs.side[0].ias_value = ground_speed_knots = 138.f; levers(25., 60.); }
    run(1.);
}
static void speed_goes(double to, double a_second)
{
    float *ias = &refs.side[0].ias_value;
    const double way = to > (double)*ias ? 1. : -1., v1 = fws_runs && fms_feed.v1_knots > 0. ? fms_feed.v1_knots - 4. + 0.3 * a_second : 1e9;    /* the FWS waits 0.3 s */
    while ((to - (double)*ias) * way > 0.) {
        const double before = *ias;
        *ias += (float)(way * a_second / 30.); ground_speed_knots = *ias; slowing = -way * a_second / 1.944;
        v1_pulse = before <= v1 && (double)*ias > v1;
        frame(1. / 30.);
    }
}
static void rolls_to(double kt) { levers(45., 95.); engines(70.); speed_goes(40., 4.); engines(94.6); speed_goes(kt, 4.); }
static void lifts_off(void)
{
    ground(0); refs.side[0].vertical_speed_value = 900.f;
    for (int i = 0; i < 150; ++i) { refs.side[0].radio_altitude_value += 0.5f; frame(1. / 30.); }
    center_right.gear_lever = 0; run(5.);
}
static void lands(void) { ground(1); refs.side[0].radio_altitude_value = refs.side[0].vertical_speed_value = 0.f; levers(0., 20.); }
static void spoilers(int on) { speedbrake_feed.ground_spoilers_out = on; speedbrake_feed.ground_spoiler_deg = on ? 50. : 0.; surfaces(on ? 45. : 0., on ? 45. : 0.); }
static void reversers(int asked, int two, int three)
{
    thr.core.tla[1] = thr.core.tla[2] = asked ? -20. : 0.;
    ewd.engine[1].reverse = ewd.engine[2].reverse = asked; ewd.engine[1].reverse_deployed = asked && two; ewd.engine[2].reverse_deployed = asked && three;
}

static void test_flight(void)
{
    starts(0, "1"); CHECK(!xp_spoken_count && !told);                      /* he does not say hello at the start of the plugin */
    rolls_to(145.); lifts_off(); HEARS("Thrust set, One hundred knots, Rotate, Positive climb"); CHECK(v1_voices == 1);
    starts(0, "1"); life.valid = 0; rolls_to(145.); lifts_off(); HEARS("One hundred knots, Rotate, Positive climb");       /* X-Plane's N1 has another scale */
    starts(0, "1"); thr.in.limits.valid = 0; fms_feed.valid = 0; rolls_to(145.); lifts_off(); HEARS("One hundred knots, Positive climb");
    starts(0, "1"); fms_feed.v1_knots = 0.; fms_feed.vr_knots = 0.; rolls_to(145.); lifts_off(); HEARS("Thrust set, One hundred knots, Positive climb");
    starts(0, "1"); refs.side[0].air_valid = 0; refs.side[0].radio_altitude_valid = 0; rolls_to(145.); lifts_off(); HEARS("Thrust set");
    /* V1 right after 100 kt is the aircraft's; a FWS that has failed says no V1 */
    starts(0, "1"); fms_feed.v1_knots = 105.; fms_feed.vr_knots = 112.; rolls_to(120.); lifts_off(); HEARS("Thrust set, Rotate, Positive climb"); CHECK(v1_voices == 1);
    starts(0, "1"); fms_feed.v1_knots = 105.; fms_feed.vr_knots = 112.; fws_runs = 0; rolls_to(120.); HEARS("Thrust set, One hundred knots, Rotate"); CHECK(!v1_voices);
    /* RETARD, then the landing */
    starts(1, "1"); center_right.autobrake_armed = 2; speedbrake_feed.armed = 1;
    refs.side[0].radio_altitude_value = 15.f; run(0.5); CHECK(aur.core.retard_active); lands(); spoilers(1); run(0.4);
    reversers(1, 1, 0); run(0.5); reversers(1, 1, 1); speed_goes(128., 2.); center_right.autobrake_active = center_right.autobrake_decel = 1; speed_goes(75., 4.);
    speed_goes(20., 4.); HEARS("Ground spoilers, Reverse green, De-cel, Seventy knots");
}
static void test_landing(void)
{
    /* ordered, but one wing's stay where they are: what the SD shows counts */
    starts(1, "1"); speedbrake_feed.armed = 1; lands(); spoilers(1); surfaces(45., 4.); speed_goes(120., 2.); HEARS("No ground spoilers"); CHECK(!xp_logged("co-pilot"));
    starts(1, "1"); speedbrake_feed.armed = 1; lands(); surfaces(45., 45.); speed_goes(120., 2.); HEARS("No ground spoilers");     /* speed brakes, no order */
    /* which groups X-Plane moves, and with which sign, is not known: one that stands up on both wings is enough, on one wing it is a roll */
    for (int group = 0; group < 4; ++group) for (int sign = -1; sign < 2; sign += 2) {
        starts(1, "1"); speedbrake_feed.armed = 1; lands(); spoilers(1); one_group(group, sign * 30., sign * 30.); speed_goes(120., 2.); HEARS("Ground spoilers");
        starts(1, "1"); speedbrake_feed.armed = 1; lands(); spoilers(1); one_group(group, sign < 0 ? 30. : 3., sign < 0 ? 3. : 30.); speed_goes(120., 2.); HEARS("No ground spoilers");
    }
    starts(1, "1"); speedbrake_feed.armed = 1; lands(); spoilers(1); surfaces(14., 14.); run(1.); HEARS(""); surfaces(16., 16.); run(1.); HEARS("Ground spoilers");      /* on their way */
    /* the dataref is gone, or the values are none: the order, and one line in the log */
    xp_missing = "sim/flightmodel2/wing/spoiler2_deg";
    starts(1, "1"); speedbrake_feed.armed = 1; lands(); spoilers(1); speed_goes(120., 2.); HEARS("Ground spoilers"); CHECK(xp_logged("he goes by what the PRIMs order"));
    { const char *once = strstr(xp_log, "co-pilot"); CHECK(once && !strstr(once + 1, "co-pilot")); }
    xp_missing = NULL;
    starts(1, "1"); speedbrake_feed.armed = 1; lands(); spoilers(1); surfaces(NAN, NAN); run(1.); HEARS("Ground spoilers");
    starts(1, "1"); speedbrake_feed.armed = 1; lands(); spoilers(1); one_group(2, 0., NAN); run(1.); HEARS("Ground spoilers");
    /* RETARD goes on for the lever that was forgotten: not in its gaps */
    starts(1, "1"); refs.side[0].radio_altitude_value = 15.f; run(0.5); lands(); thr.core.tla[0] = 25.; spoilers(1); run(1.8); HEARS(""); thr.core.tla[0] = 0.; run(2.); HEARS("Ground spoilers");
    /* a reverser that does not open; a dark E/WD */
    starts(1, "1"); lands(); spoilers(1); run(2.); reversers(1, 1, 0); run(8.); HEARS("Ground spoilers, No reverse engine three");
    starts(1, "1"); lands(); spoilers(1); run(2.); reversers(1, 0, 1); run(8.); HEARS("Ground spoilers, No reverse engine two");
    starts(1, "1"); ewd.powered = 0; lands(); spoilers(1); run(2.); reversers(1, 0, 0); run(8.); HEARS("Ground spoilers");
    /* X-Plane shows the autobrake's own braking as pedals; then the pilot's feet */
    starts(1, "1"); lands(); spoilers(1); run(2.); center_right.brake_add_value = 0.6f; pedals(0.6, 0.6); slowing = 2.5; run(4.); HEARS("Ground spoilers");
    pedals(0.3, 0.6); run(3.); HEARS("De-cel");
    starts(1, "1"); lands(); spoilers(1); run(2.); pedals(NAN, 0.05); slowing = 2.5; run(4.); HEARS("Ground spoilers");
    /* an armed autobrake that does nothing */
    starts(1, "1"); center_right.autobrake_armed = 3; lands(); spoilers(1); run(12.); HEARS("Ground spoilers, No de-cel");
}
static void test_switch(void)
{
    static const char *const can = "sim/operation/sound/has_speech_synth", *const on = "sim/operation/sound/speech_on";
    int found, k;
    /* off is off: nothing is looked for, nothing said, also with a setting that nobody knows */
    for (k = 0; k < 3; ++k) {
        starts(0, k == 0 ? NULL : k == 1 ? "0" : "true"); found = xp_ref_count; CHECK(!cop.on);
        rolls_to(145.); lifts_off(); lands(); spoilers(1); speed_goes(20., 4.); HEARS(""); CHECK(xp_ref_count == found && !told);
    }
    /* switched on by the pilot: he says so, and what is still to come */
    XPLMFindDataRef(can); XPLMFindDataRef(on); xp_set(can, 1.); xp_set(on, 1.);
    starts(0, "0"); rolls_to(78.); flypad_save("CONFIG_COPILOT_CALLOUTS", "1"); speed_goes(145., 4.); lifts_off();
    HEARS("Co-pilot callouts on, One hundred knots, Rotate, Positive climb"); CHECK(!told && !xp_log[0]);
    flypad_save("CONFIG_TAXI_CAMERA", "0"); run(1.); HEARS("");                                    /* another setting */
    flypad_save("CONFIG_COPILOT_CALLOUTS", "0"); run(1.); lands(); spoilers(1); speed_goes(20., 4.); HEARS("");
    starts(0, "0"); rolls_to(99.); flypad_save("CONFIG_COPILOT_CALLOUTS", "1"); speed_goes(145., 4.); HEARS("Co-pilot callouts on, Rotate");       /* not on top of his own words */
    /* off in one roll and on again in another: what was is forgotten */
    starts(0, "1"); rolls_to(120.); flypad_save("CONFIG_COPILOT_CALLOUTS", "0"); run(1.); levers(0., 20.); spoilers(1); flypad_save("CONFIG_COPILOT_CALLOUTS", "1"); run(6.);
    HEARS("Thrust set, One hundred knots, Co-pilot callouts on");
    /* in the middle of V1 he does not say hello */
    starts(0, "0"); rolls_to(134.); CHECK(v1_voices == 1 && aur.core.clock < aur.core.voice_until); heard[0] = 0; flypad_save("CONFIG_COPILOT_CALLOUTS", "1"); speed_goes(145., 4.); HEARS("Rotate");
    /* X-Plane does not speak: he says so on the tablet, once for each time */
    for (k = 0; k < 2; ++k) {
        xp_set(can, k); xp_set(on, !k);
        starts(0, "0"); flypad_save("CONFIG_COPILOT_CALLOUTS", "1"); run(5.); HEARS("Co-pilot callouts on");
        CHECK(told == 1 && strstr(told_text, "text-to-speech") && xp_logged("text-to-speech seems to be off"));
    }
    xp_set(can, 1.); xp_set(on, 1.);
    for (k = 0; k < xp_ref_count; ++k) CHECK(!xp_refs[k].writes);                                 /* he has never written anything */
}
static void test_silence(void)
{
    /* a warning, a sentence of the autopilot, somebody outside */
    starts(0, "1"); fwsa_fws.out.stall_warning = 1; rolls_to(145.); HEARS(""); starts(0, "1"); aur.core.gpws_pull_up = 0; rolls_to(98.); HEARS("Thrust set");
    afs_spoken_until = (float)xp_now + 4.f; speed_goes(125., 4.); HEARS("");
    /* a rolling take-off without V speeds: X-Plane's voice reads for 9 s why there is no SRS, and only then says that the thrust is set */
    starts(0, "1"); fms_feed.v1_knots = fms_feed.vr_knots = 0.; speed_goes(20., 2.); levers(45., 95.); engines(94.6); afs_spoken_until = (float)xp_now + 9.f;
    speed_goes(50., 4.); HEARS(""); speed_goes(64., 4.); HEARS("Thrust set"); speed_goes(145., 4.); HEARS("One hundred knots");
    starts(0, "1"); cs[CS_VIEW_EXTERNAL] = 1.; rolls_to(145.); lifts_off(); HEARS("");
    /* pause: it goes on; replay and load: it starts anew */
    starts(0, "1"); rolls_to(95.); HEARS("Thrust set"); cs[CS_PAUSED] = 1.; run(5.); refs.side[0].ias_value = 95.f; run(5.); HEARS(""); cs[CS_PAUSED] = 0.; speed_goes(145., 4.); HEARS("One hundred knots, Rotate");
    starts(0, "1"); rolls_to(95.); HEARS("Thrust set"); cs[CS_REPLAY] = 1.; speed_goes(145., 4.); HEARS(""); cs[CS_REPLAY] = 0.; refs.side[0].ias_value = 95.f; run(0.2); speed_goes(145., 4.); HEARS("One hundred knots, Rotate");
    starts(0, "1"); rolls_to(95.); HEARS("Thrust set"); loading = 1; speed_goes(145., 4.); HEARS(""); loading = 0; run(1.); lifts_off(); HEARS("Positive climb");
    starts(1, "1"); speedbrake_feed.armed = 1; lands(); run(1.); cs[CS_PAUSED] = 1.; run(2.5); cs[CS_PAUSED] = 0.; run(0.5); HEARS(""); spoilers(1); run(1.); HEARS("Ground spoilers");
    /* four times as fast: nothing; X-Plane has no time datarefs: as it is */
    starts(0, "1"); xp_set("sim/time/sim_speed_actual", 4.); rolls_to(145.); HEARS("");
    starts(0, "1"); xp_set("sim/time/ground_speed", 4.); rolls_to(145.); HEARS("");
    starts(0, "1"); xp_set("sim/time/sim_speed_actual", 2.03); rolls_to(145.); HEARS("Thrust set, One hundred knots, Rotate");
    starts(0, "1"); xp_set("sim/time/sim_speed_actual", NAN); rolls_to(110.); HEARS("Thrust set, One hundred knots");
    starts(0, "1"); adirs_raw[AR_SPEED] = aur.ground_speed = NULL; rolls_to(110.); HEARS("Thrust set, One hundred knots");
    starts(0, "1"); thr.ready = 0; rolls_to(145.); lifts_off(); HEARS("");
    /* a new flight in the middle of the roll */
    starts(0, "1"); rolls_to(95.); HEARS("Thrust set"); cop_new_flight(); refs.side[0].ias_value = ground_speed_knots = 0.f; levers(0., 20.); run(3.); HEARS("");
    rolls_to(145.); HEARS("Thrust set, One hundred knots, Rotate");
    starts(0, "1"); rolls_to(95.); HEARS("Thrust set"); cop_new_flight(); lifts_off(); HEARS("");      /* it begins in the air: that is no take-off */
    /* screens without numbers */
    starts(0, "1"); refs.side[0].ias_value = refs.side[0].radio_altitude_value = refs.side[0].vertical_speed_value = NAN; ground_speed_knots = NAN; slowing = NAN; run(5.); HEARS("");
}

int main(void)
{
    static const char *const places[] = {"sim/flightmodel/failures/onground_any", "sim/time/sim_speed_actual", "sim/time/ground_speed",
        "sim/cockpit2/controls/left_brake_ratio", "sim/cockpit2/controls/right_brake_ratio", "sim/flightmodel2/wing/speedbrake1_deg", "sim/flightmodel2/wing/spoiler1_deg",
        "sim/flightmodel2/wing/spoiler2_deg"};
    for (int i = 0; i < (int)(sizeof places / sizeof *places); ++i) XPLMFindDataRef(places[i]);
    surfaces(0., 0.);
    (void)a380x_ab_init; (void)a380x_ab_step; (void)a380x_ab_active;       /* only a380x_ab_crew_pedal is his */
    test_flight();
    test_landing();
    test_switch();
    test_silence();
    printf("co-pilot in X-Plane: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
