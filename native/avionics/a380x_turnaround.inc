/* SPDX-License-Identifier: GPL-3.0-or-later
 * The turnaround at one press, the X-Plane side of a380x_turnaround.h (docs/TURNAROUND.md): what it sees of the aircraft and the stand, its orders
 * through the functions of the buttons (fp_service, fp_refuel, fp_board, efb_door_go: their vetoes and messages count), the part "turn" of the
 * tablets' page and the commands. Part of a380x_efb.c, after a380x_jetway.inc. */
#include "a380x_turnaround.h"

#define TURN_COCKPIT_DOOR 16                 /* of X-Plane's doors: nobody shuts it for the pilot */

static struct {
    Turnaround t;
    TaIn in;
    TaLoad load;                             /* the numbers it works with */
    int targets;                             /* the targets of the Fuel and Payload pages count, though there is a plan: 1 the pilot's choice, 2 he set others during the work */
    double other, made;                      /* s of the clock since they differ from `load`; which plan was loaded then: when it was generated */
    int ahead;                               /* the next flight's load was set before or during an arrival; it waits here until everybody is off */
    uint64_t ahead_seat[FP_STATIONS]; double ahead_hold[FP_HOLDS];
    int flown;                               /* what is on board came with the last flight */
    double leaving;                  /* s of the clock since the airport's bridges turned back */
    double unsure;                           /* s of the clock until the bridges of an airport that has just been read are looked at */
    JetwayPlace at;                          /* where the work began */
} turn;

static double turn_kg(const double *hold) { return hold[0] + hold[1] + hold[2]; }
static void turn_log(const char *text)       /* begin and end, for Log.txt */
{
    char line[256];
    snprintf(line, sizeof(line), "A380X turnaround: %s\n", text);
    XPLMDebugString(line);
}
static int turn_running(void) { return turn.t.phase == TA_WAIT || turn.t.phase == TA_WORK || turn.t.phase == TA_CLEAR; }
/* The numbers of a departure: the plan the tablets or the MFD have read, else what the Fuel and Payload pages say */
static void turn_numbers(TaLoad *l)
{
    const A380XOfp *o = a380x_simbrief_ofp();
    if (o && !turn.targets) {
        ta_from_plan(l, o->block, o->taxi, o->pax, o->bags, o->cargo, o->freight, o->pax_wt, o->bag_wt);
        if (l->fuel < 0.0) l->fuel = fuel_target_kg;      /* not in the plan: what the Fuel page says */
        return;
    }
    memset(l, 0, sizeof(*l));
    l->chosen = o != NULL;
    l->fuel = fuel_target_kg; l->cargo = turn_kg(turn.ahead ? turn.ahead_hold : fp_cabin.hold_want); l->pax = fp_pax(turn.ahead ? turn.ahead_seat : fp_cabin.want);
    l->pax_kg = fp_cabin.pax_kg; l->bag_kg = fp_cabin.bag_kg; l->taxi = TA_TAXI_KG;
}
static int turn_too_much(const TaLoad *l, char *why, size_t size)
{
    return ta_too_much(l, fp_ref(FPR_OEW, NAN), max_fuel_kg(), get_float(refs.fuel_total), metric_units, why, size);
}
/* The plan's numbers into the targets of the Fuel and Payload pages. Who is on board stays in his seat, the others get the seats the Payload page has
 * chosen for so many, else the usual ones */
static void turn_load(const TaLoad *l)
{
    A380XEfbLoad load;
    FpCabin usual = fp_cabin;
    fp_variable(0, "paxkg", l->pax_kg);
    fp_variable(0, "bagkg", l->bag_kg);
    if (l->fuel >= 0.0) fp_variable(0, "fuel", l->fuel);
    a380x_efb_load_distribute(l->pax, l->cargo, &load);
    usual.bag_kg = 0.0;                      /* the bags are in the cargo */
    fp_cabin_from_classes(&usual, load.pax, load.cargo_kg);
    ta_seats(fp_cabin.want, fp_cabin.seat, fp_pax(fp_cabin.want) == l->pax ? fp_cabin.want : usual.want, l->pax);
    ta_holds(fp_cabin.hold_want, fp_cabin.hold, fabs(turn_kg(fp_cabin.hold_want) - l->cargo) < 3.0 ? fp_cabin.hold_want : usual.hold_want, l->cargo);
}
/* During an arrival everybody leaves. Seats and cargo that the pages ask for meanwhile, or that differ from who is on board when it begins, are the
 * next flight's: kept until it is over */
