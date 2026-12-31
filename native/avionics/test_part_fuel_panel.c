/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_fuel_panel.h: pumps, valves, the pilot's transfers and the jettison of the FUEL panel. */
#include "a380x_fuel_panel.h"
#include <stdio.h>

static int checks;
#define CHECK(x) do { ++checks; if (!(x)) { printf("test_part_fuel_panel.c:%d: %s\n", __LINE__, #x); return 1; } } while (0)
#define NEAR(a, b, by) (fabs((a) - (b)) <= (by))
enum { FEED1_MAIN, FEED1_STBY, OUTR_L = 8, MID_L_FWD, MID_L_AFT, INR_L_FWD, INR_L_AFT, OUTR_R, MID_R_FWD, MID_R_AFT, INR_R_FWD, INR_R_AFT, TRIM_L, TRIM_R };

static A380XFuelIn cruise(void)
{
    static const double kg[A380X_FUEL_TANKS] = {7000, 21000, 25000, 35000, 22000, 22000, 35000, 25000, 21000, 7000, 15000};
    A380XFuelIn in;
    memset(&in, 0, sizeof(in));
    memcpy(in.tank_kg, kg, sizeof(kg));
    memset(in.ac, 1, sizeof(in.ac)); memset(in.master, 1, sizeof(in.master)); memset(in.pump_pb, 1, sizeof(in.pump_pb));
    in.dt = 0.1;
    for (int i = 0; i < 4; ++i) in.burn_kgs[i] = 0.9;
    return in;
}
/* Runs the tanks as X-Plane would: the engines burn from their feed tanks, the panel's flows are applied. */
static double fly(A380XFuelPanel *s, A380XFuelIn *in, double seconds)
{
    double t, sum = 0.0;
    int i;
    for (t = 0.0; t < seconds - 1e-9; t += in->dt) {
        a380x_fuel_panel_update(s, in);
        for (i = 0; i < 4; ++i) in->tank_kg[a380x_fuel_feed[i]] -= in->burn_kgs[i] * in->dt;
        for (i = 0; i < A380X_FUEL_TANKS; ++i) in->tank_kg[i] += s->flow_kgs[i] * in->dt;
    }
    for (i = 0; i < A380X_FUEL_TANKS; ++i) sum += in->tank_kg[i];
    return sum;
}
static double total(const A380XFuelIn *in) { double t = 0.0; for (int i = 0; i < A380X_FUEL_TANKS; ++i) t += in->tank_kg[i]; return t; }
static int transfer_pumps(const A380XFuelPanel *s) { int n = 0; for (int p = 8; p < A380X_FUEL_PUMPS; ++p) n += s->running[p]; return n; }

static int pumps_and_valves(void)
{
    A380XFuelIn in = cruise();
    A380XFuelPanel s;
    int v, i;
    memset(&s, 0, sizeof(s));
    a380x_fuel_panel_update(&s, &in);
    for (v = 1; v < A380X_FUEL_VALVES; ++v) CHECK(s.valve[v] == (v <= 4 ? 1.0 : 0.0));      /* a loaded flight starts with the valves where they belong */
    for (i = 0; i < 4; ++i) CHECK(s.running[2 * i] && !s.running[2 * i + 1]);
    CHECK(transfer_pumps(&s) == 0 && !s.jettison && !s.outer_xfr && !s.fwd_xfr);
    in.pump_pb[FEED1_MAIN] = 0; a380x_fuel_panel_update(&s, &in); CHECK(!s.running[0] && s.running[1]);     /* standby takes over */
    in.pump_pb[FEED1_STBY] = 0; a380x_fuel_panel_update(&s, &in); CHECK(!s.running[0] && !s.running[1]);
    in = cruise(); in.pump_fail[2] = 1; a380x_fuel_panel_update(&s, &in); CHECK(!s.running[2] && s.running[3]);
    in = cruise(); memset(in.ac, 0, sizeof(in.ac)); a380x_fuel_panel_update(&s, &in); for (i = 0; i < 8; ++i) CHECK(!s.running[i]);
    in.ac[4] = 1; a380x_fuel_panel_update(&s, &in); CHECK(s.running[0] && s.running[7] && !s.running[6] && !s.running[2]);     /* AC 4: feed 1 main, feed 4 standby */
    in = cruise(); in.xfeed_pb[1] = 1;
    fly(&s, &in, 1.0); CHECK(s.valve[47] > 0.2 && s.valve[47] < 0.5 && s.valve[46] == 0.0);
    fly(&s, &in, 3.0); CHECK(s.valve[47] == 1.0);
    in.xfeed_pb[1] = 0; fly(&s, &in, 3.2); CHECK(s.valve[47] == 0.0);
    in.fire_pb[2] = 1; in.master[3] = 0; fly(&s, &in, 3.2); CHECK(s.valve[3] == 0.0 && s.valve[4] == 0.0 && s.valve[1] == 1.0);
    in.apu_master = 1; fly(&s, &in, 3.2); CHECK(s.valve[50] == 1.0 && s.valve[51] == 1.0);
    in.apu_fire_pb = 1; fly(&s, &in, 3.2); CHECK(s.valve[50] == 0.0 && s.valve[51] == 0.0);
    return 0;
}

