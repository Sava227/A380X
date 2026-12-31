/* SPDX-License-Identifier: GPL-3.0-or-later
 * The co-pilot's callouts at take-off and landing (docs/COPILOT_CALLOUTS.md): which words, when, and when it is too late for them.
 * Without X-Plane: a380x_copilot.inc brings what the captain's screens show and speaks the words.
 *
 * Every call has one moment in a take-off or landing. It waits while the aircraft's own voice or the call before it is heard, and
 * while a speed that must be called in time (or the aircraft's V1) would come in the middle of it. When its time is over, or what
 * it says is no longer true, it is left out: a co-pilot who is late confuses more than one who says nothing. */
#ifndef A380X_COPILOT_H
#define A380X_COPILOT_H
#include <math.h>
#include <string.h>

#define COP_LATE_KT 4.          /* a speed is called up to so many knots after it */
#define COP_PATIENCE_S 3.       /* so long any other call may wait for its turn */
#define COP_GAP_S 0.3           /* the voice needs a moment to begin, and a breath after the words */
#define COP_SLOW_KT 70.         /* the last call; below this speed the pilots look outside */
#define COP_THRUST_BY_KT 80.    /* the thrust has to be set by then */
#define COP_MOST_RATE 2.1       /* faster than twice the normal time the words cannot follow; X-Plane measures it, and 2 is not always 2 */
#define COP_BOUNCE_S 10.        /* back on the runway within this: the same landing (or take-off) goes on */
#define COP_TAKEOFF_TLA 34.9    /* degrees: FLX/MCT is 35, TOGA 45 */
#define COP_IDLE_TLA 2.
#define COP_SPIN_KT 72.         /* the ground spoilers need wheels that turn as fast as this (A380X_GS_WHEEL_SPIN_KT) */
#define COP_REVERSE_S 5.        /* X-Plane opens the reversers in 2 s */
#define COP_SLOWS 1.6           /* m/s^2: the pilots feel it, and it is what makes the DECEL light come on in LO */

enum { COP_SILENT, COP_ROTATE, COP_HUNDRED, COP_SEVENTY,                       /* speeds: they go first */
       COP_THRUST_SET, COP_CLIMB, COP_SPOILERS, COP_NO_SPOILERS, COP_REVERSE, COP_NO_REVERSE, COP_NO_REVERSE_2, COP_NO_REVERSE_3,
       COP_DECEL, COP_NO_DECEL, COP_CALLS };
#define COP_BIT(call) (1u << (call))
#define COP_REVERSE_BITS (COP_BIT(COP_REVERSE) | COP_BIT(COP_NO_REVERSE) | COP_BIT(COP_NO_REVERSE_2) | COP_BIT(COP_NO_REVERSE_3))
/* The words, how long they last (as the Mac's voice says them), and the calls after which there is no more need for this one.
 * "De-cel": written in one word it is spoken like "dessel". */
static const struct { const char *words; double s; unsigned not_after; } cop_calls[COP_CALLS] = {
    {"", 0., 0}, {"Rotate", 0.7, 0}, {"One hundred knots", 1.2, 0}, {"Seventy knots", 1.1, 0}, {"Thrust set", 0.9, 0}, {"Positive climb", 1.1, 0},
    {"Ground spoilers", 1.2, 0}, {"No ground spoilers", 1.4, COP_BIT(COP_SPOILERS)}, {"Reverse green", 1.0, 0}, {"No reverse", 1.0, COP_REVERSE_BITS},
    {"No reverse engine two", 1.4, COP_REVERSE_BITS}, {"No reverse engine three", 1.6, COP_REVERSE_BITS}, {"De-cel", 0.7, 0}, {"No de-cel", 0.9, COP_BIT(COP_DECEL)}};

