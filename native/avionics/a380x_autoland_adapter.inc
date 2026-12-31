/* SPDX-License-Identifier: GPL-3.0-or-later
 * Distance to the tuned localizer antenna for the LAND / ROLL OUT laws (docs/AUTOLAND.md).
 * The FBW ROLL OUT law turns the localizer angle into a lateral deviation with nav_dme_nmi. X-Plane's
 * ILS DME is usually co-located with the glide antenna, abeam the touchdown zone, which would make
 * the roll-out centreline term several times too weak. The X-Plane navaid database gives the
 * localizer position by receiver frequency; nothing is written and no stock navigation is used.
 * Unity include of a380x_avionics.c after a380x_fcu_adapter.inc (fcu_localizer_distance_provider).
 */
/* The localizer nearest to `from` with this frequency: one entry does for both sides when they have the same one. */
typedef struct { int frequency, found; float search_at; double lat, lon, from_lat, from_lon; } AutolandLocalizer;
static struct { XPLMDataRef latitude, longitude; AutolandLocalizer of[2]; } autoland_loc;

static double autoland_distance_nm(double lat, double lon, double to_lat, double to_lon)
{
    const double radians = 0.017453292519943295;
    double dlat = (to_lat - lat) * radians, dlon = (to_lon - lon) * radians;
    double h = sin(dlat / 2) * sin(dlat / 2) + cos(lat * radians) * cos(to_lat * radians) * sin(dlon / 2) * sin(dlon / 2);
    return 2.0 * asin(fmin(1.0, sqrt(h))) * 3440.065;   /* mean Earth radius in nm */
}

static double autoland_localizer_distance(int side)
{
    AutolandLocalizer *a;
    double lat, lon;
    int frequency;
    float now = XPLMGetElapsedTime();
    if (side < 0 || side > 1) return -1;
    if (!autoland_loc.latitude) autoland_loc.latitude = XPLMFindDataRef("sim/flightmodel/position/latitude");
    if (!autoland_loc.longitude) autoland_loc.longitude = XPLMFindDataRef("sim/flightmodel/position/longitude");
    if (!autoland_loc.latitude || !autoland_loc.longitude) return -1;
    lat = XPLMGetDatad(autoland_loc.latitude); lon = XPLMGetDatad(autoland_loc.longitude);
    frequency = XPLMGetDatai(refs.side[side].nav_frequency);
    if (!isfinite(lat) || !isfinite(lon) || frequency <= 0) return -1;
    a = &autoland_loc.of[frequency == autoland_loc.of[0].frequency ? 0 : side];
    /* Re-resolve on a frequency change, and every 20 s (a nearer same-frequency localizer) while the aircraft moves: the search
     * goes through every navaid of the world, 6 to 8 ms in one frame. */
    if (frequency != a->frequency || ((now >= a->search_at || now + 60.0f < a->search_at) &&
                                      autoland_distance_nm(lat, lon, a->from_lat, a->from_lon) > 0.1)) {
        float flat = (float)lat, flon = (float)lon, olat = 0, olon = 0;
        int freq = frequency;
        XPLMNavRef ref = XPLMFindNavAid(NULL, NULL, &flat, &flon, &freq, xplm_Nav_ILS | xplm_Nav_Localizer);
        a->frequency = frequency; a->search_at = now + 20.0f; a->found = 0;
        a->from_lat = lat; a->from_lon = lon;
        if (ref != XPLM_NAV_NOT_FOUND) {
            XPLMGetNavAidInfo(ref, NULL, &olat, &olon, NULL, NULL, NULL, NULL, NULL, NULL);
            if (isfinite(olat) && isfinite(olon)) { a->lat = olat; a->lon = olon; a->found = 1; }
        }
    }
    return a->found ? autoland_distance_nm(lat, lon, a->lat, a->lon) : -1;
}
