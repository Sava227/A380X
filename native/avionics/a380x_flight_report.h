/* SPDX-License-Identifier: GPL-3.0-or-later
 * Flight report and logbook (docs/FLIGHT_REPORT.md): the times OUT, OFF, ON and IN, the take-off, the landing, and the list of
 * the last flights with its file. No X-Plane calls: a380x_flight_report.inc feeds it every frame and keeps the file.
 *
 * A flight goes from OUT to IN; touch-and-goes and full stops in between are landings of the same flight, and the numbers are
 * those of the last one. Nothing is measured in replay or paused, and what the clock does meanwhile does not count. An aircraft
 * that was moved by hand goes on from its new place, and its flight is marked (cut); so is one that took off while the plugin was
 * switched off. Frp is plain data without pointers: a copy that was saved goes on where it was.
 */
#ifndef A380X_FLIGHT_REPORT_H
#define A380X_FLIGHT_REPORT_H

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FRP_FLIGHTS = 200, FRP_ODD = 400, FRP_LINE = 400 };
enum { FRP_NONE, FRP_OUT, FRP_AIR, FRP_DOWN, FRP_IN };          /* frp_state: no flight, before the take-off, flying, landed, complete */
enum { FRP_CHANGED = 1, FRP_LANDED = 2, FRP_DONE = 4 };         /* frp_update; DONE: Frp.last is for the logbook */
enum { FRP_UNKNOWN, FRP_SMOOTH, FRP_NORMAL, FRP_FIRM, FRP_HARD };   /* frp_rating */
#define FRP_RAD 0.017453292519943295
#define FRP_KT 0.514444
#define FRP_WHEELS_M 5.0         /* the main wheels are so far behind the position X-Plane gives */
#define FRP_GAP_S 120.0          /* the flight clock jumped, if the time of day did not go on with it */
#define FRP_SEEN_S 5.0           /* nobody looked for longer: the plugin was switched off */
#define FRP_FLY_S 10.0           /* so long off the ground: it flies, and what comes next is a landing */
#define FRP_BOUNCE_S 8.0         /* back on the runway within this: the same landing */
#define FRP_HOP_S 0.5            /* off the ground for less: only the gear works */
#define FRP_LOAD_S 2.0           /* the load is watched so long after a contact */
#define FRP_LOAD_LAG_S 0.06      /* it is that of about an eighth of a second, as in an aircraft's recorder: a jolt of X-Plane's gear in one frame is none */
#define FRP_STILL_S 5.0

typedef struct { char name[8]; double lat0, lon0, lat1, lon1, disp, width; } FrpRunway;   /* the end the landing comes from, the other one; metres */

typedef struct {
    double t, zulu_s; int year, month, day;                     /* X-Plane's flight clock; UTC: second of the day, date */
    int live;                                                   /* 0: replay, paused */
    double lat, lon, hdg_deg;                                   /* true heading */
    int on_ground, crashed, brake, door_open, engines, takeoff_power;   /* brake: the parking brake is set; engines: how many run */
    double gs_kt, ias_kt, vs_fpm, pitch, bank, g, wind_deg, wind_kt, fuel_kg, gw_kg;
    const char *flight, *from, *to; double to_m, vapp_kt;       /* the FMS ("", NAN: nothing); metres to its destination */
    const char *icao; const FrpRunway *runway; int runways;     /* the airport whose runways are known, each in both directions */
} FrpIn;

typedef struct {                                                /* NAN: not known */
    int used, done, cut;                                        /* cut: moved, loaded or begun in the air */
    int year, month, day;
    char flight[12], from[8], to[8], to_rwy[8], ld_rwy[8];
    double out, off, on, in, block_s, air_s, fuel_out, fuel_in; /* UTC, seconds of the day; measured with the flight clock */
    double to_roll, to_ias, to_gw, landings, bounces;
    double fpm, g, pitch, bank, side, past, ias, vapp, head, cross, roll, gw, lda, width, disp;     /* side +: right of the centre line; past: behind
                                   the threshold; cross +: from the right; lda: from the threshold to the end; disp: the runway before the threshold */
} FrpFlight;

