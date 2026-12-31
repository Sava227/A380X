/* SPDX-License-Identifier: GPL-3.0-or-later
 * The FUEL panel of the A380 without X-Plane calls: which pumps run, which valves are open and what the pilot's own
 * transfers move (docs/SWITCH_EFFECTS.md). Tanks, pumps and valves are numbered as in FlyByWire's fuel system
 * (flight_model.cfg), because its FUEL page asks for them by these numbers.
 *
 * Automatic transfers are X-Plane's or FlyByWire's work. They are not guessed here: a transfer is shown when a transfer
 * tank really loses fuel while a feed tank gets more than its engine leaves in it. */
#ifndef A380X_FUEL_PANEL_H
#define A380X_FUEL_PANEL_H
#include <math.h>
#include <string.h>

enum { A380X_FT_OUTR_L, A380X_FT_FEED1, A380X_FT_MID_L, A380X_FT_INR_L, A380X_FT_FEED2, A380X_FT_FEED3, A380X_FT_INR_R,
       A380X_FT_MID_R, A380X_FT_FEED4, A380X_FT_OUTR_R, A380X_FT_TRIM, A380X_FUEL_TANKS };
#define A380X_FUEL_PUMPS 20                       /* feed 1-4 main and standby, outer L, mid L, inner L, the same right, trim */
#define A380X_FUEL_VALVES 60                      /* index = FlyByWire's valve number */
#define A380X_FUEL_KG_PER_GAL 3.039075693483925   /* kg a US gallon, FlyByWire's fuel weight */
#define A380X_FUEL_FEED14_KG (7299.6 * A380X_FUEL_KG_PER_GAL)
#define A380X_FUEL_FEED23_KG (7753.2 * A380X_FUEL_KG_PER_GAL)
#define A380X_FUEL_PUMP_KGS 6.0                   /* what one transfer pump moves */
#define A380X_FUEL_GRAVITY_KGS 4.0                /* an outer tank through its emergency valve */
#define A380X_FUEL_JETTISON_KGS (150000.0 / 3600.0)

typedef struct {
    double dt;
    double tank_kg[A380X_FUEL_TANKS], burn_kgs[4];
    unsigned char ac[5];                          /* AC ESS, AC 1..4 */
    unsigned char on_ground, master[4], fire_pb[4], apu_master, apu_fire_pb;      /* fire_pb: 1 = released */
    unsigned char pump_pb[A380X_FUEL_PUMPS], pump_fail[A380X_FUEL_PUMPS], xfeed_pb[4];     /* pb: 1 = on */
    unsigned char man_pb[4], emer_pb, jettison_pb;                                /* OUTR MID INR TRIM: 1 = MAN; ARM and ACTIVE */
} A380XFuelIn;

typedef struct {
    double valve[A380X_FUEL_VALVES];              /* 0 closed .. 1 open */
    double flow_kgs[A380X_FUEL_TANKS];            /* what the pilot's transfers move now, + into the tank */
    double last_kg[A380X_FUEL_TANKS], rate_kgs[A380X_FUEL_TANKS], window_s;
    unsigned char running[A380X_FUEL_PUMPS], hold[A380X_FUEL_TANKS];     /* hold: every pump of the tank is switched off */
    unsigned char falling[A380X_FUEL_TANKS], filling[4], valid;
    unsigned char jettison, outer_xfr, fwd_xfr;   /* for the memos */
} A380XFuelPanel;

static const unsigned char a380x_fuel_pump_tank[A380X_FUEL_PUMPS] = {1, 1, 4, 4, 5, 5, 8, 8, 0, 2, 2, 3, 3, 9, 7, 7, 6, 6, 10, 10};
static const unsigned char a380x_fuel_pump_bus[A380X_FUEL_PUMPS] = {4, 2, 0, 3, 3, 0, 2, 4, 2, 3, 1, 4, 2, 2, 3, 1, 4, 2, 0, 2};
static const unsigned char a380x_fuel_feed[4] = {A380X_FT_FEED1, A380X_FT_FEED2, A380X_FT_FEED3, A380X_FT_FEED4};
/* CIRCUIT CONNECTION ON:<n> of every pump (0 on the FUEL page = switched off) */
static const unsigned char a380x_fuel_pump_circuit[A380X_FUEL_PUMPS] = {2, 3, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81};
/* Transfer valves into feed tank 1..4: from the outer tanks, from mid and inner tanks (forward and aft gallery), from the
 * trim tank. FlyByWire's own transfers open the same ones. */
