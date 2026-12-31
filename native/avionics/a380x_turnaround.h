/* SPDX-License-Identifier: GPL-3.0-or-later
 * The turnaround at one press (docs/TURNAROUND.md): when the orders are given that the buttons of the Ground pages give, what the pilot reads
 * meanwhile and how long it still takes. Pure C without X-Plane: a380x_turnaround.inc tells it what it sees and carries out what it asks for. */
#ifndef A380X_TURNAROUND_H
#define A380X_TURNAROUND_H
#include "a380x_efb_flypad.h"

/* Work of the ground staff at the boarding speed Real, from Airbus' planning charts (Fast: a tenth, Instant: none) */
#define TA_CLEAN_S 1500.0                /* s: the cabin is cleaned */
#define TA_WATER_S 1500.0                /* s: fresh water at 60 l/min, the lavatories beside it */
#define TA_CATER_S 300.0                 /* s: the three catering trucks get ready, .. */
#define TA_TROLLEY_S 90.0                /* .. then each changes its trolleys one by one: */
#define TA_TROLLEYS (45.0 / 319.0)       /* of them for a passenger */
/* Every wait has an end: seconds until .. (from TA_LOOK_S on: of the clock, because jet bridges and disks do not hurry with the time acceleration) */
#define TA_WAIT_S 3600.0                 /* .. it gives up an aircraft that is not parked */
#define TA_PLACE_S 30.0                  /* .. power and air come, because nobody knows where they stand beside the bridges */
#define TA_LATE_S 90.0                   /* .. the others come though bridges or stairs are not there yet */
#define TA_LOOK_S 60.0                   /* .. the stairs come, because nobody knows whether a bridge can: a slow disk still reads the airport's data */
#define TA_OPENS_S 30.0                  /* .. a door at a bridge or the stairs does not open by itself any more: the pilot has to do it */
#define TA_NOWAY_S 300.0                 /* .. it ends, because nobody can get into the cabin */
#define TA_STILL_S 600.0                 /* .. it ends, because nothing is at work any more, whatever the reason: the net below all the others */
#define TA_CLEAR_S 300.0                 /* .. it ends, because the stand does not get clear */
#define TA_BEFORE_S 300.0                /* s before the plan's off-block time it is ready */
#define TA_TOGETHER_S 50.0               /* s before the end of the work nobody leaves alone any more */
#define TA_BRIDGE_S 45.0                 /* s of the clock a jet bridge needs, for the forecast: to come when nobody knows it, and to leave */
#define TA_MOVED_M 3.0                   /* the aircraft has moved */
#define TA_SAME_KG 50.0                  /* the tanks are at their target */
#define TA_MZFW_KG 373000.0
#define TA_MTOW_KG 510000.0
#define TA_TAXI_KG 2000.0                /* burned before the take-off, unless the plan says it */

typedef enum { TA_DEPARTURE, TA_ARRIVAL } TaMode;
typedef enum { TA_OFF, TA_WAIT, TA_WORK, TA_CLEAR, TA_ENDED } TaPhase;           /* waits for the aircraft or its time; works; all leave; over */
typedef enum { TA_PARKED, TA_ACCESS, TA_POWER, TA_AIR, TA_CLEAN, TA_CATER, TA_FUEL, TA_WATER, TA_CARGO, TA_PAX, TA_STAND, TA_STEPS } TaStep;
typedef enum { TA_LATER, TA_RUNS, TA_DONE, TA_HAND, TA_NONE } TaState;           /* HAND: ended by the pilot. NONE: not possible here, or nothing to do */

/* ---- The numbers ------------------------------------------------------------------------------------------------------------------------- */
typedef struct {
    int plan, chosen;                    /* 1 the SimBrief plan's, 0 the targets of the Fuel and Payload pages; .. though there is a plan */
    double fuel, cargo;                  /* kg; fuel < 0: no target; cargo with the bags */
    int pax;
    double pax_kg, bag_kg, taxi;
    int cut;                             /* the plan has more: 1 passengers than seats, 2 cargo than the holds take */
} TaLoad;

static const char *ta_mass(double kg, int metric)
{
    static char text[4][24];
    static int turn;
    char *out = text[turn = (turn + 1) & 3];
    snprintf(out, sizeof(text[0]), metric ? "%.0f kg" : "%.0f lb", metric ? kg : kg * 2.2046226);
    return out;
}
/* As FlyByWire's Fuel and Payload pages take a plan over: the block fuel to the next 100 kg, no more than the seats and holds take. NAN: not in it */
static void ta_from_plan(TaLoad *l, double block, double taxi, int pax, int bags, double cargo, double freight, double pax_kg, double bag_kg)
{
    const double room = fp_hold_max_kg[0] + fp_hold_max_kg[1] + fp_hold_max_kg[2];
    int i, seats = 0;
    memset(l, 0, sizeof(*l));
    for (i = 0; i < FP_STATIONS; ++i) seats += fp_station_seats[i];
    l->plan = 1;
    l->pax_kg = pax_kg >= 1.0 && pax_kg <= 300.0 ? pax_kg : FP_PAX_KG;
    l->bag_kg = bag_kg >= 0.0 && bag_kg <= 250.0 ? bag_kg : FP_BAG_KG;
    l->fuel = block > 0.0 && block < 1e6 ? ceil(block / 100.0 - 1e-4) * 100.0 : -1.0;
    l->taxi = taxi >= 0.0 && taxi < 2e4 ? taxi : TA_TAXI_KG;
    l->pax = pax > 0 ? pax : 0;
    if (l->pax > seats) { l->pax = seats; l->cut |= 1; }
    l->cargo = bags > 0 || !(cargo > 0.0) ? (bags > 0 ? bags * l->bag_kg : 0.0) + (freight > 0.0 ? freight : 0.0) : cargo;
    if (l->cargo > room) { l->cargo = room; l->cut |= 2; }
}
/* The seats for so many: everybody on board keeps his, only the difference comes or goes, where the cabin then is most like `usual` (the seats of so many;
 * it may be `out` itself) */
static void ta_seats(uint64_t *out, const uint64_t *seat, const uint64_t *usual, int pax)
{
    uint64_t want[FP_STATIONS];
    int n = fp_pax(seat), i;
    memcpy(want, seat, sizeof(want));
    for (; n != pax; n += n < pax ? 1 : -1) {
        const int come = n < pax;
        int at = -1, most = 0;
        uint64_t from, best;
        for (i = 0; i < FP_STATIONS; ++i) {
            const int have = fp_bits(want[i]), lack = come ? fp_bits(usual[i]) - have : have - fp_bits(usual[i]);
            if ((come ? have < fp_station_seats[i] : have > 0) && (at < 0 || lack > most)) { at = i; most = lack; }
        }
        if (at < 0) break;
        from = come ? fp_station_mask(at) & ~want[at] : want[at];
        best = come ? from & usual[at] : from & ~usual[at];
        if (best) from = best;
        want[at] ^= from & (~from + 1);
    }
    memcpy(out, want, sizeof(want));
}
/* The same with the cargo: no hold is unloaded for another one. A few kg are the rounding of the Payload page */
static void ta_holds(double *want, const double *hold, const double *usual, double kg)
{
    const double more = kg - hold[0] - hold[1] - hold[2];
    double part[FP_HOLDS], sum = 0.0;
    int i;
    for (i = 0; i < FP_HOLDS; ++i) sum += part[i] = fmax(0.0, more > 0.0 ? usual[i] - hold[i] : hold[i] - usual[i]);
    for (i = 0; i < FP_HOLDS; ++i) want[i] = fabs(more) > 3.0 && sum > 0.0 ? fmin(fp_hold_max_kg[i], hold[i] + more * part[i] / sum) : hold[i];
}
/* Why the aircraft cannot take these numbers, one sentence in `why`; 0: it can. oew: NAN when not known; fuel_now: for a load without a fuel target */
static int ta_too_much(const TaLoad *l, double oew, double max_fuel, double fuel_now, int metric, char *why, size_t size)
{
    const double zfw = oew + l->pax * l->pax_kg + l->cargo, block = l->fuel >= 0.0 ? l->fuel : fuel_now;
    if (l->fuel < 0.0 && l->pax == 0 && !(l->cargo > 0.0)) {
        snprintf(why, size, "%s", l->plan ? "The SimBrief plan names no fuel and no load" : l->chosen ? "No targets yet: set them on the Fuel and Payload pages, or choose the SimBrief plan" :
                 "No numbers yet: load a SimBrief plan on the Dashboard, or set the targets on the Fuel and Payload pages");
        return 1;
    }
    if (l->fuel > max_fuel + 1.0) snprintf(why, size, "The tanks take %s at most, the block fuel is %s", ta_mass(max_fuel, metric), ta_mass(l->fuel, metric));
    else if (zfw > TA_MZFW_KG + 1.0) snprintf(why, size, "Too heavy: %s without fuel, %s are allowed", ta_mass(zfw, metric), ta_mass(TA_MZFW_KG, metric));
    else if (zfw + block - l->taxi > TA_MTOW_KG + 1.0) snprintf(why, size, "Too heavy: %s at take-off, %s are allowed", ta_mass(zfw + block - l->taxi, metric), ta_mass(TA_MTOW_KG, metric));
    else return 0;
    return 1;
}

