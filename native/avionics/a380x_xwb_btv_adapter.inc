/* SPDX-License-Identifier: GPL-3.0-or-later
 * Brake to vacate and ROW/ROP: the X-Plane side of the Project XWB port (a380x_xwb_btv.h).
 *  - Airport: the apt.dat block of the OANS-selected airport, else the FMS destination in flight, else the nearest
 *    airport within 40 km, from the scenery packs in X-Plane's order (airport_source.paths, a380x_efis_airport.inc),
 *    read on a worker thread.
 *  - Runway: the OANS selection (xp-kit nd_btv via btva_oans_select), else the FMS landing runway, else the runway
 *    the aircraft is lined up with. Exit: the OANS exit by name, else the nearest XWB exit to its position, else the
 *    BTV STOP DISTANCE; without an OANS selection the exit XWB recommends for the estimated touchdown speed.
 *  - The BCU (a380x_center_right.inc -> btva_autobrake_inputs every step) arms BTV with the AUTO BRK selector and
 *    brakes with the core's demand. The ND pages get the FBW L:vars through the "btv" object (a380x_xpkit_nd_data.inc).
 *  - shortcut: the callouts (RWY TOO SHORT, SET / KEEP MAX REVERSE, BRAKE MAX BRAKING, AUTO BRAKE OFF) and the BTV
 *    messages go to the A380XAFS log only (no recordings shipped); add aurals once there are sounds.
 * Unity-build include of a380x_avionics.c after the FMS, FWS and EFIS airport code.
 */
#ifndef A380X_XWB_BTV_ADAPTER_INC
#define A380X_XWB_BTV_ADAPTER_INC
#include <pthread.h>
#include "a380x_xwb_btv.h"

typedef struct {
    char icao[8];
    int path_count;
    char (*paths)[EFIS_AIRPORT_PATH_SIZE];
    XwbAirport apt;
} BtvaJob;

static struct {
    XwbAirport apt;
    XwbBtv b;
    char oans_ident[16], oans_exit[16], fms_dest[8];
    double oans_exit_lat, oans_exit_lon, oans_manual_m;
    int oans_cond;                 /* LDG PERF CODE: 0 AUTO, 6 DRY .. 1 POOR (OANS LANDING tab) */
    const char *cond_name; double cond_max;   /* the runway condition used, for the ND (ROW lines) */
    double timer, now, s, v;
    int on_ground, last_mode;
    char last_msg[48];
    char missing[8];               /* the last airport no scenery pack has: not asked for again (was every 2 s) */
    unsigned clear_generation;
    /* worker */
    pthread_t thread;
    int busy, done;
    BtvaJob *job;
    XPLMDataRef lat, lon, gs, elev, hpath, vh, agl, mass, oat, wspd, wdir, tpsi, mpsi, fric, thr, rev;
    int bound;
} btva;

static pthread_mutex_t btva_lock = PTHREAD_MUTEX_INITIALIZER;
static const char *const btva_say_text[] = {"", "RUNWAY TOO SHORT", "SET MAX REVERSE", "KEEP MAX REVERSE",
                                            "BRAKE MAX BRAKING", "AUTO BRAKE OFF"};

/* Worker: the first scenery pack whose apt.dat has the airport (its own ID, or 1302 icao_code / local_code). */
static void *btva_load(void *arg)
{
    BtvaJob *job = (BtvaJob *)arg;
    char line[2048], id[16];
    int p;
    for (p = 0; p < job->path_count && !job->apt.header; ++p) {
        FILE *f = fopen(job->paths[p], "rb");
        long block = 0, pos = 0;
        int in = 0, take_next = 0;
        if (!f) continue;
        while (fgets(line, sizeof(line), f)) {
            if (!in) {
                if (xwb_header_icao(line, id, sizeof(id))) {
                    block = pos;
                    in = take_next || !strcmp(id, job->icao);
                    take_next = 0;
                } else if (!strncmp(line, "1302 ", 5) && !take_next) {
                    char key[32], val[16];
                    if (sscanf(line, "%*d %31s %15s", key, val) == 2 && (!strcmp(key, "icao_code") || !strcmp(key, "local_code"))
                        && !strcmp(val, job->icao) && !fseek(f, block, SEEK_SET)) {
                        pos = block; take_next = 1;   /* re-read this airport's block from its header */
                        continue;
                    }
                }
            }
            pos += (long)strlen(line);
            if (in && xwb_apt_line(&job->apt, line)) break;
        }
        fclose(f);
    }
    if (job->apt.header) snprintf(job->apt.icao, sizeof(job->apt.icao), "%s", job->icao);
    xwb_apt_finish(&job->apt);
    pthread_mutex_lock(&btva_lock);
    btva.done = 1;
    pthread_mutex_unlock(&btva_lock);
    return NULL;
}

