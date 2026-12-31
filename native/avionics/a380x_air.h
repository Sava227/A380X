/* SPDX-License-Identifier: GPL-3.0-or-later
 * Bleed air, packs, cabin and cargo temperatures and the manual cabin pressure of the A380, without X-Plane calls:
 * what the switches of the AIR, CABIN PRESS, CARGO AIR COND and VENT panels do (docs/SWITCH_EFFECTS.md).
 *
 * A small model of our own for computers on which FlyByWire's systems module does not run. Its behaviour follows what
 * that module was measured to do (valves in a second, hot air valves in four, temperatures in minutes); where it does
 * run, its values are the ones on the screens and nothing of this is shown (a380x/wasm/owns).
 * The bleed ducts are drawn on the BLEED page and joined here as they are there:
 *     ENG 2 --[L]-- ENG 1, APU, ground air --[C]-- ENG 4 --[R]-- ENG 3
 */
#ifndef A380X_AIR_H
#define A380X_AIR_H
#include <math.h>
#include <string.h>

enum { A380X_AIR_CKPT = 0, A380X_AIR_MAIN = 1, A380X_AIR_UPPER = 9, A380X_AIR_FWD = 16, A380X_AIR_BULK = 17,
       A380X_AIR_ZONES = 18 };                             /* cockpit, main deck 1-8, upper deck 1-7, two cargo holds */
enum { A380X_AIR_XB_L, A380X_AIR_XB_C, A380X_AIR_XB_R };   /* the three crossbleed valves */
enum { A380X_AIR_XBLEED_CLOSE, A380X_AIR_XBLEED_AUTO, A380X_AIR_XBLEED_OPEN };

typedef struct {
    double dt;                                    /* s of the simulation; 0 holds everything */
    unsigned char on_ground, ac, dc;              /* any main AC bus, any DC bus */
    double oat_c, tat_c, dp_psi;                  /* outside, as the skin feels it in flight, cabin above outside */
    double n3_pct[4];
    unsigned char running[4], starting[4], fire_pb[4], bleed_pb[4], bleed_fail[4];   /* fire_pb: 1 = released */
    unsigned char apu_avail, apu_fire_pb, apu_bleed_pb, apu_bleed_fail, ground_air;
    int xbleed, flow;                             /* selectors: CLOSE AUTO OPEN; MAN LO NORM HI */
    unsigned char pack_pb[2], pack_fail[2], hot_air_pb[2], hot_air_fail[2], ram_air_pb, ditching_pb, extract_pb;
    unsigned char cab_fans_pb, cab_fan_fail[4], isol_pb[2], isol_fail[2], cargo_fan_fail[2], heater_pb, heater_fail;
    double ckpt_knob, cabin_knob, fwd_knob, bulk_knob;   /* 0..1 over the drawn travel of each knob */
} A380XAirIn;

typedef struct {
    double prv[4], hpv[4], xbv[3], apu_valve;     /* valves, 0 closed .. 1 open */
    double pack_valve[2][2], hot_air[2], ram, isol[2], extract;
    double psi[4], precooler_c[4], flow[2][2];    /* flow: 0.5 = normal, as the BLEED page's scale */
    double pack_out_c[2], zone_c[A380X_AIR_ZONES];
    unsigned char sourced[4];                     /* the duct is fed by something */
    int valid, ags, tcs, vcs;                     /* discrete words, bit n = 1 << (n - 1) */
} A380XAir;

static inline double a380x_air_clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline double a380x_air_travel(double v, double to, double step) { return v < to ? fmin(to, v + step) : fmax(to, v - step); }
static inline double a380x_air_lag(double v, double to, double dt, double tau) { return to + (v - to) * exp(-dt / tau); }