static const unsigned char a380x_fuel_way[4][4] = {{5, 6, 7, 10}, {11, 12, 13, 16}, {27, 28, 29, 30}, {23, 24, 25, 26}};

static inline double a380x_fuel_travel(double v, int open, double step) { return open ? fmin(1.0, v + step) : fmax(0.0, v - step); }
static inline double a380x_fuel_room(const A380XFuelIn *in, int n)
{
    return fmax(0.0, (n == 0 || n == 3 ? A380X_FUEL_FEED14_KG : A380X_FUEL_FEED23_KG) - in->tank_kg[a380x_fuel_feed[n]]);
}

/* X-Plane has eight tanks, the A380 eleven: both mid tanks are one, and feed tanks 2 and 3 share theirs with the inner
 * tanks, whose pumps keep them full. With these pumps off the inner tank keeps what it has and the feed tank empties;
 * switched on again they fill it up. A loss faster than the pumps is no engine: that fuel was taken off the aircraft or
 * jettisoned, out of the inner tank. What leaves X-Plane's one mid tank comes out of the side whose pumps are on; what is
 * loaded goes into both alike. inner_kg, main_kg (X-Plane's tanks 2 and 3) and mid_kg are remembered from call to call. */
static inline void a380x_fuel_split(const double xp_kg[8], double inner_kg[2], double main_kg[2], double mid_kg[2],
                                    const unsigned char hold[A380X_FUEL_TANKS], int fresh, double dt, double tank_kg[A380X_FUEL_TANKS])
{
    double mid = fmax(0.0, xp_kg[0]), change = mid - mid_kg[0] - mid_kg[1];
    int k, both = hold[A380X_FT_MID_L] == hold[A380X_FT_MID_R];
    if (fresh || change > 1.0 || change < -60.0 * fmax(1.0, dt)) mid_kg[0] = 0.5 * mid;
    else mid_kg[0] = fmax(0.0, fmin(mid, mid_kg[0] + (both ? 0.5 * change : hold[A380X_FT_MID_L] ? 0.0 : change)));
    mid_kg[1] = mid - mid_kg[0];
    for (k = 0; k < 2; ++k) {
        double all = fmax(0.0, xp_kg[2 + k]), over = fmax(0.0, all - A380X_FUEL_FEED23_KG), gone = all - main_kg[k];
        double pumped = 2.0 * A380X_FUEL_PUMP_KGS * dt, kept = inner_kg[k] + fmin(0.0, gone + pumped);
        kept = hold[k ? A380X_FT_INR_R : A380X_FT_INR_L] ? fmin(kept, all - 600.0) : kept - pumped;
        inner_kg[k] = fresh || fabs(gone) > 60.0 * fmax(1.0, dt) ? over : fmax(over, fmin(kept, all));
        main_kg[k] = all;
        tank_kg[k ? A380X_FT_INR_R : A380X_FT_INR_L] = inner_kg[k];
        tank_kg[k ? A380X_FT_FEED3 : A380X_FT_FEED2] = all - inner_kg[k];
        tank_kg[k ? A380X_FT_MID_R : A380X_FT_MID_L] = mid_kg[k];
        tank_kg[k ? A380X_FT_FEED4 : A380X_FT_FEED1] = fmax(0.0, xp_kg[k ? 4 : 1]);
        tank_kg[k ? A380X_FT_OUTR_R : A380X_FT_OUTR_L] = fmax(0.0, xp_kg[5 + k]);
    }
    tank_kg[A380X_FT_TRIM] = fmax(0.0, xp_kg[7]);
}
static const unsigned char a380x_fuel_xp_tank[A380X_FUEL_TANKS] = {5, 1, 0, 2, 2, 3, 3, 0, 4, 6, 7};
/* X-Plane's one mid tank has to stay shut: the side with running pumps is empty, or neither has any. */
static inline int a380x_fuel_mid_held(const unsigned char hold[A380X_FUEL_TANKS], const double mid_kg[2])
{
    int l = hold[A380X_FT_MID_L], r = hold[A380X_FT_MID_R];
    return (l || r) && (l || mid_kg[0] < 1.0) && (r || mid_kg[1] < 1.0);
}

