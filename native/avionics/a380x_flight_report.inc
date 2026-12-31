/* SPDX-License-Identifier: GPL-3.0-or-later
 * Flight report and logbook, X-Plane's side of a380x_flight_report.h (docs/FLIGHT_REPORT.md): what the aircraft does in every
 * frame, the file Output/preferences/A380X-XP12_logbook.prf, and the flyPad's page (the part "report" of a380x_efb.h:
 * frame.report, post('report ...'), xp-kit-flypad/src/pages/FlightReport.tsx). The file is read once when the plugin starts and
 * written only while the aircraft stands, when another flight is loaded and when X-Plane quits. Nothing here writes to X-Plane.
 * Unity-build include of a380x_avionics.c, after the FMS and brake to vacate, which knows the runways. */
#include <errno.h>
#include <time.h>
#include "XPLMGraphics.h"
#include "a380x_efb.h"
#include "a380x_flight_report.h"
#include "a380x_prefs_file.h"

enum { FRPR_T, FRPR_LAT, FRPR_LON, FRPR_ON_GROUND, FRPR_VX, FRPR_VY, FRPR_VZ, FRPR_GS, FRPR_IAS, FRPR_PSI, FRPR_NEEDED,       /* without these: no report */
       FRPR_ZULU = FRPR_NEEDED, FRPR_LOCAL, FRPR_DAY, FRPR_PAUSED, FRPR_REPLAY, FRPR_CRASHED, FRPR_BRAKE, FRPR_THETA, FRPR_PHI, FRPR_G,
       FRPR_WIND_DIR, FRPR_WIND, FRPR_FUEL, FRPR_MASS, FRPR_ENGINES, FRPR_DOORS, FRPR_COUNT };                                 /* without one of these: not known */
static const struct { const char *name; char type; } frpa_refs[FRPR_COUNT] = {
    {"sim/time/total_flight_time_sec", 'f'}, {"sim/flightmodel/position/latitude", 'd'}, {"sim/flightmodel/position/longitude", 'd'},
    {"sim/flightmodel/failures/onground_any", 'i'}, {"sim/flightmodel/position/local_vx", 'f'}, {"sim/flightmodel/position/local_vy", 'f'},
    {"sim/flightmodel/position/local_vz", 'f'}, {"sim/flightmodel/position/groundspeed", 'f'}, {"sim/cockpit2/gauges/indicators/airspeed_kts_pilot", 'f'},
    {"sim/flightmodel/position/true_psi", 'f'},
    {"sim/time/zulu_time_sec", 'f'}, {"sim/time/local_time_sec", 'f'}, {"sim/time/local_date_days", 'i'}, {"sim/time/paused", 'i'}, {"sim/time/is_in_replay", 'i'},
    {"sim/flightmodel2/misc/has_crashed", 'i'}, {"sim/flightmodel/controls/parkbrake", 'f'}, {"sim/flightmodel/position/true_theta", 'f'},
    {"sim/flightmodel/position/true_phi", 'f'}, {"sim/flightmodel/forces/g_nrml", 'f'}, {"sim/weather/aircraft/wind_now_direction_degt", 'f'},
    {"sim/weather/aircraft/wind_now_speed_msc", 'f'}, {"sim/flightmodel/weight/m_fuel_total", 'f'}, {"sim/flightmodel/weight/m_total", 'f'},
    {"sim/flightmodel/engine/ENGN_running", 'i'}, {"sim/flightmodel2/misc/door_open_ratio", 'f'}};
enum { FRPA_ROWS = 12, FRPA_PASSENGER_DOORS = 16 };                          /* flights on a page of the logbook */

static struct {
    Frp r;                                   /* all that a saved situation needs */
    FrpBook book;
    XPLMDataRef ref[FRPR_COUNT];
    FrpRunway runway[XWB_MAX_ENDS];
    int runways, year, yday, day;            /* year, yday: the computer's, when X-Plane's day was `day` */
    char icao[8];                            /* the airport of `runway` */
    int ready, no_book, unsaved, fault, page[2];        /* no_book: the file is something else and stays as it is; page: 0 closed */
    double tried;
} frpa;

static double frpa_get(int k)                /* NAN: X-Plane does not have it */
{
    XPLMDataRef r = frpa.ref[k];
    double v = !r ? NAN : frpa_refs[k].type == 'd' ? XPLMGetDatad(r) : frpa_refs[k].type == 'f' ? (double)XPLMGetDataf(r) : (double)XPLMGetDatai(r);
    return isfinite(v) ? v : NAN;
}

