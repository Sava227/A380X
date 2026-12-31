/* SPDX-License-Identifier: GPL-3.0-or-later
 * The jet bridge follower (a380x_jetway.h) against airports whose bridges are slow, silent or somebody else's (test_jetway_world.h): what the pilot pressed
 * last is what happens in the end, no door opens without a bridge, nobody is told "away" while a bridge stands at the aircraft. */
#include <stdio.h>
#include <stdlib.h>
#include "a380x_jetway.h"
#include "test_jetway_world.h"

static long checks, failed;
#define CHECK(c) do { static int said; ++checks; if (!(c)) { ++failed; if (said++ < 2) printf("%s:%d: %s\n", __func__, __LINE__, #c); } } while (0)

/* The aircraft and its pilot around the follower */
typedef struct {
    World w; Jet j; JetIn in;
    double door[JET_DOORS], poll, x, clock, frame, rate, ordered;      /* ordered: seconds since our last order to come */
    int want[JET_DOORS], beacon, paused, told, seen;      /* told: our handler sees the presses that openSAM passes on; seen: so many */
    /* seen since the start of the scene */
    int into_void, away_early, notices, hasty; double upper_start, first_open[JET_DOORS], called;
    JetText answer;
} Scene;

static Scene *scene(int sam, int managed, int own1, int own2, int xp1, int xp2)
{
    static Scene s;
    memset(&s, 0, sizeof s);
    w_init(&s.w); jet_init(&s.j);
    s.w.sam = sam; s.w.managed = managed; s.w.own[0] = own1; s.w.own[1] = own2; s.w.xp[0] = xp1; s.w.xp[1] = xp2; s.w.row = own1 || own2 || xp1 || xp2;
    s.in.ground = s.in.standing = 1; s.in.api = -1; s.in.rows = s.w.row ? own1 + own2 + xp1 + xp2 : 0; s.in.reach[0] = own1 || xp1; s.in.reach[1] = own2 || xp2;
    s.in.need[0] = 32.0; s.in.need[1] = 38.0; s.in.upper = 1; s.in.drawer = 1; s.in.plan = 1; s.in.together = 1; s.in.hold = 20.0; s.in.all = 30.0;
    s.frame = 0.05; s.rate = 1.0; s.told = 1; s.upper_start = s.first_open[0] = s.first_open[1] = s.first_open[2] = -1.0;
    return &s;
}
static void look(Scene *s)
{
    int i;
    s->in.sam = s->w.sam; s->in.managed = s->w.managed; s->in.number = w_number(&s->w); s->in.status = w_status(&s->w); s->in.api = w_api(&s->w);
    for (i = 0; i < 2; ++i) s->in.docked[i] = w_docked(&s->w, i);
    s->in.beacon = s->beacon; s->in.x = s->x;
    if (s->w.sam && s->told) s->in.presses = s->w.presses - s->seen;
    s->seen = s->w.presses;
    for (i = 0; i < JET_DOORS; ++i) s->in.door[i] = s->door[i];
}
static void act(Scene *s)
{
    int i;
    if (s->j.order == JET_ASK_DOCK) { w_order(&s->w, 1); s->ordered = s->clock; }
    if (s->j.order == JET_ASK_UNDOCK) w_order(&s->w, 0);
    if (s->j.order == JET_ASK_TOGGLE) w_toggle(&s->w);
    if ((s->j.order == JET_ASK_UNDOCK || (s->j.order == JET_ASK_TOGGLE && !s->j.count)) &&      /* they are sent away: doors shut, ours out of their way */
        ((w_out(&s->w, 0) >= 1.0 && s->door[0] > JET_SHUT) || (w_out(&s->w, 1) >= 1.0 && s->door[1] > JET_SHUT) || (s->j.t > 0.0 && (s->door[2] > JET_SHUT || !s->in.together)))) ++s->hasty;
    if (s->j.answer) { s->answer = s->j.answer; ++s->notices; }
    for (i = 0; i < JET_DOORS; ++i) {
        if (s->j.close >> i & 1u) s->want[i] = 0;
        if (!(s->j.open >> i & 1u)) continue;
        s->want[i] = 1;
        if (s->first_open[i] < 0.0) s->first_open[i] = s->clock;
        if (i < 2 && s->w.sam && (s->w.managed || s->w.own[i]) && w_out(&s->w, i) < 1.0) ++s->into_void;
    }
}
static void run(Scene *s, double seconds)      /* of the clock */
{
    const double end = s->clock + seconds;
    int i;
    while (s->clock < end - 1e-9) {
        const double dt = s->paused ? 0.0 : s->frame * s->rate;
        s->clock += s->frame;
        w_step(&s->w, dt, s->beacon, s->in.ground, s->x, 0.0);
        for (i = 0; i < JET_DOORS; ++i) s->door[i] = s->want[i] ? fmin(1.0, s->door[i] + dt / 8.0) : fmax(0.0, s->door[i] - dt / 8.0);
        jet_move(&s->j, dt, s->door[JET_U1]);
        if (s->upper_start < 0.0 && s->j.t > 0.0) s->upper_start = s->clock;
        s->in.dt += dt; s->in.clock += dt > 0.0 ? s->frame : 0.0; s->poll += s->frame;
        if (s->poll < 0.2) continue;
        s->poll = 0.0;
        look(s); jet_poll(&s->j, &s->in); act(s);
        s->in.dt = s->in.clock = 0.0; s->in.presses = 0;
        if (s->j.stage == JET_AWAY && s->w.sam && w_any_out(&s->w)) ++s->away_early;
    }
}
static JetText call(Scene *s) { look(s); s->seen -= s->in.presses * (s->w.sam && s->told); s->called = s->clock; return jet_call(&s->j, &s->in); }
static void send(Scene *s) { jet_send(&s->j); }
static void somebody(Scene *s) { if (!s->w.sam) ++s->in.presses; w_toggle(&s->w); }      /* presses X-Plane's toggle */

