/* SPDX-License-Identifier: GPL-3.0-or-later
 * The NDs' list of the airports around the aircraft (a380x_efis_nd.inc) on a made-up navigation database: always complete
 * after the first scan, the nearest airport out of it always the true one, and no blocking search of the world's navaids
 * (XPLMFindNavAid) during the flight.
 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <XPLMDataAccess.h>
#include <XPLMNavigation.h>
#include <XPLMPlanes.h>
#include <XPLMScenery.h>
#include <XPLMGraphics.h>
#include <XPLMUtilities.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define DISPLAY_NATIVE_ND 0

enum { HELIPADS = 2600, BIG_AIRPORT = HELIPADS - 1, FIRST_FIX = 3000, NAVAIDS = 60000 };
static struct { float lat, lon; char id[8]; const char *name; } db[NAVAIDS];
static int searches, asked;
static XPLMNavType kind_of(int n) { return n < FIRST_FIX ? xplm_Nav_Airport : n < FIRST_FIX + 500 ? xplm_Nav_VOR : n < FIRST_FIX + 900 ? xplm_Nav_NDB : xplm_Nav_Fix; }
static double apart(double la, double lo, double lb, double lp)
{
    const double r = M_PI / 180;
    double h = pow(sin((lb - la) * r / 2), 2) + cos(la * r) * cos(lb * r) * pow(sin((lp - lo) * r / 2), 2);
    return 2 * 3440.065 * asin(sqrt(h));
}
static int nearest_of(double lat, double lon, XPLMNavType t, int helipads)
{
    double best = 1e9; int at = -1;
    for (int n = 0; n < NAVAIDS; ++n) { double d; if (kind_of(n) != t || (!helipads && db[n].name[0] == '[')) continue; d = apart(lat, lon, db[n].lat, db[n].lon); if (d < best) { best = d; at = n; } }
    return at;
}
static int true_nearest(double lat, double lon, XPLMNavType t) { return nearest_of(lat, lon, t, 0); }
XPLMNavRef XPLMGetFirstNavAid(void) { return 0; }
XPLMNavRef XPLMGetNextNavAid(XPLMNavRef r) { return r + 1 < NAVAIDS ? r + 1 : XPLM_NAV_NOT_FOUND; }
XPLMNavRef XPLMFindFirstNavAidOfType(XPLMNavType t) { assert(t == xplm_Nav_Airport); return 0; }
XPLMNavRef XPLMFindLastNavAidOfType(XPLMNavType t) { assert(t == xplm_Nav_Airport); return FIRST_FIX - 1; }
XPLMNavRef XPLMFindNavAid(const char *a, const char *b, float *lat, float *lon, int *f, XPLMNavType t)
{ (void)a; (void)b; (void)f; ++searches; return nearest_of(*lat, *lon, t, 1); }
void XPLMGetNavAidInfo(XPLMNavRef r, XPLMNavType *t, float *lat, float *lon, float *h, int *f, float *hdg, char *id, char *name, char *reg)
{
    (void)h; (void)f; (void)hdg; (void)reg; ++asked;
    if (name) strcpy(name, db[r].name);
    if (t) *t = kind_of(r);
    if (lat) *lat = db[r].lat;
    if (lon) *lon = db[r].lon;
    if (id) strcpy(id, db[r].id);
}
static double at_lat = 45.0, at_lon = 5.0;
static const char *const names[] = {"sim/flightmodel/position/latitude", "sim/flightmodel/position/longitude",
    "sim/flightmodel/position/true_psi", "sim/flightmodel/position/mag_psi", "sim/flightmodel/position/psi", "sim/flightmodel/position/hpath"};
static float way[4] = {10, 10, 10, 10};
XPLMDataRef XPLMFindDataRef(const char *n) { for (int i = 0; i < 6; ++i) if (!strcmp(n, names[i])) return (XPLMDataRef)&names[i]; return (XPLMDataRef)"other"; }
double XPLMGetDatad(XPLMDataRef r) { return r == (XPLMDataRef)&names[0] ? at_lat : r == (XPLMDataRef)&names[1] ? at_lon : 1000.0; }
float XPLMGetDataf(XPLMDataRef r) { for (int i = 0; i < 4; ++i) if (r == (XPLMDataRef)&names[2 + i]) return way[i]; return 10.0f; }
int XPLMGetDatai(XPLMDataRef r) { (void)r; return 0; }
int XPLMGetDatavi(XPLMDataRef r, int *v, int o, int n) { (void)r; (void)v; (void)o; (void)n; return 0; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int o, int n) { (void)r; (void)v; (void)o; (void)n; return 0; }
int XPLMGetDatab(XPLMDataRef r, void *v, int o, int n) { (void)r; (void)v; (void)o; (void)n; return 0; }
int XPLMCountFMSEntries(void) { return 0; }
int XPLMGetDestinationFMSEntry(void) { return 0; }
int XPLMGetDisplayedFMSEntry(void) { return 0; }
void XPLMGetFMSEntryInfo(int i, XPLMNavType *t, char *id, XPLMNavRef *r, int *a, float *la, float *lo) { (void)i; (void)t; (void)id; (void)r; (void)a; (void)la; (void)lo; }
XPLMProbeRef XPLMCreateProbe(XPLMProbeType t) { (void)t; return (XPLMProbeRef)db; }
void XPLMDestroyProbe(XPLMProbeRef p) { (void)p; }
XPLMProbeResult XPLMProbeTerrainXYZ(XPLMProbeRef p, float x, float y, float z, XPLMProbeInfo_t *o) { (void)p; (void)x; (void)y; (void)z; (void)o; return xplm_ProbeMissed; }
static struct { double lat, lon; } probed[64];
static int probes;
void XPLMWorldToLocal(double a, double b, double c, double *x, double *y, double *z) { probed[probes % 64].lat = a; probed[probes++ % 64].lon = b; *x = a; *y = b; *z = c; }
void XPLMLocalToWorld(double a, double b, double c, double *x, double *y, double *z) { *x = a; *y = b; *z = c; }

#include "a380x_terrain.h"
#define SCAN_STEP .28f   /* seconds a frame: these 60,000 navaids then take as long as the 335,000 of X-Plane at 20 a second */
static struct { int mode, zoom; float range_nm; } efis[2];
static float ground_speed_knots, ground_track_degrees;
#include "a380x_efis_nd.inc"