static void turn_unload(int begin)
{
    int i, other = !begin;
    for (i = 0; i < FP_STATIONS && !other; ++i) other = fp_cabin.want[i] != fp_cabin.seat[i];
    for (i = 0; i < FP_HOLDS && !other; ++i) other = !fp_hold_done(&fp_cabin, i);
    for (i = 0; i < FP_STATIONS + FP_HOLDS; ++i) {
        const int hold = i - FP_STATIONS;
        if (hold < 0 ? !fp_cabin.want[i] : !(fp_cabin.hold_want[hold] > 0.0)) continue;
        if (other && !turn.ahead) {
            memset(turn.ahead_seat, 0, sizeof(turn.ahead_seat)); memset(turn.ahead_hold, 0, sizeof(turn.ahead_hold)); turn.ahead = 1;
            if (!begin) set_notice("The next flight's load is kept until the arrival is over");
        }
        if (other && hold < 0) turn.ahead_seat[i] = fp_cabin.want[i];
        if (other && hold >= 0) turn.ahead_hold[hold] = fp_cabin.hold_want[hold];
        if (hold < 0) fp_cabin.want[i] = 0; else fp_cabin.hold_want[hold] = 0.0;
    }
}
static void turn_unloaded(void)
{
    if (!turn.ahead) return;
    memcpy(fp_cabin.want, turn.ahead_seat, sizeof(fp_cabin.want));
    memcpy(fp_cabin.hold_want, turn.ahead_hold, sizeof(fp_cabin.hold_want));
    turn.ahead = 0;
}
static int turn_same(const TaLoad *l)        /* .. as the targets are now */
{
    const TaIn *in = &turn.in;
    return l->pax == in->pax_want && fabs(l->cargo - in->cargo_want) < 3.0 && (l->fuel < 0.0) == (in->fuel_want < 0.0) && fabs(l->fuel - in->fuel_want) < TA_SAME_KG;
}
/* The pilot sets other targets during a departure: they are loaded, the page shows them, and they still count after Stop and Departure, until another
 * plan is loaded or the aircraft has flown. The pages send a load station by station: only what stays for a second is his. When it works with a plan and
 * he loads a newer one, that one counts at once. 1: other targets, 2: another plan, -1: they are too much, `why` */
static void turn_look(double dt);
static int turn_other(double dt, char *why, size_t size)
{
    const A380XOfp *plan = a380x_simbrief_ofp();
    if (turn.load.plan && plan && isfinite(plan->generated) && plan->generated != turn.made) {
        turn.made = plan->generated;
        turn_numbers(&turn.load);
        if (turn_same(&turn.load)) return 0;
        if (turn_too_much(&turn.load, why, size)) return -1;
        turn_load(&turn.load);
        turn_look(0.0);
        return 2;
    }
    turn.other = turn_same(&turn.load) ? 0.0 : turn.other + dt / turn.in.rate;
    if (turn.other < 1.0) return 0;
    turn.other = 0.0;
    turn_numbers(&turn.load);                /* perhaps another plan, taken over there */
    if (!turn_same(&turn.load)) { turn.targets = 2; turn.made = plan ? plan->generated : NAN; turn_numbers(&turn.load); }
    return turn_too_much(&turn.load, why, size) ? -1 : 1;
}

/* ---- What it sees ----------------------------------------------------------------------------------------------------------------------------- */
/* Boarding doors with a bridge or stairs: M1L, M2L, U1L are the bits 0, 1, 4 of fp_board_door. Where nobody can tell whether a bridge is there (no
 * airport data, or the aircraft has rolled since) a door counts that the pilot has opened himself, once a bridge has had its time */
