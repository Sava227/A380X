/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_air.h: what the switches of the AIR, CARGO AIR COND, VENT and CABIN PRESS panels do to ducts, packs, temperatures and cabin. */
#include "a380x_air.h"
#include <assert.h>
#include <stdio.h>

static int checks;
#define CHECK(x) do { ++checks; if (!(x)) { printf("test_part_air.c:%d: %s\n", __LINE__, #x); return 1; } } while (0)
#define NEAR(a, b, by) (fabs((a) - (b)) <= (by))

static A380XAirIn normal(void)                    /* 10,000 ft, engines at climb power, everything as it should be */
{
    A380XAirIn in;
    int i;
    memset(&in, 0, sizeof(in));
    in.ac = in.dc = 1; in.oat_c = -4.8; in.tat_c = 8.0; in.dp_psi = 4.0;
    for (i = 0; i < 4; ++i) { in.n3_pct[i] = 88.0; in.running[i] = in.bleed_pb[i] = 1; }
    in.xbleed = A380X_AIR_XBLEED_AUTO; in.flow = 2;
    in.pack_pb[0] = in.pack_pb[1] = in.hot_air_pb[0] = in.hot_air_pb[1] = in.isol_pb[0] = in.isol_pb[1] = 1;
    in.cab_fans_pb = in.heater_pb = 1;
    in.ckpt_knob = in.cabin_knob = in.fwd_knob = 0.5; in.bulk_knob = 3.0 / 7.0;
    return in;
}
static void run(A380XAir *s, A380XAirIn *in, double seconds, double dt)
{
    double t;
    in->dt = dt;
    for (t = 0.0; t < seconds - 1e-9; t += dt) a380x_air_update(s, in);
}
static A380XAir settled(A380XAirIn *in) { A380XAir s; memset(&s, 0, sizeof(s)); in->dt = 0.0; a380x_air_update(&s, in); return s; }

static int knobs(void)
{
    CHECK(a380x_air_ckpt_c(0.0) == 18.0 && a380x_air_ckpt_c(0.5) == 24.0 && a380x_air_ckpt_c(1.0) == 30.0 && a380x_air_ckpt_c(2.0) == 30.0);
    CHECK(a380x_air_cabin_c(0.0) == 24.0 && a380x_air_cabin_c(1.0) == 24.0);          /* PURS SEL */
    CHECK(a380x_air_cabin_c(0.125) == 18.0 && a380x_air_cabin_c(0.5) == 24.0 && a380x_air_cabin_c(0.875) == 30.0);
    CHECK(a380x_air_fwd_c(0.0) == 5.0 && a380x_air_fwd_c(0.5) == 15.0 && a380x_air_fwd_c(1.0) == 25.0);
    CHECK(a380x_air_bulk_c(0.0) == 5.0 && NEAR(a380x_air_bulk_c(3.0 / 7.0), 15.0, 1e-4) && NEAR(a380x_air_bulk_c(1.0), 25.0, 1e-9));
    return 0;
}