typedef struct {
    double dt, rate;                          /* s since the last frame on the wall's clock; simulated seconds in each of them */
    int live, paused;                         /* live 0: a replay, a situation on its way: what was is forgotten */
    int heard, voice;                         /* the pilot sits in the cockpit; the aircraft speaks or is about to */
    int ias_valid, ra_valid, vs_valid;        /* the captain's screens */
    double ias, ra, vs;                       /* kt, ft, ft/min */
    double v1_voice, vr;                      /* kt: where the aircraft says V1, VR of the FMS; 0: none */
    double wheels_kt;
    int on_ground, gear_lever_down;
    int running[4];
    double tla[4], n1[4], n1_asked[4];        /* degrees, reverse below 0; %, as the E/WD shows it and as the lever asks for it */
    int spoilers_set, spoilers_out;           /* armed or lever pulled; the surfaces are up */
    int reverse_known, reverse_green[2];      /* the E/WD shows engines 2 and 3; REV in green */
    int autobrake, braking, decel_light;      /* selected (1 is BTV), at work, DECEL */
    int pedals;                               /* the crew's feet */
    double slowing;                           /* m/s^2 */
} CopIn;

enum { COP_QUIET, COP_ROLL, COP_STOP, COP_AIR, COP_LANDED };     /* COP_STOP: rejected take-off; both end with the next one, slow is quiet */
typedef struct {
    int phase, seen, from_roll, engines;      /* seen: not the first frame; from_roll: this flight began with a take-off roll; bits of the engines that ran in it */
    double in_phase, off_ground;              /* simulated s */
    int ias_known;
    double ias, trend, slowing, vr;           /* IAS of the frame before; kt/s and m/s^2, smoothed; the VR that was called */
    unsigned had;                             /* calls that have had their moment */
    double wait[COP_CALLS], held[COP_CALLS];  /* s a call may still wait; s for which what it says has been true */
    double shut[2], idle, braking;            /* s: a reverser that was asked for is not open; levers at idle; the autobrake works */
    double busy;                              /* s until the last words are over, on the wall's clock */
} Copilot;

/* Nothing of before counts: a new flight, a loaded situation, after a replay. */
static inline void a380x_copilot_reset(Copilot *c)
{
    const double busy = c->busy;
    memset(c, 0, sizeof *c);
    c->busy = busy;
}

static inline double cop_speed(const CopIn *in) { return in->ias_valid ? in->ias : in->wheels_kt; }
static inline int cop_stops(const Copilot *c) { return c->phase == COP_STOP || c->phase == COP_LANDED; }
static inline int cop_idle(const CopIn *in)             /* as the PRIMs see it: more than two levers */
{
    int i, n = 0;
    for (i = 0; i < 4; ++i) n += in->tla[i] <= COP_IDLE_TLA;
    return n > 2;
}
static inline void cop_begin(Copilot *c, int phase)
{
    int i;
    for (i = 1; i < COP_CALLS; ++i) if (c->wait[i] > 0.) c->had &= ~COP_BIT(i);     /* not said yet: after a bounce it may come */
    c->phase = phase; c->in_phase = c->shut[0] = c->shut[1] = c->idle = c->braking = 0.;
    memset(c->wait, 0, sizeof c->wait); memset(c->held, 0, sizeof c->held);
}
static inline void cop_phase(Copilot *c, const CopIn *in, double step)
{
    int i, forward = 0, running = 0;
    for (i = 0; i < 4; ++i) if (in->running[i]) { running |= 1 << i; forward += in->tla[i] >= COP_TAKEOFF_TLA; }
    c->in_phase += step;
    c->off_ground = in->on_ground ? 0. : c->off_ground + step;
    if (!c->seen) {                                     /* switched on in the middle: only what is still to come is called */
        c->seen = 1; c->had = COP_BIT(COP_THRUST_SET); c->engines = running;
        cop_begin(c, !in->on_ground ? COP_AIR : forward >= 2 ? COP_ROLL : COP_QUIET);
        return;
    }
    if (c->phase == COP_AIR) {
        if (!in->on_ground) return;
        if (c->in_phase < COP_BOUNCE_S && c->from_roll && forward >= 2) { cop_begin(c, COP_ROLL); return; }
        if (c->in_phase >= COP_BOUNCE_S) c->had = 0;
        cop_begin(c, COP_LANDED);
    } else if (c->off_ground >= 0.5) {
        c->from_roll = c->phase == COP_ROLL;
        cop_begin(c, COP_AIR);
        return;
    }
    if (c->phase != COP_ROLL && forward >= 2) { c->had = 0; c->engines = running; cop_begin(c, COP_ROLL); }      /* also a touch-and-go */
    else if (c->phase == COP_ROLL && cop_idle(in)) { c->had = 0; cop_begin(c, COP_STOP); }
}