static int nearest_right(void)
{
    float nm;
    const EfisNdNavPoint *p = efis_nd_nearest_to(&nd_data, at_lat, at_lon, &nm);
    const int best = true_nearest(at_lat, at_lon, xplm_Nav_Airport);
    return p && !strcmp(p->id, db[best].id) && fabs(nm - apart(at_lat, at_lon, db[best].lat, db[best].lon)) < .01;
}

/* The vertical display's terrain lies along the way over the ground from true north (when slow: ahead), at New York as at San
 * Francisco, with X-Plane's local axes leaning by three degrees. Three probes a column, the middle one on the axis. */
static void test_vd_axis(void)
{
    static const float variation[] = {13, -13, 16, 0, -60};
    for (int v = 0; v < 5; ++v) for (int h = 0; h < 360; h += 15) for (int slow = 0; slow < 2; ++slow) {
        const float drift = 7, lean = 3;
        way[0] = (float)h; way[1] = remainderf(h - variation[v], 360); way[2] = h - lean; way[3] = h - lean + drift;
        ground_speed_knots = slow ? 10 : 250; ground_track_degrees = way[1] + drift;
        nd_data.true_heading = way[0]; nd_data.lat = at_lat; nd_data.lon = at_lon; nd_data.position_valid = 1;
        efis[0].mode = 2; efis[0].range_nm = 40; probes = 0; memset(&nd_data.vd[0], 0, sizeof(nd_data.vd[0]));
        efis_nd_update_vd_terrain(0);
        assert(probes == 18);
        for (int c = 0; c < 6; ++c) {
            const double north = probed[3 * c + 1].lat - at_lat, east = (probed[3 * c + 1].lon - at_lon) * cos(at_lat * M_PI / 180);
            assert(fabs(remainder(atan2(east, north) * 180 / M_PI - h - (slow ? 0 : drift), 360)) < .2);
        }
    }
}