static int bleed(void)
{
    A380XAirIn in = normal();
    A380XAir s = settled(&in);
    int i;
    for (i = 0; i < 4; ++i) CHECK(s.prv[i] == 1.0 && s.hpv[i] == 0.0 && NEAR(s.psi[i], 40.0, 0.1) && NEAR(s.precooler_c[i], 200.0, 1.0) && s.sourced[i]);
    CHECK(s.xbv[0] == 0.0 && s.xbv[1] == 0.0 && s.xbv[2] == 0.0 && s.ags == (A380X_AIR_BIT(13) | A380X_AIR_BIT(14)));
    for (i = 0; i < 4; ++i) in.n3_pct[i] = 60.0;                  /* idle: the HP valves help */
    run(&s, &in, 60, 0.1); CHECK(s.hpv[0] == 1.0 && s.psi[0] < 36.0 && s.psi[0] > 30.0 && s.precooler_c[0] < 175.0);
    for (i = 0; i < 4; ++i) in.n3_pct[i] = 88.0;
    run(&s, &in, 90, 0.1); CHECK(s.hpv[0] == 0.0);

    in.bleed_pb[0] = 0;                                          /* ENG 1 BLEED off, AUTO: the others supply its duct */
    run(&s, &in, 0.5, 0.1); CHECK(s.prv[0] > 0.0 && s.prv[0] < 1.0);     /* a valve needs its time */
    run(&s, &in, 10, 0.1); CHECK(s.prv[0] == 0.0 && s.xbv[0] == 1.0 && s.xbv[1] == 1.0 && s.xbv[2] == 1.0 && NEAR(s.psi[0], 36.0, 0.5));
    CHECK(s.pack_valve[0][0] == 1.0);
    in.xbleed = A380X_AIR_XBLEED_CLOSE;                          /* CLOSE: nobody does; the pack lives on its other valve */
    run(&s, &in, 60, 0.1); CHECK(s.xbv[0] == 0.0 && s.xbv[1] == 0.0 && s.psi[0] < 12.0 && NEAR(s.psi[1], 40.0, 0.5));
    CHECK(s.pack_valve[0][0] == 0.0 && s.pack_valve[0][1] == 1.0 && NEAR(s.flow[0][1], 0.76, 0.01) && s.flow[0][0] < 0.01);
    CHECK(s.precooler_c[0] < s.precooler_c[1] - 20.0);
    in = normal(); s = settled(&in); in.xbleed = A380X_AIR_XBLEED_OPEN;
    run(&s, &in, 2, 0.1); CHECK(s.xbv[0] == 1.0 && s.xbv[1] == 1.0 && s.xbv[2] == 1.0);
    in.dc = 0; in.xbleed = A380X_AIR_XBLEED_CLOSE;               /* no power: the valves stay */
    run(&s, &in, 5, 0.1); CHECK(s.xbv[0] == 1.0);

    in = normal(); s = settled(&in); in.fire_pb[0] = 1;          /* ENG 1 FIRE released */
    run(&s, &in, 30, 0.1); CHECK(s.prv[0] == 0.0 && s.xbv[0] == 0.0 && s.xbv[1] == 0.0 && s.xbv[2] == 0.0 && s.psi[0] < 30.0 && NEAR(s.psi[3], 40.0, 0.5));
    CHECK(s.pack_valve[0][0] == 0.0 && s.pack_valve[0][1] == 1.0);
    in.bleed_pb[2] = 0;                                          /* ENG 3 needs air: only from ENG 4, duct 1 stays alone */
    run(&s, &in, 10, 0.1); CHECK(s.xbv[0] == 0.0 && s.xbv[1] == 0.0 && s.xbv[2] == 1.0 && NEAR(s.psi[2], 36.0, 0.5) && s.psi[0] < 25.0);
    in = normal(); s = settled(&in); in.bleed_fail[2] = in.bleed_fail[3] = 1;    /* the failure of one side */
    run(&s, &in, 10, 0.1); CHECK(s.prv[2] == 0.0 && s.prv[3] == 0.0 && s.prv[0] == 1.0 && NEAR(s.psi[2], 36.0, 0.5));

    in = normal(); for (i = 0; i < 4; ++i) in.running[i] = 0;    /* on the ground with the APU */
    in.on_ground = 1; in.dp_psi = 0.0; in.oat_c = in.tat_c = 15.0; in.apu_avail = 1;
    s = settled(&in); CHECK(s.apu_valve == 0.0 && s.psi[0] < 1.0 && s.ags == 0);
    in.apu_bleed_pb = 1; run(&s, &in, 10, 0.1);
    CHECK(s.apu_valve == 1.0 && s.xbv[1] == 1.0 && NEAR(s.psi[0], 36.0, 0.5) && NEAR(s.psi[2], 36.0, 0.5) && s.ags != 0 && NEAR(s.flow[0][0], 0.6, 0.02));
    in.starting[1] = 1; run(&s, &in, 3, 0.1); CHECK(s.ags == 0 && s.apu_valve == 1.0);      /* the packs make way for a starter */
    in.starting[1] = 0; in.apu_fire_pb = 1; run(&s, &in, 3, 0.1); CHECK(s.apu_valve == 0.0);
    in.apu_fire_pb = 0; in.apu_bleed_pb = 0; in.ground_air = 1; run(&s, &in, 10, 0.1); CHECK(NEAR(s.psi[0], 36.0, 0.5) && s.ags != 0);
    return 0;
}

