/* SPDX-License-Identifier: GPL-3.0-or-later
 * The jet bridges of an airport for the tests of the checker, written from docs/JET_BRIDGES.md and not from the code under test: where every bridge
 * REALLY is, openSAM's states, half second loop, times, values and traps, and X-Plane's own bridges that answer nobody. */
#ifndef TEST_JETWAY_WORLD_H
#define TEST_JETWAY_WORLD_H
#include <math.h>
#include <string.h>

enum { W_IDLE, W_CAN, W_CANT, W_DOCKING, W_DOCKED, W_UNDOCKING };
typedef struct {
    /* the stand and what is installed */
    int sam;                     /* 0 openSAM is not there */
    int managed;                 /* X-Plane's own bridges are openSAM's */
    int own[2];                  /* openSAM can choose a bridge for M1L, M2L */
    int xp[2];                   /* X-Plane's own bridges for M1L, M2L (they stand still when they are openSAM's) */
    int row;                     /* a row 1500 within 28 m of the stand: openSAM guesses when it has chosen none */
    int arrives;                 /* it presses its toggle by itself after a landing */
    int api;                     /* 5.6: opensam/api/jw/state, and presses it cannot use go on to X-Plane also when managed */
    int stubborn;                /* its guess says "docked" after every press, also after the one that sent the bridge away */
    int deaf;                    /* it takes no order at all */
    double go[2], back[2];       /* seconds from the order to the door and home, for M1L, M2L */
    /* how it stands */
    int state, dark, dock, undock, toggle, pressed;          /* dark: it takes the beacon for off */
    double p[2], x[2];           /* where the bridges are, 0 parked .. 1 at the door: openSAM's, X-Plane's */
    int out, guess;              /* X-Plane's were called; openSAM's guess of it */
    double loop, off, on, t, since, guessed, ground, px, pz;
    /* what happened */
    int orders, early;           /* orders openSAM got; to dock within 10 s of the beacon: together with its own press the bridges would turn round at once */
    int docks, undocks, presses, quick;      /* quick: undocked in the second it had docked, the trap of two orders */
} World;