static int transfers(void)
{
    A380XFuelIn in = cruise();
    A380XFuelPanel s;
    double before, after;
    int n;
    memset(&s, 0, sizeof(s));
    /* nobody transfers: engines burn, feed tanks fall, no transfer is drawn */
    fly(&s, &in, 20.0); CHECK(transfer_pumps(&s) == 0);
    /* X-Plane or FlyByWire move fuel from the inner tanks: their pumps and valves are drawn */
    for (n = 0; n < 200; ++n) {

        a380x_fuel_panel_update(&s, &in);
        in.tank_kg[A380X_FT_INR_L] -= 1.8 * in.dt; in.tank_kg[A380X_FT_INR_R] -= 1.8 * in.dt;
    }
    CHECK(s.running[INR_L_FWD] && !s.running[INR_L_AFT] && s.running[INR_R_FWD] && transfer_pumps(&s) == 2);
    CHECK(s.valve[11] == 1.0 && s.valve[12] == 1.0 && s.valve[13] == 1.0 && s.valve[16] == 1.0 && s.valve[5] == 0.0);
    CHECK(s.flow_kgs[A380X_FT_INR_L] == 0.0 && !s.outer_xfr);      /* shown, not moved a second time */
    in.pump_pb[INR_L_FWD] = 0; a380x_fuel_panel_update(&s, &in); CHECK(!s.running[INR_L_FWD] && s.running[INR_L_AFT]);
    in = cruise(); memset(&s, 0, sizeof(s)); fly(&s, &in, 6.0);
    in.tank_kg[A380X_FT_INR_L] += 9000.0; in.tank_kg[A380X_FT_OUTR_L] -= 3000.0; in.tank_kg[A380X_FT_FEED1] += 1000.0;     /* loaded, not pumped */
    fly(&s, &in, 2.5); CHECK(transfer_pumps(&s) == 0);

    /* INR TK XFR MAN: both inner tanks fill the feed tanks; nothing is lost and nothing runs over */
    in = cruise(); memset(&s, 0, sizeof(s)); in.man_pb[2] = 1;
    before = total(&in); after = fly(&s, &in, 60.0);
    CHECK(NEAR(after, before - 60.0 * 3.6, 2.0) && in.tank_kg[A380X_FT_INR_L] < 34900.0 && in.tank_kg[A380X_FT_FEED1] > 21000.0);
    CHECK(s.running[INR_L_FWD] && s.running[INR_L_AFT] && s.running[INR_R_FWD] && s.valve[11] == 1.0 && s.valve[13] == 1.0 && !s.outer_xfr);
    fly(&s, &in, 1200.0);
    for (n = 0; n < 4; ++n) CHECK(in.tank_kg[a380x_fuel_feed[n]] <= (n == 0 || n == 3 ? A380X_FUEL_FEED14_KG : A380X_FUEL_FEED23_KG) + 0.5);
    in.pump_pb[INR_L_FWD] = in.pump_pb[INR_L_AFT] = 0; fly(&s, &in, 1.0); CHECK(s.flow_kgs[A380X_FT_INR_L] == 0.0 && s.flow_kgs[A380X_FT_INR_R] < 0.0 && s.hold[A380X_FT_INR_L]);
    /* OUTR and TRIM in MAN, with their memos */
    in = cruise(); memset(&s, 0, sizeof(s)); in.man_pb[0] = in.man_pb[3] = 1; fly(&s, &in, 5.0);
    CHECK(s.outer_xfr && s.fwd_xfr && s.valve[5] == 1.0 && s.valve[23] == 1.0 && s.valve[45] == 1.0 && s.flow_kgs[A380X_FT_TRIM] < -1.0);
    memset(in.ac, 0, sizeof(in.ac)); fly(&s, &in, 1.0); CHECK(!s.outer_xfr && !s.fwd_xfr && s.flow_kgs[A380X_FT_TRIM] == 0.0);     /* no power, no pump */
    /* an empty tank gives nothing */
    in = cruise(); memset(&s, 0, sizeof(s)); in.man_pb[3] = 1; in.tank_kg[A380X_FT_TRIM] = 100.0; before = total(&in); after = fly(&s, &in, 200.0);
    CHECK(in.tank_kg[A380X_FT_TRIM] >= 0.0 && in.tank_kg[A380X_FT_TRIM] <= 20.5 && NEAR(after, before - 200.0 * 3.6, 2.0));

    /* EMER OUTR TK XFR works without power, by gravity, into the tank beside it */
    in = cruise(); memset(&s, 0, sizeof(s)); memset(in.ac, 0, sizeof(in.ac)); in.emer_pb = 1; before = total(&in);
    fly(&s, &in, 1.0); in.emer_pb = 1; after = fly(&s, &in, 59.0);
    CHECK(s.valve[52] == 1.0 && s.valve[53] == 1.0 && s.outer_xfr && in.tank_kg[A380X_FT_OUTR_L] < 6900.0 && NEAR(after, before - 60.0 * 3.6, 2.0));
    CHECK(in.tank_kg[A380X_FT_FEED1] > in.tank_kg[A380X_FT_FEED2] - 1000.0 && transfer_pumps(&s) == 0);
    return 0;
}