/* ---- The file ---- */
static int frpa_path(char *path, size_t size)
{
    char prefs[1024] = "", *slash;
    XPLMGetPrefsPath(prefs);
    slash = strrchr(prefs, '/');
    if (strrchr(prefs, '\\') > slash) slash = strrchr(prefs, '\\');
    if (!slash) return 0;
    *slash = 0;
    return snprintf(path, size, "%s%cA380X-XP12_logbook.prf", prefs, slash[0] == '\\' ? '\\' : '/') < (int)size;
}
static void frpa_load(void)
{
    char path[1200], line[160];
    FILE *f = NULL;
    if (frpa_path(path, sizeof path)) {
        errno = 0;
        f = fopen(path, "r");
        if (f) { frpa.no_book = !frp_book_read(&frpa.book, f); fclose(f); } else frpa.no_book = errno != ENOENT;
    }
    if (frpa.no_book) {
        frp_book_free(&frpa.book);
        XPLMDebugString("A380X flight report: A380X-XP12_logbook.prf cannot be read. It stays as it is, and new flights are not saved.\n");
    } else if (f) {
        snprintf(line, sizeof line, "A380X flight report: %d flights in the logbook%s.\n", frpa.book.n, frpa.book.odds ? ", other lines are kept" : "");
        XPLMDebugString(line);
    }
}
static void frpa_save(double t)
{
    char path[1200], part[1210];
    FILE *f = frpa_path(path, sizeof path) ? a380x_prefs_begin(path, part, sizeof part) : NULL;
    int ok = 0;
    if (f) { frp_book_write(&frpa.book, f); ok = a380x_prefs_end(f, path, part); }
    frpa.unsaved = !ok; frpa.tried = t;
    if (ok != frpa.fault) return;
    frpa.fault = !ok;
    XPLMDebugString(ok ? "A380X flight report: the logbook is saved again.\n" : "A380X flight report: the logbook cannot be saved. It is tried again every minute.\n");
    a380x_efb_touch();
}
static void frpa_keep(const FrpFlight *f)
{
    char line[160];
    frp_book_add(&frpa.book, f);
    frpa.unsaved = !frpa.no_book;
    snprintf(line, sizeof line, "A380X flight report: flight %s, %s to %s, is in the logbook.\n", f->flight[0] ? f->flight : "without a number", f->from[0] ? f->from : "?", f->to[0] ? f->to : "?");
    XPLMDebugString(line);
    a380x_efb_touch();
}

/* ---- Every frame ---- */
/* The rate of climb. local_vy is measured along X-Plane's Y axis, which points up only where its scenery begins: 50 km away it
 * leans by half a degree, and that is 110 ft/min at 140 kt. */
