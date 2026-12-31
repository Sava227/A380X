/* SPDX-License-Identifier: GPL-3.0-or-later
 * An openSAM for the tests of the jet bridges: its states, times, values and traps as docs/JET_BRIDGES.md describes them (openSAM 5.5, read in its source). */
#ifndef TEST_OPENSAM_MOCK_H
#define TEST_OPENSAM_MOCK_H
#include <math.h>
#include <string.h>

enum { OS_IDLE, OS_CAN, OS_CANT, OS_DOCKING, OS_DOCKED, OS_UNDOCKING };
typedef struct {
    /* the stand and the settings */
    int managed;                 /* X-Plane's own bridges are openSAM's */
    int bridges, door[2];        /* bridges it can choose, and the door of each: 0 M1L, 1 M2L */
    double time[2], back;        /* seconds from the order to the door, and all the way back */
    int row;                     /* the stand has a row 1500: with no bridge of its own openSAM guesses */
    int arrives;                 /* it presses its toggle by itself after a landing */
    int deaf;                    /* it takes no order to leave */
    /* what it does */
    int state, beacon, dock, undock, toggle, pressed, guess, docked[2];
    double loop, off, on, dark, since, guessed, x, z;      /* dark: since it took the beacon for off */
    int docks, undocks, dropped, passed_on;      /* orders that had an effect, that had none, that went on to X-Plane */
} OpenSam;

static inline void os_init(OpenSam *o)
{
    memset(o, 0, sizeof *o);
    o->managed = 1; o->bridges = 2; o->door[0] = 1; o->door[1] = 0; o->time[0] = 31.0; o->time[1] = 34.0; o->back = 25.0; o->row = 1; o->beacon = 1;
}
static inline int os_take(int *flag) { const int set = *flag; *flag = 0; return set; }      /* a request is thrown away as it is read */

static inline void os_step(OpenSam *o, double dt, int beacon_switch, int ground, double x, double z)
{
    int i, all = 1;
    o->off = beacon_switch ? 0.0 : o->off + dt; o->on = beacon_switch ? o->on + dt : 0.0;
    if (o->off >= 3.0) o->beacon = 0;
    if (o->on >= 0.5) { o->beacon = 1; o->pressed = 0; }
    o->dark = o->beacon ? 0.0 : o->dark + dt;
    if (o->arrives && !o->pressed && o->off >= 8.5) { o->pressed = 1; if (o->state == OS_CAN || o->state == OS_DOCKED) o->toggle = 1; }
    o->since += dt; o->guessed += dt; o->loop += dt;
    if (o->loop < 0.5) return;
    o->loop = 0.0;
    switch (o->state) {
    case OS_IDLE:
        o->dock = o->undock = o->toggle = 0;
        if (ground && !o->beacon) { o->state = o->bridges ? OS_CAN : OS_CANT; o->x = x; o->z = z; }
        break;
    case OS_CANT: if (o->beacon || !ground) o->state = OS_IDLE; break;
    case OS_CAN:
        if (o->beacon || !ground || hypot(x - o->x, z - o->z) > 1.0) o->state = OS_IDLE;
        else if (os_take(&o->dock) || os_take(&o->toggle)) { o->state = OS_DOCKING; o->since = 0.0; ++o->docks; }      /* the second flag stands when the first was set */
        break;
    case OS_DOCKING:
        for (i = 0; i < o->bridges; ++i) if (o->since >= o->time[i]) o->docked[o->door[i]] = 1; else all = 0;
        if (all) o->state = OS_DOCKED;
        break;
    case OS_DOCKED:
        if (os_take(&o->undock) || os_take(&o->toggle) || o->beacon || hypot(x - o->x, z - o->z) > 1.0) {
            o->state = OS_UNDOCKING; o->since = 0.0; o->docked[0] = o->docked[1] = 0; ++o->undocks;
        }
        break;
    default: if (o->since >= o->back) o->state = OS_IDLE; break;
    }
}
/* openSAM/dock_jwy, undock_jwy: only in the right state; else it tries X-Plane's toggle, which it drops itself when the bridges are its own */
static inline void os_order(OpenSam *o, int dock)
{
    if (o->state == (dock ? OS_CAN : OS_DOCKED)) { if (dock) o->dock = 1; else if (!o->deaf) o->undock = 1; }
    else if (o->row && !o->managed) { ++o->passed_on; o->guess = !o->guess; o->guessed = 0.0; }
    else ++o->dropped;
}
static inline int os_guess(const OpenSam *o) { return !o->row ? 0 : o->guessed < 15.0 && o->passed_on ? -1 : o->guess ? 2 : 1; }
static inline int os_number(const OpenSam *o) { return o->beacon ? 0 : o->state != OS_IDLE && o->state != OS_CANT ? o->bridges : o->row; }
static inline int os_status(const OpenSam *o)
{
    if (o->beacon) return 0;
    return o->state == OS_CAN ? 1 : o->state == OS_DOCKED ? 2 : o->state == OS_DOCKING || o->state == OS_UNDOCKING ? -1 : os_guess(o);
}
static inline int os_api(const OpenSam *o)      /* opensam/api/jw/state, 5.6 and later */
{
    static const int code[6] = {0, 4, 8, 5, 6, 7};
    return code[o->state];
}
#endif
