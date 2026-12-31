/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_engine_looks.h: at every fan speed and picture rate the fan is seen to turn the right way, no flicker between two veils or
 * marks at a steady speed, start and run-down pass all steps in order and no blade or mark jumps, also with uneven pictures, wind from
 * behind, broken numbers; mist and start vapour. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "a380x_engine_looks.h"

static int checks;
#define CHECK(c) do { ++checks; assert(c); } while (0)

static float moved(float from, float to) { return remainderf(to - from, 360.f); }

/* How well the eye follows something that flickers so many times a second (temporal contrast sensitivity after Watson 1986) */
static double eye(double hz)
{
    double w = 2. * M_PI * hz * 0.00494, a = pow(1. + w * w, -4.5), b = pow(1. + 1.33 * 1.33 * w * w, -5.), turn = 10. * atan(1.33 * w) - 9. * atan(w);
    return sqrt(a * a + b * b - 2. * a * b * cos(turn));
}

/* Which way a fan seems to turn that is shown <step> degrees further in each picture: movement forwards over movement backwards. The lines
 * of the blades repeat once, twice, three and four times in a blade pitch, as strong as measured on pictures of the real fan. */
static double seen_forwards(double step, double pictures)
{
    static const double lines[4] = {1., .5, .33, .2};
    double way[2] = {0., 0.};
    for (int k = 0; k < 4; ++k) for (int n = -5; n <= 5; ++n) {
        double hz = pictures * ((k + 1) * step * A380X_LOOK_BLADES / 360. + n), x = M_PI * hz / pictures;
        if (fabs(x) > 1e-9) way[hz > 0.] += pow(lines[k] * eye(fabs(hz)) * sin(x) / x, 2.);
    }
    return way[1] / way[0];
}

/* a start (or a run-down) in uneven pictures: neither blades nor mark may jump, stop or turn back, and the mark keeps its true speed */
static void ride(A380XFanLook *f, float from, float to, float seconds, float rate)
{
    for (float t = 0.f; t < seconds; ) {
        A380XFanLook was = *f;
        float dt = (0.7f + 0.6f * (float)rand() / (float)RAND_MAX) / rate, rpm = to + (from - to) * expf(-4.f * t / seconds), step = rpm * 6.f * dt;
        t += dt;
        a380x_fan_look_update(f, rpm, A380X_LOOK_BLADE_STEP, A380X_LOOK_MARK_STEP, dt);
        float blade = remainderf(f->blade_deg - was.blade_deg, 360.f / A380X_LOOK_BLADES), mark = moved(was.mark_deg, f->mark_deg);
        CHECK(fabsf(blade - fminf(step, A380X_LOOK_BLADE_STEP)) < 0.01f);
        CHECK(mark > 0.69f * fminf(step, A380X_LOOK_MARK_STEP) - 0.01f && mark < 1.31f * fminf(step, A380X_LOOK_MARK_STEP) + 0.01f);
        CHECK(f->level || f->mark_deg == f->blade_deg);
    }
}