static inline void cop_ask(Copilot *c, int call)
{
    if (c->had & (COP_BIT(call) | cop_calls[call].not_after)) return;
    c->had |= COP_BIT(call); c->wait[call] = COP_PATIENCE_S;
}
/* A call whose words have to be true for some time before it is asked for, and still when they are spoken. */
static inline void cop_watch(Copilot *c, int call, int is, double need, double step)
{
    c->held[call] = is ? c->held[call] + fmin(step, 0.2) : 0.;                 /* one long frame proves nothing */
    if (is && c->held[call] >= need) cop_ask(c, call);
}
static inline int cop_true(const Copilot *c, int call) { return call <= COP_SEVENTY || c->held[call] > 0.; }
static inline int cop_passed(const Copilot *c, const CopIn *in, double kt)      /* from below, in this frame */
{
    return kt > 0. && c->ias_known && in->ias_valid && c->ias < kt && in->ias >= kt;
}
static inline void cop_speeds(Copilot *c, const CopIn *in)
{
    if (c->phase == COP_ROLL) {
        if (cop_passed(c, in, 100.)) cop_ask(c, COP_HUNDRED);
        if (cop_passed(c, in, in->vr) && !(c->had & COP_BIT(COP_ROTATE))) { cop_ask(c, COP_ROTATE); c->vr = in->vr; }
    }
    if (cop_stops(c) && c->ias_known && in->ias_valid && c->ias > COP_SLOW_KT && in->ias <= COP_SLOW_KT) cop_ask(c, COP_SEVENTY);
    if (!in->ias_valid || in->ias >= 100. + COP_LATE_KT) c->wait[COP_HUNDRED] = 0.;
    if (!in->ias_valid || in->ias >= c->vr + COP_LATE_KT) c->wait[COP_ROTATE] = 0.;
    if (!in->ias_valid || in->ias <= COP_SLOW_KT - COP_LATE_KT) c->wait[COP_SEVENTY] = 0.;
}
static inline void cop_roll(Copilot *c, const CopIn *in, double step)
{
    const double kt = cop_speed(in);
    int i, set = c->engines != 0 && kt > 35. && kt < COP_THRUST_BY_KT;          /* below 35 kt the FADEC holds the engines back */
    for (i = 0; i < 4; ++i) if (c->engines >> i & 1)                            /* one that has failed: the thrust is not set */
        set &= in->running[i] && in->n1_asked[i] > 0. && in->n1[i] >= in->n1_asked[i] - 1.5;
    cop_watch(c, COP_THRUST_SET, set, 0.5, step);
    if (set && c->wait[COP_THRUST_SET] > 0.) c->wait[COP_THRUST_SET] = COP_PATIENCE_S;      /* good until 80 kt, however long another voice needs */
}
static inline void cop_climb(Copilot *c, const CopIn *in, double step)          /* the call is for the gear: no use once the lever is up */
{
    cop_watch(c, COP_CLIMB, c->from_roll && in->gear_lever_down && c->in_phase < 20. && in->ra_valid && in->ra > 30. && in->ra < 500.
                            && in->vs_valid && in->vs > 300., 0.7, step);
}
static inline void cop_stopping(Copilot *c, const CopIn *in, double step)
{
    const int fast = cop_speed(in) > COP_SLOW_KT, idle = cop_idle(in);
    /* X-Plane may show the autobrake's own braking as pedals */
    const int feet = in->pedals && !in->braking, back = in->tla[1] < 0. || in->tla[2] < 0.;
    int i, asked = 0, green = 0, late = 0;
    /* Forgotten to arm them, or they failed: by brakes or reversers it is a full stop, so they should be out. */
    const int due = idle && in->wheels_kt > COP_SPIN_KT && (in->spoilers_set || back || in->pedals || in->autobrake > 0);
    cop_watch(c, COP_SPOILERS, fast && in->spoilers_out, 0.1, step);
    cop_watch(c, COP_NO_SPOILERS, fast && due && !in->spoilers_out, 3., step);

    for (i = 0; i < 2; ++i) {
        const int asks = in->reverse_known && in->tla[i + 1] < 0.;
        asked |= asks << i; green |= (asks && in->reverse_green[i]) << i;
        c->shut[i] = asks && !in->reverse_green[i] ? c->shut[i] + fmin(step, 0.2) : 0.;
        late |= (c->shut[i] >= COP_REVERSE_S) << i;
    }
    cop_watch(c, COP_REVERSE, fast && asked && green == asked, 0.2, step);
    if ((green | late) != asked) late = 0;                                      /* the other one was asked for later: still on its way */
    cop_watch(c, COP_NO_REVERSE, fast && late == 3, 0., step);
    cop_watch(c, COP_NO_REVERSE_2, fast && late == 1, 0., step);
    cop_watch(c, COP_NO_REVERSE_3, fast && late == 2, 0., step);

    c->idle = idle ? c->idle + step : 0.; c->braking = in->braking ? c->braking + step : 0.;
    /* What the autobrake wants grows for 2.5 s, and the light compares with that: it may come on before anything is felt. */
    cop_watch(c, COP_DECEL, fast && (in->braking ? in->decel_light && (c->slowing >= COP_SLOWS || c->braking > 2.5) : feet && c->slowing >= COP_SLOWS),
              in->braking ? 0.2 : 1., step);
    /* The autobrake begins 5 s after the spoilers at the latest, and they with the levers at idle. BTV brakes only when it has to. */
    cop_watch(c, COP_NO_DECEL, fast && in->autobrake > 1 && !feet && c->slowing < 1.2
                               && (c->braking > 4. || c->idle > (c->phase == COP_STOP ? 4. : 9.)), 0.5, step);
}

