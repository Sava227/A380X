/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_head_shake.h without X-Plane: how far the head moves (the numbers of docs/HEAD_SHAKE.md within 15 %), that it comes to
 * rest again, that no odd input and no frame rate harms it, and that the offset neither fights with somebody else who
 * moves the head nor adds up. X-Plane's side: test_part_head_shake_adapter.c. */
#include <stddef.h>
#include <stdio.h>
#include "a380x_head_shake.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("%d: %s\n", __LINE__, #c); ++failures; } } while (0)
/* a number of the design, within 15 % */
#define NEAR(got, want) do { double g = (got), w = (want); ++checks; \
    if (!(fabs(g - w) <= 0.15 * fabs(w))) { printf("%d: %s is %.3f, not %.3f\n", __LINE__, #got, g, w); ++failures; } } while (0)

/* ---- The model ---- */
enum { X, Y, Z, HEADING, PITCH, ROLL };
typedef struct { double rms[6], peak[6], low[6], end[6]; } Moves;                /* mm and degrees; low: the lowest value */
typedef void Act(A380XHeadShakeIn *in, double t);
static double amount;                                                             /* for the acts below */
static unsigned chance = 1;                                                       /* another one: other bumps, another buzz */

static A380XHeadShakeIn in_air(double kt)
{
    A380XHeadShakeIn in;
    memset(&in, 0, sizeof in);
    in.cas_kt = kt; in.mach = 0.5;
    for (int i = 0; i < 4; ++i) in.n1[i] = 0.6;
    return in;
}
static A380XHeadShakeIn rolling(double kt)
{
    A380XHeadShakeIn in = in_air(kt);
    in.ground_speed = kt * 0.5144; in.mach = 0.1;
    for (int i = 0; i < HS_WHEELS; ++i) in.on_ground[i] = 1, in.gear[i] = 1.;
    for (int i = 0; i < 4; ++i) in.n1[i] = 0.25;
    return in;
}
static void move_on(A380XHeadShake *s, A380XHeadShakeIn *in, Act *act, double from, double to, double fps, double level, Moves *r)
{
    int frames = (int)((to - from) * fps + 0.5);
    memset(r, 0, sizeof *r);
    for (int k = 0; k < frames; ++k) {
        double out[6];
        if (act) act(in, from + k / fps);
        a380x_head_shake_update(s, in, level, 1. / fps, out);
        for (int i = 0; i < 6; ++i) {
            double v = out[i] * (i < HEADING ? 1000. : 1.);
            r->rms[i] += v * v / frames; r->end[i] = v;
            if (fabs(v) > fabs(r->peak[i])) r->peak[i] = v;
            r->low[i] = fmin(r->low[i], v);
        }
    }
    for (int i = 0; i < 6; ++i) r->rms[i] = sqrt(r->rms[i]);
}
static Moves moves(A380XHeadShakeIn in, Act *act, double skip, double seconds, double fps)
{
    A380XHeadShake s;
    Moves before, r;
    a380x_head_shake_reset(&s); s.rng *= chance;
    move_on(&s, &in, act, 0., skip, fps, 1., &before);
    move_on(&s, &in, act, skip, skip + seconds, fps, 1., &r);
    return r;
}
static int still(Moves r) { for (int i = 0; i < 6; ++i) if (r.peak[i] != 0.) return 0; return 1; }
static int inside(Moves r)                                                        /* the limits; NaN is outside */
{
    static const double limit[6] = {12., 25., 20., 0., 1.2, 0.8};
    for (int i = 0; i < 6; ++i) if (!(fabs(r.peak[i]) <= limit[i] + 1e-9) || !isfinite(r.rms[i])) return 0;
    return 1;
}

static void brake(A380XHeadShakeIn *in, double t) { in->accel[0] = t < 2. ? 0. : -amount; }
static void land(A380XHeadShakeIn *in, double t)                                 /* amount: feet per minute */
{
    in->ground_speed = 70.; in->cas_kt = 140.; in->mach = 0.2;
    in->sink[0] = amount * 0.00508; in->sink[1] = 0.6 * in->sink[0];
    in->on_ground[HS_WING_L] = t >= 2.; in->on_ground[HS_WING_R] = t >= 2.1; in->on_ground[HS_BODY_L] = t >= 2.3; in->on_ground[HS_BODY_R] = t >= 2.35;
    in->on_ground[HS_NOSE] = t >= 7.;
    for (int i = 0; i < HS_WHEELS; ++i) in->gear[i] = 1.;
}
static void all_at_once(A380XHeadShakeIn *in, double t) { land(in, t < 2. ? 0. : 2.4); }
static void one_truck(A380XHeadShakeIn *in, double t) { land(in, t < 2. ? 0. : 2.05); }
static void nose_wheel(A380XHeadShakeIn *in, double t) { land(in, t); in->sink[1] = 1.5; }
static void rough_air(A380XHeadShakeIn *in, double t)
{
    static unsigned r = 1;
    static double x;
    if (t == 0.) r = 1, x = 0.;
    r = r * 1103515245u + 12345u;
    x += ((((r >> 16) & 0x7fff) / 16383.5 - 1.) * amount * 3. - x) * 0.12;
    in->accel[2] = x; in->accel[1] = 0.4 * x;
}
static void calm_air(A380XHeadShakeIn *in, double t) { rough_air(in, t); for (int i = 0; i < 3; ++i) in->accel[i] = hs_clamp(in->accel[i], -0.024, 0.024); }
static void gear_down(A380XHeadShakeIn *in, double t) { for (int i = 0; i < HS_WHEELS; ++i) in->gear[i] = hs_clamp((t - 1. - i * 0.4) / 8., 0., 1.); }
static void gear_up(A380XHeadShakeIn *in, double t) { gear_down(in, t); for (int i = 0; i < HS_WHEELS; ++i) in->gear[i] = 1. - in->gear[i]; }
static void trembling_gear(A380XHeadShakeIn *in, double t) { amount = 1.; rough_air(in, t); in->accel[0] = in->accel[2]; }
static void stop(A380XHeadShakeIn *in, double t)                                 /* from 20 m/s with 2 m/s^2, from the first second to the eleventh */
{
    in->ground_speed = hs_clamp(20. - 2. * (t - 1.), 0., 20.); in->cas_kt = in->ground_speed * 1.944; in->accel[0] = t > 1. && in->ground_speed > 0. ? -2. : 0.;
}

static void test_ground(void)
{
    static const struct { double kt; int concrete; double x, y, pitch, roll; } rows[] = {
        {5., 1, 0.20, 0.45, 0.015, 0.009}, {10., 1, 0.29, 0.75, 0.023, 0.013}, {20., 1, 0.41, 1.03, 0.033, 0.019},
        {60., 1, 0.69, 1.42, 0.049, 0.033}, {140., 1, 1.10, 2.24, 0.073, 0.051}, {10., 0, 0.30, 0.63, 0.019, 0.013},
        {20., 0, 0.43, 0.86, 0.029, 0.019}, {60., 0, 0.70, 1.51, 0.048, 0.032}, {140., 0, 1.11, 2.31, 0.070, 0.050}};
    A380XHeadShakeIn in;
    Moves r;
    for (int i = 0; i < (int)(sizeof rows / sizeof *rows); ++i) {
        in = rolling(rows[i].kt); in.concrete = rows[i].concrete;
        r = moves(in, NULL, 2., 240., 30.);
        NEAR(r.rms[X], rows[i].x); NEAR(r.rms[Y], rows[i].y); NEAR(r.rms[PITCH], rows[i].pitch); NEAR(r.rms[ROLL], rows[i].roll);
        CHECK(inside(r) && fabs(r.peak[Y]) < 12. && r.peak[Z] == 0.);
    }
    in = rolling(10.); in.rough = 1;
    r = moves(in, NULL, 2., 240., 30.); NEAR(r.rms[Y], 2.14); NEAR(r.rms[X], 1.06);
    in = rolling(80.); for (int i = 0; i < 4; ++i) in.n1[i] = 0.95;
    r = moves(in, NULL, 2., 240., 30.); NEAR(r.rms[Y], 1.71);
    in = rolling(117.); in.speedbrake = 1.; for (int i = 0; i < 4; ++i) in.n1[i] = 0.75, in.reverser[i] = i == 1 || i == 2;
    r = moves(in, NULL, 2., 240., 30.); NEAR(r.rms[Y], 2.04);
    /* parked: nothing at all, though X-Plane's gear trembles and the engines run */
    CHECK(still(moves(rolling(0.), NULL, 0., 60., 30.)));
    CHECK(still(moves(rolling(0.), trembling_gear, 0., 60., 30.)));

    /* braking: forward and down; a steady one washes out */
    amount = 1.; r = moves(rolling(97.), brake, 0., 8., 30.); NEAR(r.peak[Z], -5.2);
    amount = 2.; r = moves(rolling(97.), brake, 0., 8., 30.); NEAR(r.peak[Z], -9.8); NEAR(moves(in_air(140.), brake, 0., 8., 30.).peak[PITCH], -0.27);
    amount = 3.; r = moves(rolling(97.), brake, 0., 8., 30.); NEAR(r.peak[Z], -13.4); NEAR(moves(in_air(140.), brake, 0., 8., 30.).peak[PITCH], -0.36);
    r = moves(rolling(97.), brake, 25., 1., 30.); CHECK(fabs(r.peak[Z]) < 0.1);
    in = rolling(97.); in.sim_g_camera = 1; amount = 2.;                          /* X-Plane does its part */
    NEAR(moves(in, brake, 0., 8., 30.).peak[Z], -4.9);
    /* and the other ways: thrust presses the head back and up, a turn to the right leaves it on the left */
    amount = -2.; r = moves(in_air(140.), brake, 0., 8., 30.); CHECK(r.peak[Z] > 8. && r.peak[PITCH] > 0.2);
    in = in_air(140.); in.accel[0] = in.accel[1] = in.accel[2] = 2.;
    CHECK(still(moves(in, NULL, 0., 60., 30.)));                                  /* no jolt from what goes on at the start */
}
static void sideways(A380XHeadShakeIn *in, double t) { in->accel[1] = t < 2. ? 0. : 1.; }
static void upwards(A380XHeadShakeIn *in, double t) { in->accel[2] = t < 2. ? 0. : 1.; }
static void test_directions(void)
{
    Moves r = moves(in_air(250.), sideways, 1.9, 1., 60.);
    CHECK(r.peak[X] < -3.5 && r.peak[ROLL] < -0.12 && r.peak[Z] == 0.);
    r = moves(in_air(250.), upwards, 1.9, 1., 60.);
    CHECK(r.peak[Y] < -2.5 && r.peak[PITCH] < -0.08 && r.peak[Z] == 0.);
}

/* The mean of 32 landings: each has its own bumps, about 1 mm of them. */
static void landings(Act *act, double fpm, double skip, double seconds, double fps, double *mm, double *deg)
{
    amount = fpm; *mm = *deg = 0.;
    for (chance = 1; chance <= 32; ++chance) {
        Moves r = moves(in_air(140.), act, skip, seconds, fps);
        CHECK(inside(r)); *mm += r.low[Y] / 32.; *deg += r.low[PITCH] / 32.;
    }
    chance = 1;
}
static void test_landing(void)
{
    static const double fpm[5] = {60., 150., 300., 500., 900.}, want_mm[5] = {-3.6, -6.6, -11.8, -18.8, -22.0}, want_deg[5] = {-0.11, -0.23, -0.47, -0.78, -0.93};
    Moves r;
    A380XHeadShake s;
    A380XHeadShakeIn in = in_air(140.);
    double mm, deg, one_mm, one_deg, quiet;
    for (int i = 0; i < 5; ++i) { landings(land, fpm[i], 1.9, 4., 60., &mm, &deg); NEAR(mm, want_mm[i]); NEAR(deg, want_deg[i]); }
    /* X-Plane may set all trucks down in one frame: that is one jolt */
    landings(all_at_once, 300., 1.9, 1., 60., &mm, &deg); landings(one_truck, 300., 1.9, 1., 60., &one_mm, &one_deg);
    CHECK(fabs(mm - one_mm) < 0.03 * fabs(one_mm) && fabs(deg - one_deg) < 0.03 * fabs(one_deg));
    landings(nose_wheel, 100., 6.9, 1., 60., &mm, &deg); NEAR(mm, -11.8); NEAR(deg, -0.57);
    /* the aircraft is put on the runway at loading: no touchdown. A hop of half a second is none either, a longer one is. */
    amount = 400.; quiet = fabs(moves(rolling(136.), NULL, 0., 20., 60.).peak[Y]);
    for (int hop = 0; hop < 2; ++hop) {
        a380x_head_shake_reset(&s); amount = 400.;
        in = rolling(136.); in.sink[0] = 2.;
        move_on(&s, &in, NULL, 0., 5., 60., 1., &r); CHECK(fabs(r.peak[Y]) <= quiet);
        for (int i = 0; i < HS_WHEELS; ++i) in.on_ground[i] = 0;
        move_on(&s, &in, NULL, 0., hop ? 1.2 : 0.5, 60., 1., &r);
        for (int i = 0; i < HS_WHEELS; ++i) in.on_ground[i] = 1;
        move_on(&s, &in, NULL, 0., 1., 60., 1., &r); CHECK(hop ? r.peak[Y] < -12. : fabs(r.peak[Y]) <= quiet);
    }
}

static void test_flight(void)
{
    A380XHeadShakeIn in;
    Moves r;
    CHECK(still(moves(in_air(250.), NULL, 0., 60., 30.)));                        /* smooth cruise */
    in = in_air(250.); in.mach = 0.85; for (int i = 0; i < 4; ++i) in.n1[i] = 0.95;
    CHECK(still(moves(in, NULL, 0., 60., 30.)));                                  /* the A380's engines are not felt */
    amount = 1.; CHECK(still(moves(in_air(250.), calm_air, 0., 60., 30.)));       /* X-Plane's calm air */
    amount = 0.2; r = moves(in_air(250.), rough_air, 5., 240., 30.); CHECK(r.rms[Y] > 0.10 && r.rms[Y] < 0.27);      /* the design had no quiet threshold */
    amount = 0.5; r = moves(in_air(250.), rough_air, 5., 240., 30.); CHECK(r.rms[Y] > 0.35 && r.rms[Y] < 0.60);
    amount = 1.5; r = moves(in_air(250.), rough_air, 5., 240., 30.); NEAR(r.rms[Y], 1.83); NEAR(r.rms[ROLL], 0.035);
    amount = 3.; r = moves(in_air(250.), rough_air, 5., 240., 30.); NEAR(r.rms[Y], 3.69); CHECK(inside(r));
    in = in_air(130.); in.stall = 1.; r = moves(in, NULL, 2., 240., 30.); NEAR(r.rms[Y], 2.5); NEAR(r.rms[PITCH], 0.09);
    in.stall = 0.5; r = moves(in, NULL, 2., 240., 30.); NEAR(r.rms[Y], 1.25);
    in = in_air(300.); in.mach = 0.94; r = moves(in, NULL, 2., 240., 30.); NEAR(r.rms[Y], 1.5);
    in.mach = 0.9; CHECK(still(moves(in, NULL, 0., 60., 30.)));
    in = in_air(300.); in.speedbrake = 1.; r = moves(in, NULL, 2., 240., 30.); NEAR(r.rms[Y], 0.95); NEAR(r.rms[X], 0.61);
    in.cas_kt = 100.; CHECK(still(moves(in, NULL, 0., 60., 30.)));
    in = in_air(170.); in.flaps = 1.; for (int i = 0; i < HS_WHEELS; ++i) in.gear[i] = 1.;
    r = moves(in, NULL, 2., 240., 30.); NEAR(r.rms[Y], 0.45);
    r = moves(in_air(200.), gear_down, 0., 14., 30.); NEAR(r.peak[Y], 3.0);
    CHECK(fabs(moves(in_air(200.), gear_up, 0., 14., 30.).peak[Y]) < r.peak[Y]);
}

/* A kick swings its mode to the height asked for, a noise has the size asked for; joints come every 7.5 m, bumps every 12 to 72 m. */
static void test_parts(void)
{
    A380XHeadShake s;
    A380XHeadShakeIn in = rolling(10.);
    double out[6];
    for (int mode = 0; mode < HS_MODES; ++mode) {
        double peak = 0., sum = 0.;
        a380x_head_shake_reset(&s); hs_kick(&s, mode, 1.6);
        for (int i = 0; i < 400; ++i) { hs_mode(&s, mode, 0., 0., 0.005); peak = fmax(peak, s.m[mode].x); }
        CHECK(fabs(peak - 1.6) < 0.16);
        a380x_head_shake_reset(&s);
        for (int i = 0; i < 400000; ++i) { hs_mode(&s, mode, 0., 1., 0.005); sum += s.m[mode].x * s.m[mode].x; }
        NEAR(sqrt(sum / 400000.), 1.);
    }
    for (int concrete = 0; concrete < 2; ++concrete) {
        int joints = 0, since = 0;
        double way = 0., last = 0., heave[90] = {0}, nod[90] = {0}, mm = 0., deg = 0.;       /* what follows a joint, the mean of all */
        in.concrete = concrete; in.ground_speed = 5.;
        a380x_head_shake_reset(&s);
        for (int i = 0; i < 7200; ++i) {
            double before = s.travelled;
            a380x_head_shake_update(&s, &in, 1., 1. / 60., out);
            way += 5. / 60.;
            if (s.travelled < before) since = 0;
            if (since < 90) heave[since] += s.m[HS_HEAVE].x, nod[since] += s.m[HS_NOD].x;
            ++since;
            if (s.travelled >= before) continue;
            if (joints++) CHECK(concrete ? fabs(way - last - 7.5) < 0.1 : way - last > 11.9 && way - last < 72.1);
            last = way;
        }
        CHECK(concrete ? joints == 79 || joints == 80 : joints > 10 && joints < 35);
        for (int i = 0; i < 90; ++i) mm = fmax(mm, heave[i] / (joints + 1)), deg = fmax(deg, nod[i] / (joints + 1));
        if (concrete) { NEAR(mm, 1.6); NEAR(deg, 0.05); }
    }
}

static void test_levels_and_frame_rates(void)
{
    static const double fps[] = {5., 12., 15., 20., 25., 30., 60., 120.};
    A380XHeadShakeIn in = rolling(140.), wild;
    A380XHeadShake a, b, c;
    Moves r;
    double low[6], normal[6], high[6], mm, deg;
    int same = 1;
    a380x_head_shake_reset(&a); b = c = a;
    for (int k = 0; k < 3000; ++k) {
        a380x_head_shake_update(&a, &in, 0.5, 1. / 30., low); a380x_head_shake_update(&b, &in, 1., 1. / 30., normal); a380x_head_shake_update(&c, &in, 1.7, 1. / 30., high);
        for (int i = 0; i < 6; ++i) same &= fabs(low[i] - 0.5 * normal[i]) < 1e-12 && fabs(high[i] - 1.7 * normal[i]) < 1e-12;
    }
    CHECK(same);
    for (int i = 0; i < (int)(sizeof fps / sizeof *fps); ++i) {
        r = moves(rolling(60.), NULL, 2., 480., fps[i]); CHECK(inside(r));
        if (fps[i] > 12.) NEAR(r.rms[Y], 1.48); else CHECK(r.rms[Y] > 1.1 && r.rms[Y] < 1.6);
        in = in_air(300.); in.speedbrake = 1.; r = moves(in, NULL, 2., 240., fps[i]);
        if (fps[i] >= 25.) NEAR(r.rms[Y], 1.0); else if (fps[i] <= 12.) CHECK(still(r)); else CHECK(r.rms[Y] < 1.15);   /* too fast for the frame rate: fades out */
        landings(land, 300., 1.9, 4., fps[i], &mm, &deg); if (fps[i] > 5.) NEAR(mm, -11.0); else CHECK(mm < -7. && mm > -12.);
    }
    /* whatever comes in, at whatever frame rate: inside the limits, and still again when it is over */
    for (int i = 0; i < (int)(sizeof fps / sizeof *fps); ++i) {
        a380x_head_shake_reset(&a); in = rolling(300.); in.rough = 1; in.stall = in.speedbrake = in.flaps = 1.;
        for (int k = 0; k < 2000; ++k) {
            for (int j = 0; j < 3; ++j) in.accel[j] = k & 4 ? 1e9 : -1e9;
            for (int j = 0; j < HS_WHEELS; ++j) in.on_ground[j] = k / 40 & 1, in.gear[j] = k / 9 & 1;
            in.sink[0] = in.sink[1] = 50.; in.mach = 3.;
            move_on(&a, &in, NULL, 0., 1. / fps[i], fps[i], 1.7, &r); if (!inside(r)) { CHECK(!"inside the limits"); break; }
        }
        wild = in_air(250.);
        move_on(&a, &wild, NULL, 0., 60., fps[i], 1., &r); move_on(&a, &wild, NULL, 0., 1., fps[i], 1., &r); CHECK(still(r));
    }
    /* a stutter of two seconds is no longer than a tenth */
    a380x_head_shake_reset(&a); in = rolling(140.); move_on(&a, &in, NULL, 0., 2., 30., 1., &r); b = a;
    a380x_head_shake_update(&a, &in, 1., 2., low); a380x_head_shake_update(&b, &in, 1., 0.1, normal);
    CHECK(!memcmp(low, normal, sizeof low));
}

static void test_rest(void)
{
    A380XHeadShake s;
    A380XHeadShakeIn in = rolling(39.);
    Moves r;
    double t = 0.;
    a380x_head_shake_reset(&s);
    move_on(&s, &in, stop, 0., 12., 30., 1., &r); CHECK(r.peak[Z] < -8. && in.ground_speed == 0.);
    for (; t < 60.; t += 1.) { move_on(&s, &in, NULL, 0., 1., 30., 1., &r); if (still(r)) break; }
    CHECK(t < 25.);                                                               /* the aircraft stands: exactly 0 */
    a380x_head_shake_reset(&s); in = in_air(300.); in.speedbrake = 1.; move_on(&s, &in, NULL, 0., 10., 30., 1., &r); CHECK(!still(r));
    in.speedbrake = 0.; move_on(&s, &in, NULL, 0., 5., 30., 1., &r); move_on(&s, &in, NULL, 0., 1., 30., 1., &r); CHECK(still(r));
}

/* What is not a number counts as nothing, whichever it is; the head goes on from there as if it had never been. */
static void test_bad_numbers(void)
{
    static const double odd[3] = {NAN, INFINITY, -INFINITY}, half[4] = {45., 0., 45., 0.}, over[2] = {60., 60.};
    A380XHeadShakeIn in;
    A380XHeadShake s;
    const size_t doubles[] = {offsetof(A380XHeadShakeIn, accel), 3, offsetof(A380XHeadShakeIn, ground_speed), 1, offsetof(A380XHeadShakeIn, cas_kt), 1,
        offsetof(A380XHeadShakeIn, mach), 1, offsetof(A380XHeadShakeIn, sink), 2, offsetof(A380XHeadShakeIn, gear), HS_WHEELS, offsetof(A380XHeadShakeIn, speedbrake), 1,
        offsetof(A380XHeadShakeIn, flaps), 1, offsetof(A380XHeadShakeIn, stall), 1, offsetof(A380XHeadShakeIn, n1), 4, offsetof(A380XHeadShakeIn, reverser), 4};
    double out[6], before[6];
    Moves r;
    int all = 0;
    for (size_t f = 0; f < sizeof doubles / sizeof *doubles; f += 2) for (size_t k = 0; k < doubles[f + 1]; ++k, ++all) for (int o = 0; o < 3; ++o) {
        double *field;
        a380x_head_shake_reset(&s); in = in_air(250.); for (int i = 0; i < HS_WHEELS; ++i) in.gear[i] = 1.;
        CHECK(a380x_head_shake_update(&s, &in, 1., 1. / 30., out) == 0);
        field = (double *)(void *)((char *)&in + doubles[f]) + k;
        *field = odd[o]; CHECK(a380x_head_shake_update(&s, &in, 1., 1. / 30., out) == 1);
        move_on(&s, &in, NULL, 0., 3., 30., 1., &r); CHECK(inside(r) && fabs(r.peak[Y]) < 4.);      /* the gear's drag at 250 kt */
        in = in_air(250.); for (int i = 0; i < HS_WHEELS; ++i) in.gear[i] = 0.;
        move_on(&s, &in, NULL, 0., 30., 30., 1., &r); move_on(&s, &in, NULL, 0., 1., 30., 1., &r); CHECK(inside(r) && still(r));
    }
    CHECK(all == 24);
    /* the acceleration is lost in the middle of the braking: the head comes back */
    a380x_head_shake_reset(&s); in = in_air(140.); amount = 3.; move_on(&s, &in, brake, 0., 3., 30., 1., &r); CHECK(r.end[Z] < -8.);
    for (int i = 0; i < 3; ++i) in.accel[i] = NAN;
    move_on(&s, &in, NULL, 0., 30., 30., 1., &r); move_on(&s, &in, NULL, 0., 1., 30., 1., &r); CHECK(still(r));
    /* no time passes: nothing moves */
    in = rolling(140.); a380x_head_shake_reset(&s); move_on(&s, &in, NULL, 0., 2., 30., 1., &r); a380x_head_shake_update(&s, &in, 1., 1. / 30., before);
    a380x_head_shake_update(&s, &in, 1., 0., out); CHECK(!memcmp(before, out, sizeof out));
    a380x_head_shake_update(&s, &in, 1., -1., out); CHECK(!memcmp(before, out, sizeof out));
    a380x_head_shake_update(&s, &in, 1., NAN, out); CHECK(!memcmp(before, out, sizeof out));
    /* a model nobody has reset */
    memset(&s, 0, sizeof s); move_on(&s, &in, NULL, 0., 2., 30., 1., &r); CHECK(inside(r) && !still(r));

    CHECK(a380x_head_stall(10., 10., 14.) == 0. && a380x_head_stall(12., 10., 14.) == 0.5 && a380x_head_stall(20., 10., 14.) == 1. && a380x_head_stall(5., 10., 14.) == 0.);
    CHECK(a380x_head_stall(12., 0., 0.) == 0. && a380x_head_stall(12., 14., 10.) == 0. && a380x_head_stall(12., NAN, 14.) == 0.);
    CHECK(a380x_head_spoilers(half, 4) == 0.5 && a380x_head_spoilers(over, 2) == 1. && a380x_head_spoilers(over, 0) == 0.);
}

/* ---- The offset on the head ----
 * X-Plane's side: the head as float, as the datarefs have it */
static const float home[6] = {-0.5304f, 2.34696f, -27.12964f, -1.9f, -3.9f, 0.f};
static float head[6];
static A380XHeadMount m;
static int writes, calm;                                                          /* calm: nothing shakes */
static double now;
static const double dt = 1. / 30.;

static void begin(void) { memset(&m, 0, sizeof m); memcpy(head, home, sizeof head); writes = calm = 0; now = 0.; }
static void put(const double w[6]) { ++writes; for (int i = 0; i < 6; ++i) if (i != HEADING) head[i] = (float)w[i]; }
static void look(double h[6]) { for (int i = 0; i < 6; ++i) h[i] = head[i]; }
static int frame(void)
{
    double h[6], o[6] = {0}, w[6];
    int way;
    if (!calm) { o[X] = 0.004 * sin(9. * now); o[Y] = 0.010 * sin(19. * now) + 0.003; o[Z] = -0.012; o[PITCH] = 0.4 * sin(14. * now); o[ROLL] = 0.2 * sin(8. * now); }
    look(h);
    way = a380x_head_mount(&m, h, o, dt, w);
    if (way == HS_SHAKE) put(w);
    now += dt;
    return way;
}
static int frames(int n) { int way = HS_REST; while (n-- > 0) way = frame(); return way; }
static void take_off_the_head(void) { double h[6], w[6]; look(h); if (a380x_head_release(&m, h, w)) put(w); }
static double wrong(const float want[6])                                          /* mm; 0.01 deg counts as 0.1 mm */
{
    double e = 0.;
    for (int i = 0; i < 6; ++i) e = fmax(e, fabs((double)head[i] - (double)want[i]) * (i < HEADING ? 1000. : 10.));
    return e;
}

static void test_alone(void)
{
    double worst = 0.;
    float last;
    begin(); CHECK(frame() == HS_WAIT && frame() == HS_WAIT && !writes);           /* somebody may just be moving it */
    frames(2000000); CHECK(writes > 1999900 && wrong(home) > 1.);
    take_off_the_head(); CHECK(wrong(home) == 0.);                                 /* 18 hours: not a hair */
    begin(); frames(100); calm = 1; writes = 0;
    CHECK(frames(60) == HS_REST && wrong(home) == 0.); CHECK(writes > 0 && writes < 50);      /* fades, once more to the pilot's place, ... */
    writes = 0; CHECK(frames(3000) == HS_REST && !writes);                         /* ... then nothing is written */
    calm = 0; CHECK(frames(1) == HS_SHAKE);
    begin(); calm = 1; CHECK(frames(300) == HS_REST && !writes);                   /* parked from the start */
    head[HEADING] += 40.f; CHECK(frames(1) == HS_REST && !writes);
    /* no jump, neither at the start nor when it goes on */
    begin();
    last = head[Y];
    for (int i = 0; i < 300; ++i) {
        if (i == 150) { head[Y] += 0.05f; last = head[Y]; }
        frame(); worst = fmax(worst, fabs(head[Y] - last) * 1000.); last = head[Y];
    }
    CHECK(worst < 7.);
}

static void test_pilot_moves(void)
{
    float want[6];
    double worst = 0.;
    begin(); memcpy(want, home, sizeof want);
    for (int k = 0; k < 200; ++k) {                                               /* pans with the mouse: what is added to the head */
        for (int i = 0; i < 20; ++i) {
            float d = k & 1 ? -0.6f : 0.6f;
            head[HEADING] += d; want[HEADING] += d; head[PITCH] += d * 0.3f; want[PITCH] += d * 0.3f; head[X] += d * 0.002f; want[X] += d * 0.002f;
            writes = 0; CHECK(frame() == HS_WAIT && !writes);                      /* never while he moves */
        }
        CHECK(frames(40) == HS_SHAKE);
    }
    take_off_the_head(); CHECK(wrong(want) < 0.02);
    for (int handler = 0; handler < 2; ++handler) {                               /* quick looks: X-Plane goes to a stored place */
        static const float there[6] = {0.1f, 2.2f, -26.9f, 20.f, -30.f, 0.f};
        begin(); worst = 0.;
        for (int k = 0; k < 200; ++k) {
            const float *to = k & 1 ? home : there;
            float from[6], keep[6];
            A380XHeadMount kept;
            if (handler) take_off_the_head();
            memcpy(from, head, sizeof from);
            for (int i = 1; i <= 10; ++i) { for (int j = 0; j < 6; ++j) head[j] = i < 10 ? from[j] + (to[j] - from[j]) * (float)i / 10.f : to[j]; frame(); }
            CHECK(frames(60) == HS_SHAKE);
            memcpy(keep, head, sizeof keep); kept = m;
            take_off_the_head(); worst = fmax(worst, wrong(to));
            memcpy(head, keep, sizeof head); m = kept;
        }
        if (handler) CHECK(worst < 0.001); else CHECK(worst > 5.);                /* this is what the handlers are for */
    }
    begin(); memcpy(want, home, sizeof want); frames(100);                        /* a pan while X-Plane is paused: nobody calls us */
    head[HEADING] += 15.f; want[HEADING] += 15.f; head[Y] += 0.1f; want[Y] += 0.1f;
    CHECK(frames(100) == HS_SHAKE); take_off_the_head(); CHECK(wrong(want) < 0.001);
    /* taken off in the middle of a pan: his movement stays */
    begin(); frames(100); memcpy(want, home, sizeof want); head[PITCH] += 5.f; want[PITCH] += 5.f; take_off_the_head(); CHECK(wrong(want) < 0.001);
}

static void test_others(void)
{
    double pitch = 0., z = 0.;
    float at[6];
    int moved;
    begin();                                                                       /* a head tracker: its own place in every frame */
    for (int i = 0; i < 3000; ++i) {
        const double p[6] = {-0.53 + 0.05 * sin(1.3 * now), 2.35 + 0.02 * sin(0.9 * now), -27.13 + 0.03 * sin(0.7 * now), 25. * sin(0.8 * now), 8. * sin(0.6 * now), 0.};
        for (int j = 0; j < 6; ++j) head[j] = at[j] = (float)p[j];
        frame(); if (wrong(at) != 0.) { CHECK(!"the tracker's place"); break; }
    }
    CHECK(!writes);
    begin();                                                                       /* HeadShake: takes its last offset off, adds the next */
    for (int i = 0; i < 30000; ++i) {
        double p = 0.3 * sin(11. * now), q = 0.006 * sin(5. * now);
        head[PITCH] = (float)(head[PITCH] - pitch + p); head[Z] = (float)(head[Z] - z + q); pitch = p; z = q; frame();
    }
    head[PITCH] -= (float)pitch; head[Z] -= (float)z; CHECK(!writes && wrong(home) < 0.02);
    take_off_the_head(); CHECK(!writes);
    begin(); moved = 0;                                                           /* a camera plugin that holds its own fixed place: we try less and less */
    for (int i = 0; i < 18000; ++i) { memcpy(head, home, sizeof head); if (frame() == HS_SHAKE) ++moved; if (i == 9000) moved = 0; }
    CHECK(writes < 30 && moved <= 12);
    CHECK(m.wait == hs_still_max_s);
    CHECK(frames(1000) == HS_SHAKE);                                              /* it has gone: in half a minute we are back ... */
    head[HEADING] += 5.f; CHECK(frame() == HS_WAIT && m.wait == hs_still_s); CHECK(frames(8) == HS_SHAKE);     /* ... and as quick as before */
}

/* Another view for a while, a new flight, bad numbers */
static void test_away(void)
{
    double h[6], o[6] = {0}, w[6] = {0};
    float want[6], before;
    begin(); frames(100); a380x_head_away(&m); writes = 0;                        /* back, and the head is where it was: go on from there */
    CHECK(frame() == HS_WAIT && !writes); CHECK(frames(100) == HS_SHAKE); take_off_the_head(); CHECK(wrong(home) == 0.);
    begin(); frames(100); a380x_head_away(&m); frames(100); memcpy(want, home, sizeof want); head[PITCH] += 5.f; want[PITCH] += 5.f;      /* ... and a pan after that is a pan */
    frames(100); take_off_the_head(); CHECK(wrong(want) < 0.001);
    begin(); frames(100); a380x_head_away(&m);                                    /* it was put somewhere: that place, our offset is not in it */
    memcpy(want, home, sizeof want); want[X] = 0.5f; want[HEADING] = 90.f; memcpy(head, want, sizeof head);
    CHECK(frames(100) == HS_SHAKE); take_off_the_head(); CHECK(wrong(want) == 0.);
    begin(); frames(100); a380x_head_away(&m); memcpy(head, want, sizeof head); writes = 0; take_off_the_head(); CHECK(!writes && wrong(want) == 0. && !a380x_head_on(&m));
    begin(); frames(100); a380x_head_away(&m); take_off_the_head(); CHECK(wrong(home) == 0. && !a380x_head_on(&m));
    for (int put = 0; put < 2; ++put) {                                           /* paused: he pans, looks from outside, comes back (to a stored place), pans */
        begin(); frames(100); memcpy(want, home, sizeof want); head[PITCH] -= 3.f; want[PITCH] -= 3.f; look(h); a380x_head_look(&m, h);
        a380x_head_away(&m); look(h); h[X] = NAN; a380x_head_look(&m, h); CHECK(m.away);
        if (put) { want[X] = 0.5f; want[PITCH] = -20.f; memcpy(head, want, sizeof head); }
        look(h); a380x_head_look(&m, h); CHECK(!m.away && a380x_head_on(&m) == !put);
        head[PITCH] += 5.f; want[PITCH] += 5.f; CHECK(frames(100) == HS_SHAKE); take_off_the_head(); CHECK(wrong(want) < 0.001);
    }
    begin(); writes = 0; take_off_the_head(); CHECK(!writes);                     /* nothing on it, nothing to do */
    /* the model begins anew: no jump from the offset that was on the head */
    begin(); frames(100); before = head[Z]; a380x_head_hold(&m); writes = 0; frame(); CHECK(!writes);
    calm = 1; frames(4); CHECK(writes == 1 && fabs(head[Z] - before) < 0.0025); frames(100); CHECK(wrong(home) == 0.);
    for (int i = 0; i < 6; ++i) {
        begin(); frames(100); writes = 0; look(h); h[i] = NAN;
        CHECK(a380x_head_mount(&m, h, o, dt, w) == HS_WAIT && !a380x_head_release(&m, h, w));
        look(h); o[i] = NAN; CHECK(a380x_head_mount(&m, h, o, dt, w) == HS_WAIT); o[i] = 0.;
        CHECK(a380x_head_on(&m)); frames(100); take_off_the_head(); CHECK(wrong(home) == 0.);
    }
}

int main(void)
{
    test_ground(); test_directions(); test_landing(); test_flight(); test_parts(); test_levels_and_frame_rates(); test_rest(); test_bad_numbers();
    test_alone(); test_pilot_moves(); test_others(); test_away();
    printf("head shake: amounts, frame rates, bad numbers, rest, and nobody is fought: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