int main(void)
{
    /* steady speeds, 5 to 144 pictures a second */
    static const float rates[] = {5.f, 11.f, 20.f, 24.f, 30.f, 45.f, 60.f, 144.f};
    for (float rpm = -90.f; rpm <= 2930.f; rpm += rpm < 200.f ? 1.f : 7.f) for (int r = 0; r < 8; ++r) {
        A380XFanLook f = {0};
        float dt = 1.f / rates[r];
        for (int k = 0; k < 6 + (int)(1.5f / dt); ++k) a380x_fan_look_update(&f, rpm * (1.f + 0.01f * (float)(k % 3 - 1)), A380X_LOOK_BLADE_STEP, A380X_LOOK_MARK_STEP, dt);
        int blur = f.blur, level = f.level;
        for (int k = 0; k < 60; ++k) {
            A380XFanLook was = f;
            a380x_fan_look_update(&f, rpm * (1.f + 0.01f * (float)(k % 3 - 1)), A380X_LOOK_BLADE_STEP, A380X_LOOK_MARK_STEP, dt);         /* N1 trembles by 1 % */
            float blade = moved(was.blade_deg, f.blade_deg), mark = moved(was.mark_deg, f.mark_deg);
            CHECK(rpm == 0.f || (blade * rpm > 0.f && mark * rpm > 0.f));
            CHECK(fabsf(blade) < 3.75f && fabsf(mark) < 60.f);                                /* a quarter of 15, half of 360 / 3 */
            if (rates[r] >= 20.f && fabsf(rpm) > 2.f && f.blur < A380X_LOOK_DISC) CHECK(seen_forwards(fabsf(blade), rates[r]) > 3.);
            CHECK(f.blur == blur && f.level == level);
            if (fabsf(rpm) * 6.f * dt < 2.9f) CHECK(fabsf(blade - rpm * 6.f * dt) < 0.2f);     /* slow: the true speed */
            if (fabsf(rpm) < 28.f && fabsf(rpm) * 6.f * dt < 2.9f) CHECK(f.blur == 0 && f.level == 0 && f.mark_deg == f.blade_deg);
            if (fabsf(rpm) > 152.f) CHECK(f.blur == A380X_LOOK_DISC);
            CHECK(f.blade_deg >= 0.f && f.blade_deg <= 360.f && f.mark_deg >= 0.f && f.mark_deg <= 360.f);
        }
    }
    /* a start and a run-down: every veil and every mark in turn, nothing twice */
    A380XFanLook f = {0};
    int steps = 0, marks = 0;
    for (float t = 0.f; t < 60.f; t += 1.f / 30.f) {
        A380XFanLook was = f;
        a380x_fan_look_update(&f, 2900.f * t / 60.f * t / 60.f, A380X_LOOK_BLADE_STEP, A380X_LOOK_MARK_STEP, 1.f / 30.f);
        CHECK(f.blur >= was.blur && f.level >= was.level && f.level - was.level <= 1);
        steps += f.blur != was.blur; marks += f.level != was.level;
    }
    CHECK(f.blur == 16 && f.level == 5 && steps == 16 && marks == 5);
    steps = marks = 0;
    for (float t = 0.f; t < 90.f; t += 1.f / 30.f) {
        A380XFanLook was = f;
        a380x_fan_look_update(&f, 2900.f * expf(-t / 14.f), A380X_LOOK_BLADE_STEP, A380X_LOOK_MARK_STEP, 1.f / 30.f);
        CHECK(f.blur <= was.blur && f.level <= was.level);
        CHECK(fabsf(moved(was.mark_deg, f.mark_deg)) < 60.f);                                 /* also when the sharp spinner comes back */
        steps += f.blur != was.blur; marks += f.level != was.level;
    }
    CHECK(f.blur == 0 && f.level == 0 && steps == 16 && marks == 5);
    /* whatever way the blades stood when they were hidden: start, run-down, start again before the fan stands, a hung start */
    for (float rate = 20.f; rate < 150.f; rate *= 1.13f) for (int phase = 0; phase < 24; ++phase) {
        A380XFanLook g = {0};
        ride(&g, 0.f, 580.f, 20.f + 0.1f * (float)phase, rate); ride(&g, 580.f, 0.f, 16.f, rate);
        ride(&g, 10.f, 110.f, 8.f, rate); ride(&g, 110.f, 2.f, 30.f, rate);
        CHECK(g.blur == 0 && g.level == 0);
    }
    /* broken numbers change nothing; a long pause between two pictures is no jump */
    f.blade_deg = f.mark_deg = 100.f;
    A380XFanLook was = f;
    a380x_fan_look_update(&f, NAN, A380X_LOOK_BLADE_STEP, A380X_LOOK_MARK_STEP, 0.03f); a380x_fan_look_update(&f, 500.f, A380X_LOOK_BLADE_STEP, A380X_LOOK_MARK_STEP, 0.f); a380x_fan_look_update(&f, 500.f, A380X_LOOK_BLADE_STEP, A380X_LOOK_MARK_STEP, NAN); a380x_fan_look_update(&f, INFINITY, A380X_LOOK_BLADE_STEP, A380X_LOOK_MARK_STEP, 0.03f);
    CHECK(f.blade_deg == was.blade_deg && f.blur == was.blur && f.level == was.level);
    a380x_fan_look_update(&f, 10.f, A380X_LOOK_BLADE_STEP, A380X_LOOK_MARK_STEP, 30.f);
    CHECK(fabsf(f.blade_deg - 100.f - A380X_LOOK_BLADE_STEP) < 0.01f);

    /* mist: take-off in damp air, fades with speed, never in dry air, at idle or with broken values */
    CHECK(a380x_intake_mist(97.f, 15.f, 100.f, 0.f) > 0.85f);
    CHECK(a380x_intake_mist(97.f, 15.f, 90.f, 20.f) > 0.6f);
    CHECK(a380x_intake_mist(97.f, 15.f, 75.f, 20.f) > 0.2f && a380x_intake_mist(97.f, 15.f, 75.f, 20.f) < 0.45f);
    CHECK(a380x_intake_mist(97.f, 15.f, 50.f, 0.f) == 0.f);
    CHECK(a380x_intake_mist(80.f, 15.f, 100.f, 0.f) > 0.1f && a380x_intake_mist(80.f, 15.f, 100.f, 0.f) < 0.35f);
    CHECK(a380x_intake_mist(60.f, 15.f, 100.f, 0.f) == 0.f && a380x_intake_mist(20.f, 15.f, 100.f, 0.f) == 0.f);
    CHECK(a380x_intake_mist(97.f, 15.f, 100.f, 85.f) > 0.3f && a380x_intake_mist(97.f, 15.f, 100.f, 85.f) < 0.6f && a380x_intake_mist(97.f, 15.f, 100.f, 145.f) == 0.f);
    CHECK(a380x_intake_mist(97.f, -10.f, 100.f, 0.f) < 0.4f && a380x_intake_mist(97.f, -10.f, 100.f, 0.f) > 0.f);
    CHECK(a380x_intake_mist(NAN, 15.f, 100.f, 0.f) == 0.f && a380x_intake_mist(97.f, 15.f, NAN, 0.f) == 0.f);
    for (float v = 0.f, last = 2.f; v < 200.f; v += 5.f) { float m = a380x_intake_mist(97.f, 25.f, 95.f, v); CHECK(m <= last && m >= 0.f && m <= 1.f); last = m; }

    /* start vapour */
    A380XStartVapour s = {0};
    CHECK(a380x_start_vapour(&s, 1, 20.f, 400.f, 5.f, 3.f, 0.03f) == 0.f);                         /* runs already */
    CHECK(a380x_start_vapour(&s, 0, 20.f, 400.f, 5.f, 3.f, 0.03f) == 0.f);
    float most = 0.f, until = 0.f;
    for (float t = 0.f; t < 20.f; t += 0.03f) {
        float v = a380x_start_vapour(&s, 1, 8.f, 20.f, 5.f, 3.f, 0.03f);
        CHECK(v >= 0.f && v <= 1.f);
        if (v > most) most = v;
        if (v > 0.f) until = t;
    }
    CHECK(most > 0.95f && until > 6.f && until < 10.f);
    CHECK(a380x_start_vapour(&s, 0, 8.f, 20.f, 5.f, 3.f, 0.03f) == 0.f);
    most = 0.f;
    for (int k = 0; k < 300; ++k) { float v = a380x_start_vapour(&s, 1, 8.f, 280.f, 30.f, 3.f, 0.03f); if (v > most) most = v; }     /* warm engine, warm day */
    CHECK(most > 0.02f && most < 0.10f);
    for (int k = 0; k < 6; ++k) {                       /* wind to the fuselage: full up to 3 m/s, none from 4.5; away from it any; a broken value: none */
        static const float inward[6] = {3.f, 3.75f, 4.5f, 30.f, -30.f, NAN}, want[6] = {1.f, 0.5f, 0.f, 0.f, 1.f, 0.f};
        a380x_start_vapour(&s, 0, 0.f, 20.f, 5.f, inward[k], 0.03f);
        most = 0.f;
        for (int j = 0; j < 60; ++j) { float v = a380x_start_vapour(&s, 1, 8.f, 20.f, 5.f, inward[k], 0.03f); if (v > most) most = v; }
        CHECK(want[k] > 0.f ? fabsf(most - want[k]) < 0.02f : most == 0.f);
    }
    /* never in the cabin: an inner engine is 14.9 m from the middle of the fuselage, which is 7.2 m wide. The puffs live 2.8 s and grow to
     * 5 m, their last tenth can no longer be seen. Carried along with the wind from the first moment on: */
    for (float w = 0.f; w < 40.f; w += 0.25f) {
        a380x_start_vapour(&s, 0, 0.f, 20.f, 5.f, w, 0.03f);
        a380x_start_vapour(&s, 1, 8.f, 20.f, 5.f, w, 0.03f);
        float v = a380x_start_vapour(&s, 1, 8.f, 20.f, 5.f, w, 1.f), nearest = 14.9f - w * 2.8f * 0.9f - 2.5f;
        CHECK(v < 0.6f || nearest > 3.55f);                                                      /* outside; */
        CHECK(v == 0.f || nearest > 1.6f);                                                       /* thin ones at most just behind the windows */
    }
    a380x_start_vapour(&s, 0, 20.f, 20.f, 5.f, 3.f, 0.03f);
    for (int k = 0; k < 100; ++k) CHECK(a380x_start_vapour(&s, 1, 22.f, 20.f, 5.f, 3.f, 0.03f) == 0.f);                              /* relight in flight, windmilling */
    printf("engine looks: all %d checks passed\n", checks);
    return 0;
}
