/* SPDX-License-Identifier: GPL-3.0-or-later
 * Jet bridges to both decks, the X-Plane side of a380x_jetway.h (docs/JET_BRIDGES.md): openSAM's values and orders, X-Plane's toggle and our count of it,
 * the airport's bridges from apt.dat and the plan for our own one on a worker thread, what A380XGround draws it from, the part "jet" of the tablets' page.
 * Part of a380x_efb.c: doors, slides, services and messages are the tablets'. */
#include <pthread.h>
#include "XPLMPlanes.h"
#include "XPLMPlugin.h"
#include "a380x_apt_dat.h"
#include "a380x_jetway.h"
#include "a380x_jetway_scenery.h"
#include "a380x_opensam_list.h"
#include "../ground/bridge_room.h"

#define JETWAY_POLL 0.2          /* s */
#define JETWAY_AIRPORT 15000.0   /* m: an airport whose first point is farther away is not looked through */
#define JETWAY_KEEP 8000.0       /* m: rows nearer than this are kept; they are read again .. */
#define JETWAY_AGAIN 5000.0      /* .. when the aircraft is so far from where they were read */
#define JETWAY_AHEAD 150.0       /* m: the parked bridge of a stand appears when the aircraft turns towards it */
#define JETWAY_GONE 300.0        /* m from the stand it vanishes */
#define JETWAY_SAME 0.05         /* m: a plan is good for a place so near */
#define JETWAY_ROWS 1024
#define JETWAY_STANDS 2048
#define JETWAY_RESTORE 30.0      /* s the wish of a situation file waits until the aircraft stands */
#define JETWAY_SETTING "CONFIG_A380X_UPPER_BRIDGE"
static const int jetway_doors[JET_DOORS] = {0, 2, 10};      /* M1L, M2L, U1L among X-Plane's doors */

typedef struct { double lat, lon; float h, len, cab; short style, size, file; } JetwayRow;      /* apt.dat row 1500, and its file */
typedef struct { double lat, lon; float h; } JetwayStand;                               /* row 1300 */
typedef struct { double lat, lon, psi; } JetwayPlace;                                   /* the aircraft's reference point, true heading */

/* The airports around the aircraft, and what openSAM's list and our .acf say about the second door */
typedef struct {
    AptPath *files;
    int count, read, flight;                 /* files, and how many of them could be read; for which flight */
    double lat, lon, seconds;
    char acf[1200], planes[1200];            /* "" = not asked */
    SamAircraft aircraft;
    SamList list;
    int n_rows, n_stands, file, here, close, seen_n;      /* here: the airport is 1 near, -1 not or seen before, 0 not known yet; close: it has a bridge beside us */
    char name[16], seen[64][16];             /* airports that an earlier pack has: that one counts, as in X-Plane */
    JetwayRow rows[JETWAY_ROWS];
    JetwayStand stands[JETWAY_STANDS];
} JetwayList;
/* Our bridge for one place of the aircraft, and what the bridges leave to the ground vehicles there */
typedef struct {
    int upper;                               /* 0: only the room for the vehicles */
    GsRoom room;
    UbTower k[UB_TOWERS], round[UB_TOWERS];      /* the bridges on the left; on both sides: the neighbour's stand in the way of our vehicles */
    AptPath apt;                             /* the scenery that has them: its tile tells the fixed bridges and the buildings */
    JetScenery around;
    int n, n_round, keep;                    /* keep: it stands there already, planned as `was` for `from` */
    UbOpt opt;
    double other_m2z;                        /* tried when there is no plan with opt.m2z, 0 = not */
    UbAnchor from, to;
    UbPlan was, plan;
    UbTimes times;
    JetwayPlace place;
    int together, ahead;
    double seconds;
} JetwayPlan;

static struct {
    int ready;
    Jet j;
    JetIn in;
    double poll, look, settle, stood;        /* seconds: since the last poll, the last look for other plugins, the last look at the place, standing */
    double lat0, lon0;                       /* origin of in.x, in.z */
    /* others */
    XPLMPluginID sam_id, drawer_id;
    XPLMDataRef elevation, height;           /* of the aircraft: above the sea, in local coordinates */
    XPLMDataRef number, status, docked, managed, api, drawer, sill;
    XPLMCommandRef dock, undock, toggle;
    int handler, own;                        /* our handler before X-Plane's toggle; presses of our own it has not seen yet */
    /* worker */
    pthread_t thread;
    JetwayList *reading;
    JetwayPlan *planning;
    volatile int done, stop;
    /* what it found */
    JetwayList *list;
    int failed, again, flight;               /* no file could be read; the world was loaded again: read it once more; how often it was */
    int round;                               /* bridges on both sides of the aircraft: our vehicles go round them */
    double m2z, other_m2z;                   /* where the airport's bridge at M2L docks */
    SamAircraft aircraft; SamList says; int asked, fixed;
    int serial, made, result, ahead, together;      /* number of the plan that is published, 0 none; plans made; 1 there is one for the place `tried`, -1 too far away, -2 no room */
    UbPlan plan; UbTimes times;
    JetwayPlace here, at, tried; double tried_m2z; int tried_upper; JetBy tried_by;      /* the aircraft now; where the plan is for; where one was asked for */
    GsRoom room; JetwayPlace room_at;        /* for the ground vehicles, and where */
    int place[GS_SERVICES];
    int listed; double restore;              /* what we wrote into the list of services: "called"; seconds left for a wish that a situation file wrote there */
    /* to A380XGround */
    float packed[UB_PLAN_FLOATS], way, canopy;
    int show;
    unsigned settings;
    /* said */
    JetStage stage; JetText text; JetBy by; int drawn;
    char planned[240];           /* the line about our bridge's plan: while the aircraft rolls the same one is found again and again */
    XPLMDataRef published[9];
} jetway;
static pthread_mutex_t jetway_lock = PTHREAD_MUTEX_INITIALIZER;

