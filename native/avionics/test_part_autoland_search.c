/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_autoland_adapter.inc on a mock SDK: the distance to the tuned localizer for both sides, with half of the searches in
 * the navaid database (XPLMFindNavAid) when they have the same frequency and none while the aircraft stands.
 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMNavigation.h"
#include "XPLMProcessing.h"

static struct { struct { XPLMDataRef nav_frequency; } side[2]; } refs;
#include "a380x_autoland_adapter.inc"

static double at_lat, at_lon;
static int tuned[2], searches;
static float clock_s;
/* two localizers on 110.90, 60 nm apart, and one on 111.50 */
static const struct { int freq; float lat, lon; } k_nav[3] = { { 11090, 50.0f, 8.0f }, { 11090, 51.0f, 8.0f }, { 11150, 50.0f, 8.1f } };
XPLMDataRef XPLMFindDataRef(const char *n) { return strstr(n, "latitude") ? &at_lat : strstr(n, "longitude") ? &at_lon : NULL; }
double XPLMGetDatad(XPLMDataRef r) { return *(double *)r; }
int XPLMGetDatai(XPLMDataRef r) { return *(int *)r; }
float XPLMGetElapsedTime(void) { return clock_s; }
static XPLMNavRef nearest(double lat, double lon, int freq)
{
    int k, best = XPLM_NAV_NOT_FOUND;
    for (k = 0; k < 3; ++k)
        if (k_nav[k].freq == freq && (best < 0 || autoland_distance_nm(lat, lon, k_nav[k].lat, k_nav[k].lon) < autoland_distance_nm(lat, lon, k_nav[best].lat, k_nav[best].lon))) best = k;
    return best;
}
XPLMNavRef XPLMFindNavAid(const char *a, const char *b, float *lat, float *lon, int *f, XPLMNavType t)
{
    (void)a; (void)b; (void)t;
    ++searches;
    return nearest(*lat, *lon, *f);
}
void XPLMGetNavAidInfo(XPLMNavRef r, XPLMNavType *t, float *la, float *lo, float *h, int *f, float *hd, char *id, char *nm, char *rg)
{ (void)t; (void)h; (void)f; (void)hd; (void)id; (void)nm; (void)rg; *la = k_nav[r].lat; *lo = k_nav[r].lon; }

static double right(int side)
{
    const XPLMNavRef r = nearest(at_lat, at_lon, tuned[side]);
    return r < 0 ? -1.0 : autoland_distance_nm(at_lat, at_lon, k_nav[r].lat, k_nav[r].lon);
}

int main(void)
{
    int t, s, late = 0;
    refs.side[0].nav_frequency = &tuned[0]; refs.side[1].nav_frequency = &tuned[1];
    /* 60 nm at 180 kt from the one on 110.90 to the other, both sides tuned to it */
    tuned[0] = tuned[1] = 11090; at_lon = 8.05;
    for (t = 0; t < 1200; ++t) {
        clock_s = 100.0f + (float)t; at_lat = 50.0 + t / 1200.0;
        for (s = 0; s < 2; ++s) late += fabs(autoland_localizer_distance(s) - right(s)) > 1e-6;
    }
    assert(searches == 60 && late <= 2 * 20);   /* one every 20 s, not two; the nearer one is found within 20 s */
    for (t = 0; t < 1200; ++t) { clock_s += 1.0f; for (s = 0; s < 2; ++s) assert(fabs(autoland_localizer_distance(s) - right(s)) < 1e-6); }
    assert(searches == 61);                     /* standing: that of the last place, and no more */
    /* the first officer tunes another one, back, then the captain does */
    tuned[1] = 11150; for (s = 0; s < 2; ++s) assert(fabs(autoland_localizer_distance(s) - right(s)) < 1e-6);
    assert(searches == 62);
    tuned[1] = 11090; for (s = 0; s < 2; ++s) assert(fabs(autoland_localizer_distance(s) - right(s)) < 1e-6);
    assert(searches == 62);
    tuned[0] = 11150; for (s = 0; s < 2; ++s) assert(fabs(autoland_localizer_distance(s) - right(s)) < 1e-6);
    assert(searches == 64);
    tuned[0] = 11330; assert(autoland_localizer_distance(0) == -1);     /* no localizer has it */
    tuned[0] = 0; assert(autoland_localizer_distance(0) == -1);
    at_lat = NAN; tuned[0] = 11090; assert(autoland_localizer_distance(0) == -1);
    printf("autoland: the tuned localizer for both sides, one search every 20 s of flight\n");
    return 0;
}