/* What each tank has done during the last seconds. A jump is fuel that was loaded, not pumped. */
static inline void a380x_fuel_rates(A380XFuelPanel *s, const A380XFuelIn *in)
{
    int t, n, jump = !s->valid;
    s->window_s += in->dt;
    if (s->valid && s->window_s < 2.0) return;
    for (t = 0; t < A380X_FUEL_TANKS; ++t) {
        s->rate_kgs[t] = s->window_s > 0.0 ? (in->tank_kg[t] - s->last_kg[t]) / s->window_s : 0.0;
        jump |= fabs(in->tank_kg[t] - s->last_kg[t]) > 60.0 * fmax(1.0, s->window_s);
        s->last_kg[t] = in->tank_kg[t];
    }
    for (t = 0; t < A380X_FUEL_TANKS; ++t) s->falling[t] = !jump && s->rate_kgs[t] < (s->falling[t] ? -0.05 : -0.15);
    for (n = 0; n < 4; ++n)
        s->filling[n] = !jump && s->rate_kgs[a380x_fuel_feed[n]] + in->burn_kgs[n] > (s->filling[n] ? 0.05 : 0.15);
    s->window_s = 0.0;
    s->valid = 1;
}

/* Runs a pump of tank t: the forward one of a pair when it can, else the aft one. Returns 0 none, 1 forward, 2 aft. */
static inline int a380x_fuel_run_one(A380XFuelPanel *s, const unsigned char *can, int t)
{
    int p, first = 1;
    for (p = 8; p < A380X_FUEL_PUMPS; ++p) {
        if (a380x_fuel_pump_tank[p] != t) continue;
        if (can[p]) { s->running[p] = 1; return first ? 1 : 2; }
        first = 0;
    }
    return 0;
}

