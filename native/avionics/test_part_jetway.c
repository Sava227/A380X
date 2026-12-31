/* SPDX-License-Identifier: GPL-3.0-or-later
 * The follower of the jet bridges (a380x_jetway.h) against an openSAM and an X-Plane that behave like the real ones: every order at every moment,
 * pauses, jumps, and rules that must hold in each frame. */
#include <stdio.h>
#include <stdlib.h>
#include "a380x_jetway.h"
#include "test_opensam_mock.h"

static int errors, checks;
static const char *scene = "";
#define CHECK(expr) do { ++checks; if (!(expr)) { if (++errors < 40) fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #expr, scene); } } while (0)

/* ---- The stand, the aircraft, X-Plane ---- */
typedef struct {
    Jet j; JetIn in; OpenSam os;
    double time, poll, rate, goal[3], was_t, lit;      /* lit: seconds the lamps of our bridge are on */
    int paused, sam;
    int called, undocked, toggles, opened[3], shut[3], disarmed, stairs_sent;      /* orders of the follower */
    double order_at, open_at[3];
    int watch;                   /* the rules are checked */
    int ours, closing_was;       /* door U1L was opened for our bridge; the follower was shutting it */
    int out, lets_go; double out_x;      /* X-Plane alone: its bridges are out; it takes them back when the aircraft rolls, or leaves them; where they were called */
} World;

static void start(World *w, int sam)
{
    memset(w, 0, sizeof *w);
    jet_init(&w->j); os_init(&w->os);
    w->sam = sam; w->rate = 1.0; w->watch = 1;
    w->in.ground = w->in.standing = 1;
    w->in.rows = 2; w->in.reach[0] = w->in.reach[1] = 1; w->in.need[0] = 30.0; w->in.need[1] = 40.0;
    w->in.upper = 1; w->in.drawer = 1; w->in.plan = 1; w->in.together = 1; w->in.hold = 30.0; w->in.all = 43.0;
    w->in.api = -1;
}
static int docked(const World *w, int door) { return w->os.docked[door]; }
static void rules(World *w)
{
    const Jet *j = &w->j;
    int i;
    if (!w->watch) return;
    CHECK(w->sam ? j->order != JET_ASK_TOGGLE : j->order != JET_ASK_DOCK && j->order != JET_ASK_UNDOCK);
    if (j->order == JET_ASK_DOCK) { CHECK(w->os.dark > 7.0); CHECK(!w->in.beacon); CHECK(w->in.standing || w->in.ground); }
    CHECK((j->open & j->close) == 0);
    for (i = 0; i < 2; ++i) if (j->open >> i & 1u) {                                   /* never a door without its bridge */
        if (w->sam && w->os.managed) CHECK(docked(w, i));
        else CHECK(j->since >= w->in.need[i] && w->in.reach[i] && (w->sam || w->out));
    }
    if (j->open >> JET_U1 & 1u) CHECK(j->t >= j->all && j->at_door && j->go);
    if (j->close >> JET_U1 & 1u && !w->closing_was) CHECK(j->t > 0.0 || w->was_t > 0.0 || j->go || w->ours);      /* a door that the pilot opened without our bridge is his */
    w->closing_was = j->close >> JET_U1 & 1u; w->ours = (w->ours || j->open >> JET_U1 & 1u) && !(w->in.door[2] <= JET_SHUT && !(j->open >> JET_U1 & 1u));
    if (w->in.emergency) CHECK(j->open == 0 && !j->disarm);
    if (j->order == JET_ASK_UNDOCK || (j->order == JET_ASK_TOGGLE && !j->count)) {      /* they leave: doors shut, ours out of their way */
        CHECK(w->in.door[0] <= JET_SHUT || !docked(w, 0)); CHECK(w->in.door[1] <= JET_SHUT || !docked(w, 1)); CHECK(w->in.door[2] <= JET_SHUT || j->t <= 0.0 || j->t < j->hold);
        CHECK(j->t <= 0.0 || (w->in.together && j->t < j->hold));
    }
    if (j->go && !w->in.together) CHECK(j->ab == JAB_THERE);
    CHECK(j->stage >= JET_AWAY && j->stage <= JET_CALLED && j->text < JT_TEXTS && jet_texts[j->text] != NULL);
    if (!j->told) CHECK(j->door[0] != JET_D_THERE && j->door[1] != JET_D_THERE && j->stage != JET_THERE);      /* what nobody knows is not said */
    if (j->door[JET_U1] == JET_D_THERE) CHECK(j->t >= j->all);
    if (j->wish > 0 && !w->in.replay) CHECK(j->stage == JET_WAITS && j->text != JT_NONE);
}
static void poll(World *w)
{
    JetIn *in = &w->in;
    int i;
    in->sam = w->sam; in->managed = w->os.managed;
    in->number = w->sam ? os_number(&w->os) : 0; in->status = w->sam ? os_status(&w->os) : 0;
    for (i = 0; i < 2; ++i) in->docked[i] = w->sam && w->os.docked[i];
    if (in->api >= 0) in->api = os_api(&w->os);
    if (in->presses & 1) { w->out = !w->out; w->out_x = in->x; }
    if (w->lets_go && fabs(in->x - w->out_x) > 1.0) w->out = 0;
    in->hold = in->plan > 0 ? 30.0 : -8.0; in->all = in->plan > 0 ? 43.0 : 0.0;           /* there are no times without a plan */
    jet_poll(&w->j, in);
    if (w->j.order == JET_ASK_TOGGLE) { w->out = !w->out; w->out_x = in->x; }
    if (w->j.fail == JT_COUNTED || !in->ground) w->out = 0;                             /* the pilot looks before he corrects the count */
    in->presses = 0; in->dt = in->clock = 0.0;
    rules(w);
    if (w->j.order) w->order_at = w->time;
    if (w->j.order == JET_ASK_DOCK) { ++w->called; os_order(&w->os, 1); }
    if (w->j.order == JET_ASK_UNDOCK) { ++w->undocked; os_order(&w->os, 0); }
    w->toggles += w->j.order == JET_ASK_TOGGLE;
    w->disarmed += w->j.disarm; w->stairs_sent += w->j.stairs_away;
    if (w->j.stairs_away) in->stairs = 0;
    for (i = 0; i < 3; ++i) {
        if (w->j.open >> i & 1u) { w->goal[i] = 1.0; ++w->opened[i]; w->open_at[i] = w->time; }
        if (w->j.close >> i & 1u) { w->shut[i] += w->goal[i] > 0.0; w->goal[i] = 0.0; }
    }
}
/* One frame of 1/20 s */
static void frame(World *w)
{
    const double dt = 0.05, sim = w->paused ? 0.0 : dt * w->rate;
    int i;
    w->time += dt;
    os_step(&w->os, dt, w->in.beacon, w->in.ground, w->in.x, w->in.z);                 /* it goes on in a pause */
    for (i = 0; i < 3; ++i) w->in.door[i] += fmax(-sim / 8.0, fmin(sim / 8.0, w->goal[i] - w->in.door[i]));
    if (!w->in.replay) jet_move(&w->j, sim, w->in.door[2]);
    if (w->watch) {
        const double moved = w->j.t - w->was_t;
        CHECK(fabs(moved) <= 1.6 * sim + 1e-9 || w->j.gone || w->j.air >= 1.0);
        if (fabs(moved) > 1e-9 && fmax(w->j.t, w->was_t) > w->j.hold + 1e-6 && !w->j.gone && w->j.t > 0.0) CHECK(w->in.door[2] <= JET_SHUT);      /* it never runs into an open door */
        if (fabs(moved) > 1e-9 && !w->j.gone && w->j.air < 1.0) CHECK(w->j.lamps);
        if (w->was_t <= 0.0 && moved > 0.0) CHECK(w->lit >= 1.8);                       /* nobody is surprised by it */
        w->lit = w->j.lamps ? w->lit + sim : 0.0;
    }
    w->was_t = w->j.t;
    w->in.dt += sim; w->in.clock += w->paused ? 0.0 : dt;
    w->poll += dt;
    if (w->poll >= 0.2 - 1e-9) { w->poll = 0.0; poll(w); w->was_t = w->j.t; }
}
static void run(World *w, double seconds) { int n = (int)(seconds / 0.05 + 0.5); while (n-- > 0) frame(w); }
static int until(World *w, JetStage stage, double most) { double t = 0.0; while (w->j.stage != stage && t < most) { frame(w); t += 0.05; } return w->j.stage == stage; }
static JetText call(World *w) { return jet_call(&w->j, &w->in); }
static int shows(const World *w, int m1, int m2, int u1) { return w->j.door[0] == (JetDoor)m1 && w->j.door[1] == (JetDoor)m2 && w->j.door[2] == (JetDoor)u1; }
static void settle(World *w) { w->in.beacon = 1; run(w, 20.0); w->in.beacon = 0; run(w, 20.0); }

