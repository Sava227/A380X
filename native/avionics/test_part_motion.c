/* SPDX-License-Identifier: GPL-3.0-or-later
 * The time step of the control laws (native/afs/a380x_motion.h): slow computers, faster time, pauses, new flights, a clock that has become coarse. */
#include <stdio.h>
#include <string.h>
#include "../afs/a380x_motion.h"

static int checks, failed;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; printf("line %d: %s\n", __LINE__, #x); } } while (0)
static int near_(double a, double b, double e) { return fabs(a - b) <= e; }

/* seconds of flight that the laws count, at so many frames a second and so many times the usual speed; late: X-Plane flies each frame with
 * the length of the one before */
static int late;
static double counted(A380XMotion *m, double *clock, double fps, double rate, double seconds, int *still)
{
    double sum = 0, wall = 0; int n = 0;
    while (wall < seconds) {
        const double dt = 1.0 / fps * (n++ & 1 ? 1.2 : 0.8); double out;
        if (!late) *clock += dt * rate;
        out = a380x_motion_dt(m, dt, (float)*clock, 1);
        if (late) *clock += dt * rate;
        *still += out <= 0.0; sum += out; wall += dt;
    }
    return sum;
}
int main(void)
{
    static const double fps[] = { 8, 10, 12, 14, 15, 16, 20, 30, 60, 120 }, rates[] = { 1, 2, 4, 8, 16 }, starts[] = { 5, 600, 20000, 60000 };
    unsigned f, r, s;
    A380XMotion m; double clock; int still;
    for (late = 0; late < 2; ++late) for (f = 0; f < sizeof fps / sizeof fps[0]; ++f) for (r = 0; r < sizeof rates / sizeof rates[0]; ++r) for (s = 0; s < sizeof starts / sizeof starts[0]; ++s) {
        const double most = 0.25 * fps[f];                     /* never more than a quarter of a second in one frame */
        if (fps[f] * starts[s] > 2.5e6) continue;              /* a float cannot count such short frames after such a long flight */
        double got;
        memset(&m, 0, sizeof m); clock = starts[s]; still = 0;
        (void)counted(&m, &clock, fps[f], rates[r], 6, &still);      /* the measured ratio settles */
        still = 0; got = counted(&m, &clock, fps[f], rates[r], 20, &still) / 20.0;
        if (still || !near_(got, fmin(rates[r], most), 0.20 * fmin(rates[r], most)))
            printf("%.0f frames a second, %.0f times faster, clock %.0f: %.2f s counted each second, still in %d frames\n", fps[f], rates[r], starts[s], got, still);
        CHECK(still == 0); CHECK(near_(got, fmin(rates[r], most), 0.20 * fmin(rates[r], most)));
    }
    late = 0;
    /* faster at once, from one frame to the next */
    memset(&m, 0, sizeof m); clock = 100; still = 0; (void)counted(&m, &clock, 12, 1, 3, &still); (void)counted(&m, &clock, 12, 16, 3, &still); (void)counted(&m, &clock, 12, 1, 3, &still);
    CHECK(still == 0);
    /* a pause: nothing; after it the first frame counts as usual */
    CHECK(a380x_motion_dt(&m, 0.05, clock, 0) == 0.0 && a380x_motion_dt(&m, 0.05, clock, 0) == 0.0 && near_(a380x_motion_dt(&m, 0.05, clock, 1), 0.05, 1e-9));
    /* X-Plane slows the world down below 20 frames a second */
    CHECK(near_(a380x_motion_dt(&m, 0.10, clock + 0.05, 1), 0.05, 1e-3));
    /* another flight: the clock goes back, or far ahead (a situation), also after a frame of ten seconds */
    CHECK(a380x_motion_dt(&m, 0.05, 0.0, 1) == 0.0); CHECK(near_(a380x_motion_dt(&m, 0.05, 0.05, 1), 0.05, 1e-6));
    CHECK(a380x_motion_dt(&m, 0.05, 5000.0, 1) == 0.0); CHECK(near_(a380x_motion_dt(&m, 0.05, 5000.05, 1), 0.05, 1e-2));
    CHECK(a380x_motion_dt(&m, 10.0, 9000.0, 1) == 0.0);
    CHECK(a380x_motion_dt(&m, 10.0, 9010.0, 1) <= 0.25);
    /* nonsense */
    CHECK(near_(a380x_motion_dt(&m, 0.05, NAN, 1), 0.05, 1e-9)); CHECK(a380x_motion_dt(&m, NAN, 9011.0, 1) == 0.0); CHECK(a380x_motion_dt(&m, -1.0, 9011.05, 1) >= 0.0);
    printf("time step of the control laws: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
