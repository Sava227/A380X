/* SPDX-License-Identifier: GPL-3.0-or-later
 * GPWS amber alerts: SINK RATE, DONT SINK, TOO LOW GEAR / FLAPS / TERRAIN and GLIDE SLOPE. No X-Plane calls.
 *
 * Limits: FlyByWire A380X LegacyGpws.ts (GPL-3.0). PULL UP (modes 1 and 2) is in a380x_aurals.c, TERRAIN comes from the
 * terrain ahead (a380x_terrain.c).
 * What is ours, so that a normal flight stays quiet:
 *  - Which alerts can speak follows the flight itself, not the FMS alone (no flight plan is needed): from the ground
 *    and from a go-around on those of the climb-out; those of the approach after 1500 ft radio altitude, after 150 s,
 *    when the gear comes down again, after 15 s with gear and landing flaps, or with the FMS phase APPROACH.
 *  - The sink rate is smoothed over 1 s (gusts). With gear and landing flaps up to 1300 fpm are a steep approach, not
 *    an alert; from 1700 fpm on FlyByWire's limit counts. No new SINK RATE below 50 ft: the flare.
 *  - With gear and landing flaps there is no DONT SINK and no climb-out TOO LOW TERRAIN: a bounce, a touch and go.
 *  - GLIDE SLOPE needs the localizer followed for 4 s; in level flight it works below 500 ft only, because then the
 *    aircraft meets the glide slope from below. From 1000 to 350 ft it comes at 1.3 dots, softly; from 350 to 150 ft,
 *    where a dot is only some feet, at 1.6 dots and loud; not below, where the pilot looks outside (FlyByWire: at 1.3
 *    dots down to 150 ft, at more down to 30 ft). A dot is 0.35 degrees (FlyByWire: about 0.4), not X-Plane's 0.28.
 *  - A condition must last GPWS_ON_S before it is shown (GLIDE SLOPE, the least urgent and the most sensitive one in
 *    gusts near the ground: GPWS_GS_ON_S) and stays GPWS_OFF_S after it ended.
 * One alert at a time, the most important one: the PFD shows the text that the voice says.
 */
#ifndef A380X_GPWS_H
#define A380X_GPWS_H

#include <math.h>
#include <string.h>

/* Bits of L:A32NX_EGPWS_ALERT_1_DISCRETE_WORD_1 (bit n = 1 << (n - 1)). */
enum {
    GPWS_SINK_RATE = 1 << 10, GPWS_PULL_UP = 1 << 11, GPWS_TERRAIN = 1 << 12, GPWS_DONT_SINK = 1 << 13,
    GPWS_LOW_GEAR = 1 << 14, GPWS_LOW_FLAPS = 1 << 15, GPWS_LOW_TERRAIN = 1 << 16, GPWS_GLIDE_SLOPE = 1 << 17
};
/* The amber alerts, most important first. */
enum { GPWS_M_TERRAIN, GPWS_M_GEAR, GPWS_M_FLAPS, GPWS_M_SINK, GPWS_M_DONT, GPWS_M_GS, GPWS_MODES };
enum { GPWS_SILENT, GPWS_SAY_SINK_RATE, GPWS_SAY_GLIDESLOPE, GPWS_SAY_LOW_GEAR, GPWS_SAY_LOW_FLAPS };
#define GPWS_ON_S 0.5
#define GPWS_GS_ON_S 2.0
#define GPWS_OFF_S 1.0
#define GPWS_SETTLE_S 3.0     /* quiet after power-up, a load or a move to another place: the values settle */
#define GPWS_CLIMB_OUT_S 150.0

typedef struct {
    double dt;                       /* s since the last call, 0 while paused */
    int powered, on_ground, ra_valid;
    double ra_ft, vs_fpm, cas_kt;    /* vs: + up */
    int cas_valid;
    int go_around, approach;         /* FMS phases GO AROUND, APPROACH */
    int landing_flaps, gear_down;
    int gs_valid, loc_valid;
    double gs_low_dots, loc_dots;    /* gs_low_dots: + = the aircraft is below the glide slope, 0.35 degrees each */
    double off_course_deg;           /* track minus localizer course */
    int sys_off, gs_off, flap_off;   /* MFD SURV: GPWS (or its system) OFF, G/S MODE OFF, FLAP MODE OFF */
    int red;                         /* PULL UP, TERRAIN or the stall warning speaks: nothing amber */
} GpwsIn;

