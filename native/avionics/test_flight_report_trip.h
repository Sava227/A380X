/* SPDX-License-Identifier: GPL-3.0-or-later
 * Whole flights for a380x_flight_report.inc without X-Plane: its datarefs, the FMS and the runways behind it. For
 * test_part_flight_report_adapter.c and for the page sessions of test_efb_adapter.c ("flight ..."), which say what
 * trip_ref is: the place of a dataref's value, `index` -1 for one that is no array. */
#ifndef A380X_TEST_FLIGHT_REPORT_TRIP_H
#define A380X_TEST_FLIGHT_REPORT_TRIP_H
#include "a380x_fms.h"
#include "a380x_xwb_btv.h"

static void trip_ref(const char *name, int index, double value);
static int fmsa_initialized = 1;
static A380XFms fmsa_fms;
const A380XFmsOutputs *a380x_fms_outputs(const A380XFms *f) { return &f->out; }
static struct { XwbAirport apt; } btva;
static const char *trip_known;                                  /* the airport brake to vacate has on the approach, when it is not where the aircraft lands */
static double trip_lean;                                        /* degrees: X-Plane's Y axis against "up", more the further its scenery's origin is away */
void XPLMWorldToLocal(double lat, double lon, double alt, double *x, double *y, double *z)
{
    *x = (lat - 50.) * 1e5 + alt * sin(trip_lean * 0.017453292519943295); *y = alt * cos(trip_lean * 0.017453292519943295); *z = (lon - 8.) * 1e5;
}
#include "a380x_flight_report.inc"

static struct {
    double t, zulu, lat, lon, hdg, kt, fpm, pitch, bank, g, wind, wind_kt, fuel;
    int ground, brake, engines, door, takeoff;
} trip;
typedef struct {
    const char *flight, *from, *to; int to_rwy, ld_rwy;         /* runways: 2 * number + end, in the order of trip_airports */
    double hours, fpm, g, past, side, kt, vapp, pitch, bank, wind, wind_kt; int bounces;
} Trip;

/* ---- Airports: the threshold of the first end, its true heading, length, both displaced thresholds, width ---- */
static const struct { const char *icao, *id[2]; double lat, lon, hdg, len, disp[2], width; } trip_airports[] = {
    {"EDDF", {"25C", "07C"}, 50.04509, 8.58699, 249.6, 4000., {0., 0.}, 60.}, {"EDDF", {"25L", "07R"}, 50.04010, 8.58670, 249.6, 4000., {0., 0.}, 45.},
    {"OMDB", {"30L", "12R"}, 25.24162, 55.38900, 301.3, 4447., {0., 450.}, 60.}, {"OMDB", {"30R", "12L"}, 25.24660, 55.38250, 301.3, 4000., {0., 0.}, 60.},
    {"EGLL", {"27L", "09R"}, 51.46495, -0.43412, 269.7, 3658., {0., 307.}, 50.}, {"EGLL", {"27R", "09L"}, 51.47767, -0.43326, 269.7, 3902., {0., 306.}, 50.}};
static void trip_place(double lat, double lon, double e, double n, double *to_lat, double *to_lon)     /* so many metres east and north of lat, lon */
{
    double x = 0., y = 0., la = lat, lo = lon;
    for (int i = 0; i < 4; ++i) { la += (n - y) / 111200.; lo += (e - x) / 111320. / cos(lat * FRP_RAD); frp_xy(la, lo, lat, lon, &x, &y); }
    *to_lat = la; *to_lon = lo;
}
static void trip_airport(const char *icao)                      /* brake to vacate has loaded it */
{
    XwbAirport *a = &btva.apt;
    (void)xwb_find_end;                                         /* the header's one function that would be unused here */
    memset(a, 0, sizeof *a); snprintf(a->icao, sizeof a->icao, "%s", icao);
    for (size_t i = 0; i < sizeof trip_airports / sizeof *trip_airports; ++i) {
        double n = trip_airports[i].len * cos(trip_airports[i].hdg * FRP_RAD), e = trip_airports[i].len * sin(trip_airports[i].hdg * FRP_RAD);
        if (strcmp(trip_airports[i].icao, icao)) continue;
        a->rwy[a->n_rwys][0].lat = trip_airports[i].lat; a->rwy[a->n_rwys][0].lon = trip_airports[i].lon;
        trip_place(trip_airports[i].lat, trip_airports[i].lon, e, n, &a->rwy[a->n_rwys][1].lat, &a->rwy[a->n_rwys][1].lon);
        for (int k = 0; k < 2; ++k) { snprintf(a->rwy[a->n_rwys][k].id, 8, "%s", trip_airports[i].id[k]); a->rwy[a->n_rwys][k].disp = trip_airports[i].disp[k]; }
        a->rwy_width[a->n_rwys++] = trip_airports[i].width;
    }
}
/* The main wheels `past` metres behind the threshold of a runway of the loaded airport and `side` metres right of its centre line. */
static void trip_put(int rwy, double past, double side)
{
    int k = rwy & 1;
    double dx, dy, n, a = past + btva.apt.rwy[rwy / 2][k].disp + FRP_WHEELS_M, lat = btva.apt.rwy[rwy / 2][k].lat, lon = btva.apt.rwy[rwy / 2][k].lon;
    frp_xy(btva.apt.rwy[rwy / 2][!k].lat, btva.apt.rwy[rwy / 2][!k].lon, lat, lon, &dx, &dy); n = hypot(dx, dy); dx /= n; dy /= n;
    trip_place(lat, lon, a * dx + side * dy, a * dy - side * dx, &trip.lat, &trip.lon);
    trip.hdg = fmod(atan2(dx, dy) / FRP_RAD + (trip.lon - lon) * sin(lat * FRP_RAD) + 360., 360.);
}