typedef struct {
    FrpFlight now, last;                                        /* last: the last finished one */
    double t, zulu, lat, lon, fuel, load, to_m;                 /* the last live call */
    int started, live, ground, lifted, flying, moving, engines_ran, rolling, stopping, open;
    double track;                                               /* the way over the ground, degrees */
    double air_s, ground_s, down_s, hit_s, move_s, still_s, roll;   /* seconds since: wheels off, wheels on, first contact, last contact ... */
    double vs_air, lift_at, touch_at, move_at, still_at, move_fuel, still_fuel;
    double lift_roll, lift_ias, lift_gw, lift_lat, lift_lon, lift_hdg, lift_track;
    double at_lat, at_lon, at_hdg, at_track, at_wind, at_wind_kt, at_to_m;      /* the touchdown, until its runway is found (open) */
    char lift_icao[8], lift_rwy[8], at_icao[8], tried[8];
} Frp;

/* ---- The numbers of a flight, in the order of the file and of the tablet's frame ---- */
enum { FRP_TIME = -1, FRP_MINUTES = -2 };
static const struct { const char *name; size_t at; int digits; } frp_numbers[] = {
#define FRP_AT(name, member, digits) {name, offsetof(FrpFlight, member), digits}
    FRP_AT("OUT", out, FRP_TIME), FRP_AT("OFF", off, FRP_TIME), FRP_AT("ON", on, FRP_TIME), FRP_AT("IN", in, FRP_TIME),
    FRP_AT("block min", block_s, FRP_MINUTES), FRP_AT("flight min", air_s, FRP_MINUTES), FRP_AT("fuel OUT kg", fuel_out, 0), FRP_AT("fuel IN kg", fuel_in, 0),
    FRP_AT("take-off roll m", to_roll, 0), FRP_AT("lift-off kt", to_ias, 0), FRP_AT("take-off kg", to_gw, 0),
    FRP_AT("landings", landings, 0), FRP_AT("bounces", bounces, 0), FRP_AT("ft/min", fpm, 0), FRP_AT("g", g, 2),
    FRP_AT("pitch", pitch, 1), FRP_AT("bank", bank, 1), FRP_AT("right of centre line m", side, 1), FRP_AT("behind threshold m", past, 0),
    FRP_AT("touchdown kt", ias, 0), FRP_AT("VAPP kt", vapp, 0), FRP_AT("headwind kt", head, 0), FRP_AT("wind from the right kt", cross, 0),
    FRP_AT("roll-out m", roll, 0), FRP_AT("landing kg", gw, 0), FRP_AT("runway m", lda, 0), FRP_AT("runway width m", width, 0),
    FRP_AT("runway before threshold m", disp, 0)
#undef FRP_AT
};
enum { FRP_NUMBERS = sizeof frp_numbers / sizeof *frp_numbers, FRP_TEXTS = 8 };       /* before them: 1, date, flight, from, runway, to, runway, cut */

static double *frp_number(FrpFlight *f, int k) { return (double *)((char *)f + frp_numbers[k].at); }
static void frp_clear(FrpFlight *f)
{
    memset(f, 0, sizeof *f);
    for (int k = 0; k < FRP_NUMBERS; ++k) *frp_number(f, k) = NAN;
    f->block_s = f->air_s = f->landings = f->bounces = 0.;
}
static void frp_reset(Frp *r) { memset(r, 0, sizeof *r); frp_clear(&r->now); frp_clear(&r->last); }

/* Whole minutes from one time to the other, as they are read from the page: 10:04 to 12:05 is 2:01. When the time of day was
 * changed meanwhile, it stood on the ground in between, or the second time is missing: what was measured. */
