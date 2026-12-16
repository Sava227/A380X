/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_xwb_btv.h: apt.dat block, exits along the taxi network, touchdown point, BTV landing to the selected exit,
 * crew disconnect, ROP, ROW RWY TOO SHORT. Synthetic airport: runway 09/27, 3000 m x 45 m. */
#include <assert.h>
#include "a380x_xwb_btv.h"

#define LAT0 51.0
static double lon_of(double s) { return s / (XWB_D2R * XWB_R_EARTH * cos(LAT0 * XWB_D2R)); }
static double lat_of(double d) { return LAT0 + d / (XWB_D2R * XWB_R_EARTH); }   /* runway 09: left = north */

static int nid;
static void node(XwbAirport *a, double s, double d)
{
    char row[128];
    snprintf(row, sizeof(row), "1201 %.9f %.9f both %d", lat_of(d), lon_of(s), ++nid);
    xwb_apt_line(a, row);
}
static void edge(XwbAirport *a, int x, int y, const char *kind, const char *name)
{
    char row[128];
    snprintf(row, sizeof(row), "1202 %d %d twoway %s %s", x, y, kind, name);
    xwb_apt_line(a, row);
}

static void airport(XwbAirport *a)
{
    char row[256];
    memset(a, 0, sizeof(*a));
    nid = 0;
    xwb_apt_line(a, "1 100 0 0 EXWB Test Field");
    snprintf(row, sizeof(row), "100 45.00 1 0 0.25 1 2 1 09 %.9f %.9f 0 0 3 0 1 0 27 %.9f %.9f 0 0 3 0 1 0",
             lat_of(0), lon_of(0), lat_of(0), lon_of(3000));
    xwb_apt_line(a, row);
    node(a, 0, 0); node(a, 300, 0); node(a, 1800, 0); node(a, 2500, 0); node(a, 2900, 0); node(a, 3000, 0);   /* 1-6 */
    edge(a, 1, 2, "runway_one", "09/27"); edge(a, 2, 3, "runway_one", "09/27"); edge(a, 3, 4, "runway_one", "09/27");
    edge(a, 4, 5, "runway_one", "09/27"); edge(a, 5, 6, "runway_one", "09/27");
    node(a, 300, 100); edge(a, 2, 7, "taxiway_E", "Z");                                          /* 7: too early */
    node(a, 1973, -100); node(a, 2100, -150); edge(a, 3, 8, "taxiway_E", "A"); edge(a, 8, 9, "taxiway_E", "A");   /* rapid */
    node(a, 2500, -100); node(a, 2500, -200); edge(a, 4, 10, "taxiway_E", ""); edge(a, 10, 11, "taxiway_E", "B");  /* name from the outer node */
    node(a, 2900, 100); node(a, 2900, -100); edge(a, 5, 12, "taxiway_E", "C"); edge(a, 5, 13, "taxiway_E", "C");   /* both sides */
    assert(xwb_apt_line(a, "1 50 0 0 EOTH Other") == 1);   /* next airport ends the block */
    xwb_apt_finish(a);
}

static XwbBtvIn base(void)
{
    XwbBtvIn in;
    memset(&in, 0, sizeof(in));
    in.dt = 0.05; in.now = 100; in.lat = lat_of(0); in.lon = lon_of(-3000); in.ra_ft = 1000; in.elev_m = 330;
    in.track_deg = 90; in.spoiler_deg = 0; in.vapp_kt = 140; in.mass_kg = 380000; in.oat_c = 15; in.apt_elev_ft = 0;
    in.gs = 140 * XWB_KT;
    return in;
}