/* ---- Frames ---- */
static void trip_show(double dt)                                /* `dt` later it is at trip.lat, trip.lon */
{
    double v = trip.kt * FRP_KT, up = trip.fpm / 196.850394, lean = trip_lean * FRP_RAD;
    trip.t += dt; trip.zulu = fmod(trip.zulu + dt, 86400.);
    trip_ref("sim/time/total_flight_time_sec", -1, trip.t); trip_ref("sim/time/zulu_time_sec", -1, trip.zulu); trip_ref("sim/time/local_time_sec", -1, fmod(trip.zulu + 3600., 86400.));
    trip_ref("sim/flightmodel/position/latitude", -1, trip.lat); trip_ref("sim/flightmodel/position/longitude", -1, trip.lon); trip_ref("sim/flightmodel/position/true_psi", -1, trip.hdg);
    trip_ref("sim/flightmodel/failures/onground_any", -1, trip.ground); trip_ref("sim/flightmodel/position/groundspeed", -1, v); trip_ref("sim/cockpit2/gauges/indicators/airspeed_kts_pilot", -1, trip.kt);
    trip_ref("sim/flightmodel/position/local_vx", -1, v * cos(lean) + up * sin(lean)); trip_ref("sim/flightmodel/position/local_vy", -1, up * cos(lean) - v * sin(lean)); trip_ref("sim/flightmodel/position/local_vz", -1, 0.);
    trip_ref("sim/flightmodel/position/true_theta", -1, trip.pitch); trip_ref("sim/flightmodel/position/true_phi", -1, trip.bank); trip_ref("sim/flightmodel/forces/g_nrml", -1, trip.g);
    trip_ref("sim/weather/aircraft/wind_now_direction_degt", -1, trip.wind); trip_ref("sim/weather/aircraft/wind_now_speed_msc", -1, trip.wind_kt * FRP_KT);
    trip_ref("sim/flightmodel/weight/m_fuel_total", -1, trip.fuel); trip_ref("sim/flightmodel/weight/m_total", -1, 368000. + trip.fuel);
    trip_ref("sim/flightmodel/controls/parkbrake", -1, trip.brake); trip_ref("sim/flightmodel2/misc/door_open_ratio", 1, trip.door);
    for (int i = 0; i < 4; ++i) trip_ref("sim/flightmodel/engine/ENGN_running", i, i < trip.engines);
    frpa_update(trip.takeoff);
}
static void trip_frame(double dt)                               /* it goes straight on: that is another true heading at every meridian */
{
    double d = trip.kt * FRP_KT * dt, lon = trip.lon;
    trip_place(trip.lat, trip.lon, d * sin(trip.hdg * FRP_RAD), d * cos(trip.hdg * FRP_RAD), &trip.lat, &trip.lon);
    trip.hdg += (trip.lon - lon) * sin(trip.lat * FRP_RAD);
    trip_show(dt);
}
static void trip_run(double seconds, double knots_a_second, double fps)
{
    for (int n = (int)lround(seconds * fps); n > 0; --n) { trip.kt = fmax(trip.kt + knots_a_second / fps, 0.); trip_frame(1. / fps); }
}
static void trip_fms(const char *flight, const char *from, const char *to, double vapp)
{
    A380XFmsOutputs *o = &fmsa_fms.out;
    o->valid = 1; o->approach_vapp_knots = vapp; o->dest_pos_valid = 0;
    snprintf(o->flight_number, sizeof o->flight_number, "%s", flight); snprintf(o->origin, sizeof o->origin, "%s", from); snprintf(o->destination, sizeof o->destination, "%s", to);
    for (size_t i = 0; i < sizeof trip_airports / sizeof *trip_airports; ++i)
        if (!strcmp(trip_airports[i].icao, to)) { o->dest_pos_valid = 1; o->dest_lat_deg = trip_airports[i].lat; o->dest_lon_deg = trip_airports[i].lon; }
}

