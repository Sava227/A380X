/* SPDX-License-Identifier: GPL-3.0-or-later
 * Offline test of the PRIM brake-to-vacate function (a380x_btv.h): runway sources, OANS exit and manual stop
 * distance, remaining distances on short final, the 500..300 ft landing-runway prediction and the clearing after
 * the landing. Runway: EGLL 27R-like, 3900 m due west from 51.4775 N 0.4333 W.
 */
#include <assert.h>
#include <stdio.h>
#include "a380x_btv.h"

static A380XBtvRunway runway(const char *ident, double lat, double lon, double brg, double len)
{
    A380XBtvRunway r;
    memset(&r, 0, sizeof(r));
    r.valid = 1;
    snprintf(r.ident, sizeof(r.ident), "%s", ident);
    r.thr_lat = lat; r.thr_lon = lon; r.bearing_true = brg; r.length_m = len;
    a380x_btv_place(lat, lon, brg, len, &r.end_lat, &r.end_lon);
    return r;
}
static void steps(A380XBtvPrim *p, A380XBtvPrimInputs *in, int n) { int i; for (i = 0; i < n; ++i) a380x_btv_prim_step(p, in); }

int main(void)
{
    A380XBtvPrim p;
    A380XBtvPrimInputs in;
    A380XBtvRunway r27r = runway("EGLL27R", 51.4775, -0.4333, 270.0, 3900.0), r27l = runway("EGLL27L", 51.4648, -0.4342, 270.0, 3660.0);
    A380XBtvRunway cands[2];
    double lat, lon;
    a380x_btv_prim_init(&p);
    memset(&in, 0, sizeof(in));
    in.dt = 0.05;

    /* FMS landing runway: length / bearing words, no exit yet */
    in.fms_runway = &r27l; steps(&p, &in, 2);
    assert(p.runway.valid && !strcmp(p.runway.ident, "EGLL27L") && p.rwy_length.valid && fabs(p.rwy_length.value - 3660.0) < 1e-6);
    assert(!p.req_stop.valid);
    /* the OANS selection takes priority; an exit 2600 m from the threshold: requested stopping distance 2200 m */
    in.oans_runway = &r27r; steps(&p, &in, 2);
    assert(!strcmp(p.runway.ident, "EGLL27R") && p.runway_is_oans);
    a380x_btv_place(r27r.thr_lat, r27r.thr_lon, 270.0, 2600.0, &lat, &lon);
    in.exit_set = 1; snprintf(in.exit_name, sizeof(in.exit_name), "A6"); in.exit_lat = lat; in.exit_lon = lon;
    steps(&p, &in, 2);
    assert(p.req_stop.valid && fabs(p.req_stop.value - 2200.0) < 1.0 && !strcmp(p.nd_message, "BTV 27R/A6"));
    printf("OANS 27R exit A6: requested stopping distance %.0f m, ND \"%s\"\n", p.req_stop.value, p.nd_message);
    /* the manual BTV STOP DISTANCE replaces it */
    in.manual_stop_m = 1800.0; steps(&p, &in, 2);
    assert(fabs(p.req_stop.value - 1400.0) < 1.0 && !strcmp(p.nd_message, "BTV 27R/MANUAL") && !strcmp(p.exit_name, "N/A"));
    in.manual_stop_m = 0.0;

    /* short final, 2 NM out at 600 ft... no remaining distances above 600 ft or outside phases 9..11 */
    in.ra_valid = 1; in.ra_ft = 700.0; in.fws_phase = 10; in.ppos_valid = 1; in.vs_max_fpm = -700.0;
    a380x_btv_place(r27r.thr_lat, r27r.thr_lon, 90.0, 3700.0, &in.lat, &in.lon);
    steps(&p, &in, 6);
    assert(!p.rem_exit.valid && !p.rem_end.valid);
    in.ra_ft = 550.0; steps(&p, &in, 6);
    assert(p.rem_end.valid && fabs(p.rem_end.value - 3500.0) < 1.0 && p.rem_exit.valid && fabs(p.rem_exit.value - 1400.0) < 1.0);
    /* rolling out 1500 m past the threshold: 2400 m to the end, 300 m to the exit */
    in.ra_ft = 0.0; a380x_btv_place(r27r.thr_lat, r27r.thr_lon, 270.0, 1500.0, &in.lat, &in.lon); steps(&p, &in, 6);
    assert(fabs(p.rem_end.value - 2400.0) < 1.0 && fabs(p.rem_exit.value - 300.0) < 1.0);
    printf("roll-out at 1500 m: %.0f m to the exit, %.0f m to the runway end\n", p.rem_exit.value, p.rem_end.value);
    /* BTV braked on the ground, then disarmed: selection cleared */
    in.on_ground = 1; in.autobrake_mode = 1; in.autobrake_active = 1; steps(&p, &in, 6);
    in.autobrake_active = 0; in.autobrake_mode = 0; steps(&p, &in, 6);
    assert(!p.runway.valid && !p.req_stop.valid && !p.nd_message[0]);
    printf("BTV disarmed on the ground: selection cleared\n");

    /* prediction: 400 ft RA, 1.2 NM out on the 27L centreline, heading 270: 27L picked, not 27R */
    cands[0] = r27r; cands[1] = r27l;
    a380x_btv_place(r27l.thr_lat, r27l.thr_lon, 90.0, 2300.0, &lat, &lon);
    assert(a380x_btv_predict_runway(cands, 2, lat, lon, 270.0, 400.0) == 1);
    assert(a380x_btv_predict_runway(cands, 2, lat, lon, 90.0, 400.0) == -1);          /* not aligned */
    /* in the window it replaces the FMS runway and flags the different runway (BTV reverts to HI) */
    a380x_btv_prim_init(&p);
    memset(&in, 0, sizeof(in));
    in.dt = 0.05; in.fms_runway = &r27r; steps(&p, &in, 2);
    in.ra_valid = 1; in.ra_ft = 340.0; in.fws_phase = 10; in.ppos_valid = 1; in.lat = lat; in.lon = lon; in.vs_max_fpm = -700;
    in.predicted_runway = &r27l; steps(&p, &in, 6);
    assert(!strcmp(p.runway.ident, "EGLL27L") && p.appr_different_runway && !strcmp(p.nd_message, "RWY27L"));
    printf("prediction at 340 ft: %s, BTV_APPR_DIFFERENT_RUNWAY %d\n", p.runway.ident, p.appr_different_runway);
    puts("BTV PRIM core: runway sources, OANS exit, manual distance, remaining distances, prediction, clearing passed");
    return 0;
}