static void jetway_log(const char *format, ...)
{
    char line[320];
    int n = snprintf(line, sizeof(line), "A380X jet bridges: ");
    va_list args;
    va_start(args, format);
    vsnprintf(line + n, sizeof(line) - (size_t)n - 1, format, args);
    va_end(args);
    strcat(line, "\n");
    XPLMDebugString(line);
}
static double jetway_now(void)
{
    struct timespec t;
    return clock_gettime(CLOCK_MONOTONIC, &t) ? 0.0 : (double)t.tv_sec + t.tv_nsec * 1e-9;
}
/* Metres east and north; good to a few millimetres over a stand, and X-Plane's own conversion is used where it counts */
static double jetway_metres(double lat0, double lon0, double lat, double lon, double *e, double *n)
{
    const double y = (lat - lat0) * 111194.93, x = ub_wrap(lon - lon0) * 111194.93 * cos(lat0 * UB_RAD);
    if (e) *e = x;
    if (n) *n = y;
    return hypot(x, y);
}

/* ---- Worker: the rows of the airports around ------------------------------------------------------------------------------------------------ */
/* The place in a row: runways, then nodes, stands and bridges */
static int jetway_point(const char *line, double *lat, double *lon)
{
    char buf[256], *t[12];
    const int code = atoi(line), at = code == 100 ? 9 : code == 101 ? 4 : code == 102 ? 2 : (code >= 111 && code <= 116) || code == 1201 || code == 1300 || code == 1500 ? 1 : 0;
    if (!at) return 0;
    xwb_copy(buf, sizeof(buf), line);
    if (xwb_tokens(buf, t, 12) < at + 2) return 0;
    *lat = atof(t[at]); *lon = atof(t[at + 1]);
    return fabs(*lat) <= 90.0 && fabs(*lon) <= 180.0 && (*lat != 0.0 || *lon != 0.0);
}
static int jetway_row(void *who, int header, const char *icao, const char *line)
{
    JetwayList *l = (JetwayList *)who;
    JetwayRow r;
    JetwayStand s;
    double lat, lon, off;
    int i;
    if (header || !line) {                                        /* the airport before is complete */
        if (l->here == 1 && l->seen_n < (int)ARRAY_LEN(l->seen)) snprintf(l->seen[l->seen_n++], sizeof(l->seen[0]), "%s", l->name);
        if (l->here == 1 && l->close) return APT_ENOUGH;
        l->here = l->close = 0; l->file = header - 1;
        snprintf(l->name, sizeof(l->name), "%s", icao);
        for (i = 0; i < l->seen_n; ++i) if (!strcmp(l->seen[i], icao)) l->here = -1;
        return APT_GO_ON;
    }
    if (!l->here && jetway_point(line, &lat, &lon)) l->here = jetway_metres(l->lat, l->lon, lat, lon, NULL, NULL) < JETWAY_AIRPORT ? 1 : -1;
    if (l->here != 1) return APT_GO_ON;
    if (!strncmp(line, "1500 ", 5)) {
        if (l->n_rows == JETWAY_ROWS || sscanf(line, "%*d %lf %lf %f %hd %hd %*f %f %f", &r.lat, &r.lon, &r.h, &r.style, &r.size, &r.len, &r.cab) != 7) return APT_GO_ON;
        off = jetway_metres(l->lat, l->lon, r.lat, r.lon, NULL, NULL);
        if (!(off < JETWAY_KEEP) || !isfinite(r.h) || !isfinite(r.len) || !isfinite(r.cab) || r.size < 0 || r.size > 13 || r.size % 10 > 3) return APT_GO_ON;
        r.style &= 3; r.file = (short)l->file;
        l->rows[l->n_rows++] = r;
        if (off < 300.0) l->close = 1;
    } else if (!strncmp(line, "1300 ", 5)) {
        if (l->n_stands < JETWAY_STANDS && sscanf(line, "%*d %lf %lf %f", &s.lat, &s.lon, &s.h) == 3 && isfinite(s.h) &&
            jetway_metres(l->lat, l->lon, s.lat, s.lon, NULL, NULL) < JETWAY_KEEP) l->stands[l->n_stands++] = s;
    }
    return APT_GO_ON;
}
static void jetway_read(JetwayList *l)
{
    size_t size;
    char *text;
    if (l->acf[0]) {
        sam_aircraft(l->acf, &l->aircraft);
        text = l->planes[0] ? sam_list_load(l->planes, &size) : NULL;
        if (text) l->list = sam_list_read(text, size, l->aircraft.icao, l->aircraft.studio);
        free(text);
    }
    l->read = apt_walk(l->files, l->count, &jetway.stop, jetway_row, l);
}

/* ---- Worker: which tower, which pose, which way ---------------------------------------------------------------------------------------------- */
static void jetway_search(JetwayPlan *p)
{
    UbWork *w = (UbWork *)malloc(sizeof(*w));
    const UbShape *const wall = p->around.wall;
    const double first = p->opt.m2z;
    int round, i;
    memset(&p->plan, 0, sizeof(p->plan)); p->plan.reason = UB_NO_REACH;
    if (!w) return;
    jet_scenery_at(&p->around, p->place.lat, p->place.lon, p->place.psi, p->k, p->n);
    p->around.round = p->round; p->around.n_round = p->around.moving_round = p->n_round;
    jet_scenery_read(&p->around, p->apt);                         /* unknown fixed things: planned as if there were none */
    p->n = p->around.n; p->n_round = p->around.n_round;
    for (round = p->keep ? 0 : 1; p->upper && round < 2 && p->plan.reason != UB_OK; ++round)       /* 0: from where it stands, 1: from anywhere */
        for (i = 0; i < 2 && p->plan.reason != UB_OK && !apt_stopped(&jetway.stop); ++i) {
            if (i && p->other_m2z <= 0.0) break;
            p->opt.m2z = i ? p->other_m2z : first;
            if (round) ub_choose(p->k, p->n, wall, p->around.walls, &p->opt, 1, w, &p->plan);
            else ub_replan(p->k, p->n, wall, p->around.walls, &p->opt, 1, &p->was, &p->from, &p->to, w, &p->plan);
        }
    if (!apt_stopped(&jetway.stop)) gs_room(p->round, p->n_round, &p->opt, p->plan.reason == UB_OK ? &p->plan : NULL, &p->room);
    if (p->plan.reason == UB_OK) {
        p->together = ub_together(p->k, p->n, &p->opt, &p->plan);
        ub_schedule(&p->plan, &p->opt, &p->times);
    } else if (p->upper && !apt_stopped(&jetway.stop)) {
        const JetBy by = p->opt.who == UB_OPENSAM ? JET_BY_OPENSAM : JET_BY_XPLANE;
        UbPlan ahead;
        int now[2], then[2];
        double need[2];
        jet_forecast(p->k, p->n, by, first, now, need);
        for (i = 0; i < p->n; ++i) p->k[i].z -= 2.0;
        jet_forecast(p->k, p->n, by, first, then, need);          /* not at the price of one of the airport's */
        p->ahead = then[0] >= now[0] && then[1] >= now[1] && ub_choose(p->k, p->n, wall, 0, &p->opt, 1, w, &ahead) == UB_OK;      /* walls alone never forbid a plan */
    }
    free(w);
}

