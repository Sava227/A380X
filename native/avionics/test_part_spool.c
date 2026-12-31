/* SPDX-License-Identifier: GPL-3.0-or-later
 * ../afs/a380x_spool.h in front of X-Plane's engine as recorded on 23 Dec (docs/ENGINE_BEHAVIOUR.md): how long the engines take
 * up and down, how far they are apart, that the steady thrust stays, that nobody who takes over makes a step, frame rates from
 * 5 to 144 per second, pauses and broken numbers. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../afs/a380x_spool.h"

static int checks, failed;
#define CHECK(ok, ...) do { ++checks; if (!(ok)) { ++failed; printf("line %d: ", __LINE__); printf(__VA_ARGS__); putchar('\n'); } } while (0)

typedef struct { double fuel, n2; } Engine;
static double idle_n2 = 69.1;
static double n1_of(const Engine *e) { return 100.0 * pow(0.01 * e->n2, 3.6); }
static double thrust(const Engine *e) { const double n = 0.01 * n1_of(e); return pow(n, 2.84 - 1.04 * n); }
static void place(Engine *e, double ratio) { e->fuel = ratio; e->n2 = idle_n2 + (100.0 - idle_n2) * ratio; }
static void turn(Engine *e, double throttle, double dt)
{
    const int parts = (int)ceil(dt / 0.02);
    int k;
    for (k = 0; k < parts; ++k) {
        const double h = dt / parts;
        double steady;
        e->fuel = fmin(throttle, e->fuel + h / 3.665);
        steady = idle_n2 + (100.0 - idle_n2) * e->fuel;
        e->n2 += 1.151 * pow(0.01 * steady, 4.064) * pow(0.01 * e->n2, -1.946) * (steady - e->n2) * h;
    }
}

/* Seconds until the thrust of each engine passes `until`, from the steady ratio `from` with `want` ordered. metered 0: as before. */
static void way(double from, double want, double until, double fps, int metered, double seconds[4], double *widest)
{
    A380XSpool s;
    Engine e[4];
    const int running[4] = {1, 1, 1, 1};
    double t = 0.0, given[4], wanted[4], n1[4];
    float now[4];
    int i, left = 4;
    memset(&s, 0, sizeof s);
    for (i = 0; i < 4; ++i) { place(&e[i], from); now[i] = (float)from; wanted[i] = want; seconds[i] = 0.0; }
    if (widest) *widest = 0.0;
    while (left && t < 60.0) {
        double low = 1e9, high = -1e9;
        for (i = 0; i < 4; ++i) n1[i] = n1_of(&e[i]);
        a380x_spool_step(&s, wanted, now, n1, running, 1.0, 1.0 / fps, given);
        t += 1.0 / fps;
        for (i = 0; i < 4; ++i) {
            now[i] = (float)given[i];
            turn(&e[i], metered ? given[i] : want, 1.0 / fps);
            low = fmin(low, n1_of(&e[i])); high = fmax(high, n1_of(&e[i]));
            if (seconds[i] == 0.0 && (want > from ? thrust(&e[i]) >= until : thrust(&e[i]) <= until)) { seconds[i] = t; --left; }
        }
        if (widest) *widest = fmax(*widest, high - low);
    }
}
/* An order that changes with the time: what the engines give, metered or as X-Plane alone does it. Returns the seconds until all four
 * have passed `until` after `from_s`; extra: seconds of full thrust more than without the metering. */
