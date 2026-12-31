/* SPDX-License-Identifier: GPL-3.0-or-later
 * TCAS on the NDs and PFDs (a380x_tcas.h): modes, zones, windows, order, and poor data of traffic add-ons. */
#include "a380x_tcas.h"
#include <assert.h>
#include <stdio.h>

static const double own_lat = 50.0, own_lon = 8.0;

/* an aircraft nm away on the true bearing, feet above us */
static TcasAircraft at(double nm, double bearing, double feet, int threat)
{
    TcasAircraft a = {0};
    a.used = 1; a.threat = threat; a.speed_kt = 400.0; a.vs_fpm = 1.0; a.alt_ft = 30000.0 + feet;
    a.lat = own_lat + nm / 60.0 * cos(bearing * 0.0174532925199433);
    a.lon = own_lon + nm / 60.0 * sin(bearing * 0.0174532925199433) / cos(own_lat * 0.0174532925199433);
    return a;
}

static TcasIn cruise(void)
{
    TcasIn in = {0};
    in.level = 2; in.ra_valid = 1; in.ra_ft = 5000.0; in.lat = own_lat; in.lon = own_lon; in.alt_ft = 30000.0;
    return in;
}

/* one aircraft alone: its level on the ND, -1 = not drawn */
static int seen(const TcasIn *in, TcasAircraft a)
{
    TcasAircraft list[2] = {{0}, a};
    Tcas t = {0};
    tcas_modes(&t, in);
    tcas_traffic(&t, in, list, 2);
    assert(t.count <= 1);
    return t.count ? t.shown[0].level : -1;
}

static void test_modes(void)
{
    Tcas t = {0};
    TcasIn in = cruise();
    tcas_modes(&t, &in); assert(t.mode == 2 && !t.ta_only && !t.fault && !t.state);
    in.level = 1; tcas_modes(&t, &in); assert(t.mode == 1 && t.ta_only);
    in.level = 0; tcas_modes(&t, &in); assert(t.mode == 0 && !t.ta_only && !t.fault);
    in.level = 2; in.standby = 1; tcas_modes(&t, &in); assert(t.mode == 0);
    in.standby = 0; in.fault = 1; in.advisory = 2; tcas_modes(&t, &in); assert(t.mode == 0 && t.fault && t.state == 0);
    in.fault = 0; in.advisory = 0;
    /* a terrain warning comes first */
    in.terrain = 1; tcas_modes(&t, &in); assert(t.mode == 2 && t.ta_only);
    in.terrain = 0; tcas_modes(&t, &in); assert(!t.ta_only);
    /* the inhibition near the ground does not flicker */
    in.ra_ft = 950.0; tcas_modes(&t, &in); assert(!t.ta_only);
    in.ra_ft = 890.0; tcas_modes(&t, &in); assert(t.ta_only && t.mode == 2);
    in.ra_ft = 1050.0; tcas_modes(&t, &in); assert(t.ta_only);
    in.ra_ft = 1101.0; tcas_modes(&t, &in); assert(!t.ta_only);
    in.on_ground = 1; in.ra_ft = 0.0; tcas_modes(&t, &in); assert(t.ta_only);
    /* ECAM and ND say the same for every selection on MFD SURV, on the ground and in flight (survh_update's modes) */
    for (int k = 0; k < 24; ++k) {
        int level = k % 3, reporting = k / 3 % 2, automatic = k / 6 % 2;
        in = cruise(); in.level = level; in.standby = !automatic || !reporting; in.on_ground = k >= 12;
        tcas_modes(&t, &in);
        assert(t.mode == tcas_ecam_mode(!automatic ? 1 : in.on_ground ? 5 : !reporting ? 2 : level == 0 ? 3 : level == 1 ? 6 : 7, reporting, level));
    }
    assert(tcas_ecam_mode(0, 1, 2) == 0);                /* no power or no transponder */
    assert(tcas_ecam_mode(6, 1, 2) == 1);                /* TA ONLY set by another plugin */
}

