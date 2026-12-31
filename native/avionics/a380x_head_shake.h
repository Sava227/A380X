/* SPDX-License-Identifier: GPL-3.0-or-later
 * Head shake: how the pilot's head moves in the cockpit of a 500 t aircraft. Pure C, no XPLM (docs/HEAD_SHAKE.md).
 *   sway   the accelerations at the pilot's eyes move the head; a steady one washes out in a few seconds
 *   kicks  touchdown, nose wheel, slab joints, landing gear locks: an impulse into the damped head
 *   buzz   runway roughness, buffets, take-off thrust, reversers: noise through two lightly damped modes
 * Offsets in X-Plane's pilots_head axes: x right, y up, z aft (metres), pitch up, roll right wing down (degrees).
 * a380x_head_mount puts them on the head and gives way to everybody else who moves it. */
#ifndef A380X_HEAD_SHAKE_H
#define A380X_HEAD_SHAKE_H
#include <math.h>
#include <string.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum { HS_FORE, HS_SIDE, HS_HEAVE, HS_NOD, HS_TILT, HS_BUZZ_Y, HS_BUZZ_X, HS_MODES };
enum { HS_NOSE, HS_WING_L, HS_WING_R, HS_BODY_L, HS_BODY_R, HS_WHEELS };       /* X-Plane's gear 0-4 of our ACF */

typedef struct {
    double accel[3];              /* at the pilot's eyes, m/s^2: forward, right, up; without gravity */
    double ground_speed;          /* m/s */
    double cas_kt, mach;
    double sink[2];               /* m/s, >= 0: main wheels, nose wheel, held from the last airborne frame */
    double gear[HS_WHEELS];       /* deploy ratio 0..1 */
    double speedbrake, flaps;     /* 0..1 */
    double stall;                 /* 0 at alpha protection .. 1 at alpha max */
    double n1[4], reverser[4];    /* 0..1 */
    int on_ground[HS_WHEELS];
    int concrete, rough;          /* under the nose wheel: slabs; grass, gravel */
    int sim_g_camera;             /* X-Plane's own G-loaded camera is on */
} A380XHeadShakeIn;

typedef struct { double x, v; } HsMode;
typedef struct {
    HsMode m[HS_MODES];           /* mm or degrees */
    double lp[3], wash[3], fast, slow, power;
    double travelled, next_bump, air[HS_WHEELS], main_age, gear[HS_WHEELS], frame;
    unsigned rng;
    int primed;
} A380XHeadShake;

/*                                       fore  side  heave  nod   tilt  buzz y buzz x */
static const double hs_hz[HS_MODES]   = {1.2,  1.4,  3.0,   2.2,  1.6,  7.0,  9.0};
static const double hs_zeta[HS_MODES] = {0.5,  0.45, 0.35,  0.4,  0.45, 0.15, 0.15};
/* sway per m/s^2 at NORMAL: mm (aft, left, down) and degrees */
static const double hs_k_fore = 5.0, hs_k_side = 4.0, hs_k_heave = 3.0, hs_k_nod_f = 0.12, hs_k_nod_u = 0.10, hs_k_tilt = 0.15;
static const double hs_wash_s = 4.0, hs_accel_max = 3.5;
static const double hs_quiet = 0.05;          /* m/s^2: nobody feels less, and X-Plane's calm air is never quite still */