/* ---- A flight in its parts ---- */
static void trip_gate(const Trip *f, double zulu, double fuel)  /* parked at `from`, another flight is loaded */
{
    double t = trip.t;
    memset(&trip, 0, sizeof trip);
    trip.t = t; trip.zulu = zulu; trip.fuel = fuel; trip.g = 1.; trip.ground = trip.brake = trip.door = 1;
    trip_airport(f->from); trip_put(f->to_rwy, -2100., 700.);
    frpa_new_flight();
    trip_fms(f->flight, f->from, f->to, 0.); trip_run(20., 0., 2.);
}
static void trip_out(void)                                      /* pushed back, the engines started, to the runway */
{
    trip.door = 0; trip.brake = 0; trip_run(5., 0.5, 10.); trip_run(60., 0., 2.); trip.kt = 0.; trip.brake = 1; trip.engines = 4; trip_run(150., 0., 2.);
    trip.brake = 0; trip_run(20., 0.8, 5.); trip_run(240., 0., 2.); trip_run(8., -2., 5.);
}
static void trip_off(const Trip *f)                             /* the take-off and the climb */
{
    trip_put(f->to_rwy, 60., 0.); trip.takeoff = 1; trip_run(35., 4.4, 20.); trip.pitch = 11.; trip.ground = 0; trip.fpm = 1800.; trip_run(90., 0.8, 5.); trip.takeoff = 0;
}
static void trip_cruise(const Trip *f, double part)             /* `part` of the way to the final approach, 60 s before the touchdown */
{
    double lat, lon, ends[2];
    int n = (int)(f->hours * 60.);
    trip_airport(f->to); trip_put(f->ld_rwy, -f->kt * FRP_KT * 60., 0.); ends[0] = trip.lat; ends[1] = trip.lon;
    trip_airport(f->from); trip_put(f->to_rwy, 12000., 0.); lat = trip.lat; lon = trip.lon;
    trip.kt = 480.; trip.fpm = 0.;
    for (int i = 1; i <= n * part; ++i) {
        trip.lat = lat + (ends[0] - lat) * i / n; trip.lon = lon + (ends[1] - lon) * i / n; trip.fuel -= 200.;
        trip_show(60.);
        if (i == n / 2) trip_airport(f->to);
    }
    trip_fms(f->flight, f->from, f->to, f->vapp);
}
static void trip_on(const Trip *f)                              /* final approach, touchdown, roll-out to 30 kt */
{
    trip_put(f->ld_rwy, f->past - f->kt * FRP_KT * 60., f->side); if (trip_known) trip_airport(trip_known);
    trip.kt = f->kt; trip.fpm = -720.; trip.pitch = 2.; trip.wind = f->wind; trip.wind_kt = f->wind_kt;
    trip_run(54., 0., 10.); trip.pitch = f->pitch; trip.bank = f->bank; trip.fpm = f->fpm; trip_run(6., 0., 60.);
    trip.ground = 1; trip.g = f->g; trip_run(0.5, 0., 60.); trip.g = 1.02;
    for (int i = 0; i < f->bounces; ++i) { trip_run(0.5, 0., 60.); trip.ground = 0; trip.fpm = 90.; trip_run(0.6, 0., 60.); trip.fpm = f->fpm * 0.6; trip_run(0.6, 0., 60.); trip.ground = 1; }
    trip.fpm = 0.; trip.pitch = 0.; trip.bank = 0.; trip.g = 1.; trip_run((f->kt - 30.) / 3.2, -3.2, 20.);
}
static void trip_in(void)                                       /* to the stand, engines off, a door opens */
{
    trip_run(200., 0., 2.); trip_run(20., -2., 5.); trip.brake = 1; trip_run(40., 0., 2.); trip.engines = 0; trip_run(30., 0., 2.); trip.door = 1; trip_run(10., 0., 2.);
}
/* A flight up to where it is: 1 off the stand, 2 in cruise, 3 landed, 4 parked. */
static void trip_fly(const Trip *f, double zulu, int stage)
{
    trip_gate(f, zulu, 12000. * f->hours + 14000.);
    trip_out(); if (stage < 2) return;
    trip_off(f); trip_cruise(f, stage == 2 ? 0.5 : 1.); if (stage < 3) return;
    trip_on(f); if (stage < 4) return;
    trip_in();
}
/* Flights that were flown on the days before: the logbook of somebody who flies once a day. */
static void trip_fill(int n)
{
    static const struct { const char *from, *to_rwy, *to, *ld_rwy; double block; } legs[] = {
        {"EGLL", "27L", "OMDB", "30L", 415.}, {"OMDB", "30R", "YSSY", "34L", 832.}, {"YSSY", "16R", "WSSS", "20C", 487.}, {"WSSS", "20R", "EGLL", "27R", 824.},
        {"EGLL", "27R", "KJFK", "22L", 471.}, {"KJFK", "31L", "EDDF", "25C", 438.}, {"EDDF", "25C", "OMDB", "30R", 372.}, {"OMDB", "30R", "EGLL", "27L", 444.}};
    static const struct { double fpm, g, past, side, pitch, bank; } landings[] = {
        {-142., 1.18, 412., 2.1, 4.4, -0.6}, {-96., 1.11, 655., -1.2, 5.1, 0.2}, {-214., 1.27, 380., 4.3, 3.9, 1.1}, {-168., 1.21, 520., -3.4, 4.6, -0.3},
        {-388., 1.44, 290., 6.2, 2.8, 2.4}, {-131., 1.16, 470., 0.4, 4.8, 0.1}, {-655., 1.93, 210., -7.5, 1.9, -2.2}, {-187., 1.22, 440., 1.7, 4.2, 0.5}, {-249., 1.31, 610., -2.6, 3.7, -0.9}};
    for (int i = 0; i < n; ++i) {
        FrpFlight f;
        int leg = i % 8, day = (int)frpa_get(FRPR_DAY) - n + i, k = i % 9;
        FrpIn date = {.zulu_s = 40000.};
        frp_date(&date, (day % 365 + 365) % 365, 40000., 2026 - (day < 0), 180); frp_clear(&f);
        f.used = f.done = 1; f.year = date.year; f.month = date.month; f.day = date.day; f.cut = i % 23 == 11;
        snprintf(f.flight, sizeof f.flight, "XP%d", 201 + leg * 7); FRP_TEXT(f.from, legs[leg].from); FRP_TEXT(f.to_rwy, legs[leg].to_rwy); FRP_TEXT(f.to, legs[leg].to); FRP_TEXT(f.ld_rwy, legs[leg].ld_rwy);
        f.out = 21600. + leg * 4000. + k * 540.; f.off = f.out + 1020. + k * 30.; f.block_s = legs[leg].block * 60. + k * 120.; f.air_s = f.block_s - 1700.;
        f.on = fmod(f.off + f.air_s, 86400.); f.in = fmod(f.out + f.block_s, 86400.);
        f.fuel_out = 15000. + legs[leg].block * 205.; f.fuel_in = 11200. + k * 310.; f.to_roll = 2140. + k * 57.; f.to_ias = 158. + k; f.to_gw = 366000. + f.fuel_out; f.gw = 366300. + f.fuel_in;
        f.landings = 1.; f.bounces = landings[k].fpm < -600.; f.fpm = landings[k].fpm; f.g = landings[k].g; f.past = landings[k].past; f.side = landings[k].side; f.pitch = landings[k].pitch; f.bank = landings[k].bank;
        f.ias = 136. + k; f.vapp = 138.; f.head = 4. + k; f.cross = 6. - 2. * k; f.roll = 1480. + 40. * k; f.lda = 3658.; f.width = k == 1 ? 23. : 50.; f.disp = 0.;
        if (f.cut) f.out = f.off = f.fuel_out = f.to_roll = f.to_ias = f.to_gw = NAN;            /* begun in the air */
        frp_book_add(&frpa.book, &f);
    }
    frpa.unsaved = 1;
}
/* "new": another flight is loaded; "fill 40": so many flights in the logbook; "out", "air", "landed" or "in", then the vertical
 * speed, the load, the metres behind the threshold, those right of the centre line, the bounces and the runway (2 = 30R, 1 = 12R
 * with a threshold 450 m inside, -1 = 30R, but nobody knows it): EDDF to OMDB, up to there. */
static int trip_command(const char *text)
{
    static const char *const stages[] = {"out", "air", "landed", "in"};
    Trip f = {"XP380", "EDDF", "OMDB", 0, 2, 6., -142., 1.18, 412., 2.1, 137., 138., 4.4, -0.6, 330., 9., 0};
    char word[16] = "";
    int n = 0;
    (void)sscanf(text, "%15s %n", word, &n);
    if (!strcmp(word, "new")) { frpa_new_flight(); return 1; }
    if (!strcmp(word, "fill")) { trip_fill(atoi(text + n)); return 1; }
    for (int i = 0; i < 4; ++i) if (!strcmp(word, stages[i])) {
        (void)sscanf(text + n, "%lf %lf %lf %lf %d %d", &f.fpm, &f.g, &f.past, &f.side, &f.bounces, &f.ld_rwy);
        trip_known = f.ld_rwy < 0 ? "EGLL" : NULL; if (f.ld_rwy < 0) f.ld_rwy = 2;
        trip_fly(&f, 29000., i + 1);
        return 1;
    }
    return 0;
}
#endif
