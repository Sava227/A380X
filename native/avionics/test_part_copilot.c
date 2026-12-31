/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_copilot.h without X-Plane: small simulated take-offs and landings with a crew, an autobrake, reversers and the aircraft's
 * own voice, what the co-pilot says in them, and thousands of random ones in which no call may come twice, late, untrue or on top
 * of another voice. X-Plane's side: test_part_copilot_adapter.c. */
#include <stdio.h>
#include <stdlib.h>
#include "a380x_copilot.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("%d: %s (%s)\n", __LINE__, #c, flight); ++failures; } } while (0)
static const char *flight = "";

/* ---- What the crew does and what goes wrong ---- */
typedef struct {
    double v1, vr, power;            /* kt, 0: not entered; m/s^2 at the brake release */
    double reject_kt, fail_kt;       /* 0: never */
    int fail_engine;                 /* 1 to 4 */
    int approach;                    /* begins at 150 ft on the approach, else on the runway */
    int stay_up;                     /* no landing after the take-off */
    int armed, autobrake;            /* ground spoilers; 0 off, 1 BTV, 2 LO to 5 HI, 6 RTO */
    int reverse, reverse_dead;       /* bits: engine 2, 3 */
    int spoilers_dead, autobrake_dead;
    double spoilers_by_hand;         /* s after the touchdown: the dead ones come after all */
    double feet;                     /* s after the touchdown or the rejection, 0: never */
    double push;                     /* m/s^2 of the feet */
    double bounce[2];                /* s in the air again after the first and the second touch */
    int goes;                        /* touch-and-goes before the last landing */
    double go_tla;                   /* degrees, 0: 45 */
    double go_after, idle_after;     /* s on the runway before the levers go forward; s after the touchdown to idle */
    double gear_up_ra;               /* ft, 0: 100 */
} Plan;

/* ---- A small aircraft ---- */
enum { RUNWAY, ROTATING, UP, DOWN, ON, REJECTED };
typedef struct {
    Plan p;
    int at, on_ground, gear_down, failed, touches, gone, nose, order, braking, light, idle;
    double t, since, ias, ra, vs, lever[4], n1[4], deg, open[2], brakes, slowing, hop, noise;
    /* what is true, for the checks: how long, s (a long frame counts as 0.2 s, nobody saw what was in it) */
    double green_for, shut_for[2], out_for, light_for, down_for, flown;
    /* the aircraft's voice */
    double voice_until, retard_next; int v1_said, retards;
    /* the co-pilot */
    Copilot c;
    double quiet_from, wall, rate, rate_said;    /* on the wall's clock; how fast the time goes, and went when he spoke */
    int said[COP_CALLS], count;      /* in this take-off or landing */
    char heard[400];
} World;
static int total[COP_CALLS];

