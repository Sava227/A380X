/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_turnaround.h on a small stand: the vehicles of ../ground/a380x_ground_model.h with their real times and ways, the cabin of
 * a380x_efb_flypad.h, bridges, doors and tanks as simple as possible. The rules are looked at in every frame of every game. */
#pragma GCC diagnostic ignored "-Wunused-function"      /* of a380x_efb_flypad.h only the cabin and the services are used here */
#include "a380x_turnaround.h"
#include "../ground/upper_bridge.h"

static int failures;
#define CHECK(x) do { if (!(x)) { if (++failures < 30) fprintf(stderr, "test_part_turnaround.c:%d: %s\n", __LINE__, #x); } } while (0)

enum { DOORS = 20 };
typedef struct {
    Turnaround t;
    TaIn in;
    FpServices sv;
    FpCabin cabin;
    TaLoad load;
    int can, room, places, place;            /* a bridge can come; room for stairs; the places of the vehicles are known, and which they are */
    int silent;                              /* the bridges are called and never come */
    int jet; double jet_t, need[3];          /* 0 away, 1 called, 2 leaving; seconds since */
    int ground, standing, engine, beacon, brake, tug, emergency;
    double moved, time, clock, off_block, quick;      /* quick: the time acceleration; the bridges move with the clock */
    double door[DOORS]; int want[DOORS], held;      /* held: this door does not move */
    double fuel, target, rate, step_s;
    int refuelling, tanks_full;
    unsigned refuse;                         /* services whose order is refused */
    unsigned calls[GS_PAGE_SERVICES], sends[GS_PAGE_SERVICES], hand;
    double worst;                            /* m: the nearest two vehicles have come */
    int said, bad, watch;
    char news[200];
} World;