static void test_zones(void)
{
    Tcas t = {0};
    TcasIn in = cruise();
    /* "climb" = red below, green above */
    in.advisory = 2; in.band[0] = -6000.0f; in.band[1] = 1500.0f; in.band[2] = 1500.0f; in.band[3] = 2000.0f;
    tcas_modes(&t, &in);
    assert(t.state == 2 && t.red_low == -6000.0 && t.red_high == 1500.0 && t.green_low == 1500.0 && t.green_high == 2000.0);
    /* never together with TA ONLY: not when chosen, not near the ground, not during a terrain warning */
    in.level = 1; tcas_modes(&t, &in); assert(t.state == 1 && t.red_low == 0.0 && t.red_high == 0.0);
    in.level = 2; in.ra_ft = 500.0; tcas_modes(&t, &in); assert(t.state == 1 && t.green_high == 0.0);
    in.ra_ft = 5000.0; in.terrain = 1; tcas_modes(&t, &in); assert(t.state == 1);
    in.terrain = 0;
    /* preventive: red only; beyond the scale */
    in.band[0] = in.band[1] = in.band[2] = in.band[3] = 0.0f; in.band[4] = 0.0f; in.band[5] = 9000.0f;
    tcas_modes(&t, &in); assert(t.red_low == 0.0 && t.red_high == 6000.0 && t.green_low == t.green_high);
    /* two red zones: the one at the needle */
    in.band[0] = -6000.0f; in.band[1] = -500.0f; in.band[4] = 500.0f; in.band[5] = 6000.0f;
    in.vs_fpm = 300.0; tcas_modes(&t, &in); assert(t.red_low == 500.0);
    in.vs_fpm = -900.0; tcas_modes(&t, &in); assert(t.red_high == -500.0);
    in.band[0] = NAN; tcas_modes(&t, &in); assert(t.red_low == 500.0);
    in.advisory = 0; tcas_modes(&t, &in); assert(t.state == 0 && t.red_high == 0.0);
}

static void test_windows(void)
{
    TcasIn in = cruise();
    TcasAircraft a;
    /* levels */
    assert(seen(&in, at(20, 0, 0, 0)) == 0 && seen(&in, at(5, 90, 1000, 0)) == 1 && seen(&in, at(5, 90, 1300, 0)) == 0 && seen(&in, at(7, 90, 0, 0)) == 0);
    assert(seen(&in, at(3, 200, -600, 4)) == 3 && seen(&in, at(3, 200, -600, 3)) == 3 && seen(&in, at(4, 10, 300, 2)) == 2 && seen(&in, at(12, 0, 0, -1)) == 0);
    /* 60 NM ahead, 30 to the sides, 20 behind; the heading turns it */
    assert(seen(&in, at(59, 0, 0, 0)) == 0 && seen(&in, at(61, 0, 0, 0)) == -1 && seen(&in, at(29, 90, 0, 0)) == 0 && seen(&in, at(31, 270, 0, 0)) == -1);
    assert(seen(&in, at(19, 180, 0, 0)) == 0 && seen(&in, at(21, 180, 0, 0)) == -1 && seen(&in, at(45, 45, 0, 0)) == -1);
    in.heading_deg = 180.0; assert(seen(&in, at(59, 180, 0, 0)) == 0 && seen(&in, at(21, 0, 0, 0)) == -1);
    in.heading_deg = 270.0; assert(seen(&in, at(59, 270, 0, 0)) == 0 && seen(&in, at(29, 180, 0, 0)) == 0 && seen(&in, at(31, 0, 0, 0)) == -1);
    in.heading_deg = 0.0;
    /* the date line */
    in.lon = 179.9; a = at(10, 0, 0, 0); a.lat = 50.0; a.lon = -179.9; assert(seen(&in, a) == 0);
    in.lon = own_lon;
    /* NORM, ABV, BLW */
    assert(seen(&in, at(20, 0, 2600, 0)) == 0 && seen(&in, at(20, 0, 2800, 0)) == -1 && seen(&in, at(20, 0, -2800, 0)) == -1);
    in.alt_select = 1; assert(seen(&in, at(20, 0, 9800, 0)) == 0 && seen(&in, at(20, 0, 9950, 0)) == -1 && seen(&in, at(20, 0, -2800, 0)) == -1);
    in.alt_select = 2; assert(seen(&in, at(20, 0, -9800, 0)) == 0 && seen(&in, at(20, 0, 2800, 0)) == -1);
    in.alt_select = 0;
    /* an advisory of X-Plane is drawn wherever it is */
    assert(seen(&in, at(40, 180, 5000, 2)) == 2 && seen(&in, at(40, 180, 5000, 4)) == 3);
    /* TA ONLY: X-Plane's RA is a TA; STBY and fault: nothing */
    in.level = 1; assert(seen(&in, at(3, 200, -600, 4)) == 2 && seen(&in, at(20, 0, 0, 0)) == 0);
    in.level = 2; in.terrain = 1; assert(seen(&in, at(3, 200, -600, 4)) == 2);
    in.terrain = 0; in.level = 0; assert(seen(&in, at(3, 200, -600, 4)) == -1);
    in.level = 2; in.fault = 1; assert(seen(&in, at(3, 200, -600, 4)) == -1);
    in.fault = 0;
    /* standing on the ground: said by X-Plane, by its speed, or low while we are low */
    a = at(10, 0, 0, 0); a.on_ground = 1; assert(seen(&in, a) == -1);
    a = at(10, 0, 0, 0); a.speed_kt = 12.0; assert(seen(&in, a) == -1);
    in.ra_ft = 1200.0; in.alt_ft = 1500.0;
    a = at(3, 0, 0, 0); a.alt_ft = 640.0; a.speed_kt = 140.0; assert(seen(&in, a) == -1);
    a.alt_ft = 700.0; assert(seen(&in, a) == 1);
    in.ra_ft = 1800.0; in.alt_ft = 2100.0; a.alt_ft = 640.0; assert(seen(&in, a) == 0);
    /* poor data: no height, no place, our own flight once more, not a number */
    in = cruise(); in.alt_ft = 2000.0;
    a = at(5, 0, 0, 0); a.alt_ft = 0.0; assert(seen(&in, a) == -1);
    a.threat = 2; assert(seen(&in, a) == 2);
    a = at(0.0, 0, 0, 0); a.alt_ft = 2010.0; assert(seen(&in, a) == -1);
    a.alt_ft = 3000.0; assert(seen(&in, a) == 1);
    a = at(5, 0, 0, 0); a.alt_ft = 2000.0; assert(seen(&in, a) == 1);
    a.vs_fpm = NAN; assert(seen(&in, a) == 1);
    a.speed_kt = NAN; assert(seen(&in, a) == -1);
    a.speed_kt = 300.0; a.lat = NAN; assert(seen(&in, a) == -1);
    a = at(5, 0, 0, 0); a.alt_ft = 2000.0; a.used = 0; assert(seen(&in, a) == -1);
    a.used = 1; in.heading_deg = NAN; assert(seen(&in, a) == -1);
}