static void btva_request(const char *icao)
{
    BtvaJob *job;
    if (btva.busy || !icao[0] || !strcmp(icao, btva.apt.icao) || !strcmp(icao, btva.missing) || airport_source.path_count <= 0) return;
    job = (BtvaJob *)calloc(1, sizeof(*job));
    if (!job) return;
    job->paths = (char (*)[EFIS_AIRPORT_PATH_SIZE])malloc((size_t)airport_source.path_count * EFIS_AIRPORT_PATH_SIZE);
    if (!job->paths) { free(job); return; }
    memcpy(job->paths, airport_source.paths, (size_t)airport_source.path_count * EFIS_AIRPORT_PATH_SIZE);
    job->path_count = airport_source.path_count;
    snprintf(job->icao, sizeof(job->icao), "%s", icao);
    btva.done = 0;
    if (pthread_create(&btva.thread, NULL, btva_load, job)) { free(job->paths); free(job); return; }
    btva.job = job; btva.busy = 1;
}

/* Join a finished load; swap it in while BTV is not armed (the core points into the airport). Returns 1 on swap. */
static int btva_collect(int wait)
{
    int done;
    if (!btva.busy) return 0;
    pthread_mutex_lock(&btva_lock);
    done = btva.done;
    pthread_mutex_unlock(&btva_lock);
    if (!done && !wait) return 0;
    if (!wait && btva.b.mode != XWB_OFF && btva.b.mode != XWB_DONE) return 0;
    pthread_join(btva.thread, NULL);
    btva.busy = 0;
    if (!wait && btva.job->apt.header) {
        afs_log("BTV: %s %s loaded, %d runways, %d taxi nodes", btva.job->apt.icao, btva.job->apt.name,
                btva.job->apt.n_rwys, btva.job->apt.n_nodes);
        xwb_btv_select_runway(&btva.b, &btva.apt, NULL);
        xwb_apt_free(&btva.apt);
        btva.apt = btva.job->apt;
    } else {
        if (!wait) {
            afs_log("BTV: airport %s not in the scenery (%d apt.dat files searched)", btva.job->icao, btva.job->path_count);
            snprintf(btva.missing, sizeof(btva.missing), "%s", btva.job->icao);
        }
        xwb_apt_free(&btva.job->apt);
    }
    free(btva.job->paths); free(btva.job);
    btva.job = NULL;
    return 1;
}

static void btva_shutdown(void)
{
    btva_collect(1);
    xwb_apt_free(&btva.apt);
    xwb_btv_init(&btva.b);
}

static void btva_bind(void)
{
    if (btva.bound) return;
    btva.lat = XPLMFindDataRef("sim/flightmodel/position/latitude");
    btva.lon = XPLMFindDataRef("sim/flightmodel/position/longitude");
    btva.gs = XPLMFindDataRef("sim/flightmodel/position/groundspeed");
    btva.elev = XPLMFindDataRef("sim/flightmodel/position/elevation");
    btva.hpath = XPLMFindDataRef("sim/flightmodel/position/hpath");
    btva.vh = XPLMFindDataRef("sim/flightmodel/position/vh_ind");
    btva.agl = XPLMFindDataRef("sim/flightmodel/position/y_agl");
    btva.mass = XPLMFindDataRef("sim/flightmodel/weight/m_total");
    btva.oat = XPLMFindDataRef("sim/cockpit2/temperature/outside_air_temp_degc");
    btva.wspd = XPLMFindDataRef("sim/cockpit2/gauges/indicators/wind_speed_kts");
    btva.wdir = XPLMFindDataRef("sim/cockpit2/gauges/indicators/wind_heading_deg_mag");
    btva.tpsi = XPLMFindDataRef("sim/flightmodel/position/true_psi");
    btva.mpsi = XPLMFindDataRef("sim/flightmodel/position/mag_psi");
    btva.fric = XPLMFindDataRef("sim/weather/region/runway_friction");
    btva.thr = XPLMFindDataRef("sim/cockpit2/engine/actuators/throttle_ratio_all");
    btva.rev = XPLMFindDataRef("sim/flightmodel2/engines/thrust_reverser_deploy_ratio");
    xwb_btv_init(&btva.b);
    btva.last_mode = XWB_OFF;
    btva.bound = btva.lat && btva.lon && btva.gs;
}
static double btva_get(XPLMDataRef r)
{
    double v;
    int t;
    if (!r) return NAN;
    t = XPLMGetDataRefTypes(r);
    v = (t & xplmType_Double) ? XPLMGetDatad(r) : (t & xplmType_Float) ? (double)XPLMGetDataf(r) : (double)XPLMGetDatai(r);
    return isfinite(v) ? v : NAN;
}
static double btva_or(double v, double fallback) { return isfinite(v) ? v : fallback; }