/* The nearest two vehicles of different services (chocks and cones aside); a train is one vehicle */
static double gap(const World *w)
{
    UbShape s[GS_VEHICLES];
    int there[GS_VEHICLES], i, j;
    double best = 9.0;
    for (i = 0; i < GS_VEHICLES; ++i) {
        const GsVehicle *v = &gs_vehicles[i];
        const GsType *y = &gs_types[v->type];
        GsView view;
        there[i] = v->service < GS_PAGE_SERVICES && w->sv.in[v->service] > 0.0 && y->front > 0.0 && gs_in_use(v, w->place) && gs_view(v, w->sv.in[v->service], w->sv.out[v->service], &view);
        if (there[i]) ub_box(s + i, view.pose.x, view.pose.z, view.pose.a, -y->rear, y->front, -y->left, y->right, 0.0, y->high, v->trail > 0.0 || v->type == GV_TRACTOR ? UT_RAIL : UT_WALL);
    }
    for (i = 0; i < GS_VEHICLES; ++i) for (j = i + 1; there[i] && j < GS_VEHICLES; ++j)
        if (there[j] && gs_vehicles[i].service != gs_vehicles[j].service && !(s[i].tag == UT_RAIL && s[j].tag == UT_RAIL) && !ub_apart(s + i, s + j, best)) best = fmin(best, ub_plan_gap(s + i, s + j, best));
    return best;
}
static int drives(const World *w)
{
    int s;
    for (s = GS_STAIRS; s < GS_PAGE_SERVICES; ++s) { const int k = fp_service_stage(&w->sv, s); if (k == FP_SVC_COMING || k == FP_SVC_LEAVING) return 1; }
    return 0;
}
static double held_kg(const World *w) { return w->cabin.hold[0] + w->cabin.hold[1] + w->cabin.hold[2]; }
static double want_kg(const World *w) { return w->cabin.hold_want[0] + w->cabin.hold_want[1] + w->cabin.hold_want[2]; }
static void look(World *w, double dt)
{
    TaIn *in = &w->in;
    int i, begun = w->t.phase == TA_WORK || w->t.phase == TA_CLEAR || w->t.phase == TA_ENDED;
    memset(in, 0, sizeof(*in));
    in->dt = dt; in->rate = w->quick; in->clock = w->clock; in->off_block = w->off_block; in->metric = 1;
    in->ground = w->ground; in->standing = w->standing; in->engine = w->engine; in->beacon = w->beacon; in->brake = w->brake; in->tug = w->tug; in->emergency = w->emergency;
    in->moved = w->moved;
    in->access = fp_service_stage(&w->sv, GS_STAIRS) == FP_SVC_THERE ? 3u : 0u;
    for (i = 0; i < 3; ++i) if (w->jet == 1 && !w->silent && w->jet_t >= w->need[i]) in->access |= 1u << (i == 2 ? 4 : i);
    in->ways = w->jet == 1 || (w->can > 0 && !w->jet) ? 3 : 2;
    in->bridge = w->can; in->said = ""; in->stairs = w->room; in->places = w->places;
    for (i = GS_STAIRS; i < GS_PAGE_SERVICES; ++i) {
        in->stage[i] = fp_service_stage(&w->sv, i);
        in->rest[i] = in->stage[i] == FP_SVC_COMING ? (1.0 - w->sv.in[i]) * gs_services[i].in_s : in->stage[i] == FP_SVC_LEAVING ? (1.0 - w->sv.out[i]) * gs_services[i].out_s : 0.0;
    }
    in->stage[GS_JETWAY] = w->jet == 0 ? FP_SVC_AWAY : w->jet == 2 ? FP_SVC_LEAVING : in->access & ~2u && w->jet_t >= w->need[2] ? FP_SVC_THERE : FP_SVC_COMING;
    if (w->jet) in->rest[GS_JETWAY] = (w->jet == 2 ? 35.0 : 40.0) - w->jet_t < -15.0 ? -1.0 : w->quick * fmax(5.0, (w->jet == 2 ? 35.0 : 40.0) - w->jet_t);
    for (i = 0; i < FP_BOARD_DOORS; ++i) if (w->door[fp_board_door[i]] > 0.995) in->open |= 1u << i;
    for (i = 0; i < DOORS; ++i) in->doors += w->door[i] > 0.01;
    in->boarding = w->cabin.boarding; in->refuelling = w->refuelling;
    in->pax = fp_pax(w->cabin.seat); in->cargo = held_kg(w); in->fuel = w->fuel;
    in->fuel_rate = w->rate; in->step_s = w->step_s;
    if (begun) {
        in->pax_want = fp_pax(w->cabin.want); in->cargo_want = want_kg(w); in->fuel_want = w->target;
        for (i = 0; i < FP_STATIONS; ++i) in->pax_move += fp_bits(w->cabin.seat[i] ^ w->cabin.want[i]);
        for (i = 0; i < FP_HOLDS; ++i) if (!fp_hold_done(&w->cabin, i)) in->cargo_move += (int)ceil(fabs(w->cabin.hold_want[i] - w->cabin.hold[i]) / FP_CARGO_STEP_KG);
    } else {
        const int leave = w->t.phase == TA_WAIT && w->t.mode == TA_ARRIVAL;
        in->pax_want = leave ? 0 : w->load.pax; in->cargo_want = leave ? 0.0 : w->load.cargo; in->fuel_want = w->load.fuel;
        in->pax_move = abs(in->pax_want - in->pax); in->cargo_move = (int)ceil(fabs(in->cargo_want - in->cargo) / FP_CARGO_STEP_KG);
    }
}
static void targets(World *w)
{
    const double room = fp_hold_max_kg[0] + fp_hold_max_kg[1] + fp_hold_max_kg[2];
    int i, left = w->load.pax;
    for (i = 0; i < FP_STATIONS; ++i) { const int n = left < fp_station_seats[i] ? left : fp_station_seats[i]; w->cabin.want[i] = fp_first_seats(n); left -= n; }
    for (i = 0; i < FP_HOLDS; ++i) w->cabin.hold_want[i] = w->load.cargo * fp_hold_max_kg[i] / room;
    w->target = w->load.fuel;
}
static void service(World *w, int s, int on)                 /* as fp_service() */
{
    if (s == GS_JETWAY) { if (on ? w->jet != 1 : w->jet == 1) { w->jet = on ? 1 : w->jet_t > 12.0 ? 2 : 0; w->jet_t = 0.0; } }
    else if (!(on && s == GS_STAIRS && w->jet)) { fp_service_set(&w->sv, s, on); if (!on && s == GS_FUEL) w->refuelling = 0; }
}
static void by_hand(World *w, int s, int on)
{
    service(w, s, on);
    w->hand = on || w->t.phase == TA_OFF || w->t.phase == TA_ENDED || ta_not_parked(&w->in) ? w->hand & ~(1u << s) : w->hand | 1u << s;
}
static int away(const World *w)                             /* nothing at the aircraft but ground power and an air starter */
{
    int s;
    for (s = 1; s < GS_PAGE_SERVICES; ++s) if (s != GS_GPU && s != GS_ASU && w->sv.in[s] > 0.0) return 0;
    return !w->jet;
}
static int shut(const World *w) { int i; for (i = 0; i < DOORS; ++i) if (w->door[i] > 0.01) return 0; return 1; }
static void order(World *w, const TaDo *o)
{
    int s, i;
    if ((o->call | o->send) & ~1u) CHECK(!drives(w));                                               /* nobody else is on his way */
    CHECK(!(o->call & o->send) && !(o->call & w->hand));                                            /* what the pilot sent away stays away */
    for (s = 0; s < GS_PAGE_SERVICES; ++s) {
        if (o->call >> s & 1u) {
            ++w->calls[s];
            if (w->refuse >> s & 1u) ta_refused(&w->t, s, "refused for a test"); else service(w, s, 1);
        }
        if (o->send >> s & 1u) { ++w->sends[s]; service(w, s, 0); }
    }
    if (o->refuel) { CHECK(fp_service_stage(&w->sv, GS_FUEL) == FP_SVC_THERE); if (w->rate > 0.0) w->refuelling = 1; else w->fuel = w->target; }
    if (o->board) w->cabin.boarding = 1;
    if (o->halt) { w->cabin.boarding = w->refuelling = 0; if (w->jet == 1 && w->jet_t < 10.0) w->jet = 0; }
    if (o->shut) for (i = 0; i < DOORS; ++i) w->want[i] = 0;
    if (o->say && w->t.phase == TA_ENDED && w->t.good) {                                                       /* what it says is true */
        CHECK(fp_cabin_done(&w->cabin) || w->t.step[TA_CARGO] == TA_NONE);
        CHECK(w->t.mode == TA_ARRIVAL ? !fp_pax(w->cabin.seat) && held_kg(w) == 0.0 : away(w) && shut(w) && (w->target < 0.0 || fabs(w->fuel - w->target) <= TA_SAME_KG));
    }
    if (o->say) { ++w->said; w->bad = o->bad; snprintf(w->news, sizeof(w->news), "%s", w->t.text); CHECK(strlen(w->t.text) > 8 && strlen(w->t.text) < sizeof(w->t.text) - 1); }
}
static void rows(const World *w)                            /* the list says something sensible at any time */
{
    TaRow r;
    int n, i;
    for (n = 0; ta_row(&w->t, &w->in, n, &r); ++n) {
        CHECK(r.title && r.title[0] && r.percent >= -1 && r.percent <= 100 && r.left >= -1.0 && r.left < 1e5 && strlen(r.note) < sizeof(r.note) - 1);
        CHECK(r.state != TA_NONE || r.note[0]);                                                     /* not possible, or nothing to do: why */
        for (i = 0; r.note[i]; ++i) CHECK(r.note[i] >= 32 && r.note[i] < 127);
    }
    CHECK(n == (w->t.mode == TA_ARRIVAL ? 6 : 11));
}
static void frame(World *w, double dt)
{
    const int pax = fp_pax(w->cabin.seat), phase = w->t.phase;
    const double fuel = w->fuel, cargo = held_kg(w), clean = w->t.spent[TA_CLEAN], cater = w->t.spent[TA_CATER], water = w->t.spent[TA_WATER];
    double left;
    TaDo o;
    int i, s;
    unsigned doors, open = 0;
    look(w, dt);
    ta_step(&w->t, &w->in, &o);
    CHECK(w->t.spent[TA_CLEAN] <= clean || w->in.access);                                          /* no cleaners without a way in, no work without its truck */
    CHECK((w->t.spent[TA_CATER] <= cater || w->in.stage[GS_CATER] == FP_SVC_THERE) && (w->t.spent[TA_WATER] <= water || w->in.stage[GS_WATER] == FP_SVC_THERE));
    if (o.begin) {
        if (w->t.mode == TA_ARRIVAL) { memset(w->cabin.want, 0, sizeof(w->cabin.want)); memset(w->cabin.hold_want, 0, sizeof(w->cabin.hold_want)); } else targets(w);
        look(w, 0.0);
        ta_begin(&w->t, &w->in);
        w->moved = 0.0;
    }
    order(w, &o);
    left = ta_left(&w->t, &w->in); CHECK(isfinite(left) && (left >= 0.0 || (left == -1.0 && (!w->in.access || w->t.shut_s > 0.0 || w->t.phase == TA_CLEAR))));      /* -1: nobody knows */
    if (w->t.phase != TA_OFF) rows(w);
    if (w->t.phase == TA_WAIT || phase == TA_WAIT) CHECK(!o.call && !o.send && !o.board && !o.refuel);
    if (!(dt > 0.0)) { CHECK(!memcmp(&cargo, &(double){held_kg(w)}, sizeof(cargo)) || w->step_s <= 0.0); return; }
    /* the stand goes on */
    w->time += dt; w->clock = fmod(w->clock + dt, 86400.0);
    fp_services_step(&w->sv, dt);
    if (w->jet) {
        w->jet_t += dt / w->quick;
        if (w->jet == 2 && w->jet_t > 35.0) w->jet = 0;
        if (w->jet == 1 && w->silent && w->jet_t > 180.0) { w->jet = 0; w->can = -1; }
    }
    if (w->watch) w->worst = fmin(w->worst, drives(w) ? gap(w) : 9.0);
    for (s = GS_STAIRS; s < GS_PAGE_SERVICES; ++s) for (i = 0; i < DOORS; ++i) if (gs_services[s].doors >> i & 1u && w->sv.in[s] > 0.0) w->want[i] = gs_doors_open(&gs_services[s], w->sv.on[s], w->sv.in[s], w->sv.out[s]);
    if (w->jet) for (i = 0; i < 3; ++i) if (w->jet == 2 || !w->silent) { const int d = i == 2 ? 10 : 2 * i; if (w->jet == 2) w->want[d] = 0; else if (w->jet_t - dt / w->quick < w->need[i] && w->jet_t >= w->need[i]) w->want[d] = 1; }
    for (i = 0; i < DOORS; ++i) if (!(w->held >> i & 1)) w->door[i] = w->want[i] ? fmin(1.0, w->door[i] + dt / (i > 16 ? 20.0 : 8.0)) : fmax(0.0, w->door[i] - dt / (i > 16 ? 20.0 : 8.0));
    if (w->refuelling) {
        const double d = w->target - w->fuel;
        if (w->tanks_full) w->refuelling = 0;
        else if (fabs(d) <= w->rate * dt || w->rate <= 0.0) { w->fuel = w->target; w->refuelling = 0; } else w->fuel += d > 0.0 ? w->rate * dt : -w->rate * dt;
    }
    /* as fp_boarding_doors() and turn_doors() */
    look(w, 0.0);
    for (i = 0; i < FP_BOARD_DOORS; ++i) if (w->door[fp_board_door[i]] > 0.995) open |= 1u << i;
    doors = open & w->in.access;
    if (w->t.phase == TA_WORK || w->t.phase == TA_CLEAR) {
        if (!doors || (w->t.phase == TA_WORK && !w->t.free_pax)) doors |= FP_NO_PAX;
        if (w->t.phase == TA_WORK && !w->t.free_cargo) doors |= FP_NO_CARGO;
    } else doors = open;
    fp_cabin_step(&w->cabin, dt, w->step_s, doors);
    /* the rules */
    if (w->t.phase == TA_WORK) {
        if (fp_pax(w->cabin.seat) != pax) CHECK((open & w->in.access) != 0);                        /* nobody goes through a door without a bridge or stairs */
        if (fp_pax(w->cabin.seat) != pax && w->t.boards == 1 && w->t.mode == TA_DEPARTURE) CHECK(ta_over(w->t.step[TA_CLEAN]) && ta_over(w->t.step[TA_CATER]));
        if (fabs(held_kg(w) - cargo) > 0.01 && w->t.boards == 1) CHECK(fp_service_stage(&w->sv, GS_BAGS) == FP_SVC_THERE || w->sv.in[GS_BAGS] >= 1.0);
    }
    if (w->target >= 0.0 && w->t.phase == TA_WORK) CHECK(fabs(w->fuel - w->target) <= fabs(fuel - w->target) + 0.01);      /* fuel only ever moves towards the target */
}
static void stand(World *w, int bridges)
{
    memset(w, 0, sizeof(*w));
    fp_cabin_init(&w->cabin);
    w->can = bridges ? 1 : -1; w->room = !bridges; w->places = 1; w->place = bridges != 0;
    w->need[0] = 40.0; w->need[1] = 52.0; w->need[2] = 75.0;
    w->ground = w->standing = w->brake = 1; w->quick = 1.0;
    w->clock = 40000.0; w->off_block = NAN; w->worst = 9.0;
    w->fuel = 12000.0; w->target = -1.0; w->rate = 48.6; w->step_s = 5.0;
    ta_from_plan(&w->load, 152340.0, 800.0, 484, 484, NAN, 10000.0, 84.0, 20.0);
}
static void speed(World *w, int k) { w->step_s = k == 0 ? 5.0 : k == 1 ? 0.5 : 0.0; w->rate = k == 0 ? 48.6 : k == 1 ? 243.0 : 0.0; }
static void full(World *w) { targets(w); fp_cabin_finish(&w->cabin); w->fuel = w->target; }
static const char *press(World *w, TaMode m) { w->hand = 0; look(w, 0.0); return ta_press(&w->t, m, &w->in); }      /* he wants it again */
/* Until the phase is over, `limit` seconds at most. Its length */
static double run(World *w, double dt, double limit)
{
    const double from = w->time;
    while ((w->t.phase == TA_WAIT || w->t.phase == TA_WORK || w->t.phase == TA_CLEAR) && w->time - from < limit) frame(w, dt);
    CHECK(w->time - from < limit);
    return w->time - from;
}
static void go(World *w, double seconds, double dt) { const double end = w->time + seconds; while (w->time < end) frame(w, dt); }
static int loaded(const World *w) { return fp_cabin_done(&w->cabin) && fp_pax(w->cabin.seat) == w->load.pax && fabs(w->fuel - w->load.fuel) < 60.0; }