static int jettison(void)
{
    A380XFuelIn in = cruise();
    A380XFuelPanel s;
    double before, feed;
    memset(&s, 0, sizeof(s));
    in.jettison_pb = 1; in.on_ground = 1; fly(&s, &in, 5.0); CHECK(!s.jettison && s.valve[57] == 0.0);      /* never on the ground */
    in.on_ground = 0; fly(&s, &in, 3.5); CHECK(s.jettison && s.valve[57] == 1.0 && s.valve[58] == 1.0);
    before = total(&in); feed = in.tank_kg[A380X_FT_FEED1] + in.tank_kg[A380X_FT_FEED2] + in.tank_kg[A380X_FT_FEED3] + in.tank_kg[A380X_FT_FEED4];
    fly(&s, &in, 60.0);
    CHECK(NEAR(before - total(&in), 60.0 * (A380X_FUEL_JETTISON_KGS + 3.6), 5.0));                             /* 150 t in an hour */
    CHECK(NEAR(feed - in.tank_kg[A380X_FT_FEED1] - in.tank_kg[A380X_FT_FEED2] - in.tank_kg[A380X_FT_FEED3] - in.tank_kg[A380X_FT_FEED4], 60.0 * 3.6, 1.0));
    in.pump_pb[INR_L_FWD] = in.pump_pb[INR_L_AFT] = 0; before = in.tank_kg[A380X_FT_INR_L]; fly(&s, &in, 10.0); CHECK(in.tank_kg[A380X_FT_INR_L] == before);
    fly(&s, &in, 6000.0); CHECK(in.tank_kg[A380X_FT_INR_R] >= 0.0 && in.tank_kg[A380X_FT_INR_R] < 21.0 && in.tank_kg[A380X_FT_FEED2] > 8000.0);
    in.jettison_pb = 0; fly(&s, &in, 3.2); CHECK(s.valve[57] == 0.0 && !s.jettison);
    return 0;
}