static double frpa_climb(double lat, double lon)
{
    double foot[3], up[3], n, v = 0.;
    XPLMWorldToLocal(lat, lon, 0., &foot[0], &foot[1], &foot[2]); XPLMWorldToLocal(lat, lon, 1000., &up[0], &up[1], &up[2]);
    for (int i = 0; i < 3; ++i) up[i] -= foot[i];
    n = sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    for (int i = 0; i < 3; ++i) v += frpa_get(FRPR_VX + i) * up[i];
    return (n > 0. ? v / n : frpa_get(FRPR_VY)) * 196.850394;
}
static void frpa_runways(void)               /* of the airport that brake to vacate has loaded */
{
    if (!strcmp(frpa.icao, btva.apt.icao)) return;
    snprintf(frpa.icao, sizeof frpa.icao, "%s", btva.apt.icao); frpa.runways = 0;
    for (int i = 0; i < 2 * btva.apt.n_rwys; ++i) {
        FrpRunway *w = &frpa.runway[frpa.runways++];
        int from = i & 1, to = !from;
        snprintf(w->name, sizeof w->name, "%s", btva.apt.rwy[i / 2][from].id);
        w->lat0 = btva.apt.rwy[i / 2][from].lat; w->lon0 = btva.apt.rwy[i / 2][from].lon; w->lat1 = btva.apt.rwy[i / 2][to].lat; w->lon1 = btva.apt.rwy[i / 2][to].lon;
        w->disp = btva.apt.rwy[i / 2][from].disp; w->width = btva.apt.rwy_width[i / 2];
    }
}
static void frpa_log_landing(const FrpFlight *f)
{
    char line[200];
    snprintf(line, sizeof line, "A380X flight report: landed%s%s, %.0f ft/min, %.2f g, %.0f bounces.\n", f->ld_rwy[0] ? " on runway " : "", f->ld_rwy, f->fpm, f->g, f->bounces);
    XPLMDebugString(line);
}
static void frpa_update(int takeoff_power)
{
    const A380XFmsOutputs *fms = fmsa_initialized && a380x_fms_outputs(&fmsa_fms)->valid ? a380x_fms_outputs(&fmsa_fms) : NULL;
    FrpIn in = {0};
    double local, day;
    int engines[4] = {0}, event;
    float doors[FRPA_PASSENGER_DOORS] = {0};
    if (!frpa.ready) return;
    if (!(frpa_get(FRPR_PAUSED) > 0.5 || frpa_get(FRPR_REPLAY) > 0.5)) {
        frpa_runways();
        in.live = 1; in.t = frpa_get(FRPR_T); in.lat = frpa_get(FRPR_LAT); in.lon = frpa_get(FRPR_LON); in.hdg_deg = frpa_get(FRPR_PSI);
        in.zulu_s = frpa_get(FRPR_ZULU); local = frpa_get(FRPR_LOCAL); day = frpa_get(FRPR_DAY);
        if (isnan(in.zulu_s)) in.zulu_s = 0.;
        if (isnan(day)) day = 0.;
        if ((int)day != frpa.day || !frpa.year) {
            time_t now = time(NULL);
            const struct tm *today = gmtime(&now);
            frpa.day = (int)day; frpa.year = today ? today->tm_year + 1900 : 2000; frpa.yday = today ? today->tm_yday : 0;
        }
        frp_date(&in, frpa.day, isnan(local) ? in.zulu_s : local, frpa.year, frpa.yday);
        in.on_ground = frpa_get(FRPR_ON_GROUND) > 0.5; in.crashed = frpa_get(FRPR_CRASHED) > 0.5; in.brake = frpa_get(FRPR_BRAKE) > 0.5; in.takeoff_power = takeoff_power;
        if (frpa.ref[FRPR_ENGINES]) XPLMGetDatavi(frpa.ref[FRPR_ENGINES], engines, 0, 4);
        if (frpa.ref[FRPR_DOORS]) XPLMGetDatavf(frpa.ref[FRPR_DOORS], doors, 0, FRPA_PASSENGER_DOORS);
        for (int i = 0; i < 4; ++i) in.engines += engines[i] != 0;
        for (int i = 0; i < FRPA_PASSENGER_DOORS; ++i) if (doors[i] > 0.25f) in.door_open = 1;
        in.gs_kt = frpa_get(FRPR_GS) / FRP_KT; in.ias_kt = frpa_get(FRPR_IAS); in.vs_fpm = in.on_ground ? 0. : frpa_climb(in.lat, in.lon);
        in.pitch = frpa_get(FRPR_THETA); in.bank = frpa_get(FRPR_PHI); in.g = frpa_get(FRPR_G);
        in.wind_deg = frpa_get(FRPR_WIND_DIR); in.wind_kt = frpa_get(FRPR_WIND) / FRP_KT; in.fuel_kg = frpa_get(FRPR_FUEL); in.gw_kg = frpa_get(FRPR_MASS);
        in.flight = fms ? fms->flight_number : ""; in.from = fms ? fms->origin : ""; in.to = fms ? fms->destination : "";
        in.vapp_kt = fms && fms->approach_vapp_knots > 0. ? fms->approach_vapp_knots : NAN;
        in.to_m = fms && fms->dest_pos_valid ? frp_far(in.lat, in.lon, fms->dest_lat_deg, fms->dest_lon_deg) : NAN;
        in.icao = frpa.icao; in.runway = frpa.runway; in.runways = frpa.runways;
    }
    event = frp_update(&frpa.r, &in);
    if (event & FRP_LANDED) frpa_log_landing(&frpa.r.now);
    if (event & FRP_DONE) frpa_keep(&frpa.r.last);
    if (event) a380x_efb_touch();
    if (frpa.unsaved && in.live && in.on_ground && in.gs_kt < 1. && (!frpa.fault || fabs(in.t - frpa.tried) > 60.)) frpa_save(in.t);
}
/* Another flight is loaded, or X-Plane quits: a flight that had landed is complete, as far as it went. */
static void frpa_end(void)
{
    FrpFlight f;
    if (!frpa.ready) return;
    if (frp_end(&frpa.r, &f)) frpa_keep(&f);
    if (frpa.unsaved) frpa_save(frpa.r.t);
}
static void frpa_new_flight(void)
{
    frpa_end();
    frp_reset(&frpa.r);
    a380x_efb_touch();
}