/* Never more than eight, the worst first, then the nearest; the values that are drawn. */
static void test_order(void)
{
    TcasIn in = cruise();
    TcasAircraft list[TCAS_SLOTS];
    Tcas t = {0};
    int i;
    memset(list, 0, sizeof(list));
    for (i = 1; i <= 60; ++i) list[i] = at(4.0 + ((i * 37) % 53), 0, 500, 0);   /* 4 to 56 NM ahead, in no order */
    list[9] = at(50, 0, -1240, 3); list[60] = at(55, 0, 90, 2); list[60].vs_fpm = -7000.0;
    tcas_modes(&t, &in); tcas_traffic(&t, &in, list, TCAS_SLOTS);
    assert(t.count == TCAS_SHOWN_MAX && t.shown[0].level == 3 && t.shown[0].slot == 9 && t.shown[0].relative == -12);
    assert(t.shown[1].level == 2 && t.shown[1].slot == 60 && t.shown[1].relative == 1 && t.shown[1].vs == -6000 && t.shown[2].level == 1);
    for (i = 3; i < t.count; ++i) assert(t.shown[i].level <= t.shown[i - 1].level && t.shown[i].nm > t.shown[i - 1].nm);
    assert(t.shown[7].nm < 11.0);
    /* they go as they came, one after the other */
    for (i = 60; i > 0; --i) {
        list[i].used = 0;
        tcas_traffic(&t, &in, list, TCAS_SLOTS);
        assert(t.count == (i - 1 < TCAS_SHOWN_MAX ? i - 1 : TCAS_SHOWN_MAX));
    }
    tcas_traffic(&t, &in, list, 0); assert(t.count == 0);
}