static void *jetway_work(void *arg)
{
    const double t = jetway_now();
    (void)arg;
    if (jetway.reading) { jetway_read(jetway.reading); jetway.reading->seconds = jetway_now() - t; }
    else { jetway_search(jetway.planning); jetway.planning->seconds = jetway_now() - t; }
    pthread_mutex_lock(&jetway_lock);
    jetway.done = 1;
    pthread_mutex_unlock(&jetway_lock);
    return NULL;
}
static int jetway_busy(void) { return jetway.reading || jetway.planning; }
static void jetway_list_free(JetwayList *l) { if (l) free(l->files); free(l); }
/* Until the next flight: the bridges are called and followed without knowing the stand */
static void jetway_no_list(const char *why)
{
    jetway_list_free(jetway.list); jetway.list = NULL;
    jetway.failed = 1;
    jetway_log("%s", why);
}
static void jetway_start(void)
{
    jetway.done = 0;
    if (!pthread_create(&jetway.thread, NULL, jetway_work, NULL)) return;
    jetway_list_free(jetway.reading); free(jetway.planning);
    jetway.reading = NULL; jetway.planning = NULL;
    jetway_no_list("no thread to read the airport");
}

/* ---- The aircraft's place, and the bridges around it --------------------------------------------------------------------------------------------- */
static JetwayPlace jetway_here(void)
{
    const JetwayPlace p = {get_double(refs.latitude), get_double(refs.longitude), fp_ref(FPR_HDG_T, 0.0)};
    return p;
}
static double jetway_away(const JetwayPlace *a, const JetwayPlace *b) { return jetway_metres(a->lat, a->lon, b->lat, b->lon, NULL, NULL); }
static int jetway_same(const JetwayPlace *a, const JetwayPlace *b) { return jetway_away(a, b) < JETWAY_SAME && fabs(ub_wrap(a->psi - b->psi)) < 0.1; }
/* In X-Plane's local coordinates, whose north is a little off the true one: the same frame as A380XGround's */
static UbAnchor jetway_anchor(const JetwayPlace *p)
{
    const double alt = get_double(jetway.elevation);
    double x, y, z, xn, zn;
    XPLMWorldToLocal(p->lat, p->lon, alt, &x, &y, &z);
    XPLMWorldToLocal(p->lat + 0.001, p->lon, alt, &xn, &y, &zn);
    return ub_anchor(x, z, xn, zn, p->psi);
}
/* The bridges at a stand in the frame of upper_bridge.h: those on the left, the nearest to the doors first, or on both sides (`round`), the nearest to the aircraft
 * first. file: their scenery, may be NULL */
static int jetway_towers(const JetwayPlace *p, const UbAnchor *a, int round, UbTower *k, int *file)
{
    double off[UB_TOWERS + 1], x, y, z, d;
    int i, j, n = 0;
    UbTower t;
    for (i = 0; jetway.list && i < jetway.list->n_rows; ++i) {
        const JetwayRow *r = jetway.list->rows + i;
        if (jetway_metres(p->lat, p->lon, r->lat, r->lon, NULL, NULL) > 120.0) continue;
        XPLMWorldToLocal(r->lat, r->lon, get_double(jetway.elevation), &x, &y, &z);
        memset(&t, 0, sizeof(t));
        ub_from_local(a, x, z, &t.x, &t.z);
        if (t.x < (round ? -62.0 : -5.0) || t.x > 62.0 || t.z < -15.0 || t.z > 82.0 || hypot(t.x, t.z - UB_NOSE_Z) > 85.0) continue;
        t.h = ub_wrap(r->h - p->psi); t.cab = ub_wrap(r->cab - p->psi); t.len = r->len; t.style = r->style; t.size = r->size;
        d = round ? hypot(t.x, t.z - 10.0) : hypot(t.x - 6.0, t.z - 20.0);
        for (j = n; j > 0 && off[j - 1] > d; --j) if (j < UB_TOWERS) { off[j] = off[j - 1]; k[j] = k[j - 1]; }
        if (j == UB_TOWERS) continue;
        off[j] = d; k[j] = t;
        if (!j && file) *file = r->file;
        if (n < UB_TOWERS) ++n;
    }
    return n;
}
/* The stand the aircraft turns into: up to 150 m ahead, less than 25 m to the side */
static int jetway_stand_ahead(const JetwayPlace *here, JetwayPlace *p)
{
    double best = 1e9, e, n, y;
    int i, at = -1;
    UbAnchor a;
    for (i = 0; jetway.list && i < jetway.list->n_stands; ++i) {
        const JetwayStand *s = jetway.list->stands + i;
        const double turn = fabs(ub_wrap(s->h - here->psi)), c = cos(s->h * UB_RAD), q = sin(s->h * UB_RAD);
        double along, side;
        if (turn > 45.0 || jetway_metres(here->lat, here->lon, s->lat, s->lon, &e, &n) > 220.0) continue;
        along = n * c + e * q - (UB_NOSE_Z - UB_REF_Z); side = fabs(e * c - n * q);
        if (along < -3.0 || along > JETWAY_AHEAD || side > 25.0 || 2.0 * side + 0.2 * along + 0.5 * turn >= best) continue;
        best = 2.0 * side + 0.2 * along + 0.5 * turn; at = i;
    }
    if (at < 0) return 0;
    p->lat = jetway.list->stands[at].lat; p->lon = jetway.list->stands[at].lon; p->psi = jetway.list->stands[at].h;
    a = jetway_anchor(p);                                         /* its point is the nose wheel's */
    a.x -= (UB_NOSE_Z - UB_REF_Z) * sin(a.psi * UB_RAD); a.z += (UB_NOSE_Z - UB_REF_Z) * cos(a.psi * UB_RAD);
    XPLMLocalToWorld(a.x, get_double(jetway.height), a.z, &p->lat, &p->lon, &y);
    return 1;
}