static double frp_minutes(double from, double to, double measured_s)
{
    double clock = fmod(floor(to / 60.) - floor(from / 60.) + 1440., 1440.), measured = measured_s / 60.;
    return isnan(from) ? NAN : fabs(clock - measured) <= 1. + 0.02 * measured ? clock : floor(measured + 0.5);
}
/* What the page and the file show of number k. */
static double frp_value(const FrpFlight *f, int k)
{
    size_t at = frp_numbers[k].at;
    double v;
    if (at == offsetof(FrpFlight, block_s)) return frp_minutes(f->out, f->in, f->block_s);
    if (at == offsetof(FrpFlight, air_s)) return frp_minutes(f->off, f->on, f->air_s);
    v = *(const double *)((const char *)f + at);
    return frp_numbers[k].digits == FRP_TIME ? floor(v) : v;
}
static int frp_state(const Frp *r)
{
    return !r->now.used ? FRP_NONE : r->now.done ? FRP_IN : r->flying ? FRP_AIR : !isnan(r->now.on) ? FRP_DOWN : FRP_OUT;
}
static double frp_far(double lat0, double lon0, double lat1, double lon1)      /* metres over the globe */
{
    double a = sin((lat1 - lat0) * FRP_RAD / 2.), b = sin((lon1 - lon0) * FRP_RAD / 2.);
    return 2. * 6371000. * asin(sqrt(fmin(a * a + cos(lat0 * FRP_RAD) * cos(lat1 * FRP_RAD) * b * b, 1.)));
}
static int frp_way(const Frp *r)                                /* percent of the way from the take-off to the destination, -1: not known */
{
    double from = frp_far(r->lift_lat, r->lift_lon, r->lat, r->lon);
    return isnan(r->now.off) || isnan(r->to_m) ? -1 : (int)(100. * from / fmax(from + r->to_m, 1.));
}
static int frp_rating(double fpm, double g)                     /* as the page shows them: whole feet per minute, hundredths of g */
{
    double sink = -floor(fpm + 0.5), load = floor(g * 100. + 0.5) / 100.;
    if (isnan(fpm)) return FRP_UNKNOWN;
    return sink >= 600. || load >= 2. ? FRP_HARD : sink >= 360. || load >= 1.6 ? FRP_FIRM : sink >= 180. || load >= 1.25 ? FRP_NORMAL : FRP_SMOOTH;
}

/* The UTC date. X-Plane has the day of the year at the aircraft's place, without a 29 February, and no year: it is the
 * computer's (its year and day of the year), but for the days around New Year. */
static void frp_date(FrpIn *in, int day, double local_s, int year, int yday)
{
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    double zone = remainder(local_s - in->zulu_s, 86400.);
    if (zone <= -36000. && in->lon > 0.) zone += 86400.;        /* UTC+13 and +14, not -11 and -10 */
    day += local_s - zone < 0. ? -1 : local_s - zone >= 86400. ? 1 : 0;
    day = (day % 365 + 365) % 365;
    in->year = year + (yday - day > 350) - (day - yday > 350);
    for (in->month = 1; in->month < 12 && day >= days[in->month - 1]; ++in->month) day -= days[in->month - 1];
    in->day = day + 1;
}

/* ---- Runways ---- */
/* Metres east and north of lat0, lon0 (WGS 84). A parallel is no straight line: without `bend` the middle of a long runway would
 * be half a metre beside its centre line at 50 degrees north. */
static void frp_xy(double lat, double lon, double lat0, double lon0, double *x, double *y)
{
    double p = lat0 * FRP_RAD, bend = tan(p) / 6378137.;
    double e = remainder(lon - lon0, 360.) * (111412.84 * cos(p) - 93.5 * cos(3. * p)), n = (lat - lat0) * (111132.95 - 559.85 * cos(2. * p) + 1.175 * cos(4. * p));
    *x = e - e * n * bend; *y = n + e * e * bend / 2.;
}
typedef struct { const FrpRunway *w; double past, side, lda, hdg; } FrpSpot;
/* The runway the aircraft is on and runs along; past, side: its main wheels. Where two cross, the way over the ground tells: 10 m
 * to the side are worth one degree. */
static int frp_spot(const FrpIn *in, double lat, double lon, double hdg, double track, FrpSpot *s)
{
    double best = 1e9;
    s->w = NULL;
    for (int i = 0; i < in->runways; ++i) {
        const FrpRunway *w = &in->runway[i];
        double dx, dy, px, py, n, along, side, course, off;
        frp_xy(w->lat1, w->lon1, w->lat0, w->lon0, &dx, &dy); frp_xy(lat, lon, w->lat0, w->lon0, &px, &py);
        px -= FRP_WHEELS_M * sin(hdg * FRP_RAD); py -= FRP_WHEELS_M * cos(hdg * FRP_RAD);
        n = hypot(dx, dy); course = atan2(dx, dy) / FRP_RAD; off = fabs(remainder(track - course, 360.));
        if (!(n > 300.) || off > 30.) continue;
        along = (px * dx + py * dy) / n; side = (px * dy - py * dx) / n;
        if (!(along > -500. && along < n + 100. && fabs(side) < 60. && fabs(side) + 10. * off < best)) continue;
        best = fabs(side) + 10. * off;
        *s = (FrpSpot){w, along - w->disp, side, n - w->disp, course};
    }
    return s->w != NULL;
}
static int frp_near(const FrpIn *in, double lat, double lon)    /* the airport whose runways are known is here */
{
    double x, y;
    for (int i = 0; i < in->runways; ++i) { frp_xy(in->runway[i].lat0, in->runway[i].lon0, lat, lon, &x, &y); if (hypot(x, y) < 5000.) return 1; }
    return 0;
}