/* ---- What it sees and what it asks for ------------------------------------------------------------------------------------------------------- */
typedef struct {
    double dt, rate;                     /* s of the simulator since the last look, 0 in a pause; the time acceleration */
    double clock, off_block;             /* s of X-Plane's UTC day; of the plan, NAN without one */
    int metric;
    int ground, standing, engine, beacon, brake, tug, emergency;      /* brake: set, or chocks; tug: called, here or not gone yet */
    double moved;                        /* m from where the work began */
    int stage[GS_PAGE_SERVICES];         /* FP_SVC_.., the jet bridges too */
    double rest[GS_PAGE_SERVICES];       /* s of the simulator until one that comes is there, or one that leaves is gone; bridges: -1 when nobody knows */
    double back_s;                       /* s of the clock the airport's bridges need to leave, when that is more than TA_BRIDGE_S */
    int bridge;                          /* a jet bridge can come: 1 yes, 0 not known yet, -1 no */
    const char *said;                    /* what the jet bridges say about themselves */
    int stairs;                          /* there is room for the stairs */
    int places;                          /* it is known where the vehicles stand beside the bridges */
    unsigned access, open;               /* boarding doors (bit n = fp_board_door[n]) with a bridge or stairs; open ones */
    int ways;                            /* doors that passengers can use now or soon, for the forecast */
    int doors;                           /* doors that are not shut, without the cockpit's */
    int boarding, refuelling;
    int pax, pax_want, pax_move;         /* on board, planned, seats that still change */
    double cargo, cargo_want;            /* kg */
    int cargo_move;                      /* steps of FP_CARGO_STEP_KG that are left */
    double fuel, fuel_want;              /* kg; fuel_want < 0: no target */
    double fuel_rate;                    /* kg/s, 0: at once */
    double step_s;                       /* boarding: 5 s Real, 0.5 Fast, 0 at once */
} TaIn;
typedef struct {
    int begin;                           /* the work begins: put the numbers into the targets (arrival: nobody and nothing on board) */
    unsigned call, send;                 /* services, one bit each */
    int board, refuel;                   /* begin */
    int halt;                            /* end boarding and refuelling; a bridge that has not begun to come stays away */
    int shut;                            /* every door that is still open, but the cockpit's */
    int say, bad;                        /* t->text is news for the pilot; bad: it did not end well */
} TaDo;

typedef struct {
    TaPhase phase;
    TaMode mode;
    int good;                            /* ended: the aircraft is ready */
    int at;                              /* ready at the plan's time: the pilot's choice */
    TaState step[TA_STEPS];
    double spent[TA_STEPS];              /* s of work done at the speed Real: cleaning, catering, water. Stays when it is stopped */
    double waited;                       /* s in this phase, or for the reason it waits for */
    unsigned called, sent, cleared;      /* our orders, one bit for each service; cleared: sent away at the end */
    unsigned here, hand, refused;        /* seen here or coming, and not sent away by us; the pilot sent it away; the order was refused */
    char why[GS_PAGE_SERVICES][100];     /* .. with these words */
    int no_bridge;                       /* the bridges were called and did not come */
    double look_s, way_s, noway, shut_s; /* s of the clock: it looks for a bridge; since bridges or stairs were called, or sent away at the end; somebody waits for a way
                                            into the cabin or out of it; .. bridge or stairs are there, but no door is open */
    double still_s;                      /* .. no step is at work and no vehicle drives */
    int empty;                           /* nobody was on board when the work began: the cabin is cleaned and catered for */
    int walks;                           /* somebody has to get into the cabin or out of it */
    int fuelled, boards, halted, shut;   /* refuelling was begun; boarding runs, 1 by us, 2 by the pilot; he stopped it; doors shut at the end */
    double dry, fuel_from, fuel_for;     /* s of the clock since it last ran; kg at its begin; the target it was done for */
    double cargo_from; int pax_from;     /* steps and seats that were left at the begin */
    double cargo_end; int pax_end, lack; /* on board when it was over; the tanks were not at their target then */
    int free_pax, free_cargo;            /* may move now */
    char text[160];
} Turnaround;

/* ---- Small questions --------------------------------------------------------------------------------------------------------------------------- */
static double ta_clock_s(const TaIn *in) { return in->dt / fmax(1.0, in->rate); }
static int ta_over(TaState s) { return s == TA_DONE || s == TA_HAND || s == TA_NONE; }
static int ta_near(const TaIn *in, int s) { return in->stage[s] == FP_SVC_COMING || in->stage[s] == FP_SVC_THERE; }
static int ta_quiet(const TaIn *in)      /* no vehicle drives: their ways cross, only those that start together keep clear of each other */
{
    int s;
    for (s = GS_STAIRS; s < GS_PAGE_SERVICES; ++s) if (in->stage[s] == FP_SVC_COMING || in->stage[s] == FP_SVC_LEAVING) return 0;
    return 1;
}
static double ta_need(const TaIn *in, TaStep i)
{
    return i == TA_CLEAN ? TA_CLEAN_S : i == TA_WATER ? TA_WATER_S : TA_CATER_S + TA_TROLLEY_S * ceil(in->pax_want * TA_TROLLEYS / 3.0);
}
static double ta_work_s(const Turnaround *t, const TaIn *in, TaStep i) { return fmax(0.0, ta_need(in, i) - t->spent[i]) * in->step_s / 5.0; }
/* Are cleaning, catering and water wanted? Not for a cabin that has its passengers on board: catering and water that were begun before them go on while
 * somebody is missing, but nobody cleans between the passengers */