/* Fly the last 12 s, touch down at s_td, roll with BTV (decel = 0.6 m/s^2 drag + pedal / 0.08). */
static double roll(XwbBtv *b, double s_td, double v_td, double crew_at_s, int *said, double *s_release, double *v_release)
{
    XwbBtvIn in = base();
    double s = s_td - v_td * 12, max_pedal = 0, t;
    int i, was_engaged = 0;
    *s_release = *v_release = -1;
    in.arm_request = 1;
    for (i = 0; i < 240; ++i) {   /* airborne */
        s += v_td * in.dt; in.now += in.dt;
        in.gs = v_td; in.ra_ft = fmax(1000 - i * 4.5, 10); in.lat = lat_of(0); in.lon = lon_of(s);
        xwb_btv_step(b, &in);
        if (b->say) said[b->say]++;
    }
    in.main_gnd = 1; in.ra_ft = 0; in.gs = v_td;
    for (t = 0; t < 90 && in.gs > 0.5; t += in.dt) {
        double decel = 0.6 + (b->write ? fmin(b->pedal / XWB_PEDAL_PER_A, 3.4) : 0);   /* A380 brakes: ~3.4 m/s^2 at most */
        in.now += in.dt;
        in.spoiler_deg = t > 0.6 ? 45 : 0;
        in.nose_gnd = t > 2.0;
        in.crew_pedal = crew_at_s > 0 && s > crew_at_s ? 0.9 : 0;
        xwb_btv_step(b, &in);
        if (b->say) said[b->say]++;
        if (b->pedal > max_pedal) max_pedal = b->pedal;
        if (b->mode == XWB_ENGAGED) was_engaged = 1;
        else if (was_engaged && *s_release < 0 && b->mode != XWB_OFF) { *s_release = s; *v_release = in.gs; }   /* RELEASE / DONE */
        in.gs = fmax(0, in.gs - decel * in.dt);
        s += in.gs * in.dt;
        in.lon = lon_of(s);
    }
    return max_pedal;
}

