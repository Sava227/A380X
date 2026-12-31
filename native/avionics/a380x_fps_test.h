/* SPDX-License-Identifier: GPL-3.0-or-later
 * The flyPad's frame rate test (docs/FRAME_RATE_TEST.md): which setting is tried when, and what the measured frames say about it.
 * No X-Plane calls in here (test_part_fps_test.c); the other end is a380x_fps_test.inc. */
#ifndef A380X_FPS_TEST_H
#define A380X_FPS_TEST_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FPS_CABIN, FPS_SCREENS, FPS_PAIRS };         /* passenger cabin Always / Automatic; cockpit screens Full / 20 pictures a second */
enum { FPS_ALL, FPS_LESS };                         /* the two sides of a pair: the first one draws more */
enum { FPS_STEPS = 4, FPS_BLOCKS = 4, FPS_FRAMES = 2048 };
static const int fps_side_of[FPS_STEPS] = {FPS_ALL, FPS_LESS, FPS_LESS, FPS_ALL};      /* a scene that changes evenly cancels out */
#define FPS_LEAD_S 5.0          /* before the first step: the pilot looks where he wants it measured */
#define FPS_SETTLE_S 1.0        /* after each change */
#define FPS_MEASURE_S 4.0
#define FPS_GAP_S 2.0           /* no frame for so long: a menu or a load */
#define FPS_HICCUP 1.5          /* so many usual frames more than usual: X-Plane has loaded something. One that misses the monitor's beat takes 1 more */
#define FPS_LOST_S 1.0          /* so much time in hiccups: the step says nothing */
#define FPS_SMALL 0.02          /* less is no difference */
#define FPS_EXACT 0.01          /* so sure of it: a number, else a range */

typedef struct {
    double rate[2][2];          /* frames a second of each side, first and second time */
    double noise[2];            /* what the unrest of the frames may do to a side's mean: variance, as a share of it */
    double beat[2][2];          /* like rate, but a frame that has missed the monitor's beat counts as the two or three beats that it took */
    double slope[FPS_STEPS];    /* how much longer the frames got within a step, seconds a second */
    double usual;               /* seconds of the usual frame of the slower side */
    int done, broken;           /* all four steps are measured; one of them says nothing */
    int seen, hidden;           /* frames with the cabin on Automatic, and those that did not draw it */
} FpsPair;
typedef struct {
    FpsPair result[FPS_PAIRS];
    double last, in;            /* the frame before; seconds since this step began */
    double gpu, gpu_time;       /* seconds of the graphics card in the frames of so many seconds */
    int on, wanted, pair, step; /* wanted: a bit for each pair */
    int frames, all_frames, gpu_frames;
    float frame[FPS_FRAMES], sorted[FPS_FRAMES];
} FpsTest;

static int fps_next(const FpsTest *t, int pair) { while (pair < FPS_PAIRS && !(t->wanted >> pair & 1)) ++pair; return pair; }
static double fps_settle(const FpsTest *t) { return !t->step && t->pair == fps_next(t, 0) ? FPS_LEAD_S : FPS_SETTLE_S; }
/* now: a clock that never stops or jumps, in seconds. 0: there is nothing to compare */
static int fps_start(FpsTest *t, int wanted, double now)
{
    memset(t, 0, sizeof *t);
    t->wanted = wanted; t->last = now;
    return t->on = (t->pair = fps_next(t, 0)) < FPS_PAIRS;
}
/* What this pair has to be set to just now: FPS_ALL, FPS_LESS, or -1: as the pilot has it */
static int fps_side(const FpsTest *t, int pair) { return t->on && t->pair == pair ? fps_side_of[t->step] : -1; }
static int fps_leading(const FpsTest *t) { return t->on && fps_settle(t) > FPS_SETTLE_S && t->in < FPS_LEAD_S; }
static double fps_left(const FpsTest *t)            /* seconds until the end, when nothing holds it up */
{
    double left = 0.0;
    int pair;
    if (!t->on) return 0.0;
    for (pair = t->pair; pair < FPS_PAIRS; ++pair) if (t->wanted >> pair & 1) left += FPS_STEPS * (FPS_SETTLE_S + FPS_MEASURE_S);
    return fmax(0.0, left - t->step * (FPS_SETTLE_S + FPS_MEASURE_S) + fps_settle(t) - FPS_SETTLE_S - t->in);
}

