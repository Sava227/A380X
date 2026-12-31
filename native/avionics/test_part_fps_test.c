/* SPDX-License-Identifier: GPL-3.0-or-later
 * The frame rate test (a380x_fps_test.h) against a make-believe simulator whose frame times are known: quiet and restless, with a scene
 * that drifts, swings or changes at once, with hiccups, held by the monitor or by a limit. Where the test names a number it has to be right within
 * 1 %, where it names a range the truth has to lie in it, and where it cannot know it has to say so. Chance has its share: each scene is
 * flown 400 times, and says how many of these may fail. */
#include <stdint.h>
#include "a380x_fps_test.h"

static int bad, checks;
#define CHECK(x) do { ++checks; if (!(x)) { ++bad; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static uint64_t seed;
static double chance(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (double)(seed >> 11) / 9007199254740992.0; }
static double bell(void) { return sqrt(-2.0 * log(1.0 - chance())) * cos(6.283185307179586 * chance()); }

/* What a frame takes, in milliseconds, and what happens to it. Shares are of the whole frame */
typedef struct {
    const char *name;
    double rest, cabin, screens;            /* ms: everything else; Always costs so much more than Automatic, Full than 20 pictures */
    double noise;                           /* from frame to frame */
    double wander, memory;                  /* slow unrest, and for how many seconds it keeps its way */
    double drift, curve;                    /* the scene in the 40 seconds: evenly, and more and more */
    double jump, jump_s;                    /* at a moment anywhere in the test, for so long (0: it stays) */
    double hiccups, hiccup_ms;              /* so many a minute */
    double sync, limit;                     /* a second: a picture waits for the monitor's next beat; a frame rate limit */
    double least_said, most_wrong;          /* of all runs: so many say something (cabin); so few are wrong */
    double swing, swing_s;                  /* the scene comes and goes, once in so many seconds */
    double load_ms;                         /* once a second X-Plane has so much more to do */
} Scene;
static double way, phase, jitter_ms = 0.3;
static double frame_ms(const Scene *s, const int side[2], double t, double jump_at)
{
    const double ms = s->rest + (side[FPS_CABIN] == FPS_ALL ? s->cabin : 0.0) + (side[FPS_SCREENS] == FPS_ALL ? s->screens : 0.0), x = (t - 24.5) / 40.0;
    double scene = 1.0 + s->drift * x + s->curve * x * x;
    if (t > jump_at && (s->jump_s <= 0.0 || t < jump_at + s->jump_s)) scene += s->jump;
    if (s->swing > 0.0) scene += s->swing * sin(6.283185307179586 * (t / s->swing_s + phase));
    if (s->wander > 0.0) { const double keep = exp(-ms / 1000.0 / s->memory); way = way * keep + s->wander * sqrt(1.0 - keep * keep) * bell(); scene += way; }
    return ms * scene * exp(s->noise * bell() - s->noise * s->noise / 2.0);
}
static double next_picture(const Scene *s, double now, double ms)
{
    double at = now + ms / 1000.0;
    if (s->sync > 0.0) at = ceil(at * s->sync - 1e-9) / s->sync;
    return s->limit > 0.0 ? fmax(at, now + 1.0 / s->limit) : at;
}
/* The gain of a pair in a scene that stays as it is in the middle of the test; the pilot has Automatic and Full */
static double truth(Scene s, int pair)
{
    double period[2];
    s.drift = s.curve = s.jump = s.swing = 0.0;
    for (int k = 0; k < 2; ++k) {
        int side[2] = {FPS_LESS, FPS_ALL}, n;
        double now = 0.0;
        side[pair] = k;
        for (n = 0; n < 40000; ++n) now = next_picture(&s, now, frame_ms(&s, side, 24.5, 1e9));
        period[k] = now / n;
    }
    return period[FPS_ALL] / period[FPS_LESS] - 1.0;
}
static FpsTest test;
static int fly(const Scene *s, double card, double jump_at)      /* card: ms of the graphics card, or a share of the frame when it is under 2 */
{
    double now = 5000.0 + chance(), begin = now, seen = now, next_load = now + chance();
    int go;
    way = s->wander * bell(); phase = s->swing > 0.0 ? chance() : 0.0;
    fps_start(&test, 3, now);
    do {
        const int cabin = fps_side(&test, FPS_CABIN), screens = fps_side(&test, FPS_SCREENS), side[2] = {cabin < 0 ? FPS_LESS : cabin, screens < 0 ? FPS_ALL : screens};
        const double before = now;
        double ms = frame_ms(s, side, now - begin, jump_at);
        if (chance() < s->hiccups / 60.0 * ms / 1000.0) ms += s->hiccup_ms * (0.5 + chance());
        if (s->load_ms > 0.0 && now >= next_load) { ms += s->load_ms; next_load += 1.0; }
        now = next_picture(s, now, ms);
        seen = fmax(seen, now + jitter_ms / 1000.0 * bell());     /* X-Plane does not call the plugins at quite the same moment of each frame */
        go = fps_frame(&test, seen, card < 2.0 ? card * (now - before) : card / 1000.0, cabin == FPS_LESS);
    } while (go == 1);
    return go;
}
enum { RUNS = 400 };
static void test_scenes(void)
{
    static const Scene scenes[] = {
        /*                                 rest cabin screens noise  wander   drift curve  jump      hiccups   sync limit   says wrong    swing    load */
        {"calm, 30 frames a second",       27.5, 6.5, 1.5,  .03,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     1., .005,    0, 0,    0},
        {"noise of 5 %",                   27.5, 6.5, 1.5,  .05,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     1., .005,    0, 0,    0},
        {"noise of 10 %",                  27.5, 6.5, 1.5,  .10,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     .99, .005,    0, 0,    0},
        {"neither helps",                  27.5, 0.0, 0.0,  .05,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     .98, 0.,    0, 0,    0},
        {"about 2 %",                      27.5, 0.6, 0.5,  .03,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     .55, .005,    0, 0,    0},
        {"quick unrest",                   27.5, 6.5, 1.5,  .04,   .02, .3,  0, 0,     0, 0,     0, 0,     0, 0,     .99, .015,    0, 0,    0},
        {"slow unrest",                    27.5, 6.5, 1.5,  .04,   .01, 8,   0, 0,     0, 0,     0, 0,     0, 0,     .99, .05,    0, 0,    0},
        {"drift of 4 %",                   27.5, 6.5, 1.5,  .03,   0, 1,     .04, 0,   0, 0,     0, 0,     0, 0,     1., .005,    0, 0,    0},
        {"drift of 10 %",                  27.5, 6.5, 1.5,  .03,   0, 1,     .10, 0,   0, 0,     0, 0,     0, 0,     1., .005,    0, 0,    0},
        {"drift that grows",               27.5, 6.5, 1.5,  .03,   0, 1,     .15, .15, 0, 0,     0, 0,     0, 0,     .9, .005,    0, 0,    0},
        {"the scene gets heavier at once", 27.5, 6.5, 1.5,  .03,   0, 1,     0, 0,     .15, 0,   0, 0,     0, 0,     .4, .005,    0, 0,    0},
        {"the same, and neither helps",    27.5, 0.0, 0.0,  .03,   0, 1,     0, 0,     .06, 0,   0, 0,     0, 0,     .4, 0.,    0, 0,    0},
        {"heavier for 5 seconds",          27.5, 6.5, 1.5,  .03,   0, 1,     0, 0,     .10, 5,   0, 0,     0, 0,     .4, .03,    0, 0,    0},
        {"a hiccup every 5 seconds",       27.5, 6.5, 1.5,  .03,   0, 1,     0, 0,     0, 0,     12, 300,  0, 0,     .85, .005,    0, 0,    0},
        {"many small hiccups",             27.5, 6.5, 1.5,  .03,   0, 1,     0, 0,     0, 0,     40, 120,  0, 0,     .85, .005,    0, 0,    0},
        {"110 frames a second",             6.5, 2.0, 0.5,  .06,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     1., .01,    0, 0,    0},
        {"12 frames a second",             75.0, 6.5, 1.5,  .03,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     .97, .01,    0, 0,    0},
        {"monitor at 60, faster than it",  10.0, 3.0, 1.5,  .03,   0, 1,     0, 0,     0, 0,     0, 0,     60, 0,    .99, 0.,    0, 0,    0},
        {"monitor at 60: 30 or 60",        14.0, 7.5, 0.5,  .03,   0, 1,     0, 0,     0, 0,     0, 0,     60, 0,    1., .01,    0, 0,    0},
        {"monitor at 30, faster than it",  20.0, 5.0, 1.5,  .03,   0, 1,     0, 0,     0, 0,     0, 0,     30, 0,    1., 0.,    0, 0,    0},
        {"monitor at 60, some missed",     15.5, 0.5, 0.0,  .04,   0, 1,     0, 0,     0, 0,     0, 0,     60, 0,    0., .01,    0, 0,    0},
        {"limit of 40, one side below",    22.0, 7.5, 1.0,  .03,   0, 1,     0, 0,     0, 0,     0, 0,     0, 40,    1., .005,    0, 0,    0},
        {"limit of 35, faster than it",    20.0, 4.0, 1.5,  .03,   0, 1,     0, 0,     0, 0,     0, 0,     0, 35,    1., 0.,    0, 0,    0},
        {"it swings, once in 40 seconds",  27.5, 6.5, 1.5,  .02,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     .2, .03,    .05, 40,  0},
        {"it swings, and neither helps",   27.5, 0.0, 0.0,  .02,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     .1, 0.,     .02, 20,  0},
        {"it swings a little, slowly",     27.5, 6.5, 1.5,  .02,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     .9, .01,    .02, 60,  0},
        {"20 ms more once a second",       10.8, 2.0, 1.2,  .02,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     1., .005,   0, 0,    20},
        {"30 ms more once a second",       16.5, 3.0, 1.5,  .02,   0, 1,     0, 0,     0, 0,     0, 0,     0, 0,     1., .005,   0, 0,    30}};
    for (size_t k = 0; k < sizeof scenes / sizeof *scenes; ++k) {
        const Scene *s = &scenes[k];
        int said = 0, wrong = 0, numbers = 0, off = 0;
        double real[2], worst = 0.0;
        seed = 88172645463325252ull + 7919 * k;
        for (int p = 0; p < 2; ++p) real[p] = truth(*s, p);
        for (int run = 0; run < RUNS; ++run) {
            CHECK(fly(s, 0.0, s->jump > 0.0 ? 1.0 + 43.0 * chance() : 1e9) == 0);
            for (int p = 0; p < 2; ++p) {
                const FpsResult r = fps_result(&test.result[p]);
                const double miss = fabs(r.gain - real[p]);
                if (p == FPS_CABIN) said += r.verdict != FPS_UNCERTAIN;
                CHECK(r.verdict != FPS_ALIKE);
                if (r.verdict == FPS_SAME) wrong += fabs(real[p]) >= 2.0 * FPS_SMALL;
                if (r.verdict == FPS_RANGE) wrong += miss > r.error;
                if (r.verdict == FPS_NUMBER) { ++numbers; off += miss > 0.01; worst = fmax(worst, miss); }
            }
        }
        if (said < s->least_said * RUNS || wrong + off > s->most_wrong * 2 * RUNS || off * 100 > 2 * RUNS || worst > 0.015)
            { ++bad; printf("%s: truth %.1f and %.1f %%, %d of %d said something, %d wrong, %d of %d numbers off by more than 1 %%, worst %.2f %%\n", s->name, real[0] * 100, real[1] * 100, said, RUNS, wrong, off, numbers, worst * 100); }
        ++checks;
    }
}