static double history(const double at[], const double order[], int steps, double start, double until, double from_s, double seconds, int metered, double *impulse)
{
    A380XSpool s;
    Engine e[4];
    const int running[4] = {1, 1, 1, 1};
    double t = 0.0, given[4], wanted[4], n1[4], there = 0.0, sum = 0.0;
    float now[4];
    int i, k = 0;
    memset(&s, 0, sizeof s);
    for (i = 0; i < 4; ++i) { place(&e[i], start); now[i] = (float)start; }
    while (t < seconds) {
        double least = 1e9;
        while (k + 1 < steps && t >= at[k + 1]) ++k;
        for (i = 0; i < 4; ++i) { wanted[i] = t < at[0] ? start : order[k]; n1[i] = n1_of(&e[i]); }
        a380x_spool_step(&s, wanted, now, n1, running, 1.0, 0.02, given);
        t += 0.02;
        for (i = 0; i < 4; ++i) {
            now[i] = (float)given[i];
            turn(&e[i], metered ? given[i] : wanted[i], 0.02);
            least = fmin(least, thrust(&e[i])); sum += 0.25 * 0.02 * thrust(&e[i]);
        }
        if (there == 0.0 && t > from_s && least >= until) there = t - from_s;
    }
    if (impulse) *impulse = sum;
    return there;
}
static double longest(const double v[4]) { return fmax(fmax(v[0], v[1]), fmax(v[2], v[3])); }
static double shortest(const double v[4]) { return fmin(fmin(v[0], v[1]), fmin(v[2], v[3])); }
static double ratio_for(double part) { double lo = 0, hi = 1; Engine e; int k; for (k = 0; k < 40; ++k) { place(&e, (lo + hi) / 2); if (thrust(&e) < part) lo = (lo + hi) / 2; else hi = (lo + hi) / 2; } return lo; }