/* ---- what the knobs ask for, as they are printed and drawn (the same scales as FlyByWire's knobs) */
static inline double a380x_air_ckpt_c(double k) { return 18.0 + 12.0 * a380x_air_clamp(k, 0.0, 1.0); }      /* COLD .. HOT */
static inline int a380x_air_purser(double k) { return k < 0.125 || k > 0.875; }                             /* PURS SEL at both ends */
static inline double a380x_air_cabin_c(double k) { return a380x_air_purser(k) ? 24.0 : 18.0 + 16.0 * (k - 0.125); }
static inline double a380x_air_fwd_c(double k) { return 5.0 + 20.0 * a380x_air_clamp(k, 0.0, 1.0); }        /* 5 15 25 over the whole travel */
static inline double a380x_air_bulk_c(double k) { return 5.0 + 20.0 * a380x_air_clamp(k / 0.857143, 0.0, 1.0); }   /* 25 is drawn at 6/7 */
static inline double a380x_air_selected_c(const A380XAirIn *in, int zone)
{
    return zone == A380X_AIR_CKPT ? a380x_air_ckpt_c(in->ckpt_knob) : zone == A380X_AIR_FWD ? a380x_air_fwd_c(in->fwd_knob)
         : zone == A380X_AIR_BULK ? a380x_air_bulk_c(in->bulk_knob) : a380x_air_cabin_c(in->cabin_knob);
}

/* Regulated engine bleed: at idle the HP stage gives less pressure and cooler air than the IP stage does later. */
static inline double a380x_air_engine_psi(double n3) { return a380x_air_clamp(33.0 + (n3 - 58.0) * 0.5, 15.0, 40.0); }
static inline double a380x_air_engine_c(double n3) { return a380x_air_clamp(141.0 + (n3 - 58.0) * 3.6, 120.0, 200.0); }

static inline void a380x_air_bleed(A380XAir *s, const A380XAirIn *in)
{
    static const int chain[4] = {1, 0, 3, 2};     /* ducts by engine index along the crossbleed line */
    double dt = in->dt, own_psi[4], want_psi[4];
    int i, k, p, q, any_start = 0, need = 0;
    int apu = in->apu_bleed_pb && in->apu_avail && !in->apu_fire_pb && !in->apu_bleed_fail && in->dc;
    s->apu_valve = a380x_air_travel(s->apu_valve, apu, dt);
    for (i = 0; i < 4; ++i) {
        int can = in->running[i] && in->bleed_pb[i] && !in->fire_pb[i] && !in->bleed_fail[i];
        int open = can && s->apu_valve < 0.5;     /* the engines' valves close while the APU supplies */
        any_start |= in->starting[i];
        need |= in->running[i] && !can && !in->fire_pb[i];
        s->prv[i] = a380x_air_travel(s->prv[i], open, dt);
        s->hpv[i] = a380x_air_travel(s->hpv[i], open && in->n3_pct[i] < (s->hpv[i] > 0.5 ? 81.0 : 79.0), dt);
        own_psi[i] = s->prv[i] > 0.5 ? a380x_air_engine_psi(in->n3_pct[i]) : 0.0;
    }
    if (in->dc) {                                 /* without power the crossbleed valves stay where they are */
        int automatic = apu || in->ground_air || any_start || need;
        for (k = 0; k < 3; ++k) {                 /* the valves beside a duct with a released FIRE pushbutton stay closed */
            int fire = in->fire_pb[chain[k]] || in->fire_pb[chain[k + 1]];
            int open = in->xbleed == A380X_AIR_XBLEED_OPEN || (in->xbleed == A380X_AIR_XBLEED_AUTO && automatic && !fire);
            s->xbv[k] = a380x_air_travel(s->xbv[k], open, dt);
        }
    }
    for (p = 0; p < 4; ++p) {                     /* what each duct gets through the open valves */
        double best = own_psi[chain[p]];
        for (q = 0; q < 4; ++q) {
            int lo = p < q ? p : q, hi = p < q ? q : p, joined = p != q || p == 1, v;
            double from = own_psi[chain[q]] - 4.0;    /* what comes from another engine arrives a little lower */
            for (v = lo; v < hi; ++v) joined &= s->xbv[v] > 0.5;
            if (!joined) continue;
            if (q == 1 && (s->apu_valve > 0.5 || in->ground_air)) from = fmax(from, 36.0);
            if (p != q || q == 1) best = fmax(best, from);
        }
        want_psi[chain[p]] = best > 5.0 ? best : 0.0;
    }
    for (i = 0; i < 4; ++i) {
        double target;
        s->sourced[i] = want_psi[i] > 0.0;
        /* an unfed duct empties through an open pack valve in seconds, otherwise it leaks down */
        s->psi[i] = a380x_air_lag(s->psi[i], want_psi[i], dt, s->sourced[i] ? 1.5 : s->pack_valve[i / 2][i % 2] > 0.1 ? 3.0 : 40.0);
        target = s->prv[i] > 0.5 ? a380x_air_engine_c(in->n3_pct[i]) : !s->sourced[i] ? in->oat_c
               : s->apu_valve > 0.5 || in->ground_air ? 155.0 : 180.0;
        s->precooler_c[i] = a380x_air_lag(s->precooler_c[i], target, dt, s->sourced[i] ? 25.0 : 170.0);
    }
}