static double asks(double tla) { return tla >= 45. ? 95. : tla >= 35. ? 88. : tla >= 0. ? 20. + tla * 2.4 : 20. - tla * 2.5; }
static void levers(World *w, double tla) { for (int i = 0; i < 4; ++i) w->lever[i] = tla; }
static void goes_to(World *w, int at) { w->at = at; w->since = 0.; }
static void anew(World *w) { memset(w->said, 0, sizeof w->said); }
static void takes_off(World *w) { goes_to(w, RUNWAY); w->since = -1.; w->v1_said = 0; w->deg = 0.; w->order = w->nose = 0; w->brakes = 0.; anew(w); }
static World begin(Plan p)
{
    World w;
    memset(&w, 0, sizeof w);
    if (p.power == 0.) p.power = 2.2;
    if (p.push == 0.) p.push = 2.5;
    if (p.gear_up_ra == 0.) p.gear_up_ra = 100.;
    w.p = p; w.gear_down = 1; w.on_ground = 1;
    for (int i = 0; i < 4; ++i) w.n1[i] = 20.;
    if (p.approach) { w.on_ground = 0; w.ra = 150.; w.vs = -700.; w.ias = 142.; levers(&w, 25.); goes_to(&w, DOWN); w.flown = 60.; }
    else takes_off(&w);
    return w;
}
static void crew(World *w)
{
    const Plan *p = &w->p;
    switch (w->at) {
    case RUNWAY:
        if (w->since < 0.) break;
        if (w->ias < 5. && !w->gone) levers(w, p->vr > 0. ? 45. : 35.);
        if (p->fail_engine && w->ias >= p->fail_kt) w->failed |= 1 << (p->fail_engine - 1);
        if (p->reject_kt > 0. && w->ias >= p->reject_kt) { goes_to(w, REJECTED); levers(w, 0.); if (w->ias > 60.) anew(w); }
        else if (w->ias >= (p->vr > 0. ? p->vr + 1. : 140.)) goes_to(w, ROTATING);
        break;
    case ROTATING: if (w->since > 3.) { w->on_ground = 0; w->flown = 0.; goes_to(w, UP); } break;
    case UP:
        if (w->ra > p->gear_up_ra) w->gear_down = 0;
        if (w->ra > 500. && !p->stay_up) { w->gear_down = 1; levers(w, 25.); w->ra = 150.; w->vs = -700.; w->ias = 142.; w->flown += 200.; w->retards = 0; goes_to(w, DOWN); }
        break;
    case DOWN: break;
    case ON:
        if (w->on_ground && w->since >= p->idle_after && w->gone < p->goes && w->since > p->go_after) { ++w->gone; levers(w, p->go_tla > 0. ? p->go_tla : 45.); goes_to(w, RUNWAY); w->v1_said = 1; anew(w); break; }
        if (w->since >= p->idle_after && w->lever[0] > 2.) levers(w, 0.);
        /* fallthrough */
    case REJECTED:
        if (p->reverse && w->since > p->idle_after + 1.2 && w->ias > 60.) for (int i = 0; i < 2; ++i) if (p->reverse >> i & 1) w->lever[1 + i] = -20.;
        if (w->ias < 60.) w->lever[1] = w->lever[2] = 0.;
        break;
    }
}
static void lands(World *w)
{
    if (w->flown >= 10.5) { anew(w); w->touches = 0; }
    if (w->flown >= 0.5) w->shut_for[0] = w->shut_for[1] = w->green_for = w->out_for = w->light_for = w->down_for = 0.;       /* told from the second touch on */
    w->on_ground = 1; w->ra = 0.; w->vs = 0.; w->flown = 0.;
    w->hop = w->touches < 2 ? w->p.bounce[w->touches] : 0.;
    ++w->touches;
    if (w->at != ON) goes_to(w, ON); else w->since = fmin(w->since, 0.);
}
/* dt: simulated seconds */
static void moves(World *w, double dt)
{
    const Plan *p = &w->p;
    double push = 0., drag, want;
    int i, idle = 0;
    w->t += dt; w->since += dt;
    crew(w);
    for (i = 0; i < 4; ++i) {
        const double go = w->failed >> i & 1 ? 8. : w->ias < 35. && w->lever[i] > 0. ? fmin(asks(w->lever[i]), 76.) : asks(w->lever[i]);
        w->n1[i] += (go - w->n1[i]) * fmin(1., dt / 0.9);
        if (fabs(go - w->n1[i]) < 0.4) w->n1[i] = go;
        push += fmax(0., w->n1[i] - 20.) / 70. / 4. * (w->lever[i] < 0. ? -0.7 * w->open[i - 1] : p->power);
        idle += w->lever[i] <= 2.;
    }
    w->idle = idle > 2;
    for (i = 0; i < 2; ++i) w->open[i] = fmax(0., fmin(1., w->open[i] + (w->lever[1 + i] < 0. && !(p->reverse_dead >> i & 1) ? dt : -dt) / 2.));
    if (!w->on_ground) {
        const double sink = w->at == UP ? 1500. : w->ra > 40. ? -700. : -240.;
        w->flown += dt;
        if (w->hop > 0. && w->at == ON) { w->hop -= dt; w->ra = 3.; if (w->hop <= 0.) lands(w); }
        else {
            w->vs += fmax(-600. * dt, fmin(600. * dt, sink - w->vs)); w->ra += w->vs / 60. * dt;
            w->ias += w->at == UP ? 0.5 * dt : w->ra < 40. ? -1. * dt : 0.;
            if (w->ra <= 0. && w->vs < 0.) lands(w);
        }
    } else if (w->hop > 0. && w->since > 0.6 && w->at == ON) { w->on_ground = 0; w->ra = 3.; }
    /* PRIM, surfaces, BCU */
    w->order = w->on_ground && w->idle && (p->armed || w->lever[1] < 0. || w->lever[2] < 0.) && (w->ias > COP_SPIN_KT || w->order);
    if (w->at == UP || w->at == DOWN || w->at == RUNWAY || w->at == ROTATING) w->order = 0;
    w->deg = fmax(0., fmin(50., w->deg + (w->order && (!p->spoilers_dead || (p->spoilers_by_hand > 0. && w->since > p->spoilers_by_hand)) ? 45. : -45.) * dt));
    if (w->on_ground && (w->at == ON || w->at == REJECTED)) w->nose = w->nose || w->at == REJECTED || w->since > 5.;
    w->braking = p->autobrake && !p->autobrake_dead && w->order && w->deg > 15. && (w->nose || w->out_for > 5.) && !(p->feet > 0. && w->since > p->feet) && (p->autobrake != 1 || w->ias < 110.);
    w->brakes = w->braking ? w->brakes + dt : 0.;
    want = !w->braking ? 0. : p->autobrake == 6 ? 6. : (p->autobrake == 1 ? 1.8 : 1.5 + 0.5 * (p->autobrake - 1)) * fmin(1., w->brakes / 2.5);
    drag = 0.05 + w->ias * w->ias * (w->on_ground ? 0.00002 + 0.00002 * w->deg / 50. : 0.);
    if (w->on_ground) {
        const double free_run = drag - push, feet = p->feet > 0. && w->since > p->feet && w->at >= ON ? p->push : 0.;
        const double slow = (w->braking ? fmin(4.5, fmax(free_run, want)) : free_run) + feet;
        w->slowing += (slow - w->slowing) * fmin(1., dt / 0.3);
        w->ias = fmax(0., w->ias - w->slowing * 1.944 * dt);
    } else w->slowing = 0.;
    w->light = w->braking && w->slowing > (p->autobrake == 6 ? 2.7 : 0.8 * want) && w->brakes > 0.3;
    /* the aircraft's voice: V1 0.3 s after V1 - 4, RETARD until the levers are at idle */
    if (w->at == RUNWAY && p->v1 > 0. && w->ias > p->v1 - 4. + 0.3 * 1.944 * -w->slowing && !w->v1_said && w->ias > 80.) { w->v1_said = 1; w->voice_until = w->t + 0.9; CHECK(w->wall >= w->quiet_from - 0.32 || w->rate != w->rate_said); }
    if (w->at == DOWN || w->at == ON) if (w->ra < 20. && w->lever[0] > 2. && w->t > w->retard_next && w->retards < 6) { ++w->retards; w->voice_until = w->t + 0.9; w->retard_next = w->t + 1.5; }
    /* what is true, and for how long */
    { const int stops = w->at == ON || w->at == REJECTED;
      int all = 1, any = 0;
      dt = fmin(dt, 0.2);
      for (i = 0; i < 2; ++i) if (w->lever[1 + i] < 0.) { any = 1; all &= w->open[i] >= 0.99; w->shut_for[i] = w->open[i] >= 0.99 ? 0. : w->shut_for[i] + dt; } else w->shut_for[i] = 0.;
      w->green_for = stops && any && all ? w->green_for + dt : 0.;
      w->out_for = stops && w->deg > 15. && w->order ? w->out_for + dt : 0.;
      w->light_for = stops && w->light ? w->light_for + dt : 0.;
      w->down_for = stops ? w->down_for + dt : 0.; }
}
static CopIn shows(const World *w, double dt, double rate)
{
    CopIn in;
    memset(&in, 0, sizeof in);
    in.dt = dt; in.rate = rate; in.live = in.heard = 1;
    in.voice = w->t < w->voice_until || (w->ra < 20. && !w->on_ground && w->lever[0] > 2. && w->retards && w->retards < 6);
    in.ias_valid = in.ra_valid = in.vs_valid = in.reverse_known = 1;
    in.ias = w->ias + w->noise; in.wheels_kt = w->ias; in.ra = w->ra; in.vs = w->vs;
    in.v1_voice = w->p.v1 > 0. ? w->p.v1 - 4. : 0.; in.vr = w->p.vr;
    in.on_ground = w->on_ground; in.gear_lever_down = w->gear_down;
    for (int i = 0; i < 4; ++i) { in.running[i] = !(w->failed >> i & 1); in.tla[i] = w->lever[i]; in.n1[i] = w->n1[i]; in.n1_asked[i] = asks(w->lever[i]); }
    in.spoilers_set = w->p.armed; in.spoilers_out = w->order && w->deg > 15.;
    in.reverse_green[0] = w->open[0] >= 0.99; in.reverse_green[1] = w->open[1] >= 0.99;
    in.autobrake = w->p.feet > 0. && w->since > w->p.feet && w->at >= ON ? 0 : w->p.autobrake; in.braking = w->braking; in.decel_light = w->light;
    in.pedals = w->p.feet > 0. && w->since > w->p.feet && w->at >= ON;
    in.slowing = w->slowing;
    return in;
}