static void jetway_read_start(const JetwayPlace *here)
{
    JetwayList *l = (JetwayList *)calloc(1, sizeof(*l));
    char file[512] = "";
    if (l) l->files = a380x_airport_files(&l->count);
    jetway.again = 0;
    if (!l || !l->files) { jetway_list_free(l); jetway_no_list("no airport data found"); return; }
    l->lat = here->lat; l->lon = here->lon; l->flight = jetway.flight;
    if (!jetway.asked) {                                          /* openSAM reads its list when the aircraft is loaded: later changes do not count */
        char *cut;
        int up;
        XPLMGetNthAircraftModel(0, file, l->acf);
        if (jetway.sam_id != XPLM_NO_PLUGIN_ID) {                 /* .../openSAM/mac_x64/openSAM.xpl */
            XPLMGetPluginInfo(jetway.sam_id, NULL, l->planes, NULL, NULL);
            for (up = 0; up < 2; ++up) {
                for (cut = l->planes + strlen(l->planes); cut > l->planes && *cut != '/' && *cut != '\\'; --cut) { }
                *cut = 0;
            }
            if (l->planes[0]) snprintf(l->planes + strlen(l->planes), 20, "/planes.cfg");
        }
    }
    jetway.reading = l;
    jetway_start();
}
/* Who moves X-Plane's own bridges: each of the two leaves others of them where they are parked */
static JetBy jetway_mover(void) { return jetway.in.sam && jetway.in.managed ? JET_BY_OPENSAM : JET_BY_XPLANE; }
static void jetway_plan_start(const JetwayPlace *place, int upper)
{
    JetwayPlan *p = (JetwayPlan *)calloc(1, sizeof(*p));
    int file = 0;
    if (!p) return;
    p->place = *place;
    p->to = jetway_anchor(place);
    p->n_round = jetway_towers(place, &p->to, 1, p->round, &file);
    p->n = jetway_towers(place, &p->to, 0, p->k, &file);
    p->upper = upper && p->n;
    jetway.tried = *place; jetway.tried_m2z = jetway.m2z; jetway.tried_upper = upper; jetway.tried_by = jetway_mover(); jetway.result = p->n ? 0 : -1; jetway.ahead = 0;
    if (!p->n_round) { memset(&jetway.room, 0, sizeof(jetway.room)); free(p); return; }
    memcpy(p->apt, jetway.list->files[file], sizeof(p->apt));
    p->opt = ub_std; p->opt.m2z = jetway.m2z; p->opt.who = jetway.tried_by == JET_BY_OPENSAM ? UB_OPENSAM : UB_XPLANE; p->other_m2z = jetway.other_m2z;
    p->keep = jetway.show && jetway_away(&jetway.at, place) < 40.0;
    if (p->keep) { p->was = jetway.plan; p->from = jetway_anchor(&jetway.at); }
    jetway.planning = p;
    jetway_start();
}
/* Where the airport's bridge at M2L stands: as openSAM's list says when it is openSAM that moves it, else at the door of the .acf */
static void jetway_second_door(void)
{
    const double acf = isfinite(jetway.aircraft.door2) ? UB_REF_Z - jetway.aircraft.door2 : NAN;
    const double sam = jetway_mover() == JET_BY_OPENSAM && jetway.says.says >= SAM_LIST_PLACE ? UB_REF_Z - jetway.says.door2 : NAN;
    const double door = acf > 16.0 && acf < 21.0 ? acf : UB_REF_Z + 13.773;
    jetway.m2z = sam > 16.0 && sam < 21.0 ? sam : door;
    jetway.other_m2z = fabs(jetway.m2z - door) > 0.3 && jetway.m2z < door ? door : 0.0;      /* too far aft it takes our room: ours comes all the same, about a metre of the two cabs overlaps */
}
static void jetway_forget(void) { memset(&jetway.tried, 0, sizeof(jetway.tried)); jetway.result = jetway.ahead = 0; }      /* the plan is asked for again */
static void jetway_vanish(void) { jetway.serial = 0; memset(jetway.packed, 0, sizeof(jetway.packed)); jetway_forget(); }
static void jetway_collect(void)
{
    int done;
    if (!jetway_busy()) return;
    pthread_mutex_lock(&jetway_lock);
    done = jetway.done;
    pthread_mutex_unlock(&jetway_lock);
    if (!done) return;
    pthread_join(jetway.thread, NULL);
    if (jetway.reading) {
        JetwayList *l = jetway.reading;
        jetway.reading = NULL;
        if (l->flight != jetway.flight) { jetway_list_free(l); return; }      /* the last flight's airport */
        jetway_list_free(jetway.list); jetway.list = l; jetway.planned[0] = 0;
        jetway.failed = l->read == 0;
        if (l->acf[0] && !jetway.again) { jetway.aircraft = l->aircraft; jetway.says = l->list; jetway.asked = 1; }
        jetway_forget();
        jetway_log("%d bridges and %d stands around here, read in %.1f s from %d files", l->n_rows, l->n_stands, l->seconds, l->read);
    } else {
        JetwayPlan *p = jetway.planning;
        jetway.planning = NULL;
        if (!jetway_same(&p->place, &jetway.tried) || !jet_parked(&jetway.j) || jetway.j.go) { jetway_forget(); free(p); return; }      /* the question is an old one */
        jetway.result = p->plan.reason == UB_OK ? 1 : p->plan.reason >= UB_NO_DOCK ? -2 : -1; jetway.ahead = p->ahead; jetway.room = p->room; jetway.room_at = p->place;
        if (!p->upper) jetway_log("%d bridges beside the ground vehicles, %.2f s", p->n_round, p->seconds);
        else if (jetway.result < 0) jetway_log("upper deck: %s (%d bridges and %d walls at the stand, %.2f s)%s", ub_reason(p->plan.reason), p->n, p->around.walls, p->seconds, p->ahead ? ", possible 2 m further ahead" : "");
        else {
            char what[sizeof(jetway.planned)];
            jetway.plan = p->plan; jetway.times = p->times; jetway.together = p->together; jetway.at = p->place;
            ub_plan_pack(&p->plan, jetway.serial = ++jetway.made, jetway.packed);      /* never a number twice: A380XGround looks at it only now and then */
            jet_planned(&jetway.j);
            snprintf(what, sizeof(what), "upper deck: bridge %d of %d, size %c, %.0f s to the door, %s%s%s", p->plan.tower + 1, p->n, p->plan.size ? 'l' : 's', p->times.door,
                     p->together ? "together with the others" : "after the others", p->plan.tier > 1 ? ", touches the scenery" : "",
                     p->opt.m2z != jetway.tried_m2z ? ", overlaps the bridge at M2L until openSAM's list is corrected" : "");
            if (strcmp(what, jetway.planned)) jetway_log("%s, %.2f s", what, p->seconds);
            memcpy(jetway.planned, what, sizeof(what));
        }
        free(p);
    }
}
/* Twice a second: does anything around the aircraft have to be read or planned? */
static void jetway_settle(double dt)
{
    const JetwayPlace here = jetway.here;
    JetwayPlace goal;
    const double speed = fabs(get_float(refs.ground_speed));
    int upper = jetway.in.upper && jetway.in.drawer <= 1;
    const int near_bridge = jetway.in.reach[0] || jetway.in.reach[1] || jetway.j.ab == JAB_CAN || jet_here(&jetway.j);
    jetway.stood = fp_standing() ? jetway.stood + dt : 0.0;
    if (jetway.serial && jet_parked(&jetway.j) && (!on_ground() || jetway_away(&jetway.at, &here) > JETWAY_GONE || !jetway.in.upper)) jetway_vanish();      /* switched off and on again it comes at the place that is right then */
    if (jetway_busy() || !on_ground() || speed > 40.0) return;
    if (jetway.again || (jetway.list ? jetway_metres(jetway.list->lat, jetway.list->lon, here.lat, here.lon, NULL, NULL) > JETWAY_AGAIN : !jetway.failed)) {
        jetway_read_start(&here);
        return;
    }
    jetway_second_door();
    if (jetway.in.drawer < 0 || !jet_parked(&jetway.j) || jetway.j.go || !jetway.list) return;      /* nobody to draw bridge or vehicles */
    if (jetway.stood >= 2.0 && (near_bridge || jetway.round)) {
        goal = here;                                              /* where none can come they still stand in the way of the vehicles */
        upper = upper && (near_bridge || (jetway.tried_upper && jetway_same(&here, &jetway.tried)));
    } else if (!upper || jetway.stood > 0.0 || (jetway.j.gone && jetway.serial) || !jetway_stand_ahead(&here, &goal)) return;      /* one it rolled away from does not return while it rolls */
    if (jetway_same(&goal, &jetway.tried) && jetway.tried_m2z == jetway.m2z && jetway.tried_upper == upper && jetway.tried_by == jetway_mover()) {
        if (jetway.result > 0) jet_planned(&jetway.j);            /* it rolled off and came back to the same place */
        return;
    }
    jetway_plan_start(&goal, upper);
}