static inline void a380x_air_packs(A380XAir *s, const A380XAirIn *in)
{
    static const double selected[4] = {0.5, 0.4, 0.5, 0.6};   /* MAN (normal), LO, NORM, HI */
    double dt = in->dt, base = selected[in->flow < 0 || in->flow > 3 ? 2 : in->flow];
    int k, v, any_start = in->starting[0] || in->starting[1] || in->starting[2] || in->starting[3], runs[2];
    if (s->apu_valve > 0.5) base = 0.6;           /* the APU supplies high flow */
    for (k = 0; k < 2; ++k) {
        /* closed for an engine start: the air is the starter's */
        int command = in->pack_pb[k] && !in->pack_fail[k] && !in->ditching_pb && !any_start && in->dc;
        for (v = 0; v < 2; ++v) s->pack_valve[k][v] = a380x_air_travel(s->pack_valve[k][v], command && s->sourced[2 * k + v], dt);
        runs[k] = s->pack_valve[k][0] > 0.5 || s->pack_valve[k][1] > 0.5;
    }
    for (k = 0; k < 2; ++k)
        for (v = 0; v < 2; ++v) {                 /* what is left takes over some of what is missing */
            double f = base * (runs[!k] ? 1.0 : 1.26) * (s->pack_valve[k][!v] > 0.5 ? 1.0 : 1.52);
            f = s->pack_valve[k][v] > 0.5 ? fmin(f, 0.8) * fmin(1.0, s->psi[2 * k + v] / 25.0) : 0.0;
            s->flow[k][v] = a380x_air_lag(s->flow[k][v], f, dt, 1.5);
        }
    for (k = 0; k < 2; ++k)
        s->hot_air[k] = a380x_air_travel(s->hot_air[k], in->hot_air_pb[k] && !in->hot_air_fail[k] && !in->ditching_pb && in->dc &&
                                         (runs[0] || runs[1]), dt / 4.0);
    s->ram = a380x_air_travel(s->ram, in->ram_air_pb && !in->ditching_pb, dt / 2.0);
    s->extract = a380x_air_travel(s->extract, in->extract_pb && !in->ditching_pb, dt / 2.0);
    for (k = 0; k < 2; ++k)
        s->isol[k] = a380x_air_travel(s->isol[k], in->isol_pb[k] && !in->isol_fail[k] && !in->ditching_pb && in->ac, dt / 2.0);
}

/* Each zone is one lump of air and furniture: supply air on one side, the fuselage on the other. The controller asks for
 * the supply temperature that holds the selection, and for more while it is not reached. The packs give the coldest air
 * that anybody asks for (mixed with cabin air), hot air warms it zone by zone; without hot air everybody gets that. */
#define A380X_AIR_TAU_SUPPLY_S 400.0
#define A380X_AIR_TAU_WALL_S 3000.0
#define A380X_AIR_GAIN_C 6.0                      /* people and equipment warm the air that passes them */
#define A380X_AIR_STILL_C 8.0                     /* a closed cabin without air ends this much above the skin */