/* ---- openSAM ---- */
static void test_opensam(void)
{
    World w;
    scene = "cold start, one press";
    start(&w, 1); run(&w, 2.0);
    CHECK(w.j.stage == JET_AWAY); CHECK(call(&w) == JT_NONE); run(&w, 1.0);
    CHECK(w.j.stage == JET_WAITS && w.j.text == JT_SOON && w.called == 0);
    CHECK(until(&w, JET_COMING, 12.0)); CHECK(w.called == 1 && w.disarmed == 1 && w.os.docks == 1);
    run(&w, 1.0); CHECK(shows(&w, JET_D_COMING, JET_D_COMING, JET_D_COMING)); CHECK(w.j.lamps && w.j.text == JT_NONE);
    run(&w, 28.0); CHECK(!w.opened[0] && !w.opened[1]);                                /* 15 s are not enough for anything */
    run(&w, 2.5); CHECK(w.opened[1] == 1 && !w.opened[0] && shows(&w, JET_D_COMING, JET_D_THERE, JET_D_COMING));
    run(&w, 3.0); CHECK(w.opened[0] == 1);
    CHECK(until(&w, JET_THERE, 20.0)); CHECK(w.opened[2] == 1 && shows(&w, JET_D_THERE, JET_D_THERE, JET_D_THERE) && w.j.text == JT_NONE && !w.j.lamps);
    CHECK(w.open_at[2] - w.order_at > 43.0 && w.open_at[2] - w.order_at < 48.0);
    run(&w, 600.0); CHECK(w.j.stage == JET_THERE && w.called == 1 && w.undocked == 0 && w.opened[0] == 1 && w.in.door[0] > 0.99);
    CHECK(call(&w) == JT_NONE); run(&w, 5.0); CHECK(w.called == 1 && w.j.stage == JET_THERE);      /* a second call does nothing */
    scene = "and away";
    w.time = 0.0; jet_send(&w.j); jet_send(&w.j); run(&w, 1.0);
    CHECK(w.j.stage == JET_LEAVING && w.shut[0] == 1 && w.shut[1] == 1 && w.shut[2] == 1 && w.undocked == 0 && w.j.t >= w.j.all);
    CHECK(shows(&w, JET_D_LEAVING, JET_D_LEAVING, JET_D_LEAVING));                      /* though the airport's still stand there */
    run(&w, 6.0); CHECK(w.undocked == 0 && w.j.t >= w.j.all);
    run(&w, 5.0); CHECK(w.j.t < w.j.all && w.j.lamps && w.undocked == 0);
    run(&w, 25.0); CHECK(w.undocked == 1 && w.j.stage == JET_LEAVING && shows(&w, JET_D_LEAVING, JET_D_LEAVING, JET_D_LEAVING));
    CHECK(until(&w, JET_AWAY, 90.0)); CHECK(shows(&w, JET_D_CAN, JET_D_CAN, JET_D_CAN)); CHECK(w.undocked == 1 && w.os.undocks == 1 && w.os.dropped == 0 && w.j.t <= 0.0 && !w.j.lamps);
    CHECK(w.order_at > 20.0 && w.order_at < 24.0);                                      /* doors 8 s, ours out of the last metres and off its canopy 13 s */
    run(&w, 5.0); CHECK(shows(&w, JET_D_CAN, JET_D_CAN, JET_D_CAN) && w.in.door[0] <= 0.0);
    scene = "and once more";
    CHECK(call(&w) == JT_NONE); run(&w, 1.0); CHECK(w.called == 2); CHECK(until(&w, JET_THERE, 60.0));

    scene = "ours waits for theirs, and leaves completely before them";
    start(&w, 1); w.in.together = 0; run(&w, 12.0); call(&w); run(&w, 20.0);
    CHECK(w.j.stage == JET_COMING && !w.j.go && w.j.text == JT_UP_TURN && w.j.door[2] == JET_D_CAN);
    CHECK(until(&w, JET_THERE, 90.0)); CHECK(w.open_at[2] - w.order_at > 34.0 + 43.0); run(&w, 10.0);
    w.time = 0.0; jet_send(&w.j); CHECK(until(&w, JET_AWAY, 120.0)); CHECK(w.order_at > 8.0 + 43.0);

    scene = "arrival: it presses by itself";
    start(&w, 1); w.os.arrives = 1; w.in.beacon = 1; w.in.engines = 1; run(&w, 30.0);
    CHECK(w.j.stage == JET_AWAY && w.j.text == JT_NONE);
    CHECK(call(&w) == JT_NONE); run(&w, 5.0); CHECK(w.j.stage == JET_WAITS && w.j.text == JT_BEACON && w.called == 0);
    w.in.beacon = 0; run(&w, 7.0); CHECK(w.j.text == JT_SOON);
    CHECK(until(&w, JET_COMING, 4.0)); run(&w, 3.0); CHECK(w.called == 0 && w.os.docks == 1);      /* nobody presses twice: the bridge would turn round */
    CHECK(!w.j.go && w.j.text == JT_UP_ENGINES); run(&w, 60.0);
    CHECK(w.j.stage == JET_THERE && shows(&w, JET_D_THERE, JET_D_THERE, JET_D_CAN) && w.j.text == JT_UP_ENGINES);
    w.in.engines = 0; run(&w, 1.0); CHECK(w.j.go && w.j.stage == JET_COMING); CHECK(until(&w, JET_THERE, 50.0)); CHECK(w.opened[2] == 1);
    w.in.engines = 1; run(&w, 20.0); CHECK(w.j.at_door);                                 /* a start at the gate does not tear it away */

    scene = "arrival without a press of the pilot";
    start(&w, 1); w.os.arrives = 1; w.in.beacon = 1; w.in.stairs = 1; run(&w, 20.0); w.in.beacon = 0; run(&w, 70.0);
    CHECK(w.j.stage == JET_THERE && w.called == 0 && w.stairs_sent == 1 && w.opened[0] == 1 && w.opened[1] == 1 && w.opened[2] == 1 && w.disarmed == 1);

    scene = "a false promise";
    start(&w, 1); w.os.bridges = 0; w.in.rows = 1; w.in.reach[0] = w.in.reach[1] = 0; run(&w, 20.0);
    CHECK(call(&w) == JT_NONE); run(&w, 1.0); CHECK(w.called == 1 && w.j.stage == JET_WAITS && w.j.text == JT_LOOKING);
    run(&w, 7.0); CHECK(w.j.stage == JET_AWAY && w.j.text == JT_NO_REACH && w.called == 2 && shows(&w, 0, 0, 0));
    run(&w, 300.0); CHECK(w.called == 2 && w.j.stage == JET_AWAY && !w.opened[0] && !w.disarmed);
    CHECK(call(&w) == JT_NONE); run(&w, 2.0); CHECK(w.called == 3); run(&w, 7.0); CHECK(w.j.text == JT_NO_REACH && w.called == 4);      /* asked again: tried again */
    settle(&w); CHECK(w.j.text != JT_NO_REACH);

    scene = "no bridge";
    start(&w, 1); w.os.bridges = w.os.row = 0; w.in.rows = 0; w.in.reach[0] = w.in.reach[1] = 0; w.in.plan = -1; run(&w, 5.0); call(&w); run(&w, 5.0);
    CHECK(w.j.stage == JET_WAITS); run(&w, 10.0); CHECK(w.j.stage == JET_AWAY && w.j.text == JT_NO_BRIDGE && w.called == 0 && w.os.dropped == 0);
    w.in.rows = 1; run(&w, 1.0); CHECK(w.j.text == JT_NO_REACH); w.in.ahead = 1; run(&w, 1.0); CHECK(w.j.text == JT_AHEAD);
    w.in.standing = 0; run(&w, 1.0); CHECK(w.j.text == JT_NONE);                         /* nothing to say while it taxies */

    scene = "one bridge";
    start(&w, 1); w.os.bridges = 1; w.os.door[0] = 0; w.in.rows = 1; w.in.reach[1] = 0; w.in.plan = -1; run(&w, 12.0);
    CHECK(shows(&w, JET_D_CAN, JET_D_NONE, JET_D_NONE) && w.j.text == JT_UP_STAND);
    call(&w); run(&w, 3.0); CHECK(shows(&w, JET_D_COMING, JET_D_NONE, JET_D_NONE)); CHECK(until(&w, JET_THERE, 60.0));
    CHECK(shows(&w, JET_D_THERE, JET_D_NONE, JET_D_NONE) && w.opened[0] == 1 && !w.opened[1] && !w.opened[2]);
    start(&w, 1); w.os.bridges = 1; w.os.door[0] = 1; run(&w, 12.0); call(&w);           /* a bridge that goes elsewhere than foreseen: its values count */
    CHECK(until(&w, JET_THERE, 60.0)); CHECK(!w.opened[0] && w.opened[1] == 1 && w.j.text == JT_NONE && shows(&w, JET_D_NONE, JET_D_THERE, JET_D_THERE));

    scene = "a bridge that never arrives";
    start(&w, 1); w.os.time[1] = 1e9; run(&w, 12.0); call(&w); run(&w, 60.0); CHECK(w.j.stage == JET_COMING && w.j.text == JT_NONE);
    run(&w, 40.0); CHECK(w.j.stage == JET_THERE && w.j.text == JT_LATE_M1 && shows(&w, JET_D_NONE, JET_D_THERE, JET_D_THERE));
    start(&w, 1); w.os.time[0] = 1e9; run(&w, 12.0); call(&w); run(&w, 100.0); CHECK(w.j.text == JT_LATE_M2);
    jet_send(&w.j); run(&w, 30.0); CHECK(w.j.text == JT_STILL_COMING); run(&w, 200.0); CHECK(w.j.wish == 0 && w.j.text == JT_SILENT && w.in.door[0] > 0.99);

    scene = "5.6 tells its state";
    start(&w, 1); w.in.api = 0; run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 70.0)); CHECK(w.opened[0] == 1 && w.opened[1] == 1 && w.opened[2] == 1 && w.called == 1);
    jet_send(&w.j); CHECK(until(&w, JET_AWAY, 90.0)); CHECK(w.undocked == 1);
    start(&w, 1); w.in.api = 0; w.os.bridges = 0; run(&w, 20.0); call(&w); run(&w, 1.0); CHECK(w.called == 0 && w.j.stage == JET_AWAY && w.j.text == JT_NO_REACH);      /* and no false promise */
}
static void test_opensam_leaves(void)
{
    World w;
    double t;
    scene = "beacon on at the gate";
    start(&w, 1); run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 70.0)); run(&w, 10.0);
    w.in.beacon = 1; run(&w, 0.3); CHECK(w.shut[0] == 1 && w.shut[1] == 1 && w.shut[2] == 1 && w.j.stage == JET_LEAVING && w.undocked == 0);
    run(&w, 9.0); CHECK(w.j.t < w.j.all && w.j.hurry); run(&w, 40.0); CHECK(w.j.t <= 0.0); CHECK(until(&w, JET_AWAY, 30.0)); CHECK(w.undocked == 0 && w.called == 1);
    run(&w, 200.0); CHECK(w.j.stage == JET_AWAY && w.j.text == JT_NONE && w.opened[0] == 1 && w.in.door[0] <= 0.0);
    w.in.beacon = 0; run(&w, 15.0); CHECK(w.j.stage == JET_AWAY && w.called == 1);      /* they do not come back by themselves */

    scene = "beacon on while they come";
    for (t = 1.0; t < 60.0; t += 3.7) {
        start(&w, 1); run(&w, 12.0); call(&w); run(&w, t); w.in.beacon = 1; run(&w, 2.0); CHECK(w.j.stage == JET_LEAVING && !w.j.go);
        run(&w, 160.0); CHECK(w.j.stage == JET_AWAY && w.j.t <= 0.0 && w.in.door[0] <= 0.0 && w.in.door[1] <= 0.0 && w.in.door[2] <= 0.0);
        CHECK(w.os.state == OS_IDLE);
        w.in.beacon = 0; run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 80.0));
    }

    scene = "the beacon flicks on and off";
    start(&w, 1); run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 70.0)); run(&w, 10.0);
    w.in.beacon = 1; run(&w, 0.4); w.in.beacon = 0; run(&w, 70.0);
    CHECK(w.os.state == OS_DOCKED && w.j.stage == JET_THERE && w.in.door[0] > 0.99 && w.in.door[1] > 0.99 && w.in.door[2] > 0.99);      /* openSAM did not notice: open again */

    scene = "openSAM's window sends them away";
    start(&w, 1); run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 70.0)); run(&w, 10.0);
    w.os.undock = 1; run(&w, 2.0); CHECK(w.j.stage == JET_LEAVING && w.shut[0] == 1 && w.shut[1] == 1 && w.shut[2] == 1 && w.j.hurry);
    CHECK(until(&w, JET_AWAY, 80.0)); CHECK(w.undocked == 0);
    w.os.dock = 1; CHECK(until(&w, JET_THERE, 80.0)); CHECK(w.called == 1 && w.opened[0] == 2 && w.opened[1] == 2 && w.opened[2] == 2);      /* and calls them again */

    scene = "it does not let go";
    start(&w, 1); w.os.deaf = 1; run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 70.0)); run(&w, 10.0);
    jet_send(&w.j); run(&w, 60.0); CHECK(w.undocked == 3 && w.j.text == JT_SILENT); run(&w, 60.0);
    CHECK(w.undocked == 3 && w.j.stage == JET_THERE && w.in.door[0] > 0.99 && w.in.door[1] > 0.99 && w.in.door[2] > 0.99);
    w.os.deaf = 0; jet_send(&w.j); CHECK(until(&w, JET_AWAY, 80.0));

    scene = "the aircraft rolls";
    start(&w, 1); run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 70.0)); run(&w, 10.0);
    w.in.x = 0.6; run(&w, 3.0); CHECK(w.j.stage == JET_THERE);
    w.in.x = 1.4; w.in.standing = 0; w.in.plan = 0; run(&w, 1.0);
    CHECK(w.j.gone && w.j.t <= 0.0 && w.shut[0] == 1 && w.shut[1] == 1 && w.shut[2] == 1 && w.j.stage == JET_LEAVING && w.j.text == JT_ROLLED);
    run(&w, 60.0); CHECK(w.j.stage == JET_AWAY && w.called == 1 && !w.j.go);
    w.in.standing = 1; w.in.plan = 1; jet_planned(&w.j); run(&w, 15.0); CHECK(call(&w) == JT_NONE); CHECK(until(&w, JET_THERE, 90.0)); CHECK(w.opened[2] == 2);
    start(&w, 1); run(&w, 12.0); call(&w); run(&w, 15.0); w.in.z = -3.0; run(&w, 1.0); CHECK(w.j.stage == JET_LEAVING && w.j.gone);
    run(&w, 100.0); CHECK(w.j.stage == JET_AWAY && !w.opened[0]);
}
/* Call, and change one's mind at any moment, twice */
static void test_every_moment(int sam)
{
    double a, b;
    for (a = 0.0; a < 130.0; a += 2.3) for (b = 0.1; b < 90.0; b += b < 4.0 ? 0.7 : 9.7) {
        static char name[64];
        World w;
        snprintf(name, sizeof name, "every moment, %s, %.1f %.1f", sam ? "openSAM" : "X-Plane", a, b); scene = name;
        start(&w, sam); w.in.together = ((int)(a * 10.0) & 1) != 0; run(&w, 5.0);
        CHECK(call(&w) == JT_NONE); run(&w, a); jet_send(&w.j); run(&w, b); CHECK(call(&w) == JT_NONE); run(&w, 330.0);
        CHECK(w.j.wish == 0 && w.j.stage == (sam ? JET_THERE : JET_CALLED) && (!sam || w.os.state == OS_DOCKED));
        CHECK(w.in.door[0] > 0.99 && w.in.door[1] > 0.99 && w.in.door[2] > 0.99 && w.j.at_door);
        if (!sam) CHECK(w.toggles % 2 == 1);
        jet_send(&w.j); run(&w, 200.0);
        CHECK(w.j.wish == 0 && w.j.stage == JET_AWAY && w.in.door[0] <= 0.0 && w.in.door[1] <= 0.0 && w.in.door[2] <= 0.0 && w.j.t <= 0.0);
        if (sam) CHECK(w.os.state == OS_CAN && w.os.dropped == 0 && !w.j.refused); else CHECK(w.toggles % 2 == 0);
    }
}

