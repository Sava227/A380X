/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_flight_report.h: whole flights (pushback to shutdown, over midnight, 5 to 120 frames per second), bounces, touch-and-goes,
 * full stops, crossing runways, the place on the runway against a second calculation, the runway that is known only after the
 * landing, a diversion, a blocked pitot tube, replay, pause, a plugin that was switched off meanwhile, a changed time of day, an
 * aircraft moved by hand, loaded in the air, crashed, only taxied; the line of the logbook and its file. */
#include "a380x_flight_report.h"
#include <assert.h>

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("%d: %s\n", __LINE__, #c); ++failures; } } while (0)
static int near(double a, double b, double tolerance) { return fabs(a - b) <= tolerance; }

/* Two airports 300 km apart. AAAA: 09L / 27R, 4000 x 60 m, 27R with a threshold 300 m inside, and 09R / 27L 400 m south of it.
 * BBBB: 36 / 18, 3000 x 45 m. */
enum { A_LAT = 50, A_LON = 8, B_LAT = 52, B_LON = 10 };
static FrpRunway at_a[4], at_b[2];
static double metres_n(double lat0) { return 111132.95 - 559.85 * cos(2. * lat0 * FRP_RAD) + 1.175 * cos(4. * lat0 * FRP_RAD); }
static double metres_e(double lat0) { return 111412.84 * cos(lat0 * FRP_RAD) - 93.5 * cos(3. * lat0 * FRP_RAD); }
/* Metres east and north on the plane that touches the globe at lat0, lon0, worked out through space: a second opinion on frp_xy. */
static void through_space(double lat, double lon, double lat0, double lon0, double *x, double *y)
{
    static const double a = 6378137., e2 = 0.00669437999014;
    double s = sin(lat * FRP_RAD), c = cos(lat * FRP_RAD), s0 = sin(lat0 * FRP_RAD), c0 = cos(lat0 * FRP_RAD), d = remainder(lon - lon0, 360.) * FRP_RAD;
    double n = a / sqrt(1. - e2 * s * s), n0 = a / sqrt(1. - e2 * s0 * s0);
    *x = n * c * sin(d); *y = (1. - e2) * (n * s - n0 * s0) * c0 - (n * c * cos(d) - n0 * c0) * s0;
}
static void place(double lat0, double lon0, double x, double y, double *lat, double *lon)      /* the other way round */
{
    double e = 0., n = 0.;
    *lat = lat0; *lon = lon0;
    for (int i = 0; i < 4; ++i) { *lat += (y - n) / metres_n(lat0); *lon += (x - e) / metres_e(lat0); through_space(*lat, *lon, lat0, lon0, &e, &n); }
}
static void runway(FrpRunway w[2], const char *name, const char *other, double lat, double lon, double x0, double y0, double x1, double y1, double disp0, double disp1, double width)
{
    w[0] = (FrpRunway){.disp = disp0, .width = width}; place(lat, lon, x0, y0, &w[0].lat0, &w[0].lon0); place(lat, lon, x1, y1, &w[0].lat1, &w[0].lon1);
    w[1] = (FrpRunway){"", w[0].lat1, w[0].lon1, w[0].lat0, w[0].lon0, disp1, width};
    FRP_TEXT(w[0].name, name); FRP_TEXT(w[1].name, other);
}

static Frp r;
static FrpIn in;
static double fps = 25., crab, pitot = NAN;                     /* degrees the nose points beside the way; what a blocked pitot tube shows */
static int finished, landed, changed;
static void step(double dt)
{
    int event;
    in.t += dt; in.zulu_s = fmod(in.zulu_s + dt, 86400.);
    event = frp_update(&r, &in);
    finished += (event & FRP_DONE) != 0; landed += (event & FRP_LANDED) != 0; changed += event != 0;
}
/* It goes straight on, accelerating by `a` knots per second. Straight on is another true heading at every meridian. */
static void run(double seconds, double a)
{
    for (int n = (int)lround(seconds * fps); n > 0; --n) {
        double d, lon = in.lon;
        in.gs_kt = fmax(in.gs_kt + a / fps, 0.); in.ias_kt = isnan(pitot) ? in.gs_kt : pitot; d = in.gs_kt * FRP_KT / fps;
        in.lat += d * cos((in.hdg_deg - crab) * FRP_RAD) / metres_n(in.lat); in.lon += d * sin((in.hdg_deg - crab) * FRP_RAD) / metres_e(in.lat);
        in.hdg_deg += (in.lon - lon) * sin(in.lat * FRP_RAD);
        step(1. / fps);
    }
}
/* The main wheels are this far behind the threshold and right of the centre line. */
static void put(const FrpRunway *w, double past, double side)
{
    double dx, dy, n, a = past + w->disp;
    through_space(w->lat1, w->lon1, w->lat0, w->lon0, &dx, &dy); n = hypot(dx, dy); dx /= n; dy /= n;
    in.hdg_deg = atan2(dx, dy) / FRP_RAD + crab;
    place(w->lat0, w->lon0, a * dx + side * dy + FRP_WHEELS_M * sin(in.hdg_deg * FRP_RAD), a * dy - side * dx + FRP_WHEELS_M * cos(in.hdg_deg * FRP_RAD), &in.lat, &in.lon);
    in.hdg_deg += (in.lon - w->lon0) * sin(w->lat0 * FRP_RAD);
}
static void airport(const char *icao, const FrpRunway *w, int n) { in.icao = icao; in.runway = w; in.runways = n; }
static void start(void)
{
    memset(&in, 0, sizeof in); finished = landed = 0; frp_reset(&r);
    in.live = in.on_ground = in.brake = in.door_open = 1; in.year = 2026; in.month = 12; in.day = 23; in.zulu_s = 86000.; in.t = 12.; in.g = 1.;
    in.flight = "XP380"; in.from = "AAAA"; in.to = "BBBB"; in.to_m = 3e5; in.vapp_kt = NAN; in.fuel_kg = 90000.; in.gw_kg = 480000.; in.wind_deg = 120.; in.wind_kt = 10.;
    airport("AAAA", at_a, 4); put(&at_a[0], -800., 700.); run(30., 0.);
}
static void push_and_taxi(void)
{
    in.door_open = 0; in.brake = 0; run(60., 0.03); in.gs_kt = 0.; in.brake = 1; run(90., 0.); in.engines = 4; run(60., 0.); in.brake = 0; run(10., 1.); run(200., 0.); run(10., -2.);
}
static void take_off(const FrpRunway *w)
{
    put(w, 20., 0.); in.takeoff_power = 1; run(30., 2.6); run(30., 2.6); in.on_ground = 0; in.vs_fpm = 1500.; run(120., 0.); in.takeoff_power = 0; in.fuel_kg -= 3000.;
}
/* On final 60 s before the touchdown; X-Plane says "moved" in between, so the test puts the aircraft there while it is paused. */
static void fly_to(const FrpRunway *w, double past, double side)
{
    in.vs_fpm = 0.; in.gs_kt = 140.; put(w, past - 140. * FRP_KT * 60., side); r.lat = in.lat; r.lon = in.lon; in.vs_fpm = -700.; run(50., 0.); in.vs_fpm = -150.; run(10., 0.);
}
static void touch(double g)
{
    in.pitch = 4.2; in.bank = -0.8; in.on_ground = 1; in.vs_fpm = -20.; in.g = g; run(0.5, 0.); in.g = 1.05; in.vs_fpm = 0.;
}
static void stop_and_park(void) { run(46., -3.); in.gs_kt = 0.; in.g = 1.; run(20., 0.); in.brake = 1; run(30., 0.); in.engines = 0; run(20., 0.); }

static void test_flight(void)
{
    static const double rates[] = {5., 12.5, 25., 60., 120.};
    CHECK(near(frp_far(51.4775, -0.4614, 1.3592, 103.9894), 10.88e6, 3e4));             /* London to Singapore */
    for (int i = 0; i < 5; ++i) {
        FrpFlight *f = &r.now;
        fps = rates[i];
        start(); CHECK(frp_state(&r) == FRP_NONE && !finished);
        push_and_taxi(); CHECK(frp_way(&r) == -1); CHECK(frp_state(&r) == FRP_OUT && near(f->out, 86063., 2.) && f->fuel_out == 90000. && !strcmp(f->flight, "XP380") && !strcmp(f->from, "AAAA") && !strcmp(f->to, "BBBB"));
        take_off(&at_a[0]); CHECK(frp_state(&r) == FRP_AIR && !strcmp(f->to_rwy, "09L") && near(f->to_roll, 0.5 * 2.6 * FRP_KT * 3600., 30.) && near(f->to_ias, 156., 1.) && f->to_gw == 480000. && !f->landings && !f->cut);
        CHECK(frp_way(&r) == 3); in.flight = in.from = ""; run(600., 0.); CHECK(frp_way(&r) == 16);
        in.vapp_kt = 138.; in.gw_kg = 390000.; in.wind_deg = 30.; in.wind_kt = 12.; in.to_m = 500.;
        airport("BBBB", at_b, 2); fly_to(&at_b[0], 412., 2.1); CHECK(!f->landings);
        touch(1.28); CHECK(frp_state(&r) == FRP_AIR && f->landings == 1. && f->bounces == 0. && f->fpm == -150. && near(f->g, 1.28, 0.002) && f->pitch == 4.2 && f->bank == -0.8 && isnan(f->on));
        CHECK(!strcmp(f->ld_rwy, "36") && near(f->past, 412., 140. * FRP_KT / fps + 0.5) && near(f->side, 2.1, 0.05) && near(f->lda, 3000., 0.1) && f->width == 45. && f->ias == 140. && f->vapp == 138. && f->gw == 390000.);
        CHECK(near(f->head, 12. * cos(30. * FRP_RAD), 0.02) && near(f->cross, 6., 0.02));
        in.to = ""; stop_and_park(); CHECK(finished == 1 && landed == 1 && frp_state(&r) == FRP_IN && f->fuel_in == 87000. && !strcmp(f->from, "AAAA") && !strcmp(f->to, "BBBB") && !strcmp(f->flight, "XP380"));
        CHECK(near(f->roll, (140. * 140. - 40. * 40.) / 2. / 3. * FRP_KT + 36., 20.) && near(frp_value(f, 4), floor(f->in / 60.) + 1440. - floor(f->out / 60.), 0.) && near(frp_value(f, 5), 13., 1.) && !f->cut);
        CHECK(f->out > 80000. && f->in < 3000. && f->off < f->on && r.last.done && r.last.fpm == -150.);                                          /* over midnight */
        run(100., 0.); CHECK(finished == 1); in.engines = 0; in.brake = 0; run(5., 1.); CHECK(frp_state(&r) == FRP_OUT && isnan(f->fpm) && r.last.fpm == -150.);   /* the next one */
    }
    fps = 25.;
}

static void test_landings(void)
{
    FrpFlight *f = &r.now;
    start(); push_and_taxi(); take_off(&at_a[0]); fly_to(&at_a[2], 300., -3.); touch(1.2);
    CHECK(!strcmp(f->ld_rwy, "09R") && near(f->side, -3., 0.05) && near(f->past, 300., 3.5));                       /* the parallel runway; back where it came from */
    in.g = 3.; step(1. / 60.); in.g = 1.05; run(0.5, 0.); CHECK(near(f->g, 1.2 + 1.8 * (1. - exp(-1. / 60. / 0.06)), 0.002) && f->g < 1.65);                                      /* a jolt of one frame */
    in.on_ground = 0; in.vs_fpm = -40.; run(0.2, 0.); in.on_ground = 1; run(1., 0.); CHECK(f->bounces == 0. && f->fpm == -150. && f->landings == 1.);        /* the gear works */
    in.on_ground = 0; in.vs_fpm = 300.; run(1., 0.); in.vs_fpm = -420.; run(1., 0.); in.on_ground = 1; in.vs_fpm = 0.; in.g = 1.7; run(0.5, 0.); in.g = 1.;
    CHECK(f->bounces == 1. && f->fpm == -420. && near(f->g, 1.7, 0.002) && f->landings == 1. && near(f->past, 300., 3.5));      /* the harder contact, the place of the first */
    run(20., 0.); run(12., -3.); in.on_ground = 0; run(0.2, 0.); in.on_ground = 1; run(1., 0.); CHECK(f->landings == 1. && f->bounces == 1. && f->fpm == -420. && near(f->past, 300., 3.5));       /* the gear works, late in a long roll-out */
    stop_and_park(); CHECK(finished == 1 && f->bounces == 1. && f->roll > 1400.);

    start(); push_and_taxi(); take_off(&at_a[0]); fly_to(&at_a[1], 350., 1.); touch(1.4); CHECK(!strcmp(f->ld_rwy, "27R") && near(f->past, 350., 3.5) && near(f->lda, 3700., 0.1) && f->disp == 300.);   /* the threshold inside */
    in.takeoff_power = 1; run(8., 2.); in.on_ground = 0; in.vs_fpm = 1500.; run(60., 0.); CHECK(f->landings == 1. && isnan(f->on) && isnan(f->roll) && frp_state(&r) == FRP_AIR);        /* touch-and-go */
    in.takeoff_power = 0; fly_to(&at_a[0], -20., 5.); touch(1.1); CHECK(f->landings == 2. && near(f->g, 1.1, 0.002) && near(f->past, -20., 3.5) && near(f->side, 5., 0.05) && f->disp == 0. && !landed);             /* short of the runway */
    run(46., -3.); in.gs_kt = 5.; run(60., 0.); CHECK(landed == 1 && frp_state(&r) == FRP_DOWN);
    { double off = f->off, roll = f->to_roll; in.to = ""; CHECK(!strcmp(f->to, "AAAA")); take_off(&at_a[0]); CHECK(frp_state(&r) == FRP_AIR && f->off == off && f->to_roll == roll && isnan(f->on) && !f->to[0]); in.to = "BBBB"; run(1., 0.); CHECK(!strcmp(f->to, "BBBB")); }                               /* a full stop, and off again */
    fly_to(&at_a[0], 400., 0.); touch(1.2); stop_and_park(); CHECK(finished == 1 && f->landings == 3. && !strcmp(f->to, "AAAA") && near(frp_value(f, 5) * 60., f->air_s, 31.) && f->air_s < 500.);

    in.engines = 4; start(); push_and_taxi(); take_off(&at_a[0]); in.to_m = 9e4; fly_to(&at_b[1], 500., 0.); touch(1.2);                                                                   /* BBBB is not loaded, only the FMS's */
    CHECK(!f->ld_rwy[0] && isnan(f->past) && near(f->head, 10. * cos(60. * FRP_RAD), 0.02)); run(46., -3.); in.gs_kt = 8.; run(30., 0.); CHECK(landed == 1 && !f->to[0]);                 /* 90 km from the planned one: nobody knows */
    airport("CC\"C", at_b, 0); changed = 0; run(5., 0.); CHECK(!f->to[0] && changed == 1);        /* an airport without runways, looked at once */
    airport("BBBB", at_b, 2); run(1., 0.);
    CHECK(!strcmp(f->to, "BBBB") && !strcmp(f->ld_rwy, "18") && near(f->past, 500., 3.5) && near(f->cross, -10. * sin(60. * FRP_RAD), 0.02));                                               /* loaded: found */
    in.engines = 1; in.gs_kt = 0.; in.brake = 1; run(60., 0.); CHECK(!finished); in.door_open = 1; run(10., 0.); CHECK(finished == 1);                                                     /* a door opens with an engine running */

    in.engines = 4; start(); push_and_taxi(); take_off(&at_a[0]); airport("BBBB", at_b, 2); in.to = "CCCC"; in.to_m = 9e4; fly_to(&at_b[0], 500., 0.); touch(1.2); run(5., -3.); CHECK(!strcmp(f->to, "CCCC"));
    run(40., -3.); in.gs_kt = 8.; run(5., 0.); CHECK(landed == 1 && !strcmp(f->to, "BBBB") && !strcmp(f->ld_rwy, "36"));                                                                                /* a diversion the FMS was not told of */

    start(); airport("", NULL, 0); push_and_taxi(); take_off(&at_a[0]); in.to_m = NAN; fly_to(&at_b[0], 500., 0.); touch(1.2); stop_and_park();
    CHECK(finished == 1 && !f->to_rwy[0] && !f->ld_rwy[0] && !strcmp(f->from, "AAAA") && !strcmp(f->to, "BBBB") && f->landings == 1. && isnan(f->side));                                   /* no scenery files */
    CHECK(frp_rating(-179.4, 1.24) == FRP_SMOOTH && frp_rating(-179.6, 1.) == FRP_NORMAL && frp_rating(-100., 1.246) == FRP_NORMAL && frp_rating(-359., 1.59) == FRP_NORMAL && frp_rating(-360., 1.) == FRP_FIRM
        && frp_rating(-100., 1.6) == FRP_FIRM && frp_rating(-600., 1.) == FRP_HARD && frp_rating(-50., 2.) == FRP_HARD && frp_rating(NAN, 1.) == FRP_UNKNOWN && frp_rating(-90., NAN) == FRP_SMOOTH);
}

/* Two runways that cross at a small angle: the one the aircraft moves along, not the one whose centre line is nearer; also with the nose turned into the wind. */
static void test_crossing(void)
{
    static const double angles[] = {8., 15., 25.}, crabs[] = {0., 6., -6.};
    static FrpRunway w[4];
    for (int i = 0; i < 18; ++i) {
        double a = (90. - angles[i / 6]) * FRP_RAD, x = 600. - 1000. * sin(a), y = -1000. * cos(a), past = i & 1 ? 998. : 598.;          /* they cross 600 m behind the threshold of 09 */
        const FrpRunway *on = &w[i & 1 ? 2 : 0];
        runway(w, "09", "27", A_LAT, A_LON, 0., 0., 3000., 0., 0., 0., 45.); runway(w + 2, "08", "26", A_LAT, A_LON, x, y, x + 3000. * sin(a), y + 3000. * cos(a), 0., 0., 45.);
        start(); airport("CROS", w, 4); push_and_taxi(); take_off(on); CHECK(!strcmp(r.now.to_rwy, on->name));
        crab = crabs[i / 2 % 3]; fly_to(on, past, 4.); touch(1.2); CHECK(!strcmp(r.now.ld_rwy, on->name) && near(r.now.side, 4., 0.1) && near(r.now.past, past, 3.5)); crab = 0.;
    }
}

static void test_metres(void)                                   /* everywhere, also over the date line: the page shows tenths of a metre */
{
    double worst = 0.;
    for (int lat = -78; lat <= 78; lat += 13) for (int hdg = 0; hdg < 360; hdg += 15) {
        double c = cos(hdg * FRP_RAD), s = sin(hdg * FRP_RAD), tlat, tlon;
        static FrpRunway w[2];
        FrpIn at = {.runway = w, .runways = 1};
        FrpSpot spot;
        runway(w, "X", "Y", lat, 179.99, 0., 0., 4500. * s, 4500. * c, 0., 0., 60.); place(lat, 179.99, 1500. * s + 7. * c, 1500. * c - 7. * s, &tlat, &tlon);
        w[0].lon1 = remainder(w[0].lon1, 360.); CHECK(frp_spot(&at, tlat, remainder(tlon, 360.), hdg, hdg, &spot));
        worst = fmax(worst, fmax(fabs(spot.side - 7.), fabs(spot.past - (1500. - FRP_WHEELS_M))));
    }
    if (worst > 0.05) printf("worst place: %.2f m\n", worst);
    CHECK(worst <= 0.05);
}

/* The pitot tube is blocked: the airspeed shows nothing, or stays where it was. The flight is a flight all the same. */
static void test_blocked_pitot(void)
{
    for (int k = 0; k < 2; ++k) {
        start(); push_and_taxi(); pitot = k ? 0. : NAN; take_off(&at_a[0]); CHECK(frp_state(&r) == FRP_AIR && !isnan(r.now.off));
        pitot = k ? 0. : 250.; fly_to(&at_a[0], 400., 0.); touch(1.2); stop_and_park(); CHECK(finished == 1 && landed == 1 && r.now.landings == 1. && r.now.ias == pitot); pitot = NAN;
    }
    start(); push_and_taxi(); take_off(&at_a[0]); fly_to(&at_a[0], 400., 0.); touch(1.2); run(46., -3.); in.gs_kt = 0.; pitot = 65.; run(20., 0.); CHECK(landed == 1); pitot = NAN;      /* it stands in a storm */
}

/* The plugin was switched off and on again (Plugin Admin): what happened meanwhile is not known. It must not be made up. */
static void test_not_seen(void)
{
    FrpFlight *f = &r.now;
    start(); push_and_taxi(); take_off(&at_a[0]); fly_to(&at_a[0], -1200., 0.); CHECK(frp_state(&r) == FRP_AIR);
    in.t += 60.; in.zulu_s += 60.; put(&at_a[0], 700., 0.); in.on_ground = 1; in.gs_kt = in.ias_kt = 30.; in.vs_fpm = 0.; run(1., 0.); CHECK(frp_state(&r) == FRP_NONE && !f->landings);
    stop_and_park(); CHECK(!finished && !landed);                                                           /* the landing */
    start(); push_and_taxi(); put(&at_a[0], 20., 0.); run(5., 0.); in.takeoff_power = 1; run(5., 2.);
    in.t += 40.; in.zulu_s += 40.; put(&at_a[0], 1500., 0.); in.on_ground = 0; in.gs_kt = 170.; in.vs_fpm = 1500.; run(30., 0.);
    CHECK(frp_state(&r) == FRP_AIR && f->cut && !isnan(f->out) && isnan(f->off) && isnan(f->to_roll) && isnan(f->to_ias) && isnan(f->to_gw));      /* the take-off */
    in.takeoff_power = 0; fly_to(&at_a[0], 400., 0.); touch(1.2); stop_and_park(); CHECK(finished == 1 && f->landings == 1. && f->cut);
    start(); push_and_taxi(); take_off(&at_a[0]); in.t += 60.; in.zulu_s = fmod(in.zulu_s + 60., 86400.); run(10., 0.); CHECK(!f->cut && near(f->air_s, 190., 1.));      /* somewhere on the way: nothing is missing */
    in.t += 7200.; in.zulu_s = fmod(in.zulu_s + 7200., 86400.); run(10., 0.); CHECK(!f->cut && near(f->air_s, 7400., 1.) && near(f->block_s, 7830., 40.));              /* also not after two hours */
    fly_to(&at_a[0], 400., 0.); touch(1.2); run(5., -3.); in.t += 60.; in.zulu_s += 60.; put(&at_a[0], 1900., 0.); in.gs_kt = 20.; run(1., 0.); CHECK(isnan(f->roll)); run(10., -2.); run(20., 0.); in.brake = 1; run(5., 0.); in.engines = 0; run(20., 0.);
    CHECK(finished == 1 && f->landings == 1. && f->fpm == -150. && isnan(f->roll) && near(frp_value(f, 4), f->block_s / 60., 1.) && near(frp_value(f, 5), f->air_s / 60., 1.));      /* in the roll-out: its length is not known */
    start(); push_and_taxi(); take_off(&at_a[0]); run(10., 0.);
    fly_to(&at_a[0], 400., 0.); touch(1.2); in.takeoff_power = 1; run(8., 2.); in.on_ground = 0; in.vs_fpm = 1500.; run(30., 0.); in.takeoff_power = 0; in.lat += 1.; run(1., 0.);
    put(&at_a[0], 390., 0.); in.vs_fpm = -150.; run(0.2, 0.); touch(1.2); CHECK(f->landings == 2. && f->cut); stop_and_park(); CHECK(finished == 1 && f->air_s > 0. && f->air_s < 600. && f->landings == 2.);      /* moved to just above the runway, after a touch-and-go */
    start(); push_and_taxi(); take_off(&at_a[0]); fly_to(&at_a[0], 0.5, 0.); in.live = 0; for (int i = 0; i < 100; ++i) step(0.); in.live = 1; touch(1.2); CHECK(f->landings == 1. && f->fpm == -150. && !f->cut);      /* paused just before the touchdown */
}

static void test_interruptions(void)
{
    FrpFlight *f = &r.now, end;
    double t;
    Frp saved;
    start(); push_and_taxi(); take_off(&at_a[0]);                                                            /* replay: somewhere else, on the ground, the clock runs back */
    t = in.t; saved = r; in.live = 0; for (int i = 0; i < 500; ++i) { in.t = t - 300. + i; in.lat = A_LAT; in.on_ground = i & 1; in.vs_fpm = -900.; frp_update(&r, &in); }
    in.lat = saved.lat; in.t = t + 400.; in.on_ground = 0; in.live = 1; run(20., 0.);
    CHECK(!f->cut && f->off == saved.now.off && !f->landings && near(f->air_s, saved.now.air_s + 20., 0.1) && frp_state(&r) == FRP_AIR);
    in.t += 5000.; run(5., 0.); CHECK(!f->cut && near(f->air_s, saved.now.air_s + 25., 0.1));                /* the flight clock jumps (an older saved flight goes on) */
    in.zulu_s = 40000.; run(60., 0.); fly_to(&at_a[0], 400., 0.); touch(1.1); stop_and_park();              /* the pilot has changed the time of day: the times are those of the clock, the flight took what it took */
    CHECK(finished == 1 && near(f->on, 40000. + 120., 1.) && near(frp_value(f, 5) * 60., f->air_s, 31.) && f->air_s < 400. && !f->cut);

    start(); push_and_taxi(); take_off(&at_a[0]); in.lat += 1.; run(1., 0.); CHECK(f->cut && frp_state(&r) == FRP_AIR);                    /* moved by hand in the air: marked, it goes on */
    fly_to(&at_a[0], 400., 0.); touch(1.1); stop_and_park(); CHECK(finished == 1 && f->cut && f->landings == 1. && !isnan(f->off));
    start(); push_and_taxi(); take_off(&at_a[0]); in.lat += 1.; in.on_ground = 1; in.gs_kt = 0.; run(60., 0.); CHECK(frp_state(&r) == FRP_NONE && !finished);     /* put on the ground */
    start(); push_and_taxi(); in.lat += 0.1; run(1., 0.); CHECK(f->cut && frp_state(&r) == FRP_OUT);
    start(); in.gs_kt = 250.; in.brake = 0; in.on_ground = 0; { int slow = in.lat != 0.; in.t += slow; } run(20., 0.);                       /* 16 times the ground speed */
    for (int i = 0; i < 100; ++i) { in.lat += 250. * FRP_KT * 16. * 0.8 / metres_n(in.lat); step(0.8); } CHECK(f->used && f->off > 0.);

    start(); memset(&r, 0, sizeof r); frp_reset(&r); in.on_ground = 0; in.gs_kt = in.ias_kt = 140.; in.brake = 0; in.vs_fpm = -700.; run(9., 0.); CHECK(frp_state(&r) == FRP_NONE); run(3., 0.);      /* loaded in the air */
    CHECK(frp_state(&r) == FRP_AIR && f->cut && isnan(f->out) && isnan(f->off)); in.flight = "XP99"; run(1., 0.); CHECK(!strcmp(f->flight, "XP99"));
    fly_to(&at_a[0], 400., 0.); touch(1.1); stop_and_park(); CHECK(finished == 1 && f->landings == 1. && isnan(frp_value(f, 4)) && isnan(frp_value(f, 5)) && !isnan(f->in));
    start(); frp_reset(&r); in.on_ground = 0; run(3., 0.); in.on_ground = 1; run(60., 0.); CHECK(frp_state(&r) == FRP_NONE && !r.now.landings);     /* falls on its wheels after loading */

    start(); push_and_taxi(); in.gs_kt = 0.; in.brake = 1; run(5., 0.); in.engines = 0; run(3., 0.); CHECK(frp_state(&r) == FRP_OUT); run(5., 0.); CHECK(frp_state(&r) == FRP_NONE && !finished);     /* only taxied */
    start(); in.brake = 0; run(30., 0.1); in.gs_kt = 0.; in.brake = 1; run(600., 0.); CHECK(frp_state(&r) == FRP_OUT); run(700., 0.); CHECK(frp_state(&r) == FRP_NONE);                                /* towed */
    start(); push_and_taxi(); take_off(&at_a[0]); fly_to(&at_a[0], 400., 0.); touch(1.2); stop_and_park(); in.brake = 0; in.engines = 1; run(30., 0.1); in.gs_kt = 0.; in.brake = 1; run(5., 0.); in.engines = 0; run(10., 0.);
    CHECK(finished == 1 && frp_state(&r) == FRP_IN && f->fpm == -150.);                                      /* to another stand after the flight: the page has the flight again */
    start(); push_and_taxi(); take_off(&at_a[0]); in.crashed = 1; in.on_ground = 1; in.vs_fpm = 0.; run(60., -5.); CHECK(!finished && frp_state(&r) == FRP_NONE && !frp_end(&r, &end));

    /* it ends without IN: in the air, rolling out, on the taxiway */
    start(); CHECK(!frp_end(&r, &end)); push_and_taxi(); CHECK(!frp_end(&r, &end)); take_off(&at_a[0]); CHECK(!frp_end(&r, &end));
    fly_to(&at_a[0], 400., 0.); touch(1.2); CHECK(frp_end(&r, &end) && end.done && isnan(end.in) && !isnan(end.on) && end.fuel_in == 87000. && end.fpm == -150. && !frp_end(&r, &end));
    start(); push_and_taxi(); take_off(&at_a[0]); fly_to(&at_a[0], 400., 0.); touch(1.2); run(46., -3.); run(60., 0.); CHECK(frp_end(&r, &end) && near(frp_value(&end, 4), end.block_s / 60., 0.51));

    in.live = 1; in.vs_fpm = NAN; start(); in.gs_kt = NAN; frp_update(&r, &in); CHECK(!r.live); in.gs_kt = 0.; run(5., 0.); CHECK(r.live && frp_state(&r) == FRP_NONE);     /* broken numbers */
    start(); in.brake = 1; put(&at_a[0], 20., 0.); r.lat = in.lat; r.lon = in.lon; in.takeoff_power = 1; run(60., 2.6); in.on_ground = 0; run(20., 0.);                  /* a parking brake that is never released: OUT is missing, no more */
    CHECK(frp_state(&r) == FRP_AIR && isnan(f->out) && !f->cut && !isnan(f->off) && !strcmp(f->to_rwy, "09L"));
}

static int date(int day, double local, double zulu, double lon, int year, int yday, int y, int m, int d)
{
    FrpIn now = {.zulu_s = zulu, .lon = lon};
    frp_date(&now, day, local, year, yday);
    return now.year == y && now.month == m && now.day == d;
}
static void test_date(void)
{
    CHECK(date(356, 50000., 46400., 8., 2026, 356, 2026, 12, 23) && date(0, 50000., 46400., 8., 2026, 200, 2026, 1, 1) && date(58, 0., 0., 0., 2028, 59, 2028, 2, 28) && date(59, 0., 0., 0., 2028, 60, 2028, 3, 1));
    CHECK(date(356, 1800., 84600., 8., 2026, 356, 2026, 12, 22) && date(356, 80000., 11600., -80., 2026, 356, 2026, 12, 24));     /* the day changes at Greenwich */
    CHECK(date(0, 1800., 84600., 8., 2027, 0, 2026, 12, 31) && date(364, 80000., 11600., -80., 2026, 364, 2027, 1, 1) && date(364, 50000., 50000., 0., 2027, 1, 2026, 12, 31) && date(2, 50000., 50000., 0., 2026, 364, 2027, 1, 3));
    CHECK(date(170, 50000., 50000., 0., 2026, 357, 2026, 6, 20) && date(100, 3600., 43200., 174., 2026, 100, 2026, 4, 10) && date(100, 3600., 43200., -172., 2026, 100, 2026, 4, 11));      /* UTC+13 in New Zealand's summer, UTC-11 in Pago Pago */
}

static FrpFlight example(int k)
{
    FrpFlight f;
    frp_clear(&f);
    f.used = f.done = 1; f.year = 2000 + k; f.month = 1 + k / 28 % 12; f.day = 1 + k % 28; snprintf(f.flight, sizeof f.flight, "XP%d", k); strcpy(f.from, "EDDF"); strcpy(f.to, "OMDB");
    f.out = 36000.; f.off = 36900.; f.on = 57600.; f.in = 58000.; f.block_s = 22000.; f.air_s = 20700.; f.fpm = -100. - k; f.g = 1.18; f.side = -0.04; f.landings = 1.;
    return f;
}
static void test_file(const char *folder)
{
    static FrpBook b, c;
    char path[600], line[FRP_LINE], bad[FRP_LINE + 8], *text;
    FrpFlight f = example(0), g;
    FILE *file;
    long size;
    CHECK(frp_write(line, sizeof line, &f) && !strncmp(line, "1;2000-01-01;XP0;EDDF;;OMDB;;0;10:00:00;10:15:00;16:00:00;16:06:40;366;345;;;", 77) && strstr(line, ";1;0;-100;1.18;;;0.0;"));
    CHECK(frp_read(line, &g) && !strcmp(g.flight, "XP0") && g.fpm == -100. && near(g.g, 1.18, 1e-9) && g.on == 57600. && frp_value(&g, 4) == 366. && isnan(g.past) && isnan(g.fuel_out) && g.landings == 1.);
    for (const char *const *t = (const char *const[]){"", "1", "2;2026-01-01;XP0", "1;;;;;;;", ";;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;;", NULL}; *t; ++t) CHECK(!frp_read(*t, &g));
    snprintf(bad, sizeof bad, "%sx", line); CHECK(!frp_read(bad, &g)); snprintf(bad, sizeof bad, "%s;", line); CHECK(!frp_read(bad, &g));
    snprintf(bad, sizeof bad, "%s", line); bad[0] = '2'; CHECK(!frp_read(bad, &g)); bad[0] = '1'; bad[7] = '7'; CHECK(!frp_read(bad, &g)); snprintf(bad, sizeof bad, "%s", line); bad[28] = 'x'; CHECK(!frp_read(bad, &g));
    CHECK(!frp_write(line, 40, &f)); FRP_TEXT(f.flight, "A;B\n\xc3\xa4"); CHECK(!strcmp(f.flight, "A B   ")); FRP_TEXT(f.flight, "\"XP, 1\""); CHECK(!strcmp(f.flight, " XP, 1 "));     /* a quotation mark would open a text in a spreadsheet */

    for (int k = 0; k < 201; ++k) { f = example(k); frp_book_add(&b, &f); }
    CHECK(b.n == 200 && !strcmp(b.flight[0].flight, "XP1") && b.id[199] == 201 && b.minutes == 200. * 366. && b.landings == 200. && near(b.mean_fpm, -200.5, 1e-6));
    frp_book_remove(&b, 199); CHECK(b.n == 199 && !strcmp(b.flight[198].flight, "XP199")); f = example(500); frp_book_add(&b, &f); CHECK(b.id[199] == 202);
    frp_book_remove(&b, 10); CHECK(b.n == 199 && !strcmp(b.flight[9].flight, "XP10") && !strcmp(b.flight[10].flight, "XP12") && b.id[10] == 13 && b.minutes == 199. * 366.);
    f = example(500); f.out += 0.7; f.off += 0.4; f.on += 60.; f.fpm = -700.; frp_book_add(&b, &f); CHECK(b.n == 199 && b.id[198] == 203 && b.flight[198].fpm == -700.);     /* loaded and landed again: one flight */
    f = example(500); f.out = f.off = NAN; frp_book_add(&b, &f); f.on += 300.; frp_book_add(&b, &f); CHECK(b.n == 200 && b.id[199] == 205 && b.id[198] == 204);                   /* begun in the air: each landing */

    for (int air = 0; air < 2; ++air) {                         /* deleted: the page does not show it any more, but the flight that has begun */
        frp_reset(&r); r.now = r.last = f = example(7); if (air) r.now.off = r.last.off = r.now.out = r.last.out = f.out = f.off = NAN;
        g = f; g.on += 90.; frp_forget(&r, &g); CHECK(r.last.used && r.now.used); f.on += 0.6; frp_forget(&r, &f); CHECK(!r.last.used && !r.now.used && frp_state(&r) == FRP_NONE);
        r.last = f; r.now = example(8); r.now.done = 0; frp_forget(&r, &f); CHECK(!r.last.used && r.now.used);
    }

    snprintf(path, sizeof path, "%s/logbook", folder);
    file = fopen(path, "wb"); assert(file);                     /* made on Windows, with lines that are not ours, the last one without its end */
    frp_write(line, sizeof line, &(FrpFlight){0}); f = example(1); frp_write(line, sizeof line, &f);
    fprintf(file, "%s\r\n# my own note\r\n%s\r\n2;from;a;later;version\r\n\r\n", frp_title, line); f = example(2); frp_write(line, sizeof line, &f); fprintf(file, "%s\r\nbroken", line); fclose(file);
    file = fopen(path, "rb"); CHECK(frp_book_read(&c, file) && c.n == 2 && c.odds == 3); fclose(file);
    f = example(3); frp_book_add(&c, &f); file = fopen(path, "wb"); frp_book_write(&c, file); fclose(file);
    file = fopen(path, "rb"); fseek(file, 0, SEEK_END); size = ftell(file); rewind(file); text = calloc(1, (size_t)size + 1); CHECK(fread(text, 1, (size_t)size, file) == (size_t)size); fclose(file);
    {   /* the title, then every line where it stood */
        char *at = text;
        static const char *const order[] = {"# A380X logbook", "# my own note", ";XP1;", "2;from;a;later;version", ";XP2;", "broken", ";XP3;"};
        for (int i = 0; i < 7; ++i) { char *end = strchr(at, '\n'), *found = strstr(at, order[i]); CHECK(end && found && found < end); if (end) at = end + 1; }
        CHECK(!*at);
    }
    free(text); frp_book_free(&c); CHECK(!c.n && !c.odds);
    file = fopen(path, "rb"); CHECK(frp_book_read(&c, file) && c.n == 3 && c.odds == 3); fclose(file); frp_book_free(&c);

    file = fopen(path, "wb"); for (int i = 0; i < 5000; ++i) fputc(i & 255, file); fclose(file);          /* not a logbook */
    file = fopen(path, "rb"); CHECK(!frp_book_read(&c, file)); fclose(file); frp_book_free(&c);
    file = fopen(path, "wb"); for (int i = 0; i <= FRP_ODD; ++i) fputs("a line\n", file); fclose(file);
    file = fopen(path, "rb"); CHECK(!frp_book_read(&c, file)); fclose(file); frp_book_free(&c);
    file = fopen(path, "wb"); fclose(file); file = fopen(path, "rb"); CHECK(frp_book_read(&c, file) && !c.n); fclose(file);
    remove(path);
}

int main(int argc, char **argv)
{
    runway(at_a, "09L", "27R", A_LAT, A_LON, 0., 0., 4000., 0., 0., 300., 60.); runway(at_a + 2, "09R", "27L", A_LAT, A_LON, 0., -400., 3600., -400., 0., 0., 45.);
    runway(at_b, "36", "18", B_LAT, B_LON, 0., 0., 0., 3000., 0., 0., 45.);
    test_flight(); test_landings(); test_crossing(); test_metres(); test_blocked_pitot(); test_not_seen(); test_interruptions(); test_date(); test_file(argc > 1 ? argv[1] : ".");
    printf("flight report: %d of %d checks passed (%d fields, a flight takes %d bytes)\n", checks - failures, checks, FRP_TEXTS + FRP_NUMBERS, (int)sizeof(FrpFlight));
    return failures != 0;
}