/* From a380x_xpkit_adapter.inc: an ND page's OANS selection changed (the last page to change wins). */
/* runway: "EGLL27R", optionally "/<code>" with the LDG PERF CODE (oans-xwb-layer.js; the v10 struct has no field). */
static inline void btva_oans_select(const char *runway, const char *exit, double lat, double lon, double manual_m)
{
    const char *slash = strchr(runway, '/');
    btva.oans_cond = slash && slash[1] >= '1' && slash[1] <= '6' && !slash[2] ? slash[1] - '0' : 0;
    snprintf(btva.oans_ident, sizeof(btva.oans_ident), "%.*s", slash ? (int)(slash - runway) : 15, runway);
    snprintf(btva.oans_exit, sizeof(btva.oans_exit), "%s", exit);
    btva.oans_exit_lat = lat; btva.oans_exit_lon = lon;
    btva.oans_manual_m = manual_m;
}

/* "EGLL27R" -> "EGLL" + "27R" (the designator is the trailing 2 digits + L/C/R) */
static int btva_split_ident(const char *ident, char *icao, char *rwy)
{
    size_t n = strlen(ident), d;
    if (n < 5 || n > 11) return 0;
    d = (ident[n - 1] == 'L' || ident[n - 1] == 'R' || ident[n - 1] == 'C') ? n - 3 : n - 2;
    if (d < 3 || d > 7 || ident[d] < '0' || ident[d] > '9' || ident[d + 1] < '0' || ident[d + 1] > '9') return 0;
    snprintf(icao, 8, "%.*s", (int)d, ident);
    snprintf(rwy, 4, "%s", ident + d);
    return 1;
}

/* Runway and exit for the core while BTV is not armed (an armed core disarms on any change, Lua btv_step). */
static void btva_select(double lat, double lon, double track, int airborne)
{
    XwbBtv *b = &btva.b;
    const XwbEnd *E = NULL;
    char icao[8] = "", rwy[4] = "";
    const A380XFplnPlan *plan = fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    int oans = btva_split_ident(btva.oans_ident, icao, rwy), i, exit = -1;
    if (oans && !strcmp(icao, btva.apt.icao)) E = xwb_find_end(&btva.apt, rwy);
    else if (!oans && plan && plan->pri.dest_rwy[0] && !strcmp(plan->pri.dest_icao, btva.apt.icao)) E = xwb_find_end(&btva.apt, plan->pri.dest_rwy);
    if (!E && !oans && airborne) E = xwb_aligned_end(&btva.apt, lat, lon, track);
    if (E != b->rwy) xwb_btv_select_runway(b, &btva.apt, E);
    if (!E) return;
    if (oans && btva.oans_exit[0]) {
        for (i = 0; i < b->n_exits && exit < 0; ++i) if (!strcmp(b->exits[i].name, btva.oans_exit)) exit = i;
        if (exit < 0 && !(btva.oans_exit_lat == 0.0 && btva.oans_exit_lon == 0.0)) {
            double s, d, best = 300.0;   /* the OANS exit point is where it leaves the runway */
            xwb_rwy_sd(E, btva.oans_exit_lat, btva.oans_exit_lon, &s, &d);
            for (i = 0; i < b->n_exits; ++i) if (fabs(b->exits[i].s - s) < best) { best = fabs(b->exits[i].s - s); exit = i; }
        }
    } else if (!oans && b->rec_idx >= 0) exit = b->rec_idx;
    b->exit_idx = exit;
    b->manual_dist = oans && exit < 0 && btva.oans_manual_m > 0 ? btva.oans_manual_m : 0.0;
}