/* ---- What the follower sees -------------------------------------------------------------------------------------------------------------------------- */
static int jetway_enabled(XPLMPluginID id) { return id != XPLM_NO_PLUGIN_ID && XPLMIsPluginEnabled(id); }
/* Presses of sim/ground_ops/jetway: X-Plane does not tell how its bridges stand, so all are counted, also those that openSAM makes for us when it leaves
 * X-Plane's bridges alone. Every one goes on to X-Plane */
static int jetway_pressed(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    (void)command; (void)refcon;
    if (phase == xplm_CommandBegin) { if (jetway.own > 0) --jetway.own; else ++jetway.in.presses; }
    return 1;
}
static void jetway_watch(void)
{
    const int count = jetway.toggle && !(jetway.in.sam && jetway.in.managed);
    if (count == jetway.handler) return;
    if (count) XPLMRegisterCommandHandler(jetway.toggle, jetway_pressed, 1, NULL); else XPLMUnregisterCommandHandler(jetway.toggle, jetway_pressed, 1, NULL);
    jetway.handler = count;
}
static void jetway_others(void)
{
    const int was = jetway.in.sam;
    if (jetway.look > 0.0 && !jetway.j.wish) return;              /* before an order nothing is older than this moment */
    jetway.look = 2.0;
    jetway.sam_id = XPLMFindPluginBySignature("openSAM.hotbso");
    jetway.drawer_id = XPLMFindPluginBySignature("org.a380x.xp12.ground");
    jetway.status = XPLMFindDataRef("opensam/jetway/status"); jetway.number = XPLMFindDataRef("opensam/jetway/number");
    jetway.docked = XPLMFindDataRef("opensam/jetway/door/status"); jetway.managed = XPLMFindDataRef("opensam/manage_xp12_jetways");
    jetway.api = XPLMFindDataRef("opensam/api/jw/state");
    jetway.dock = XPLMFindCommand("openSAM/dock_jwy"); jetway.undock = XPLMFindCommand("openSAM/undock_jwy");
    if (!jetway.toggle) jetway.toggle = XPLMFindCommand("sim/ground_ops/jetway");      /* X-Plane's own: it stays */
    jetway.drawer = XPLMFindDataRef("a380x/xp12/ground/upper/status"); jetway.sill = XPLMFindDataRef("a380x/xp12/ground/upper/sill_m");
    jetway.in.sam = jetway_enabled(jetway.sam_id) && jetway.status && jetway.number && jetway.docked && jetway.dock && jetway.undock;
    if (jetway.in.sam && !was && jetway.says.says == SAM_LIST_UNCLEAR) { jetway.asked = 0; jetway.again = 1; }      /* its list has not been read yet */
    jetway.own = 0;                                               /* a press X-Plane swallowed must not hide the next one */
}
static void jetway_aircraft(void)
{
    JetIn *in = &jetway.in;
    int engines[4] = {0}, docked[3] = {0}, i;
    const JetwayPlace here = jetway.here = jetway_here();
    if (refs.engines) XPLMGetDatavi(refs.engines, engines, 0, 4);
    if ((jetway.lat0 == 0.0 && jetway.lon0 == 0.0) || (!jetway.j.placed && hypot(in->x, in->z) > 20000.0)) { jetway.lat0 = here.lat; jetway.lon0 = here.lon; }
    jetway_metres(jetway.lat0, jetway.lon0, here.lat, here.lon, &in->x, &in->z);
    in->replay = fp_replay(); in->ground = on_ground(); in->standing = fp_standing();
    in->beacon = get_int(refs.beacon) != 0; in->engines = engines[0] || engines[1];
    in->stairs = fp_service_stage(&fp_services, GS_STAIRS) != FP_SVC_AWAY; in->tug = fp_push.stage != 0; in->emergency = emergency_ops;
    for (i = 0; i < JET_DOORS; ++i) in->door[i] = efb_door_ratio(jetway_doors[i]);
    if (in->sam && !jetway_enabled(jetway.sam_id)) { in->sam = 0; jetway.look = 0.0; }      /* X-Plane's toggle is counted again from the next look on */
    if (in->sam) {
        in->managed = get_int(jetway.managed) != 0; in->number = get_int(jetway.number); in->status = get_int(jetway.status);
        XPLMGetDatavi(jetway.docked, docked, 0, 3);
        in->api = jetway.api ? get_int(jetway.api) : -1;
    }
    jetway_watch();
    in->docked[0] = docked[0] == 1; in->docked[1] = docked[1] == 1;
    in->drawer = jetway.drawer && jetway_enabled(jetway.drawer_id) ? get_int(jetway.drawer) : -1;
    if (in->drawer > 1 && !jetway.serial) in->drawer = 0;         /* said of the last stand's bridge: this one may have another colour or size */
    if (jetway.settings != a380x_efb_settings_revision() || !jetway.settings) {
        jetway.settings = a380x_efb_settings_revision();
        in->upper = strcmp(a380x_efb_setting(JETWAY_SETTING, "1"), "0") != 0;
    }
    in->reading = !jetway.failed;                                 /* rows not known: they are read, or looked through at the next forecast */
    in->plan = !jet_parked(&jetway.j) ? 1 : jetway.failed ? -1 : jetway_same(&here, &jetway.tried) ? jetway.result : 0;
    in->up_ahead = jetway.ahead; in->together = jetway.together;
    in->hold = fmax(0.0, jetway.times.door - UB_LAST_S); in->all = jetway.times.all;
}
/* openSAM looks 60 m east, west, north and south of the aircraft, whichever way that points: it does not know what stands farther away */
static int jetway_in_sight(const UbTower *k, double psi)
{
    const double s = sin(psi * UB_RAD), c = cos(psi * UB_RAD), ahead = k->z - UB_REF_Z;
    return fabs(ahead * s - k->x * c) <= 60.0 && fabs(ahead * c + k->x * s) <= 60.0;
}
/* Twice a second as long as it does not fly: which of the airport's bridges reach the aircraft where it is */
static void jetway_forecast(void)
{
    JetIn *in = &jetway.in;
    const JetBy by = jetway_mover();
    UbTower k[UB_TOWERS];
    UbAnchor a;
    int i, n, then[2];
    double need[2];
    jetway.round = 0;
    if (!in->sam && !jetway.toggle) { in->rows = in->reach[0] = in->reach[1] = in->ahead = 0; return; }      /* an X-Plane without moving bridges */
    if (!jetway.list || jetway.failed || !in->ground) { in->rows = jetway.failed || !jetway.list ? -1 : 0; in->reach[0] = in->reach[1] = in->ahead = 0; return; }
    a = jetway_anchor(&jetway.here);
    jetway.round = jetway_towers(&jetway.here, &a, 1, k, NULL);
    n = jetway_towers(&jetway.here, &a, 0, k, NULL);
    if (by == JET_BY_OPENSAM) for (i = 0; i < n; ++i) k[i].fixed = !jetway_in_sight(k + i, a.psi);
    jetway_second_door();
    jet_forecast(k, n, by, jetway.m2z, in->reach, in->need);
    for (in->rows = i = 0; i < n; ++i) in->rows += k[i].x > 1.0;
    in->ahead = 0;
    if (in->rows && !in->reach[0]) { for (i = 0; i < n; ++i) k[i].z -= 2.0; jet_forecast(k, n, by, jetway.m2z, then, need); in->ahead = then[0]; }
}