static int fps_by_length(const void *a, const void *b) { const float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
/* A step is over: its frames a second without the hiccups, and how much the seconds in it differ */
static void fps_step_over(FpsTest *t)
{
    FpsPair *p = &t->result[t->pair];
    const int side = fps_side_of[t->step];
    double lost = 0.0, sum = 0.0, beats = 0.0, block, usual, quick;
    int i, k, n = 0;
    memcpy(t->sorted, t->frame, (size_t)t->frames * sizeof *t->frame);
    qsort(t->sorted, (size_t)t->frames, sizeof *t->sorted, fps_by_length);
    usual = t->sorted[t->frames / 2];
    for (i = 0; i < t->frames && t->sorted[i] < 1.4 * t->sorted[t->frames / 20]; ++i) { }
    quick = t->sorted[i / 2];               /* the usual one of those that have not missed the monitor's beat, if there is one */
    p->usual = fmax(p->usual, usual);
    for (i = 0; i < t->frames; ++i)         /* by the same measure for both sides: a hiccup that counts on one of them only is a difference that is none */
        if (t->frame[i] - usual > FPS_HICCUP * p->usual) lost += t->frame[i];
        else { sum += t->frame[i]; beats += fmax(1.0, floor(t->frame[i] / quick + 0.5)); t->frame[n++] = t->frame[i]; }
    if (n < 4 * FPS_BLOCKS || !(sum > 0.0)) p->broken = 1;
    else {
        for (k = 0; k < FPS_BLOCKS; ++k) {
            const int from = k * n / FPS_BLOCKS, to = (k + 1) * n / FPS_BLOCKS;
            for (i = from, block = 0.0; i < to; ++i) block += t->frame[i];
            block /= to - from;
            p->noise[side] += pow(block * n / sum - 1.0, 2) / (FPS_BLOCKS - 1) / FPS_BLOCKS / 4.0;    /* of the mean of the blocks, and of two such steps */
            p->slope[t->step] += (k - 1.5) * block / 5.0;        /* the straight line through four blocks, 1 s apart */
        }
        p->rate[side][t->step >= FPS_STEPS / 2] = n / sum;
        p->beat[side][t->step >= FPS_STEPS / 2] = beats / sum;
        p->broken |= lost > FPS_LOST_S;
    }
    t->frames = 0; t->in = 0.0;
    if (++t->step < FPS_STEPS) return;
    p->done = 1; t->step = 0;
    t->on = (t->pair = fps_next(t, t->pair + 1)) < FPS_PAIRS;
}
/* Once for every frame. gpu: what the graphics card needed for one, in seconds, as X-Plane has it; hidden: the cabin is not drawn.
 * 1: the test goes on, 0: everything is measured, -1: X-Plane has stood still, and it is over */
static int fps_frame(FpsTest *t, double now, double gpu, int hidden)
{
    const double frame = now - t->last;
    if (!t->on) return 0;
    t->last = now;
    if (!(frame >= 0.0 && frame < FPS_GAP_S)) { t->on = 0; return -1; }
    t->in += frame;
    if (t->in - frame < fps_settle(t)) return 1;                       /* it began before everything had settled */
    t->frame[t->frames++] = (float)frame;
    ++t->all_frames;
    if (gpu > 0.0 && gpu < 1.0) { t->gpu += gpu; t->gpu_time += frame; ++t->gpu_frames; }
    if (t->pair == FPS_CABIN && fps_side_of[t->step] == FPS_LESS) { ++t->result[FPS_CABIN].seen; t->result[FPS_CABIN].hidden += hidden != 0; }
    if (t->in - fps_settle(t) >= FPS_MEASURE_S || t->frames == FPS_FRAMES) fps_step_over(t);
    return t->on;
}

/* ---- What it says ---- */
typedef enum { FPS_UNCERTAIN, FPS_SAME, FPS_NUMBER, FPS_RANGE, FPS_ALIKE } FpsVerdict;     /* ALIKE: Automatic drew the cabin as well */
static const char *const fps_verdicts[] = {"uncertain", "same", "number", "range", "alike"};
typedef struct {
    FpsVerdict verdict;
    double rate[2];             /* frames a second of both sides */
    double gain, error;         /* the second side has so many more, as a share; so far that may be from the truth */
} FpsResult;
/* How far the gain may be from the truth: the larger of two answers. A change of the scene in one direction moves it by half of what the two times
 * of one side differ, at most. One that comes and goes shows inside the steps: from their slopes follows how much it lifts the inner two over the
 * outer two. The unrest of the frames counts with three times its standard deviation, a guess from a few seconds; with twice where the slopes,
 * which it moves as well, already hold a part of it. What is not well beyond all this is not said. */
static FpsResult fps_result(const FpsPair *p)
{
    FpsResult r = {FPS_UNCERTAIN, {0, 0}, 0, 0};
    const double bend = fabs(1.5 * (p->slope[3] - p->slope[0]) + 0.5 * (p->slope[2] - p->slope[1]));
    double period[2], halves = 0.0, unrest;
    int i;
    if (!p->done || p->broken) return r;
    for (i = 0; i < 2; ++i) {
        period[i] = (1.0 / p->rate[i][0] + 1.0 / p->rate[i][1]) / 2.0;
        halves = fmax(halves, fabs(1.0 / p->rate[i][0] - 1.0 / p->rate[i][1]));
        r.rate[i] = 1.0 / period[i];
    }
    r.gain = period[FPS_ALL] / period[FPS_LESS] - 1.0;
    unrest = sqrt(p->noise[0] + p->noise[1]) * (1.0 + r.gain);
    r.error = fmax(halves / 2.0 / period[FPS_LESS] + 3.0 * unrest, bend / period[FPS_LESS] + 2.0 * unrest);
    if (p->hidden < p->seen / 2) r.verdict = FPS_ALIKE;
    else if (fabs(r.gain) < FPS_SMALL) r.verdict = fabs(r.gain) + r.error < 2.0 * FPS_SMALL ? FPS_SAME : FPS_UNCERTAIN;
    else r.verdict = r.error <= FPS_EXACT ? FPS_NUMBER : 2.5 * r.error <= fabs(r.gain) ? FPS_RANGE : FPS_UNCERTAIN;
    return r;
}
/* The beat for which the frames wait: the monitor's, or a limit set to such a rate, in frames a second; 0: they do not. A side is on it both times
 * and to within 0.05 %, as a frame that is late is followed by one that is early, and nothing is faster: a scene that is on such a rate by
 * accident moves about, or gets faster with less to draw. A monitor of "60" may have 59.88. fastest: what the fastest side has reached */
static int fps_beat(const FpsTest *t, double *fastest)
{
    static const int rates[] = {20, 24, 25, 30, 36, 40, 45, 48, 50, 60, 72, 75, 90, 100, 120, 144, 165, 240};
    int pair, side, way, beat = 0;
    size_t k;
    *fastest = 0.0;
    for (way = 0; way < 2; ++way) {         /* none is missed; or some are */
        double most = 0.0;
        for (beat = pair = 0; pair < FPS_PAIRS; ++pair) for (side = 0; side < 2; ++side) {
            const FpsPair *p = &t->result[pair];
            const double *at = way ? p->beat[side] : p->rate[side];
            if (!p->done || p->broken) continue;
            most = fmax(most, fmax(at[0], at[1])); *fastest = fmax(*fastest, fmax(p->rate[side][0], p->rate[side][1]));
            for (k = 0; k < sizeof rates / sizeof *rates; ++k)
                if (rates[k] > beat && fabs(at[0] - at[1]) < 0.0005 * at[1] && fabs(at[0] / rates[k] - 1.0) < 0.0025 && fabs(at[1] / rates[k] - 1.0) < 0.0025) beat = rates[k];
        }
        if (beat && most <= beat * 1.0025) return beat;
    }
    return 0;
}
/* The graphics card's share of the measured frames; 0: not known, or it cannot be true (X-Plane calls its value a rough estimate) */
static double fps_card(const FpsTest *t)
{
    const double share = t->gpu_time > 0.0 ? t->gpu / t->gpu_time : 0.0;
    return t->gpu_frames * 10 >= t->all_frames * 9 && share > 0.03 && share < 1.15 ? fmin(share, 1.0) : 0.0;
}
typedef enum { FPS_LIMIT_UNKNOWN, FPS_LIMIT_HELD, FPS_LIMIT_CARD, FPS_LIMIT_PROCESSOR } FpsLimit;
static const char *const fps_limits[] = {"", "held", "card", "processor"};
/* What the frame rate depends on here. Between the two there is nothing certain to say, nor where the frames wait for the monitor and miss it
 * often: the graphics card then has time that is not the processor's doing. held: at so many frames a second */
static FpsLimit fps_limit(const FpsTest *t, int *held)
{
    double fastest;
    const double share = fps_card(t);
    const int beat = fps_beat(t, &fastest);
    *held = fastest > 0.95 * beat ? beat : 0;
    return *held ? FPS_LIMIT_HELD : beat || fastest <= 0.0 || share <= 0.0 ? FPS_LIMIT_UNKNOWN : share >= 0.85 ? FPS_LIMIT_CARD : share <= 0.7 ? FPS_LIMIT_PROCESSOR : FPS_LIMIT_UNKNOWN;
}
/* One line for Log.txt and the report: every measured rate, so that whoever reads it can judge for himself */
static void fps_line(const FpsTest *t, char *out, size_t size)
{
    static const char *const names[FPS_PAIRS][2] = {{"cabin Always", "Automatic"}, {"screens Full", "20 a second"}};
    const double share = fps_card(t);
    char says[60];
    size_t n = 0;
    int pair, held;
    out[0] = 0;
    for (pair = 0; pair < FPS_PAIRS; ++pair) {
        const FpsPair *p = &t->result[pair];
        const FpsResult r = fps_result(p);
        if (!p->done) continue;
        switch (r.verdict) {
        case FPS_SAME: snprintf(says, sizeof says, "no difference"); break;
        case FPS_NUMBER: snprintf(says, sizeof says, "%+.0f %%", r.gain * 100.0); break;
        case FPS_RANGE: snprintf(says, sizeof says, "%+.0f to %+.0f %%", (r.gain - r.error) * 100.0, (r.gain + r.error) * 100.0); break;
        case FPS_ALIKE: snprintf(says, sizeof says, "Automatic drew the cabin as well"); break;
        default: snprintf(says, sizeof says, "not certain"); break;
        }
        snprintf(out + n, size - n, "%s%s %.1f %.1f, %s %.1f %.1f: %s", n ? "; " : "", names[pair][0], p->rate[0][0], p->rate[0][1], names[pair][1], p->rate[1][0], p->rate[1][1], says);
        n = strlen(out);
    }
    if (n && fps_limit(t, &held) == FPS_LIMIT_HELD) { snprintf(out + n, size - n, "; held at %d", held); n = strlen(out); }
    if (n && share > 0.0) snprintf(out + n, size - n, "; graphics card %.0f %% of a frame", share * 100.0);
    if (!n) snprintf(out, size, "nothing measured");
}
#endif