/* Would a speed that has to be called, or the aircraft's V1, come while these words are spoken? */
static inline int cop_soon(const Copilot *c, const CopIn *in, int call)
{
    const double a_second = c->trend * in->rate, then = in->ias + a_second * (cop_calls[call].s + COP_GAP_S);
    if (!in->ias_valid) return 0;
    if (cop_stops(c)) return !(c->had & COP_BIT(COP_SEVENTY)) && in->ias > COP_SLOW_KT && then <= COP_SLOW_KT;
    if (c->phase != COP_ROLL) return 0;
    return (!(c->had & COP_BIT(COP_HUNDRED)) && in->ias < 100. && then >= 100.)
        || (!(c->had & COP_BIT(COP_ROTATE)) && in->vr > 0. && in->ias < in->vr && then >= in->vr)
        || (in->v1_voice > 0. && in->ias < in->v1_voice + 0.6 * a_second && then >= in->v1_voice);       /* it begins 0.3 s after its speed */
}

/* One frame; the call that is to be spoken now, COP_SILENT for none. */
static inline int a380x_copilot_update(Copilot *c, const CopIn *in)
{
    const double dt = isfinite(in->dt) && in->dt > 0. ? in->dt : 0., step = dt * in->rate;
    int i, say = COP_SILENT;
    c->busy = fmax(0., c->busy - dt);                   /* the voice goes on in a pause */
    if (!in->live) { a380x_copilot_reset(c); return COP_SILENT; }
    if (in->paused || !(step > 0.) || !isfinite(step)) return COP_SILENT;
    if (in->ias_valid && c->ias_known) c->trend += ((in->ias - c->ias) / step - c->trend) * fmin(1., step / 0.7);
    else c->trend = 0.;
    if (isfinite(in->slowing)) c->slowing += (in->slowing - c->slowing) * fmin(1., step / 0.5);

    cop_phase(c, in, step);
    for (i = 1; i < COP_CALLS; ++i) c->wait[i] = fmax(0., c->wait[i] - step);
    cop_speeds(c, in);
    if (c->phase == COP_ROLL) cop_roll(c, in, step);
    else if (c->phase == COP_AIR) cop_climb(c, in, step);
    else if (cop_stops(c)) cop_stopping(c, in, step);
    c->ias = in->ias; c->ias_known = in->ias_valid;

    if (c->busy > 0. || in->voice || !in->heard || in->rate > COP_MOST_RATE) return COP_SILENT;     /* he looks on, so that nothing comes twice or late */
    for (i = 1; i < COP_CALLS; ++i)                     /* a speed, else the one that has waited longest */
        if (c->wait[i] > 0. && cop_true(c, i) && !cop_soon(c, in, i) && (!say || (say > COP_SEVENTY && c->wait[i] < c->wait[say]))) say = i;
    if (say) { c->wait[say] = 0.; c->busy = cop_calls[say].s + COP_GAP_S; }
    return say;
}
#endif