static int ta_wanted(const Turnaround *t, const TaIn *in, TaStep i)
{
    const int empty = t->phase == TA_WORK || t->phase == TA_CLEAR ? t->empty : in->pax == 0;
    return in->pax_want > 0 && (i == TA_CLEAN ? in->pax == 0 : empty || (t->spent[i] > 0.0 && in->pax_move > 0));
}
/* Has anybody to get in or out? For fuel and cargo alone no bridge comes; an arrival brings one in any case */
static int ta_walks(const Turnaround *t, const TaIn *in)
{
    return t->mode == TA_ARRIVAL || in->pax_move > 0 || (!ta_over(t->step[TA_CLEAN]) && ta_wanted(t, in, TA_CLEAN));
}
static int ta_stairs(const Turnaround *t, const TaIn *in)      /* the way is, or will be, the stairs */
{
    return ta_near(in, GS_STAIRS) || (!ta_near(in, GS_JETWAY) && t->called >> GS_STAIRS & 1u);
}
static int ta_stuck(const Turnaround *t, const TaIn *in)       /* somebody waits for a way, and only the pilot can help */
{
    return t->noway > 0.0 && (in->access ? t->shut_s > TA_OPENS_S : t->step[TA_ACCESS] == TA_HAND);
}
/* What stands at the aircraft, one bit each. Ground power and an air starter stay: an engine may need them, and the tug sends them away */
static unsigned ta_there(const TaIn *in)
{
    unsigned there = 0;
    int s;
    for (s = 0; s < GS_PAGE_SERVICES; ++s) if (s != GS_GPU && s != GS_ASU && in->stage[s] != FP_SVC_AWAY) there |= 1u << s;
    return there;
}
static int ta_loaders_go(const Turnaround *t, const TaIn *in)      /* the end of an arrival: ours leave, or are about to */
{
    return in->stage[GS_BAGS] == FP_SVC_LEAVING || (ta_near(in, GS_BAGS) && (t->called & ~t->sent) >> GS_BAGS & 1u);
}
static int ta_free(const Turnaround *t, const TaIn *in, int s)       /* may still be called */
{
    return !((t->called | t->hand | t->refused) >> s & 1u) && !ta_near(in, s);
}
static int ta_short(const TaIn *in) { return in->fuel_want >= 0.0 && fabs(in->fuel - in->fuel_want) > TA_SAME_KG; }
static const char *ta_not_parked(const TaIn *in)
{
    return !in->standing ? "Waiting until the aircraft stands" : in->engine ? "Waiting for the engines: shut them down" :
           in->beacon ? "Waiting for the beacon: switch it off" : !in->brake ? "Waiting for the parking brake or the chocks" :
           in->tug ? "Waiting until the pushback tug is gone" : in->emergency ? "Waiting for EMERGENCY OPS: switch it off" : NULL;
}
static const char *ta_must_stop(const TaIn *in)
{
    return !in->ground ? "the aircraft flies" : in->engine ? "an engine runs" : in->beacon ? "the beacon is on" : in->tug ? "the pushback tug is called" :
           in->emergency ? "EMERGENCY OPS is on" : !in->standing || in->moved > TA_MOVED_M ? "the aircraft moves" : NULL;
}

/* ---- Time left ------------------------------------------------------------------------------------------------------------------------------------- */
/* s until its vehicle is there; way: until the bridges or stairs are. Power and air come first, and a vehicle sets off when no other one drives */
static double ta_come(const Turnaround *t, const TaIn *in, int s, double way)
{
    double wait = fmax(way, ta_free(t, in, GS_GPU) ? gs_services[GS_GPU].in_s : 0.0);
    int i;
    if (ta_near(in, s)) return in->rest[s];
    for (i = GS_STAIRS; i < GS_PAGE_SERVICES; ++i) wait = fmax(wait, in->rest[i]);
    return wait + gs_services[s].in_s;
}
static double ta_fuel_s(const TaIn *in) { return in->fuel_rate > 0.0 && ta_short(in) ? fabs(in->fuel - in->fuel_want) / in->fuel_rate : 0.0; }
static double ta_pax_s(const TaIn *in)
{
    const int now = fp_bits(in->access & in->open), doors = now > in->ways ? now : in->ways;
    return ceil(in->pax_move / (double)(doors > 0 ? doors : 1)) * in->step_s;
}
/* Seconds until the stand is clear: a vehicle does not leave before the one that drives is gone. -1: nobody knows, somebody who was sent away is still there */
static double ta_clear_s(const Turnaround *t, const TaIn *in)
{
    const unsigned there = ta_there(in);
    double bridges = 0.0, drive = 0.0, leave = 0.0;
    int s;
    for (s = 0; s < GS_PAGE_SERVICES; ++s) if (there >> s & 1u) {
        const int leaves = in->stage[s] == FP_SVC_LEAVING;
        if (leaves ? in->rest[s] < 0.0 : (t->cleared >> s & 1u) && t->way_s > 10.0) return -1.0;
        if (s == GS_JETWAY) bridges = leaves ? in->rest[s] : fmax(TA_BRIDGE_S, in->back_s) * fmax(1.0, in->rate);
        else if (in->stage[s] == FP_SVC_THERE) leave = fmax(leave, gs_services[s].out_s);
        else drive = fmax(drive, in->rest[s]);
    }
    return fmax(in->doors ? 10.0 : 5.0, fmax(bridges, drive + leave));
}
/* Seconds until the work is over: what is left of each step, after what it has to wait for. -1: nobody knows */
static double ta_rest(const Turnaround *t, const TaIn *in)
{
    static const struct { TaStep step; int service; } jobs[3] = {{TA_CLEAN, -1}, {TA_CATER, GS_CATER}, {TA_WATER, GS_WATER}};
    const int arrival = t->mode == TA_ARRIVAL, none = in->bridge < 0 || t->no_bridge;
    double way = in->access || !ta_walks(t, in) ? 0.0 : in->stage[GS_STAIRS] == FP_SVC_COMING ? in->rest[GS_STAIRS] : in->stage[GS_JETWAY] == FP_SVC_COMING ? in->rest[GS_JETWAY] :
                 none ? gs_services[GS_STAIRS].in_s : TA_BRIDGE_S * fmax(1.0, in->rate);
    double cabin, end, job;
    int i;
    if (t->phase == TA_WORK && (way < 0.0 || ta_stuck(t, in))) return -1.0;
    way = cabin = fmax(0.0, way);
    end = arrival ? way : 0.0;                             /* an arrival brings the bridges in any case, power and air too */
    for (i = 0; i < 2 && arrival; ++i) if (in->stage[i ? GS_ACU : GS_GPU] == FP_SVC_COMING) end = fmax(end, in->rest[i ? GS_ACU : GS_GPU]);
    for (i = 0; i < 3 && !arrival; ++i) if (!ta_over(t->step[jobs[i].step]) && ta_wanted(t, in, jobs[i].step)) {
        job = (jobs[i].service < 0 ? way : ta_come(t, in, jobs[i].service, way)) + ta_work_s(t, in, jobs[i].step);
        end = fmax(end, job);
        if (jobs[i].step != TA_WATER) cabin = fmax(cabin, job);
    }
    if (!arrival && ta_short(in) && !ta_over(t->step[TA_FUEL])) end = fmax(end, (in->refuelling ? 0.0 : ta_come(t, in, GS_FUEL, way)) + ta_fuel_s(in));
    if (in->pax_move > 0 && !ta_over(t->step[TA_PAX])) end = fmax(end, cabin + (in->access & in->open ? 0.0 : 8.0) + ta_pax_s(in));      /* a door opens first */
    if (in->cargo_move > 0 && !ta_over(t->step[TA_CARGO])) end = fmax(end, ta_come(t, in, GS_BAGS, way) + in->cargo_move * in->step_s + (arrival ? gs_services[GS_BAGS].out_s : 0.0));
    else if (arrival && ta_loaders_go(t, in)) end = fmax(end, in->stage[GS_BAGS] == FP_SVC_LEAVING ? in->rest[GS_BAGS] : gs_services[GS_BAGS].out_s);
    return end;
}
/* Seconds until the aircraft is ready for pushback, or the arrival is done; -1: nobody knows */
static double ta_left(const Turnaround *t, const TaIn *in)
{
    const double rest = t->phase == TA_ENDED ? 0.0 : t->phase == TA_CLEAR ? ta_clear_s(t, in) : ta_rest(t, in);
    if (t->mode == TA_ARRIVAL || t->phase == TA_CLEAR || t->phase == TA_ENDED || rest < 0.0) return rest;
    if (!(rest > 0.0) && !ta_there(in)) return in->doors ? 10.0 : 0.0;      /* nobody has to come, nobody has to leave */
    return rest + 5.0 + (in->stage[GS_JETWAY] != FP_SVC_AWAY || (ta_walks(t, in) && in->bridge >= 0 && !t->no_bridge) ? fmax(TA_BRIDGE_S, in->back_s) * fmax(1.0, in->rate) : gs_services[GS_CATER].out_s);
}
/* The time of day `s`, as the page and the messages write it */
static void ta_clock(double s, int *hour, int *minute)
{
    s = fmod(fmod(s, 86400.0) + 86400.0, 86400.0);
    *hour = (int)(s / 3600.0) % 24; *minute = (int)(fmod(s, 3600.0) / 60.0);
}
static int ta_timed(const Turnaround *t, const TaIn *in) { return t->at && t->mode == TA_DEPARTURE && isfinite(in->off_block) && isfinite(in->clock); }
/* Seconds until the work has to begin so that it is ready 5 minutes before the plan's off-block time; negative: too late. Half a day around it */
static double ta_start_in(const Turnaround *t, const TaIn *in)
{
    double s = fmod(in->off_block - TA_BEFORE_S - ta_left(t, in) - in->clock, 86400.0);
    return s > 43200.0 ? s - 86400.0 : s <= -43200.0 ? s + 86400.0 : s;
}