static int temperatures(void)
{
    A380XAirIn in = normal();
    A380XAir s = settled(&in);
    double was;
    int z;
    CHECK(NEAR(s.zone_c[A380X_AIR_CKPT], 24.0, 0.3) && NEAR(s.zone_c[A380X_AIR_FWD], 15.0, 1.0) && NEAR(s.zone_c[A380X_AIR_BULK], 20.0, 2.0));
    for (z = A380X_AIR_MAIN; z < A380X_AIR_FWD; ++z) CHECK(NEAR(s.zone_c[z], 24.0, 0.3));
    in.ckpt_knob = 1.0;                                          /* cockpit HOT: warmer after a minute, there after five, nobody else */
    run(&s, &in, 60, 0.1); CHECK(s.zone_c[0] > 25.5 && s.zone_c[0] < 29.9);
    run(&s, &in, 300, 0.1); CHECK(NEAR(s.zone_c[0], 30.0, 0.5) && NEAR(s.zone_c[1], 24.0, 0.5));
    in.ckpt_knob = 0.0; run(&s, &in, 60, 0.1); CHECK(s.zone_c[0] < 29.0);
    run(&s, &in, 900, 0.5); CHECK(NEAR(s.zone_c[0], 18.0, 0.6));
    in = normal(); s = settled(&in); in.cabin_knob = 0.3; in.fwd_knob = in.bulk_knob = 1.0;
    run(&s, &in, 1800, 0.5);
    CHECK(NEAR(s.zone_c[4], a380x_air_cabin_c(0.3), 0.5) && NEAR(s.zone_c[A380X_AIR_FWD], 25.0, 0.7) && NEAR(s.zone_c[A380X_AIR_BULK], 25.0, 0.7));

    in = normal(); s = settled(&in); in.pack_pb[0] = in.pack_pb[1] = 0;     /* no packs: the cabin cools slowly, and does not freeze at once */
    run(&s, &in, 600, 0.5); CHECK(s.ags == 0 && s.tcs == 0 && s.zone_c[1] < 23.5 && s.zone_c[1] > 20.0);
    was = s.zone_c[1]; run(&s, &in, 6000, 1.0); CHECK(s.zone_c[1] < was - 2.0 && s.zone_c[1] > in.tat_c);
    in.ram_air_pb = 1; in.dp_psi = 0.0;                          /* RAM AIR ventilates a cabin without pressure */
    was = s.zone_c[1]; run(&s, &in, 600, 0.5); CHECK(s.ram == 1.0 && s.zone_c[1] < was - 1.0 && s.zone_c[1] > in.tat_c);
    in = normal(); s = settled(&in); in.pack_pb[1] = 0; run(&s, &in, 600, 0.5);      /* one pack holds the temperature */
    CHECK(NEAR(s.zone_c[1], 24.0, 1.0) && s.ags == A380X_AIR_BIT(13) && NEAR(s.flow[0][0], 0.63, 0.01));

    in = normal(); s = settled(&in); in.hot_air_pb[0] = 0; run(&s, &in, 600, 0.5);   /* one hot air valve is enough */
    CHECK(s.tcs == A380X_AIR_BIT(16) && NEAR(s.zone_c[1], 24.0, 0.5));
    in.hot_air_pb[1] = 0; run(&s, &in, 900, 0.5); CHECK(s.tcs == 0 && s.zone_c[1] < 21.5 && s.zone_c[0] < 21.5);
    in.hot_air_pb[0] = in.hot_air_pb[1] = 1; in.hot_air_fail[0] = 1; run(&s, &in, 10, 0.1);
    CHECK(s.tcs == (A380X_AIR_BIT(16) | A380X_AIR_BIT(13)));      /* a failed valve is shown as one */

    in = normal(); s = settled(&in);
    CHECK(s.vcs == (A380X_AIR_BIT(13) | A380X_AIR_BIT(14) | A380X_AIR_BIT(15) | A380X_AIR_BIT(16) | A380X_AIR_BIT(17)));
    in.isol_pb[0] = 0; in.fwd_knob = 1.0; run(&s, &in, 1800, 0.5);        /* a shut hold does what the skin and the cabin make of it */
    CHECK(s.vcs == (A380X_AIR_BIT(15) | A380X_AIR_BIT(16) | A380X_AIR_BIT(17)) && s.zone_c[A380X_AIR_FWD] < 20.0);
    in.cab_fans_pb = 0; run(&s, &in, 1, 0.1); CHECK(!(s.vcs & A380X_AIR_BIT(17)));
    in = normal(); s = settled(&in); in.bulk_knob = 1.0; in.heater_pb = 0; run(&s, &in, 1800, 0.5); CHECK(s.zone_c[A380X_AIR_BULK] < 23.0);
    in.heater_fail = 1; in.cab_fan_fail[2] = 1; in.isol_fail[1] = 1; run(&s, &in, 5, 0.1);
    CHECK((s.vcs & A380X_AIR_BIT(22)) && (s.vcs & A380X_AIR_BIT(20)) && (s.vcs & A380X_AIR_BIT(24)) && !(s.vcs & A380X_AIR_BIT(16)));

    in = normal(); for (z = 0; z < 4; ++z) in.running[z] = 0;     /* parked in the sun: as warm as outside until the APU cools it */
    in.on_ground = 1; in.oat_c = in.tat_c = 38.0; in.dp_psi = 0.0; in.ac = in.dc = 0;
    s = settled(&in); CHECK(NEAR(s.zone_c[1], 38.0, 0.01) && s.vcs == 0);
    in.ac = in.dc = in.apu_avail = in.apu_bleed_pb = 1; run(&s, &in, 300, 0.1); CHECK(s.zone_c[1] < 28.0);
    run(&s, &in, 600, 0.5); CHECK(NEAR(s.zone_c[1], 24.0, 1.0) && s.pack_out_c[0] < 12.0);
    in = normal(); for (z = 0; z < 4; ++z) in.running[z] = 0;     /* a cold night */
    in.on_ground = 1; in.oat_c = in.tat_c = -15.0; in.dp_psi = 0.0; in.apu_avail = in.apu_bleed_pb = 1; in.ac = in.dc = 0;
    s = settled(&in); CHECK(NEAR(s.zone_c[1], -15.0, 0.01));
    in.ac = in.dc = 1; run(&s, &in, 900, 0.1); CHECK(s.zone_c[1] > 22.0);
    in.apu_bleed_pb = 0; run(&s, &in, 1800, 0.5); CHECK(s.zone_c[1] < 15.0);

    in = normal(); s = settled(&in); in.ditching_pb = 1; run(&s, &in, 5, 0.1);     /* DITCHING closes what is below the water line */
    CHECK(s.ags == 0 && s.vcs == 0 && s.tcs == 0 && s.isol[0] == 0.0 && s.ram == 0.0);
    in.ditching_pb = 0; in.extract_pb = 1; run(&s, &in, 3, 0.1); CHECK(s.extract == 1.0 && s.ags != 0);
    in = normal(); s = settled(&in); in.flow = 1; run(&s, &in, 10, 0.1); CHECK(NEAR(s.flow[0][0], 0.4, 0.01));
    in.flow = 3; run(&s, &in, 10, 0.1); CHECK(NEAR(s.flow[0][0], 0.6, 0.01));
    was = s.zone_c[0]; in.dt = 0.0; a380x_air_update(&s, &in); CHECK(s.zone_c[0] == was);      /* paused */
    return 0;
}