/* ---- X-Plane alone ---- */
static void test_xplane(void)
{
    World w;
    int i;
    scene = "X-Plane alone";
    start(&w, 0); run(&w, 1.0); CHECK(shows(&w, JET_D_CAN, JET_D_CAN, JET_D_CAN) && w.j.stage == JET_AWAY && w.j.text == JT_NONE);
    call(&w); run(&w, 0.3); CHECK(w.toggles == 1 && w.disarmed == 1 && w.j.stage == JET_CALLED && w.j.text == JT_NOT_TOLD && shows(&w, JET_D_CALLED, JET_D_CALLED, JET_D_COMING));
    run(&w, 28.0); CHECK(!w.opened[0]); run(&w, 3.0); CHECK(w.opened[0] == 1 && !w.opened[1]); run(&w, 10.0); CHECK(w.opened[1] == 1);
    run(&w, 20.0); CHECK(w.opened[2] == 1 && w.toggles == 1 && w.j.stage == JET_CALLED && shows(&w, JET_D_CALLED, JET_D_CALLED, JET_D_THERE));
    w.time = 0.0; jet_send(&w.j); run(&w, 5.0); CHECK(w.toggles == 1 && w.j.stage == JET_LEAVING); run(&w, 20.0);
    CHECK(w.toggles == 2 && w.order_at > 20.0 && w.j.stage == JET_LEAVING && shows(&w, JET_D_LEAVING, JET_D_LEAVING, JET_D_LEAVING));
    CHECK(until(&w, JET_AWAY, 60.0)); run(&w, 100.0); CHECK(w.toggles == 2 && w.j.stage == JET_AWAY);

    scene = "nothing reaches the aircraft";
    start(&w, 0); w.in.reach[0] = w.in.reach[1] = 0; run(&w, 1.0); CHECK(w.j.text == JT_NO_REACH); call(&w); run(&w, 5.0);
    CHECK(w.toggles == 0 && w.j.stage == JET_AWAY && w.j.text == JT_NO_REACH && !w.disarmed); w.in.ahead = 1; run(&w, 1.0); CHECK(w.j.text == JT_AHEAD);
    w.in.rows = 0; w.in.ahead = 0; run(&w, 1.0); CHECK(w.j.text == JT_NO_BRIDGE); w.in.presses = 1; run(&w, 1.0); CHECK(w.j.stage == JET_AWAY && w.j.count == 0);

    scene = "the airport's data cannot be read";
    start(&w, 0); w.in.rows = -1; w.in.reading = 1; w.in.plan = 0; w.in.reach[0] = w.in.reach[1] = 0; run(&w, 1.0); call(&w); run(&w, 3.0);
    CHECK(w.toggles == 0 && w.j.stage == JET_WAITS && w.j.text == JT_LOOKING);
    w.in.reading = 0; w.in.plan = -1; run(&w, 1.0); CHECK(w.toggles == 1 && w.j.stage == JET_CALLED && w.j.text == JT_BLIND);
    run(&w, 200.0); CHECK(!w.opened[0] && !w.opened[1] && !w.opened[2] && w.j.stage == JET_CALLED && shows(&w, 0, 0, 0));      /* no door opens on a guess */
    w.goal[0] = 1.0; run(&w, 10.0); CHECK(w.in.door[0] > 0.99); jet_send(&w.j); run(&w, 5.0); CHECK(w.toggles == 1 && w.shut[0] == 1); run(&w, 5.0); CHECK(w.toggles == 2);      /* the door the pilot opened is shut first */

    scene = "other people press";
    start(&w, 0); run(&w, 1.0); w.in.presses = 1; run(&w, 1.0); CHECK(w.j.stage == JET_CALLED && w.toggles == 0 && w.disarmed == 1 && w.j.go);
    run(&w, 60.0); CHECK(w.opened[0] == 1 && w.opened[1] == 1 && w.opened[2] == 1); w.in.presses = 1; run(&w, 1.0);
    CHECK(w.j.stage == JET_LEAVING && w.toggles == 0 && w.shut[0] == 1 && w.shut[2] == 1 && w.j.hurry); CHECK(until(&w, JET_AWAY, 70.0));
    w.in.presses = 2; run(&w, 1.0); CHECK(w.j.stage == JET_AWAY);

    scene = "the count is wrong";
    start(&w, 0); run(&w, 1.0); w.in.presses = 1; run(&w, 60.0); CHECK(w.j.stage == JET_CALLED);
    CHECK(call(&w) == JT_NONE); run(&w, 1.0); CHECK(w.j.text == JT_COUNT && w.j.stage == JET_CALLED && w.toggles == 0); run(&w, 12.0); CHECK(w.j.text == JT_NOT_TOLD && w.j.count == 1);
    call(&w); run(&w, 5.0); call(&w); run(&w, 1.0); CHECK(w.j.count == 0 && w.toggles == 0 && w.j.text == JT_COUNTED && w.shut[0] == 1 && w.shut[1] == 1);
    CHECK(until(&w, JET_AWAY, 60.0)); call(&w); run(&w, 1.0); CHECK(w.toggles == 1 && w.j.stage == JET_CALLED);
    call(&w); run(&w, 1.0); jet_send(&w.j); run(&w, 1.0); CHECK(w.j.text != JT_COUNT && w.j.wish < 0);

    for (i = 0; i < 2; ++i) {
        scene = i ? "it rolls, and X-Plane takes them back" : "it rolls, and they stay";
        start(&w, 0); w.lets_go = i; run(&w, 1.0); call(&w); run(&w, 60.0); w.in.x = 3.0; w.in.standing = 0; run(&w, 1.0);
        CHECK(w.j.text == JT_ROLLED && w.shut[0] == 1 && w.shut[1] == 1 && w.shut[2] == 1 && w.j.stage == JET_LEAVING); w.in.standing = 1; jet_planned(&w.j); run(&w, 80.0);
        CHECK(w.j.stage == JET_AWAY && call(&w) == JT_NONE); run(&w, 80.0); CHECK(w.toggles == 2 && w.j.stage == JET_CALLED && w.j.text == JT_BLIND && w.opened[0] == 1 && w.opened[1] == 1 && w.opened[2] == 2);
        call(&w); run(&w, 1.0); call(&w); run(&w, 61.0); CHECK(w.j.stage == JET_AWAY); call(&w); run(&w, 60.0); CHECK(w.toggles == 3 && w.j.text == JT_NOT_TOLD && w.opened[0] == 2 && w.opened[1] == 2);      /* "none at the door": the count is right again */
    }
    scene = "beacon";
    start(&w, 0); w.in.beacon = 1; run(&w, 1.0); call(&w); run(&w, 5.0); CHECK(w.toggles == 0 && w.j.text == JT_BEACON); w.in.beacon = 0; run(&w, 0.5); CHECK(w.toggles == 1);
    run(&w, 60.0); w.in.beacon = 1; run(&w, 5.0); CHECK(w.j.stage == JET_CALLED && w.in.door[0] > 0.99);                     /* X-Plane's bridges do not mind it */

    scene = "openSAM without X-Plane's bridges";
    start(&w, 1); w.os.managed = w.os.bridges = 0; run(&w, 12.0); CHECK(shows(&w, JET_D_CAN, JET_D_CAN, JET_D_CAN)); call(&w); run(&w, 3.0);
    CHECK(w.called == 1 && w.os.passed_on == 1 && w.j.stage == JET_CALLED && w.j.text == JT_NOT_TOLD && w.toggles == 0);
    run(&w, 15.0); CHECK(!w.opened[0] && w.j.stage == JET_CALLED); run(&w, 40.0); CHECK(w.opened[0] == 1 && w.opened[1] == 1 && w.opened[2] == 1);
    jet_send(&w.j); run(&w, 60.0); CHECK(w.undocked == 1 && w.os.passed_on == 2 && w.j.stage == JET_LEAVING); run(&w, 60.0); CHECK(w.undocked == 1 && w.j.stage == JET_AWAY);      /* its guess says "away" after 15 s */
}

