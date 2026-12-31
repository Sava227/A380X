/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * How often the cockpit screens are drawn (docs/DISPLAY_PERFORMANCE.md).
 *
 *  - Outside view with the camera far from the aircraft: nobody can make the screens out, so those that move all the time
 *    (PFD, ND, ISIS) are drawn four times a second. Not a screen that is open in a window of its own, and not from close by,
 *    where they are seen through the windscreen. Back in the cockpit the next frame draws them again.
 *  - flyPad, Settings > X-Plane Options (CONFIG_A380X_DISPLAY_RATE): so many PFD and ND pictures a second, or as many as the
 *    simulator has frames when those are fewer. MAX, also when nothing is saved: every frame of the simulator (up to 75).
 * Unity-build include of a380x_avionics.c after the MFD adapter (mfda_av) and a380x_cockpit_lever.inc (view values).
 */
#ifndef A380X_SCREEN_RATE_INC
#define A380X_SCREEN_RATE_INC
#define SCREEN_AWAY_M 75.0         /* camera to the centre of gravity; the flight deck is 27 m from that */
#define SCREEN_AWAY_PERIOD 0.25

static struct { int away, read, trying, trial; double period, next, seen; unsigned settings; } screen_rate;

/* The frame rate test (a380x_fps_test.inc) wants so many pictures a second, 0: full, in this frame. It says so again in every one: whatever
 * ends the test, the next frame has the pilot's own rate. */
static void screen_rate_trial(int rate) { screen_rate.trying = 1; screen_rate.trial = rate; }

/* Once a frame, before the screens. */
static void screen_rate_update(void)
{
    static const int at[3] = {CS_LOCAL_X, CS_LOCAL_Y, CS_LOCAL_Z}, eye[3] = {CS_VIEW_X, CS_VIEW_Y, CS_VIEW_Z};
    double d2 = 0.0;
    int i, known = cockpit_sound_raw[CS_VIEW_EXTERNAL] != NULL;
    for (i = 0; i < 3; ++i) known &= cockpit_sound_raw[at[i]] != NULL && cockpit_sound_raw[eye[i]] != NULL;
    screen_rate.away = 0;
    if (known && cockpit_sound_value(CS_VIEW_EXTERNAL) != 0.0) {
        for (i = 0; i < 3; ++i) { double d = cockpit_sound_value(eye[i]) - cockpit_sound_value(at[i]); d2 += d * d; }
        screen_rate.away = d2 > SCREEN_AWAY_M * SCREEN_AWAY_M;
    }
    if (screen_rate.trying || !screen_rate.read || screen_rate.settings != a380x_efb_settings_revision()) {
        int rate = screen_rate.trying ? screen_rate.trial : atoi(a380x_efb_setting("CONFIG_A380X_DISPLAY_RATE", "MAX"));   /* MAX: 0 */
        screen_rate.read = !screen_rate.trying; screen_rate.settings = a380x_efb_settings_revision();
        screen_rate.period = rate >= 5 && rate <= 75 ? 1.0 / rate : 0.0;
        screen_rate.trying = 0;
    }
}
/* Once a frame: is a picture due? last = the time of the one before, least = seconds between two pictures at full rate.
 * With a rate set on the flyPad the pictures keep its beat, in the frame nearest to it: measured from the last picture, "30"
 * would take every second frame at 31 to 59 frames a second, and at 25 "20" and "15" would be the same. (inline: a build
 * without the web displays does not use it.) */
static inline int screen_due(double now, double last, double least)
{
    double frame = now - screen_rate.seen;
    screen_rate.seen = now;
    if (now - last < least - .0005) return 0;   /* 0.5 ms: a simulator at 75 Hz draws every frame despite timer jitter */
    if (screen_rate.period <= 0.0) return 1;
    if (now + frame * .5 < screen_rate.next) return 0;
    if (now - screen_rate.next > screen_rate.period) screen_rate.next = now;   /* a slower simulator, or a pause */
    screen_rate.next += screen_rate.period;
    return 1;
}
/* Seen from far away, and not in a window of its own */
static int screen_away(XPLMAvionicsID d)
{
    return screen_rate.away && !(d && mfda_av.loaded && (mfda_av.is_popup_visible(d) || mfda_av.is_popped_out(d)));
}
#endif