/* ---- Every call, in every flight ---- */
static int near(double kt, double want) { return kt >= want && kt < want + 4.; }
static void judge(World *w, const CopIn *in, int call)
{
    const int stops = w->at == ON || w->at == REJECTED, rolls = w->at == RUNWAY || w->at == ROTATING;
    const double late = 3.3 + 2. * in->dt * in->rate;
    CHECK(call > COP_SILENT && call < COP_CALLS && in->live && !in->paused && in->rate <= 2.1 && in->heard);
    CHECK(!in->voice);                                                          /* not on top of the aircraft ... */
    CHECK(w->wall >= w->quiet_from - 1e-6);                                     /* ... or of the call before */
    CHECK(++w->said[call] == 1);
    CHECK(in->ias > 60.  || call == COP_THRUST_SET);
    switch (call) {
    case COP_THRUST_SET:
        CHECK(rolls && in->ias < 80. && in->ias > 30. && !w->failed);
        for (int i = 0; i < 4; ++i) CHECK(w->n1[i] > 85.);
        break;
    case COP_HUNDRED: CHECK(rolls && near(in->ias, 100.)); break;
    case COP_ROTATE: CHECK(rolls && in->on_ground && w->p.vr > 0. && near(in->ias, w->p.vr)); break;
    case COP_CLIMB: CHECK(w->at == UP && w->ra > 30. && w->ra < 500. && w->vs > 300. && w->gear_down); break;
    case COP_SPOILERS: CHECK(stops && w->out_for > 0. && w->out_for < late + 0.1); break;
    case COP_NO_SPOILERS: CHECK(stops && w->deg <= 15. && w->down_for > 2.9 && w->idle && !w->said[COP_SPOILERS]); break;
    case COP_REVERSE: CHECK(stops && w->green_for > 0. && w->green_for < late + 0.2); break;
    case COP_NO_REVERSE: CHECK(stops && w->shut_for[0] >= 4.9 && w->shut_for[1] >= 4.9 && w->shut_for[0] < 5. + late); break;
    case COP_NO_REVERSE_2: CHECK(stops && w->shut_for[0] >= 4.9 && w->shut_for[1] < 0.1 && w->shut_for[0] < 5. + late); break;
    case COP_NO_REVERSE_3: CHECK(stops && w->shut_for[1] >= 4.9 && w->shut_for[0] < 0.1 && w->shut_for[1] < 5. + late); break;
    case COP_DECEL: CHECK(stops && (w->slowing > 1.4 || w->brakes > 2.4) && (in->pedals || (w->light && w->light_for < late + 2.5))); break;
    case COP_NO_DECEL: CHECK(stops && w->slowing < 1.4 && in->autobrake > 1 && !in->pedals && w->down_for > 3.9 && !w->said[COP_DECEL]); break;
    case COP_SEVENTY: CHECK(stops && in->ias <= 70. && in->ias > 66.); break;
    default: break;
    }
    CHECK(w->said[COP_REVERSE] + w->said[COP_NO_REVERSE] + w->said[COP_NO_REVERSE_2] + w->said[COP_NO_REVERSE_3] <= 2);
    ++w->count; ++total[call];
    w->quiet_from = w->wall + cop_calls[call].s + 0.3; w->rate_said = in->rate;
    snprintf(w->heard + strlen(w->heard), sizeof w->heard - strlen(w->heard), "%s%s", w->heard[0] ? ", " : "", cop_calls[call].words);
}
static int frame(World *w, double dt, double rate)       /* dt on the wall's clock */
{
    CopIn in;
    int call;
    w->rate = rate; moves(w, dt * rate); w->wall += dt;
    in = shows(w, dt, rate);
    if ((call = a380x_copilot_update(&w->c, &in))) judge(w, &in, call);
    return call;
}
static void run(World *w, double seconds, double fps) { for (int i = 0; i < (int)(seconds * fps); ++i) frame(w, 1. / fps, 1.); }
/* What is said in the whole flight, at 20, 33 and 60 frames a second */
static void flies(int line, const char *name, Plan p, const char *want)
{
    static const double fps[3] = {20., 33., 60.};
    for (int i = 0; i < 3; ++i) {
        World w = begin(p);
        flight = name; run(&w, 170., fps[i]);
        ++checks;
        if (strcmp(w.heard, want)) { printf("%d: %s at %.0f frames a second: %s\n   not: %s\n", line, name, fps[i], w.heard, want); ++failures; }
    }
}
#define FLIES(name, want, ...) flies(__LINE__, name, (Plan){__VA_ARGS__}, want)