/* ---- The steps -------------------------------------------------------------------------------------------------------------------------------------- */
static void ta_end(Turnaround *t, TaDo *out, int good, const char *format, const char *what)
{
    int i;
    for (i = 0; i < TA_STEPS; ++i) if (t->step[i] == TA_RUNS) t->step[i] = good ? TA_DONE : TA_HAND;
    snprintf(t->text, sizeof(t->text), format, what);
    t->phase = TA_ENDED;
    t->good = good;
    t->waited = 0.0;
    if (good) memset(t->spent, 0, sizeof(t->spent));                 /* the next cabin is another one */
    memset(out, 0, sizeof(*out));
    out->halt = !good; out->say = 1; out->bad = !good;
}
/* The order for this service was refused, `why` is what the pilot was told */
static void ta_refused(Turnaround *t, int s, const char *why)
{
    t->refused |= 1u << s; t->here &= ~(1u << s);
    snprintf(t->why[s], sizeof(t->why[s]), "%.99s", why);
}
static void ta_follow(Turnaround *t, const TaIn *in)                 /* what came or went without our order: the pilot's press wins */
{
    int s;
    for (s = 0; s < GS_PAGE_SERVICES; ++s) {
        const unsigned bit = 1u << s;
        if (ta_near(in, s)) { t->here |= bit; t->hand &= ~bit; t->refused &= ~bit; }
        else if (t->here & bit) { t->here &= ~bit; t->hand |= bit; }
    }
}
static TaState ta_stands(const Turnaround *t, const TaIn *in, int s) /* a service that only has to be there, or the way to its work */
{
    const unsigned bit = 1u << s;
    return in->stage[s] == FP_SVC_THERE ? TA_DONE : in->stage[s] == FP_SVC_COMING ? TA_RUNS : t->hand & bit ? TA_HAND : t->refused & bit ? TA_NONE : t->sent & bit ? TA_DONE : TA_LATER;
}
/* The way into the cabin: the jet bridges where one can come, else the stairs. One order; when the bridges do not come after all, the stairs */
static void ta_access(Turnaround *t, const TaIn *in, TaDo *out)
{
    TaState *s = &t->step[TA_ACCESS];
    const unsigned ours = (t->called & 1u << GS_STAIRS) ? 1u << GS_STAIRS : t->called & 1u << GS_JETWAY;
    t->walks = ta_walks(t, in);
    if (ours || ta_near(in, GS_JETWAY) || ta_near(in, GS_STAIRS)) t->way_s += ta_clock_s(in);
    if (in->access) *s = TA_DONE;
    else if (ta_near(in, GS_JETWAY) || ta_near(in, GS_STAIRS)) *s = TA_RUNS;
    else if (*s == TA_DONE) *s = TA_HAND;
    else if (*s == TA_RUNS && t->way_s > 1.0) {
        if (ours == 1u << GS_JETWAY && (in->bridge < 0 || t->refused & ours)) { t->no_bridge = 1; t->hand &= ~1u; *s = TA_LATER; } else *s = t->refused & ours ? TA_NONE : TA_HAND;
    }
    if (*s == TA_NONE && t->walks && !(t->called & 1u << GS_STAIRS)) *s = TA_LATER;        /* somebody wants to get in now, or there is room now */
    if (*s == TA_LATER && !t->walks) *s = TA_NONE;
    if (*s != TA_LATER || in->stage[GS_JETWAY] == FP_SVC_LEAVING || in->stage[GS_STAIRS] == FP_SVC_LEAVING) return;      /* first the ones that are leaving */
    t->look_s += ta_clock_s(in);
    if (in->bridge > 0 && !t->no_bridge && ta_free(t, in, GS_JETWAY)) { out->call |= 1u << GS_JETWAY; t->way_s = 0.0; *s = TA_RUNS; }
    else if (in->bridge < 0 || t->no_bridge || t->look_s > TA_LOOK_S) {
        if (!in->stairs || !ta_free(t, in, GS_STAIRS)) *s = TA_NONE;
        else if (ta_quiet(in)) { out->call |= 1u << GS_STAIRS; t->way_s = 0.0; *s = TA_RUNS; }
    }
    t->called |= out->call;
}
static void ta_timer(Turnaround *t, const TaIn *in, TaStep i, int service)      /* cleaning, catering, water */
{
    TaState *s = &t->step[i];
    const double need = in->step_s > 0.0 ? ta_need(in, i) : 0.0;
    const TaState place = service < 0 ? (in->access ? TA_DONE : *s == TA_RUNS ? TA_RUNS : TA_LATER) : ta_stands(t, in, service);
    if (*s == TA_DONE) return;
    if (t->spent[i] > 0.0 && t->spent[i] >= need) { *s = TA_DONE; return; }                    /* before a stop */
    if (!ta_wanted(t, in, i)) { *s = TA_NONE; return; }
    *s = place == TA_DONE ? TA_RUNS : place;
    if (place == TA_DONE) t->spent[i] += in->step_s > 0.0 ? in->dt * 5.0 / in->step_s : 0.0;
    if (t->spent[i] >= need && place == TA_DONE) *s = TA_DONE;
}
static void ta_fuel(Turnaround *t, const TaIn *in, TaDo *out)
{
    TaState *s = &t->step[TA_FUEL];
    const unsigned bit = 1u << GS_FUEL;
    if (in->refuelling) {
        if (*s != TA_RUNS || !t->fuelled) t->fuel_from = in->fuel;
        t->fuelled = 1; t->dry = 0.0; *s = TA_RUNS;
        return;
    }
    t->dry += ta_clock_s(in);
    if (*s == TA_DONE && fabs(in->fuel_want - t->fuel_for) < 1.0) return;      /* what the APU has burned since then does not call the truck again */
    if (*s == TA_DONE && ta_short(in)) { t->fuelled = 0; t->called &= ~bit; t->sent &= ~bit; }      /* another target: once more */
    if (in->fuel_want < 0.0) *s = TA_NONE;
    else if (!ta_short(in)) { *s = TA_DONE; t->fuel_for = in->fuel_want; }
    else if (t->fuelled) { if (t->dry > 1.0) *s = TA_HAND; }                   /* X-Plane adds up its tanks a frame later */
    else if ((*s = ta_stands(t, in, GS_FUEL)) == TA_DONE) {
        out->refuel = t->fuelled = 1;
        t->fuel_from = in->fuel; t->dry = 0.0; *s = TA_RUNS;
    }
}
/* Passengers and cargo share one order; until they may move they are held (free_pax, free_cargo). Boarding that the pilot began waits for neither
 * cleaning nor loaders, but for a door with a bridge or stairs all the same */