/* "Away" pressed before openSAM has shown that it took our order: the last press counts */
static void test_away_right_after_the_order(void)
{
    double after;
    for (after = 0.0; after < 1.01; after += 0.1) {
        Scene *s = scene(1, 1, 1, 1, 0, 0);
        run(s, 20.0); call(s);
        while (!s->w.orders) run(s, s->frame);
        run(s, after); send(s);
        run(s, 240.0);
        CHECK(!w_any_out(&s->w) && s->w.state == W_CAN);
        CHECK(s->j.stage == JET_AWAY && s->j.wish == 0);
        CHECK(s->away_early == 0 && s->into_void == 0);
        CHECK(s->door[0] == 0.0 && s->door[1] == 0.0 && s->door[2] == 0.0);
    }
}
/* The beacon goes on while they are still coming: openSAM lets them arrive and takes them back. Until the last one is home nobody may be told "away" */
static void test_beacon_while_they_come(void)
{
    double at;
    for (at = 0.5; at < 110.0; at += 3.5) {
        Scene *s = scene(1, 1, 1, 1, 0, 0);
        run(s, 20.0); call(s);
        while (s->w.state != W_DOCKING) run(s, s->frame);
        run(s, at); s->beacon = 1; run(s, 300.0);
        CHECK(!w_any_out(&s->w));
        CHECK(s->away_early == 0);
        CHECK(s->j.stage == JET_AWAY);
        CHECK(s->into_void == 0 && s->door[0] == 0.0 && s->door[1] == 0.0 && s->door[2] == 0.0 && jet_parked(&s->j));
    }
}
/* X-Plane alone: pressed again and again, from both tablets. The count is corrected only when it says "there" and the pilot says "none here" */
static void test_pressed_many_times(void)
{
    int times;
    double pause;
    for (times = 2; times <= 10; ++times) for (pause = 0.0; pause < 2.5; pause += 0.4) {
        Scene *s = scene(0, 0, 0, 0, 1, 1);
        int i;
        run(s, 20.0);
        for (i = 0; i < times; ++i) { call(s); run(s, pause); }
        run(s, 100.0);
        CHECK(s->w.presses == 1 && s->w.x[0] >= 1.0 && s->w.x[1] >= 1.0);
        CHECK(s->j.count == 1 && s->j.stage == JET_CALLED);
        CHECK(s->door[0] == 1.0 && s->door[1] == 1.0);
    }
    {   /* a finger that taps twice is one press; a real second one corrects, without a press of X-Plane's toggle */
        Scene *s = scene(0, 0, 0, 0, 1, 1);
        run(s, 20.0); call(s); run(s, 90.0);
        call(s); run(s, 0.2); call(s); run(s, 0.4);
        CHECK(s->j.count == 1 && s->j.text == JT_COUNT);
        run(s, 3.0); call(s); run(s, 0.4);
        CHECK(s->j.count == 0 && s->j.text == JT_COUNTED && s->w.presses == 1);
    }
}
/* Nobody tells where X-Plane's bridges are: ours starts with them where there is room for all, else 60 s after the command (stand study, section 6) */
static void test_ours_waits_without_openSAM(void)
{
    int sam, together;
    for (sam = 0; sam < 2; ++sam) for (together = 0; together < 2; ++together) {
        Scene *s = scene(sam, 0, 0, 0, 1, 1);
        s->in.together = together;
        run(s, 20.0); call(s); run(s, 140.0);
        CHECK(s->w.x[0] >= 1.0 && s->w.x[1] >= 1.0);
        CHECK(s->upper_start > 0.0);
        if (together) CHECK(s->upper_start - s->called < 10.0); else CHECK(s->upper_start - s->called >= 60.0 && s->upper_start - s->called < 66.0);
        CHECK(s->j.at_door && s->door[2] == 1.0);
        CHECK(s->first_open[0] - s->called >= 32.0 && s->first_open[1] - s->called >= 38.0 && s->first_open[1] - s->called < 45.0);
    }
}
/* openSAM that leaves X-Plane's bridges alone (its setting is off, or it is an older one): it only guesses. After 15 s it says "docked", after another
 * press and 15 s "can dock"; the bridges of X-Plane know no beacon */