/* ---- One flight ---- */
static void frp_text(char *to, size_t n, const char *from)      /* fit for a line of the file, and for a spreadsheet */
{
    snprintf(to, n, "%s", from ? from : "");
    for (char *c = to; *c; ++c) if (*c == ';' || *c == '"' || *c < ' ' || *c > '~') *c = ' ';
}
#define FRP_TEXT(to, from) frp_text(to, sizeof(to), from)

/* Flight number, origin and destination follow the FMS until the take-off; in the air only what is still missing and a new
 * destination. The FMS forgets its plan after the landing. */
static void frp_names(FrpFlight *f, const FrpIn *in)
{
    int before = isnan(f->off);
    if (in->flight[0] && (before || !f->flight[0])) FRP_TEXT(f->flight, in->flight);
    if (in->from[0] && (before || !f->from[0])) FRP_TEXT(f->from, in->from);
    if (in->to[0] && isnan(f->on)) FRP_TEXT(f->to, in->to);
}
static void frp_begin(Frp *r, const FrpIn *in)
{
    frp_clear(&r->now);
    r->now.used = 1; r->now.year = in->year; r->now.month = in->month; r->now.day = in->day;
    r->engines_ran = r->open = 0;
}
/* Not a flight after all: it only taxied, crashed, was put on the ground by hand, or nobody saw it land. The page shows the last one again. */
static void frp_drop(Frp *r) { r->now = r->last; r->flying = r->stopping = r->open = 0; }
static void frp_finish(Frp *r) { r->now.done = 1; r->last = r->now; r->open = 0; }

static void frp_wind(Frp *r, double runway_deg)
{
    double from = (r->at_wind - runway_deg) * FRP_RAD;
    r->now.head = r->at_wind_kt * cos(from); r->now.cross = r->at_wind_kt * sin(from);
}
/* The runway of the touchdown. An airport can be loaded after it: a diversion, another airport on the airport map. */
static void frp_find_runway(Frp *r, const FrpIn *in)
{
    FrpFlight *f = &r->now;
    FrpSpot s;
    snprintf(r->tried, sizeof r->tried, "%s", in->icao);
    if (frp_spot(in, r->at_lat, r->at_lon, r->at_hdg, r->at_track, &s)) {
        FRP_TEXT(f->ld_rwy, s.w->name); f->past = s.past; f->side = s.side; f->lda = s.lda; f->width = s.w->width; f->disp = s.w->disp;
        frp_wind(r, s.hdg); r->open = 0;
    } else if (!frp_near(in, r->at_lat, r->at_lon)) return;
    FRP_TEXT(r->at_icao, in->icao);
    if (!isnan(f->on)) FRP_TEXT(f->to, in->icao);
}
static void frp_touchdown(Frp *r, const FrpIn *in)
{
    FrpFlight *f = &r->now;
    ++f->landings; f->bounces = 0.; f->on = f->roll = f->past = f->side = f->lda = f->width = f->disp = NAN; f->ld_rwy[0] = 0;
    f->fpm = r->vs_air; f->g = r->load; f->pitch = in->pitch; f->bank = in->bank; f->ias = in->ias_kt; f->vapp = in->vapp_kt; f->gw = in->gw_kg;
    r->touch_at = in->zulu_s; r->down_s = r->hit_s = r->roll = 0.; r->stopping = r->open = 1;
    r->at_lat = in->lat; r->at_lon = in->lon; r->at_hdg = in->hdg_deg; r->at_track = r->track; r->at_wind = in->wind_deg; r->at_wind_kt = in->wind_kt;
    r->at_to_m = in->to_m; r->at_icao[0] = 0;
    frp_wind(r, r->track);
    frp_find_runway(r, in);
}
static void frp_lift_off(Frp *r, const FrpIn *in)
{
    FrpSpot s;
    if (r->lift_rwy[0]) return;
    if (frp_spot(in, r->lift_lat, r->lift_lon, r->lift_hdg, r->lift_track, &s)) FRP_TEXT(r->lift_rwy, s.w->name);
    if (r->lift_rwy[0] || frp_near(in, r->lift_lat, r->lift_lon)) FRP_TEXT(r->lift_icao, in->icao);
}
static void frp_airborne(Frp *r, const FrpIn *in)
{
    FrpFlight *f = &r->now;
    if (!f->used || f->done) { frp_begin(r, in); f->cut = !r->lifted; frp_names(f, in); }       /* OUT was not seen, or it was loaded in the air */
    r->flying = 1; r->stopping = r->open = 0; f->air_s += r->air_s;
    if (!isnan(f->on)) { f->on = NAN; f->to[0] = 0; }                                           /* off again after a full stop: to wherever the FMS says now */
    if (!r->lifted || !isnan(f->off)) return;                                                   /* not the first take-off of the flight */
    frp_lift_off(r, in);
    f->off = r->lift_at; f->to_roll = r->lift_roll; f->to_ias = r->lift_ias; f->to_gw = r->lift_gw;
    FRP_TEXT(f->to_rwy, r->lift_rwy); if (r->lift_icao[0]) FRP_TEXT(f->from, r->lift_icao);
}
static void frp_landed(Frp *r)                                  /* the roll-out is over */
{
    r->now.on = r->touch_at; r->now.air_s -= r->down_s; r->flying = 0;
    if (r->at_icao[0]) FRP_TEXT(r->now.to, r->at_icao);
    else if (r->at_to_m > 10000.) r->now.to[0] = 0;             /* somewhere else than planned */
}