/* ---- What it orders ---------------------------------------------------------------------------------------------------------------------------------------- */
static void jetway_do(void)
{
    const Jet *j = &jetway.j;
    int i, slides = 0;
    if (j->order == JET_ASK_DOCK) XPLMCommandOnce(jetway.dock);
    if (j->order == JET_ASK_UNDOCK) XPLMCommandOnce(jetway.undock);
    if (j->order == JET_ASK_TOGGLE && jetway.toggle) { ++jetway.own; XPLMCommandOnce(jetway.toggle); }
    if (j->disarm) for (i = 0; i < JET_DOORS; ++i) if (efb_slide_holds(jetway_doors[i])) { slide_armed[jetway_doors[i]] = 0; ++slides; }
    if (slides) set_notice("Slides M1L, M2L and U1L disarmed: the jet bridges are coming");
    if (j->stairs_away) { fp_service(GS_STAIRS, 0); set_notice("The stairs leave: the jet bridges are coming"); }
    if (j->answer == JT_BEACON || j->answer == JT_EMERGENCY) set_notice("%s", jet_texts[j->answer]);
    else if (j->answer) set_refusal("%s", jet_texts[j->answer]);
    for (i = 0; i < JET_DOORS; ++i) {
        if (j->close >> i & 1u) efb_door_go(jetway_doors[i], 0);
        if (j->open >> i & 1u && fp_standing() && !fp_push.stage) fp_door(jetway_doors[i], 1, 1);
    }
}
static void jetway_order(int come);
/* The list of services follows: the button of FlyByWire's page, a380x/xp12/ground/in, the tug, the stairs. The vehicles take the places the bridges leave */
static void jetway_service(void)
{
    static const GsRoom usual;
    const JetStage s = jetway.j.stage;
    if (jetway_away(&jetway.here, &jetway.room_at) > 2.0) jetway.room = usual;
    gs_room_places(&jetway.room, fp_services.in, jetway.place);
    if (fp_services.on[GS_JETWAY] && !jetway.listed) jetway.restore = JETWAY_RESTORE;      /* not ours: a situation file brings back that the pilot had called them */
    fp_services.on[GS_JETWAY] = jetway.listed = s != JET_AWAY && s != JET_LEAVING;
    fp_services.in[GS_JETWAY] = s == JET_AWAY ? 0.0 : s == JET_THERE ? 1.0 : 0.5;
    fp_services.out[GS_JETWAY] = s == JET_LEAVING ? 0.5 : 0.0;
    if (jetway.restore <= 0.0) return;
    jetway.restore -= JETWAY_POLL;
    if (jetway.in.ground && jetway.in.standing) { jetway.restore = 0.0; jetway_order(1); }
}
static void jetway_say(void)
{
    static const char *const stages[] = {"away", "waiting", "coming", "at the doors", "leaving", "called, X-Plane does not tell where they are"};
    static const char *const doors[] = {"-", "can come", "coming", "there", "leaving", "called"};
    const Jet *j = &jetway.j;
    if (j->by != jetway.by) { jetway.by = j->by; jetway_log("moved by %s", j->by == JET_BY_OPENSAM ? jetway.in.managed ? "openSAM" : "openSAM and X-Plane" : "X-Plane alone"); }
    if (j->stage != jetway.stage) {
        const double sill = j->stage == JET_THERE && j->at_door && jetway.sill ? get_float(jetway.sill) : NAN;
        jetway_log("%s (M1L %s, M2L %s, U1L %s)", stages[j->stage], doors[j->door[0]], doors[j->door[1]], doors[j->door[2]]);
        if (isfinite(sill) && sill > 0.0) jetway_log("the sill of U1L is %.2f m above the ground", sill);
    }
    if (j->text != jetway.text && j->text && (j->stage != JET_AWAY || jetway.stage != JET_AWAY)) { set_status("%s", jet_texts[j->text]); jetway_log("%s", jet_texts[j->text]); }
    if (jetway.in.drawer != jetway.drawn && jetway.in.drawer > 1) jetway_log("the upper deck bridge cannot be drawn (status %d)", jetway.in.drawer);
    if (j->stage != jetway.stage || j->text != jetway.text || jetway.in.drawer != jetway.drawn) efb_changed();
    jetway.stage = j->stage; jetway.text = j->text; jetway.drawn = jetway.in.drawer;
}
static void jetway_publish(void)
{
    jetway.show = jetway.serial && !jetway.j.gone && jetway.j.air < 1.0 && jetway.in.drawer <= 1 && (jetway.in.upper || !jet_parked(&jetway.j));
    jetway.way = jetway.serial ? (float)ub_progress(&jetway.times, jetway.j.t) : 0.0f;
    jetway.canopy = jetway.serial ? (float)ub_canopy(&jetway.times, jetway.j.t) : 0.0f;
}