static int split(void)
{
    double xp[8] = {50000, 21000, 60000, 60000, 21000, 7000, 7100, 15000}, inner[2] = {0, 0}, main_kg[2] = {0, 0}, mid[2] = {0, 0}, kg[A380X_FUEL_TANKS], sum = 0.0;
    unsigned char hold[A380X_FUEL_TANKS] = {0};
    int i;
    a380x_fuel_split(xp, inner, main_kg, mid, hold, 1, 1.0, kg);
    for (i = 0; i < A380X_FUEL_TANKS; ++i) sum += kg[i];
    CHECK(NEAR(sum, 241100.0, 0.01) && NEAR(kg[A380X_FT_FEED2], A380X_FUEL_FEED23_KG, 0.01) && kg[A380X_FT_MID_L] == 25000.0 && kg[A380X_FT_OUTR_R] == 7100.0);
    hold[A380X_FT_INR_L] = 1;                                     /* INR TK pumps off: the inner tank keeps, the feed tank empties */
    for (i = 0; i < 1000; ++i) { xp[2] -= 5.0; xp[3] -= 5.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 1.0, kg); }
    CHECK(NEAR(kg[A380X_FT_INR_L], 60000.0 - A380X_FUEL_FEED23_KG, 0.1) && NEAR(kg[A380X_FT_FEED2], A380X_FUEL_FEED23_KG - 5000.0, 0.1));
    CHECK(NEAR(kg[A380X_FT_FEED3], A380X_FUEL_FEED23_KG, 0.1) && NEAR(kg[A380X_FT_INR_R], 55000.0 - A380X_FUEL_FEED23_KG, 0.1));
    for (i = 0; i < 4500; ++i) { xp[2] -= 5.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 1.0, kg); }
    CHECK(NEAR(kg[A380X_FT_FEED2], 600.0, 0.1));                   /* what is left runs through by itself */
    hold[A380X_FT_INR_L] = 0;
    for (i = 0; i < 9000; ++i) a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 1.0, kg);
    CHECK(NEAR(kg[A380X_FT_FEED2], fmin(xp[2], A380X_FUEL_FEED23_KG), 0.1));      /* pumps on again: full */

    CHECK(kg[A380X_FT_MID_L] == 25000.0 && kg[A380X_FT_MID_R] == 25000.0 && !a380x_fuel_mid_held(hold, mid));
    hold[A380X_FT_MID_L] = 1;                                     /* L MID TK pumps off: everything comes out of the right one */
    for (i = 0; i < 1000; ++i) { xp[0] -= 10.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 1.0, kg); }
    CHECK(NEAR(kg[A380X_FT_MID_L], 25000.0, 0.01) && NEAR(kg[A380X_FT_MID_R], 15000.0, 0.01) && !a380x_fuel_mid_held(hold, mid));
    hold[A380X_FT_MID_L] = 0;                                     /* both on: both give, the difference stays */
    for (i = 0; i < 1000; ++i) { xp[0] -= 10.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 1.0, kg); }
    CHECK(NEAR(kg[A380X_FT_MID_L], 20000.0, 0.01) && NEAR(kg[A380X_FT_MID_R], 10000.0, 0.01));
    hold[A380X_FT_MID_L] = 1;
    for (i = 0; i < 1000; ++i) { xp[0] -= 10.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 1.0, kg); }
    CHECK(NEAR(kg[A380X_FT_MID_L], 20000.0, 0.01) && kg[A380X_FT_MID_R] < 0.01 && a380x_fuel_mid_held(hold, mid));      /* no more for X-Plane */
    hold[A380X_FT_MID_R] = 1; CHECK(a380x_fuel_mid_held(hold, mid));
    hold[A380X_FT_MID_L] = hold[A380X_FT_MID_R] = 0; CHECK(!a380x_fuel_mid_held(hold, mid));
    xp[0] = 44000.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 0.1, kg);                  /* loaded: both alike again */
    CHECK(kg[A380X_FT_MID_L] == 22000.0 && kg[A380X_FT_MID_R] == 22000.0);
    xp[0] = 0.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 0.1, kg); CHECK(kg[A380X_FT_MID_L] == 0.0 && kg[A380X_FT_MID_R] == 0.0);
    return 0;
}

/* X-Plane's tanks 2 and 3 lose fuel faster than an engine burns it: it was taken off or jettisoned, and comes out of the
 * inner tanks. The feed tanks stay full, or the ECAM would call them low. */