static inline void a380x_air_temperatures(A380XAir *s, const A380XAirIn *in)
{
    double g[A380X_AIR_ZONES], w[A380X_AIR_ZONES], wall[A380X_AIR_ZONES], gain[A380X_AIR_ZONES], ask[A380X_AIR_ZONES];
    double dt = in->dt, skin = in->on_ground ? in->oat_c : in->tat_c, coldest = 60.0, mixed, trim, main_c = 0.0, moving;
    double total = s->flow[0][0] + s->flow[0][1] + s->flow[1][0] + s->flow[1][1];
    int z, k, running = total > 0.1, open_air = !running && s->ram > 0.5 && !in->on_ground && in->dp_psi < 1.0;
    if (!isfinite(skin)) skin = isfinite(in->oat_c) ? in->oat_c : 15.0;
    if (!s->valid) {                              /* a warm aircraft is where the knobs say, a cold one is as the weather */
        int warm = in->running[0] || in->running[1] || in->running[2] || in->running[3];
        for (z = 0; z < A380X_AIR_ZONES; ++z) s->zone_c[z] = warm ? a380x_air_selected_c(in, z) : skin;
        for (k = 0; k < 2; ++k) s->pack_out_c[k] = warm ? 10.0 : skin;
        s->valid = 1;
    }
    moving = open_air ? 0.6 : running ? a380x_air_clamp(total / 2.0, 0.0, 1.5) : 0.0;
    if (!in->cab_fans_pb) moving *= 0.75;         /* no recirculation: the air moves less */
    trim = fmax(s->hot_air[0], s->hot_air[1]);    /* either hot air valve serves the whole aircraft */
    for (z = A380X_AIR_MAIN; z < A380X_AIR_FWD; ++z) main_c += s->zone_c[z] / (A380X_AIR_FWD - A380X_AIR_MAIN);
    for (z = 0; z < A380X_AIR_ZONES; ++z) {
        double sel = a380x_air_selected_c(in, z), swift = z == A380X_AIR_CKPT ? 1.4 : 0.85 + 0.05 * (z * 5 % 7);
        g[z] = moving * swift / A380X_AIR_TAU_SUPPLY_S;      /* the small cockpit is quick, the other zones differ a little */
        w[z] = swift / A380X_AIR_TAU_WALL_S;
        wall[z] = skin + A380X_AIR_STILL_C;
        gain[z] = A380X_AIR_GAIN_C;
        if (z >= A380X_AIR_FWD) {                 /* the holds lie between the cabin and the skin; closed valves or a dead fan: no air */
            k = z - A380X_AIR_FWD;
            g[z] = s->isol[k] < 0.5 || in->cargo_fan_fail[k] ? 0.0 : k ? (moving > 0.1 ? 1.0 : 0.3) / 240.0 : 0.8 * moving / A380X_AIR_TAU_SUPPLY_S;
            w[z] = 1.0 / 900.0;
            wall[z] = 0.5 * (skin + main_c);
            gain[z] = k ? 0.0 : 2.0;
        }
        ask[z] = g[z] > 0.0 ? sel - gain[z] + (sel - wall[z]) * w[z] / g[z] + 4.0 * (sel - s->zone_c[z]) : 60.0;
        if (z != A380X_AIR_BULK) coldest = fmin(coldest, ask[z]);
    }
    mixed = a380x_air_clamp(coldest, 9.0, 24.0);
    for (k = 0; k < 2; ++k) {
        int flows = s->flow[k][0] + s->flow[k][1] > 0.1;
        double out = flows ? a380x_air_clamp((mixed - 0.4 * 21.0) / 0.6, 2.0, 25.0) : 0.5 * (skin + main_c);
        s->pack_out_c[k] = a380x_air_lag(s->pack_out_c[k], out, dt, flows ? 30.0 : 400.0);
    }
    for (z = 0; z < A380X_AIR_ZONES; ++z) {
        double lo = mixed, hi = mixed + (50.0 - mixed) * trim, supply;
        if (z == A380X_AIR_FWD) lo = fmin(mixed, fmin(s->pack_out_c[0], s->pack_out_c[1]));      /* pack air goes there unmixed */
        if (z == A380X_AIR_BULK) {                /* cabin air passes through; the heater can only warm it */
            lo = main_c - 3.0;
            hi = in->heater_pb && !in->heater_fail && in->ac ? fmax(60.0, lo) : lo;
        }
        supply = open_air && z != A380X_AIR_BULK ? in->tat_c : a380x_air_clamp(ask[z], lo, hi);
        s->zone_c[z] = a380x_air_lag(s->zone_c[z], (g[z] * (supply + gain[z]) + w[z] * wall[z]) / (g[z] + w[z]), dt, 1.0 / (g[z] + w[z]));
    }
}