/* Every frame. real: seconds of the clock; sim: of the simulator, 0 in a pause */
static void jetway_update(double real, double sim)
{
    if (!jetway.ready) return;
    real = isfinite(real) ? fmax(0.0, fmin(real, 0.25)) : 0.0;     /* a long stutter: everybody else's time may not have passed */
    sim = isfinite(sim) ? fmax(0.0, fmin(sim, 0.25 * fp_sim_rate())) : 0.0;
    jetway.poll += real; jetway.look -= real; jetway.settle += real;
    jetway.in.dt += sim; jetway.in.clock += sim > 0.0 ? real : 0.0;
    if (jet_moving(&jetway.j) && !jetway.in.replay) { jet_move(&jetway.j, sim, efb_door_ratio(jetway_doors[JET_U1])); jetway_publish(); }
    if (jetway.poll < JETWAY_POLL) return;
    jetway.poll = 0.0;
    jetway_others();
    jetway_collect();
    jetway_aircraft();
    if (jetway.settle >= 0.5 && !jetway.in.replay) { jetway_forecast(); jetway_settle(jetway.settle); jetway.settle = 0.0; jetway_aircraft(); }
    jet_poll(&jetway.j, &jetway.in);
    jetway.in.dt = jetway.in.clock = 0.0; jetway.in.presses = 0;
    if (!jetway.in.replay) { jetway_do(); jetway_service(); }
    jetway_publish();
    jetway_say();
}

/* ---- The pilot ------------------------------------------------------------------------------------------------------------------------------------------- */
/* One way for all: FlyByWire's button, the page, the native pages, the commands, the tug */
static void jetway_order(int come)
{
    JetText no;
    if (!jetway.ready) return;
    if (!come) jet_send(&jetway.j);
    else {
        jetway_aircraft();
        no = jet_call(&jetway.j, &jetway.in);
        if (no) { set_refusal("%s", jet_texts[no]); return; }
    }
    jetway.poll = JETWAY_POLL;                                    /* seen in the next frame */
    efb_changed();
}
static void jetway_call_or_send(void) { jetway_order(!fp_services.on[GS_JETWAY]); }
static int jetway_tug_may_come(void) { return gs_tug_may_come(fp_services.in, jetway.place[GS_TUG]); }
/* The parked bridges stand in the way of the stairs. Where none of them can come the stairs are let through all the same: people have to get on board */
static int jetway_before_stairs(void) { return jetway.room.no_stairs && (jetway.in.reach[0] || jetway.in.reach[1] || jetway.j.ab == JAB_CAN); }
static void jetway_upper(int on)
{
    a380x_efb_set_setting(JETWAY_SETTING, on ? "1" : "0");
    set_status("Upper deck jet bridge %s", on ? "on" : "off");
    jetway.poll = JETWAY_POLL;
}
static void jetway_command(int upper) { if (upper) jetway_upper(!jetway.in.upper); else jetway_call_or_send(); }
/* 1: openSAM's list has the known wrong second door for this aircraft; 2: corrected, openSAM reads it with the aircraft */
static int jetway_fixable(void) { return jetway.fixed ? 2 : jetway.in.sam && jetway.says.says == SAM_LIST_WRONG; }
static void jetway_fix(void)
{
    char path[1200] = "", *cut;
    int up;
    SamFix said;
    if (jetway_fixable() != 1) { set_refusal("openSAM's list needs no correction"); return; }
    XPLMGetPluginInfo(jetway.sam_id, NULL, path, NULL, NULL);
    for (up = 0; up < 2; ++up) { for (cut = path + strlen(path); cut > path && *cut != '/' && *cut != '\\'; --cut) { } *cut = 0; }
    snprintf(path + strlen(path), sizeof(path) - strlen(path), "/planes.cfg");
    said = sam_list_correct(path, jetway.aircraft.icao, jetway.aircraft.studio);
    if (said == SAM_FIXED) { jetway.fixed = 1; set_notice("openSAM's list is corrected: load the aircraft again"); jetway_log("openSAM's list corrected, the old one is kept beside it"); }
    else set_refusal(said == SAM_FIX_LOCKED ? "openSAM's list cannot be written: nothing was changed" : "openSAM's list looks different now: nothing was changed");
    efb_changed();
}
static void jetway_json(A380XEfbJson *j, int tablet)
{
    int i;
    (void)tablet;
    a380x_efbj_int(j, "by", jetway.j.by);
    a380x_efbj_int(j, "stage", jetway.j.stage);
    a380x_efbj_array(j, "door");
    for (i = 0; i < JET_DOORS; ++i) a380x_efbj_int(j, NULL, jetway.j.door[i]);
    a380x_efbj_end(j, ']');
    a380x_efbj_int(j, "none", jetway.j.stage == JET_CALLED && jetway.j.ab == JAB_THERE);      /* their time is over: "no bridge came" may be true */
    a380x_efbj_string(j, "text", jet_texts[jetway.j.text]);
    a380x_efbj_int(j, "upper", jetway.in.upper);
    a380x_efbj_int(j, "samfix", jetway_fixable());
}
static int jetway_action(int tablet, const A380XEfbAction *a)
{
    int on = 0;
    (void)tablet;
    if (a->argc == 1 && !strcmp(a->arg[0], "call")) jetway_order(1);
    else if (a->argc == 1 && !strcmp(a->arg[0], "send")) jetway_order(0);
    else if (a->argc == 1 && !strcmp(a->arg[0], "samfix")) jetway_fix();
    else if (a->argc == 2 && !strcmp(a->arg[0], "upper") && efb_arg_int(a, 1, 0, 1, &on)) jetway_upper(on);
    else return 0;
    return 1;
}