static void test_flights(void)
{
    FLIES("take-off", "Thrust set, One hundred knots, Rotate, Positive climb", .v1 = 136., .vr = 142., .stay_up = 1);
    FLIES("take-off with VR at V1", "Thrust set, One hundred knots, Rotate, Positive climb", .v1 = 142., .vr = 142., .stay_up = 1);
    FLIES("a light aircraft", "Thrust set, One hundred knots, Rotate, Positive climb", .v1 = 118., .vr = 121., .power = 3., .stay_up = 1);
    FLIES("no V speeds", "Thrust set, One hundred knots, Positive climb", .stay_up = 1);
    FLIES("engine failed at V1", "Thrust set, One hundred knots, Rotate, Positive climb", .v1 = 136., .vr = 142., .fail_engine = 2, .fail_kt = 137., .stay_up = 1);
    FLIES("engine failed at 40 kt", "One hundred knots, Rotate, Positive climb", .v1 = 136., .vr = 142., .fail_engine = 4, .fail_kt = 40., .stay_up = 1);
    FLIES("the gear is up at once", "Thrust set, One hundred knots, Rotate", .v1 = 136., .vr = 142., .stay_up = 1, .gear_up_ra = 20.);
    /* rejected take-offs */
    FLIES("rejected at 120 kt", "Thrust set, One hundred knots, Ground spoilers, De-cel, Reverse green, Seventy knots", .v1 = 136., .vr = 142., .reject_kt = 120., .armed = 1, .autobrake = 6, .reverse = 3);
    FLIES("rejected, braked by foot", "Thrust set, One hundred knots, Ground spoilers, De-cel, Seventy knots", .v1 = 150., .vr = 155., .reject_kt = 140., .armed = 1, .feet = 1.);
    FLIES("rejected, nothing works", "Thrust set, One hundred knots, No ground spoilers, No de-cel, No reverse, De-cel, Seventy knots", .v1 = 150., .vr = 155., .reject_kt = 140., .armed = 1, .autobrake = 6, .autobrake_dead = 1, .spoilers_dead = 1, .reverse = 3, .reverse_dead = 3, .feet = 12.);
    FLIES("rejected at 50 kt", "", .v1 = 136., .vr = 142., .reject_kt = 45., .armed = 1, .autobrake = 6, .reverse = 3);
    /* landings */
    FLIES("landing with autobrake", "Ground spoilers, Reverse green, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 2, .reverse = 3);
    FLIES("landing with autobrake HI, no reverse", "Ground spoilers, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 5);
    FLIES("landing with foot brakes", "Ground spoilers, Reverse green, De-cel, Seventy knots", .approach = 1, .armed = 1, .reverse = 3, .feet = 7.);
    FLIES("landing with BTV", "Ground spoilers, Reverse green, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 1, .reverse = 3);
    FLIES("BTV waits", "Ground spoilers, Seventy knots", .approach = 1, .armed = 1, .autobrake = 1, .autobrake_dead = 1);
    FLIES("rolls out without brakes", "Ground spoilers, Seventy knots", .approach = 1, .armed = 1);
    FLIES("levers pulled late", "Ground spoilers, Reverse green, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 2, .reverse = 3, .idle_after = 3.5);
    FLIES("spoilers forgotten", "No ground spoilers, No de-cel, Seventy knots", .approach = 1, .autobrake = 2);
    FLIES("spoilers forgotten, reversers bring them out", "Ground spoilers, Reverse green, De-cel, Seventy knots", .approach = 1, .autobrake = 2, .reverse = 3);
    FLIES("spoilers failed", "No ground spoilers, Reverse green, De-cel, Seventy knots", .approach = 1, .armed = 1, .spoilers_dead = 1, .reverse = 3, .feet = 6.);
    FLIES("spoilers come late", "No ground spoilers, Ground spoilers, De-cel, Seventy knots", .approach = 1, .armed = 1, .spoilers_dead = 1, .spoilers_by_hand = 6., .feet = 8.);
    FLIES("reverser 2 failed", "Ground spoilers, No reverse engine two, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 2, .reverse = 3, .reverse_dead = 1);
    FLIES("reverser 3 failed", "Ground spoilers, No reverse engine three, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 2, .reverse = 3, .reverse_dead = 2);
    FLIES("both reversers failed", "Ground spoilers, No reverse, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 2, .reverse = 3, .reverse_dead = 3);
    FLIES("only reverser 3 used", "Ground spoilers, Reverse green, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 2, .reverse = 2);
    FLIES("autobrake failed", "Ground spoilers, No de-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 3, .autobrake_dead = 1);
    FLIES("autobrake failed, then the feet", "Ground spoilers, No de-cel, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 3, .autobrake_dead = 1, .feet = 12.);
    /* bounces */
    FLIES("bounce", "Ground spoilers, Reverse green, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 2, .reverse = 3, .bounce = {1.4});
    FLIES("two bounces", "Ground spoilers, Reverse green, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 2, .reverse = 3, .bounce = {3., 1.});
    FLIES("a skip that is no bounce", "Ground spoilers, Reverse green, De-cel, Seventy knots", .approach = 1, .armed = 1, .autobrake = 2, .reverse = 3, .bounce = {0.3, 0.3});
    /* touch-and-go: spoilers and autobrake stay off, and nobody is told that they are missing; in the full stop after it he is */
    FLIES("touch-and-go", "Positive climb, De-cel, No ground spoilers, Seventy knots", .approach = 1, .goes = 1, .go_after = 5., .feet = 9.);
    FLIES("touch-and-go with all of it armed", "Ground spoilers, Positive climb, Ground spoilers, De-cel, Seventy knots", .approach = 1, .goes = 1, .go_after = 3., .armed = 1, .autobrake = 2);
    FLIES("off again with climb thrust only", "Ground spoilers, Ground spoilers, De-cel, Seventy knots", .approach = 1, .goes = 1, .go_after = 3., .armed = 1, .autobrake = 2, .go_tla = 30.);
    /* a whole circuit: everything once more */
    FLIES("circuit", "Thrust set, One hundred knots, Rotate, Positive climb, Ground spoilers, Reverse green, De-cel, Seventy knots", .v1 = 136., .vr = 142., .armed = 1, .autobrake = 3, .reverse = 3);
}

/* ---- Switched on in the middle, and what must keep him silent ---- */
static void silent_until(World *w, double kt_or_ra, int upwards, int at)      /* the flight goes on without him */
{
    for (int i = 0; i < 30000 && !(w->at == at && (at == UP ? w->ra : w->ias) * (upwards ? 1 : -1) >= kt_or_ra * (upwards ? 1 : -1)); ++i) moves(w, 1. / 30.);
}
#define HEARS(w, want) do { ++checks; if (strcmp((w).heard, want)) { printf("%d: %s: %s\n   not: %s\n", __LINE__, flight, (w).heard, want); ++failures; } } while (0)
static void test_middle(void)
{
    const Plan out = {.v1 = 136., .vr = 142., .stay_up = 1}, home = {.approach = 1, .armed = 1, .autobrake = 2, .reverse = 3};
    World w;
    flight = "switched on in the middle";
    w = begin(out); silent_until(&w, 78., 1, RUNWAY); run(&w, 60., 30.); HEARS(w, "One hundred knots, Rotate, Positive climb");
    w = begin(out); silent_until(&w, 101., 1, RUNWAY); run(&w, 60., 30.); HEARS(w, "Rotate, Positive climb");
    w = begin(out); silent_until(&w, 0., 1, ROTATING); run(&w, 60., 30.); HEARS(w, "Positive climb");
    w = begin(out); silent_until(&w, 5., 1, UP); run(&w, 60., 30.); HEARS(w, "");
    w = begin(home); silent_until(&w, 200., 0, DOWN); run(&w, 90., 30.); HEARS(w, "Ground spoilers, Reverse green, De-cel, Seventy knots");
    w = begin(home); silent_until(&w, 130., 0, ON); run(&w, 90., 30.); HEARS(w, "");
    w = begin(home); silent_until(&w, 40., 0, ON); run(&w, 90., 30.); HEARS(w, "");

    flight = "pause, replay, load, a rate that is none";
    for (int how = 0; how < 4; ++how) {                              /* he has just begun to speak */
        World at;
        w = begin(out); for (int i = 0; i < 30000 && !w.heard[0]; ++i) frame(&w, 1. / 30., 1.);
        HEARS(w, "Thrust set"); CHECK(w.c.busy > 1.);
        at = w;
        for (int i = 0; i < 300; ++i) {
            CopIn in;
            if (how) moves(&at, 1. / 30.);
            in = shows(how ? &at : &w, 1. / 30., how == 3 ? 1. / 0. : 1.);
            in.paused = how == 0; in.live = how == 0 || how == 3;
            CHECK(a380x_copilot_update(&w.c, &in) == COP_SILENT);
        }
        CHECK(w.c.busy == 0.);                                         /* the words of before are over, also in a pause */
        w.wall += 10.;
        run(&w, 60., 30.);
        HEARS(w, "Thrust set, One hundred knots, Rotate, Positive climb");
    }
    flight = "twice the normal time";
    w = begin((Plan){.v1 = 136., .vr = 142., .stay_up = 1, .power = 1.8}); for (int i = 0; i < 3000; ++i) frame(&w, 1. / 40., 2.);
    HEARS(w, "Thrust set, One hundred knots, Rotate, Positive climb");
    w = begin(home); for (int i = 0; i < 3000; ++i) frame(&w, 1. / 40., 2.);
    CHECK(strstr(w.heard, "Ground spoilers") && strstr(w.heard, "Seventy knots"));
    w = begin(home); for (int i = 0; i < 3000; ++i) frame(&w, 1. / 40., i & 1 ? 2.06 : 1.95);        /* as X-Plane may measure it */
    CHECK(strstr(w.heard, "Ground spoilers") && strstr(w.heard, "Seventy knots"));
    w = begin(home); for (int i = 0; i < 3000; ++i) frame(&w, 1. / 40., 2.2);
    HEARS(w, "");
    flight = "four times as fast for a while";                       /* silent, but he has looked on: nothing twice, nothing late, the rest as always */
    w = begin(out); while (w.ias < 60.) frame(&w, 1. / 30., 1.);
    while (w.ias < 95.) frame(&w, 1. / 30., 4.);
    run(&w, 60., 30.); HEARS(w, "Thrust set, One hundred knots, Rotate, Positive climb");
    w = begin(home); while (w.at != ON || w.since < 2.) frame(&w, 1. / 30., 1.);
    HEARS(w, "Ground spoilers");
    while (w.ias > 95.) frame(&w, 1. / 30., 4.);
    run(&w, 90., 30.); HEARS(w, "Ground spoilers, Seventy knots");
}
static void test_inputs(void)
{
    static const double v1[] = {100., 101., 102., 103., 104., 105., 107., 110., 112., 114.};
    World w;
    CopIn in;
    flight = "V1 right after 100 kt";                                /* judge() and moves() look after the two voices */
    for (int i = 0; i < 10; ++i) for (double more = 0.; more < 8.; more += 1.) {
        w = begin((Plan){.v1 = v1[i], .vr = v1[i] + more, .stay_up = 1, .power = 1.6 + 0.2 * more}); run(&w, 60., 30.);
        CHECK(w.v1_said && w.said[COP_CLIMB] == 1);
        if (v1[i] >= 114.) CHECK(w.said[COP_HUNDRED] == 1);
    }
    flight = "a warning that goes on";
    w = begin((Plan){.v1 = 136., .vr = 142., .stay_up = 1});
    for (int i = 0; i < 3000; ++i) { moves(&w, 1. / 30.); in = shows(&w, 1. / 30., 1.); in.voice = 1; CHECK(!a380x_copilot_update(&w.c, &in)); }
    flight = "outside view";
    w = begin((Plan){.approach = 1, .armed = 1, .autobrake = 2, .reverse = 3});
    for (int i = 0; i < 3000; ++i) { moves(&w, 1. / 30.); in = shows(&w, 1. / 30., 1.); in.heard = 0; CHECK(!a380x_copilot_update(&w.c, &in)); }
    flight = "nothing on the captain's screens";
    for (int k = 0; k < 2; ++k) {
        static const char *const what[2] = {"Thrust set", "Ground spoilers, De-cel"};
        w = begin(k ? (Plan){.approach = 1, .armed = 1, .autobrake = 2, .reverse = 3} : (Plan){.v1 = 136., .vr = 142., .stay_up = 1});
        for (int i = 0; i < 3000; ++i) {
            int call;
            moves(&w, 1. / 30.); w.wall += 1. / 30.; in = shows(&w, 1. / 30., 1.);
            in.ias_valid = in.ra_valid = in.vs_valid = in.reverse_known = 0; in.ias = in.ra = in.vs = NAN;
            if ((call = a380x_copilot_update(&w.c, &in))) { in.ias = in.wheels_kt; judge(&w, &in, call); }
        }
        HEARS(w, what[k]);
    }
    flight = "numbers that are none";
    w = begin((Plan){.v1 = 136., .vr = 142., .stay_up = 1});
    for (int i = 0; i < 3000; ++i) {
        moves(&w, 1. / 30.); in = shows(&w, 1. / 30., 1.);
        in.dt = in.rate = in.ias = in.ra = in.vs = in.v1_voice = in.vr = in.wheels_kt = in.slowing = NAN;
        for (int k = 0; k < 4; ++k) in.tla[k] = in.n1[k] = in.n1_asked[k] = NAN;
        CHECK(!a380x_copilot_update(&w.c, &in));
    }
    flight = "parked and taxiing";
    memset(&w, 0, sizeof w);
    for (int i = 0; i < 20000; ++i) {
        in = shows(&w, 1. / 30., 1.); in.on_ground = 1; in.gear_lever_down = 1; in.spoilers_set = i & 512; in.autobrake = 6; in.pedals = i & 64; in.braking = 0;
        for (int k = 0; k < 4; ++k) in.tla[k] = (i / 100) % 33;
        in.ias = in.wheels_kt = fabs(fmod(i * 0.01, 120.) - 60.); in.slowing = 2.;
        CHECK(!a380x_copilot_update(&w.c, &in));
    }
    flight = "power check against the brakes";
    memset(&w.c, 0, sizeof w.c);
    for (int i = 0; i < 1000; ++i) {
        in = shows(&w, 1. / 30., 1.); in.on_ground = 1;
        for (int k = 0; k < 4; ++k) in.tla[k] = i > 100 && i < 800 ? 45. : 0., in.n1[k] = in.n1_asked[k] = 95.;
        CHECK(!a380x_copilot_update(&w.c, &in));
    }
    /* another airport while he is at it: the numbers jump, nothing is called */
    flight = "somewhere else";
    for (int k = 0; k < 6; ++k) {
        World there;
        w = begin(k < 3 ? (Plan){.v1 = 136., .vr = 142., .stay_up = 1} : (Plan){.approach = 1, .armed = 1, .autobrake = 2, .reverse = 3});
        run(&w, k % 3 == 0 ? 12. : k % 3 == 1 ? 22. : 34., 30.);
        there = begin((Plan){.approach = k & 1}); levers(&there, k & 1 ? 25. : 0.);
        w.heard[0] = 0;
        for (int i = 0; i < 90; ++i) { in = shows(&there, 1. / 30., 1.); CHECK(!a380x_copilot_update(&w.c, &in)); }
    }
}

/* ---- By hand: one thing at a time ---- */
static Copilot hand;
static CopIn on;
static char words[300];
static void goes_on(double seconds)
{
    for (int i = 0; i < (int)(seconds * 20. + 0.5); ++i) {
        const int call = a380x_copilot_update(&hand, &on);
        if (call) snprintf(words + strlen(words), sizeof words - strlen(words), "%s%s", words[0] ? ", " : "", cop_calls[call].words);
    }
}
static void levers_to(double tla) { for (int i = 0; i < 4; ++i) on.tla[i] = tla; }
static void starts(int in_the_air, double ias)      /* on the approach, or in the take-off roll with the thrust not yet set */
{
    memset(&hand, 0, sizeof hand); memset(&on, 0, sizeof on); words[0] = 0;
    on.dt = 0.05; on.rate = 1.; on.live = on.heard = on.ias_valid = on.ra_valid = on.vs_valid = on.reverse_known = on.gear_lever_down = 1;
    for (int i = 0; i < 4; ++i) on.running[i] = 1, on.n1[i] = 60., on.n1_asked[i] = 90.;
    on.on_ground = !in_the_air; on.ias = in_the_air ? ias : 0.; goes_on(1.);
    if (!in_the_air) { levers_to(45.); on.ias = ias; goes_on(1.); }
    on.wheels_kt = on.ias;
}
static void touches(void) { on.on_ground = 1; levers_to(0.); }
static void lands_well(void) { starts(1, 135.); touches(); on.spoilers_out = 1; goes_on(1.6); words[0] = 0; }     /* the spoilers are out, and called */
#define SAID(want) do { ++checks; if (strcmp(words, want)) { printf("%d: %s\n   not: %s\n", __LINE__, words, want); ++failures; } words[0] = 0; } while (0)
static void test_by_hand(void)
{
    flight = "by hand";
    /* RETARD is still heard when the spoilers come out, and it bounces before he can say it */
    starts(1, 135.); touches(); on.spoilers_out = on.voice = 1; goes_on(1.); on.on_ground = 0; goes_on(0.6); on.voice = 0; goes_on(1.); SAID("");
    on.on_ground = 1; goes_on(1.); SAID("Ground spoilers");
    /* the wheels leave the ground for a moment: the three seconds go on */
    starts(1, 135.); touches(); on.spoilers_set = 1; goes_on(2.); on.on_ground = 0; goes_on(0.3); on.on_ground = 1; goes_on(0.5); SAID(""); goes_on(0.4); SAID("No ground spoilers");
    /* up again without take-off thrust is no take-off */
    starts(1, 135.); touches(); goes_on(1.); on.on_ground = 0; on.ra = 80.; on.vs = 900.; goes_on(5.); SAID("");
    /* an engine that has gone out counts as failed while it still turns */
    starts(0, 50.); for (int i = 0; i < 4; ++i) on.n1[i] = 89.; on.running[3] = 0; goes_on(3.); SAID("");
    on.running[3] = 1; goes_on(1.); SAID("Thrust set");
    starts(0, 50.); for (int i = 0; i < 4; ++i) on.n1[i] = 95., on.n1_asked[i] = 0.; goes_on(3.); SAID("");
    /* a long sentence of another voice: that the thrust is set can still be said, but not at 80 kt */
    starts(0, 50.); for (int i = 0; i < 4; ++i) on.n1[i] = 89.; on.voice = 1; goes_on(8.); SAID(""); on.voice = 0; goes_on(1.); SAID("Thrust set");
    starts(0, 50.); for (int i = 0; i < 4; ++i) on.n1[i] = 89.; on.voice = 1; goes_on(8.); on.ias = 80.; goes_on(0.1); on.voice = 0; goes_on(5.); SAID("");
    /* three engines from the start: they are all that run */
    starts(0, 0.); levers_to(0.); goes_on(1.); on.running[0] = 0; on.n1[0] = 0.; levers_to(45.); on.ias = 50.; for (int i = 1; i < 4; ++i) on.n1[i] = 89.; goes_on(2.); SAID("Thrust set");
    /* the lever of engine 3 comes four seconds after that of engine 2, whose reverser is dead */
    lands_well(); on.tla[1] = -20.; goes_on(4.); on.tla[2] = -20.; goes_on(1.9); SAID(""); on.reverse_green[1] = 1; goes_on(0.2); SAID("No reverse engine two");
    lands_well(); on.tla[1] = -20.; goes_on(4.); on.tla[2] = -20.; goes_on(4.8); SAID(""); goes_on(0.4); SAID("No reverse");
    on.reverse_green[0] = 1; goes_on(5.); SAID(""); on.reverse_green[1] = 1; goes_on(2.); SAID("Reverse green"); on.reverse_green[0] = 0; goes_on(9.); SAID("");
    /* stowed before it was open */
    lands_well(); on.tla[1] = on.tla[2] = -6.; goes_on(4.); levers_to(0.); goes_on(5.); on.tla[1] = on.tla[2] = -6.; goes_on(4.); SAID("");
    /* the E/WD is dark: nobody knows */
    lands_well(); on.reverse_known = 0; on.tla[1] = on.tla[2] = -20.; goes_on(12.); SAID("");
    /* light feet, with the autobrake still armed: the crew brakes as it likes */
    starts(1, 135.); touches(); on.autobrake = 3; on.spoilers_out = on.pedals = 1; on.slowing = 0.8; goes_on(15.); SAID("Ground spoilers");
    /* it has slowed down: that it does so less in the end is no news, nor that the spoilers go in */
    starts(1, 135.); touches(); on.autobrake = 3; on.spoilers_out = on.braking = on.decel_light = 1; on.slowing = 2.; goes_on(6.); SAID("Ground spoilers, De-cel");
    on.slowing = 0.3; on.decel_light = on.spoilers_out = 0; goes_on(20.); SAID("");
    /* two have waited: the older one first */
    starts(1, 135.); touches(); on.voice = on.spoilers_out = 1; goes_on(1.); on.tla[1] = on.tla[2] = -20.; on.reverse_green[0] = on.reverse_green[1] = 1; goes_on(1.); on.voice = 0; goes_on(4.);
    SAID("Ground spoilers, Reverse green");
    /* VR is more important than 100 kt */
    starts(0, 98.); on.vr = 102.; on.voice = 1; on.ias = 101.; goes_on(0.1); on.ias = 102.5; goes_on(0.1); on.voice = 0; goes_on(0.5); on.ias = 104.5; goes_on(3.); SAID("Rotate");
    /* a bad number for a moment */
    lands_well(); on.pedals = 1; on.slowing = NAN; goes_on(1.); on.slowing = 2.5; goes_on(4.); SAID("De-cel");
    /* 70 kt: once, not when the wind pushes the needle up again, and nothing after it */
    starts(1, 80.); touches(); on.ias = 69.5; goes_on(1.); SAID("Seventy knots"); on.ias = 71.; goes_on(3.); on.ias = 69.; on.pedals = 1; on.slowing = 3.; goes_on(5.); SAID("");
    /* rejected at 40 kt and off again */
    starts(0, 40.); levers_to(0.); on.autobrake = 6; goes_on(8.); SAID(""); levers_to(45.); on.ias = 99.; goes_on(1.); on.ias = 100.5; goes_on(1.); SAID("One hundred knots");
}

/* ---- Random flights ---- */
static unsigned seed;
static double chance(void) { seed = seed * 1103515245u + 12345u; return ((seed >> 16) & 0x7fff) / 32768.; }
static double between(double a, double b) { return a + (b - a) * chance(); }
static int one_in(int n) { return chance() * n < 1.; }
static void test_random(int flights)
{
    char name[40];
    for (int f = 1; f <= flights; ++f) {
        Plan p;
        World w;
        double dt, fps, rate = 1., gust = 0.;
        int out = 0, paused = 0, gone = 0, wild;
        seed = (unsigned)f * 2654435761u; snprintf(name, sizeof name, "random flight %d", f); flight = name;
        memset(&p, 0, sizeof p);
        p.power = between(1.2, 3.); p.approach = one_in(3); p.stay_up = one_in(6);
        if (!one_in(5)) { p.v1 = between(100., 160.); p.vr = p.v1 + (one_in(3) ? 0. : between(0., 12.)); }
        if (one_in(4)) p.reject_kt = between(20., p.vr > 0. ? p.vr : 138.);
        if (one_in(5)) { p.fail_engine = 1 + (int)between(0., 4.); p.fail_kt = between(10., 150.); }
        p.armed = !one_in(5); p.autobrake = one_in(3) ? 0 : (int)between(1., 6.); if (!p.approach && p.reject_kt > 0. && !one_in(3)) p.autobrake = 6;
        p.reverse = one_in(5) ? (int)between(0., 4.) : 3; if (one_in(4)) p.reverse_dead = (int)between(1., 4.);
        p.spoilers_dead = one_in(8); p.autobrake_dead = one_in(8); if (one_in(3)) p.spoilers_by_hand = between(2., 12.);
        if (one_in(2)) p.feet = between(1., 20.);
        p.push = between(0.5, 3.5);
        for (int i = 0; i < 2; ++i) if (one_in(4)) p.bounce[i] = between(0.1, 5.);
        p.goes = one_in(4) ? 1 + one_in(2) : 0; p.go_after = between(0.5, 9.); p.idle_after = one_in(2) ? 0. : between(0., 4.); p.gear_up_ra = between(20., 300.);
        fps = between(12., 80.); wild = one_in(2);
        w = begin(p);
        for (int i = 0; i < 200 * fps; ++i) {
            CopIn in;
            int call;
            dt = wild ? between(0.5, 1.6) / fps : 1. / fps;
            if (wild && one_in(3000)) dt = between(0.2, 2.);                         /* a hiccup */
            if (wild && one_in(400)) rate = one_in(2) ? 1. : between(1., 3.);
            if (wild && one_in(1500)) paused = (int)between(1., 200.);
            if (wild && one_in(3000)) gone = (int)between(1., 300.);
            if (wild && one_in(500)) out = (int)between(1., 200.);
            if (wild && one_in(300)) w.voice_until = fmax(w.voice_until, w.t + between(0.3, 4.));
            if (wild) { gust += (between(-2.5, 2.5) - gust) * fmin(1., dt * rate * 0.8); w.noise = gust; }
            if (paused) { in = shows(&w, dt, rate); in.paused = 1; CHECK(!a380x_copilot_update(&w.c, &in)); w.wall += dt; --paused; continue; }
            w.rate = rate; moves(&w, dt * rate); w.wall += dt;
            in = shows(&w, dt, rate); in.heard = out == 0; in.live = gone == 0;
            if (out) --out;
            if (gone) { --gone; anew(&w); }
            if ((call = a380x_copilot_update(&w.c, &in))) judge(&w, &in, call);
        }
        if (failures > 20) return;
    }
}

int main(void)
{
    test_flights();
    test_middle();
    test_inputs();
    test_by_hand();
    test_random(3000);
    flight = "all of them";
    for (int i = 1; i < COP_CALLS; ++i) { CHECK(total[i] > 100); CHECK(cop_calls[i].words[0] && cop_calls[i].s > 0.4); }
    printf("co-pilot callouts: %d checks, %d failed; in 3000 random flights and the others", checks, failures);
    for (int i = 1; i < COP_CALLS; ++i) printf(" %d %s%s", total[i], cop_calls[i].words, i + 1 < COP_CALLS ? "," : "\n");
    return failures != 0;
}