static void ta_load(Turnaround *t, const TaIn *in, TaDo *out)
{
    TaState *pax = &t->step[TA_PAX], *cargo = &t->step[TA_CARGO];
    const TaState loaders = ta_stands(t, in, GS_BAGS);
    const int doors = (in->access & in->open) != 0;
    const int cabin = t->mode == TA_ARRIVAL || (ta_over(t->step[TA_CLEAN]) && ta_over(t->step[TA_CATER]));
    int needs;
    if (in->boarding && !t->boards) { t->boards = 2; t->halted = 0; }
    if (!in->boarding && t->boards) { t->boards = 0; t->halted = in->pax_move > 0 || in->cargo_move > 0; }
    t->free_cargo = in->stage[GS_BAGS] == FP_SVC_THERE || t->boards == 2;
    t->free_pax = doors && (cabin || t->boards == 2);

    if (in->cargo_move <= 0) *cargo = in->cargo_want > 0.0 || t->cargo_from > 0.0 ? TA_DONE : TA_NONE;
    else {
        if (*cargo == TA_DONE) { t->called &= ~(1u << GS_BAGS); t->sent &= ~(1u << GS_BAGS); t->cargo_from = 0.0; }      /* another target */
        if (in->cargo_move > t->cargo_from) t->cargo_from = in->cargo_move;
        *cargo = t->halted ? TA_HAND : t->free_cargo || loaders == TA_DONE ? TA_RUNS : loaders;
    }
    if (in->pax_move <= 0) *pax = in->pax_want > 0 || t->pax_from > 0 ? TA_DONE : TA_NONE;
    else {
        if (in->pax_move > t->pax_from) t->pax_from = in->pax_move;
        *pax = t->halted ? TA_HAND : t->free_pax ? TA_RUNS : TA_LATER;
    }
    if (!in->boarding && !t->halted && ((in->cargo_move > 0 && t->free_cargo) || (in->pax_move > 0 && t->free_pax))) out->board = t->boards = 1;

    /* nobody can get in: the cleaners now, or the passengers */
    needs = cabin ? in->pax_move > 0 && !t->halted && !doors : !ta_over(t->step[TA_CLEAN]) && !in->access;
    t->noway = needs ? t->noway + ta_clock_s(in) : 0.0;
    t->shut_s = needs && in->access ? t->shut_s + ta_clock_s(in) : 0.0;
}
/* All vehicles that are due come in the same moment, or all whose work is done leave in the same moment, while none of the others drives. When all the
 * work is nearly over they wait, and everybody leaves together */