int main(void)
{
    int n, frames, first_scan = 0, least = EFIS_ND_NAV_MAX, checks = 0;
    char icao[5];
    srand(7);
    for (n = 0; n < NAVAIDS; ++n) {
        db[n].lat = 35.0f + 20.0f * (float)rand() / (float)RAND_MAX; db[n].lon = -10.0f + 40.0f * (float)rand() / (float)RAND_MAX;
        snprintf(db[n].id, sizeof(db[n].id), "%c%c%c%c", 'A' + n / 17576 % 26, 'A' + n / 676 % 26, 'A' + n / 26 % 26, 'A' + n % 26);
        db[n].name = "Field";
    }
    /* a city like Sao Paulo: 400 helipads and seaplane bases within 3 nm, its airport 8 nm east of it, a helipad beside its runway */
    for (n = HELIPADS; n < FIRST_FIX; ++n) {
        double r = 3.0 / 60 * sqrt((double)rand() / RAND_MAX), a = 2 * M_PI * rand() / RAND_MAX;
        db[n].lat = (float)(38.0 + r * sin(a)); db[n].lon = (float)(20.0 + r * cos(a) / cos(38 * M_PI / 180));
        db[n].name = n % 20 ? "[H] Hospital" : "[S] Harbour";
    }
    db[BIG_AIRPORT].lat = 38.0f; db[BIG_AIRPORT].lon = (float)(20.0 + 8.0 / 60 / cos(38 * M_PI / 180));
    db[FIRST_FIX - 1].lat = 38.0f + 1.0f / 60; db[FIRST_FIX - 1].lon = db[BIG_AIRPORT].lon;
    efis_nd_init();
    test_vd_axis(); memset(&nd_data, 0, sizeof(nd_data)); memset(efis, 0, sizeof(efis)); ground_speed_knots = 0;
    /* loaded: the nearest airport from the first frame on, the others follow */
    efis_nd_update(.02f);
    assert(searches == 4 && nd_data.nav_scanning && nd_data.nav_count[0] >= 1);
    assert(nearest_right());
    while (nd_data.nav_scanning) { efis_nd_update(.02f); assert(++first_scan < 200); }
    for (n = 0; n < EFIS_ND_NAV_KINDS; ++n) assert(nd_data.nav_count[n] == EFIS_ND_NAV_MAX);
    /* an hour at 480 kt, north-east, 20 frames a second */
    for (frames = 0; frames < 72000; ++frames) {
        at_lat += 480.0 / 3600 / 20 / 60 * .6; at_lon += 480.0 / 3600 / 20 / 60 * .8 / cos(at_lat * M_PI / 180);
        efis_nd_update(.05f);
        assert(!nd_data.nav_scanning);                              /* complete all the time: the ND's airports do not vanish */
        for (n = 0; n < EFIS_ND_NAV_KINDS; ++n) if (nd_data.nav_count[n] < least) least = nd_data.nav_count[n];
        if (frames % 100 == 0) { assert(nearest_right()); ++checks; }
    }
    assert(searches == 4 && least == EFIS_ND_NAV_MAX);
    assert(asked > 60 * NAVAIDS);                                   /* and it did scan again on the way */
    assert(efis_nd_nearest_airport(700, icao) == 1);
    /* a new flight somewhere else: the old list is gone at once */
    at_lat = 36.5; at_lon = -8; efis_nd_rescan(); efis_nd_update(.05f);
    assert(searches == 8 && nd_data.nav_scanning && nd_data.nav_count[3] == 1);   /* the waypoints come last: only the first one yet */
    assert(nearest_right());
    /* also when it comes in the middle of a repeated scan */
    while (nd_data.nav_scanning) efis_nd_update(.05f);
    for (n = 0; n < 900 && !nd_source.again; ++n) { if (at_lat < 37.5) at_lat += .02; efis_nd_update(.05f); }
    assert(nd_source.again); at_lat = 37; efis_nd_rescan(); efis_nd_update(.05f);
    assert(nd_data.nav_scanning && !nd_source.again && searches == 12);
    while (nd_data.nav_scanning) efis_nd_update(.05f);
    assert(nearest_right());
    /* over the city to its airport at 250 kt: the helipads neither push it off the list nor count as the nearest airport */
    at_lat = 38.0; at_lon = 20.0; efis_nd_rescan(); efis_nd_update(SCAN_STEP);
    assert(nd_data.nav_scanning && nd_data.nav_count[0] == EFIS_ND_NAV_MAX && nearest_right());   /* a helipad is the nearest: the airports are there in the first frame */
    while (nd_data.nav_scanning) efis_nd_update(SCAN_STEP);
    for (frames = 0; at_lon < db[BIG_AIRPORT].lon; ++frames) {
        at_lon += 250.0 / 3600 * SCAN_STEP / 60 / cos(at_lat * M_PI / 180); efis_nd_update(SCAN_STEP);
        assert(nearest_right());
    }
    assert(frames > 400);
    at_lat = 38.0 + .8 / 60; efis_nd_update(SCAN_STEP);             /* the end of its runway: a helipad is nearer */
    assert(nearest_right() && nearest_of(at_lat, at_lon, xplm_Nav_Airport, 1) == FIRST_FIX - 1);
    /* the aircraft is put somewhere else without a message of X-Plane's (a saved situation, the map): as for a new flight */
    n = searches; at_lat = 52.0; at_lon = 2.0; efis_nd_update(SCAN_STEP);
    assert(searches == n + 4 && nd_data.nav_scanning && nearest_right());
    while (nd_data.nav_scanning) efis_nd_update(SCAN_STEP);
    assert(nearest_right());
    /* only some 75 nm away, like Frankfurt and Cologne: the 64 nearest of the old place do not reach that far */
    for (n = 0; n < 40; ++n) efis_nd_update(SCAN_STEP);
    assert(!nd_data.nav_scanning);
    n = searches; at_lat = 50.9; at_lon = 1.0; efis_nd_update(SCAN_STEP);
    assert(searches == n + 4 && nd_data.nav_scanning && nearest_right());
    while (nd_data.nav_scanning) efis_nd_update(SCAN_STEP);
    assert(nearest_right());
    /* dragging the replay's slider: 10 nm every frame for a second and a half. Not more than one search a second, and right at the end */
    n = searches;
    for (frames = 0; frames < 30; ++frames) { at_lat -= 10. / 60; efis_nd_update(.05f); }
    assert(searches > n && searches <= n + 8);
    for (frames = 0; frames < 25; ++frames) efis_nd_update(.05f);
    assert(nearest_right());
    /* 16 times the speed at 10 frames a second is no jump */
    while (nd_data.nav_scanning) efis_nd_update(SCAN_STEP);
    n = searches;
    for (frames = 0; frames < 200; ++frames) { at_lat += 520.0 / 3600 * 16 / 10 / 60; efis_nd_update(.1f); }
    assert(searches == n);
    efis_nd_shutdown();
    printf("nav scan: nearest airport right at %d places of an hour's flight, list always complete, no search in flight\n", checks);
    return 0;
}