/* ---- Our own bridge, and what may happen to it ---- */
static void test_upper(void)
{
    static const struct { int drawer; JetText text; } fails[] = {{-1, JT_UP_PLUGIN}, {2, JT_UP_TEXTURES}, {3, JT_UP_COPY}, {4, JT_UP_OBJECT}};
    World w;
    size_t i;
    for (i = 0; i < sizeof fails / sizeof *fails; ++i) {
        scene = "the upper bridge cannot be drawn";
        start(&w, 1); w.in.drawer = fails[i].drawer; run(&w, 12.0); call(&w); run(&w, 60.0);
        CHECK(w.j.stage == JET_THERE && w.j.text == fails[i].text && !w.j.go && w.opened[0] == 1 && !w.opened[2] && w.j.door[2] == JET_D_NONE);
    }
    scene = "it is still being loaded";
    start(&w, 1); w.in.drawer = 0; run(&w, 12.0); call(&w); run(&w, 60.0); CHECK(w.j.text == JT_UP_LOADING && w.j.door[2] == JET_D_CAN);
    w.in.drawer = 1; CHECK(until(&w, JET_COMING, 2.0)); CHECK(until(&w, JET_THERE, 60.0)); CHECK(w.opened[2] == 1);
    w.in.drawer = 4; run(&w, 60.0); CHECK(w.shut[2] == 1 && w.j.t <= 0.0 && w.j.stage == JET_THERE && w.in.door[0] > 0.99);      /* the drawing plugin fails while it stands there */

    scene = "no plan";
    start(&w, 1); w.in.plan = -1; run(&w, 12.0); call(&w); run(&w, 60.0); CHECK(w.j.text == JT_UP_STAND && !w.j.go); w.in.plan = -2; run(&w, 1.0); CHECK(w.j.text == JT_UP_ROOM && !w.j.go); w.in.up_ahead = 1; run(&w, 1.0); CHECK(w.j.text == JT_UP_AHEAD);
    scene = "the plan comes late";
    start(&w, 1); w.in.plan = 0; run(&w, 12.0); call(&w); run(&w, 20.0); CHECK(!w.j.go && w.j.text == JT_NONE); w.in.plan = 1; run(&w, 1.0); CHECK(w.j.go);
    w.in.plan = 0; run(&w, 1.0); CHECK(!w.j.go && w.j.t <= 0.0); w.in.plan = 1; run(&w, 3.0); CHECK(w.j.t > 0.0);      /* the aircraft settled before it had started: by the new plan */
    w.in.plan = 0; run(&w, 60.0); CHECK(w.opened[2] == 1);                              /* under way it goes on */

    scene = "switched off and on";
    start(&w, 1); w.in.upper = 0; run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 60.0)); CHECK(w.j.text == JT_NONE && w.j.door[2] == JET_D_NONE && !w.opened[2]);
    w.in.upper = 1; run(&w, 60.0); CHECK(w.opened[2] == 1); w.in.upper = 0; run(&w, 5.0); CHECK(w.j.door[2] == JET_D_LEAVING && w.j.stage == JET_THERE); run(&w, 60.0);
    CHECK(w.j.t <= 0.0 && w.shut[2] == 1 && w.in.door[0] > 0.99);

    scene = "U1L is open";
    start(&w, 1); w.goal[2] = w.in.door[2] = 1.0; w.goal[0] = w.in.door[0] = 1.0; run(&w, 12.0); CHECK(w.in.door[2] > 0.99); call(&w); run(&w, 5.0);
    CHECK(w.goal[2] == 0.0 && w.goal[0] == 0.0 && w.goal[1] == 0.0); CHECK(until(&w, JET_THERE, 60.0)); CHECK(w.opened[0] == 1 && w.opened[2] == 1);
    start(&w, 1); run(&w, 12.0); call(&w); run(&w, 25.0); w.goal[2] = 1.0; run(&w, 3.0); CHECK(w.goal[2] == 0.0); CHECK(until(&w, JET_THERE, 60.0));

    scene = "the pilot shuts and opens doors himself";
    start(&w, 1); run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 60.0)); run(&w, 10.0); w.goal[0] = w.goal[2] = 0.0; run(&w, 60.0);
    CHECK(w.in.door[0] <= 0.0 && w.in.door[2] <= 0.0 && w.j.stage == JET_THERE); w.goal[2] = 1.0; run(&w, 20.0); CHECK(w.in.door[2] > 0.99);

    scene = "EMERGENCY OPS";
    start(&w, 1); w.in.emergency = 1; run(&w, 12.0); call(&w); run(&w, 70.0);
    CHECK(w.j.stage == JET_THERE && w.j.text == JT_EMERGENCY && !w.opened[0] && !w.opened[1] && !w.opened[2] && !w.disarmed && w.j.at_door);
    start(&w, 1); w.in.emergency = 1; for (i = 0; i < 3; ++i) w.goal[i] = w.in.door[i] = 1.0;
    run(&w, 12.0); call(&w); run(&w, 90.0); CHECK(!w.shut[0] && !w.shut[1] && !w.shut[2] && !w.j.go && w.in.door[2] > 0.99);      /* nobody shuts a door people are leaving through */

    scene = "tug and stairs";
    start(&w, 1); w.in.tug = 1; CHECK(call(&w) == JT_TUG); w.in.tug = 0; w.in.stairs = 1; CHECK(call(&w) == JT_STAIRS); w.in.stairs = 0;
    w.in.standing = 0; CHECK(call(&w) == JT_STAND); w.in.standing = 1; w.in.ground = 0; CHECK(call(&w) == JT_STAND); w.in.ground = 1;
    w.in.replay = 1; CHECK(call(&w) == JT_REPLAY); w.in.replay = 0; CHECK(w.j.wish == 0);
    run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 60.0)); w.in.tug = 1; run(&w, 60.0); CHECK(w.j.t <= 0.0 && w.shut[2] == 1);
}
static void test_time(void)
{
    World w;
    Jet was;
    double a;
    int i;
    scene = "pause";
    for (a = 1.0; a < 60.0; a += 7.3) {
        start(&w, 1); run(&w, 12.0); call(&w); run(&w, a); w.paused = 1; run(&w, 1.0); was = w.j; run(&w, 100.0);
        CHECK(w.j.t == was.t && !w.j.gone); CHECK(w.j.since == was.since); w.paused = 0; CHECK(until(&w, JET_THERE, 90.0)); CHECK(w.opened[2] == 1);
    }
    scene = "pause right after the order";      /* openSAM goes on, our clock does not: no wrong "no bridge" */
    start(&w, 1); w.os.time[0] = w.os.time[1] = 200.0; run(&w, 12.0); call(&w); run(&w, 0.3); w.paused = 1; run(&w, 30.0); w.paused = 0; run(&w, 1.0); CHECK(w.j.stage == JET_COMING && !w.j.refused);

    scene = "simulation rate";
    start(&w, 1); w.rate = 4.0; run(&w, 12.0); call(&w); run(&w, 13.0); CHECK(w.j.t >= w.j.hold); CHECK(until(&w, JET_THERE, 60.0)); CHECK(w.opened[0] == 1);
    start(&w, 0); w.rate = 0.25; run(&w, 1.0); call(&w); run(&w, 100.0); CHECK(!w.opened[0]); run(&w, 100.0); CHECK(w.opened[0] == 1);

    scene = "replay";
    start(&w, 1); run(&w, 12.0); call(&w); run(&w, 20.0); w.in.replay = 1; w.in.x = 900.0; w.in.standing = 0; run(&w, 50.0);
    CHECK(w.j.wish == 0 && w.j.stage == JET_COMING && w.j.t > 10.0 && !w.j.gone && w.undocked == 0 && !w.opened[0]);
    w.in.replay = 0; w.in.x = 0.0; w.in.standing = 1; run(&w, 60.0);                    /* openSAM saw the aircraft move and took them back */
    CHECK(w.j.stage == JET_AWAY && w.j.t <= 0.0 && w.in.door[0] <= 0.0); call(&w); CHECK(until(&w, JET_THERE, 90.0)); CHECK(w.in.door[0] >= 0.0 && w.opened[2] == 1);
    start(&w, 0); call(&w); run(&w, 10.0); w.in.replay = 1; run(&w, 50.0); CHECK(!w.opened[0]); w.in.replay = 0; run(&w, 60.0); CHECK(w.opened[0] == 1 && w.opened[2] == 1);

    scene = "a long stutter";
    start(&w, 1); run(&w, 12.0); call(&w); run(&w, 5.0);
    for (i = 0; i < 40; ++i) { os_step(&w.os, 1.0, 0, 1, 0.0, 0.0); w.in.dt = w.in.clock = 1.0; jet_move(&w.j, 1.0, w.in.door[2]); poll(&w); w.was_t = w.j.t; }
    run(&w, 20.0); CHECK(w.j.stage == JET_THERE && w.opened[0] == 1 && w.opened[1] == 1 && w.opened[2] == 1);
    w.in.dt = w.in.clock = 1e7; poll(&w); run(&w, 5.0); CHECK(w.j.stage == JET_THERE);

    scene = "in the air";
    start(&w, 1); run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 70.0)); w.in.ground = 0; run(&w, 0.6); w.in.ground = 1; run(&w, 1.0);
    CHECK(w.j.at_door && w.j.t >= w.j.all && w.in.door[0] > 0.9);                        /* a hop of the landing gear at the gate is no take-off */
    w.in.ground = 0; w.in.standing = 0; run(&w, 5.0); CHECK(w.j.t <= 0.0 && w.j.stage == JET_AWAY && shows(&w, 0, 0, 0) && w.j.text == JT_NONE);

    scene = "a new flight";
    start(&w, 1); run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 70.0)); jet_clear(&w.j); w.was_t = 0.0; os_init(&w.os); w.goal[0] = w.goal[1] = w.goal[2] = 0.0; w.in.x = 5000.0;
    run(&w, 30.0); CHECK(w.j.stage == JET_AWAY && w.j.wish == 0 && w.j.by == JET_BY_OPENSAM && !w.j.gone); call(&w); CHECK(until(&w, JET_THERE, 70.0));

    scene = "openSAM goes and comes";
    start(&w, 1); run(&w, 12.0); call(&w); CHECK(until(&w, JET_THERE, 70.0)); w.sam = 0; run(&w, 1.0);
    CHECK(w.j.by == JET_BY_XPLANE && w.j.stage == JET_LEAVING && w.shut[0] == 1 && w.shut[2] == 1 && w.toggles == 0); run(&w, 60.0);
    CHECK(w.j.stage == JET_AWAY && w.j.t <= 0.0); call(&w); run(&w, 1.0); CHECK(w.toggles == 1);
    w.sam = 1; os_init(&w.os); run(&w, 60.0); CHECK(w.j.by == JET_BY_OPENSAM && w.j.stage == JET_AWAY && w.j.t <= 0.0 && w.toggles == 1);
    scene = "openSAM starts while the wish waits";
    start(&w, 0); w.in.beacon = 1; run(&w, 1.0); call(&w); w.sam = 1; run(&w, 5.0); CHECK(w.j.wish > 0); w.in.beacon = 0; CHECK(until(&w, JET_THERE, 80.0)); CHECK(w.called == 1 && w.toggles == 0);
}