int main(void)
{
    double before[4], up[4], before15[4], from15[4], down[4], v[4], widest, spread = 0.0, worst = 0.0;
    int i, k;
    /* ---- the pace ---- */
    way(0.0, 1.0, 0.95, 60.0, 0, before, NULL);
    way(0.0, 1.0, 0.95, 60.0, 1, up, &widest);
    CHECK(before[0] > 5.2 && before[0] < 5.7, "X-Plane's own engine: %.2f s", before[0]);
    CHECK(shortest(up) > 7.2 && longest(up) < 8.0, "idle to 95 %%: %.2f to %.2f s", shortest(up), longest(up));       /* CS 25.119: 8 s */
    CHECK(longest(up) - shortest(up) > 0.15 && widest > 2.0 && widest < 7.0, "four engines, not one: %.2f s, %.1f %% N1", longest(up) - shortest(up), widest);
    way(ratio_for(0.15), 1.0, 0.95, 60.0, 0, before15, NULL);
    way(ratio_for(0.15), 1.0, 0.95, 60.0, 1, from15, NULL);
    CHECK(shortest(from15) > 4.8 && longest(from15) < 5.6, "15 to 95 %%: %.2f to %.2f s", shortest(from15), longest(from15));   /* certificate: 5.6 s */
    idle_n2 = 70.9;
    way(0.0, 1.0, 0.95, 60.0, 1, v, NULL);
    CHECK(longest(v) < 8.0, "from the idle in flight: %.2f s", longest(v));
    idle_n2 = 69.1;
    way(1.0, 0.0, 0.15, 60.0, 1, down, NULL);
    CHECK(shortest(down) > 3.2 && longest(down) < 4.3, "TOGA to 15 %%: %.2f to %.2f s", shortest(down), longest(down));
    for (k = 0; k < 4; ++k) {
        static const double rate[] = {5.0, 15.0, 30.0, 144.0};
        way(0.0, 1.0, 0.95, rate[k], 1, v, NULL);
        CHECK(fabs(longest(v) - longest(up)) < 0.25, "%.0f frames per second: %.2f s", rate[k], longest(v));
    }
    {   /* ---- a landing that is broken off: approach thrust, idle in the flare for two seconds, TOGA ---- */
        static const double at[] = {0.0, 2.0}, order[] = {0.0, 1.0};
        const double alone = history(at, order, 2, 0.45, 0.9, 2.0, 12.0, 0, NULL), ours = history(at, order, 2, 0.45, 0.9, 2.0, 12.0, 1, NULL);
        CHECK(ours > 0.0 && ours < alone + 1.7, "idle for 2 s, then TOGA: 90 %% after %.2f s, X-Plane alone %.2f", ours, alone);
        /* and a slip of the hand: half a second at idle out of climb thrust */
        static const double slip[] = {0.0, 0.5};
        const double quick = history(slip, order, 2, 0.92, 0.9, 0.5, 8.0, 0, NULL), slow = history(slip, order, 2, 0.92, 0.9, 0.5, 8.0, 1, NULL);
        CHECK(slow > 0.0 && slow < quick + 0.4, "idle for half a second: 90 %% again after %.2f s, X-Plane alone %.2f", slow, quick);
    }
    {   /* ---- a take-off that is broken off: every second of thrust more is runway ---- */
        static const double at[] = {0.0}, order[] = {0.0};
        double alone, ours;
        history(at, order, 1, 1.0, 2.0, 0.0, 12.0, 0, &alone); history(at, order, 1, 1.0, 2.0, 0.0, 12.0, 1, &ours);
        CHECK(ours - alone < 0.2, "TOGA, then idle: %.2f s of the full thrust more than X-Plane alone", ours - alone);   /* 0.2 s: 0.9 kt at 560 t */
    }
    /* ---- the steady thrust, the trembling, the turning moment ---- */
    for (k = 0; k <= 20; ++k) {
        const double want = 0.05 * k;
        const int running[4] = {1, 1, 1, 1};
        static const double arm[4] = {-84.6, -48.9, 48.9, 84.6};
        double sum = 0.0, moment = 0.0, mean[4] = {0}, wanted[4] = {want, want, want, want}, given[4], n1[4], low = 1e9, high = -1e9;
        A380XSpool s;
        Engine e[4], was;
        float now[4];
        int n;
        memset(&s, 0, sizeof s);
        place(&was, want);
        for (i = 0; i < 4; ++i) { place(&e[i], want); now[i] = (float)want; }
        for (n = 0; n < 30000; ++n) {
            for (i = 0; i < 4; ++i) n1[i] = n1_of(&e[i]);
            a380x_spool_step(&s, wanted, now, n1, running, 1.0, 0.05, given);
            for (i = 0; i < 4; ++i) { now[i] = (float)given[i]; turn(&e[i], given[i], 0.05); mean[i] += thrust(&e[i]) / 30000.0; low = fmin(low, given[i]); high = fmax(high, given[i]); }
        }
        for (i = 0; i < 4; ++i) { sum += 0.25 * mean[i]; moment += arm[i] * mean[i]; }
        if (k >= 6 && k < 20) worst = fmax(worst, fabs(sum - thrust(&was)) / thrust(&was));
        CHECK(fabs(sum - thrust(&was)) < (k == 20 ? 1e-9 : k > 2 ? 0.0003 : 0.0006), "ratio %.2f: thrust %.5f instead of %.5f", want, sum, thrust(&was));   /* TOGA is TOGA */
        CHECK(fabs(moment) < 0.06, "ratio %.2f: turns with %.3f ft of the full thrust of one engine", want, moment);
        CHECK(high - low < 0.014 && low >= 0.0 && high <= 1.0, "ratio %.2f: given %.4f to %.4f", want, low, high);
        if (k == 10) spread = 65.2 * (high - low);
        CHECK(k == 0 || k == 20 || (mean[0] != mean[1] && mean[1] != mean[2] && mean[2] != mean[3]), "ratio %.2f: the same engine twice", want);
    }
    {   /* ---- who takes over, who does not run, pauses, broken numbers ---- */
        A380XSpool s;
        double want[4] = {1, 1, 1, 1}, given[4], kept[4];
        float now[4] = {0.3f, 0.3f, 0.3f, 0.3f};
        int running[4] = {1, 1, 0, 1};
        memset(&s, 0, sizeof s);
        a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.02, given);
        CHECK(fabs(given[0] - 0.3) < 0.005 && fabs(given[3] - 0.3) < 0.005, "a new writer starts from what is given: %.3f", given[0]);
        CHECK(given[2] == 1.0, "a stopped engine gets the lever itself: %.3f", given[2]);
        memcpy(kept, given, sizeof kept);
        now[0] = 0.9f;                                                            /* only the first step looks at it */
        a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.0, given);
        CHECK(given[0] == kept[0] && given[1] == kept[1], "a pause: %.4f, %.4f", kept[0], given[0]);
        a380x_spool_release(&s, 0.02);
        a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.02, given);
        CHECK(fabs(given[0] - 0.9) < 0.005 && fabs(given[1] - 0.3) < 0.005, "after another writer: %.3f", given[0]);
        a380x_spool_new_flight(&s);                                               /* a flight that begins in the air has its thrust */
        now[0] = now[1] = 0.0f;
        a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.0, given);
        CHECK(given[0] > 0.99 && given[1] > 0.99, "a new flight, paused: %.3f %.3f", given[0], given[1]);
        want[1] = 0.5;
        a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.02, given);
        CHECK(given[0] > 0.99 && fabs(given[1] - 0.5) < 0.01, "a new flight: %.3f %.3f", given[0], given[1]);
        for (i = 0; i < 100; ++i) a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.02, given);
        want[1] = 1.0;
        a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.02, given);
        CHECK(given[1] < 0.51, "two seconds later an engine again: %.3f", given[1]);
        a380x_spool_new_flight(&s);
        a380x_spool_release(&s, 4.0);                                             /* somebody else in the first frame, a long one */
        a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.02, given);
        CHECK(given[0] > 0.99, "a new flight, another writer first: %.3f", given[0]);
        a380x_spool_new_flight(&s);
        for (i = 0; i < 200; ++i) a380x_spool_release(&s, 0.02);                  /* and not when the flight is no longer new */
        a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.02, given);
        CHECK(given[0] < 0.01, "released for four seconds: %.3f", given[0]);
        {   /* What an engine turns for it gets at once, but not more, and it does not keep it when it shall come down. */
            const double n1[4] = {100.0 * pow(0.95, 3.6), 26.3, NAN, 1e9};        /* 95 % N2, idle, broken, broken */
            now[0] = now[1] = now[3] = 0.0f;
            a380x_spool_release(&s, 0.02);
            a380x_spool_step(&s, want, now, n1, running, 1.0, 0.02, given);
            CHECK(given[0] > 0.81 && given[0] < 0.84 && given[1] < 0.01 && given[3] < 0.01, "95 %% N2, idle, broken: %.3f %.3f %.3f", given[0], given[1], given[3]);
            want[0] = 0.0;
            for (i = 0; i < 50; ++i) a380x_spool_step(&s, want, now, n1, running, 1.0, 0.02, given);
            CHECK(given[0] < 0.01, "down in a second: %.3f", given[0]);
        }
        want[0] = want[1] = want[3] = 0.8;
        for (i = 0; i < 400; ++i) a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.05, given);
        want[0] = NAN; want[1] = -3.0; want[3] = 7.0; now[1] = NAN;
        a380x_spool_step(&s, want, now, NULL, running, NAN, NAN, given);
        for (i = 0; i < 400; ++i) a380x_spool_step(&s, want, now, NULL, running, i & 1 ? INFINITY : -INFINITY, i == 7 ? 1e9 : 0.05, given);
        CHECK(given[0] > 0.7 && given[0] <= 0.9 && given[1] >= 0 && given[1] < 0.02 && given[3] == 1.0, "broken numbers: %.3f %.3f %.3f", given[0], given[1], given[3]);
        a380x_spool_release(&s, NAN); now[0] = NAN;
        a380x_spool_step(&s, want, now, NULL, running, 1.0, 0.05, given);
        CHECK(given[0] >= 0.0 && given[0] < 0.02, "nothing known at all: %.3f", given[0]);
    }
    printf("engine pace: %d checks, %d failed (idle to 95 %% of the thrust %.1f to %.1f s, X-Plane alone %.1f; 15 to 95 %% %.1f to %.1f s, alone %.1f; steady thrust within %.3f %%, the four within %.2f %% N1)\n",
           checks, failed, shortest(up), longest(up), before[0], shortest(from15), longest(from15), before15[0], 100.0 * worst, spread);
    return failed != 0;
}