static inline void w_init(World *w)      /* the owner's installation at a stand with a bridge for each door, the longest ways of the 942 stands */
{
    memset(w, 0, sizeof *w);
    w->sam = w->managed = w->own[0] = w->own[1] = w->row = 1;
    w->go[0] = 46.0; w->go[1] = 57.0; w->back[0] = 49.0; w->back[1] = 40.0;
    w->guessed = w->off = 1e6; w->dark = 1; w->ground = 100.0;
}
static inline int w_docked(const World *w, int door) { return w->sam && w->own[door] && (w->state == W_DOCKING || w->state == W_DOCKED) && w->p[door] >= 1.0; }
static inline int w_chosen(const World *w) { return w->state == W_IDLE || w->state == W_CANT ? 0 : w->own[0] + w->own[1]; }
static inline void w_xplane(World *w) { ++w->presses; w->out = !w->out; }      /* the press reaches X-Plane: every bridge turns round */
static inline void w_guess(World *w) { w->guess = w->stubborn || !w->guess; w->guessed = 0.0; }
/* sim/ground_ops/jetway, pressed by anybody. openSAM's handler comes first */
static inline void w_toggle(World *w)
{
    if (!w->sam) { w_xplane(w); return; }
    if (w->state == W_CAN || w->state == W_DOCKED) { w->toggle = 1; return; }
    if (w->managed && !w->api) return;                               /* dropped without a word */
    if (w->row) w_guess(w);
    w_xplane(w);
}
static inline void w_order(World *w, int dock)                       /* openSAM/dock_jwy, openSAM/undock_jwy */
{
    ++w->orders;
    if (dock && w->off < 10.0) ++w->early;
    if (w->deaf) return;
    if (w->state == W_CAN || w->state == W_DOCKED) { *(dock ? &w->dock : &w->undock) = 1; return; }
    if (w->row) w_toggle(w);
}
static inline double w_go(double p, double dt, double seconds, int come) { return come ? fmin(1.0, p + dt / seconds) : fmax(0.0, p - dt / seconds); }
/* dt: seconds of the simulator. beacon: the switch */
static inline void w_step(World *w, double dt, int beacon, int ground, double px, double pz)
{
    int i, all = 1;
    for (i = 0; i < 2; ++i) if (w->xp[i]) w->x[i] = w_go(w->x[i], dt, w->go[i], w->out);
    w->off = beacon ? 0.0 : w->off + dt; w->on = beacon ? w->on + dt : 0.0; w->ground = ground ? w->ground + dt : 0.0;
    w->guessed += dt;
    if (!w->sam) return;
    if (w->off >= 3.0) w->dark = 1;
    if (w->on >= 0.5) { w->dark = 0; w->pressed = 0; }
    if (w->arrives && !w->pressed && w->off >= 8.5 && w->off < 20.0) { w->pressed = 1; w_toggle(w); }
    w->since += dt;
    if (w->state == W_DOCKING || w->state == W_UNDOCKING)
        for (i = 0; i < 2; ++i) if (w->own[i]) {                     /* door 2's bridge first, door 1's five seconds later; on the way back the bellows first */
            const double wait = (i == 0 && w->own[1] ? 5.0 : 0.0) + (w->state == W_DOCKING ? 0.0 : 2.5);
            if (w->since > wait) w->p[i] = w_go(w->p[i], dt, (w->state == W_DOCKING ? w->go[i] : w->back[i]) - wait, w->state == W_DOCKING);
        }
    if ((w->loop += dt) < 0.5) return;
    w->loop = 0.0;
    switch (w->state) {
    case W_IDLE:
        w->dock = w->undock = w->toggle = 0;
        if (w->ground >= 10.0 && w->dark) { w->state = w->own[0] || w->own[1] ? W_CAN : W_CANT; w->px = px; w->pz = pz; }
        break;
    case W_CANT: if (!w->dark || !ground) w->state = W_IDLE; break;
    case W_CAN:
        if (!w->dark || !ground || hypot(px - w->px, pz - w->pz) > 1.0) { w->state = W_IDLE; break; }
        if (w->dock) w->dock = 0; else if (w->toggle) w->toggle = 0; else break;      /* the second flag stands when the first was set */
        w->state = W_DOCKING; w->since = 0.0; ++w->docks;
        break;
    case W_DOCKING:                                                  /* neither beacon nor order nor a rolling aircraft stops it */
        for (i = 0; i < 2; ++i) all &= !w->own[i] || w->p[i] >= 1.0;
        if (all) { w->state = W_DOCKED; w->t = 0.0; }
        break;
    case W_DOCKED:
        w->t += 0.5;
        if (w->undock) w->undock = 0; else if (w->toggle) w->toggle = 0; else if (w->dark && ground && hypot(px - w->px, pz - w->pz) <= 1.0) break;
        w->state = W_UNDOCKING; w->since = 0.0; ++w->undocks; w->quick += w->t <= 1.0 && w->dark;
        break;
    default:
        for (i = 0; i < 2; ++i) all &= w->p[i] <= 0.0;
        if (all) w->state = W_IDLE;
        break;
    }
}
static inline int w_number(const World *w) { return !w->dark ? 0 : w_chosen(w) ? w_chosen(w) : w->row; }
static inline int w_status(const World *w)
{
    if (!w->dark) return 0;
    switch (w->state) {
    case W_CAN: return 1;
    case W_DOCKED: return 2;
    case W_DOCKING: case W_UNDOCKING: return -1;
    default: return !w->row ? 0 : w->guessed < 15.0 ? -1 : w->guess ? 2 : 1;
    }
}
static inline int w_api(const World *w) { static const int code[6] = {1, 4, 8, 5, 6, 7}; return w->api ? code[w->state] : -1; }
/* Is a bridge out, or on its way? Anybody's */
static inline double w_out(const World *w, int door) { return fmax(w->own[door] ? w->p[door] : 0.0, w->xp[door] ? w->x[door] : 0.0); }
static inline int w_any_out(const World *w) { return w_out(w, 0) > 0.0 || w_out(w, 1) > 0.0; }
#endif