/* ---- Everything at once ---- */
static unsigned seed;
static unsigned dice(unsigned n) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % n; }
static void test_dice(void)
{
    static char name[64];
    int game, i;
    for (game = 0; game < 600; ++game) {
        World w;
        snprintf(name, sizeof name, "game %d", game); scene = name; seed = (unsigned)game * 7919u + 1u;
        start(&w, game % 3 != 0);
        if (dice(2)) w.in.api = 0;
        w.in.together = (int)dice(2); w.os.arrives = (int)dice(2); w.os.managed = dice(4) != 0;
        if (!w.os.managed) { w.os.bridges = 0; w.in.api = -1; }
        w.os.time[0] = 24.0 + dice(34); w.os.time[1] = 24.0 + dice(34); w.os.back = 20.0 + dice(30);
        for (i = 0; i < 60; ++i) {
            switch (dice(16)) {
            case 0: case 1: case 2: call(&w); break;
            case 3: case 4: jet_send(&w.j); break;
            case 5: w.in.beacon = !w.in.beacon; break;
            case 6: w.in.upper = !w.in.upper; break;
            case 7: w.in.emergency = !w.in.emergency; break;
            case 8: w.goal[dice(3)] = dice(2); break;
            case 9: w.in.engines = !w.in.engines; break;
            case 10: if (w.sam && w.os.managed) { if (dice(2)) w.os.toggle = 1; } else if (!w.sam) { w.in.presses = 1; } break;
            case 11: w.paused = !w.paused; break;
            case 12: w.rate = dice(2) ? 4.0 : 1.0; break;
            case 13: w.in.drawer = dice(3) ? 1 : (int)dice(5) - 1; break;
            case 14: w.in.plan = dice(3) ? 1 : (int)dice(3) - 1; break;
            default: if (dice(6) == 0) { w.in.x += 2.0; w.in.plan = 1; } jet_planned(&w.j); break;
            }
            run(&w, dice(3) ? dice(8) + 0.05 * dice(20) : dice(60));
        }
        /* order returns to the stand: whatever happened, one press and all are there, one more and all are away */
        w.paused = 0; w.rate = 1.0; w.in.beacon = w.in.emergency = w.in.engines = w.in.replay = 0; w.in.upper = w.in.drawer = w.in.plan = 1; run(&w, 220.0); jet_planned(&w.j);
        if (w.j.count) { jet_send(&w.j); run(&w, 150.0); }
        call(&w); run(&w, 200.0);
        CHECK(w.j.wish == 0 && w.j.stage == (w.sam && w.os.managed ? JET_THERE : JET_CALLED)); CHECK(w.j.at_door && (!w.sam || !w.os.managed || w.os.state == OS_DOCKED));
        jet_send(&w.j); run(&w, 200.0);
        CHECK(w.j.wish == 0 && w.j.stage == JET_AWAY && w.j.t <= 0.0 && w.in.door[0] <= 0.0 && w.in.door[1] <= 0.0 && w.in.door[2] <= 0.0);
        if (w.sam && w.os.managed) CHECK(w.os.state == OS_CAN);
    }
}