static void ta_vehicles(Turnaround *t, const TaIn *in, TaDo *out)
{
    static const struct { int service; TaStep step; } jobs[4] = {{GS_BAGS, TA_CARGO}, {GS_CATER, TA_CATER}, {GS_FUEL, TA_FUEL}, {GS_WATER, TA_WATER}};
    const TaState way = t->step[TA_ACCESS];
    const double rest = t->mode == TA_DEPARTURE ? ta_rest(t, in) : -1.0;
    const int known = in->places || t->waited > TA_PLACE_S, n = t->mode == TA_ARRIVAL ? 1 : 4;      /* after a flight only the loaders */
    unsigned come = 0, go = 0;
    int i;
    if (!ta_quiet(in)) return;
    if (way != TA_LATER && known) for (i = 0; i < 2; ++i) if (ta_free(t, in, i ? GS_ACU : GS_GPU)) come |= 1u << (i ? GS_ACU : GS_GPU);
    if (!come && !(out->call & 1u << GS_STAIRS) && (ta_over(way) || (way == TA_RUNS && t->waited > TA_LATE_S)))
        for (i = 0; i < n; ++i) if (t->step[jobs[i].step] == TA_LATER && ta_free(t, in, jobs[i].service)) come |= 1u << jobs[i].service;
    if (!come && !out->call && (rest < 0.0 || rest > TA_TOGETHER_S))
        for (i = 0; i < n; ++i) if (t->step[jobs[i].step] == TA_DONE && in->stage[jobs[i].service] == FP_SVC_THERE && !(t->sent >> jobs[i].service & 1u)) go |= 1u << jobs[i].service;
    out->call |= come; t->called |= come; t->here |= come;      /* from this moment on it is there: when the pilot sends it away at once, that is seen too */
    out->send |= go; t->sent |= go; t->here &= ~go;
}
static int ta_all_over(const Turnaround *t)
{
    static const TaStep steps[2][6] = {{TA_CARGO, TA_PAX, TA_CLEAN, TA_CATER, TA_FUEL, TA_WATER}, {TA_CARGO, TA_PAX, TA_POWER, TA_AIR, TA_ACCESS, TA_ACCESS}};
    int i;
    for (i = 0; i < 6; ++i) if (!ta_over(t->step[steps[t->mode][i]]) && !(steps[t->mode][i] == TA_ACCESS && t->way_s > TA_NOWAY_S)) return 0;
    return 1;
}
static void ta_work(Turnaround *t, const TaIn *in, TaDo *out)
{
    const char *why = ta_must_stop(in);
    char what[80];
    int fuel, cargo, pax, i;
    if (why) { ta_end(t, out, 0, "Turnaround stopped: %s", why); return; }
    ta_follow(t, in);
    ta_access(t, in, out);
    t->step[TA_POWER] = ta_stands(t, in, GS_GPU);
    t->step[TA_AIR] = ta_stands(t, in, GS_ACU);
    if (t->mode == TA_DEPARTURE) {
        ta_timer(t, in, TA_CLEAN, -1);
        ta_timer(t, in, TA_CATER, GS_CATER);
        ta_timer(t, in, TA_WATER, GS_WATER);
        ta_fuel(t, in, out);
    }
    ta_load(t, in, out);
    if (t->noway > TA_NOWAY_S || (t->step[TA_ACCESS] == TA_NONE && t->noway > 0.0)) {
        ta_end(t, out, 0, "Turnaround stopped: %s", t->step[TA_ACCESS] != TA_NONE ? "no open door has a bridge or stairs" :
               t->refused >> GS_STAIRS & 1u ? "no jet bridge comes, and the stairs cannot" : "no jet bridge comes, and there is no room for stairs");
        return;
    }
    for (i = 0; i < TA_STAND && t->step[i] != TA_RUNS; ++i) {}
    t->still_s = i < TA_STAND || !ta_quiet(in) ? 0.0 : t->still_s + ta_clock_s(in);
    if (t->still_s > TA_STILL_S) { ta_end(t, out, 0, "%s", "Turnaround stopped: nothing went on for 10 minutes"); return; }
    if (!ta_all_over(t)) { ta_vehicles(t, in, out); return; }
    fuel = t->mode == TA_DEPARTURE && ta_short(in) && t->step[TA_FUEL] != TA_DONE; cargo = in->cargo_move > 0; pax = in->pax_move > 0;
    if (fuel || cargo || pax) {
        snprintf(what, sizeof(what), "%s%s%s%s%s", fuel ? "fuel" : "", fuel && (cargo || pax) ? (cargo && pax ? ", " : " and ") : "", cargo ? "cargo" : "", cargo && pax ? " and " : "", pax ? "passengers" : "");
        ta_end(t, out, 0, t->mode == TA_ARRIVAL ? "Stopped: %s still on board. Press Arrival to go on" : "Not ready: %s not at the planned numbers. Press Departure to go on", what);
    } else if (t->mode == TA_DEPARTURE) {
        t->phase = TA_CLEAR; t->way_s = 0.0; t->step[TA_STAND] = TA_RUNS;
        if (t->step[TA_POWER] == TA_LATER) t->step[TA_POWER] = TA_NONE;
        if (t->step[TA_AIR] == TA_LATER) t->step[TA_AIR] = TA_NONE;
    }
    else if (ta_loaders_go(t, in)) ta_vehicles(t, in, out);
    else ta_end(t, out, 1, "%s", "Passengers and cargo are off. What is outside stays there");
}
/* The end of a departure. The pilot may already start: beacon, engines and the tug no longer stop it */
static void ta_clear(Turnaround *t, const TaIn *in, TaDo *out)
{
    const unsigned left = ta_there(in);
    unsigned go = 0;
    int s;
    if (!in->ground || !in->standing || in->moved > TA_MOVED_M) { ta_end(t, out, 0, "%s", "Turnaround ended: the aircraft moves, the stand was not clear yet"); return; }
    if (in->emergency) { ta_end(t, out, 0, "Turnaround stopped: %s", "EMERGENCY OPS is on"); return; }      /* nobody shuts a door now */
    t->way_s += ta_clock_s(in);
    for (s = 0; s < GS_PAGE_SERVICES; ++s) if (left >> s & 1u && ta_near(in, s) && (s == GS_JETWAY || ta_quiet(in))) go |= 1u << s;
    go &= ~t->cleared;
    out->send = go; t->cleared |= go; t->sent |= go;
    if (!left && in->doors && !t->shut) out->shut = t->shut = 1;
    if (!left && !in->doors) ta_end(t, out, 1, "%s", in->pax_move > 0 || in->cargo_move > 0 || (in->fuel_want >= 0.0 && (t->step[TA_FUEL] != TA_DONE || fabs(in->fuel_want - t->fuel_for) > TA_SAME_KG)) ?
                                    "Ready for pushback. Your last targets are not loaded" : "Ready for pushback");
    else if (t->way_s > TA_CLEAR_S)
        ta_end(t, out, 0, "Not ready for pushback: %s", !left ? "a door is still open" : left & 1u << GS_JETWAY ? "the jet bridges have not left" : left & 1u << GS_STAIRS ? "the stairs are still there" :
               "a vehicle is still at the aircraft");
}
static const char *ta_sentence(const Turnaround *t, const TaIn *in)            /* what goes on */
{
    const TaState *s = t->step;
    const int arrival = t->mode == TA_ARRIVAL, loaders = in->stage[GS_BAGS] == FP_SVC_THERE;
    if (t->phase == TA_CLEAR) return !ta_there(in) ? "The doors close" : in->doors ? "Ground staff and vehicles leave, the doors close" : "Ground staff and vehicles leave";
    if (s[TA_ACCESS] == TA_LATER) return in->stage[GS_JETWAY] == FP_SVC_LEAVING || in->stage[GS_STAIRS] == FP_SVC_LEAVING ? "Waiting until the bridges or stairs are gone" :
                                         in->bridge < 0 || t->no_bridge ? "The stairs come next" : "Looking for a jet bridge";
    if (s[TA_ACCESS] == TA_RUNS) return ta_stairs(t, in) ? "The stairs are coming" : "The jet bridges are called";
    if (ta_stuck(t, in)) return in->access ? arrival ? "Nobody can get out: open a door at the bridges or stairs" : "Nobody can get in: open a door at the bridges or stairs" :
                                             arrival ? "Nobody can get out: call the jet bridges or the stairs" : "Nobody can get in: call the jet bridges or the stairs";
    if (t->noway > 0.0) return "The doors open";
    if (s[TA_PAX] == TA_RUNS) return arrival ? "The passengers leave the aircraft" : in->pax > in->pax_want ? "Passengers leave: more are on board than planned" : "The passengers board";
    if (s[TA_PAX] == TA_LATER && !arrival) return "The cabin is made ready, then the passengers board";
    if (in->refuelling) return in->fuel > in->fuel_want ? "Fuel is taken out" : "Refuelling goes on";
    if (!arrival && !ta_over(s[TA_FUEL])) return "The fuel truck is coming";
    if (!ta_over(s[TA_CARGO])) return !loaders ? "The loaders are coming" : in->cargo > in->cargo_want ? "The cargo is unloaded" : "The cargo is loaded";
    if (arrival) return ta_over(s[TA_POWER]) && ta_over(s[TA_AIR]) ? "The loaders leave" : "Ground power and air are coming";
    return ta_over(s[TA_CLEAN]) && ta_over(s[TA_CATER]) ? "Fresh water is filled up" : "The cabin is made ready";
}

/* It is over, and the list stays on the page as long as it is true: until the aircraft moves, the pilot goes on loading or fuelling by hand, or something
 * comes back to an aircraft that was ready */
static void ta_after(Turnaround *t, const TaIn *in)
{
    if (t->phase != TA_ENDED) return;
    if (!(t->waited > 0.0)) { t->waited = 1.0; t->pax_end = in->pax; t->cargo_end = in->cargo; t->lack = ta_short(in); }      /* the first look after the end */
    if (!in->ground || !in->standing || in->moved > TA_MOVED_M || in->boarding || in->refuelling || in->pax != t->pax_end || fabs(in->cargo - t->cargo_end) > 1.0 ||
        (t->lack && !ta_short(in)) || (t->good && t->mode == TA_DEPARTURE && (in->doors || ta_there(in)))) t->phase = TA_OFF;
}