static void test_numbers(void)
{
    TaLoad l;
    char why[160];
    ta_from_plan(&l, 152340.0, 800.0, 450, 440, 18800.0, 10000.0, 90.0, 20.0);
    CHECK(l.plan == 1 && l.fuel == 152400.0 && l.pax == 450 && l.cargo == 18800.0 && l.pax_kg == 90.0 && l.taxi == 800.0 && !l.cut);
    CHECK(!ta_too_much(&l, 276800.0, 259755.0, 12000.0, 1, why, sizeof(why)));
    ta_from_plan(&l, 152400.0, NAN, 600, 600, NAN, 60000.0, NAN, NAN);                               /* more than there is room for */
    CHECK(l.fuel == 152400.0 && l.pax == 484 && l.cargo == 51400.0 && l.cut == 3 && l.pax_kg == FP_PAX_KG && l.bag_kg == FP_BAG_KG && l.taxi == TA_TAXI_KG);
    ta_from_plan(&l, 100000.0, 500.0, 300, 0, 9000.0, NAN, 84.0, 20.0);                              /* no number of bags: the cargo as a whole */
    CHECK(l.cargo == 9000.0);
    ta_from_plan(&l, NAN, NAN, 0, 0, NAN, NAN, NAN, NAN);
    CHECK(l.fuel < 0.0 && ta_too_much(&l, 276800.0, 259755.0, 12000.0, 1, why, sizeof(why)) && strstr(why, "names no fuel"));
    l.plan = 0;
    CHECK(ta_too_much(&l, 276800.0, 259755.0, 12000.0, 1, why, sizeof(why)) && strstr(why, "Fuel and Payload pages"));
    ta_from_plan(&l, 270000.0, 500.0, 300, 300, NAN, 0.0, 84.0, 20.0);
    CHECK(ta_too_much(&l, 276800.0, 259755.0, 12000.0, 1, why, sizeof(why)) && strstr(why, "259755 kg at most"));
    ta_from_plan(&l, 100000.0, 500.0, 484, 484, NAN, 41000.0, 100.0, 20.0);
    CHECK(ta_too_much(&l, 276800.0, 259755.0, 12000.0, 1, why, sizeof(why)) && strstr(why, "without fuel, 373000 kg are allowed"));
    CHECK(ta_too_much(&l, 276800.0, 259755.0, 12000.0, 0, why, sizeof(why)) && strstr(why, "822324 lb"));
    CHECK(!ta_too_much(&l, NAN, 259755.0, 12000.0, 1, why, sizeof(why)));                            /* an aircraft whose empty weight is not known is not judged */
    ta_from_plan(&l, 250000.0, 500.0, 300, 300, NAN, 0.0, 84.0, 20.0);
    CHECK(ta_too_much(&l, 276800.0, 259755.0, 12000.0, 1, why, sizeof(why)) && strstr(why, "at take-off"));
    ta_from_plan(&l, NAN, 500.0, 300, 300, NAN, 0.0, 84.0, 20.0);                                    /* no fuel target: what is in the tanks counts */
    CHECK(ta_too_much(&l, 276800.0, 259755.0, 250000.0, 1, why, sizeof(why)) && !ta_too_much(&l, 276800.0, 259755.0, 90000.0, 1, why, sizeof(why)));
}
/* Whoever is on board keeps his seat: only the difference comes or goes, to seats and holds where the pages want them */
static int any(int n) { static unsigned seed = 20261225u; seed = seed * 1664525u + 1013904223u; return (int)(seed >> 16) % n; }
static void test_who_moves(void)
{
    int game, k, i, came, left;
    for (game = 0; game < 3000; ++game) {
        uint64_t seat[FP_STATIONS] = {0}, usual[FP_STATIONS] = {0}, want[FP_STATIONS];
        double hold[FP_HOLDS], plan[FP_HOLDS], to[FP_HOLDS], same[FP_HOLDS], more = 0.0, moved = 0.0;
        const int here = any(101), there = any(101);      /* percent */
        for (k = 0; k < FP_STATIONS; ++k) for (i = 0; i < fp_station_seats[k]; ++i) { if (any(100) < here) seat[k] |= fp_seat_bit(i); if (any(100) < there) usual[k] |= fp_seat_bit(i); }
        ta_seats(want, seat, usual, fp_pax(usual));
        for (came = left = k = 0; k < FP_STATIONS; ++k) {
            const uint64_t in = want[k] & ~seat[k], out = seat[k] & ~want[k];
            came += fp_bits(in); left += fp_bits(out);
            CHECK(!(want[k] & ~fp_station_mask(k)));
            CHECK(!(in & ~usual[k]) || !(usual[k] & ~want[k]));                                     /* another seat only when all the wanted ones are taken */
            CHECK(!(out & usual[k]) || !(want[k] & ~usual[k]));
            CHECK(fp_bits(want[k]) <= fp_bits(usual[k]) || !in);                                    /* nobody comes to a station that has enough */
        }
        CHECK(fp_pax(want) == fp_pax(usual) && (!came || !left) && came + left == abs(fp_pax(usual) - fp_pax(seat)));
        ta_seats(usual, seat, usual, fp_pax(usual)); CHECK(!memcmp(usual, want, sizeof(want)));     /* the page's own seats: one list for both */
        for (k = 0; k < FP_HOLDS; ++k) { hold[k] = any(1001) / 1000.0 * fp_hold_max_kg[k]; plan[k] = any(1001) / 1000.0 * fp_hold_max_kg[k]; more += plan[k] - hold[k]; }
        ta_holds(to, hold, plan, plan[0] + plan[1] + plan[2]);
        for (k = 0; k < FP_HOLDS; ++k) { moved += fabs(to[k] - hold[k]); CHECK(to[k] >= -1e-6 && to[k] <= fp_hold_max_kg[k] && (to[k] - hold[k]) * more >= -1e-6); }
        memcpy(same, plan, sizeof(same)); ta_holds(same, hold, same, plan[0] + plan[1] + plan[2]); CHECK(!memcmp(same, to, sizeof(same)));
        CHECK(fabs(to[0] + to[1] + to[2] - (fabs(more) > 3.0 ? plan[0] + plan[1] + plan[2] : hold[0] + hold[1] + hold[2])) < 0.01 && fabs(moved - (fabs(more) > 3.0 ? fabs(more) : 0.0)) < 0.01);
    }
}
/* The whole departure with every speed, with bridges and with stairs: all on board, everybody away, the doors shut, one line; the vehicles keep clear of each other */
static void test_departure(void)
{
    static const double most[3] = {76.0, 14.0, 4.5};
    World w;
    int bridges, k, s;
    double said, took;
    for (bridges = 0; bridges < 2; ++bridges) for (k = 0; k < 3; ++k) {
        stand(&w, bridges); speed(&w, k); w.watch = 1;
        look(&w, 0.0); said = ta_left(&w.t, &w.in);
        CHECK(!press(&w, TA_DEPARTURE) && w.t.phase == TA_WAIT);
        took = run(&w, 0.1, 7200.0);
        CHECK(w.t.phase == TA_ENDED && w.t.good && !strcmp(w.news, "Ready for pushback") && w.said == 1 && !w.bad);
        CHECK(loaded(&w) && away(&w) && shut(&w) && w.sv.on[GS_GPU]);
        CHECK(w.worst > 0.05);
        for (s = 0; s < GS_PAGE_SERVICES; ++s) {
            const unsigned want = s == GS_ASU || s == (bridges ? GS_STAIRS : GS_JETWAY) ? 0 : 1;
            CHECK(w.calls[s] == want && w.sends[s] == (s == GS_GPU ? 0 : want));
        }
        CHECK(took / 60.0 < most[k] && took / 60.0 > most[k] * 0.4 && fabs(said - took) < 60.0 + 0.1 * took);      /* its own forecast is right */
        printf("  departure, %s, %s: %.0f min (said %.0f), nearest vehicles %.2f m\n", bridges ? "bridges" : "stairs", k == 0 ? "Real" : k == 1 ? "Fast" : "Instant", took / 60.0, said / 60.0, w.worst);
        look(&w, 0.0); { const Turnaround again = {.mode = TA_DEPARTURE}; CHECK(ta_left(&again, &w.in) == 0.0); }      /* nothing left to do */
        go(&w, 5.0, 0.1); CHECK(w.t.phase == TA_ENDED);                                             /* the list stays until the aircraft moves */
        w.standing = 0; frame(&w, 0.1); CHECK(w.t.phase == TA_OFF);
    }
    /* the order: bridges and power first, the others when the first bridge is there, passengers after cleaning and catering, all leave at the end */
    stand(&w, 1); press(&w, TA_DEPARTURE); frame(&w, 0.1); frame(&w, 0.1);
    CHECK(w.calls[GS_JETWAY] == 1 && w.calls[GS_GPU] == 1 && w.calls[GS_ACU] == 1 && !w.calls[GS_CATER]);
    go(&w, 30.0, 0.1); CHECK(!w.calls[GS_BAGS] && !w.calls[GS_FUEL]);
    go(&w, 15.0, 0.1); CHECK(w.calls[GS_BAGS] == 1 && w.calls[GS_FUEL] == 1 && w.calls[GS_CATER] == 1 && w.calls[GS_WATER] == 1);
    go(&w, 60.0, 0.1); CHECK(w.refuelling && w.cabin.boarding && fp_pax(w.cabin.seat) == 0 && held_kg(&w) > 0.0);
    go(&w, 1500.0, 0.1); CHECK(w.t.step[TA_CLEAN] == TA_DONE && w.t.step[TA_CATER] == TA_RUNS && fp_pax(w.cabin.seat) == 0);
    go(&w, 900.0, 0.1); CHECK(w.t.step[TA_CATER] == TA_DONE && fp_pax(w.cabin.seat) > 0 && w.sends[GS_CATER] == 1 && !w.sends[GS_JETWAY]);
    /* everything on board already: only the stand is cleared; nobody is planned: no cleaning, no catering */
    stand(&w, 1); full(&w); w.jet = 1; w.jet_t = 100.0; w.want[0] = 1; w.door[0] = 1.0; press(&w, TA_DEPARTURE);
    CHECK(run(&w, 0.1, 600.0) < 120.0 && w.t.good && !w.calls[GS_CATER] && !w.calls[GS_FUEL] && !w.calls[GS_BAGS] && shut(&w));
    stand(&w, 1); full(&w); w.want[6] = w.want[9] = 1; w.door[6] = w.door[9] = 1.0; press(&w, TA_DEPARTURE);      /* doors that no vehicle shuts */
    CHECK(run(&w, 0.1, 600.0) < 30.0 && w.t.good && shut(&w));
    /* the pilot has loaded it himself: the trucks he left there go, nobody comes */
    stand(&w, 1); full(&w); by_hand(&w, GS_CATER, 1); by_hand(&w, GS_FUEL, 1); by_hand(&w, GS_BAGS, 1); go(&w, 90.0, 0.2); press(&w, TA_DEPARTURE);
    CHECK(run(&w, 0.1, 600.0) < 90.0 && w.t.good && away(&w) && shut(&w));
    for (s = 0; s < GS_PAGE_SERVICES; ++s) CHECK(w.calls[s] == 0);
    { TaRow r; for (s = 1; s < 4; ++s) { ta_row(&w.t, &w.in, s, &r); CHECK(r.state == TA_NONE && !strcmp(r.note, "not needed")); } }
    /* only fuel and cargo are missing: no bridges for that. Then more passengers are planned: they need one */
    stand(&w, 1); full(&w); w.fuel -= 9000.0; w.cabin.hold[0] = 0.0; press(&w, TA_DEPARTURE); go(&w, 100.0, 0.2);
    CHECK(w.calls[GS_FUEL] == 1 && w.calls[GS_BAGS] == 1 && w.calls[GS_GPU] == 1 && !w.calls[GS_CATER] && !w.calls[GS_JETWAY] && w.t.step[TA_ACCESS] == TA_NONE && w.refuelling);
    w.cabin.seat[2] = 0; go(&w, 10.0, 0.2); CHECK(w.calls[GS_JETWAY] == 1 && w.t.phase == TA_WORK); run(&w, 0.2, 7200.0); CHECK(w.t.good && loaded(&w) && w.calls[GS_JETWAY] == 1);
    stand(&w, 0); full(&w); w.room = 0; w.fuel -= 9000.0; press(&w, TA_DEPARTURE); run(&w, 0.2, 7200.0); CHECK(w.t.good && loaded(&w));      /* .. nor where none can come */
    stand(&w, 1); w.load.pax = 0; press(&w, TA_DEPARTURE); run(&w, 0.1, 7200.0);
    CHECK(w.t.good && !w.calls[GS_CATER] && !w.calls[GS_WATER] && w.t.step[TA_PAX] == TA_NONE && w.calls[GS_BAGS] == 1);
    /* fewer passengers: less catering */
    stand(&w, 1); w.load.pax = 120; press(&w, TA_DEPARTURE); frame(&w, 0.1); frame(&w, 0.1);
    CHECK(ta_need(&w.in, TA_CATER) == 300.0 + 90.0 * 6.0);
}
static void test_arrival(void)
{
    World w;
    int bridges;
    double took;
    for (bridges = 0; bridges < 2; ++bridges) {
        stand(&w, bridges); full(&w); w.watch = 1;
        /* pressed while it rolls in: it waits and says for what */
        w.standing = w.brake = 0; w.engine = w.beacon = 1;
        CHECK(!press(&w, TA_ARRIVAL)); frame(&w, 0.1); CHECK(w.t.phase == TA_WAIT && strstr(w.t.text, "stands"));
        w.standing = 1; frame(&w, 0.1); CHECK(strstr(w.t.text, "engines"));
        w.engine = 0; frame(&w, 0.1); CHECK(strstr(w.t.text, "beacon"));
        w.beacon = 0; frame(&w, 0.1); CHECK(strstr(w.t.text, "parking brake"));
        w.brake = 1; w.tug = 1; frame(&w, 0.1); CHECK(strstr(w.t.text, "tug"));
        w.tug = 0; w.emergency = 1; frame(&w, 0.1); CHECK(strstr(w.t.text, "EMERGENCY OPS"));
        w.emergency = 0; go(&w, 600.0, 0.1); CHECK(w.t.phase == TA_WORK && fp_pax(w.cabin.seat) < 484 && fp_pax(w.cabin.seat) > 0);      /* they leave while the cargo is unloaded */
        took = run(&w, 0.1, 7200.0) + 600.0;
        CHECK(w.t.good && fp_pax(w.cabin.seat) == 0 && held_kg(&w) == 0.0 && w.worst > 0.05 && w.calls[GS_BAGS] == 1 && w.sends[GS_BAGS] == 1 && w.sv.in[GS_BAGS] <= 0.0);
        CHECK(w.sv.on[GS_GPU] && w.sv.on[GS_ACU] && (bridges ? w.jet == 1 : w.sv.on[GS_STAIRS]) && !w.calls[GS_CATER] && !w.calls[GS_FUEL]);
        printf("  arrival, %s: %.0f min, nearest vehicles %.2f m\n", bridges ? "bridges" : "stairs", took / 60.0, w.worst);
        /* and the next departure: everything that stands there already is not called again */
        w.watch = 0;
        press(&w, TA_DEPARTURE); run(&w, 0.1, 7200.0);
        CHECK(w.t.good && loaded(&w) && w.calls[GS_GPU] == 1 && w.calls[bridges ? GS_JETWAY : GS_STAIRS] == 1 && w.calls[GS_CATER] == 1);
        press(&w, TA_ARRIVAL); run(&w, 0.1, 7200.0); CHECK(w.t.good && !fp_pax(w.cabin.seat));       /* and once more: the next cabin is cleaned and catered for again */
        press(&w, TA_DEPARTURE); CHECK(run(&w, 0.1, 7200.0) > 3000.0 && w.t.good && loaded(&w) && w.calls[GS_CATER] == 2);
    }
    /* an empty aircraft still gets its bridge and power */
    stand(&w, 1); press(&w, TA_ARRIVAL); run(&w, 0.1, 600.0); CHECK(w.t.good && w.jet == 1 && w.sv.on[GS_GPU] && !w.calls[GS_BAGS]);
    /* it does not wait for ever */
    stand(&w, 1); w.beacon = 1; press(&w, TA_ARRIVAL); CHECK(run(&w, 1.0, 4000.0) >= 3600.0 && !w.t.good && w.bad && !w.calls[GS_JETWAY]);
    stand(&w, 1); w.ground = 0; CHECK(press(&w, TA_ARRIVAL) && w.t.phase == TA_OFF);
    stand(&w, 1); w.engine = 1; press(&w, TA_ARRIVAL); w.ground = 0; frame(&w, 0.1); CHECK(w.t.phase == TA_ENDED && w.bad);
}
/* The second press changes nothing, the other one is refused; Stop: nothing new, loading halts, what is outside stays; Departure goes on where it was */
static void test_stop(void)
{
    World w;
    Turnaround was;
    TaDo o;
    double at;
    for (at = 3.0; at < 4200.0; at += 137.0) {
        stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, at, 0.2);
        if (w.t.phase == TA_ENDED) break;
        was = w.t; CHECK(!press(&w, TA_DEPARTURE) && !memcmp(&was, &w.t, sizeof(was)));
        CHECK(press(&w, TA_ARRIVAL) && !memcmp(&was, &w.t, sizeof(was)));
        CHECK(ta_stop(&w.t, &o) && o.halt && !o.call && !o.send && !ta_stop(&w.t, &(TaDo){0}));
        order(&w, &o); CHECK(!w.cabin.boarding && !w.refuelling && w.t.phase == TA_ENDED && !w.bad);
        {
            const FpServices sv = w.sv;
            const double kg = held_kg(&w), fuel = w.fuel;
            const int pax = fp_pax(w.cabin.seat);
            go(&w, 300.0, 0.2);
            CHECK(!memcmp(sv.on, w.sv.on, sizeof(sv.on)) && kg == held_kg(&w) && fuel == w.fuel && pax == fp_pax(w.cabin.seat));
        }
        press(&w, TA_DEPARTURE); run(&w, 0.2, 7200.0);
        CHECK(w.t.good && loaded(&w) && away(&w) && shut(&w) && w.calls[GS_GPU] <= 1 && w.calls[GS_JETWAY] <= 2 && w.calls[GS_CATER] <= 2);
    }
    CHECK(at > 2500.0);
    /* half of the cleaning is done when it stops: only the other half is left */
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 800.0, 0.2); at = w.t.spent[TA_CLEAN]; CHECK(at > 700.0);
    ta_stop(&w.t, &o); order(&w, &o); press(&w, TA_DEPARTURE); frame(&w, 0.2); frame(&w, 0.2);
    CHECK(fabs(w.t.spent[TA_CLEAN] - at) < 1.0);
    ta_reset(&w.t); CHECK(w.t.phase == TA_OFF && w.t.spent[TA_CLEAN] == 0.0);                       /* a new flight */
    /* a call that was not carried out yet is taken back */
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 2.0, 0.1); CHECK(w.jet == 1);
    ta_stop(&w.t, &o); order(&w, &o); CHECK(w.jet == 0);
}
/* It ends by itself with one sentence when the aircraft is no longer parked; the end of a departure goes on */
static void test_must_stop(void)
{
    static const char *const says[6] = {"moves", "engine", "beacon", "tug", "EMERGENCY OPS", "flies"};
    World w;
    int k;
    for (k = 0; k < 6; ++k) {
        stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 3000.0, 0.2); CHECK(w.cabin.boarding && w.t.phase == TA_WORK);
        if (k == 0) w.standing = 0;
        if (k == 1) w.engine = 1;
        if (k == 2) w.beacon = 1;
        if (k == 3) w.tug = 1;
        if (k == 4) w.emergency = 1;
        if (k == 5) w.ground = 0;
        frame(&w, 0.2);
        CHECK(w.t.phase == TA_ENDED && !w.t.good && w.bad && w.said == 1 && strstr(w.news, says[k]) && !w.cabin.boarding && !w.refuelling);
        frame(&w, 0.2); CHECK(w.said == 1 && (w.t.phase == TA_OFF) == (k == 0 || k == 5));
    }
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 100.0, 0.2); w.moved = 5.0; frame(&w, 0.2); CHECK(w.t.phase == TA_ENDED && strstr(w.news, "moves"));
    stand(&w, 1); full(&w); w.sv.on[GS_STAIRS] = 1; w.sv.in[GS_STAIRS] = 1.0; press(&w, TA_DEPARTURE); go(&w, 3.0, 0.2); CHECK(w.t.phase == TA_CLEAR);
    w.beacon = w.tug = w.engine = 1; run(&w, 0.2, 400.0); CHECK(w.t.good);
    stand(&w, 1); full(&w); w.want[4] = 1; w.door[4] = 1.0; w.sv.on[GS_STAIRS] = 1; w.sv.in[GS_STAIRS] = 1.0; press(&w, TA_DEPARTURE); go(&w, 3.0, 0.2); w.emergency = 1; go(&w, 60.0, 0.2);
    CHECK(w.t.phase == TA_ENDED && w.bad && strstr(w.news, "EMERGENCY OPS") && w.door[4] == 1.0);      /* people leave through the open doors: none is shut */
    stand(&w, 1); full(&w); w.sv.on[GS_STAIRS] = 1; w.sv.in[GS_STAIRS] = 1.0; press(&w, TA_DEPARTURE); go(&w, 3.0, 0.2); w.standing = 0; frame(&w, 0.2);
    CHECK(w.t.phase == TA_ENDED && w.bad && strstr(w.news, "moves") && strstr(w.news, "not clear")); frame(&w, 0.2); CHECK(w.t.phase == TA_OFF && w.said == 1);
    stand(&w, 1); full(&w); w.want[4] = 1; w.door[4] = 1.0; w.held = 1 << 4; press(&w, TA_DEPARTURE); CHECK(run(&w, 0.2, 600.0) > 299.0 && w.bad && strstr(w.news, "door"));
}
/* Bridges that do not come, stairs without room, orders that are refused */
static void test_ways(void)
{
    World w;
    stand(&w, 1); w.silent = 1; w.room = 1; press(&w, TA_DEPARTURE); run(&w, 0.2, 7200.0);
    CHECK(w.t.good && loaded(&w) && w.calls[GS_JETWAY] == 1 && w.calls[GS_STAIRS] == 1);
    stand(&w, 1); w.silent = 1; press(&w, TA_DEPARTURE); run(&w, 0.2, 7200.0);
    CHECK(!w.t.good && strstr(w.news, "no room for stairs") && !w.cabin.boarding);
    stand(&w, 1); w.refuse = 1u << GS_JETWAY; w.room = 1; press(&w, TA_DEPARTURE); go(&w, 40.0, 0.2); CHECK(w.calls[GS_JETWAY] == 1 && w.calls[GS_STAIRS] == 1);      /* when power and air are there */
    run(&w, 0.2, 7200.0); CHECK(w.t.good && loaded(&w) && w.calls[GS_JETWAY] == 1 && w.calls[GS_STAIRS] == 1);
    stand(&w, 0); w.can = 0; press(&w, TA_DEPARTURE); go(&w, 55.0, 0.2); CHECK(!w.calls[GS_STAIRS] && !w.calls[GS_GPU]);      /* nobody knows yet: the airport's data are read */
    go(&w, 10.0, 0.2); CHECK(w.calls[GS_STAIRS] == 1 && w.calls[GS_GPU] == 1);
    stand(&w, 1); w.places = 0; press(&w, TA_DEPARTURE); go(&w, 20.0, 0.2); CHECK(w.calls[GS_JETWAY] == 1 && !w.calls[GS_GPU]);
    go(&w, 12.0, 0.2); CHECK(w.calls[GS_GPU] == 1);
    stand(&w, 0); w.room = 0; press(&w, TA_DEPARTURE); CHECK(run(&w, 0.2, 600.0) < 5.0 && w.bad);
    /* the bridges are still leaving: they are called when they are away */
    stand(&w, 1); w.jet = 2; press(&w, TA_DEPARTURE); go(&w, 30.0, 0.2); CHECK(!w.calls[GS_JETWAY]); go(&w, 10.0, 0.2); CHECK(w.calls[GS_JETWAY] == 1);
    /* refused: the step says why, the others go on, and it does not pretend to be ready */
    stand(&w, 1); w.refuse = 1u << GS_FUEL | 1u << GS_ACU; press(&w, TA_DEPARTURE); go(&w, 200.0, 0.2);
    CHECK(w.t.step[TA_FUEL] == TA_NONE && w.t.step[TA_AIR] == TA_NONE && w.calls[GS_FUEL] == 1);
    { TaRow r; ta_row(&w.t, &w.in, 6, &r); CHECK(!strcmp(r.note, "refused for a test")); }
    run(&w, 0.2, 7200.0); CHECK(!w.t.good && strstr(w.news, "Not ready: fuel not at the planned numbers") && fp_pax(w.cabin.seat) == 484 && w.jet == 1);
    stand(&w, 1); w.refuse = 1u << GS_BAGS; press(&w, TA_DEPARTURE); run(&w, 0.2, 7200.0); CHECK(!w.t.good && strstr(w.news, "cargo") && held_kg(&w) == 0.0 && !w.cabin.boarding);
    /* the tanks take no more */
    stand(&w, 1); w.tanks_full = 1; press(&w, TA_DEPARTURE); run(&w, 0.2, 7200.0); CHECK(!w.t.good && w.t.step[TA_FUEL] == TA_HAND);
}
/* The pilot's own press wins */
static void test_by_hand(void)
{
    World w;
    int s;
    for (s = 0; s < GS_PAGE_SERVICES; ++s) {                 /* sent away in the middle of the work: not called again */
        if (s == GS_STAIRS || s == GS_ASU) continue;
        stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 400.0, 0.2); by_hand(&w, s, 0); go(&w, 200.0, 0.2);
        CHECK(w.calls[s] == 1 && (s == GS_JETWAY || w.t.phase == TA_WORK));
        run(&w, 0.2, 7200.0);
        CHECK(w.calls[s] == 1);
        if (s == GS_JETWAY) CHECK(!w.t.good && strstr(w.news, "no open door has a bridge or stairs"));      /* .. and after 5 minutes it says so */
        else CHECK(w.t.good == !(s == GS_BAGS || s == GS_FUEL));
        if (s == GS_FUEL) { press(&w, TA_DEPARTURE); run(&w, 0.2, 7200.0); CHECK(w.t.good && w.calls[s] == 2 && loaded(&w)); }      /* he presses Departure again: he wants it */
    }
    /* .. in the very moment in which it is called, before anybody has seen it. And whatever else may never come: it ends when nothing goes on any more */
    stand(&w, 1); press(&w, TA_DEPARTURE); while (!w.calls[GS_WATER] && w.time < 900.0) frame(&w, 0.2);
    by_hand(&w, GS_WATER, 0); go(&w, 5.0, 0.2); CHECK(w.t.step[TA_WATER] == TA_HAND); run(&w, 0.2, 7200.0); CHECK(w.t.good && w.calls[GS_WATER] == 1);
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 5.0, 0.2); w.t.called |= 1u << GS_WATER;
    run(&w, 0.2, 7200.0); CHECK(!w.t.good && w.bad && strstr(w.news, "nothing went on") && w.t.step[TA_PAX] == TA_DONE && fp_pax(w.cabin.seat) == 484);
    /* .. and called back: goes on */
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 400.0, 0.2); by_hand(&w, GS_CATER, 0); go(&w, 60.0, 0.2); CHECK(w.t.step[TA_CATER] == TA_HAND);
    by_hand(&w, GS_CATER, 1); go(&w, 60.0, 0.2); CHECK(w.t.step[TA_CATER] == TA_RUNS); run(&w, 0.2, 7200.0); CHECK(w.t.good && w.calls[GS_CATER] == 1);
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 400.0, 0.2); by_hand(&w, GS_JETWAY, 0); go(&w, 60.0, 0.2); CHECK(w.t.step[TA_ACCESS] == TA_HAND);
    by_hand(&w, GS_STAIRS, 1); run(&w, 0.2, 7200.0); CHECK(w.t.good && loaded(&w) && w.calls[GS_STAIRS] == 0 && w.sends[GS_STAIRS] == 1);
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 400.0, 0.2); w.cabin.boarding = 0; by_hand(&w, GS_JETWAY, 0); CHECK(run(&w, 0.2, 7200.0) < 400.0 && !w.t.good);      /* the cleaners wait for a door, not for ever */
    /* called before: accepted. The stairs stand there: no bridges */
    stand(&w, 1); by_hand(&w, GS_STAIRS, 1); by_hand(&w, GS_CATER, 1); go(&w, 60.0, 0.2); press(&w, TA_DEPARTURE); run(&w, 0.2, 7200.0);
    CHECK(w.t.good && !w.calls[GS_JETWAY] && !w.calls[GS_STAIRS] && !w.calls[GS_CATER] && loaded(&w));
    /* the truck comes back after its work: it stays until the stand is cleared */
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 2700.0, 0.2); CHECK(w.sends[GS_CATER] == 1 && w.t.phase == TA_WORK);
    by_hand(&w, GS_CATER, 1); go(&w, 100.0, 0.2); CHECK(w.sv.on[GS_CATER] && w.sends[GS_CATER] == 1); run(&w, 0.2, 7200.0); CHECK(w.t.good && w.sends[GS_CATER] == 2);
    stand(&w, 1); full(&w); press(&w, TA_ARRIVAL); while (!w.sends[GS_BAGS] && w.time < 5000.0) frame(&w, 0.2);      /* the loaders called back at the very end */
    by_hand(&w, GS_BAGS, 1); CHECK(run(&w, 0.2, 7200.0) < 1700.0 && w.t.good);
    /* called back after its work and sent away again: it does not come for another target */
    stand(&w, 1); press(&w, TA_DEPARTURE); while (!w.sends[GS_FUEL] && w.time < 5000.0) frame(&w, 0.2);
    by_hand(&w, GS_FUEL, 1); go(&w, 60.0, 0.2); by_hand(&w, GS_FUEL, 0); go(&w, 60.0, 0.2); w.target = w.load.fuel = 170000.0; go(&w, 60.0, 0.2); CHECK(w.calls[GS_FUEL] == 1 && w.t.step[TA_FUEL] == TA_HAND);
    /* refuelling and boarding stopped by hand; boarding begun by hand waits for no cleaning, but for a door with a bridge */
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 400.0, 0.2); w.refuelling = 0; run(&w, 0.2, 7200.0); CHECK(!w.t.good && strstr(w.news, "fuel") && !strstr(w.news, "cargo") && w.fuel < 60000.0);
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 400.0, 0.2); w.cabin.boarding = 0; run(&w, 0.2, 7200.0); CHECK(!w.t.good && strstr(w.news, "cargo and passengers") && fp_pax(w.cabin.seat) == 0);
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 400.0, 0.2); w.cabin.boarding = 0; go(&w, 5.0, 0.2); w.cabin.boarding = 1; go(&w, 120.0, 0.2);
    CHECK(w.t.boards == 2 && fp_pax(w.cabin.seat) > 40 && w.t.step[TA_CLEAN] == TA_NONE && w.t.step[TA_CATER] == TA_RUNS); run(&w, 0.2, 7200.0); CHECK(w.t.good && loaded(&w));
    stand(&w, 1); press(&w, TA_DEPARTURE); frame(&w, 0.2); frame(&w, 0.2); w.cabin.boarding = 1; go(&w, 30.0, 0.2); CHECK(fp_pax(w.cabin.seat) == 0);      /* no bridge there yet */
    /* the doors at the bridges shut: the passengers wait, and not for ever */
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 2600.0, 0.2); CHECK(fp_pax(w.cabin.seat) > 0); w.want[0] = w.want[2] = w.want[10] = 0; go(&w, 20.0, 0.2);
    s = fp_pax(w.cabin.seat); go(&w, 200.0, 0.2); CHECK(fp_pax(w.cabin.seat) == s && w.t.phase == TA_WORK);
    w.want[2] = 1; go(&w, 60.0, 0.2); CHECK(fp_pax(w.cabin.seat) > s + 5 && fp_pax(w.cabin.seat) < s + 12);      /* one door, one every 5 s */
    w.want[2] = 0; run(&w, 0.2, 7200.0); CHECK(!w.t.good && strstr(w.news, "no open door"));
    /* another target after the work was done */
    stand(&w, 1); press(&w, TA_DEPARTURE); while (w.t.step[TA_FUEL] != TA_DONE && w.time < 5000.0) frame(&w, 0.2);
    go(&w, 60.0, 0.2); CHECK(w.calls[GS_FUEL] == 1 && w.sends[GS_FUEL] == 1); w.fuel -= 80.0; go(&w, 20.0, 0.2); CHECK(w.calls[GS_FUEL] == 1);      /* the APU burned it */
    if (w.t.phase == TA_WORK) { w.target = w.load.fuel = 170000.0; run(&w, 0.2, 7200.0); CHECK(w.t.good && w.calls[GS_FUEL] == 2 && fabs(w.fuel - 170000.0) < 60.0); }
}
static void test_ready_at(void)
{
    World w;
    int late;
    double est, gap_s;
    for (late = 0; late < 2; ++late) {
        stand(&w, 1); w.t.at = 1; look(&w, 0.0); est = ta_left(&w.t, &w.in);
        w.clock = late ? 85000.0 : 40000.0;                                                         /* over midnight as well */
        w.off_block = fmod(w.clock + est + 300.0 + 1800.0, 86400.0) + 86400.0 * 20000.0;             /* half an hour in hand; a plan counts seconds since 1970 */
        press(&w, TA_DEPARTURE); go(&w, 10.0, 0.2); CHECK(w.t.phase == TA_WAIT && strstr(w.t.text, "begins at") && !w.calls[GS_JETWAY]);
        go(&w, 1700.0, 0.2); CHECK(w.t.phase == TA_WAIT); go(&w, 200.0, 0.2); CHECK(w.t.phase == TA_WORK && !w.said);
        run(&w, 0.2, 7200.0); CHECK(w.t.good);
        gap_s = fmod(fmod(w.off_block, 86400.0) - w.clock + 86400.0, 86400.0); CHECK(gap_s > 60.0 && gap_s < 720.0);      /* about 5 minutes before */
    }
    stand(&w, 1); w.t.at = 1; w.off_block = w.clock + 600.0; press(&w, TA_DEPARTURE); frame(&w, 0.2); CHECK(w.t.phase == TA_WORK && w.said == 1 && !w.bad && strstr(w.news, "Too late"));
    stand(&w, 1); w.t.at = 1; w.off_block = w.clock + 600.0 + 86400.0 * 20000.0; press(&w, TA_DEPARTURE); frame(&w, 0.2); CHECK(w.t.phase == TA_WORK && strstr(w.news, "Too late"));
    stand(&w, 1); w.t.at = 1; w.clock = 85000.0; w.off_block = 9000.0; press(&w, TA_DEPARTURE); frame(&w, 0.2); CHECK(w.t.phase == TA_WAIT && strstr(w.t.text, "begins at 01:"));
    stand(&w, 1); w.t.at = 1; w.clock = 900.0; w.off_block = 85000.0; press(&w, TA_DEPARTURE); frame(&w, 0.2); CHECK(w.t.phase == TA_WORK && strstr(w.news, "Too late to be ready at 23:31 UTC"));
    stand(&w, 1); w.t.at = 1; press(&w, TA_DEPARTURE); frame(&w, 0.2); CHECK(w.t.phase == TA_WORK && !w.said);      /* the plan has no time */
    stand(&w, 1); w.t.at = 1; w.off_block = w.clock + 30000.0; press(&w, TA_DEPARTURE); go(&w, 5.0, 0.2); CHECK(w.t.phase == TA_WAIT); w.t.at = 0; frame(&w, 0.2); CHECK(w.t.phase == TA_WORK);
}
/* What the list says while it waits is what will happen: nothing is announced that is not needed, and the other way round */
static void test_list(void)
{
    static const struct { int pax; double fuel, cargo; int aboard; } loads[5] = {{484, 152400.0, 19680.0, 0}, {0, 152400.0, 0.0, 0}, {0, -1.0, 5000.0, 0}, {300, -1.0, 0.0, 0}, {484, 152400.0, 19680.0, 1}};
    World w;
    TaRow before[TA_STEPS], r;
    TaDo o;
    int k, n;
    for (k = 0; k < 5; ++k) {
        stand(&w, 1); w.load.pax = loads[k].pax; w.load.fuel = loads[k].fuel; w.load.cargo = loads[k].cargo;
        if (loads[k].aboard) full(&w);
        w.beacon = 1; press(&w, TA_DEPARTURE); go(&w, 5.0, 0.2); CHECK(w.t.phase == TA_WAIT);
        for (n = 0; ta_row(&w.t, &w.in, n, before + n); ++n) CHECK(k != 1 || !strstr(before[n].note, "bridges"));
        w.beacon = 0; go(&w, 1.0, 0.2);
        for (n = 1; ta_row(&w.t, &w.in, n, &r); ++n) CHECK((before[n].state == TA_NONE) == (r.state == TA_NONE) && (r.state != TA_NONE || !strcmp(before[n].note, r.note)));
    }
    /* nobody cleans while the stairs are away, and what the pilot has sent away was not "stopped" */
    stand(&w, 0); press(&w, TA_DEPARTURE); go(&w, 200.0, 0.2); ta_row(&w.t, &w.in, 4, &r); CHECK(r.state == TA_RUNS && r.left > 0.0 && !r.note[0]);
    by_hand(&w, GS_STAIRS, 0); go(&w, 60.0, 0.2); ta_row(&w.t, &w.in, 4, &r); CHECK(r.state == TA_RUNS && r.left < 0.0 && strstr(r.note, "wait"));
    ta_stop(&w.t, &o); order(&w, &o); look(&w, 0.0); ta_row(&w.t, &w.in, 1, &r); CHECK(!strcmp(r.note, "sent away by hand"));
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 100.0, 0.2); by_hand(&w, GS_ACU, 0); go(&w, 5.0, 0.2); ta_stop(&w.t, &o); order(&w, &o); look(&w, 0.0);
    ta_row(&w.t, &w.in, 3, &r); CHECK(!strcmp(r.note, "sent away by hand")); ta_row(&w.t, &w.in, 5, &r); CHECK(!strcmp(r.note, "stopped"));
    /* it is the loaders and the truck that he sends away, not the cargo and the fuel, and the list still says how far they came */
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 55.0, 0.2); CHECK(w.in.stage[GS_FUEL] == FP_SVC_COMING); by_hand(&w, GS_FUEL, 0); go(&w, 200.0, 0.2); by_hand(&w, GS_BAGS, 0); go(&w, 5.0, 0.2);
    ta_row(&w.t, &w.in, 6, &r); CHECK(strstr(r.note, "truck") && strstr(r.note, "sent away"));
    ta_row(&w.t, &w.in, 8, &r); CHECK(strstr(r.note, "loaders sent away") && strstr(r.note, "kg of 19680 kg") && r.percent > 0 && r.left < 0.0);
}
/* A pause, big steps of time acceleration, another speed in the middle */
static void test_time(void)
{
    World w, was;
    double slow, fast;
    int i;
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 1000.0, 0.2); was = w;
    for (i = 0; i < 500; ++i) frame(&w, 0.0);
    CHECK(w.fuel == was.fuel && held_kg(&w) == held_kg(&was) && !memcmp(&w.sv, &was.sv, sizeof(w.sv)) && !memcmp(w.t.spent, was.t.spent, sizeof(w.t.spent)) && w.t.phase == TA_WORK && !w.said);
    slow = run(&w, 0.05, 7200.0) + 1000.0; CHECK(w.t.good);
    stand(&w, 1); w.watch = 1; press(&w, TA_DEPARTURE); fast = run(&w, 0.8, 7200.0); CHECK(w.t.good && loaded(&w) && fabs(fast - slow) < 0.03 * slow && w.worst > 0.05);
    /* at 16 times the bridges still need their time of the clock, the vehicles do not wait for them: 40 s to come, 35 s to leave are 20 minutes */
    for (i = 0; i < 3; ++i) { stand(&w, 1); w.quick = 16.0; speed(&w, i); w.watch = 1; press(&w, TA_DEPARTURE); fast = run(&w, 0.8, 9000.0); CHECK(w.t.good && loaded(&w) && w.calls[GS_JETWAY] == 1 && !w.calls[GS_STAIRS] && fast < (i ? 2400.0 : slow + 1500.0) && w.worst > 0.05); }
    stand(&w, 1); w.quick = 16.0; full(&w); press(&w, TA_ARRIVAL); run(&w, 0.8, 9000.0); CHECK(w.t.good && !fp_pax(w.cabin.seat));
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 600.0, 0.2); speed(&w, 2); CHECK(run(&w, 0.2, 600.0) < 300.0 && w.t.good && loaded(&w));
    stand(&w, 1); press(&w, TA_DEPARTURE); go(&w, 1200.0, 0.2); speed(&w, 1); CHECK(run(&w, 0.2, 3600.0) < 900.0 && w.t.good && loaded(&w));
    /* more in the tanks than planned: it is taken out again, and the list says so */
    stand(&w, 1); w.fuel = 170000.0; press(&w, TA_DEPARTURE); go(&w, 150.0, 0.2);
    { TaRow r; ta_row(&w.t, &w.in, 6, &r); CHECK(w.refuelling && strstr(r.note, ", down to 152400 kg") && r.percent > 0 && r.left > 60.0); }
    run(&w, 0.2, 7200.0); CHECK(w.t.good && loaded(&w));
}
/* Anything pressed at any time: the rules hold in every frame, it always ends, and "ready" is always true */
static void test_games(void)
{
    static unsigned seed = 20261224u;
    const char *no;
    int game, k, good = 0;
    TaDo o;
#define RANDOM(n) ((int)((seed = seed * 1664525u + 1013904223u) >> 16) % (n))
    for (game = 0; game < 600; ++game) {
        World w;
        double end;
        stand(&w, RANDOM(3) != 0); speed(&w, RANDOM(3)); w.watch = 0;
        w.load.pax = RANDOM(485); w.load.cargo = RANDOM(50000); w.load.fuel = 5000 + RANDOM(200000);
        if (RANDOM(4) == 0) w.can = 0;
        if (RANDOM(4) == 0) w.room = 1;
        if (RANDOM(6) == 0) w.silent = 1;
        if (RANDOM(4) == 0) w.places = 0;
        if (RANDOM(8) == 0) w.refuse = 1u << RANDOM(9);
        if (RANDOM(2)) full(&w);
        no = press(&w, RANDOM(3) ? TA_DEPARTURE : TA_ARRIVAL); CHECK(!no);
        for (k = 0; k < 12; ++k) {
            go(&w, RANDOM(400), 0.4);
            switch (RANDOM(16)) {
            case 0: case 1: case 2: { const int s = RANDOM(9); if (s != GS_JETWAY || w.jet != 2) by_hand(&w, s, !fp_service_stage(&w.sv, s)); break; }
            case 3: w.want[RANDOM(16)] ^= 1; break;
            case 4: w.cabin.boarding ^= 1; break;
            case 5: w.refuelling = !w.refuelling && w.target >= 0.0 && w.rate > 0.0; break;
            case 6: if (ta_stop(&w.t, &o)) order(&w, &o); break;
            case 7: case 8: press(&w, RANDOM(2) ? TA_DEPARTURE : TA_ARRIVAL); break;
            case 9: speed(&w, RANDOM(3)); break;
            case 10: w.beacon ^= 1; break;
            case 11: if (w.t.phase == TA_WORK) { w.target = 5000 + RANDOM(200000); w.load.fuel = fmax(w.load.fuel, w.target); } break;
            case 12: w.can = RANDOM(3) - 1; break;
            default: break;
            }
            if (w.t.phase == TA_OFF || w.t.phase == TA_ENDED) w.hand = 0;
        }
        w.beacon = 0; w.brake = 1; end = w.time;
        run(&w, 0.4, 16000.0);
        CHECK(w.time - end < 16000.0);
        good += w.said && !w.bad && (w.t.phase == TA_OFF || w.t.good);      /* off: something came back to the stand after it */
    }
    CHECK(good > 200);
    printf("  600 random games, %d of them to a good end\n", good);
}
static void test_small(void)
{
    Turnaround t;
    TaDo o;
    TaIn in;
    char list[40];
    memset(&t, 0, sizeof(t)); memset(&in, 0, sizeof(in));
    ta_step(&t, &in, &o); CHECK(!o.call && !o.say && t.phase == TA_OFF);
    ta_door_list(1u | 2u | 16u, list, sizeof(list)); CHECK(!strcmp(list, "M1L, M2L and U1L"));
    ta_door_list(1u, list, sizeof(list)); CHECK(!strcmp(list, "M1L"));
    ta_door_list(0u, list, sizeof(list)); CHECK(!list[0]);
    /* a truck sets off when the one that leaves is gone, and when there is a way for the others */
    in.stage[GS_FUEL] = FP_SVC_LEAVING; in.rest[GS_FUEL] = 20.0; t.called = 1u << GS_GPU;
    CHECK(ta_come(&t, &in, GS_CATER, 0.0) == 20.0 + gs_services[GS_CATER].in_s && ta_come(&t, &in, GS_CATER, 50.0) == 50.0 + gs_services[GS_CATER].in_s);
    CHECK(ta_rounded(-1.0) == -1 && ta_rounded(0.0) == 0 && ta_rounded(3.0) == 5 && ta_rounded(31.0) == 40 && ta_rounded(130.0) == 150 && ta_rounded(601.0) == 660 && ta_rounded(3600.0) == 3600);
    /* the cabin with one part held: everywhere else as before */
    {
        FpCabin c;
        fp_cabin_init(&c); c.want[2] = fp_first_seats(30); c.hold_want[0] = 600.0; c.boarding = 1;
        CHECK(fp_cabin_step(&c, 0.0, 0.0, FP_NO_PAX) && fp_pax(c.seat) == 0 && c.hold[0] == 600.0 && c.boarding && !fp_cabin_step(&c, 0.0, 0.0, FP_NO_PAX));
        CHECK(fp_cabin_step(&c, 0.0, 0.0, 0) && fp_pax(c.seat) == 30 && !c.boarding);
        fp_cabin_init(&c); c.want[2] = fp_first_seats(30); c.hold_want[0] = 600.0; c.boarding = 1;
        fp_cabin_step(&c, 50.0, 5.0, 1u | FP_NO_CARGO); CHECK(fp_pax(c.seat) == 10 && c.hold[0] == 0.0 && c.boarding);
        fp_cabin_step(&c, 50.0, 5.0, 1u | FP_NO_PAX); CHECK(fp_pax(c.seat) == 10 && c.hold[0] == 600.0 && c.boarding);
    }
}
int main(void)
{
    test_small();
    test_numbers();
    test_who_moves();
    test_departure();
    test_arrival();
    test_stop();
    test_must_stop();
    test_ways();
    test_by_hand();
    test_ready_at();
    test_list();
    test_time();
    test_games();
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("turnaround: numbers, order, waits, stops, the pilot's own presses, times, vehicles' ways and random games passed\n");
    return 0;
}