static int unloading(void)
{
    double xp[8] = {30000, 21000, 60000, 60000, 21000, 7000, 7000, 9000}, inner[2] = {0, 0}, main_kg[2] = {0, 0}, mid[2] = {0, 0}, kg[A380X_FUEL_TANKS];
    unsigned char hold[A380X_FUEL_TANKS] = {0};
    int i, off;
    for (off = 0; off < 2; ++off) {                               /* INR TK pumps on, then off */
        hold[A380X_FT_INR_L] = hold[A380X_FT_INR_R] = (unsigned char)off;
        xp[2] = xp[3] = 60000.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 1, 0.1, kg);
        xp[2] = 30000.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, off ? 0.1 : 0.0, kg);      /* at once, also while paused */
        CHECK(NEAR(kg[A380X_FT_FEED2], A380X_FUEL_FEED23_KG, 0.1) && NEAR(kg[A380X_FT_INR_L], 30000.0 - A380X_FUEL_FEED23_KG, 0.1));
        CHECK(NEAR(kg[A380X_FT_FEED3], A380X_FUEL_FEED23_KG, 0.1) && kg[A380X_FT_INR_R] > 36000.0);     /* the other side has nothing to do with it */
        xp[2] = 9000.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 0.1, kg); CHECK(NEAR(kg[A380X_FT_FEED2], 9000.0, 0.1) && kg[A380X_FT_INR_L] < 0.1);
        xp[2] = 60000.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 0.1, kg); CHECK(NEAR(kg[A380X_FT_FEED2], A380X_FUEL_FEED23_KG, 0.1));
        for (i = 0; i < 6000; ++i) {                              /* the tablet's fast defuelling: 53.5 kg/s out of each */
            xp[2] -= 5.35; xp[3] -= 5.35; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 0.1, kg);
            CHECK(NEAR(kg[A380X_FT_FEED2], A380X_FUEL_FEED23_KG, off ? 800.0 * 12.0 : 0.1) && NEAR(kg[A380X_FT_INR_L] + kg[A380X_FT_FEED2], xp[2], 0.01) && kg[A380X_FT_FEED3] > (off ? 13000.0 : 23000.0));
        }
    }
    hold[A380X_FT_INR_L] = hold[A380X_FT_INR_R] = 0;
    xp[2] = xp[3] = 60000.0; a380x_fuel_split(xp, inner, main_kg, mid, hold, 1, 0.1, kg);
    for (i = 0; i < 10000; ++i) { xp[2] -= 1.62 + 0.09; a380x_fuel_split(xp, inner, main_kg, mid, hold, 0, 0.1, kg); }      /* jettison and an engine */
    CHECK(NEAR(kg[A380X_FT_FEED2], A380X_FUEL_FEED23_KG, 0.1) && NEAR(kg[A380X_FT_INR_L], 60000.0 - 17100.0 - A380X_FUEL_FEED23_KG, 1.0));
    return 0;
}

/* A slow computer at 16 times the speed, or a picture that took seconds: no tank gives more than it has or runs over. */
static int long_steps(void)
{
    static const double step_s[] = {0.1, 1.6, 3.2, 8.0, 20.0, 60.0};
    int i, k, d, dump;
    for (d = 0; d < 6; ++d) for (dump = 0; dump < 2; ++dump) {
        A380XFuelPanel s;
        A380XFuelIn in = cruise();
        double was;
        memset(&s, 0, sizeof(s));
        memset(in.burn_kgs, 0, sizeof(in.burn_kgs)); memset(in.man_pb, 1, sizeof(in.man_pb));
        in.emer_pb = 1; in.jettison_pb = (unsigned char)dump; in.dt = step_s[d];
        in.tank_kg[A380X_FT_OUTR_L] = in.tank_kg[A380X_FT_OUTR_R] = in.tank_kg[A380X_FT_TRIM] = 150.0;
        was = total(&in);
        for (i = 0; i < 60; ++i) {
            double now = fly(&s, &in, in.dt);
            CHECK(dump ? now <= was + 0.01 : NEAR(now, was, 0.01));
            for (k = 0; k < A380X_FUEL_TANKS; ++k) CHECK(in.tank_kg[k] >= -0.01);
            for (k = 0; k < 4; ++k) CHECK(in.tank_kg[a380x_fuel_feed[k]] <= (k == 0 || k == 3 ? A380X_FUEL_FEED14_KG : A380X_FUEL_FEED23_KG) + 0.01);
        }
    }
    return 0;
}

int main(void)
{
    if (pumps_and_valves() || transfers() || jettison() || split() || unloading() || long_steps()) return 1;
    printf("fuel panel: pumps, valves, manual and emergency transfers, jettison, tank split, unloading, long steps, %d checks, 0 failed\n", checks);
    return 0;
}