#define A380X_AIR_BIT(n) (1 << ((n) - 1))
static inline void a380x_air_words(A380XAir *s, const A380XAirIn *in)
{
    int k, live = in->ac && !in->ditching_pb;
    s->ags = s->tcs = s->vcs = 0;
    for (k = 0; k < 2; ++k) {
        if (s->pack_valve[k][0] > 0.5 || s->pack_valve[k][1] > 0.5) s->ags |= A380X_AIR_BIT(13 + k);
        if (s->hot_air[k] > 0.5) s->tcs |= A380X_AIR_BIT(15 + k);
        if (in->hot_air_fail[k] && in->hot_air_pb[k]) s->tcs |= A380X_AIR_BIT(13 + k);      /* not where it was told to be */
        if (live && s->isol[k] > 0.5) s->vcs |= A380X_AIR_BIT(14 + 2 * k);
        if (live && s->isol[k] > 0.5 && !in->cargo_fan_fail[k]) s->vcs |= A380X_AIR_BIT(13 + 2 * k);
        if (live && in->isol_fail[k] && in->isol_pb[k]) s->vcs |= A380X_AIR_BIT(23 + k);
    }
    if (live && in->cab_fans_pb) s->vcs |= A380X_AIR_BIT(17);
    for (k = 0; k < 4; ++k) if (live && in->cab_fan_fail[k]) s->vcs |= A380X_AIR_BIT(18 + k);
    if (live && in->heater_fail) s->vcs |= A380X_AIR_BIT(22);
}

static inline void a380x_air_update(A380XAir *s, const A380XAirIn *in)
{
    if (!s->valid) {                              /* first look: the air is where a settled aircraft has it */
        A380XAirIn settle = *in;
        int i;
        memset(s, 0, sizeof(*s));
        for (i = 0; i < 4; ++i) s->precooler_c[i] = in->oat_c;
        settle.dt = 10.0;
        for (i = 0; i < 30; ++i) { a380x_air_bleed(s, &settle); a380x_air_packs(s, &settle); }
        a380x_air_words(s, &settle);
        settle.dt = 0.0;
        a380x_air_temperatures(s, &settle);
        settle.dt = 30.0;
        for (i = 0; i < 40 && s->ags; ++i) a380x_air_temperatures(s, &settle);
    }
    if (in->dt > 0.0) { a380x_air_bleed(s, in); a380x_air_packs(s, in); a380x_air_temperatures(s, in); }
    a380x_air_words(s, in);
}

/* ---------------------------------------------------------------- CABIN PRESS panel: MAN, the two TRGT knobs, EXTRACT
 * X-Plane keeps its automatic cabin whatever these switches say. While one of them is used the pages show this cabin
 * instead: it starts where the automatic one is, follows the targets, and goes back to it afterwards without a jump.
 * The knobs have no scale: a click changes the number on the CAB PRESS page, from where the cabin was when MAN was
 * selected. */
#define A380X_CABIN_DP_MAX_PSI 8.8
typedef struct {
    double alt_ft, vs_fpm;                        /* targets of ALT MAN and V/S MAN */
    double cabin_ft, cabin_fpm, valve, asked_fpm; /* the cabin, its outflow valves (0..1) and its ordered V/S while `manual` */
    unsigned char man_alt, man_vs, manual;
} A380XCabinPress;
typedef struct {
    double dt, aircraft_ft;                       /* pressure altitude */
    double auto_ft, auto_fpm;                     /* X-Plane's cabin */
    double shown_ft, shown_fpm;                   /* what the CAB PRESS page shows now: MAN begins there */
    unsigned char on_ground, man_alt, man_vs, extract, inflow, burst;     /* burst: a hole in the cabin, X-Plane's cabin counts */
    int alt_clicks, vs_clicks;                    /* + clockwise (INC, UP) */
} A380XCabinPressIn;

