/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_flight_report.inc on a mocked X-Plane: a whole flight is one line of the logbook's file and no file is touched while the
 * aircraft moves; pause, replay and an aircraft put elsewhere; X-Plane quits or another flight is loaded after the landing; a
 * diversion; 201 flights; lines that are not ours; a file that cannot be read or written; deleting; what the tablet gets;
 * missing datarefs. The mock has no function that sets anything in X-Plane. The rules of a flight: test_part_flight_report.c. */
/* with: a380x_efb_core.c */
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#include "a380x_efb.h"

/* ---- X-Plane ---- */
typedef struct { char name[80]; double v[20]; } Ref;
static Ref refs[40];
static const char *absent = "";
static int ref_count, reads;
static char log_text[6000], folder[600];
static Ref *ref(const char *name)
{
    int k = 0;
    while (k < ref_count && strcmp(refs[k].name, name)) ++k;
    if (k == ref_count) { assert(k < 40); snprintf(refs[ref_count++].name, sizeof refs->name, "%s", name); }
    return &refs[k];
}
XPLMDataRef XPLMFindDataRef(const char *name) { return strcmp(absent, name) ? ref(name) : NULL; }
double XPLMGetDatad(XPLMDataRef r) { ++reads; return ((Ref *)r)->v[0]; }
float XPLMGetDataf(XPLMDataRef r) { ++reads; return (float)((Ref *)r)->v[0]; }
int XPLMGetDatai(XPLMDataRef r) { ++reads; return (int)((Ref *)r)->v[0]; }
int XPLMGetDatavi(XPLMDataRef r, int *v, int at, int n) { ++reads; for (int i = 0; i < n; ++i) v[i] = (int)((Ref *)r)->v[at + i]; return n; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int at, int n) { ++reads; for (int i = 0; i < n; ++i) v[i] = (float)((Ref *)r)->v[at + i]; return n; }
void XPLMDebugString(const char *text) { size_t n = strlen(log_text); snprintf(log_text + n, sizeof log_text - n, "%s", text); }
void XPLMGetPrefsPath(char *path) { snprintf(path, 700, "%s/X-Plane.prf", folder); }

/* ---- the tablets ---- */
static A380XEfbPart part;
static int touches, room = 1;
static char told[120];
int a380x_efb_add_part(const A380XEfbPart *p) { if (room) part = *p; return room; }
void a380x_efb_touch(void) { ++touches; }
void a380x_efb_tell(A380XEfbTell kind, const char *text) { assert(kind == A380X_EFB_REFUSAL); snprintf(told, sizeof told, "%s", text); }