/* One BTV step and the BCU's BTV inputs (called by the autobrake step, dt 0 from a click: last outputs kept). */
static void btva_autobrake_inputs(A380XAutobrakeInputs *in, double dt, int autobrake_mode, int autobrake_active)
{
    XwbBtv *b = &btva.b;
    XwbBtvIn x;
    const A380XFmsOutputs *fms = a380x_fms_outputs(&fmsa_fms);
    const A380XFplnPlan *plan = fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    double ra = refs.side[0].radio_altitude_value, d;
    (void)autobrake_active;
    btva_bind();
    if (!btva.bound) return;
    if (dt > 0.0) {
        memset(&x, 0, sizeof(x));
        btva.now += dt;
        x.dt = dt; x.now = btva.now;
        x.lat = btva_get(btva.lat); x.lon = btva_get(btva.lon);
        x.gs = btva_or(btva_get(btva.gs), 0.0);
        x.elev_m = btva_or(btva_get(btva.elev), 0.0);
        x.track_deg = btva_or(btva_get(btva.hpath), 0.0);
        x.vs_mps = btva_or(btva_get(btva.vh), 0.0);
        x.ra_ft = refs.side[0].radio_altitude_valid && isfinite(ra) ? ra : btva_or(btva_get(btva.agl), 0.0) * 3.28084;
        x.main_gnd = in->main_compressed; x.nose_gnd = in->nose_compressed;
        x.spoiler_deg = in->ground_spoilers_out ? 45.0 : 0.0;
        x.crew_pedal = fmax(in->pedal_left, in->pedal_right);
        x.thr = btva_or(btva_get(btva.thr), 0.0);
        if (btva.rev) {   /* A380: reversers on the inner engines 2 and 3 */
            float rev[3] = {0, 0, 0};
            XPLMGetDatavf(btva.rev, rev, 0, 3);
            x.rev[0] = rev[1]; x.rev[1] = rev[2];
        }
        x.arm_request = autobrake_mode == A380X_AB_BTV;
        x.autobrake_set = autobrake_mode >= A380X_AB_LO && autobrake_mode <= A380X_AB_HI;
        x.friction = btva_or(btva_get(btva.fric), 0.0);
        x.rwycc = btva.oans_cond;
        btva.cond_max = xwb_condition(x.rwycc, x.friction, &btva.cond_name).max;
        x.vapp_kt = fms && isfinite(fms->approach_vapp_knots) && fms->approach_vapp_knots > 0 ? fms->approach_vapp_knots : NAN;
        x.mass_kg = btva_or(btva_get(btva.mass), 0.0);
        x.oat_c = btva_or(btva_get(btva.oat), 15.0);
        x.wind_kt = btva_or(btva_get(btva.wspd), 0.0);
        x.wind_dir_true = btva_or(btva_get(btva.wdir), 0.0) + btva_or(btva_get(btva.tpsi), 0.0) - btva_or(btva_get(btva.mpsi), 0.0);
        x.apt_elev_ft = btva.apt.elev_ft;
        if (!isfinite(x.lat) || !isfinite(x.lon)) return;
        /* airport: every 2 s */
        btva.timer += dt;
        if (btva.timer >= 2.0) {
            char icao[8] = "", rwy[4];
            btva.timer = 0.0;
            if (!btva_split_ident(btva.oans_ident, icao, rwy)) {
                if (!x.main_gnd && plan && plan->pri.dest_icao[0]) snprintf(icao, sizeof(icao), "%s", plan->pri.dest_icao);
                else {
                    float la = (float)x.lat, lo = (float)x.lon, alat = NAN, alon = NAN;
                    char id[256] = {0};
                    XPLMNavRef ref = XPLMFindNavAid(NULL, NULL, &la, &lo, NULL, xplm_Nav_Airport);
                    if (ref != XPLM_NAV_NOT_FOUND) XPLMGetNavAidInfo(ref, NULL, &alat, &alon, NULL, NULL, NULL, id, NULL, NULL);
                    if (id[0] && xwb_dist_m(x.lat, x.lon, alat, alon) < 40000.0) snprintf(icao, sizeof(icao), "%.7s", id);
                }
            }
            btva_request(icao);
        }
        btva_collect(0);
        if (b->mode == XWB_OFF) btva_select(x.lat, x.lon, x.track_deg, !x.main_gnd);
        xwb_btv_step(b, &x);
        /* state for the ND */
        btva.on_ground = x.main_gnd; btva.v = x.gs;
        if (b->rwy) xwb_rwy_sd(b->rwy, x.lat, x.lon, &btva.s, &d);
        if (b->say) {   /* a callout repeats every 2 s while its condition lasts: one line per change and per 30 s */
            static int last; static double at;
            if (b->say != last || btva.now - at > 30.0 || btva.now < at) {
                afs_log("BTV callout: %s", btva_say_text[b->say]);
                last = b->say; at = btva.now;
            }
        }
        if (strcmp(b->msg, btva.last_msg)) { snprintf(btva.last_msg, sizeof(btva.last_msg), "%s", b->msg); if (b->msg[0]) afs_log("BTV: %s", b->msg); }
        if (b->mode == XWB_DONE && btva.last_mode != XWB_DONE) {
            ++btva.clear_generation;   /* the OANS pages drop their selection (FBW clearBtvData) */
            btva.oans_ident[0] = btva.oans_exit[0] = 0;
            btva.oans_exit_lat = btva.oans_exit_lon = btva.oans_manual_m = 0.0;
        }
        btva.last_mode = b->mode;
    }
    in->btv_armable = xwb_armable(b);
    in->btv_disconnect = b->disconnected;
    in->btv_write = b->write;
    in->btv_brake = b->pedal;
    in->btv_decel = b->braking ? b->a_cmd : 0.0;
}

#endif