/* Every frame: FRP_CHANGED and what happened. */
static int frp_update(Frp *r, const FrpIn *in)
{
    FrpFlight *f = &r->now;
    double gap = in->t - r->t, ms = in->gs_kt * FRP_KT, dt, x, y;
    int before = frp_state(r), event = 0, moved, still;
    if (!in->live || !isfinite(in->t + in->lat + in->lon + in->gs_kt + in->vs_fpm + in->ias_kt + in->hdg_deg)) { r->live = 0; return 0; }
    dt = r->live && gap >= 0. && (gap <= FRP_GAP_S || fabs(remainder(in->zulu_s - r->zulu - gap, 86400.)) < 2.) ? gap : 0.;
    frp_xy(in->lat, in->lon, r->lat, r->lon, &x, &y);
    moved = r->started && (hypot(x, y) > 2000. + 20. * ms * fmax(gap, 0.)                       /* 20: X-Plane flies up to 16 times as fast over the ground */
        || ((gap < 0. || gap > FRP_SEEN_S) && r->ground != in->on_ground));                     /* it landed or took off meanwhile: the numbers of now are not those of then */
    r->track = hypot(x, y) > 0.2 ? atan2(x, y) / FRP_RAD : in->hdg_deg;
    r->t = in->t; r->zulu = in->zulu_s; r->lat = in->lat; r->lon = in->lon; r->fuel = in->fuel_kg; r->to_m = in->to_m; r->live = 1;
    r->load = r->started && !moved && isfinite(r->load) ? r->load + (in->g - r->load) * (1. - exp(-dt / FRP_LOAD_LAG_S)) : in->g;
    if (!r->started || moved) {
        if (moved && f->used && !f->done) { f->cut = 1; event = FRP_CHANGED; if (r->flying && in->on_ground) frp_drop(r); }
        r->started = 1; r->ground = in->on_ground; r->lifted = r->moving = r->rolling = r->stopping = 0;
        r->air_s = r->ground_s = r->still_s = 0.; r->down_s = r->hit_s = 1e9; r->vs_air = in->vs_fpm;
        return event;
    }
    if (gap > FRP_SEEN_S) r->rolling = r->stopping = 0;         /* how far it rolled meanwhile is not known */
    if (in->crashed) {
        if (f->used && !f->done) { frp_drop(r); return FRP_CHANGED; }
        return 0;
    }
    if (r->ground) r->ground_s += dt; else r->air_s += dt;
    r->down_s += dt; r->hit_s += dt;
    if (f->used && !f->done) { f->block_s += dt; if (r->flying) f->air_s += dt; if (in->engines) r->engines_ran = 1; frp_names(f, in); }

    /* OUT: it moves with the parking brake released, pushed back or by itself. A finished flight makes room for the next one. */
    if (in->on_ground && !in->brake && in->gs_kt > 1.) {
        if (!r->moving) { r->moving = 1; r->move_s = 0.; r->move_at = in->zulu_s; r->move_fuel = in->fuel_kg; }
        r->move_s += dt;
        if (r->move_s >= 2. && (!f->used || f->done)) {
            frp_begin(r, in); frp_names(f, in);
            f->out = r->move_at; f->fuel_out = r->move_fuel; f->block_s = r->move_s;
        }
    } else r->moving = 0;

    /* the take-off roll begins where the thrust is set */
    if (in->on_ground && r->ground && !r->stopping) {
        if (!in->takeoff_power) r->rolling = 0; else if (!r->rolling && in->gs_kt < 40.) { r->rolling = 1; r->roll = 0.; }
    }
    if (r->rolling || r->stopping) r->roll += ms * dt;
    if (r->stopping && in->gs_kt < 40.) { f->roll = r->roll; r->stopping = 0; event |= FRP_CHANGED; }

    if (r->ground && !in->on_ground) {                          /* wheels off: perhaps only for a moment */
        r->ground = 0; r->air_s = 0.; r->lifted = 1;
        if (!r->flying) {
            r->lift_at = in->zulu_s; r->lift_roll = r->rolling ? r->roll : NAN; r->lift_ias = in->ias_kt; r->lift_gw = in->gw_kg;
            r->lift_lat = in->lat; r->lift_lon = in->lon; r->lift_hdg = in->hdg_deg; r->lift_track = r->track; r->lift_rwy[0] = r->lift_icao[0] = 0;
            frp_lift_off(r, in);
        }
    } else if (!r->ground && in->on_ground) {                   /* contact */
        r->ground = 1; r->ground_s = 0.;
        /* the same landing again: its hardest contact counts, the place is that of the first. Late in the roll-out only the gear does this */
        if (r->air_s < (r->down_s < 30. ? FRP_BOUNCE_S : r->stopping ? FRP_HOP_S : 0.)) {
            if (r->air_s >= FRP_HOP_S) ++f->bounces;
            f->fpm = fmin(f->fpm, r->vs_air); r->hit_s = 0.; event |= FRP_CHANGED;
        } else if (r->flying) { frp_touchdown(r, in); event |= FRP_CHANGED; }
    }
    if (!in->on_ground) r->vs_air = in->vs_fpm;                 /* in the frame of the contact the ground has already stopped the sink */
    if (in->on_ground && r->hit_s < FRP_LOAD_S) f->g = fmax(f->g, r->load);
    if (!r->ground && r->air_s >= (r->flying ? FRP_BOUNCE_S : FRP_FLY_S)) {
        r->rolling = r->stopping = 0;
        if (!r->flying && fmax(in->ias_kt, in->gs_kt) > 80.) frp_airborne(r, in);               /* one of both: a pitot tube can be blocked */
    }
    if (r->open && strcmp(r->tried, in->icao)) { frp_find_runway(r, in); event |= FRP_CHANGED; }
    if (r->flying && r->ground && f->landings > 0. && r->ground_s > FRP_STILL_S && fmin(in->ias_kt, in->gs_kt) < 60.) {
        frp_landed(r); event |= FRP_LANDED;
    }

    /* IN: it stands, and two of three are true: parking brake set, engines off, a door open */
    still = in->on_ground && in->gs_kt < 1. && (in->brake != 0) + !in->engines + (in->door_open != 0) >= 2;
    if (!still) r->still_s = 0.;
    else {
        if (r->still_s == 0.) { r->still_at = in->zulu_s; r->still_fuel = in->fuel_kg; }
        r->still_s += dt;
        if (r->still_s > FRP_STILL_S && f->used && !f->done && !r->flying) {
            if (!isnan(f->on)) { f->in = r->still_at; f->fuel_in = r->still_fuel; f->block_s -= r->still_s; frp_finish(r); event |= FRP_DONE; }
            else if (r->engines_ran || r->still_s > 1200.) frp_drop(r);                         /* back at a stand, or towed to another one */
        }
    }
    return event | (frp_state(r) != before ? FRP_CHANGED : 0);
}