int main(void)
{
    static XwbAirport a;
    static XwbBtv b;
    const XwbEnd *r09, *r27;
    char id[8];
    int said[8] = {0};
    double sr, vr, mp;

    xwb_norm_rwy("9", id, sizeof(id)); assert(!strcmp(id, "09"));
    xwb_norm_rwy(" 7l", id, sizeof(id)); assert(!strcmp(id, "07L"));

    airport(&a);
    assert(!strcmp(a.icao, "EXWB") && !strcmp(a.name, "Test Field") && a.n_rwys == 1 && a.n_ends == 2 && a.n_nodes == 13);
    r09 = xwb_find_end(&a, "9"); r27 = xwb_find_end(&a, "27");
    assert(r09 && r27 && fabs(r09->len - 3000) < 2 && fabs(r09->hdg - 90) < 0.1 && fabs(r27->hdg - 270) < 0.1);
    assert(fabs(xwb_tdd(r09) - 460) < 1e-9);
    assert(xwb_aligned_end(&a, lat_of(200), lon_of(-8000), 92) == r09 && xwb_aligned_end(&a, lat_of(0), lon_of(4000), 268) == r27);
    assert(!xwb_aligned_end(&a, lat_of(0), lon_of(-8000), 180) && !xwb_aligned_end(&a, lat_of(1500), lon_of(-3000), 90));   /* ICAO marking, LDA >= 2400: 400 + 60 */
    printf("runway 09: %.0f m, heading %.1f, touchdown point %.0f m\n", r09->len, r09->hdg, xwb_tdd(r09));

    xwb_btv_init(&b);
    xwb_btv_select_runway(&b, &a, r09);
    assert(b.n_exits == 3);   /* Z (300 m) is before 400 m */
    assert(!strcmp(b.exits[0].name, "A") && b.exits[0].ret && !strcmp(b.exits[0].side, "R") && fabs(b.exits[0].ang - 30) < 1);
    assert(!strcmp(b.exits[1].name, "B") && !b.exits[1].ret && fabs(b.exits[1].ang - 90) < 1 && fabs(b.exits[1].dist - 2500) < 1);
    assert(!strcmp(b.exits[2].name, "C") && !strcmp(b.exits[2].side, "LR"));
    assert(b.exits[0].n_pts == 3 && fabs(b.exits[1].t0 - 22.5) < 0.5);
    printf("exits 09: %s %.0f m %s %.0f deg, %s %.0f m, %s %.0f m %s\n", b.exits[0].name, b.exits[0].dist, b.exits[0].side,
           b.exits[0].ang, b.exits[1].name, b.exits[1].dist, b.exits[2].name, b.exits[2].dist, b.exits[2].side);

    /* landing to B: engaged after spoilers + nose gear, brakes late, exit speed 50 m before B, released, done */
    b.exit_idx = 1;
    mp = roll(&b, 460, 70, 0, said, &sr, &vr);
    assert(b.rec_idx == 1 && !b.exits[0].too_short);
    assert(sr > 0 && fabs(sr - 2450) < 60 && vr < XWB_V_EXIT_KT * XWB_KT + 1 && mp > 0.05 && mp <= 1);
    assert(b.mode != XWB_ENGAGED && b.pedal == 0 && !said[XWB_SAY_SET_MAX_REVERSE] && !said[XWB_SAY_AUTO_BRAKE_OFF]);
    printf("BTV to B: exit speed %.1f kt at %.0f m (target 2450), pedal max %.2f\n", vr / XWB_KT, sr, mp);

    /* crew pedals during the roll-out: disconnect, AUTO BRAKE OFF */
    memset(said, 0, sizeof(said));
    xwb_btv_init(&b); xwb_btv_select_runway(&b, &a, r09); b.exit_idx = 1;
    roll(&b, 460, 70, 1200, said, &sr, &vr);
    assert(said[XWB_SAY_AUTO_BRAKE_OFF] == 1 && sr < 0 && !strcmp(b.msg, "BTV DISCONNECT - PEDALS"));
    printf("crew pedals: %s\n", b.msg);

    /* long landing at 2300 m: ROP, maximum braking, SET MAX REVERSE (reversers stowed) */
    memset(said, 0, sizeof(said));
    xwb_btv_init(&b); xwb_btv_select_runway(&b, &a, r09); b.exit_idx = 1;
    mp = roll(&b, 2300, 70, 0, said, &sr, &vr);
    assert(mp > 0.99 && said[XWB_SAY_SET_MAX_REVERSE] > 0 && !said[XWB_SAY_BRAKE_MAX_BRAKING]);
    printf("long landing: ROP max braking, SET MAX REVERSE x%d, KEEP MAX REVERSE x%d\n",
           said[XWB_SAY_SET_MAX_REVERSE], said[XWB_SAY_KEEP_MAX_REVERSE]);

    /* ROW: 150 ft over 1400 m of runway at 90 m/s: dry stop beyond the end, RUNWAY TOO SHORT */
    {
        XwbBtvIn in = base();
        int i, too_short = 0;
        double dry;
        xwb_btv_init(&b); xwb_btv_select_runway(&b, &a, r09);
        in.gs = 90;
        for (i = 0; i < 200; ++i) { in.now += in.dt; xwb_btv_step(&b, &in); }   /* airborne > 5 s */
        in.ra_ft = 150; in.lon = lon_of(1400);
        for (i = 0; i < 20; ++i) { in.now += in.dt; xwb_btv_step(&b, &in); too_short += b.say == XWB_SAY_RWY_TOO_SHORT; }
        dry = b.row_dry_s;
        assert(b.row == 2 && dry > r09->len && too_short == 1);
        in.lon = lon_of(-1500); in.ra_ft = 400;   /* normal approach: no ROW */
        for (i = 0; i < 20; ++i) { in.now += in.dt; xwb_btv_step(&b, &in); }
        assert(b.row_on && b.row == 0);
        printf("ROW: long flare dry stop %.0f m > %.0f m, RUNWAY TOO SHORT; normal approach clear\n", dry, r09->len);
    }
    xwb_apt_free(&a);
    puts("XWB BTV core: apt.dat block, exits, touchdown point, BTV to exit, crew disconnect, ROP, ROW passed");
    return 0;
}