typedef struct {
    double age;                      /* s since the reset */
    double sink, last_ra;            /* fpm, smoothed; ft */
    int climb_out, was_go_around, was_approach, gear_was_up;
    double climb_out_s, configured_s, on_loc_s;
    int climbing; double lost;       /* DONT SINK: ft below the highest point since the climb was established */
    double top_ra;                   /* TOO LOW TERRAIN in the climb-out */
    double on_s[GPWS_MODES], off_s[GPWS_MODES];
    int shown[GPWS_MODES];
    int top;                         /* the alert shown + 1, 0 = none */
    unsigned word;                   /* its bit */
    double voice_wait, called;       /* s until its voice may start again; height or deviation at the last call */
    int slow;                        /* below the speed where TOO LOW TERRAIN becomes TOO LOW GEAR / FLAPS */
    int voice, loud;                 /* out: GPWS_SAY_x to start now; full volume */
} Gpws;

static inline void gpws_reset(Gpws *g) { memset(g, 0, sizeof(*g)); }

static inline double gpws_clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

static inline void gpws_climb_out(Gpws *g)
{
    g->climb_out = 1;
    g->climbing = g->gear_was_up = 0;
    g->climb_out_s = g->configured_s = g->top_ra = g->lost = 0.0;
}

static inline void gpws_voice(Gpws *g, double ra, double low, double dt)
{
    g->voice_wait = fmax(0.0, g->voice_wait - dt);
    if (g->voice_wait > 0.0) return;
    switch (g->top - 1) {
    case GPWS_M_SINK:                /* again and again */
        g->voice = GPWS_SAY_SINK_RATE; g->loud = 1; g->voice_wait = 1.5;
        break;
    case GPWS_M_GEAR: case GPWS_M_FLAPS:   /* once, and again when another fifth of the height is gone */
        if (g->called > 0.0 && ra > 0.8 * g->called) break;
        g->voice = g->top - 1 == GPWS_M_GEAR ? GPWS_SAY_LOW_GEAR : GPWS_SAY_LOW_FLAPS;
        g->loud = 1; g->called = ra; g->voice_wait = 3.0;
        break;
    case GPWS_M_GS:                  /* softly once, and again when it is a fifth further off; near the ground loud */
        g->loud = ra < 350.0;
        if (g->loud || low >= g->called * 1.2) { g->voice = GPWS_SAY_GLIDESLOPE; g->called = low; g->voice_wait = 3.0; }
        break;
    default: break;                  /* DONT SINK and TOO LOW TERRAIN: the text alone */
    }
}

