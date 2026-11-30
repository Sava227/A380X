/* SPDX-License-Identifier: GPL-3.0-or-later
 * SimBrief OFP (XPLM-free): the fields the aircraft uses from www.simbrief.com/api/xml.fetcher.php?json=1,
 * named as FBW's simbriefParser.ts reads them (fbw-common/src/systems/shared/src/Simbrief), plus:
 *  - the route instructions of FBW's SimBriefUplinkAdapter.generateRouteInstructionsFromNavlog,
 *  - the step climbs of general.stepclimb_string ("YPAD/0280/LANOP/0300/...": waypoint / FL pairs, the first
 *    pair being the origin and the initial level; "LANOP/0300" = step to FL300 at LANOP),
 *  - climb / cruise / descent winds after FBW's SimBriefConnector (datalink router).
 * Weights are converted to kg (params.units "lbs" -> kg).
 * HTTP and threading: a380x_simbrief_net.c.
 */
#ifndef A380X_SIMBRIEF_H
#define A380X_SIMBRIEF_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define A380X_OFP_IDENT 12
#define A380X_OFP_LEVELS 16
#define A380X_OFP_STEPS 16
#define A380X_OFP_MAX_FIXES 400

enum { A380X_OFP_CLB = 0, A380X_OFP_CRZ, A380X_OFP_DSC };

typedef struct { float alt_ft, dir_true, spd_kt, oat_c; } A380XOfpWind;

typedef struct {
    char   ident[A380X_OFP_IDENT], type[8], via[A380X_OFP_IDENT];
    int    sid_star, stage;           /* is_sid_star; A380X_OFP_CLB / CRZ / DSC */
    double lat, lon;
    float  alt_ft, oat_c;
    int    nlev;
    A380XOfpWind lev[A380X_OFP_LEVELS];   /* wind_data.level[], ascending altitude */
} A380XOfpFix;

typedef struct { char ident[A380X_OFP_IDENT]; float alt_ft; } A380XOfpStep;

typedef struct {
    char  airline[8], flight_number[12], callsign[12], aircraft[8], reg[12];
    char  origin[8], origin_rwy[8], dest[8], dest_rwy[8], altn[8];
    char  origin_name[48], dest_name[48];
    float origin_trans_alt_ft, dest_trans_level_ft;      /* NAN when absent */
    float altn_crz_ft, altn_wind_dir, altn_wind_spd;
    int   ci;
    float crz_ft, tropo_ft, air_nm;
    double ete_s, sched_out, est_out, generated;          /* unix seconds; NAN when absent */
    char  route[2048];
    int   lbs;                                            /* the OFP was planned in lbs */
    /* kg */
    float taxi, trip, cont, altn_fuel, final_fuel, extra, block, tow_fuel, ldg_fuel;
    int   pax, bags;
    float cargo, freight, payload, zfw, tow, ldw, oew, pax_wt, bag_wt, max_zfw, max_tow, max_ldw;
    int   nsteps;
    A380XOfpStep step[A380X_OFP_STEPS];                   /* en-route steps (origin pair excluded) */
    int   nfix;
    A380XOfpFix *fix;                                     /* navlog.fix[] */
} A380XOfp;

/* 1 = parsed. On failure `err` says why (SimBrief "Error: ..." status, missing section, bad JSON). */
int  a380x_ofp_parse(const char *text, size_t len, A380XOfp *o, char *err, size_t errn);
void a380x_ofp_free(A380XOfp *o);

typedef enum {
    A380X_OFP_WAYPOINT, A380X_OFP_LATLON, A380X_OFP_AIRWAY, A380X_OFP_AWY_TERM, A380X_OFP_PROCEDURE, A380X_OFP_SID_TRANS
} A380XOfpChunkKind;
typedef struct { A380XOfpChunkKind kind; char ident[A380X_OFP_IDENT]; double lat, lon; } A380XOfpChunk;

/* Route instructions from the navlog (TOC / TOD / airports skipped). Returns the count (<= max). */
int a380x_ofp_route_chunks(const A380XOfp *o, A380XOfpChunk *out, int max);

/* Wind and OAT at `alt_ft` over a fix (vector interpolation between its wind_data levels, ends held). */
int a380x_ofp_wind_at(const A380XOfpFix *f, float alt_ft, A380XOfpWind *out);
/* Climb / descent wind profiles (FBW SimBriefConnector), thinned to `max` levels; descending altitude.
 * Returns the count. */
int a380x_ofp_climb_winds(const A380XOfp *o, A380XOfpWind *out, int max);
int a380x_ofp_descent_winds(const A380XOfp *o, A380XOfpWind *out, int max);
/* Cruise levels: the initial level and the step levels, in flight order, distinct; when there are more
 * than `max`, `max` of them spread over the cruise (first and last kept). */
int a380x_ofp_cruise_levels(const A380XOfp *o, float *alt_ft, int max);

#ifdef __cplusplus
}
#endif

#endif