/* ---- Which bridge reaches which door ---- */
static void test_reach(void)
{
    /* two bridges as they stand at an A380 stand: 36 m to the left, parked nearly along the aircraft */
    const UbTower two[2] = {{34.0, 40.0, 100.0, 20.0, 80.0, 0, 2, 0}, {38.0, 26.0, 100.0, 24.0, 80.0, 0, 13, 0}};
    UbTower k[2];
    int reach[2];
    double need[2], near_s, far_s;
    scene = "reach";
    memcpy(k, two, sizeof k);
    jet_forecast(k, 2, JET_BY_XPLANE, ub_std.m2z, reach, need); CHECK(reach[0] == 1 && reach[1] == 1);
    CHECK(need[0] >= 25.0 && need[0] <= 60.0 && need[1] >= 25.0 && need[1] <= 60.0);
    jet_forecast(k, 2, JET_BY_OPENSAM, ub_std.m2z, reach, need); CHECK(reach[0] == 1 && reach[1] == 1);
    k[1].size = 3; jet_forecast(k, 2, JET_BY_XPLANE, ub_std.m2z, reach, need); CHECK(reach[0] == 1 && reach[1] == 0);              /* X-Plane: made for the first door, it goes nowhere else */
    jet_forecast(k, 2, JET_BY_OPENSAM, ub_std.m2z, reach, need); CHECK(reach[0] == 1 && reach[1] == 1);
    jet_forecast(k, 1, JET_BY_OPENSAM, ub_std.m2z, reach, need); CHECK(reach[0] == 1 && reach[1] == 0);                             /* one bridge serves one door */
    jet_forecast(k + 1, 1, JET_BY_OPENSAM, ub_std.m2z, reach, need); CHECK(reach[1] == 0 || reach[0] == 1);                         /* and none goes to the second door alone */
    k[1].size = 13; jet_forecast(k + 1, 1, JET_BY_XPLANE, ub_std.m2z, reach, need); CHECK(reach[0] == 0 && reach[1] == 1);
    jet_forecast(k, 0, JET_BY_OPENSAM, ub_std.m2z, reach, need); CHECK(reach[0] == 0 && reach[1] == 0);
    k[0].fixed = 1; jet_forecast(k, 1, JET_BY_OPENSAM, ub_std.m2z, reach, need); CHECK(reach[0] == 0); k[0].fixed = 0;
    k[0].x = -34.0; jet_forecast(k, 1, JET_BY_OPENSAM, ub_std.m2z, reach, need); CHECK(reach[0] == 0);                               /* on the right side */
    k[0].x = 60.0; jet_forecast(k, 1, JET_BY_XPLANE, ub_std.m2z, reach, need); CHECK(reach[0] == 0); k[0].x = 34.0;                  /* too far */
    k[0].h = 0.0; jet_forecast(k, 1, JET_BY_OPENSAM, ub_std.m2z, reach, need); CHECK(reach[0] == 0);                                 /* openSAM: parked towards the nose, not one of ours */
    /* two that X-Plane has for the first door: which one it takes nobody knows, so the door waits for the farther one */
    memcpy(k, two, sizeof k); jet_forecast(k, 1, JET_BY_XPLANE, ub_std.m2z, reach, need); near_s = need[0];
    k[1].size = 3; k[1].x = 42.0; jet_forecast(k + 1, 1, JET_BY_XPLANE, ub_std.m2z, reach, need); CHECK(reach[0] == 1); far_s = need[0];
    jet_forecast(k, 2, JET_BY_XPLANE, ub_std.m2z, reach, need); CHECK(far_s > near_s + 1.0 && fabs(need[0] - far_s) < 1e-9);
    /* openSAM leaves the second one where it is when the first one's tunnel would touch it there */
    k[0] = (UbTower){36.0, 26.0, 150.0, 20.0, 80.0, 0, 2, 0}; k[1] = (UbTower){20.0, 36.5, 95.0, 18.0, 80.0, 0, 2, 0};
    jet_forecast(k, 2, JET_BY_OPENSAM, ub_std.m2z, reach, need); CHECK(reach[0] + reach[1] < 2);
}
static void test_texts(void)
{
    int i;
    scene = "texts";
    for (i = 1; i < JT_TEXTS; ++i) {
        const char *c = jet_texts[i];
        CHECK(c && strlen(c) > 10 && strlen(c) <= 90);
        for (; c && *c; ++c) CHECK(*c >= ' ' && *c < 127 && *c != '!');
    }
}

int main(void)
{
    test_texts(); test_reach();
    test_opensam(); test_opensam_leaves(); test_xplane(); test_upper(); test_time();
    test_every_moment(1); test_every_moment(0); test_dice();
    if (errors) { fprintf(stderr, "%d of %d checks failed\n", errors, checks); return 1; }
    printf("%d checks passed\n", checks);
    return 0;
}