/* ---- Start and end --------------------------------------------------------------------------------------------------------------------------------------- */
static double jetway_get_double(void *refcon) { return *(const double *)refcon; }
static float jetway_get_float(void *refcon) { return *(const float *)refcon; }
static int jetway_get_int(void *refcon) { return *(const int *)refcon; }
static int jetway_get_plan(void *refcon, float *out, int offset, int count)
{
    int i;
    (void)refcon;
    if (!out) return UB_PLAN_FLOATS;
    if (offset < 0 || offset >= UB_PLAN_FLOATS) return 0;
    for (i = 0; i < count && offset + i < UB_PLAN_FLOATS; ++i) out[i] = jetway.packed[offset + i];
    return i;
}
static int jetway_get_places(void *refcon, int *out, int offset, int count)
{
    int i;
    (void)refcon;
    if (!out) return GS_SERVICES;
    for (i = 0; offset >= 0 && i < count && offset + i < GS_SERVICES; ++i) out[i] = jetway.place[offset + i];
    return i;
}
/* A new flight: X-Plane has put its bridges back, and nothing of the last stand counts */
static void jetway_reset(void)
{
    if (!jetway.ready) return;
    jet_clear(&jetway.j);
    jetway_vanish();
    jetway.look = jetway.stood = jetway.lat0 = jetway.lon0 = jetway.in.x = jetway.in.z = jetway.restore = 0.0; jetway.in.presses = jetway.listed = fp_services.on[GS_JETWAY] = 0;
    memset(&jetway.room, 0, sizeof(jetway.room)); memset(jetway.place, 0, sizeof(jetway.place));
    jetway_list_free(jetway.list); jetway.list = NULL;            /* another airport or scenery perhaps: until it has been read nothing is known, and a call waits */
    ++jetway.flight; jetway.again = 1; jetway.failed = 0; jetway.in.rows = -1; jetway.in.reach[0] = jetway.in.reach[1] = 0;
    jetway_publish();
}
/* openSAM reads its list when X-Plane loads the aircraft, not in a new flight with the same one */
void a380x_efb_aircraft_loaded(void) { jetway.asked = jetway.fixed = 0; }
static void jetway_init(void)
{
    static const A380XEfbPart part = {"jet", jetway_json, jetway_action};
    static const char *const names[7] = {"anchor_lat", "anchor_lon", "anchor_psi", "way", "canopy", "show", "lamps"};
    void *const values[7] = {&jetway.at.lat, &jetway.at.lon, &jetway.at.psi, &jetway.way, &jetway.canopy, &jetway.show, &jetway.j.lamps};
    char name[80];
    int i;
    memset(&jetway, 0, sizeof(jetway));
    jet_init(&jetway.j);
    jetway.sam_id = jetway.drawer_id = XPLM_NO_PLUGIN_ID; jetway.in.api = -1; jetway.in.rows = -1; jetway.in.upper = 1; jetway.drawn = -1;
    jetway.aircraft.door2 = NAN; jetway.says.says = SAM_LIST_UNCLEAR;
    jetway.elevation = optional_ref("sim/flightmodel/position/elevation"); jetway.height = optional_ref("sim/flightmodel/position/local_y");
    for (i = 0; i < 7; ++i) {
        const XPLMDataTypeID type = i < 3 ? xplmType_Double : i < 5 ? xplmType_Float : xplmType_Int;
        snprintf(name, sizeof(name), "a380x/xp12/ground/upper/%s", names[i]);
        jetway.published[i] = XPLMRegisterDataAccessor(name, type, 0, i >= 5 ? jetway_get_int : NULL, NULL, i == 3 || i == 4 ? jetway_get_float : NULL, NULL,
                                                       i < 3 ? jetway_get_double : NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, values[i], NULL);
    }
    jetway.published[7] = XPLMRegisterDataAccessor("a380x/xp12/ground/upper/plan", xplmType_FloatArray, 0, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                                                   jetway_get_plan, NULL, NULL, NULL, NULL, NULL);
    jetway.published[8] = XPLMRegisterDataAccessor("a380x/xp12/ground/place", xplmType_IntArray, 0, NULL, NULL, NULL, NULL, NULL, NULL, jetway_get_places, NULL,
                                                   NULL, NULL, NULL, NULL, NULL, NULL);
    a380x_efb_add_part(&part);
    jetway.ready = 1;
}
static void jetway_shutdown(void)
{
    int i;
    if (!jetway.ready) return;
    __atomic_store_n(&jetway.stop, 1, __ATOMIC_RELAXED);
    if (jetway_busy()) pthread_join(jetway.thread, NULL);
    jetway_list_free(jetway.reading); jetway_list_free(jetway.list); free(jetway.planning);
    if (jetway.handler) XPLMUnregisterCommandHandler(jetway.toggle, jetway_pressed, 1, NULL);
    for (i = 0; i < 9; ++i) if (jetway.published[i]) XPLMUnregisterDataAccessor(jetway.published[i]);
    memset(&jetway, 0, sizeof(jetway));
}