/* An add-on that only moves its aircraft: the speeds come from the readings. */
static void test_tracks(void)
{
    static TcasTrack track[TCAS_SLOTS];
    TcasIn in = cruise();
    TcasAircraft list[TCAS_SLOTS], a;
    Tcas t = {0};
    int i;
    memset(list, 0, sizeof(list));
    tcas_modes(&t, &in);
#define READ(dt) (tcas_track(track, list, TCAS_SLOTS, dt), tcas_traffic(&t, &in, list, TCAS_SLOTS), t.count)
#define PUT(slot, nm, feet) (list[slot] = at(nm, 0, feet, 0), list[slot].speed_kt = list[slot].vs_fpm = 0.0)
    /* 450 kt and 1800 ft/min, once a second: unknown at first, then right */
    PUT(1, 20.0, 0.0); assert(READ(1.0) == 0);
    PUT(1, 20.125, 30.0); assert(READ(1.0) == 1);
    assert(fabs(list[1].speed_kt - 450.0) < 2.0 && fabs(list[1].vs_fpm - 1800.0) < 1.0 && t.shown[0].vs == 1800);
    /* four times the simulator's speed: 4 simulated seconds in one */
    PUT(1, 20.625, 150.0); assert(READ(4.0) == 1 && fabs(list[1].speed_kt - 450.0) < 2.0 && t.shown[0].vs == 1800);
    /* time stands still: nothing changes */
    PUT(1, 20.625, 150.0); assert(READ(0.0) == 1 && t.shown[0].vs == 1800);
    /* X-Plane's own values count when there are some */
    PUT(1, 20.75, 180.0); list[1].speed_kt = 300.0; list[1].vs_fpm = -700.0; assert(READ(1.0) == 1 && t.shown[0].vs == -700 && list[1].speed_kt == 300.0);
    /* moved only every four seconds */
    for (i = 0; i < 12; ++i) {
        PUT(1, 21.0 + 0.5 * (i / 4), 200.0 + 120.0 * (i / 4));
        assert(READ(1.0) == 1);
        if (i >= 4) assert(fabs(list[1].speed_kt - 450.0) < 2.0 && t.shown[0].vs == 1800);
    }
    /* it stops: gone after ten seconds; it starts again */
    for (i = 0; i < 12; ++i) { PUT(1, 22.0, 440.0); READ(1.0); }
    assert(t.count == 0 && list[1].speed_kt == 0.0);
    PUT(1, 22.125, 440.0); READ(1.0); PUT(1, 22.25, 440.0); assert(READ(1.0) == 1 && t.shown[0].vs == 0);
    /* put somewhere else (new flight, replay), and another aircraft without an address in its slot: one reading unknown */
    PUT(1, 5.0, 440.0); assert(READ(1.0) == 0);
    PUT(1, 5.1, 440.0); assert(READ(1.0) == 1);
    /* a replay backwards: it moves all the same */
    PUT(1, 5.0, 420.0); assert(READ(1.0) == 1 && t.shown[0].vs == -1200);
    /* with an address it is found in another slot, and another aircraft in its slot is not taken for it */
    PUT(1, 5.1, 440.0); list[1].id = 0xabcdef; assert(READ(1.0) == 0);
    PUT(1, 5.2, 440.0); list[1].id = 0xabcdef; assert(READ(1.0) == 1);
    PUT(7, 5.3, 440.0); list[7].id = 0xabcdef; PUT(1, 5.25, 440.0); list[1].id = 0x111111;
    assert(READ(1.0) == 1 && t.shown[0].slot == 7 && fabs(list[7].speed_kt - 360.0) < 2.0 && isnan(list[1].speed_kt));
    /* two with the same address keep their slots */
    PUT(1, 9.0, 0.0); PUT(7, 30.0, 0.0); list[1].id = list[7].id = 5; READ(1.0);
    PUT(1, 9.1, 0.0); PUT(7, 30.2, 0.0); list[1].id = list[7].id = 5;
    assert(READ(1.0) == 2 && fabs(list[1].speed_kt - 360.0) < 2.0 && fabs(list[7].speed_kt - 720.0) < 2.0);
    /* gone, and back later: from the start */
    a = list[1]; list[1].used = 0; assert(READ(1.0) == 1);
    list[1] = a; list[1].speed_kt = list[1].vs_fpm = 0.0; list[1].id = 6; list[7].used = 0; assert(READ(1.0) == 0);
    /* a time that runs backwards does no harm */
    PUT(1, 9.2, 0.0); list[1].id = 6; READ(-50.0); PUT(1, 9.3, 0.0); list[1].id = 6; assert(READ(1.0) == 1);
}

int main(void)
{
    test_modes();
    test_zones();
    test_windows();
    test_order();
    test_tracks();
    puts("TCAS: modes, zones, windows, order and poor traffic data passed");
    return 0;
}