/* ---- One look, every frame ----------------------------------------------------------------------------------------------------------------------------- */
static void ta_step(Turnaround *t, const TaIn *in, TaDo *out)
{
    memset(out, 0, sizeof(*out));
    t->free_pax = t->free_cargo = 0;
    if (t->phase == TA_OFF) return;
    if (t->phase == TA_ENDED) { ta_after(t, in); return; }
    t->waited += in->dt;
    if (t->phase == TA_WAIT) {
        const char *why = ta_not_parked(in);
        const double wait = ta_timed(t, in) ? ta_start_in(t, in) : 0.0;
        int hour, minute;
        t->step[TA_PARKED] = why ? TA_RUNS : TA_DONE;
        if (why) t->here = 0; else ta_follow(t, in);      /* beacon, tug and rolling clear the stand: that is not the pilot sending them away */
        if (!in->ground) ta_end(t, out, 0, "%s", "Turnaround ended: the aircraft flies");
        else if (why && t->waited > TA_WAIT_S) ta_end(t, out, 0, "%s", "Turnaround ended: the aircraft was not parked for an hour");
        else if (why) snprintf(t->text, sizeof(t->text), "%s", why);
        else {
            t->waited = 0.0;
            if (wait > 0.0) {
                ta_clock(in->clock + wait, &hour, &minute);
                snprintf(t->text, sizeof(t->text), "Parked. The work begins at %02d:%02d UTC", hour, minute);
                return;
            }
            if (wait < -60.0) {
                ta_clock(in->off_block - TA_BEFORE_S, &hour, &minute);
                snprintf(t->text, sizeof(t->text), "Too late to be ready at %02d:%02d UTC: the work begins now", hour, minute);
                out->say = 1;
            }
            t->phase = TA_WORK;
            out->begin = 1;      /* the numbers are put in, the work begins with the next look */
        }
        return;
    }
    if (t->phase == TA_WORK) ta_work(t, in, out);
    if (t->phase == TA_CLEAR) ta_clear(t, in, out);
    if (t->phase == TA_WORK || t->phase == TA_CLEAR) snprintf(t->text, sizeof(t->text), "%s", ta_sentence(t, in));
}
/* The numbers are in the targets, `in` shows them */
static void ta_begin(Turnaround *t, const TaIn *in) { t->empty = in->pax == 0; t->cargo_from = in->cargo_move; t->pax_from = in->pax_move; t->fuel_from = in->fuel; }
/* The pilot presses Departure or Arrival. NULL: accepted, else why not. A second press of the same changes nothing */
static const char *ta_press(Turnaround *t, TaMode mode, const TaIn *in)
{
    const Turnaround was = *t;
    const int runs = t->phase == TA_WAIT || t->phase == TA_WORK || t->phase == TA_CLEAR;
    if (runs && t->mode == mode) return NULL;
    if (runs) return t->mode == TA_ARRIVAL ? "The arrival is still running: stop it first" : "The departure is still running: stop it first";
    if (!in->ground) return "The turnaround works on the ground only";
    memset(t, 0, sizeof(*t));
    memcpy(t->spent, was.spent, sizeof(t->spent));
    t->at = was.at; t->mode = mode; t->phase = TA_WAIT;
    snprintf(t->text, sizeof(t->text), "%s", ta_not_parked(in) ? ta_not_parked(in) : "Parked");
    return NULL;
}
static int ta_stop(Turnaround *t, TaDo *out)
{
    if (t->phase != TA_WAIT && t->phase != TA_WORK && t->phase != TA_CLEAR) return 0;
    ta_end(t, out, 0, "%s", "Turnaround stopped. What is outside stays there");
    out->bad = 0;
    return 1;
}
static void ta_reset(Turnaround *t) { const int at = t->at; memset(t, 0, sizeof(*t)); t->at = at; }      /* a new flight */