/* ---- files ---- */
static int opened, opened_moving, moving;
static FILE *counted_fopen(const char *path, const char *how) { ++opened; opened_moving += moving; return fopen(path, how); }
#define fopen counted_fopen
#include "test_flight_report_trip.h"
#undef fopen
static void trip_ref(const char *name, int index, double value)
{
    ref(name)->v[index < 0 ? 0 : index] = value;
    if (!strcmp(name, "sim/flightmodel/position/groundspeed")) moving = value > 0.52 || !trip.ground;
}

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("%d: %s\n", __LINE__, #c); ++failures; } } while (0)
#define LOGGED(text) (strstr(log_text, text) != NULL)
static int times(const char *text) { int n = 0; for (const char *c = log_text; (c = strstr(c, text)) != NULL; ++c) ++n; return n; }
static int near(double a, double b, double tolerance) { return fabs(a - b) <= tolerance; }

static const Trip dubai = {"XP380", "EDDF", "OMDB", 0, 2, 6., -142., 1.18, 412., 2.1, 137., 138., 4.4, -0.6, 330., 9., 0};      /* 25C to 30R: 0, 1: 25C, 07C ... of the airport */
static const Trip london = {"XP381", "OMDB", "EGLL", 0, 0, 7., -395., 1.42, 620., -4.8, 141., 139., 3.1, 1.2, 230., 18., 1};

static const char *path_of(const char *end) { static char p[700]; snprintf(p, sizeof p, "%s/A380X-XP12_logbook.prf%s", folder, end); return p; }
static void write_file(const char *text) { FILE *f = fopen(path_of(""), "wb"); assert(f); fputs(text, f); fclose(f); }
static const char *file(void)
{
    static char text[100000];
    FILE *f = fopen(path_of(""), "rb");
    size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    text[n] = 0;
    if (f) fclose(f);
    return text;
}
static int lines(void) { int n = 0; for (const char *c = file(); (c = strchr(c, '\n')) != NULL; ++c) ++n; return n; }      /* with the title */
static void plugin_starts(void)
{
    if (frpa.ready) frpa_shutdown();
    memset(refs, 0, sizeof refs); ref_count = 0; ref("sim/time/local_date_days")->v[0] = 356.; memset(log_text, 0, sizeof log_text); memset(&part, 0, sizeof part); memset(&fmsa_fms, 0, sizeof fmsa_fms); memset(&trip, 0, sizeof trip);
    opened = opened_moving = touches = moving = 0; told[0] = 0; trip_lean = 0.45;
    frpa_init();
}
static void nothing_saved(void) { if (frpa.ready) frpa_shutdown(); remove(path_of("")); }

/* ---- what the page gets ---- */
static char json[49152];
static const char *frame(int tablet)
{
    A380XEfbJson j;
    a380x_efbj_init(&j, json, sizeof json); a380x_efbj_object(&j, NULL); part.json(&j, tablet); a380x_efbj_end(&j, '}'); assert(a380x_efbj_finish(&j) > 0);
    return json;
}
static int has(int tablet, const char *text) { return strstr(frame(tablet), text) != NULL; }
static int rows(int tablet) { int n = 0; const char *c = strstr(frame(tablet), "\"rows\":["); for (c = c ? c + 8 : ""; (c = strstr(c, "],[")) != NULL; ++c) ++n; return strstr(json, "\"rows\":[[") ? n + 1 : 0; }
static int act(int tablet, const char *text)
{
    A380XEfbAction a = {0};
    char copy[120], *word;
    snprintf(copy, sizeof copy, "%s", text); a.argc = 0;
    for (word = strtok(copy, " "); word && a.argc < 4; word = strtok(NULL, " ")) snprintf(a.arg[a.argc++], sizeof a.arg[0], "%s", word);
    return part.action(tablet, &a);
}

static void test_flight(void)
{
    const FrpFlight *f = &frpa.r.now;
    nothing_saved(); plugin_starts();
    CHECK(frpa.ready && !strcmp(part.key, "report") && opened == 1 && !log_text[0] && has(0, "{\"state\":0,\"count\":0}"));
    trip_gate(&dubai, 29000., 86000.); trip_out(); CHECK(has(0, "\"state\":1") && near(f->out, 29022., 3.) && !strcmp(f->to, "OMDB"));
    trip_off(&dubai); trip.fuel = 85260.; trip_frame(0.2); CHECK(has(0, ",86000,85200,") && has(0, "\"state\":2") && has(0, ",\"way\":0}") && !strcmp(f->to_rwy, "25C") && near(f->to_ias, 154., 1.) && near(f->to_roll, 1395., 15.));
    trip_cruise(&dubai, 1.); trip_fms("", "", "OMDB", 138.); trip_on(&dubai); CHECK(f->landings == 1.);
    CHECK(has(0, "\"state\":3") && LOGGED("landed on runway 30R, -142 ft/min, 1.18 g, 0 bounces.") && frpa.book.n == 0 && opened == 1);
    trip_fms("", "", "", 0.); trip_in();
    CHECK(has(0, "\"state\":4") && lines() == 2 && opened == 2 && !opened_moving && frpa.book.n == 1 && LOGGED("flight XP380, EDDF to OMDB, is in the logbook."));
    CHECK(near(f->fpm, -142., 0.01) && near(f->side, 2.1, 0.05) && near(f->past, 412., 1.5) && f->vapp == 138. && near(f->g, 1.18, 1e-3) && near(f->pitch, 4.4, 1e-6) && near(f->head, 9. * cos(28.7 * FRP_RAD), 0.1) && near(f->cross, 9. * sin(28.7 * FRP_RAD), 0.1));
    CHECK(strstr(file(), ";XP380;EDDF;25C;OMDB;30R;0;08:03:4") && strstr(file(), ";1;0;-142;1.18;4.4;-0.6;2.1;41") && strstr(file(), ";137;138;8;4;") && strstr(file(), ";4000;60;0\n") && has(0, ",4000,60,0]"));
    trip_run(300., 0., 2.); CHECK(opened == 2);                                   /* written once */
    CHECK(has(1, ",\"EDDF\",\"25C\",\"OMDB\",\"30R\",0,1,"));                         /* rating 1: smooth */
    trip_fly(&london, 40000., 4); CHECK(lines() == 3 && !opened_moving && f->bounces == 1. && !strcmp(f->ld_rwy, "27L") && f->cut == 0 && frp_rating(f->fpm, f->g) == FRP_FIRM);
    CHECK(near(frpa.book.minutes, frp_value(&frpa.book.flight[0], 4) + frp_value(&frpa.book.flight[1], 4), 0.) && frpa.book.landings == 2. && near(frpa.book.mean_fpm, (-142. - 395.) / 2., 0.1));
    plugin_starts(); CHECK(LOGGED("2 flights in the logbook.") && frpa.book.n == 2 && frpa.book.landings == 2. && has(0, "\"state\":0") && opened == 1);
}

static void test_interruptions(void)
{
    nothing_saved(); plugin_starts();
    trip_gate(&dubai, 29000., 86000.); trip_out(); trip_off(&dubai);
    ref("sim/time/paused")->v[0] = 1.; { double lat = trip.lat; trip.ground = 1; for (int i = 0; i < 50; ++i) { trip.lat = 50.03; trip_frame(1.); } trip.ground = 0; trip.lat = lat; } ref("sim/time/paused")->v[0] = 0.;
    trip_run(20., 0., 5.); ref("sim/time/is_in_replay")->v[0] = 1.;                /* the replay of the take-off, the clock runs back */
    { double t = trip.t, lat = trip.lat; int n = opened; reads = 0; trip.t -= 90.; trip.ground = 1; trip.kt = 0.; trip_run(100., 0., 2.); CHECK(reads == 400 && opened == n); trip.ground = 0; trip.kt = 230.; trip.t = t; trip.lat = lat; }
    ref("sim/time/is_in_replay")->v[0] = 0.; trip_run(20., 0., 5.);
    CHECK(has(0, "\"state\":2") && !frpa.r.now.cut && !frpa.r.now.landings && lines() == 0);
    trip_put(0, 300., 0.); trip.lat += 0.2; trip.ground = 1; trip.kt = 0.; trip.fpm = 0.; trip.brake = 1; trip.engines = 0; trip_run(60., 0., 2.);     /* put on the ground */
    CHECK(has(0, "{\"state\":0,\"count\":0}") && lines() == 0 && !LOGGED("landed"));
    trip_fly(&dubai, 29000., 2); CHECK(near(frp_way(&frpa.r), 50., 3.)); trip.lat += 2.; trip_run(5., 0., 2.); CHECK(frpa.r.now.cut && has(0, "\"state\":2"));
    fmsa_fms.out.dest_pos_valid = 0; trip_frame(1.); CHECK(has(0, ",\"way\":-1}"));                                       /* no plan, no way */

    /* another flight is loaded, or X-Plane quits: in the air nothing is kept, after the landing the flight is */
    frpa_new_flight(); CHECK(lines() == 0 && has(0, "{\"state\":0,\"count\":0}"));
    trip_fly(&dubai, 29000., 3); CHECK(lines() == 0); frpa_new_flight(); CHECK(lines() == 2 && strstr(file(), ";14:14:48;;37") && has(0, "{\"state\":0,\"count\":1}"));
    trip_fly(&london, 40000., 3); frpa_shutdown(); CHECK(lines() == 3 && !frpa.ready); trip_frame(1.); frpa_new_flight(); frpa_end();      /* nothing happens without it */
    trip_fly(&dubai, 29000., 2); CHECK(lines() == 3);

    /* somewhere else than planned: its runways are loaded after the landing */
    nothing_saved(); plugin_starts(); trip_gate(&dubai, 29000., 86000.); trip_out(); trip_off(&dubai); trip_cruise(&dubai, 1.);
    trip_fms("XP380", "EDDF", "EGLL", 138.); trip_known = "EGLL"; trip_on(&dubai); CHECK(has(0, "\"state\":3") && has(0, ",\"EDDF\",\"25C\",\"\",\"\",0,"));
    trip_airport("OMDB"); trip_in(); CHECK(strstr(file(), ";XP380;EDDF;25C;OMDB;30R;0;"));
    nothing_saved(); plugin_starts(); trip_gate(&dubai, 29000., 86000.); trip_out(); trip_off(&dubai); trip_cruise(&dubai, 1.);
    trip_fms("XP380", "EDDF", "EGLL", 138.); trip_on(&dubai); trip_in(); CHECK(strstr(file(), ";XP380;EDDF;25C;;;0;")); trip_known = NULL;               /* they never come */
}

static void test_file(void)
{
    static char text[60000];
    char line[FRP_LINE], *at = text;
    FrpFlight f;
    nothing_saved(); plugin_starts(); trip_fly(&dubai, 29000., 4); f = frpa.book.flight[0]; frpa_shutdown();

    at += snprintf(at, 60000, "%s\nmine; not yours\n", frp_title);               /* 200 flights and a line that is not ours; one more */
    for (int i = 0; i < 200; ++i) { snprintf(f.flight, sizeof f.flight, "N%d", i); f.year = 1900 + i; frp_write(line, sizeof line, &f); at += snprintf(at, 1000, "%s\n", line); }
    write_file(text); plugin_starts(); CHECK(LOGGED("200 flights in the logbook, other lines are kept.") && !opened_moving);
    trip_fly(&london, 40000., 4); CHECK(frpa.book.n == 200 && lines() == 202 && strstr(file(), "\nmine; not yours\n1;1901-") && !strstr(file(), ";N0;") && strstr(file(), ";N199;") && strstr(file(), ";XP381;"));

    /* deleted on the tablet: in the air the file waits until the aircraft stands */
    CHECK(act(0, "page 1") == 1 && rows(0) == 12 && !rows(1) && has(0, "\"page\":1,\"pages\":17,\"fault\":0,") && act(1, "page 17") == 1 && rows(1) == 8 && act(1, "page 99999") == 1 && rows(1) == 8 && has(1, "\"page\":17,"));
    CHECK(strlen(frame(0)) < 3500 && has(0, "\"last\":[") && act(1, "page 0") == 1 && !has(1, "\"log\""));
    snprintf(line, sizeof line, "delete %u", frpa.book.id[199]); touches = 0; CHECK(act(0, line) == 1 && touches && frpa.book.n == 199 && lines() == 202 && has(0, "{\"state\":0,"));
    trip_frame(0.5); CHECK(lines() == 201 && !strstr(file(), ";XP381;") && act(0, line) == 1 && !strcmp(told, "This flight is no longer in the logbook") && frpa.book.n == 199);
    trip_fly(&dubai, 29000., 2); { int n = opened; snprintf(line, sizeof line, "delete %u", frpa.book.id[50]); CHECK(act(1, line) == 1 && frpa.book.n == 198); trip_run(100., 0., 2.); CHECK(opened == n && lines() == 201); }
    trip_on(&dubai); trip_run(5., 0., 5.); CHECK(lines() == 201 && !opened_moving); trip_run(20., -2., 5.); trip_run(2., 0., 2.); CHECK(lines() == 200);
    CHECK(!act(0, "page") && !act(0, "page x") && !act(0, "page -1") && !act(0, "delete") && !act(0, "delete 1 2") && !act(0, "clear 1") && !act(0, ""));

    /* it cannot be written: said once, kept, tried again every minute */
    nothing_saved(); plugin_starts(); chmod(folder, 0500); trip_fly(&dubai, 29000., 4); { int n = opened; trip_run(20., 0., 2.); CHECK(opened == n); trip_run(61., 0., 2.); CHECK(opened == n + 1); }
    CHECK(act(0, "page 1") == 1 && has(0, "\"fault\":1,") && lines() == 0 && times("cannot be saved") == 1);
    chmod(folder, 0700); trip_run(61., 0., 2.); CHECK(lines() == 2 && has(0, "\"fault\":0,") && LOGGED("is saved again"));

    /* it cannot be read, or is no logbook: nobody writes over it */
    frpa_shutdown(); remove(path_of("")); mkdir(path_of(""), 0700); plugin_starts(); CHECK(LOGGED("cannot be read") && frpa.ready); trip_fly(&dubai, 29000., 4); CHECK(opened == 1 && frpa.book.n == 1 && act(0, "page 1") == 1 && has(0, "\"fault\":2,")); frpa_shutdown(); rmdir(path_of(""));
    memset(text, 'x', 3000); text[3000] = 0; write_file(text); plugin_starts(); trip_fly(&dubai, 29000., 4); frpa_shutdown(); CHECK(!strcmp(file(), text)); nothing_saved();
}

static void test_commands(void)                                  /* those of the page sessions */
{
    char line[40];
    nothing_saved(); plugin_starts();
    CHECK(trip_command("fill 13") && act(1, "page 2") == 1 && rows(1) == 1); snprintf(line, sizeof line, "delete %u", frpa.book.id[0]);          /* the last page goes, and comes again: the tablet stays where it is */
    CHECK(act(1, line) == 1 && has(1, "\"page\":1,\"pages\":1,") && trip_command("in") && frpa.book.n == 13 && has(1, "\"page\":1,\"pages\":2,") && rows(1) == 12);
    nothing_saved(); plugin_starts();
    CHECK(trip_command("fill 40") && frpa.book.n == 40 && act(0, "page 4") == 1 && rows(0) == 4 && !strcmp(frpa.book.flight[39].to, "EGLL") && frpa.book.flight[39].month == 12 && frpa.book.flight[39].day == 22);
    CHECK(trip_command("landed -420 1.5 250 -6 1") && has(0, "\"state\":3") && near(frpa.r.now.side, -6., 0.05) && frpa.r.now.bounces == 1. && lines() == 41 && trip_command("in") && frpa.book.n == 41 && lines() == 42);     /* the same OUT and OFF again: the same flight */
    CHECK(trip_command("out") && has(0, "\"state\":1") && trip_command("new") && has(0, "\"state\":0") && !trip_command("") && !trip_command("land"));
    for (int i = 0; i < frpa.book.n; ++i) {                                      /* what the page shows as minutes is what stands between its times */
        const FrpFlight *f = &frpa.book.flight[i];
        if (!isnan(f->in) && !isnan(f->out)) CHECK(frp_value(f, 4) == fmod(floor(f->in / 60.) - floor(f->out / 60.) + 1440., 1440.) && frp_value(f, 5) < frp_value(f, 4));
    }
}

static void test_missing(void)
{
    frpa_shutdown();
    absent = "sim/flightmodel/position/latitude"; plugin_starts(); CHECK(!frpa.ready && !part.key && LOGGED("latitude is missing, so there is no flight report.") && !opened); trip_frame(1.); frpa_new_flight(); frpa_shutdown();
    for (int k = FRPR_NEEDED; k < FRPR_COUNT; ++k) {                              /* each of the others: the flight is complete without it */
        nothing_saved(); absent = frpa_refs[k].name; plugin_starts(); CHECK(frpa.ready && LOGGED(" is missing.\n"));
        trip_fly(&dubai, 29000., 4); if (k == FRPR_ENGINES || k == FRPR_DOORS || k == FRPR_BRAKE) trip_run(30., 0., 2.);
        CHECK(frpa.book.n == 1 && near(frpa.book.flight[0].fpm, -142., 0.1) && !strcmp(frpa.book.flight[0].ld_rwy, "30R"));
        CHECK(isnan(frpa.book.flight[0].g) == (k == FRPR_G) && isnan(frpa.book.flight[0].fuel_in) == (k == FRPR_FUEL) && !strstr(frame(0), "nan"));
    }
    absent = ""; room = 0; plugin_starts(); CHECK(!frpa.ready && LOGGED("no room on the flyPad")); room = 1;
    nothing_saved(); plugin_starts(); btva.apt.n_rwys = 0; btva.apt.icao[0] = 0; fmsa_initialized = 0; trip_fly(&dubai, 29000., 1); trip_fms("XP380", "EDDF", "OMDB", 0.); trip_run(5., 0., 2.); CHECK(!frpa.r.now.flight[0] && !frpa.r.now.from[0]); fmsa_initialized = 1;
}

int main(int argc, char **argv)
{
    clock_t begin;
    double per_frame;
    snprintf(folder, sizeof folder, "%s", argc > 1 ? argv[1] : ".");
    test_flight(); test_interruptions(); test_file(); test_commands(); test_missing();
    nothing_saved(); plugin_starts(); trip_fly(&dubai, 29000., 2); reads = 0; begin = clock();
    for (int i = 0; i < 200000; ++i) frpa_update(0);
    per_frame = (double)(clock() - begin) / CLOCKS_PER_SEC / 200000. * 1e6;
    CHECK(reads == 200000 * FRPR_COUNT && per_frame < 20.);
    frpa_shutdown(); remove(path_of("")); remove(path_of(".tmp"));
    printf("flight report on X-Plane's side: %d of %d checks passed (%d datarefs a frame, %.1f us here)\n", checks - failures, checks, FRPR_COUNT, per_frame);
    return failures != 0;
}