/* The flight ends without IN: another one is loaded, or X-Plane quits. 1: it had landed, `flight` is for the logbook. */
static int frp_end(Frp *r, FrpFlight *flight)
{
    if (r->flying && r->ground && r->now.landings > 0.) frp_landed(r);
    if (!r->now.used || r->now.done || isnan(r->now.on)) return 0;
    r->now.fuel_in = r->fuel;
    frp_finish(r);
    *flight = r->now;
    return 1;
}

/* ---- One line of the file: "1;2026-12-23;XP380;EDDF;25C;OMDB;30L;0;08:12:40;..." An unknown number is empty. The decimal point
 * is a point in every language of the computer. ---- */
static void frp_put(char *b, size_t n, double v, int digits)
{
    static const long scale[] = {1, 10, 100};
    long k;
    int at;
    b[0] = 0;
    if (!isfinite(v) || fabs(v) > 1e7) return;
    if (digits == FRP_TIME) { k = (long)v % 86400; snprintf(b, n, "%02ld:%02ld:%02ld", k / 3600, k / 60 % 60, k % 60); return; }
    if (digits < 0) digits = 0;
    k = lround(fabs(v) * (double)scale[digits]);
    at = snprintf(b, n, "%s%ld", v < 0. && k ? "-" : "", k / scale[digits]);
    if (digits == 1) snprintf(b + at, n - (size_t)at, ".%ld", k % 10);
    if (digits == 2) snprintf(b + at, n - (size_t)at, ".%02ld", k % 100);
}
static int frp_get(const char *b, double *v, int digits)        /* 0: not as frp_put writes it */
{
    double k = 0., scale = 0.;
    int h, m, s, end = 0, minus;
    *v = NAN;
    if (!b[0]) return 1;
    if (digits == FRP_TIME) {
        if (sscanf(b, "%2d:%2d:%2d%n", &h, &m, &s, &end) != 3 || b[end] || end != 8 || h < 0 || h > 23 || m < 0 || m > 59 || s < 0 || s > 59) return 0;
        *v = h * 3600. + m * 60. + s;
        return 1;
    }
    b += minus = b[0] == '-';
    if (*b < '0' || *b > '9') return 0;
    for (; *b; ++b) {
        if (*b == '.' && scale == 0.) scale = 1.; else if (*b >= '0' && *b <= '9' && k < 1e9) { k = k * 10. + (*b - '0'); scale *= 10.; } else return 0;
    }
    *v = (minus ? -k : k) / (scale > 0. ? scale : 1.);
    return 1;
}
static int frp_write(char *line, size_t n, const FrpFlight *f)
{
    int at = snprintf(line, n, "1;%04d-%02d-%02d;%s;%s;%s;%s;%s;%d", f->year, f->month, f->day, f->flight, f->from, f->to_rwy, f->to, f->ld_rwy, f->cut);
    for (int k = 0; k < FRP_NUMBERS && at > 0 && (size_t)at < n; ++k) {
        char b[24];
        frp_put(b, sizeof b, frp_value(f, k), frp_numbers[k].digits);
        at += snprintf(line + at, n - (size_t)at, ";%s", b);
    }
    return at > 0 && (size_t)at < n;
}
static int frp_read(const char *line, FrpFlight *f)             /* 0: not a line of ours; it is kept as it is */
{
    char part[FRP_TEXTS + FRP_NUMBERS][24];
    int n = 0, end = 0;
    for (const char *c = line; ; ++c) {
        size_t k = strcspn(c, ";");
        if (n == FRP_TEXTS + FRP_NUMBERS || k >= sizeof part[0]) return 0;
        memcpy(part[n], c, k); part[n++][k] = 0; c += k;
        if (!*c) break;
    }
    if (n != FRP_TEXTS + FRP_NUMBERS || strcmp(part[0], "1") || (strcmp(part[7], "0") && strcmp(part[7], "1"))) return 0;
    if (strlen(part[2]) >= sizeof f->flight || strlen(part[3]) >= sizeof f->from || strlen(part[4]) >= sizeof f->to_rwy
        || strlen(part[5]) >= sizeof f->to || strlen(part[6]) >= sizeof f->ld_rwy) return 0;
    frp_clear(f);
    if (sscanf(part[1], "%4d-%2d-%2d%n", &f->year, &f->month, &f->day, &end) != 3 || part[1][end] || end != 10
        || f->month < 1 || f->month > 12 || f->day < 1 || f->day > 31) return 0;
    FRP_TEXT(f->flight, part[2]); FRP_TEXT(f->from, part[3]); FRP_TEXT(f->to_rwy, part[4]); FRP_TEXT(f->to, part[5]); FRP_TEXT(f->ld_rwy, part[6]);
    for (int k = 0; k < FRP_NUMBERS; ++k) if (!frp_get(part[FRP_TEXTS + k], frp_number(f, k), frp_numbers[k].digits)) return 0;
    f->block_s *= 60.; f->air_s *= 60.;
    if (isnan(f->landings)) f->landings = 0.;
    if (isnan(f->bounces)) f->bounces = 0.;
    f->used = f->done = 1; f->cut = part[7][0] == '1';
    return 1;
}