static int same_at_any_rate(void)                 /* a slow computer or time compression changes nothing the pilot could see */
{
    A380XAirIn a = normal(), b = normal();
    A380XAir s = settled(&a), r = settled(&b);
    int z;
    a.ckpt_knob = b.ckpt_knob = 1.0; a.hot_air_pb[0] = b.hot_air_pb[0] = 0; a.bleed_pb[2] = b.bleed_pb[2] = 0;
    run(&s, &a, 300, 0.1); run(&r, &b, 300, 2.0);
    for (z = 0; z < A380X_AIR_ZONES; ++z) CHECK(NEAR(s.zone_c[z], r.zone_c[z], 0.3));
    CHECK(s.ags == r.ags && s.tcs == r.tcs && s.vcs == r.vcs);
    return 0;
}

static A380XCabinPressIn cruise(double dt)
{
    A380XCabinPressIn in;
    memset(&in, 0, sizeof(in));
    in.dt = dt; in.aircraft_ft = 35000.0; in.auto_ft = in.shown_ft = 6300.0; in.inflow = 1;
    return in;
}
static void press(A380XCabinPress *s, A380XCabinPressIn *in, double seconds)
{
    double t;
    for (t = 0.0; t < seconds - 1e-9; t += in->dt) { a380x_cabin_press_update(s, in); in->alt_clicks = in->vs_clicks = 0; }
}
static int cabin(void)
{
    A380XCabinPressIn in = cruise(0.1);
    A380XCabinPress s;
    double ft;
    for (ft = -2000.0; ft < 45000.0; ft += 1500.0) CHECK(NEAR(a380x_cabin_ft(a380x_cabin_psi(ft)), ft, 1.0));
    memset(&s, 0, sizeof(s));
    press(&s, &in, 5); CHECK(!s.manual);                          /* AUTO: X-Plane's cabin */
    in.man_alt = 1; a380x_cabin_press_update(&s, &in); CHECK(s.manual && s.alt_ft == 6300.0 && NEAR(s.cabin_ft, 6300.0, 1.0));
    press(&s, &in, 30); CHECK(NEAR(s.cabin_ft, 6300.0, 5.0));     /* selecting MAN alone moves nothing */
    in.alt_clicks = 10; press(&s, &in, 60); CHECK(s.alt_ft == 7300.0 && NEAR(s.cabin_ft, 6780.0, 60.0) && NEAR(s.cabin_fpm, 500.0, 5.0));
    press(&s, &in, 240); CHECK(NEAR(s.cabin_ft, 7300.0, 20.0) && fabs(s.cabin_fpm) < 60.0);
    in.man_vs = 1; in.shown_fpm = 0.0; in.vs_clicks = 20; press(&s, &in, 60);      /* V/S MAN decides alone */
    CHECK(s.vs_fpm == 1000.0 && NEAR(s.cabin_fpm, 1000.0, 5.0) && s.cabin_ft > 8100.0);
    in.vs_clicks = 100; press(&s, &in, 1); CHECK(s.vs_fpm == 2500.0);
    in.vs_clicks = -200; press(&s, &in, 1); CHECK(s.vs_fpm == -1500.0);
    press(&s, &in, 1800); CHECK(a380x_cabin_psi(s.cabin_ft) - a380x_cabin_psi(35000.0) < A380X_CABIN_DP_MAX_PSI + 0.01 && s.cabin_fpm == 0.0);   /* the relief valves */
    in.man_alt = in.man_vs = 0; press(&s, &in, 5); CHECK(s.manual); /* back to AUTO: it goes there, it does not jump */
    ft = s.cabin_ft; press(&s, &in, 30); CHECK(s.cabin_ft > ft && s.cabin_ft < 6300.0 && fabs(s.cabin_fpm) < 800.0);
    press(&s, &in, 1200); CHECK(!s.manual);
    in.extract = 1; press(&s, &in, 60); CHECK(s.manual && s.cabin_ft > 10000.0 && s.cabin_fpm > 5000.0 && s.asked_fpm == -750.0);
    press(&s, &in, 1200); CHECK(NEAR(s.cabin_ft, 35000.0, 1.0));   /* all the pressure is gone, and no more */
    in.burst = 1; press(&s, &in, 1); CHECK(!s.manual);             /* a hole in the cabin is X-Plane's */
    memset(&s, 0, sizeof(s)); in = cruise(0.1); in.man_vs = 1; in.inflow = 0; press(&s, &in, 60); CHECK(s.cabin_fpm > 300.0);   /* nothing keeps the pressure without air */
    memset(&s, 0, sizeof(s)); in = cruise(0.1); in.man_vs = 1; in.on_ground = 1; in.aircraft_ft = 1200.0; press(&s, &in, 5); CHECK(NEAR(s.cabin_ft, 1200.0, 1.0));
    memset(&s, 0, sizeof(s)); in = cruise(0.1); in.man_alt = 1; in.on_ground = 1; in.aircraft_ft = 700.0; in.auto_ft = in.shown_ft = 80.0;   /* a day with low pressure */
    press(&s, &in, 5); CHECK(s.manual); in.man_alt = 0; press(&s, &in, 1); CHECK(!s.manual);     /* on the ground AUTO is there at once */
    in.extract = 1; press(&s, &in, 20); CHECK(s.manual && s.valve > 0.99 && s.cabin_ft == 700.0);   /* EXTRACT there: the outflow valves stay open */
    memset(&s, 0, sizeof(s)); in = cruise(0.1); in.auto_ft = NAN; in.man_alt = 1; press(&s, &in, 5); CHECK(!s.manual);
    return 0;
}

int main(void)
{
    if (knobs() || bleed() || temperatures() || same_at_any_rate() || cabin()) return 1;
    printf("air: bleed, packs, temperatures, words, manual cabin pressure, %d checks, 0 failed\n", checks);
    return 0;
}