static unsigned turn_access(void)
{
    const Jet *j = &jetway.j;
    const int blind = j->ab == JAB_THERE && !j->told && !j->wish;
    unsigned doors = fp_service_stage(&fp_services, GS_STAIRS) == FP_SVC_THERE ? 3u : 0u;
    int i;
    for (i = 0; i < 2; ++i) if (j->at[i] || (blind && j->served >> i & 1u && (jetway.in.rows < 0 || (j->doubt && jetway.in.reach[i])))) doors |= 1u << i;
    return j->at_door ? doors | 1u << 4 : doors;
}
/* Can one come? 1 yes, 0 not known yet, -1 no. What the bridges did not do at an earlier press is tried again */
static int turn_bridge(void)
{
    const Jet *j = &jetway.j;
    const int asked = turn.t.called >> GS_JETWAY & 1u;
    if (!jetway.failed && (jetway.again || jetway.reading || !jetway.list)) turn.unsure = 1.0; else turn.unsure -= fmin(turn.unsure, turn.in.dt / turn.in.rate);
    if (!jetway.ready || (asked && (j->fail == JT_SILENT || j->refused))) return -1;
    if (j->by != JET_BY_OPENSAM && turn.unsure > 0.0) return 0; /* X-Plane alone tells nothing: only its airport data do, and after a new flight the last ones are still there */
    if (j->ab == JAB_NONE) return j->refused ? 1 : -1;
    if (j->by == JET_BY_OPENSAM) return j->ab == JAB_CAN;
    return jetway.in.rows >= 0 && (jetway.in.reach[0] || jetway.in.reach[1]) ? 1 : -1;
}
/* Seconds of the clock until the first of them is at its door, or until they are gone; -1: nobody knows, it is much too late */
static double turn_bridge_s(void)
{
    const Jet *j = &jetway.j;
    const double longest = jet_longest(j, &jetway.in), way = longest > 1.0 ? longest : TA_BRIDGE_S, all = j->told ? way : JET_BACK, ours = fmax(0.0, j->t - (jetway.in.together ? j->hold : 0.0));
    double s = 1e9;
    int i;
    if (j->stage == JET_LEAVING && j->ab == JAB_COMING) s = way + all + 10.0 - j->since;        /* they turn round at the door */
    else if (j->stage == JET_LEAVING && j->ab == JAB_THERE) s = ours > 0.0 || j->waited < 30.0 ? all + fmax(10.0 - j->waited, ours) : -1e9;      /* the doors shut and ours goes first */
    else if (j->stage == JET_LEAVING) s = j->ab == JAB_LEAVING ? fmax(all - (j->told ? turn.leaving : j->since), j->t) : j->t;
    else {
        for (i = 0; i < 2; ++i) if (j->stage == JET_WAITS ? jetway.in.reach[i] : j->expect[i]) s = fmin(s, jetway.in.need[i] > 1.0 ? jetway.in.need[i] : TA_BRIDGE_S);
        if (s > 1e8) return j->stage == JET_WAITS ? TA_BRIDGE_S : -1.0;
        if (j->stage != JET_WAITS) s -= j->since;
    }
    return s < -15.0 ? -1.0 : fmax(s, 5.0);
}
/* What has to move when these numbers are not in the targets yet */
static void turn_want(TaIn *in, const TaLoad *l)
{
    in->pax_want = l->pax; in->cargo_want = l->cargo; in->fuel_want = l->fuel;
    in->pax_move = abs(l->pax - in->pax); in->cargo_move = (int)ceil(fabs(l->cargo - in->cargo) / FP_CARGO_STEP_KG);
}
static void turn_look(double dt)
{
    const double rate = fmax(1.0, fp_sim_rate());
    TaIn *in = &turn.in;
    const Jet *j = &jetway.j;
    const JetwayPlace here = jetway_here();
    const A380XOfp *plan = a380x_simbrief_ofp();
    const int working = turn.t.phase == TA_WORK || turn.t.phase == TA_CLEAR;
    float doors[A380X_EFB_DOORS];
    unsigned soon;
    int i;
    if (turn.targets == 2 && plan && isfinite(plan->generated) && plan->generated != turn.made) turn.targets = 0;
    in->dt = dt; in->rate = rate;
    in->clock = refs.zulu ? (double)get_float(refs.zulu) : NAN; in->off_block = plan ? plan->sched_out : NAN;
    in->metric = metric_units;
    in->ground = on_ground(); in->standing = fp_standing(); in->engine = !engines_off(); in->beacon = get_int(refs.beacon) != 0;
    in->brake = !refs.parking_brake || get_float(refs.parking_brake) > 0.1f || fp_chocked();
    in->tug = fp_push.stage != 0 || fp_service_stage(&fp_services, GS_TUG) != FP_SVC_AWAY; in->emergency = emergency_ops;
    in->moved = working ? jetway_away(&turn.at, &here) : 0.0;

    in->access = turn_access(); in->bridge = turn_bridge();
    turn.leaving = j->ab == JAB_LEAVING ? turn.leaving + dt / rate : 0.0;
    in->said = j->text == JT_NOT_TOLD || j->text >= JT_UP_STAND ? "" : jet_texts[j->text];      /* here they are counted; why ours stays away is not the question */
    in->stairs = !jetway_before_stairs();
    in->places = jetway.in.drawer < 0 || (jetway.in.rows == 0 && in->bridge < 0 && !jetway.round) || jetway_away(&jetway.here, &jetway.room_at) <= 2.0;
    for (i = GS_STAIRS; i < GS_PAGE_SERVICES; ++i) {
        const double in_s = gs_services[i].in_s, out_s = gs_services[i].out_s, come = fp_services.in[i], go = fp_services.out[i];
        in->stage[i] = fp_service_stage(&fp_services, i);
        in->rest[i] = in->stage[i] == FP_SVC_COMING ? (go > 0.0 ? go * out_s : (1.0 - come) * in_s) : in->stage[i] == FP_SVC_LEAVING ? (come < 1.0 ? come * in_s : (1.0 - go) * out_s) : 0.0;
    }
    in->stage[GS_JETWAY] = j->stage == JET_AWAY ? FP_SVC_AWAY : j->stage == JET_LEAVING ? FP_SVC_LEAVING :
                           j->stage == JET_THERE || (j->stage == JET_CALLED && in->access) ? FP_SVC_THERE : FP_SVC_COMING;
    in->back_s = j->told || (j->by == JET_BY_OPENSAM && jetway.in.managed) ? 0.0 : JET_BACK + 15.0;      /* the doors first; nobody has measured X-Plane's own */
    in->rest[GS_JETWAY] = in->stage[GS_JETWAY] == FP_SVC_AWAY ? 0.0 : turn_bridge_s();
    if (in->rest[GS_JETWAY] > 0.0) in->rest[GS_JETWAY] *= rate;

    memset(doors, 0, sizeof(doors));
    efb_read_doors(doors);
    for (in->open = 0, i = 0; i < FP_BOARD_DOORS; ++i) if (doors[fp_board_door[i]] > 0.995f) in->open |= 1u << i;
    for (in->doors = i = 0; i < A380X_EFB_DOORS; ++i) in->doors += i != TURN_COCKPIT_DOOR && doors[i] > 0.01f;
    if (ta_near(in, GS_STAIRS) || (in->bridge <= 0 && in->stage[GS_JETWAY] == FP_SVC_AWAY)) soon = 3u;
    else for (soon = i = 0; i < JET_DOORS; ++i) if (j->door[i] != JET_D_NONE && j->door[i] != JET_D_LEAVING) soon |= 1u << (i == JET_U1 ? 4 : i);
    for (in->ways = i = 0; i < FP_BOARD_DOORS; ++i) if (soon >> i & 1u) in->ways += !(in->access >> i & 1u) || in->open >> i & 1u || efb_door_target(fp_board_door[i]);

    in->boarding = fp_cabin.boarding; in->refuelling = refuel_active;
    in->step_s = fp_boarding_step_s(); in->fuel_rate = refuel_rate == 2 ? 0.0 : refuel_kg_per_s[refuel_rate ? 1 : 0];
    in->pax = fp_pax(fp_cabin.seat); in->cargo = turn_kg(fp_cabin.hold); in->fuel = get_float(refs.fuel_total);
    if (working || turn.t.phase == TA_ENDED) {
        in->pax_want = fp_pax(fp_cabin.want); in->cargo_want = turn_kg(fp_cabin.hold_want); in->fuel_want = fuel_target_kg;
        for (in->pax_move = i = 0; i < FP_STATIONS; ++i) in->pax_move += fp_bits(fp_cabin.seat[i] ^ fp_cabin.want[i]);
        for (in->cargo_move = i = 0; i < FP_HOLDS; ++i) if (!fp_hold_done(&fp_cabin, i)) in->cargo_move += (int)ceil(fabs(fp_cabin.hold_want[i] - fp_cabin.hold[i]) / FP_CARGO_STEP_KG);
    } else {                                 /* not in the targets yet */
        TaLoad l;
        turn_numbers(&l);
        if (turn.t.phase == TA_WAIT && turn.t.mode == TA_ARRIVAL) { l.pax = 0; l.cargo = 0.0; }
        turn_want(in, &l);
    }
}
/* fp_boarding_doors(): while it works, passengers use only open doors with a bridge or stairs, and both wait for their turn */
static unsigned turn_doors(unsigned open)
{
    const Turnaround *t = &turn.t;
    unsigned doors = open & turn.in.access;
    if (t->phase != TA_WORK && t->phase != TA_CLEAR) return open;
    if (!doors || (t->phase == TA_WORK && !t->free_pax)) doors |= FP_NO_PAX;
    return t->phase == TA_WORK && !t->free_cargo ? doors | FP_NO_CARGO : doors;
}