static inline void a380x_fuel_panel_update(A380XFuelPanel *s, const A380XFuelIn *in)
{
    static const unsigned char group[4][2] = {{A380X_FT_OUTR_L, A380X_FT_OUTR_R}, {A380X_FT_MID_L, A380X_FT_MID_R},
                                              {A380X_FT_INR_L, A380X_FT_INR_R}, {A380X_FT_TRIM, A380X_FT_TRIM}};
    unsigned char can[A380X_FUEL_PUMPS], open[A380X_FUEL_VALVES], on[A380X_FUEL_TANKS];
    /* slower near the end, and in a long step never more than there is: three may empty a tank at once, five fill a feed tank */
    const double empty_s = fmax(5.0, 3.0 * in->dt), full_s = fmax(10.0, 5.0 * in->dt);
    int p, t, n, g, k, v, fresh = !s->valid;
    if (in->dt < 0.0) return;
    a380x_fuel_rates(s, in);
    memset(open, 0, sizeof(open)); memset(on, 0, sizeof(on));
    memset(s->running, 0, sizeof(s->running)); memset(s->flow_kgs, 0, sizeof(s->flow_kgs));
    s->outer_xfr = s->fwd_xfr = 0;
    for (p = 0; p < A380X_FUEL_PUMPS; ++p) {
        t = a380x_fuel_pump_tank[p];
        can[p] = in->pump_pb[p] && !in->pump_fail[p] && in->ac[a380x_fuel_pump_bus[p]] && in->tank_kg[t] > 20.0;
        on[t] |= in->pump_pb[p];
    }
    for (t = 0; t < A380X_FUEL_TANKS; ++t) s->hold[t] = !on[t];
    for (n = 0; n < 4; ++n) {                     /* the standby pump runs when the main pump does not */
        s->running[2 * n] = can[2 * n];
        s->running[2 * n + 1] = can[2 * n + 1] && !can[2 * n];
        open[1 + n] = in->master[n] && !in->fire_pb[n];
        open[46 + n] = in->xfeed_pb[n];
    }
    open[50] = open[51] = in->apu_master && !in->apu_fire_pb;
    open[52] = open[53] = in->emer_pb;
    s->jettison = in->jettison_pb && !in->on_ground;
    open[57] = open[58] = s->jettison;

    for (g = 0; g < 4; ++g) {                     /* the transfers that run by themselves, then those in MAN */
        double give[2] = {0.0, 0.0}, take[4] = {0.0, 0.0, 0.0, 0.0}, want = 0.0, get = 0.0, part;
        for (k = 0; k < (g == 3 ? 1 : 2); ++k) {
            int way;
            t = group[g][k];
            if (s->falling[t] && !s->jettison && (s->filling[0] || s->filling[1] || s->filling[2] || s->filling[3])) {
                way = a380x_fuel_run_one(s, can, t);
                if (g == 3) { s->running[18] = can[18]; s->running[19] = can[19]; }
                for (n = 0; n < 4 && way; ++n)
                    if (s->filling[n]) open[a380x_fuel_way[g == 0 ? 0 : g == 3 ? 3 : way == 2 ? 2 : 1][n]] = 1;
                if (g == 3 && way) open[45] = 1;
            }
            if (in->man_pb[g]) {
                for (p = 8; p < A380X_FUEL_PUMPS; ++p)
                    if (a380x_fuel_pump_tank[p] == t && can[p]) give[k] += A380X_FUEL_PUMP_KGS;
                give[k] = fmin(give[k], in->tank_kg[t] / empty_s);
                want += give[k];
            }
        }
        for (n = 0; n < 4 && want > 0.0; ++n) {   /* only into feed tanks with room; slower while they become full */
            take[n] = fmin(2.0 * A380X_FUEL_PUMP_KGS, a380x_fuel_room(in, n) / full_s);
            get += take[n];
        }
        part = want > 0.0 && get > 0.4 ? fmin(want, get) : 0.0;
        if (part <= 0.0) continue;
        for (k = 0; k < 2; ++k) {
            if (give[k] <= 0.0) continue;
            s->flow_kgs[group[g][k]] -= part * give[k] / want;
            for (p = 8; p < A380X_FUEL_PUMPS; ++p) if (a380x_fuel_pump_tank[p] == group[g][k] && can[p]) s->running[p] = 1;
        }
        for (n = 0; n < 4; ++n) {
            s->flow_kgs[a380x_fuel_feed[n]] += part * take[n] / get;
            if (take[n] > 0.1) open[a380x_fuel_way[g == 0 ? 0 : g == 3 ? 3 : 1][n]] = 1;
        }
        if (g == 0) s->outer_xfr = 1;
        if (g == 3) { s->fwd_xfr = 1; open[45] = 1; }
    }
    for (k = 0; k < 2; ++k) {                     /* emergency transfer: gravity, outer tank to the feed tank beside it */
        double q;
        t = k ? A380X_FT_OUTR_R : A380X_FT_OUTR_L;
        q = fmin(A380X_FUEL_GRAVITY_KGS * s->valve[52 + k], fmin(in->tank_kg[t] / empty_s, a380x_fuel_room(in, k ? 3 : 0) / full_s));
        if (q > 0.05) { s->flow_kgs[t] -= q; s->flow_kgs[k ? A380X_FT_FEED4 : A380X_FT_FEED1] += q; s->outer_xfr = 1; }
    }
    if (s->jettison) {                            /* every transfer pump that can, out at both wings; feed tanks stay full */
        double most[A380X_FUEL_TANKS], sum = 0.0, part;
        memset(most, 0, sizeof(most));
        for (p = 8; p < A380X_FUEL_PUMPS; ++p)
            if (can[p]) { s->running[p] = 1; most[a380x_fuel_pump_tank[p]] += 1.35 * A380X_FUEL_PUMP_KGS; }
        for (t = 0; t < A380X_FUEL_TANKS; ++t) { most[t] = fmin(most[t], in->tank_kg[t] / empty_s); sum += most[t]; }
        part = sum > 0.0 ? fmin(1.0, A380X_FUEL_JETTISON_KGS / sum) * s->valve[57] : 0.0;
        for (t = 0; t < A380X_FUEL_TANKS; ++t) s->flow_kgs[t] -= most[t] * part;
    }
    for (v = 1; v < A380X_FUEL_VALVES; ++v) {     /* the big valves need three seconds, the transfer valves one */
        double time_s = v <= 4 || (v >= 46 && v <= 58) ? 3.0 : 1.0;
        s->valve[v] = fresh ? open[v] : a380x_fuel_travel(s->valve[v], open[v], in->dt / time_s);
    }
}
#endif