static inline void gpws_update(Gpws *g, const GpwsIn *in)
{
    static const unsigned bit[GPWS_MODES] = {GPWS_LOW_TERRAIN, GPWS_LOW_GEAR, GPWS_LOW_FLAPS, GPWS_SINK_RATE,
                                             GPWS_DONT_SINK, GPWS_GLIDE_SLOPE};
    int on[GPWS_MODES] = {0}, i, active, configured, following, top = 0;
    double ra = in->ra_ft, sink, dt = isfinite(in->dt) && in->dt > 0.0 && in->dt < 1.0 ? in->dt : 0.0;
    g->voice = g->loud = 0;
    if (!in->powered || !in->ra_valid || !isfinite(ra) || !isfinite(in->vs_fpm)) { gpws_reset(g); return; }
    if (g->age > 0.0 && fabs(ra - g->last_ra) > 1000.0) gpws_reset(g);   /* put somewhere else */
    g->last_ra = ra;
    g->age += dt;
    sink = g->sink += (-in->vs_fpm - g->sink) * (g->age < GPWS_SETTLE_S ? 1.0 : dt);

    /* Climb-out or approach. */
    configured = in->gear_down && in->landing_flaps;
    if (in->on_ground || (in->go_around && !g->was_go_around)) gpws_climb_out(g);
    else {
        g->climb_out_s += dt;
        g->configured_s = configured ? g->configured_s + dt : 0.0;
        if (ra > 1500.0 || (in->approach && !g->was_approach) || g->climb_out_s > GPWS_CLIMB_OUT_S ||
            g->configured_s > 15.0 || (g->gear_was_up && in->gear_down)) g->climb_out = 0;
        if (!in->gear_down) g->gear_was_up = 1;
    }
    g->was_go_around = in->go_around;
    g->was_approach = in->approach;
    following = in->gs_valid && in->loc_valid && isfinite(in->gs_low_dots) && fabs(in->loc_dots) < 2.0 &&
                fabs(remainder(in->off_course_deg, 360.0)) <= 45.0;
    g->on_loc_s = following ? g->on_loc_s + dt : 0.0;

    active = !in->on_ground && !in->sys_off && !in->red && ra >= 10.0 && ra <= 2450.0 && g->age >= GPWS_SETTLE_S;
    if (active) {
        double steep = configured ? sink - gpws_clamp(1700.0 - sink, 0.0, 300.0) : sink;
        on[GPWS_M_SINK] = steep > 1000.0 && ra <= 0.61 * steep - 600.0 &&                /* mode 1 */
                          (ra >= 50.0 || g->shown[GPWS_M_SINK]);
        if (g->climb_out && !configured) {                                               /* mode 3 */
            if (sink < -300.0) g->climbing = 1;
            /* from the vertical speed: a change of QNH or STD is no loss of height */
            g->lost = g->climbing ? fmax(0.0, g->lost + sink / 60.0 * dt) : 0.0;
            on[GPWS_M_DONT] = sink > 0.0 && g->lost > 0.09 * ra + 7.1;
        } else g->lost = 0.0;
        if (ra >= 30.0 && ra <= 1000.0 && sink > 100.0 && !configured &&                 /* mode 4 */
            in->cas_valid && isfinite(in->cas_kt)) {
            double v = in->cas_kt;
            g->slow = v < (in->gear_down ? 159.0 : 190.0) + (g->slow ? 8.0 : 0.0);   /* in rough air the text stays the same */
            if (g->climb_out)
                on[GPWS_M_TERRAIN] = g->top_ra > 100.0 &&
                                     ra < fmin(gpws_clamp(8.3333 * v - 1083.33, 500.0, 1000.0), 0.75 * g->top_ra);
            else if (!in->gear_down) {
                if (g->slow) on[GPWS_M_GEAR] = ra < 500.0; else on[GPWS_M_TERRAIN] = ra < 8.333 * v - 1083.333;
            } else if (!in->flap_off) {
                if (g->slow) on[GPWS_M_FLAPS] = ra < 245.0; else on[GPWS_M_TERRAIN] = ra < 8.2967 * v - 1074.18;
            }
        }
        if (!in->gs_off && !g->climb_out && in->gear_down && g->on_loc_s >= 4.0 &&       /* mode 5 */
            ra >= 150.0 && ra <= gpws_clamp(500.0 + sink, 500.0, 1000.0))
            on[GPWS_M_GS] = in->gs_low_dots > (ra < 350.0 ? 1.6 : 1.3);
    }
    if (g->climb_out && !in->on_ground) g->top_ra = fmax(g->top_ra, ra);

    for (i = GPWS_MODES - 1; i >= 0; --i) {
        if (!active) { g->shown[i] = 0; g->on_s[i] = g->off_s[i] = 0.0; continue; }
        g->on_s[i] = on[i] ? g->on_s[i] + dt : 0.0;
        g->off_s[i] = on[i] ? 0.0 : g->off_s[i] + dt;
        if (g->on_s[i] >= (i == GPWS_M_GS ? GPWS_GS_ON_S : GPWS_ON_S)) g->shown[i] = 1;
        else if (g->off_s[i] >= GPWS_OFF_S) g->shown[i] = 0;
        if (g->shown[i]) top = i + 1;
    }
    if (top != g->top) { g->top = top; g->voice_wait = g->called = 0.0; }
    g->word = top ? bit[top - 1] : 0u;
    if (top) gpws_voice(g, ra, in->gs_low_dots, dt);
}

#endif