/* ---- The tablet: frame.report ---- */
/* [id, date, flight, from, runway, to, runway, interrupted, rating, the numbers in the order of frp_numbers] */
static void frpa_flight_json(A380XEfbJson *j, const char *key, unsigned id, const FrpFlight *f)
{
    char date[24];
    snprintf(date, sizeof date, "%04d-%02d-%02d", f->year, f->month, f->day);
    a380x_efbj_array(j, key);
    a380x_efbj_int(j, NULL, (long)id); a380x_efbj_string(j, NULL, date); a380x_efbj_string(j, NULL, f->flight);
    a380x_efbj_string(j, NULL, f->from); a380x_efbj_string(j, NULL, f->to_rwy); a380x_efbj_string(j, NULL, f->to); a380x_efbj_string(j, NULL, f->ld_rwy);
    a380x_efbj_int(j, NULL, f->cut); a380x_efbj_int(j, NULL, frp_rating(f->fpm, f->g));
    for (int k = 0; k < FRP_NUMBERS; ++k) {
        int so_far = !f->done && frp_numbers[k].at == offsetof(FrpFlight, fuel_in);          /* steps of 100 kg: the page is not drawn anew for each kilogram */
        a380x_efbj_number(j, NULL, so_far ? floor(frpa.r.fuel / 100.) * 100. : frp_value(f, k), frp_numbers[k].digits);
    }
    a380x_efbj_end(j, ']');
}
static void frpa_json(A380XEfbJson *j, int tablet)
{
    const FrpBook *b = &frpa.book;
    int pages = b->n > FRPA_ROWS ? (b->n + FRPA_ROWS - 1) / FRPA_ROWS : 1, page = frpa.page[tablet & 1];
    a380x_efbj_int(j, "state", frp_state(&frpa.r)); a380x_efbj_int(j, "count", b->n);
    if (frpa.r.now.used) frpa_flight_json(j, "f", 0, &frpa.r.now);
    if (frp_state(&frpa.r) == FRP_AIR) a380x_efbj_int(j, "way", frp_way(&frpa.r));
    if (!page) return;
    if (page > pages) page = frpa.page[tablet & 1] = pages;                  /* it stays there when another page comes */
    a380x_efbj_object(j, "log");
    a380x_efbj_int(j, "page", page); a380x_efbj_int(j, "pages", pages); a380x_efbj_int(j, "fault", frpa.no_book ? 2 : frpa.fault);
    a380x_efbj_number(j, "minutes", b->minutes, 0); a380x_efbj_number(j, "landings", b->landings, 0); a380x_efbj_number(j, "mean", b->mean_fpm, 0);
    if (b->n) frpa_flight_json(j, "last", b->id[b->n - 1], &b->flight[b->n - 1]);
    a380x_efbj_array(j, "rows");                                             /* the newest first */
    for (int i = b->n - 1 - (page - 1) * FRPA_ROWS, rows = FRPA_ROWS; i >= 0 && rows > 0; --i, --rows) frpa_flight_json(j, NULL, b->id[i], &b->flight[i]);
    a380x_efbj_end(j, ']');
    a380x_efbj_end(j, '}');
}
static int frpa_action(int tablet, const A380XEfbAction *a)
{
    long n;
    int i;
    if (a->argc != 2 || a380x_efb_parse_count(a->arg[1], 9999999L, &n) != A380X_EFB_ENTRY_OK) return 0;
    if (!strcmp(a->arg[0], "page")) { frpa.page[tablet & 1] = (int)n; return 1; }
    if (strcmp(a->arg[0], "delete")) return 0;
    for (i = 0; i < frpa.book.n && (long)frpa.book.id[i] != n; ++i) { }
    if (i == frpa.book.n) { a380x_efb_tell(A380X_EFB_REFUSAL, "This flight is no longer in the logbook"); return 1; }
    frp_forget(&frpa.r, &frpa.book.flight[i]); frp_book_remove(&frpa.book, i);
    frpa.unsaved = !frpa.no_book;
    a380x_efb_touch();
    return 1;
}

/* ---- Start and end ---- */
static void frpa_init(void)
{
    static const A380XEfbPart part = {"report", frpa_json, frpa_action};
    char line[160];
    frp_reset(&frpa.r);
    for (int k = 0; k < FRPR_COUNT; ++k) {
        frpa.ref[k] = XPLMFindDataRef(frpa_refs[k].name);
        if (frpa.ref[k]) continue;
        snprintf(line, sizeof line, "A380X flight report: %s is missing%s.\n", frpa_refs[k].name, k < FRPR_NEEDED ? ", so there is no flight report" : "");
        XPLMDebugString(line);
        if (k < FRPR_NEEDED) return;
    }
    if (!a380x_efb_add_part(&part)) { XPLMDebugString("A380X flight report: no room on the flyPad.\n"); return; }
    frpa_load();
    frpa.ready = 1;
}
static void frpa_shutdown(void)
{
    frpa_end();
    frp_book_free(&frpa.book);
    memset(&frpa, 0, sizeof frpa);
}