static inline double a380x_cabin_psi(double ft)
{
    return ft < 36089.0 ? 14.696 * pow(1.0 - 6.8756e-6 * ft, 5.2559) : 3.2829 * exp(-(ft - 36089.0) / 20806.0);
}
static inline double a380x_cabin_ft(double psi)
{
    return psi > 3.2829 ? (1.0 - pow(psi / 14.696, 1.0 / 5.2559)) / 6.8756e-6 : 36089.0 - 20806.0 * log(fmax(psi, 0.1) / 3.2829);
}

static inline void a380x_cabin_press_update(A380XCabinPress *s, const A380XCabinPressIn *in)
{
    double want, before, dp, lowest;
    int asked;
    if (in->man_alt && !s->man_alt && isfinite(in->shown_ft)) s->alt_ft = 100.0 * floor(in->shown_ft / 100.0 + 0.5);
    if (in->man_vs && !s->man_vs && isfinite(in->shown_fpm)) s->vs_fpm = 50.0 * floor(in->shown_fpm / 50.0 + 0.5);
    s->man_alt = in->man_alt; s->man_vs = in->man_vs;
    if (s->man_alt) s->alt_ft = a380x_air_clamp(s->alt_ft + 100.0 * in->alt_clicks, -2000.0, 14500.0);
    if (s->man_vs) s->vs_fpm = a380x_air_clamp(s->vs_fpm + 50.0 * in->vs_clicks, -1500.0, 2500.0);
    asked = s->man_alt || s->man_vs || in->extract;
    if (in->burst || !isfinite(in->auto_ft) || !isfinite(in->auto_fpm) || !isfinite(in->aircraft_ft)) { s->manual = 0; return; }
    if (!s->manual) {
        if (!asked) return;
        s->manual = 1; s->cabin_ft = in->auto_ft; s->cabin_fpm = in->auto_fpm; s->valve = 0.2;
    }
    if (!asked && (in->on_ground || fabs(in->auto_ft - s->cabin_ft) < 25.0)) { s->manual = 0; return; }
    if (in->dt <= 0.0) return;
    before = s->cabin_ft;
    dp = a380x_cabin_psi(s->cabin_ft) - a380x_cabin_psi(in->aircraft_ft);
    want = s->man_vs ? s->vs_fpm : s->man_alt ? a380x_air_clamp((s->alt_ft - s->cabin_ft) * 4.0, -500.0, 500.0)
         : in->auto_fpm + a380x_air_clamp((in->auto_ft - s->cabin_ft) * 6.0, -750.0, 750.0);
    s->asked_fpm = want;
    if (in->extract) want = 6400.0;                     /* a hole beside the outflow valves: nobody asked for that */
    if (!in->inflow) want = fmax(want, 60.0 * dp);      /* no pack: the cabin leaks out whatever the valves do */
    s->cabin_fpm = a380x_air_lag(s->cabin_fpm, want, in->dt, 2.0);
    s->cabin_ft += s->cabin_fpm * in->dt / 60.0;
    /* never above the aircraft, never more pressure than the relief valves hold; on the ground the valves are open */
    lowest = a380x_cabin_ft(fmin(15.7, a380x_cabin_psi(in->aircraft_ft) + A380X_CABIN_DP_MAX_PSI));
    s->cabin_ft = in->on_ground ? in->aircraft_ft : a380x_air_clamp(s->cabin_ft, fmin(lowest, in->aircraft_ft), in->aircraft_ft);
    if (fabs(s->cabin_ft - before) < 0.5 * fabs(s->cabin_fpm) * in->dt / 60.0) s->cabin_fpm = 0.0;
    /* the outflow valves: more open the faster the cabin climbs and the less pressure pushes the air out */
    want = in->on_ground ? 1.0 : in->extract ? 0.0 : dp < 0.1 ? 1.0
         : a380x_air_clamp((0.12 + s->cabin_fpm / 8000.0) * sqrt(8.0 / fmax(dp, 0.5)), 0.0, 1.0);
    s->valve = a380x_air_lag(s->valve, want, in->dt, 2.0);
}
#endif