/* What nobody can see who switches to and fro: a change that comes and goes together with the settings. It takes the right second to begin and
 * the right length; everything else of that size is noticed. */
static void test_blind_spot(void)
{
    const Scene s = {"", 27.5, 0, 0, .02, 0, 1, 0, 0, .10, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    int fooled = 0;
    seed = 4242;
    for (int run = 0; run < RUNS; ++run) { fly(&s, 0, 1.0 + 43.0 * chance()); for (int p = 0; p < 2; ++p) { const FpsVerdict v = fps_result(&test.result[p]).verdict; fooled += v == FPS_NUMBER || v == FPS_RANGE; } }
    CHECK(fooled > 0 && fooled * 10 < 2 * RUNS);
}

static void test_order(void)
{
    static const int side[2][4] = {{0, 1, 1, 0}, {0, 1, 1, 0}};
    for (int wanted = 0; wanted < 4; ++wanted) {
        const int pairs = (wanted & 1) + (wanted >> 1);
        double now = 100.0, begin = now, left = 1e9, changed = now;
        int steps = 0, last = -1, go;
        CHECK(fps_start(&test, wanted, now) == (wanted != 0) && test.on == (wanted != 0) && fps_leading(&test) == (wanted != 0));
        if (!wanted) { CHECK(fps_side(&test, 0) == -1 && fps_side(&test, 1) == -1 && fps_left(&test) == 0.0 && fps_frame(&test, now, 0, 0) == 0); continue; }
        CHECK(fabs(fps_left(&test) - (pairs * 20.0 + 4.0)) < 1e-9);
        do {
            const int pair = test.pair, at = pair * 4 + test.step;
            CHECK(fps_side(&test, pair) == side[pair][test.step] && fps_side(&test, !pair) == -1 && (wanted >> pair & 1));
            if (at != last) { if (last >= 0) CHECK(fabs(now - changed - (steps == 1 ? 9.0 : 5.0)) < 0.03); last = at; changed = now; ++steps; }
            CHECK(fps_left(&test) < left && fabs(fps_left(&test) + now - begin - pairs * 20.0 - 4.0) < 0.2);
            if (fabs(now - begin - 5.0) > 0.01) CHECK(fps_leading(&test) == (now - begin < 5.0));
            left = fps_left(&test);
            now += 0.02;
        } while ((go = fps_frame(&test, now, 0.0, 1)) == 1);
        CHECK(go == 0 && steps == 4 * pairs && now - begin < 45.0 && !test.on && fps_left(&test) == 0.0 && fps_side(&test, 0) == -1 && fps_side(&test, 1) == -1);
        for (int p = 0; p < 2; ++p) CHECK(test.result[p].done == (wanted >> p & 1));
        for (int p = 0; p < 2; ++p) if (test.result[p].done) for (int i = 0; i < 4; ++i) CHECK(fabs(test.result[p].rate[i / 2][i % 2] - 50.0) < 0.001);
    }
}

static void test_limits(void)
{
    const Scene quiet = {"", 27.5, 6.5, 1.5, .03, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    Scene s = quiet;
    char line[400];
    int held;
    seed = 777;
    /* the graphics card needs the frame, half of it, something between, nothing, more than there is, or no number at all */
    fly(&quiet, 0.94, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_CARD && !held && fabs(fps_card(&test) - 0.94) < 0.001);
    fps_line(&test, line, sizeof line); CHECK(strstr(line, "cabin Always ") == line && strstr(line, "; screens Full ") && strstr(line, " %; graphics card 94 % of a frame") && !strstr(line, "held"));
    fly(&quiet, 0.55, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_PROCESSOR);
    fly(&quiet, 0.78, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_UNKNOWN && fps_card(&test) > 0.7);
    fly(&quiet, 1.05, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_CARD && fps_card(&test) == 1.0);
    fly(&quiet, 0.0, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_UNKNOWN); fps_line(&test, line, sizeof line); CHECK(!strstr(line, "graphics"));
    fly(&quiet, 1.6, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_UNKNOWN);
    fly(&quiet, 0.001, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_UNKNOWN);
    fly(&quiet, NAN, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_UNKNOWN && fps_card(&test) == 0.0);
    fly(&quiet, 5000, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_UNKNOWN);
    /* a number in some of the frames only: those may be the ones that say little about the others */
    for (int every = 5; every < 40; every += 30) {
        double now = 0.0;
        int i = 0;
        fps_start(&test, 1, now);
        while (fps_frame(&test, now += 0.0274, ++i % every ? 0.026 : 0.0, 1) == 1) { }
        CHECK(fps_limit(&test, &held) == (every < 10 ? FPS_LIMIT_UNKNOWN : FPS_LIMIT_CARD));
    }
    /* the monitor holds it: said, and nothing about the graphics card, which only waits */
    for (int k = 0; k < 6; ++k) {
        static const double beat[] = {60, 30, 120, 59.94, 59.88, 143.98};
        s.sync = beat[k]; s.rest = 600 / beat[k]; s.cabin = 60 / beat[k];
        fly(&s, 0.5, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_HELD && held == (int)(beat[k] + 0.5));
        fps_line(&test, line, sizeof line); snprintf(line + 300, 60, "; held at %d", held); CHECK(strstr(line, line + 300) && strstr(line, "no difference"));
        for (int p = 0; p < 2; ++p) { const FpsResult r = fps_result(&test.result[p]); CHECK(r.verdict == FPS_SAME && fabs(r.rate[0] / beat[k] - 1) < 0.01 && fabs(r.rate[1] / beat[k] - 1) < 0.01); }
    }
    s = quiet; s.sync = 60; s.rest = 14; s.cabin = 7.5; fly(&s, 0.94, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_HELD && held == 60);      /* 30 with the cabin, 60 without */
    /* a limit set to a rate that a monitor may have, and to others: 59 is not 60 */
    for (int k = 0; k < 6; ++k) {
        static const int limit[][2] = {{30, 30}, {40, 40}, {60, 60}, {59, 0}, {61, 0}, {42, 0}};
        s = quiet; s.rest = 10; s.cabin = 3; s.limit = limit[k][0];
        fly(&s, 0.6, 1e9); CHECK((fps_limit(&test, &held) == FPS_LIMIT_HELD) == (limit[k][1] > 0) && held == limit[k][1]);
    }
    /* pictures that miss the beat now and then, or every other time: the graphics card's share is no sign of the processor then */
    s = quiet; s.sync = 60; s.rest = 10; s.cabin = 2; s.hiccups = 60 * 2.5; s.hiccup_ms = 9;
    fly(&s, 0.5, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_HELD && held == 60 && fps_result(&test.result[0]).rate[1] < 59.9);
    jitter_ms = 1.0; { int seen = 0; for (int run = 0; run < 40; ++run) { fly(&s, 0.5, 1e9); seen += fps_limit(&test, &held) == FPS_LIMIT_HELD && held == 60; } CHECK(seen >= 37); } jitter_ms = 0.3;
    s = quiet; s.sync = 60; s.rest = 15.9; s.cabin = 1; s.screens = 0.3; s.noise = 0.05;
    fly(&s, 0.6, 1e9); CHECK(fps_limit(&test, &held) == FPS_LIMIT_UNKNOWN && !held && fps_result(&test.result[0]).rate[1] < 55);
    s.rest = 15.5; s.cabin = 6; s.noise = 0.04;          /* 30 with the cabin; that the monitor holds it "at 30" would be odd beside a row that says 50 */
    fly(&s, 0.6, 1e9); CHECK(fps_limit(&test, &held) != FPS_LIMIT_PROCESSOR && held != 30 && fps_result(&test.result[0]).rate[0] < 30.1 && fps_result(&test.result[0]).rate[1] > 50);
    /* a quiet scene that is on such a rate by accident: nothing holds it. With a monitor that does: seen every time, also when X-Plane calls
     * the plugins at quite different moments of the frames */
    for (int k = 0; k < 6; ++k) {
        static const double unrest[] = {.005, .01, .02}, beat[] = {60, 30, 59.94};
        int accident = 0, seen = 0;
        s = quiet; s.noise = unrest[k % 3]; s.wander = .003; s.memory = 10; jitter_ms = k < 3 ? 0.3 : 1.0;
        for (int run = 0; run < 2 * RUNS; ++run) {
            s.rest = 1000.0 / (18.0 * pow(6.0, chance())); s.cabin = 0.2 * s.rest * chance(); s.screens = 0.06 * s.rest * chance();
            fly(&s, 0.94, 1e9); accident += fps_limit(&test, &held) == FPS_LIMIT_HELD;
        }
        s.sync = beat[k % 3];
        for (int run = 0; run < RUNS / 4; ++run) {
            s.rest = 1000.0 / s.sync * (0.55 + 0.3 * chance()); s.cabin = 0.1 * s.rest * chance(); s.screens = 0.03 * s.rest * chance();
            fly(&s, 0.7, 1e9); seen += fps_limit(&test, &held) == FPS_LIMIT_HELD && held == lround(s.sync);
        }
        if (accident > RUNS / 25 || seen < RUNS / 4 * 96 / 100) { ++bad; printf("noise of %.1f %%: held %d times of %d by accident, %d of %d by the monitor\n", s.noise * 100, accident, 2 * RUNS, seen, RUNS / 4); }
        ++checks;
    }
    jitter_ms = 0.3;
}

static void test_ends(void)
{
    double now = 10.0;
    char line[400];
    /* X-Plane stands still: a menu, a load, or a clock that is none */
    static const double jumps[] = {2.5, -1.0, NAN};
    for (int k = 0; k < 3; ++k) {
        fps_start(&test, 3, now = 10.0);
        for (int i = 0; i < 1100; ++i) CHECK(fps_frame(&test, now += 0.025, 0.02, 1) == 1);
        CHECK(fps_frame(&test, now + jumps[k], 0.02, 1) == -1 && !test.on && fps_side(&test, 1) == -1 && fps_side(&test, 0) == -1 && test.result[0].done && !test.result[1].done);
        CHECK(fps_result(&test.result[0]).verdict == FPS_SAME && fps_result(&test.result[1]).verdict == FPS_UNCERTAIN);            /* the finished half stays */
        fps_line(&test, line, sizeof line); CHECK(!strcmp(line, "cabin Always 40.0 40.0, Automatic 40.0 40.0: no difference; held at 40; graphics card 80 % of a frame"));
    }
    fps_start(&test, 3, 0.0); fps_line(&test, line, sizeof line); CHECK(!strcmp(line, "nothing measured"));
    /* Automatic drew the cabin as well, the cockpit door is open: that is no result about the cabin */
    fps_start(&test, 1, now = 0.0); while (fps_frame(&test, now += 0.025, 0, 0) == 1) { }
    CHECK(fps_result(&test.result[0]).verdict == FPS_ALIKE); fps_line(&test, line, sizeof line); CHECK(strstr(line, "Automatic drew the cabin as well"));
    /* 3 frames a second, and a step that was one single hiccup after the other */
    fps_start(&test, 1, now = 0.0); while (fps_frame(&test, now += 0.33, 0, 1) == 1) { }
    CHECK(test.result[0].done && test.result[0].broken && fps_result(&test.result[0]).verdict == FPS_UNCERTAIN);
    fps_start(&test, 1, now = 0.0); for (int i = 0; fps_frame(&test, now += test.step == 1 && i % 10 == 0 ? 0.3 : 0.025, 0, 1) == 1; ++i) { }
    CHECK(test.result[0].broken && fps_result(&test.result[0]).verdict == FPS_UNCERTAIN); fps_line(&test, line, sizeof line); CHECK(strstr(line, "not certain"));
    /* more frames than there is room for: the step ends earlier */
    fps_start(&test, 1, now = 0.0); while (fps_frame(&test, now += 0.0005, 0, 1) == 1) { }
    CHECK(test.result[0].done && !test.result[0].broken && fabs(fps_result(&test.result[0]).rate[0] - 2000.0) < 1.0);
    /* a difference in the other direction is said as it is */
    fps_start(&test, 2, now = 0.0); while (fps_frame(&test, now += fps_side(&test, 1) == FPS_LESS ? 0.0275 : 0.025, 0, 1) == 1) { }
    CHECK(fps_result(&test.result[1]).verdict == FPS_NUMBER); fps_line(&test, line, sizeof line); CHECK(strstr(line, "20 a second 36.4 36.4: -9 %"));
}

int main(void)
{
    test_order();
    test_scenes();
    test_blind_spot();
    test_limits();
    test_ends();
    if (bad) { printf("%d of %d checks failed\n", bad, checks); return 1; }
    printf("frame rate test: %d checks passed\n", checks);
    return 0;
}