/* ---- The logbook ---- */
typedef struct {
    FrpFlight flight[FRP_FLIGHTS]; unsigned id[FRP_FLIGHTS], ids; int n;        /* the oldest first; an id is never used again */
    char *odd[FRP_ODD]; unsigned odd_id[FRP_ODD]; int odds;                     /* lines that are not ours: each stands before the flight with this id */
    double minutes, landings, mean_fpm;
} FrpBook;

static void frp_book_sum(FrpBook *b)
{
    double fpm = 0.;
    int known = 0;
    b->minutes = b->landings = 0.;
    for (int i = 0; i < b->n; ++i) {
        const FrpFlight *f = &b->flight[i];
        double block = frp_minutes(f->out, f->in, f->block_s);
        if (isfinite(block)) b->minutes += block;
        b->landings += f->landings;
        if (isfinite(f->fpm)) { fpm += f->fpm; ++known; }
    }
    b->mean_fpm = known ? fpm / known : NAN;
}
static int frp_same_time(double a, double b) { return isnan(a) ? isnan(b) : fabs(a - b) < 1.; }         /* the file has whole seconds */
static int frp_same_start(const FrpFlight *a, const FrpFlight *b)
{
    return a->year == b->year && a->month == b->month && a->day == b->day && frp_same_time(a->out, b->out) && frp_same_time(a->off, b->off);
}
static void frp_forget(Frp *r, const FrpFlight *f)              /* the pilot deleted it from the logbook: it is not shown as the last one either */
{
    int now = r->now.done && frp_same_start(&r->now, f) && frp_same_time(r->now.on, f->on);
    if (frp_same_start(&r->last, f) && frp_same_time(r->last.on, f->on)) frp_clear(&r->last);
    if (now) frp_clear(&r->now);
}
static void frp_book_remove(FrpBook *b, int i)
{
    size_t after = (size_t)(--b->n - i);
    memmove(b->flight + i, b->flight + i + 1, sizeof *b->flight * after); memmove(b->id + i, b->id + i + 1, sizeof *b->id * after);
    frp_book_sum(b);
}
static void frp_book_add(FrpBook *b, const FrpFlight *f)
{
    for (int i = isnan(f->out) && isnan(f->off) ? -1 : b->n - 1; i >= 0; --i) if (frp_same_start(&b->flight[i], f)) frp_book_remove(b, i);     /* a saved situation, flown to its end again */
    if (b->n == FRP_FLIGHTS) frp_book_remove(b, 0);
    b->flight[b->n] = *f; b->id[b->n++] = ++b->ids;
    frp_book_sum(b);
}
static void frp_book_free(FrpBook *b) { while (b->odds) free(b->odd[--b->odds]); memset(b, 0, sizeof *b); }