static void test_opensam_guesses(void)
{
    int stubborn, api;
    for (stubborn = 0; stubborn < 2; ++stubborn) for (api = 0; api < 2; ++api) {
        Scene *s = scene(1, 0, 0, 0, 1, 1);
        s->w.stubborn = stubborn; s->w.api = api;
        run(s, 20.0);
        CHECK(s->j.ab == JAB_CAN && s->j.door[0] == JET_D_CAN);
        call(s); run(s, 100.0);
        CHECK(s->w.presses == 1 && s->w.x[0] >= 1.0);
        CHECK(s->j.stage == JET_CALLED && s->door[0] == 1.0 && s->door[1] == 1.0 && s->door[2] == 1.0);
        s->beacon = 1; run(s, 120.0);                          /* they stay, and so do the doors */
        CHECK(s->w.x[0] >= 1.0 && s->j.stage == JET_CALLED && s->door[0] == 1.0 && s->j.at_door);
        send(s); run(s, 25.0);                                 /* .. until the pilot sends them */
        CHECK(s->door[0] < 0.01 && s->door[1] < 0.01 && s->door[2] < 0.01);
        run(s, 100.0);
        CHECK(s->w.presses == 2 && !w_any_out(&s->w) && s->j.stage == JET_AWAY);
        s->beacon = 0; run(s, 60.0);
        CHECK(s->w.presses == 2 && s->j.stage == JET_AWAY && s->door[0] == 0.0 && s->door[1] == 0.0);
        call(s); run(s, 100.0);
        CHECK(s->w.presses == 3 && s->w.x[0] >= 1.0 && s->j.stage == JET_CALLED && s->door[0] == 1.0);
        send(s); run(s, 70.0);
        CHECK(s->w.presses == 4 && s->j.stage == JET_LEAVING);
        run(s, 70.0);
        CHECK(!w_any_out(&s->w) && s->j.stage == JET_AWAY && s->w.presses == 4);
        CHECK(s->away_early == 0);
    }
    {   /* one bridge of a scenery is openSAM's all the same: it is told once it docks, and the beacon takes it away */
        Scene *s = scene(1, 0, 1, 0, 0, 0);
        s->in.rows = 0; s->in.reach[0] = 0; s->w.row = 0;
        run(s, 20.0); call(s); run(s, 90.0);
        CHECK(s->w.p[0] >= 1.0 && s->j.stage == JET_THERE && s->door[0] == 1.0 && s->into_void == 0);
        s->beacon = 1; run(s, 150.0);
        CHECK(!w_any_out(&s->w) && s->door[0] == 0.0 && s->j.stage == JET_AWAY && s->away_early == 0);
    }
}
/* What kept a door shut when its bridge arrived goes away: the door opens then */
static void test_door_opens_later(void)
{
    int why;
    for (why = 0; why < 3; ++why) {
        Scene *s = scene(1, 1, 1, 1, 0, 0);
        run(s, 20.0); call(s); run(s, 30.0);
        if (why == 0) s->in.emergency = 1; else if (why == 1) s->in.standing = 0; else s->in.tug = 1;      /* EMERGENCY OPS; a gust rocks the aircraft; the tug comes by itself */
        run(s, 60.0);
        CHECK(s->w.p[0] >= 1.0 && s->w.p[1] >= 1.0 && s->door[0] == 0.0 && s->door[1] == 0.0);
        s->in.emergency = 0; s->in.standing = 1; s->in.tug = 0;
        run(s, 60.0);
        CHECK(s->door[0] == 1.0 && s->door[1] == 1.0 && s->door[2] == 1.0);
        s->want[0] = 0; run(s, 20.0);                          /* once: the pilot may shut it */
        CHECK(s->door[0] == 0.0 && s->door[1] == 1.0);
    }
}
/* A press always gets an answer */
static void test_every_press_is_answered(void)
{
    Scene *s = scene(1, 1, 0, 0, 0, 0);                        /* no bridge */
    run(s, 30.0); s->notices = 0; call(s); run(s, 1.0);
    CHECK(s->notices == 1 && s->answer == JT_NO_BRIDGE);
    call(s); run(s, 1.0);
    CHECK(s->notices == 2 && s->answer == JT_NO_BRIDGE);

    s = scene(1, 1, 0, 0, 0, 0); s->w.row = 1; s->in.rows = 1;      /* a false promise */
    run(s, 30.0); s->notices = 0; call(s); run(s, 20.0);
    CHECK(s->notices == 1 && s->answer == JT_NO_REACH && s->j.stage == JET_AWAY);

    s = scene(1, 1, 1, 1, 0, 0);                               /* the beacon */
    s->beacon = 1; run(s, 30.0); s->notices = 0; call(s); run(s, 1.0);
    CHECK(s->notices == 1 && s->answer == JT_BEACON && s->j.stage == JET_WAITS);
    s->x = 5.0; run(s, 1.0);                                   /* .. and it rolls on: the call is over, and the pilot hears it */
    CHECK(s->notices == 2 && s->answer == JT_ROLLED_ON && s->j.stage == JET_AWAY);

    s = scene(0, 0, 0, 0, 0, 0);                               /* X-Plane alone, no bridge */
    run(s, 30.0); s->notices = 0; call(s); run(s, 1.0);
    CHECK(s->notices == 1 && s->answer == JT_NO_BRIDGE && s->w.presses == 0);

    s = scene(1, 1, 1, 1, 0, 0);                               /* it takes no orders */
    s->w.deaf = 1; run(s, 30.0); s->notices = 0; call(s); run(s, 30.0);
    CHECK(s->notices == 1 && s->j.stage == JET_AWAY && s->j.wish == 0);
}