static inline double hs_clamp(double x, double lo, double hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline double hs_beyond(double x) { return copysign(fmax(0., fabs(x) - hs_quiet), x); }
/* First-order lag. What fades away ends at zero instead of getting smaller for ever. */
static inline void hs_follow(double *x, double target, double k) { *x += (target - *x) * k; if (fabs(*x) < 1e-9) *x = 0.; }
static inline double hs_random(A380XHeadShake *s)                /* -1..1 */
{
    s->rng ^= s->rng << 13; s->rng ^= s->rng >> 17; s->rng ^= s->rng << 5;
    return s->rng / 2147483648.0 - 1.0;
}
static inline void hs_kick(A380XHeadShake *s, int mode, double peak)          /* velocity that swings the mode to `peak` */
{
    double z = hs_zeta[mode];
    s->m[mode].v += peak * 2. * M_PI * hs_hz[mode] * exp(z / sqrt(1. - z * z) * acos(z));
}
static inline void hs_mode(A380XHeadShake *s, int mode, double target, double rms, double h)
{
    HsMode *m = &s->m[mode];
    double w = 2. * M_PI * hs_hz[mode], z = hs_zeta[mode];
    double noise = rms > 0. ? rms * sqrt(12. * z * w * w * w / h) * hs_random(s) : 0.;   /* uniform: variance 1/3 */
    m->v += (w * w * (target - m->x) - 2. * z * w * m->v + noise) * h;
    m->x += m->v * h;
    if (fabs(m->x) < 1e-6 && fabs(m->v) < 1e-5) m->x = m->v = 0.;
}
/* What is not a number counts as nothing: the head comes to rest instead of staying where it is. Returns how many. */
static inline int hs_clean(double *x, int n, double limit)
{
    int bad = 0;
    for (; n > 0; --n, ++x) if (isfinite(*x)) *x = hs_clamp(*x, -limit, limit); else { *x = 0.; ++bad; }
    return bad;
}

static inline void a380x_head_shake_reset(A380XHeadShake *s) { memset(s, 0, sizeof *s); s->rng = 0x9E3779B9u; }

/* 0 at alpha protection .. 1 at alpha max of our flight law; 0 without its limits */
static inline double a380x_head_stall(double alpha, double prot, double max) { return max > prot ? hs_clamp((alpha - prot) / (max - prot), 0., 1.) : 0.; }
/* 0..1: the mean of the spoiler panels' orders, 45 deg = 1 */
static inline double a380x_head_spoilers(const double *panel_deg, int n)
{
    double sum = 0.;
    for (int i = 0; i < n; ++i) sum += panel_deg[i];
    return n > 0 ? hs_clamp(sum / n / 45., 0., 1.) : 0.;
}

/* One frame. out: x, y, z in metres, heading (always 0), pitch, roll in degrees; level 1 = NORMAL.
 * Returns how many of the inputs were not numbers. */
static inline int a380x_head_shake_update(A380XHeadShake *s, const A380XHeadShakeIn *input, double level, double dt, double out[6])
{
    static const double limit[6] = {0.012, 0.025, 0.020, 0., 1.2, 0.8};
    A380XHeadShakeIn in = *input;
    double v, a[3], buzz = 0., bump_rms, ground, airborne, e;
    int i, k, steps, any = 0, bad;
    if (!s->rng) a380x_head_shake_reset(s);
    bad = hs_clean(in.accel, 3, 50.) + hs_clean(&in.ground_speed, 1, 200.) + hs_clean(&in.cas_kt, 1, 500.) + hs_clean(&in.mach, 1, 2.)
        + hs_clean(in.sink, 2, 30.) + hs_clean(&in.speedbrake, 1, 1.) + hs_clean(&in.flaps, 1, 1.) + hs_clean(&in.stall, 1, 1.)
        + hs_clean(in.n1, 4, 1.2) + hs_clean(in.reverser, 4, 1.);
    for (i = 0; i < HS_WHEELS; ++i) {
        any |= in.on_ground[i];
        if (!isfinite(in.gear[i])) { in.gear[i] = s->gear[i]; ++bad; }          /* no gear that locks */
    }
    v = in.ground_speed;
    if (dt > 0.) {
        double h, moving, k_lp, k_wash, k_fast, k_slow, k_power, aa_y, aa_x, sway = in.sim_g_camera ? 0.5 : 1.;
        if (dt > 0.1) dt = 0.1;                                  /* a stutter is not a bump */
        moving = any ? hs_clamp((v - 0.3) / 0.7, 0., 1.) : 1.;   /* X-Plane's gear trembles when parked */
        for (i = 0; i < 3; ++i) in.accel[i] *= moving;
        if (!s->primed) {                                        /* no jolt from whatever goes on at the moment */
            for (i = 0; i < 3; ++i) s->lp[i] = s->wash[i] = in.accel[i];
            for (i = 0; i < HS_WHEELS; ++i) s->gear[i] = in.gear[i];
            s->fast = s->slow = in.accel[2]; s->frame = dt; s->main_age = 9.; s->next_bump = 7.5;
            s->primed = 1;
        }
        hs_follow(&s->frame, dt, 1. - exp(-dt / 0.5));

        /* wheels that touch: the first main truck gives the whole jolt, those after it a part; together they are one */
        s->main_age += dt;
        for (i = 0; i < HS_WHEELS; ++i) {
            if (in.on_ground[i] && s->air[i] >= 1.) {
                double w = hs_clamp(in.sink[i ? 0 : 1], 0.1, 3.), part = 1.;
                for (k = HS_WING_L; i && k < HS_WHEELS; ++k)
                    if (k != i && s->air[k] <= 0.) part = s->main_age < 2. ? 0.35 * hs_clamp(s->main_age / 0.1, 0., 1.) : 0.;
                if (i && part == 1.) s->main_age = 0.;
                hs_kick(s, HS_HEAVE, -(1. + 7. * w) * part);
                hs_kick(s, HS_NOD, -(i ? 0.30 : 0.38) * w * part);
                hs_kick(s, HS_BUZZ_Y, -1.2 * w * part);
                if (i) hs_kick(s, HS_TILT, 0.10 * w * part * hs_random(s));
            }
            s->air[i] = in.on_ground[i] ? 0. : s->air[i] + dt;
            /* down lock and up lock; the nose gear is right below the cockpit */
            if ((in.gear[i] >= 0.999 && s->gear[i] < 0.999) || (in.gear[i] <= 0.001 && s->gear[i] > 0.001)) {
                double f = (i ? 0.3 : 1.) * (in.gear[i] > 0.5 ? 1. : 0.7);
                hs_kick(s, HS_HEAVE, 2.0 * f); hs_kick(s, HS_NOD, 0.07 * f); hs_kick(s, HS_BUZZ_Y, 1.0 * f);
            }
            s->gear[i] = in.gear[i];
        }
        /* slab joints (7.5 m) or single bumps under the nose wheel */
        if (in.on_ground[HS_NOSE] && v > 0.5) {
            s->travelled += v * dt;
            if (s->travelled >= s->next_bump) {
                double r = 0.5 + 0.5 * hs_random(s);
                double f = in.concrete ? (0.8 + 0.4 * r) * hs_clamp((28. - v) / 8., 0., 1.) : (0.3 + 0.9 * r) * hs_clamp((90. - v) / 60., 0.4, 1.);
                f *= hs_clamp(v / 4., 0.2, 1.);
                hs_kick(s, HS_HEAVE, 1.6 * f); hs_kick(s, HS_NOD, 0.05 * f); hs_kick(s, HS_BUZZ_Y, 0.6 * f);
                s->travelled = fmod(s->travelled, s->next_bump);
                r = 0.5 + 0.5 * hs_random(s);
                s->next_bump = in.concrete ? 7.5 : 12. + 60. * r * r;
            }
        }

        /* the noises */
        ground = any ? sqrt(hs_clamp(v, 0., 90.) / 30.) * hs_clamp(v / 2., 0., 1.) * (in.on_ground[HS_NOSE] ? 1. : 0.5) * (in.rough ? 3.5 : 1.) : 0.;
        airborne = any ? 0. : 1.;
        bump_rms = hs_clamp(1.3 * ground, 0., 4.);
#define HS_ADD(x) (e = (x), buzz += e * e)
        HS_ADD(hs_clamp(0.50 * ground, 0., 2.));
        HS_ADD(2.5 * airborne * hs_clamp(in.stall, 0., 1.));
        HS_ADD(1.5 * airborne * hs_clamp((in.mach - 0.90) / 0.04, 0., 1.));
        HS_ADD(1.0 * hs_clamp(in.speedbrake, 0., 1.) * hs_clamp((in.cas_kt - 100.) / 200., 0., 1.2));
        HS_ADD(0.5 * airborne * 0.2 * (in.gear[0] + in.gear[1] + in.gear[2] + in.gear[3] + in.gear[4]) * pow(hs_clamp(in.cas_kt / 200., 0., 1.3), 2.));
        HS_ADD(0.3 * airborne * hs_clamp(in.flaps, 0., 1.) * pow(hs_clamp(in.cas_kt / 170., 0., 1.3), 2.));
        if (any) for (i = 0; i < 4; ++i) {                       /* in flight the A380's engines are not felt in the cockpit */
            HS_ADD(0.2 * hs_clamp((in.n1[i] - 0.70) / 0.30, 0., 1.));
            HS_ADD(0.5 * hs_clamp(in.reverser[i], 0., 1.) * hs_clamp(in.n1[i], 0., 1.));
        }
#undef HS_ADD
        buzz = sqrt(buzz);
        aa_y = hs_clamp((0.5 - hs_hz[HS_BUZZ_Y] * s->frame) / 0.1, 0., 1.);     /* too fast for the frame rate: fade */
        aa_x = hs_clamp((0.5 - hs_hz[HS_BUZZ_X] * s->frame) / 0.1, 0., 1.);
        steps = (int)ceil(dt / 0.005);
        h = dt / steps;
        k_lp = 1. - exp(-h / 0.04); k_wash = 1. - exp(-h / hs_wash_s);
        k_fast = 1. - exp(-h / 0.05); k_slow = 1. - exp(-h / 0.5); k_power = 1. - exp(-h / 2.);
        for (k = 0; k < steps; ++k) {
            double turb;
            for (i = 0; i < 3; ++i) {
                hs_follow(&s->lp[i], in.accel[i], k_lp);
                hs_follow(&s->wash[i], s->lp[i], k_wash);
                a[i] = hs_accel_max * tanh(hs_beyond(s->lp[i] - s->wash[i]) / hs_accel_max) * sway;
            }
            /* how rough the air is: the part of the vertical acceleration above about 0.3 Hz */
            hs_follow(&s->fast, in.accel[2], k_fast);
            hs_follow(&s->slow, s->fast, k_slow);
            e = s->fast - s->slow;
            hs_follow(&s->power, e * e, k_power);
            turb = airborne * hs_clamp(hs_beyond(sqrt(s->power)), 0., 3.);
            hs_mode(s, HS_FORE, hs_k_fore * a[0], 0., h);
            hs_mode(s, HS_SIDE, -hs_k_side * a[1], 0.5 * bump_rms + 0.5 * turb, h);
            hs_mode(s, HS_HEAVE, -hs_k_heave * a[2], bump_rms + 0.8 * turb, h);
            hs_mode(s, HS_NOD, hs_k_nod_f * a[0] - hs_k_nod_u * a[2], 0.035 * bump_rms + 0.03 * turb + 0.08 * airborne * hs_clamp(in.stall, 0., 1.), h);
            hs_mode(s, HS_TILT, -hs_k_tilt * a[1], 0.025 * bump_rms + 0.04 * turb, h);
            hs_mode(s, HS_BUZZ_Y, 0., buzz * aa_y, h);
            hs_mode(s, HS_BUZZ_X, 0., 0.6 * buzz * aa_x, h);
        }
    }
    out[0] = (s->m[HS_SIDE].x + s->m[HS_BUZZ_X].x) * 0.001;
    out[1] = (s->m[HS_HEAVE].x + s->m[HS_BUZZ_Y].x) * 0.001;
    out[2] = s->m[HS_FORE].x * 0.001;
    out[3] = 0.;
    out[4] = s->m[HS_NOD].x + 0.02 * s->m[HS_BUZZ_Y].x;
    out[5] = s->m[HS_TILT].x + 0.015 * s->m[HS_BUZZ_X].x;
    for (i = 0; i < 6; ++i) out[i] = hs_clamp(out[i] * level, -limit[i], limit[i]);
    return bad;
}

/* ---- The offset on the head ----
 * The head = where the pilot has it (base) + our offset (last). When it is not where we left it, somebody else moves it: the
 * mouse, a hat switch, a quick look, a head tracker, another camera plugin. Then we do not write at all until it has been
 * still for a moment. So nothing fights, and nothing adds up. Who moves it again as soon as we go on has it for himself for
 * a longer time, twice as long each time. While nothing shakes, nothing is written either. */
enum { HS_REST, HS_SHAKE, HS_WAIT };          /* nothing to do; out[] has to be written to the head; somebody else moves it */
typedef struct {
    double base[6], last[6], seen[6], from[6];
    double fade;                              /* 1 .. 0: from the offset it had when we went on (from) to the model's */
    double still, wait, ran;                  /* s: it has not moved; it must not move before we go on; we have moved it since */
    int valid, holding, frames, away;
} A380XHeadMount;
static const double hs_still_s = 0.15, hs_still_max_s = 30.;

static inline int a380x_head_on(const A380XHeadMount *m)          /* our offset is on the head */
{
    for (int i = 0; i < 6; ++i) if (m->last[i] != 0.) return 1;
    return 0;
}
static inline int hs_as_we_left_it(const A380XHeadMount *m, const double head[6])
{
    static const double same[6] = {5e-5, 5e-5, 5e-5, 2e-3, 2e-3, 2e-3};
    for (int i = 0; i < 6; ++i) if (!(fabs(head[i] - m->seen[i]) <= same[i])) return 0;
    return 1;
}
/* fresh: the head was put to this place, our offset is not in it; otherwise it was moved from where we had it */
static inline void hs_take(A380XHeadMount *m, const double head[6], int fresh)
{
    for (int i = 0; i < 6; ++i) {
        if (fresh) m->last[i] = 0.;
        m->seen[i] = head[i];
        m->base[i] = head[i] - m->last[i];
    }
    m->valid = m->holding = 1; m->away = m->frames = 0; m->still = 0.;
    if (!(m->wait > 0.)) m->wait = hs_still_s;
}
/* One frame in the cockpit view. Returns HS_REST, HS_SHAKE or HS_WAIT. */
static inline int a380x_head_mount(A380XHeadMount *m, const double head[6], const double offset[6], double dt, double out[6])
{
    static const double tiny[6] = {2e-5, 2e-5, 2e-5, 1e-3, 1e-3, 1e-3};       /* less than a twentieth of a pixel */
    int i, rest = 1;
    for (i = 0; i < 6; ++i) if (!isfinite(head[i]) || !isfinite(offset[i])) return HS_WAIT; else rest &= fabs(offset[i]) < tiny[i];
    if (!m->valid || !hs_as_we_left_it(m, head)) {
        if (m->valid && !m->away && m->ran > 0.) m->wait = m->ran < 1. ? fmin(2. * m->wait, hs_still_max_s) : hs_still_s;
        m->ran = 0.;
        hs_take(m, head, !m->valid || m->away);
        return rest && !a380x_head_on(m) ? HS_REST : HS_WAIT;
    }
    m->away = 0;
    if (m->holding) {
        m->still += dt;
        if (++m->frames < 3 || m->still < m->wait) return rest && !a380x_head_on(m) ? HS_REST : HS_WAIT;
        m->holding = 0; m->fade = 1.;                            /* go on without a jump */
        memcpy(m->from, m->last, sizeof m->from);
    }
    if (rest && !a380x_head_on(m)) { m->fade = 0.; return HS_REST; }
    m->fade *= exp(-dt / 0.2);
    for (i = 0; i < 6; ++i) rest &= fabs(m->from[i] * m->fade) < tiny[i];
    for (i = 0; i < 6; ++i) {                                    /* at rest: once more, exactly to the pilot's place */
        m->last[i] = rest ? 0. : offset[i] + (m->from[i] - offset[i]) * m->fade;  /* between the two: never beyond the limits */
        m->seen[i] = out[i] = m->base[i] + m->last[i];
    }
    m->ran += dt;
    return HS_SHAKE;
}
/* The next offset has nothing to do with the last one: wait as after a movement, then go on without a jump. */
static inline void a380x_head_hold(A380XHeadMount *m) { m->holding = 1; m->frames = 0; m->still = 0.; }
/* The view is not the cockpit's for now, or a new flight begins. If the head is somewhere else afterwards, it was put there. */
static inline void a380x_head_away(A380XHeadMount *m) { m->away = 1; a380x_head_hold(m); }
/* One frame in the cockpit view in which nothing may be written (paused, a replay): the pilot moves the head all the same. */
static inline void a380x_head_look(A380XHeadMount *m, const double head[6])
{
    for (int i = 0; i < 6; ++i) if (!isfinite(head[i])) return;
    if (!m->valid || !hs_as_we_left_it(m, head)) hs_take(m, head, !m->valid || m->away);
    m->away = 0;
}
/* Takes the offset off the head (before a saved view is called or stored, when the effect is switched off, at the end).
 * Returns 1 when out[] has to be written. */
static inline int a380x_head_release(A380XHeadMount *m, const double head[6], double out[6])
{
    int i, same = hs_as_we_left_it(m, head);
    if (m->ran >= 1.) m->wait = hs_still_s;
    m->ran = 0.;
    if (!m->valid || !a380x_head_on(m)) return 0;
    for (i = 0; i < 6; ++i) if (!isfinite(head[i])) return 0;
    if (m->away && !same) { hs_take(m, head, 1); return 0; }
    for (i = 0; i < 6; ++i) { out[i] = same ? m->base[i] : head[i] - m->last[i]; m->last[i] = 0.; }
    hs_take(m, out, 1);
    return 1;
}
#endif