/* ---- What it orders ------------------------------------------------------------------------------------------------------------------------------- */
static void turn_order(const TaDo *out)
{
    int i;
    for (i = 0; i < GS_PAGE_SERVICES; ++i) if (out->call >> i & 1u) {
        const unsigned told = note_serial;
        fp_service(i, 1);
        if (i == GS_JETWAY ? jetway.j.wish <= 0 && !jet_here(&jetway.j) : !fp_services.on[i])
            ta_refused(&turn.t, i, note_serial != told ? status_message : "not possible at the moment");
    }
    for (i = 0; i < GS_PAGE_SERVICES; ++i) if (out->send >> i & 1u) fp_service(i, 0);
    if (out->refuel) fp_refuel(1);
    if (out->board) fp_board(1);
    if (out->halt) {
        if (fp_cabin.boarding) fp_board(0);
        if (refuel_active) fp_refuel(0);
        if (jetway.j.wish > 0 && turn.t.called & 1u << GS_JETWAY) fp_service(GS_JETWAY, 0);
    }
    if (out->shut) for (i = 0; i < A380X_EFB_DOORS; ++i) if (i != TURN_COCKPIT_DOOR) efb_door_go(i, 0);
    if (out->say) turn_log(turn.t.text);
    if (out->say && out->bad) set_refusal("%s", turn.t.text);
    else if (out->say) set_notice("%s", turn.t.text);
}
static void turn_begin(TaDo *out)
{
    TaLoad *l = &turn.load;
    char why[sizeof(turn.t.text)];
    turn.at = jetway_here();
    if (turn.t.mode == TA_ARRIVAL) {
        memset(l, 0, sizeof(*l));
        turn_unload(1);
    } else {
        turn_numbers(l);
        if (turn_too_much(l, why, sizeof(why))) { ta_end(&turn.t, out, 0, "%s", why); return; }      /* other numbers than when it was pressed */
        if (l->plan) turn_load(l);
        turn.flown = 0; turn.other = 0.0;
    }
    turn_look(0.0);
    ta_begin(&turn.t, &turn.in);
    if (turn.t.mode == TA_ARRIVAL) snprintf(why, sizeof(why), "arrival begins with %d passengers and %.0f kg of cargo on board", turn.in.pax, turn.in.cargo);
    else snprintf(why, sizeof(why), "departure begins: %.0f kg of fuel, %d passengers, %.0f kg of cargo, from %s", l->fuel, l->pax, l->cargo, l->plan ? "the SimBrief plan" : "the targets");
    turn_log(why);
}
/* Every frame but in a replay; dt: seconds of the simulator, 0 in a pause */
static void turn_update(double dt)
{
    const TaPhase was = turn.t.phase;
    char why[sizeof(turn.t.text)];
    int other = 0;
    TaDo out;
    if (was == TA_WORK && turn.t.mode == TA_ARRIVAL) turn_unload(0); else turn_unloaded();
    if (turn.flown && on_ground() && !fp_pax(fp_cabin.seat) && !(turn_kg(fp_cabin.hold) > 0.0)) turn.flown = 0;
    if (was == TA_OFF) {
        if (!turn.flown && !on_ground()) {   /* after a flight the cabin wants cleaning again, however far it was before; the next flight has other numbers */
            ta_reset(&turn.t);
            turn.flown = 1; turn.targets &= 1;
        }
        return;
    }
    if (was == TA_ENDED && fp_standing()) return;
    turn_look(isfinite(dt) ? fmax(0.0, dt) : 0.0);
    if (turn.t.mode == TA_DEPARTURE && (was == TA_WORK || (was == TA_CLEAR && !ta_not_parked(&turn.in)))) other = turn_other(turn.in.dt, why, sizeof(why));
    if (other > 0 && was == TA_CLEAR) {      /* he has not started yet: once more, with these */
        turn.t.phase = TA_OFF;
        ta_press(&turn.t, TA_DEPARTURE, &turn.in);
    }
    if (other == 2) set_status("Another SimBrief plan: the ground staff loads its numbers now");
    else if (other > 0 && was == TA_CLEAR) set_status("Other targets: the ground staff loads them now");
    if (other < 0) ta_end(&turn.t, &out, 0, "%s", why); else ta_step(&turn.t, &turn.in, &out);
    if (out.begin) turn_begin(&out);
    turn_order(&out);
    if (turn.t.phase != was || out.call || out.send || out.board || out.refuel || out.shut) efb_changed();
}
static void turn_reset(void) { turn_unloaded(); ta_reset(&turn.t); turn.flown = 0; turn.targets &= 1; }