/* Everything at every moment, at any frame rate. Whatever happened: one press and all are there, one more and all are away */
static unsigned seed;
static int dice(int n) { seed = seed * 1103515245u + 12345u; return (int)((seed >> 16) % (unsigned)n); }
static void test_dice(void)
{
    static const double frames[5] = {1.0 / 60.0, 0.03, 0.05, 0.11, 0.24};
    int game, i;
    for (game = 0; game < 4000; ++game) {
        Scene *s;
        int kind, lost = 0;
        seed = (unsigned)game * 7919u + 17u; dice(2);
        kind = dice(6);                                        /* openSAM with two bridges, with one, X-Plane's own under it, .. guessed with the handler or without, X-Plane alone, none */
        s = kind < 2 ? scene(1, dice(4) > 0, 1, kind == 0, 0, 0) : kind < 4 ? scene(1, 0, 0, 0, 1, dice(2)) : kind == 4 ? scene(0, 0, 0, 0, 1, dice(2)) : scene(1, 1, 0, 0, 0, 0);
        if (kind < 2 && !s->w.managed) s->w.row = s->in.rows = s->in.reach[0] = s->in.reach[1] = 0;      /* a scenery's own bridges have no rows 1500 */
        if (kind == 5) { s->w.row = dice(2); s->in.rows = s->w.row; }                           /* a false promise, or nothing */
        s->told = kind != 3; s->w.stubborn = dice(2); s->w.api = dice(3) == 0; s->w.arrives = dice(2) && s->told;
        for (i = 0; i < 2; ++i) { s->w.go[i] = 24.0 + dice(34); s->w.back[i] = 15.0 + dice(35); s->in.need[i] = 60.0; }
        s->in.together = dice(2); s->frame = frames[dice(5)]; s->beacon = dice(2);
        run(s, 0.3 * dice(60));
        for (i = 0; i < 40; ++i) {
            switch (dice(17)) {
            case 0: case 1: case 2:
                if (s->j.count && s->j.ab == JAB_THERE && s->w.out) break;      /* an honest pilot: he presses again only when none is at the door */
                call(s); if (dice(3) == 0) call(s);
                break;
            case 3: case 4: case 5: send(s); break;
            case 6: case 7: s->beacon = !s->beacon; break;
            case 8: if (kind != 3) somebody(s); break;
            case 9: s->paused = !s->paused; break;
            case 10: s->rate = dice(2) ? 16.0 : 1.0; break;
            case 11: s->in.emergency = !s->in.emergency; break;
            case 12: s->in.upper = !s->in.upper; break;
            case 13: s->want[dice(3)] = dice(2); break;
            case 14: s->in.tug = !s->in.tug; break;
            case 15: s->in.engines = !s->in.engines; break;
            default: if (dice(4) == 0) { s->x += 2.0; s->paused = 0; lost |= !s->w.sam || !s->w.managed; } jet_planned(&s->j); break;
            }
            run(s, dice(3) ? 0.05 * dice(60) : dice(90));
        }
        s->paused = s->beacon = s->in.emergency = s->in.tug = s->in.engines = 0; s->rate = 1.0; s->in.upper = 1; run(s, 300.0); jet_planned(&s->j);
        CHECK((lost || s->away_early == 0) && s->into_void == 0 && s->hasty == 0 && s->w.early == 0 && s->j.wish == 0);
        if (lost) continue;                                    /* it rolled, and nobody tells what X-Plane's bridges did */
        s->want[0] = s->want[1] = s->want[2] = 0;              /* opened by hand where no bridge was */
        send(s); run(s, 250.0);
        CHECK(!w_any_out(&s->w) && s->j.stage == JET_AWAY && jet_parked(&s->j) && s->door[0] == 0.0 && s->door[1] == 0.0 && s->door[2] == 0.0);
        s->notices = 0; call(s); run(s, 250.0);
        if (kind == 5) { CHECK(s->j.stage == JET_AWAY && s->notices == 1); continue; }
        CHECK((w_out(&s->w, 0) >= 1.0 || !(s->w.own[0] || s->w.xp[0])) && (w_out(&s->w, 1) >= 1.0 || !(s->w.own[1] || s->w.xp[1])));
        CHECK(s->door[0] == 1.0 && s->j.at_door && s->door[2] == 1.0 && s->notices == 0);
        send(s); run(s, 250.0);
        CHECK(!w_any_out(&s->w) && s->j.stage == JET_AWAY && s->door[0] == 0.0 && s->door[1] == 0.0 && s->door[2] == 0.0);
        CHECK(s->away_early == 0 && s->into_void == 0 && s->hasty == 0 && s->w.early == 0);
    }
}

int main(void)
{
    test_away_right_after_the_order();
    test_beacon_while_they_come();
    test_pressed_many_times();
    test_ours_waits_without_openSAM();
    test_opensam_guesses();
    test_door_opens_later();
    test_every_press_is_answered();
    test_dice();
    printf("%ld checks, %ld failed\n", checks, failed);
    if (!failed) printf("%ld checks passed\n", checks);
    return failed != 0;
}