static const char frp_title[] = "# A380X logbook, one line for each flight (times UTC): 1;date;flight;from;runway;to;runway;interrupted";
/* 0: this is no logbook (or a broken one): it must not be written over. */
static int frp_book_read(FrpBook *b, FILE *file)
{
    static char line[1024];
    while (fgets(line, sizeof line, file)) {
        FrpFlight f;
        size_t n = strcspn(line, "\r\n");
        if (!line[n] && !feof(file)) return 0;
        line[n] = 0;
        if (!n || !strncmp(line, frp_title, 17)) continue;
        if (frp_read(line, &f)) { frp_book_add(b, &f); continue; }
        if (b->odds == FRP_ODD || !(b->odd[b->odds] = malloc(n + 1))) return 0;
        memcpy(b->odd[b->odds], line, n + 1); b->odd_id[b->odds++] = b->ids + 1;
    }
    return !ferror(file);
}
static void frp_book_write(const FrpBook *b, FILE *file)
{
    char line[FRP_LINE];
    int odd = 0;
    fputs(frp_title, file);
    for (int k = 0; k < FRP_NUMBERS; ++k) fprintf(file, ";%s", frp_numbers[k].name);
    fputc('\n', file);
    for (int i = 0; i <= b->n; ++i) {
        while (odd < b->odds && (i == b->n || b->odd_id[odd] <= b->id[i])) fprintf(file, "%s\n", b->odd[odd++]);
        if (i < b->n && frp_write(line, sizeof line, &b->flight[i])) fprintf(file, "%s\n", line);
    }
}

#endif