/* ---- The pilot -------------------------------------------------------------------------------------------------------------------------------------- */
static void turn_press(TaMode mode)
{
    const int ran = turn_running();
    const char *no = NULL;
    char why[160];
    TaLoad l;
    if (fp_replay()) { set_refusal("The turnaround does not run during the replay"); return; }
    turn_look(0.0);
    turn_numbers(&l);
    if (mode == TA_DEPARTURE && !ran && turn_too_much(&l, why, sizeof(why))) no = why;
    else no = ta_press(&turn.t, mode, &turn.in);
    if (no) set_refusal("%s", no);
    else if (!ran && ta_not_parked(&turn.in)) set_notice("%s", turn.t.text);
    else if (!ran) set_status("%s", mode == TA_ARRIVAL ? "Arrival: the ground staff is called" : "Departure: the ground staff is called");
    efb_changed();
}
static void turn_stop(void)
{
    TaDo out;
    if (ta_stop(&turn.t, &out)) turn_order(&out);
    else set_status("No turnaround is running");
    efb_changed();
}
static void turn_command(int key) { if (key == 2) turn_stop(); else turn_press(key ? TA_ARRIVAL : TA_DEPARTURE); }
static int turn_action(int tablet, const A380XEfbAction *a)
{
    int on = 0;
    (void)tablet;
    if (a->argc == 1 && !strcmp(a->arg[0], "depart")) turn_press(TA_DEPARTURE);
    else if (a->argc == 1 && !strcmp(a->arg[0], "arrive")) turn_press(TA_ARRIVAL);
    else if (a->argc == 1 && !strcmp(a->arg[0], "stop")) turn_stop();
    else if (a->argc == 2 && !strcmp(a->arg[0], "plan") && efb_arg_int(a, 1, 0, 1, &on)) turn.targets = !on;
    else if (a->argc == 2 && !strcmp(a->arg[0], "at") && efb_arg_int(a, 1, 0, 1, &on)) turn.t.at = on;
    else return 0;
    return 1;
}
static void turn_time(A380XEfbJson *j, const char *key, double s)      /* "14:20", empty when not known */
{
    char text[8] = "";
    int hour, minute;
    if (isfinite(s)) { ta_clock(s, &hour, &minute); snprintf(text, sizeof(text), "%02d:%02d", hour, minute); }
    a380x_efbj_string(j, key, text);
}
/* Seconds it would take if the pilot pressed now, for the buttons */
static double turn_takes(TaMode mode, const TaLoad *departure)
{
    static const TaLoad nothing = {.fuel = -1.0};
    TaIn in = turn.in;
    Turnaround t = {.mode = mode};
    memcpy(t.spent, turn.t.spent, sizeof(t.spent));
    turn_want(&in, mode == TA_ARRIVAL ? &nothing : departure);
    return ta_left(&t, &in);
}
static void turn_json(A380XEfbJson *j, int tablet)
{
    const A380XOfp *plan = a380x_simbrief_ofp();
    const Turnaround *t = &turn.t;
    char text[160] = "";
    TaLoad l;
    TaRow row;
    int i;
    (void)tablet;
    if (t->phase == TA_OFF || t->phase == TA_ENDED) { turn_look(0.0); ta_after(&turn.t, &turn.in); }
    if ((t->phase == TA_WORK || t->phase == TA_CLEAR) && t->mode == TA_DEPARTURE) l = turn.load; else turn_numbers(&l);
    a380x_efbj_int(j, "phase", t->phase);
    a380x_efbj_int(j, "mode", t->mode);
    a380x_efbj_int(j, "good", t->good);
    a380x_efbj_string(j, "text", t->phase == TA_OFF ? "" : t->text);
    a380x_efbj_int(j, "left", turn_running() ? ta_rounded(ta_left(t, &turn.in)) : -1);
    a380x_efbj_array(j, "takes");
    a380x_efbj_int(j, NULL, ta_rounded(turn_takes(TA_DEPARTURE, &l))); a380x_efbj_int(j, NULL, ta_rounded(turn_takes(TA_ARRIVAL, &l)));
    a380x_efbj_end(j, ']');
    a380x_efbj_int(j, "plan", l.plan);                                    /* whose numbers they are */
    if (plan) snprintf(text, sizeof(text), "%s%s %s-%s", plan->callsign[0] ? plan->callsign : plan->airline, plan->callsign[0] ? "" : plan->flight_number, plan->origin, plan->dest);
    a380x_efbj_string(j, "flight", text);
    a380x_efbj_array(j, "num");
    a380x_efbj_number(j, NULL, l.fuel >= 0.0 ? l.fuel : NAN, 0); a380x_efbj_int(j, NULL, l.pax); a380x_efbj_number(j, NULL, l.cargo, 0);
    a380x_efbj_end(j, ']');
    a380x_efbj_int(j, "cut", l.cut);
    text[0] = 0;
    if (!turn_running()) turn_too_much(&l, text, sizeof(text));
    a380x_efbj_string(j, "deny", text);
    a380x_efbj_int(j, "at", t->at);
    turn_time(j, "off", turn.in.off_block);
    turn_time(j, "ready", turn.in.off_block - TA_BEFORE_S);
    a380x_efbj_string(j, "hint", turn_running() || !turn.flown || !turn.in.ground ? "" : turn.in.pax ? "The passengers of the last flight are still on board: press Arrival first" :
                      turn.in.cargo > 0.0 ? "The cargo of the last flight is still on board: press Arrival first" : "");
    a380x_efbj_array(j, "rows");
    for (i = 0; t->phase != TA_OFF && ta_row(t, &turn.in, i, &row); ++i) {
        a380x_efbj_array(j, NULL);
        a380x_efbj_string(j, NULL, row.title); a380x_efbj_int(j, NULL, row.state); a380x_efbj_int(j, NULL, row.percent);
        a380x_efbj_int(j, NULL, ta_rounded(row.left)); a380x_efbj_string(j, NULL, row.note);
        a380x_efbj_end(j, ']');
    }
    a380x_efbj_end(j, ']');
}
static void turn_init(void)
{
    static const A380XEfbPart part = {"turn", turn_json, turn_action};
    memset(&turn, 0, sizeof(turn));
    a380x_efb_add_part(&part);
}