/* ---- The list on the page ---------------------------------------------------------------------------------------------------------------------------------- */
typedef struct { const char *title; TaState state; int percent; double left; char note[110]; } TaRow;      /* percent, left: -1 = nothing to show */
static const unsigned char ta_rows[2][TA_STEPS + 1] = {
    {TA_PARKED, TA_ACCESS, TA_POWER, TA_AIR, TA_CLEAN, TA_CATER, TA_FUEL, TA_WATER, TA_CARGO, TA_PAX, TA_STAND, TA_STEPS},
    {TA_PARKED, TA_ACCESS, TA_POWER, TA_AIR, TA_PAX, TA_CARGO, TA_STEPS}
};
static void ta_door_list(unsigned doors, char *out, size_t size)      /* "M1L, M2L and U1L" */
{
    static const char *const names[FP_BOARD_DOORS] = {"M1L", "M2L", "M4L", "M5L", "U1L"};
    int i, n = fp_bits(doors), k = 0;
    for (*out = 0, i = 0; i < FP_BOARD_DOORS; ++i) if (doors >> i & 1u) {
        snprintf(out + strlen(out), size - strlen(out), "%s%s", k ? (k == n - 1 ? " and " : ", ") : "", names[i]);
        ++k;
    }
}
/* While it waits: what will have to be done at all */
static TaState ta_ahead(const Turnaround *t, const TaIn *in, TaStep i)
{
    switch (i) {
    case TA_PARKED: return t->step[i];
    case TA_ACCESS: return ta_walks(t, in) ? TA_LATER : TA_NONE;
    case TA_POWER: case TA_AIR: return ta_rest(t, in) > 0.0 ? TA_LATER : TA_NONE;
    case TA_CLEAN: case TA_CATER: case TA_WATER: return ta_wanted(t, in, i) ? TA_LATER : TA_NONE;
    case TA_FUEL: return in->fuel_want < 0.0 ? TA_NONE : ta_short(in) ? TA_LATER : TA_DONE;
    case TA_CARGO: return in->cargo_move > 0 ? TA_LATER : in->cargo_want > 0.0 ? TA_DONE : TA_NONE;
    case TA_PAX: return in->pax_move > 0 ? TA_LATER : in->pax_want > 0 ? TA_DONE : TA_NONE;
    default: return TA_LATER;
    }
}
static int ta_share(double left, double from) { return from > 0.0 ? (int)floor(100.0 * fmin(1.0, fmax(0.0, 1.0 - left / from)) + 1e-6) : 0; }
static int ta_row(const Turnaround *t, const TaIn *in, int n, TaRow *r)
{
    static const char *const titles[TA_STEPS] = {"Aircraft parked", "Bridges or stairs", "Ground power", "Air conditioning", "Cabin cleaning", "Catering", "Fuel",
                                                 "Water and lavatories", "Cargo and baggage", "Passengers", "Stand clear, doors shut"};
    static const signed char services[TA_STEPS] = {-1, -1, GS_GPU, GS_ACU, -1, GS_CATER, GS_FUEL, GS_WATER, GS_BAGS, -1, -1};
    const int i = ta_rows[t->mode][n], s = i < TA_STEPS ? services[i] : -1, there = s < 0 || in->stage[s] == FP_SVC_THERE, arrival = t->mode == TA_ARRIVAL;
    const int stairs = ta_stairs(t, in), over = t->phase == TA_ENDED, late = over || t->phase == TA_CLEAR, gone = t->step[TA_ACCESS] == TA_HAND;
    const int leaves = s >= 0 ? in->stage[s] == FP_SVC_LEAVING : in->stage[GS_JETWAY] == FP_SVC_LEAVING || in->stage[GS_STAIRS] == FP_SVC_LEAVING;
    const char *note = "", *const away = leaves ? "leaving" : "gone";
    char doors[40];
    if (i == TA_STEPS) return 0;
    r->title = titles[i]; r->state = t->phase == TA_WAIT ? ta_ahead(t, in, (TaStep)i) : t->step[i]; r->percent = -1; r->left = -1.0; r->note[0] = 0;
    if (i == TA_ACCESS && (ta_near(in, GS_STAIRS) || ta_near(in, GS_JETWAY))) { r->title = stairs ? "Stairs" : "Jet bridges"; if (late) r->state = TA_RUNS; }
    if ((i == TA_POWER || i == TA_AIR) && late && ta_near(in, s)) r->state = there ? TA_DONE : TA_RUNS;      /* it goes on after the end, or was called again */
    if (r->state == TA_HAND) note = s >= 0 && t->hand >> s & 1u && !(over && ta_near(in, s)) ? "sent away by hand" : over ? "stopped" : "stopped by hand";
    if (r->state == TA_NONE && s >= 0 && t->refused >> s & 1u) note = t->why[s];
    if (r->state == TA_RUNS && !there) { note = in->stage[s] == FP_SVC_COMING ? "on the way" : ""; r->left = in->stage[s] == FP_SVC_COMING ? in->rest[s] : -1.0; }
    switch ((TaStep)i) {
    case TA_PARKED:
        if (r->state != TA_DONE) break;
        note = ta_must_stop(in);
        if (note && over && !t->good) r->state = TA_HAND;
        if (!note) note = "it stands, engines and beacon are off";
        break;
    case TA_ACCESS:
        ta_door_list(in->access, doors, sizeof(doors));
        if (in->access) { snprintf(r->note, sizeof(r->note), "at %s", doors); r->state = TA_DONE; }
        else if (r->state == TA_RUNS) { note = !stairs && in->said && in->said[0] ? in->said : "on the way"; r->left = ta_near(in, stairs ? GS_STAIRS : GS_JETWAY) ? in->rest[stairs ? GS_STAIRS : GS_JETWAY] : -1.0; }
        else if (r->state == TA_HAND && (!over || t->hand & (1u << GS_JETWAY | 1u << GS_STAIRS))) note = t->walks && !over ? "sent away by hand: call bridges or stairs again" : "sent away by hand";
        else if (r->state == TA_NONE) note = !t->walks ? "not needed" : t->refused >> GS_STAIRS & 1u ? t->why[GS_STAIRS] : "no bridge comes, no room for stairs";
        else if (r->state == TA_LATER) note = "bridges where there are any, else stairs";
        else note = away;
        break;
    case TA_POWER: if (r->state == TA_LATER) note = ta_walks(t, in) ? "comes with the bridges or stairs" : "comes first"; else if (r->state == TA_NONE && !note[0]) note = "not needed"; else if (r->state == TA_DONE) note = !there ? away : arrival ? "connected" : "stays until the tug comes"; break;
    case TA_AIR: if (r->state == TA_LATER) note = ta_walks(t, in) ? "comes with the bridges or stairs" : "comes first"; else if (r->state == TA_NONE && !note[0]) note = "not needed"; else if (r->state == TA_DONE) note = there ? "connected" : away; break;
    case TA_CLEAN: case TA_CATER: case TA_WATER:
        if (r->state == TA_NONE && !note[0]) note = in->pax_want <= 0 ? "not needed: no passengers planned" : in->pax ? "left out: passengers are on board" : "left out";
        if (r->state == TA_LATER) note = i == TA_CLEAN ? "when the bridges or stairs are there" : "comes after the bridges or stairs";
        if (r->state == TA_RUNS && there) { r->left = ta_work_s(t, in, (TaStep)i); note = i == TA_CATER ? "at M2R, M5R and U1R" : ""; }
        if (r->state == TA_RUNS && i == TA_CLEAN && !in->access) { note = "waits for bridges or stairs"; r->left = -1.0; }
        if (r->state != TA_NONE && r->state != TA_DONE && t->spent[i] > 0.0) r->percent = ta_share(ta_need(in, (TaStep)i) - t->spent[i], ta_need(in, (TaStep)i));
        break;
    case TA_FUEL:
        if (r->state == TA_NONE && !note[0]) note = "no target set";
        if (r->state == TA_HAND && t->hand >> s & 1u && !ta_near(in, s)) note = "the truck was sent away by hand";
        if (r->state == TA_DONE) snprintf(r->note, sizeof(r->note), "%s on board", ta_mass(floor(in->fuel / 100.0 + 0.5) * 100.0, in->metric));
        if (r->state == TA_LATER) snprintf(r->note, sizeof(r->note), "%s on board, %s planned", ta_mass(floor(in->fuel / 100.0 + 0.5) * 100.0, in->metric), in->fuel_want >= 0.0 ? ta_mass(in->fuel_want, in->metric) : "none");
        if ((r->state == TA_RUNS && in->refuelling) || (r->state == TA_HAND && t->fuelled)) {
            snprintf(r->note, sizeof(r->note), "%s%s%s%s", r->state == TA_HAND ? "stopped at " : "", ta_mass(floor(in->fuel / 100.0 + 0.5) * 100.0, in->metric), in->fuel > in->fuel_want ? ", down to " : " of ", ta_mass(in->fuel_want, in->metric));
            r->percent = ta_share(fabs(in->fuel_want - in->fuel), fabs(in->fuel_want - t->fuel_from));
            r->left = r->state == TA_RUNS ? ta_fuel_s(in) : -1.0;
        }
        break;
    case TA_CARGO:
        if (r->state == TA_NONE && !note[0]) note = arrival ? "none on board" : "none planned";
        if (r->state == TA_DONE) snprintf(r->note, sizeof(r->note), arrival ? "unloaded" : "%s on board", ta_mass(in->cargo, in->metric));
        if (r->state == TA_LATER) snprintf(r->note, sizeof(r->note), "%s%s%s%s", arrival || in->cargo > 0.0 ? ta_mass(in->cargo, in->metric) : "", arrival ? " on board" : in->cargo > 0.0 ? " on board, " : "",
                                           arrival ? "" : ta_mass(in->cargo_want, in->metric), arrival ? "" : " planned");
        if ((r->state == TA_RUNS && there) || r->state == TA_HAND) {
            const char *how = r->state == TA_RUNS ? "" : t->hand >> s & 1u && !ta_near(in, s) ? "loaders sent away, " : arrival ? "stopped, " : "stopped at ";
            if (arrival) snprintf(r->note, sizeof(r->note), "%s%s still on board", how, ta_mass(in->cargo, in->metric));
            else snprintf(r->note, sizeof(r->note), "%s%s%s%s", how, ta_mass(in->cargo, in->metric), in->cargo > in->cargo_want ? ", down to " : " of ", ta_mass(in->cargo_want, in->metric));
            r->percent = ta_share(in->cargo_move, t->cargo_from);
            r->left = r->state == TA_RUNS ? in->cargo_move * in->step_s : -1.0;
        }
        break;
    case TA_PAX:
        ta_door_list(in->access & in->open, doors, sizeof(doors));
        if (r->state == TA_NONE) note = arrival ? "nobody on board" : "none planned";
        if (r->state == TA_DONE) snprintf(r->note, sizeof(r->note), arrival ? "all have left" : "%d on board", in->pax);
        if (r->state == TA_LATER && t->noway > 0.0 && (in->access || gone)) note = ta_stuck(t, in) ? "wait for an open door with a bridge or stairs" : "the doors open";
        else if (r->state == TA_LATER && arrival && !in->pax) note = "nobody on board";
        else if (r->state == TA_LATER && arrival) snprintf(r->note, sizeof(r->note), "%d on board", in->pax);
        else if (r->state == TA_LATER && in->pax) snprintf(r->note, sizeof(r->note), "%d on board, %d planned", in->pax, in->pax_want);
        else if (r->state == TA_LATER) snprintf(r->note, sizeof(r->note), ta_over(t->step[TA_CLEAN]) && ta_over(t->step[TA_CATER]) ? "%d planned" : "%d planned, after cleaning and catering", in->pax_want);
        if (r->state == TA_RUNS || r->state == TA_HAND) {
            if (arrival) snprintf(r->note, sizeof(r->note), "%s%d still on board", r->state == TA_HAND ? "stopped, " : "", in->pax);
            else snprintf(r->note, sizeof(r->note), in->pax > in->pax_want ? "%s%d on board, down to %d%s%s" : "%s%d of %d on board%s%s", r->state == TA_HAND ? "stopped, " : "", in->pax, in->pax_want, r->state == TA_RUNS ? ", through " : "", r->state == TA_RUNS ? doors : "");
            r->percent = ta_share(in->pax_move, t->pax_from);
            r->left = r->state == TA_RUNS ? ta_pax_s(in) : -1.0;
        }
        break;
    case TA_STAND:
        if (r->state == TA_RUNS) { r->left = ta_left(t, in); note = ta_there(in) ? "bridges, stairs and vehicles leave" : "the doors close"; }
        if (r->state == TA_LATER) note = "at the end";
        if (r->state == TA_HAND) note = "not clear";
        break;
    case TA_STEPS: break;
    }
    if (!r->note[0]) snprintf(r->note, sizeof(r->note), "%s", note);
    return 1;
}
/* Seconds as the page shows them: not another number at every look */
static long ta_rounded(double s)
{
    const double step = s >= 600.0 ? 60.0 : s >= 120.0 ? 30.0 : s >= 30.0 ? 10.0 : 5.0;
    return s >= 0.0 ? (long)(ceil(s / step - 1e-6) * step) : -1;
}
#endif
