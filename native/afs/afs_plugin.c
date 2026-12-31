/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS: X-Plane plugin glue of the AFS core (afs_fg.c, afs_lnav.c, afs_vnav.c, afs_laws.c).
 *
 * Integration: a C plugin on the X-Plane SDK (XPLM 2.0 - 4.1), the toolchain of every other native
 * module of this A380X, with no runtime dependency (X-Plane 11 and 12).
 *
 * Per frame (flight loop before the flight model):
 *   sensors   standard X-Plane datarefs (afs_config.h) + the A380X thrust-lever / FADEC datarefs
 *   ILS       NAV1 frequency -> X-Plane nav database localizer + glide slope -> geometric deviations
 *   plan      the native FMS wire (a380x/afs/wire/fpln) or X-Plane's FMS (XPLMNavigation), see config
 *   events    FCU commands (never consumed: A380XAvionics animates the FCU), X-Plane AP commands
 *             (consumed: X-Plane's AP stays off)
 *   outputs   orders for the flight law of A380XAvionics in the state wire (load factor, bank, sideslip, roll-out
 *             pedals); without that plugin a virtual sidestick (override_joystick_pitch/roll + yoke ratios) and pedals,
 *             throttles while the A/THR is active (override_throttles + ENGN_thro_use), leg sequencing,
 *             the state wire (FCU / FMA / FD for the displays), Log.txt lines, sentences for the pilot
 *             (a380x/afs/notice, shown by A380XAvionics), X-Plane's mode numbers for the lights of panels.
 * Every override is restored to the value it had when this plugin took it. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMDefs.h"
#include "XPLMNavigation.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"
#include "../a380x_version.h"
#include "a380x_motion.h"
#include "a380x_spool.h"
#include "afs_core.h"

/* ---------------------------------------------------------------------------------------------- */
/* Datarefs                                                                                         */
/* ---------------------------------------------------------------------------------------------- */
enum {
#define X(name, id) id,
    AFS_READ_DATAREFS(X)
#undef X
    DR_COUNT
};
static const char *const k_dr_names[DR_COUNT] = {
#define X(name, id) name,
    AFS_READ_DATAREFS(X)
#undef X
};
static XPLMDataRef g_dr[DR_COUNT];
static XPLMDataTypeID g_dr_type[DR_COUNT];

enum { W_OVR_PITCH, W_OVR_ROLL, W_OVR_HEADING, W_OVR_ALL, W_OVR_THROTTLE, W_OVR_AP, W_YOKE_PITCH, W_YOKE_ROLL,
       W_YOKE_HEADING, W_XP_HEADING_MODE, W_XP_ALTITUDE_MODE, W_COUNT };
static const char *const k_w_names[W_COUNT] = {
    AFS_W_OVERRIDE_PITCH, AFS_W_OVERRIDE_ROLL, AFS_W_OVERRIDE_HEADING, AFS_W_OVERRIDE_ALL, AFS_W_OVERRIDE_THROTTLE,
    AFS_W_OVERRIDE_AP, AFS_W_YOKE_PITCH, AFS_W_YOKE_ROLL, AFS_W_YOKE_HEADING, AFS_W_XP_HEADING_MODE,
    AFS_W_XP_ALTITUDE_MODE
};
static XPLMDataRef g_w[W_COUNT];
static XPLMDataRef g_fpln_ref, g_seq_ref;

/* ---------------------------------------------------------------------------------------------- */
/* State                                                                                            */
/* ---------------------------------------------------------------------------------------------- */
static AfsState g_afs;
static AfsSensors g_s;
static double g_dark_s[2];         /* s without power, AP1 and AP2 (read_sensors) */
static AfsPlan g_plan;
static A380XAfsFplnWire g_wire;
static A380XAfsStateWire g_state_wire;
static uint32_t g_heartbeat;
static XPLMFlightLoopID g_loop;
static int g_enabled, g_have_sensors, g_reset_pending, g_self_cmd;
static A380XSpool g_spool;   /* the A/THR command to the fuel the engines get */
static double g_resolve_t, g_missing_logged_t = -1.0;
static int g_fpln_source = AFS_FPLN_SOURCE_DEFAULT, g_source_used;
static uint32_t g_wire_serial;
static int g_wire_ok;
static double g_xp_read_t = -1.0;
static uint32_t g_xp_serial, g_xp_version;
static double g_athr_held;
static A380XMotion g_motion;
static char g_dir[1024];

/* overrides: 1 = held by this plugin, prev = value found when taken */
typedef struct { int held, prev; } Lease;
static Lease g_l_pitch, g_l_roll, g_l_heading, g_l_thr, g_l_ap;

/* events from command handlers, applied at the start of the next frame */
typedef struct { AfsEventType ev; int amount; } QEvent;
static QEvent g_q[64];
static int g_qn;

/* the sentence for the pilot that is published now */
static char g_note[AFS_NOTE_LEN];
static int g_note_serial, g_note_lost;      /* the last one told what dropped out */
static double g_note_t;

static void logline(const char *s)
{
    char buf[1400];
    snprintf(buf, sizeof(buf), "%s%.1300s\n", AFS_LOG_PREFIX, s);
    XPLMDebugString(buf);
}

static void logf_(const char *fmt, double v)
{
    char buf[200];
    snprintf(buf, sizeof(buf), fmt, v);
    logline(buf);
}

static void resolve_refs(void)
{
    int i;
    for (i = 0; i < DR_COUNT; ++i)
        if (!g_dr[i] && (g_dr[i] = XPLMFindDataRef(k_dr_names[i])) != NULL) g_dr_type[i] = XPLMGetDataRefTypes(g_dr[i]);
    for (i = 0; i < W_COUNT; ++i)
        if (!g_w[i]) g_w[i] = XPLMFindDataRef(k_w_names[i]);
    if (!g_fpln_ref) g_fpln_ref = XPLMFindDataRef(A380X_AFS_FPLN_DATAREF);
    if (!g_seq_ref) g_seq_ref = XPLMFindDataRef(A380X_AFS_SEQ_DATAREF);
}

static void log_missing(void)
{
    char buf[256];
    int i;
    for (i = 0; i < DR_COUNT; ++i)
        if (!g_dr[i]) { snprintf(buf, sizeof(buf), "dataref not found (check afs_config.h): %s", k_dr_names[i]); logline(buf); }
    for (i = 0; i < W_COUNT; ++i)
        if (!g_w[i]) { snprintf(buf, sizeof(buf), "dataref not found (check afs_config.h): %s", k_w_names[i]); logline(buf); }
}

static double rd(int id, double def)
{
    XPLMDataRef r = g_dr[id];
    XPLMDataTypeID t = g_dr_type[id];
    if (!r) return def;
    if (t & xplmType_Double) return XPLMGetDatad(r);
    if (t & xplmType_Float) return XPLMGetDataf(r);
    if (t & xplmType_Int) return XPLMGetDatai(r);
    if (t & xplmType_FloatArray) { float v = 0; return XPLMGetDatavf(r, &v, 0, 1) == 1 ? v : def; }
    if (t & xplmType_IntArray) { int v = 0; return XPLMGetDatavi(r, &v, 0, 1) == 1 ? v : def; }
    return def;
}

static int rdvf(int id, float *out, int n)
{
    int k;
    if (!g_dr[id]) return 0;
    k = XPLMGetDatavf(g_dr[id], out, 0, n);
    return k < 0 ? 0 : (k > n ? n : k);
}

static int rdvi(int id, int *out, int n)
{
    int k;
    if (!g_dr[id]) return 0;
    k = XPLMGetDatavi(g_dr[id], out, 0, n);
    return k < 0 ? 0 : (k > n ? n : k);
}

static void lease_take(Lease *l, int w)
{
    if (l->held || !g_w[w]) return;
    l->prev = XPLMGetDatai(g_w[w]);
    XPLMSetDatai(g_w[w], 1);
    l->held = 1;
}

static void lease_release(Lease *l, int w)
{
    if (!l->held) return;
    if (g_w[w]) XPLMSetDatai(g_w[w], l->prev && XPLMGetDatai(g_w[w]) ? 1 : 0);   /* given up by the other plugin meanwhile: nothing to hand back */
    l->held = 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* ILS (NAV1) from the X-Plane nav database: geometric deviations                                 */
/* ---------------------------------------------------------------------------------------------- */
static int g_ils_freq = -1, g_have_loc, g_have_gs;
static double g_ils_t = -100.0, g_loc_lat, g_loc_lon, g_loc_crs, g_gs_lat, g_gs_lon, g_gs_elev_ft, g_gs_angle;

static AfsRunway g_rwy;   /* the landing runway (afs_landing_runway) */

static AfsRunway g_ils_rwy;   /* what the last search was made with */
static int g_ils_near_plan;
static double g_ils_lat, g_ils_lon, g_ils_hdg;

static int ils_near_plan(double lat, double lon) { return g_rwy.valid && afs_gc_dist_nm(lat, lon, g_rwy.lat, g_rwy.lon) < 40.0; }

static void find_ils(int freq, double lat, double lon, double hdg, double now)
{
    float flat = (float)lat, flon = (float)lon, la = 0, lo = 0, h = 0, hd = 0;
    int f = freq, fr = 0;
    XPLMNavType type = xplm_Nav_Unknown;
    XPLMNavRef r;
    const int near_plan = ils_near_plan(lat, lon);
    g_ils_freq = freq;
    g_ils_t = now;
    g_ils_rwy = g_rwy; g_ils_near_plan = near_plan;
    g_ils_lat = lat; g_ils_lon = lon; g_ils_hdg = hdg;
    g_have_loc = g_have_gs = 0;
    if (freq < 10810 || freq > 11195 || freq / 10 % 2 == 0) return;   /* a VOR: no localizer of the world is on these channels */
    if (near_plan) {
        /* The localizer stands behind the far end of the landing runway: both ends can share one frequency. */
        double fl, fo;
        afs_gc_dest(g_rwy.lat, g_rwy.lon, g_rwy.course, (g_rwy.length_m > 500.0 ? g_rwy.length_m : 3000.0) / AFS_NM + 0.15, &fl, &fo);
        flat = (float)fl; flon = (float)fo;
    }
    r = XPLMFindNavAid(NULL, NULL, &flat, &flon, &f, xplm_Nav_ILS | xplm_Nav_Localizer);
    if (r == XPLM_NAV_NOT_FOUND) return;
    XPLMGetNavAidInfo(r, &type, &la, &lo, &h, &fr, &hd, NULL, NULL, NULL);
    if (!near_plan && fr == freq && fabs(afs_wrap180(hd - hdg)) > 90.0) {
        /* Not the runway of the flight plan, and the nearest one points at the aircraft: the other end's antenna stands before
         * the threshold. The right one is the nearest seen from far ahead. */
        double fl, fo;
        float la2, lo2, h2, hd2;
        int fr2 = 0;
        XPLMNavRef r2;
        afs_gc_dest(lat, lon, hdg, 30.0, &fl, &fo);
        flat = (float)fl; flon = (float)fo; f = freq;
        r2 = XPLMFindNavAid(NULL, NULL, &flat, &flon, &f, xplm_Nav_ILS | xplm_Nav_Localizer);
        if (r2 != XPLM_NAV_NOT_FOUND && r2 != r) {
            XPLMGetNavAidInfo(r2, &type, &la2, &lo2, &h2, &fr2, &hd2, NULL, NULL, NULL);
            if (fr2 == freq && fabs(afs_wrap180(hd2 - hdg)) <= 90.0 && afs_gc_dist_nm(la, lo, la2, lo2) < 5.0) { la = la2; lo = lo2; hd = hd2; }
        }
    }
    if (fr != freq) return;
    g_loc_lat = la; g_loc_lon = lo;
    g_loc_crs = afs_wrap360(hd);   /* localizer heading of the nav database: TRUE inbound course */
    g_have_loc = 1;
    {
        /* The glide slope stands beside the touchdown point. Seen from the localizer antenna the one of the other end is
         * nearer, and it can have the same frequency (EGLL, KJFK): the search starts 2 nm before the antenna. */
        double bla, blo;
        float glat, glon, gla = 0, glo = 0, gh = 0, ghd = 0;
        int gf = freq, gfr = 0;
        XPLMNavRef gr;
        afs_gc_dest(la, lo, g_loc_crs + 180.0, 2.0, &bla, &blo);
        glat = (float)bla; glon = (float)blo;
        gr = XPLMFindNavAid(NULL, NULL, &glat, &glon, &gf, xplm_Nav_GlideSlope);
        if (gr == XPLM_NAV_NOT_FOUND) return;
        XPLMGetNavAidInfo(gr, NULL, &gla, &glo, &gh, &gfr, &ghd, NULL, NULL, NULL);
        if (gfr != freq || afs_gc_dist_nm(gla, glo, la, lo) > 6.0) return;
        if (ghd > 360.0f && fabs(afs_wrap180(fmod(ghd, 1000.0) - g_loc_crs)) > 90.0) return;   /* the other end's */
        g_gs_lat = gla; g_gs_lon = glo;
        g_gs_elev_ft = gh / AFS_FT;   /* XPLMGetNavAidInfo height: metres (A380XAvionics finding) */
        /* nav.dat: glide-slope heading = angle x 100000 + bearing (3.00 deg, 090 -> 300090) */
        g_gs_angle = ghd > 360.0f ? floor(ghd / 1000.0) / 100.0 : 3.0;
        if (g_gs_angle < 1.0 || g_gs_angle > 8.0) g_gs_angle = 3.0;
        g_have_gs = 1;
    }
}

/* XPLMFindNavAid compares every navaid of the world, 6 to 8 ms in one frame, and a search needs up to three of them. So not
 * again and again, but when something it goes by has changed: the frequency, the landing runway, and without that runway near
 * the place and the heading, of interest only while the receiver has a signal (without it there is no localizer in any case). */
static int ils_outdated(int freq, int received, const AfsSensors *s, double now)
{
    const int near_plan = ils_near_plan(s->lat, s->lon);
    if (freq != g_ils_freq || memcmp(&g_ils_rwy, &g_rwy, sizeof(g_rwy))) return 1;
    if (now - g_ils_t <= 10.0) return 0;
    if (near_plan || g_ils_near_plan) return near_plan != g_ils_near_plan;
    return received && !(afs_gc_dist_nm(s->lat, s->lon, g_ils_lat, g_ils_lon) < 0.5 && fabs(afs_wrap180(s->hdg_true - g_ils_hdg)) < 10.0);
}

static void read_ils(AfsSensors *s, double now)
{
    int freq = (int)rd(DR_NAV1_FREQ, 0), hvalid = g_dr[DR_NAV1_HVALID] ? (int)rd(DR_NAV1_HVALID, 0) : 1;
    int vvalid = g_dr[DR_NAV1_VVALID] ? (int)rd(DR_NAV1_VVALID, 0) : 1;
    double alat, alon, xtk, atk, dist;
    s->loc_valid = s->gs_valid = 0;
    if (ils_outdated(freq, hvalid, s, now)) find_ils(freq, s->lat, s->lon, s->hdg_true, now);
    if (!g_have_loc || !(afs_gc_dist_nm(s->lat, s->lon, g_loc_lat, g_loc_lon) < 60.0)) return;
    afs_gc_dest(g_loc_lat, g_loc_lon, g_loc_crs + 180.0, 30.0, &alat, &alon);
    afs_gc_xtk(alat, alon, g_loc_lat, g_loc_lon, s->lat, s->lon, &xtk, &atk, NULL);
    dist = 30.0 - atk;   /* nm to the localizer antenna along the course */
    s->loc_course = g_loc_crs;
    s->loc_lat = g_loc_lat;
    s->loc_lon = g_loc_lon;
    s->loc_xtk_m = xtk * AFS_NM;
    s->loc_dev_deg = atan2(xtk, fmax(dist, 0.05)) * AFS_R2D;
    s->loc_valid = hvalid && dist > -0.5 && dist < 35.0 && fabs(s->loc_dev_deg) < 35.0;
    if (g_have_gs) {
        double glat, glon, x2, a2, d_nm, d_ft, curv, beam, th = g_gs_angle * AFS_D2R;
        afs_gc_dest(g_gs_lat, g_gs_lon, g_loc_crs + 180.0, 30.0, &glat, &glon);
        afs_gc_xtk(glat, glon, g_gs_lat, g_gs_lon, s->lat, s->lon, &x2, &a2, NULL);
        d_nm = 30.0 - a2;
        d_ft = d_nm * 6076.12;
        curv = d_ft * d_ft / (2.0 * 20.9e6);
        beam = g_gs_elev_ft + d_ft * tan(th) + curv;
        s->gs_angle = g_gs_angle;
        s->gs_dist_nm = d_nm;
        s->gs_dev_ft = s->elev_ft - beam;
        s->gs_dev_deg = atan2(s->elev_ft - g_gs_elev_ft - curv, fmax(d_ft, 100.0)) * AFS_R2D - g_gs_angle;
        s->gs_valid = vvalid && s->loc_valid && d_nm > 0.05 && d_nm < 25.0 && fabs(s->gs_dev_deg) < 2.0;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Sensors                                                                                          */
/* ---------------------------------------------------------------------------------------------- */
static double axis_deflection(float v, float mn, float mx)
{
    double range = (double)mx - (double)mn, x = v;
    if (isfinite(range) && range > 0.001) x = (v - mn) / range;
    if (!isfinite(x)) return 0.0;
    return fmin(fabs(x - 0.5), fabs(x));   /* A380XAvionics method (0..1 or X-Plane 12 centred axes) */
}

static void read_joystick(AfsSensors *s)
{
    static int asg[500];
    static float val[500], mn[500], mx[500];
    int n = rdvi(DR_JOY_ASSIGN, asg, 500), i;
    s->joy_valid = 0;
    s->joy_pitch = s->joy_roll = s->joy_yaw = 0.0;
    if (n <= 0 || rdvf(DR_JOY_VALUES, val, n) != n || rdvf(DR_JOY_MIN, mn, n) != n || rdvf(DR_JOY_MAX, mx, n) != n) return;
    for (i = 0; i < n; ++i) {
        double d;
        if (asg[i] < 1 || asg[i] > 3) continue;
        d = axis_deflection(val[i], mn[i], mx[i]);
        s->joy_valid = 1;
        if (asg[i] == 1) s->joy_pitch = fmax(s->joy_pitch, d);
        else if (asg[i] == 2) s->joy_roll = fmax(s->joy_roll, d);
        else s->joy_yaw = fmax(s->joy_yaw, d);
    }
}

/* Position on the destination runway of the flight plan. */
static void read_runway(AfsSensors *s)
{
    double flat, flon, xtk, atk;
    int i, known = 0, own = 0;
    s->rwy_valid = 0;
    if (!g_rwy.valid) return;
    if (afs_gc_dist_nm(s->lat, s->lon, g_rwy.lat, g_rwy.lon) > 30.0) { g_rwy.valid = 0; return; }
    if (fabs(afs_wrap180(g_rwy.course - s->hdg_true)) > 90.0) return;
    afs_gc_dest(g_rwy.lat, g_rwy.lon, g_rwy.course, 2.0, &flat, &flon);
    afs_gc_xtk(g_rwy.lat, g_rwy.lon, flat, flon, s->lat, s->lon, &xtk, &atk, NULL);
    s->rwy_course = g_rwy.course;
    s->rwy_xtk_m = xtk * AFS_NM;
    s->rwy_thr_m = atk * AFS_NM;
    s->rwy_valid = isfinite(s->rwy_xtk_m) && isfinite(s->rwy_thr_m);
    for (i = 0; i < 3; ++i) if (g_rwy.ls_freq[i]) { known = 1; own |= abs(g_rwy.ls_freq[i] - g_ils_freq) <= 1; }
    s->rwy_ls = !known || g_ils_freq <= 0 ? 0 : own ? 1 : -1;
}

static void read_sensors(AfsSensors *s, double elapsed, double now)
{
    float f[16];
    int iv[16], i, n;
    double vx, vy, vz, vup, tpsi, psi, spd;
    int paused = (int)rd(DR_PAUSED, 0) || (int)rd(DR_REPLAY, 0);
    spd = rd(DR_SIM_SPEED, 1.0);
    /* simulated time: X-Plane slows the world down when it cannot hold 20 frames/s */
    s->dt = a380x_motion_dt(&g_motion, elapsed * (spd > 0.0 ? spd : 1.0), rd(DR_FLIGHT_TIME, NAN), !paused);
    s->time += s->dt;

    s->ias = rd(DR_IAS, 0);
    s->mach = rd(DR_MACH, 0);
    s->tas = rd(DR_TAS, 0) / AFS_KT;
    vx = rd(DR_VX, 0); vy = rd(DR_VY, 0); vz = rd(DR_VZ, 0);
    vup = vy + (vx * rd(DR_LX, 0) + vz * rd(DR_LZ, 0)) / 6371000.0;   /* along the true vertical; vh_ind_fpm is 1 s late */
    s->gs = hypot(vx, vz) / AFS_KT;
    s->alt = rd(DR_ALT, 0);
    s->vs = vup * 196.8504;
    s->ra = rd(DR_RA, 0);
    s->elev_ft = rd(DR_ELEV, 0) / AFS_FT;
    s->pitch = rd(DR_PITCH, 0);
    s->roll = rd(DR_ROLL, 0);
    tpsi = rd(DR_TRUE_PSI, 0);
    psi = rd(DR_PSI_OGL, tpsi);
    s->hdg_true = afs_wrap360(tpsi);
    s->magvar = afs_wrap180(tpsi - rd(DR_MAG_PSI, tpsi));
    s->trk_true = hypot(vx, vz) > 0.5 ? afs_wrap360(atan2(vx, -vz) * AFS_R2D + (tpsi - psi)) : s->hdg_true;
    s->fpa = atan2(vup, fmax(hypot(vx, vz), 1.0)) * AFS_R2D;
    /* inertial acceleration along the flight path (kt/s), for the speed complementary filter */
    s->accel_valid = g_dr[DR_AX] && g_dr[DR_AY] && g_dr[DR_AZ] && (int)rd(DR_ON_GROUND, 0) == 0 && hypot(hypot(vx, vy), vz) > 30.0;
    if (s->accel_valid) {
        double v = hypot(hypot(vx, vy), vz);
        s->accel_inertial = (rd(DR_AX, 0) * vx + rd(DR_AY, 0) * vy + rd(DR_AZ, 0) * vz) / v / AFS_KT;
    }
    s->aoa = rd(DR_AOA, 0);
    s->nz = rd(DR_NZ, 1);
    s->p = rd(DR_P, 0); s->q = rd(DR_Q, 0); s->r = rd(DR_R, 0);
    a380x_motion_rates(&g_motion, s->pitch, s->roll, psi, s->dt, &s->p, &s->q, &s->r);
    s->beta = rd(DR_BETA, 0);
    if (!isfinite(s->beta) || fabs(s->beta) > 45.0) s->beta = 0.0;
    s->nose_on_ground = g_dr[DR_GEAR_WOW] ? (int)rd(DR_GEAR_WOW, 0) != 0 : (int)rd(DR_ON_GROUND, 0) != 0;
    s->law_present = g_dr[DR_LAW_READY] != NULL;
    s->law_ready = s->law_present && (int)rd(DR_LAW_READY, 0) != 0;
    s->lat = rd(DR_LAT, 0);
    s->lon = rd(DR_LON, 0);
    s->on_ground = (int)rd(DR_ON_GROUND, 0) != 0;
    s->mass_kg = rd(DR_MASS, 400000.0);
    s->flap_handle = rd(DR_FLAP_HANDLE, 0);
    s->gear_down = (int)rd(DR_GEAR_DOWN, 1) != 0;

    n = (int)rd(DR_NUM_ENG, 4);
    s->n_eng = n < 1 ? 1 : (n > 4 ? 4 : n);
    memset(iv, 0, sizeof(iv));
    rdvi(DR_ENG_RUNNING, iv, 16);
    for (i = 0; i < 4; ++i) s->eng_running[i] = i < s->n_eng && iv[i] != 0;
    memset(f, 0, sizeof(f));
    rdvf(DR_THRO_USE, f, 16);
    for (i = 0; i < 4; ++i) s->thr_use[i] = f[i];

    s->tla_valid = g_dr[DR_TLA1] && g_dr[DR_TLA2] && g_dr[DR_TLA3] && g_dr[DR_TLA4];
    if (s->tla_valid) {
        s->tla[0] = rd(DR_TLA1, 0); s->tla[1] = rd(DR_TLA2, 0); s->tla[2] = rd(DR_TLA3, 0); s->tla[3] = rd(DR_TLA4, 0);
    } else {   /* ASSUMPTION: without the A380X thrust datarefs the lever ratio maps linearly to IDLE..TOGA */
        memset(f, 0, sizeof(f));
        rdvf(DR_THRO_HANDLE, f, 16);
        for (i = 0; i < 4; ++i) s->tla[i] = f[i] * AFS_TLA_TOGA;
    }
    s->lever_thr_valid = g_dr[DR_ECMD1] && g_dr[DR_ECMD2] && g_dr[DR_ECMD3] && g_dr[DR_ECMD4];
    if (s->lever_thr_valid) {
        s->lever_thr[0] = rd(DR_ECMD1, 0); s->lever_thr[1] = rd(DR_ECMD2, 0);
        s->lever_thr[2] = rd(DR_ECMD3, 0); s->lever_thr[3] = rd(DR_ECMD4, 0);
        for (i = 0; i < 4; ++i) s->lever_thr[i] = afs_clamp(s->lever_thr[i], 0.0, 1.0);
    }

    /* power: AFS computers powered (ASSUMPTION: avionics bus / bus voltage / an engine running) */
    {
        double vmax = 0.0;
        int nb = rdvf(DR_BUS_VOLTS, f, 6), running = 0;
        for (i = 0; i < nb; ++i) vmax = fmax(vmax, f[i]);
        for (i = 0; i < 4; ++i) running += s->eng_running[i];
        s->powered = (g_dr[DR_AVIONICS_ON] && rd(DR_AVIONICS_ON, 0) != 0) || vmax > 18.0 || running > 0 ||
                     (!g_dr[DR_AVIONICS_ON] && !g_dr[DR_BUS_VOLTS]);
        s->ap_dark[0] = s->ap_dark[1] = 0;
        if (g_dr[DR_ELEC_ON] && g_dr[DR_BUS_AP1] && g_dr[DR_BUS_AP2] && rd(DR_ELEC_ON, 0) != 0) {   /* the A380's own buses */
            for (i = 0; i < 2; ++i) {   /* a computer rides through a switch-over of its bus */
                g_dark_s[i] = rd(i ? DR_BUS_AP2 : DR_BUS_AP1, 0) == 0 ? g_dark_s[i] + s->dt : 0.0;
                s->ap_dark[i] = g_dark_s[i] > 0.5;
            }
            s->powered = !s->ap_dark[0] || !s->ap_dark[1];
        }
    }
    afs_landing_runway(&g_rwy, &g_plan, &g_afs);
    read_ils(s, now);
    read_runway(s);
    read_joystick(s);
    s->xp_servos = (int)rd(DR_XP_SERVOS, 0) != 0 || (int)rd(DR_XP_SERVOS2, 0) != 0;
    s->xp_athr = (int)rd(DR_XP_ATHR, 0) != 0;
    s->controls_taken = g_w[W_OVR_ALL] && XPLMGetDatai(g_w[W_OVR_ALL]) != 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* Flight plan                                                                                      */
/* ---------------------------------------------------------------------------------------------- */
static int read_native(void)
{
    A380XAfsFplnHeader h;
    int n, cnt;
    size_t len;
    if (!g_fpln_ref) return 0;
    memset(&h, 0, sizeof(h));
    n = XPLMGetDatab(g_fpln_ref, &h, 0, (int)sizeof(h));
    if (n != (int)sizeof(h) || h.magic != A380X_AFS_FPLN_MAGIC || h.wire_version != A380X_AFS_WIRE_VERSION ||
        h.header_size != sizeof(h) || h.leg_size != sizeof(A380XAfsWireLeg)) {
        g_wire_ok = 0;
        return 0;
    }
    if (g_wire_ok && h.serial == g_wire_serial && g_source_used == AFS_FPLN_NATIVE) return 1;
    cnt = h.count < 0 ? 0 : (h.count > AFS_MAX_LEGS ? AFS_MAX_LEGS : h.count);
    len = sizeof(A380XAfsFplnHeader) + (size_t)cnt * sizeof(A380XAfsWireLeg);
    n = XPLMGetDatab(g_fpln_ref, &g_wire, 0, (int)len);
    if (n < (int)len || !afs_plan_from_wire(&g_plan, &g_wire, (size_t)n)) { g_wire_ok = 0; return 0; }
    g_wire_serial = h.serial;
    g_wire_ok = 1;
    return 1;
}

/* X-Plane FMS: every entry is a TF leg to its fix (ASSUMPTION: the entries are the route as flown;
 * no leg types, no constraints, no FM speeds -> NAV + selected speed only). */
static void read_xplane_fms(double now)
{
    static AfsPlan tmp;
    int n, dest, i, maxalt = 0;
    uint32_t h = 2166136261u;
    if (g_source_used == AFS_FPLN_XPLANE && now - g_xp_read_t < 0.5) return;
    g_xp_read_t = now;
    n = XPLMCountFMSEntries();
    dest = XPLMGetDestinationFMSEntry();
    if (n > AFS_MAX_LEGS) n = AFS_MAX_LEGS;
    afs_plan_clear(&tmp);
    tmp.source = AFS_FPLN_XPLANE;
    for (i = 0; i < n; ++i) {
        XPLMNavType type = xplm_Nav_Unknown;
        XPLMNavRef ref = XPLM_NAV_NOT_FOUND;
        char id[256] = "";
        int alt = 0;
        float la = 0.0f, lo = 0.0f;
        AfsLeg *l = &tmp.leg[i];
        XPLMGetFMSEntryInfo(i, &type, id, &ref, &alt, &la, &lo);
        memset(l, 0, sizeof(*l));
        l->leg_dist_nm = NAN;
        if (type == xplm_Nav_Unknown && la == 0.0f && lo == 0.0f) {
            l->type = A380X_AFS_LEG_NONE;
            l->flags = A380X_AFS_LEGF_DISCONTINUITY;
        } else {
            l->type = i == 0 ? A380X_AFS_LEG_IF : A380X_AFS_LEG_TF;
            l->has_fix = 1;
            l->fix_lat = la;
            l->fix_lon = lo;
            l->segment = A380X_AFS_SEG_ENROUTE;
            snprintf(l->ident, sizeof(l->ident), "%s", id);
            if (i > 0 && tmp.leg[i - 1].has_fix)
                l->leg_dist_nm = afs_gc_dist_nm(tmp.leg[i - 1].fix_lat, tmp.leg[i - 1].fix_lon, la, lo);
            if (type == xplm_Nav_Airport && i == n - 1) {
                float eh = 0.0f;
                tmp.destination = i;
                l->flags |= A380X_AFS_LEGF_DESTINATION;
                if (ref != XPLM_NAV_NOT_FOUND) { XPLMGetNavAidInfo(ref, NULL, NULL, NULL, &eh, NULL, NULL, NULL, NULL, NULL); tmp.dest_elev = eh / AFS_FT; }
            }
            if (alt > maxalt) maxalt = alt;
        }
        h = (h ^ (uint32_t)(int32_t)(la * 1e5f)) * 16777619u;
        h = (h ^ (uint32_t)(int32_t)(lo * 1e5f)) * 16777619u;
    }
    tmp.count = n;
    tmp.valid = n > 1;
    tmp.active = dest >= 0 && dest < n ? dest : -1;
    tmp.cruise_alt = maxalt;
    h = (h ^ (uint32_t)n) * 16777619u;
    if (h != g_xp_version) { g_xp_version = h; ++g_xp_serial; }
    tmp.version = g_xp_version;
    tmp.serial = g_xp_serial ^ (uint32_t)(tmp.active + 1) * 2654435761u;
    g_plan = tmp;
}

static void read_plan(double now)
{
    int src = g_fpln_source;
    if (src == AFS_FPLN_NATIVE || src == AFS_FPLN_AUTO) {
        if (read_native()) { g_source_used = AFS_FPLN_NATIVE; return; }
        if (src == AFS_FPLN_NATIVE) {
            if (g_source_used != 0) logline("native flight plan not available");
            afs_plan_clear(&g_plan);
            g_source_used = 0;
            return;
        }
    }
    if (g_source_used != AFS_FPLN_XPLANE) logline("flight plan source: X-Plane FMS");
    read_xplane_fms(now);
    g_source_used = AFS_FPLN_XPLANE;
}

/* ---------------------------------------------------------------------------------------------- */
/* Commands                                                                                         */
/* ---------------------------------------------------------------------------------------------- */
typedef struct {
    const char *name;
    AfsEventType ev;
    int amount, consume;
    XPLMCommandRef ref;
    double t_begin, t_rep;
} AfsCmd;

static AfsCmd g_cmds[] = {
#define X(n, e, a) { n, e, a, 0, NULL, 0.0, 0.0 },
    AFS_FCU_COMMANDS(X)
#undef X
#define X(n, e, a) { n, e, a, 1, NULL, 0.0, 0.0 },
    AFS_XP_COMMANDS(X)
#undef X
};
#define N_CMDS ((int)(sizeof(g_cmds) / sizeof(g_cmds[0])))

static int is_rotate(AfsEventType ev)
{
    return ev == AFS_EV_SPD_ROTATE || ev == AFS_EV_HDG_ROTATE || ev == AFS_EV_ALT_ROTATE || ev == AFS_EV_VS_ROTATE;
}

static void queue_event(AfsEventType ev, int amount)
{
    QEvent *last = g_qn > 0 ? &g_q[g_qn - 1] : NULL;
    if (last && last->ev == ev) {
        /* A knob turned fast brings many clicks in one frame: those of one direction add up, none is lost. */
        if (is_rotate(ev) && (last->amount > 0) == (amount > 0)) { last->amount += amount; return; }
        if (ev >= AFS_EV_SPD_SET) { last->amount = amount; return; }
    }
    if (g_qn < (int)(sizeof(g_q) / sizeof(g_q[0]))) { g_q[g_qn].ev = ev; g_q[g_qn].amount = amount; ++g_qn; }
}

static int cmd_cb(XPLMCommandRef c, XPLMCommandPhase ph, void *refcon)
{
    AfsCmd *d = (AfsCmd *)refcon;
    double now = XPLMGetElapsedTime();
    (void)c;
    if (g_self_cmd || !g_enabled) return 1;
    if (ph == xplm_CommandBegin) {
        d->t_begin = now;
        d->t_rep = now + 0.5;
        queue_event(d->ev, d->amount);
    } else if (ph == xplm_CommandContinue && is_rotate(d->ev) && now >= d->t_rep) {
        queue_event(d->ev, d->amount);   /* held knob: repeat */
        d->t_rep = now + 0.08;
    }
    if (d->ev == AFS_EV_ATHR_INSTINCTIVE) g_athr_held = ph == xplm_CommandEnd ? 0.0 : now - d->t_begin;
    return d->consume ? 0 : 1;
}

static void xp_command_once(const char *name)
{
    XPLMCommandRef c = XPLMFindCommand(name);
    if (!c) return;
    g_self_cmd = 1;
    XPLMCommandOnce(c);
    g_self_cmd = 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* Gains: datarefs a380x/afs/gain/<name> and gains.ini                                              */
/* ---------------------------------------------------------------------------------------------- */
static XPLMDataRef g_gain_refs[128];
static char g_gain_names[128][96];

static float gain_get(void *ref)
{
    double *p = afs_gain_ptr(&g_afs.g, (int)(intptr_t)ref);
    return p ? (float)*p : 0.0f;
}

static void gain_set(void *ref, float v)
{
    int i = (int)(intptr_t)ref;
    double *p = afs_gain_ptr(&g_afs.g, i);
    char buf[200];
    if (!p || !isfinite(v)) return;
    *p = v;
    afs_gains_clamp(&g_afs.g);
    snprintf(buf, sizeof(buf), "gain %s = %g", afs_gain_name(i), *p);
    logline(buf);
}

static void gains_path(char *out, size_t n) { snprintf(out, n, "%s/%s", g_dir, AFS_GAINS_FILE); }

static void gains_save(void)
{
    char path[1100], buf[1200];
    FILE *fp;
    int i;
    gains_path(path, sizeof(path));
    fp = fopen(path, "w");
    if (!fp) { snprintf(buf, sizeof(buf), "cannot write %s", path); logline(buf); return; }
    fprintf(fp, "# A380X AFS gains (afs_config.h). name = value. Edit in flight with the datarefs a380x/afs/gain/<name>,\n"
                "# save with the command a380x/afs/gains_save. Values are clamped to the limits in afs_config.h.\n"
                "version            = %d    # of the control laws these gains belong to: other versions are not read\n", AFS_GAINS_VERSION);
    for (i = 0; i < afs_gains_count(); ++i)
        fprintf(fp, "%-18s = %.6g    # %s [%g .. %g]\n", afs_gain_name(i), *afs_gain_ptr(&g_afs.g, i), afs_gain_desc(i),
                afs_gain_min(i), afs_gain_max(i));
    fclose(fp);
    snprintf(buf, sizeof(buf), "gains saved to %s", path);
    logline(buf);
}

static void gains_load(void)
{
    char path[1100], line[512], name[96], buf[1300];
    FILE *fp;
    int n = 0, version = 0;
    double v;
    gains_path(path, sizeof(path));
    fp = fopen(path, "r");
    if (!fp) return;
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        int i;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '#' || *p == '\n' || *p == '\r' || !*p) continue;
        if (sscanf(p, "%95[^= \t] = %lf", name, &v) != 2) continue;
        if (!strcmp(name, "version")) { version = isfinite(v) && fabs(v) < 1e6 ? (int)v : 0; continue; }
        if (version != AFS_GAINS_VERSION) {     /* "version" is the first value of the file */
            fclose(fp);
            snprintf(buf, sizeof(buf), "%s belongs to another version of the autopilot (%d, this one is %d): not used. Save the "
                     "gains again to replace it.", path, version, AFS_GAINS_VERSION);
            logline(buf);
            return;
        }
        i = afs_gain_index(name);
        if (i < 0 || !isfinite(v)) { snprintf(buf, sizeof(buf), "gains.ini: unknown gain %s", name); logline(buf); continue; }
        *afs_gain_ptr(&g_afs.g, i) = v;
        ++n;
    }
    fclose(fp);
    afs_gains_clamp(&g_afs.g);
    snprintf(buf, sizeof(buf), "%d gains read from %s", n, path);
    logline(buf);
}

/* ---------------------------------------------------------------------------------------------- */
/* Own datarefs                                                                                     */
/* ---------------------------------------------------------------------------------------------- */
static XPLMDataRef g_state_ref, g_src_ref, g_src_used_ref, g_note_ref, g_note_serial_ref;
static XPLMDataRef g_dbg_refs[40], g_set_refs[A380X_AFS_SET_COUNT];

static int bytes_read(const void *from, int size, void *out, int off, int max)
{
    int n;
    if (!out) return size;
    if (off < 0 || off >= size || max <= 0) return 0;
    n = size - off < max ? size - off : max;
    memcpy(out, (const char *)from + off, (size_t)n);
    return n;
}

static int state_read(void *ref, void *out, int off, int max) { (void)ref; return bytes_read(&g_state_wire, (int)sizeof(g_state_wire), out, off, max); }
static int note_read(void *ref, void *out, int off, int max) { (void)ref; return bytes_read(g_note, (int)sizeof(g_note), out, off, max); }
static int note_serial_get(void *ref) { (void)ref; return g_note_serial; }

/* The FCU windows by value (A380X_AFS_SET_*). A write is an event like a click, so it keeps its place among them. */
static float set_get(void *ref)
{
    const AfsState *a = &g_afs;
    switch ((int)(intptr_t)ref) {
    case A380X_AFS_SET_SPEED: return (float)a->sel_spd;
    case A380X_AFS_SET_MACH: return (float)a->sel_mach;
    case A380X_AFS_SET_HEADING: return (float)a->sel_hdg;
    case A380X_AFS_SET_ALTITUDE: return (float)a->fcu_alt;
    case A380X_AFS_SET_VS: return (float)a->sel_vs;
    default: return (float)a->sel_fpa;
    }
}

static void set_set(void *ref, float v)
{
    static const struct { AfsEventType ev; double scale, limit; } k[A380X_AFS_SET_COUNT] = {
        { AFS_EV_SPD_SET, 1.0, 999.0 }, { AFS_EV_MACH_SET, 1000.0, 9.0 }, { AFS_EV_HDG_SET, 1.0, 720.0 },
        { AFS_EV_ALT_SET, 1.0, 99999.0 }, { AFS_EV_VS_SET, 1.0, 9999.0 }, { AFS_EV_FPA_SET, 100.0, 90.0 }
    };
    int i = (int)(intptr_t)ref;
    if (g_enabled && isfinite(v)) queue_event(k[i].ev, (int)lrint(afs_clamp(v, -k[i].limit, k[i].limit) * k[i].scale));
}

static int src_get(void *ref) { (void)ref; return g_fpln_source; }
static void src_set(void *ref, int v) { (void)ref; if (v >= AFS_FPLN_AUTO && v <= AFS_FPLN_XPLANE) { g_fpln_source = v; g_source_used = -1; } }
static int src_used_get(void *ref) { (void)ref; return g_source_used; }

static const char *const k_dbg[] = {
    "lat_mode", "vert_mode", "thr_mode", "ap1", "ap2", "fd", "athr", "athr_active", "speed_target_kt",
    "fpa_cmd_deg", "bank_cmd_deg", "trk_cmd_deg", "stick_pitch", "stick_roll", "throttle_cmd", "xtk_nm",
    "dtg_nm", "to_leg", "plan_count", "des_submode", "path_alt_ft", "alt_target_ft", "fcu_alt_ft",
    "loc_dev_deg", "gs_dev_ft", "loc_valid", "gs_valid", "joy_pitch", "joy_roll", "joy_yaw", "fd_pitch",
    "fd_roll", "nav_armed", "clb_cst_alt", "des_cst_alt", "fpa_int", "rwy_xtk_m", "rwy_ls"
};
#define N_DBG ((int)(sizeof(k_dbg) / sizeof(k_dbg[0])))

static float dbg_get(void *ref)
{
    const AfsState *a = &g_afs;
    switch ((int)(intptr_t)ref) {
    case 0: return (float)a->lat;
    case 1: return (float)a->vert;
    case 2: return (float)a->thr;
    case 3: return (float)a->ap1;
    case 4: return (float)a->ap2;
    case 5: return (float)a->fd;
    case 6: return (float)a->athr;
    case 7: return (float)a->athr_active;
    case 8: return (float)a->speed_target;
    case 9: return (float)a->fpa_cmd;
    case 10: return (float)a->bank_cmd;
    case 11: return (float)a->trk_cmd;
    case 12: return (float)a->out.stick_pitch;
    case 13: return (float)a->out.stick_roll;
    case 14: return (float)a->law.throttle;
    case 15: return (float)a->ln.xtk_nm;
    case 16: return (float)a->ln.dtg_nm;
    case 17: return (float)a->ln.to_leg;
    case 18: return (float)g_plan.count;
    case 19: return (float)a->des_sub;
    case 20: return (float)a->vn.path_alt;
    case 21: return (float)a->alt_target;
    case 22: return (float)a->fcu_alt;
    case 23: return (float)g_s.loc_dev_deg;
    case 24: return (float)g_s.gs_dev_ft;
    case 25: return (float)g_s.loc_valid;
    case 26: return (float)g_s.gs_valid;
    case 27: return (float)g_s.joy_pitch;
    case 28: return (float)g_s.joy_roll;
    case 29: return (float)g_s.joy_yaw;
    case 30: return (float)a->out.fd_pitch;
    case 31: return (float)a->out.fd_roll;
    case 32: return (float)a->nav_armed;
    case 33: return (float)a->vn.clb_cst_alt;
    case 34: return (float)a->vn.des_cst_alt;
    case 35: return (float)a->law.fpa_int;
    case 36: return g_s.rwy_valid ? (float)g_s.rwy_xtk_m : NAN;
    case 37: return (float)(g_s.rwy_valid ? g_s.rwy_ls : 0);   /* the tuned localizer: 1 that runway's, -1 another's */
    default: return 0.0f;
    }
}

static int dbg_geti(void *ref) { const float v = dbg_get(ref); return fabsf(v) < 2e9f ? (int)v : 0; }      /* no number: 0 */

static void notify_dre(const char *name)
{
    XPLMPluginID dre = XPLMFindPluginBySignature("xplanesdk.examples.DataRefEditor");
    XPLMPluginID drt = XPLMFindPluginBySignature("com.leecbaker.datareftool");
    if (dre != XPLM_NO_PLUGIN_ID) XPLMSendMessageToPlugin(dre, 0x01000000, (void *)name);
    if (drt != XPLM_NO_PLUGIN_ID) XPLMSendMessageToPlugin(drt, 0x01000000, (void *)name);
}

static void register_own_refs(void)
{
    int i;
    char name[160];
    g_state_ref = XPLMRegisterDataAccessor(A380X_AFS_STATE_DATAREF, xplmType_Data, 0, NULL, NULL, NULL, NULL, NULL, NULL,
                                           NULL, NULL, NULL, NULL, state_read, NULL, NULL, NULL);
    g_src_ref = XPLMRegisterDataAccessor("a380x/afs/fpln_source", xplmType_Int, 1, src_get, src_set, NULL, NULL, NULL,
                                         NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    g_src_used_ref = XPLMRegisterDataAccessor("a380x/afs/fpln_source_active", xplmType_Int, 0, src_used_get, NULL, NULL,
                                              NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    g_note_ref = XPLMRegisterDataAccessor(A380X_AFS_NOTICE_DATAREF, xplmType_Data, 0, NULL, NULL, NULL, NULL, NULL, NULL,
                                          NULL, NULL, NULL, NULL, note_read, NULL, NULL, NULL);
    g_note_serial_ref = XPLMRegisterDataAccessor(A380X_AFS_NOTICE_SERIAL_DATAREF, xplmType_Int, 0, note_serial_get, NULL,
                                                 NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    for (i = 0; i < A380X_AFS_SET_COUNT; ++i)
        g_set_refs[i] = XPLMRegisterDataAccessor(a380x_afs_set_name(i), xplmType_Float, 1, NULL, NULL, set_get, set_set, NULL,
                                                 NULL, NULL, NULL, NULL, NULL, NULL, NULL, (void *)(intptr_t)i, (void *)(intptr_t)i);
    for (i = 0; i < afs_gains_count() && i < 128; ++i) {
        snprintf(g_gain_names[i], sizeof(g_gain_names[i]), "a380x/afs/gain/%s", afs_gain_name(i));
        g_gain_refs[i] = XPLMRegisterDataAccessor(g_gain_names[i], xplmType_Float, 1, NULL, NULL, gain_get, gain_set, NULL,
                                                  NULL, NULL, NULL, NULL, NULL, NULL, NULL, (void *)(intptr_t)i,
                                                  (void *)(intptr_t)i);
    }
    for (i = 0; i < N_DBG && i < 40; ++i) {
        snprintf(name, sizeof(name), "a380x/afs/debug/%s", k_dbg[i]);
        g_dbg_refs[i] = XPLMRegisterDataAccessor(name, xplmType_Float | xplmType_Int, 0, dbg_geti, NULL, dbg_get, NULL,
                                                 NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, (void *)(intptr_t)i, NULL);
    }
}

static void notify_own_refs(void)
{
    int i;
    char name[160];
    notify_dre("a380x/afs/fpln_source");
    notify_dre("a380x/afs/fpln_source_active");
    notify_dre(A380X_AFS_NOTICE_DATAREF);
    notify_dre(A380X_AFS_NOTICE_SERIAL_DATAREF);
    for (i = 0; i < A380X_AFS_SET_COUNT; ++i) notify_dre(a380x_afs_set_name(i));
    for (i = 0; i < afs_gains_count() && i < 128; ++i) notify_dre(g_gain_names[i]);
    for (i = 0; i < N_DBG && i < 40; ++i) { snprintf(name, sizeof(name), "a380x/afs/debug/%s", k_dbg[i]); notify_dre(name); }
}

static void unregister_own_refs(void)
{
    int i;
    if (g_state_ref) XPLMUnregisterDataAccessor(g_state_ref);
    if (g_src_ref) XPLMUnregisterDataAccessor(g_src_ref);
    if (g_src_used_ref) XPLMUnregisterDataAccessor(g_src_used_ref);
    if (g_note_ref) XPLMUnregisterDataAccessor(g_note_ref);
    if (g_note_serial_ref) XPLMUnregisterDataAccessor(g_note_serial_ref);
    for (i = 0; i < A380X_AFS_SET_COUNT; ++i) if (g_set_refs[i]) XPLMUnregisterDataAccessor(g_set_refs[i]);
    for (i = 0; i < 128; ++i) if (g_gain_refs[i]) XPLMUnregisterDataAccessor(g_gain_refs[i]);
    for (i = 0; i < 40; ++i) if (g_dbg_refs[i]) XPLMUnregisterDataAccessor(g_dbg_refs[i]);
    g_state_ref = g_src_ref = g_src_used_ref = g_note_ref = g_note_serial_ref = NULL;
    memset(g_set_refs, 0, sizeof(g_set_refs));
    memset(g_gain_refs, 0, sizeof(g_gain_refs));
    memset(g_dbg_refs, 0, sizeof(g_dbg_refs));
}

/* own commands */
static XPLMCommandRef g_c_save, g_c_reload, g_c_default, g_c_reset;

static void reset_afs(const char *why)
{
    AfsGains keep = g_afs.g;
    afs_init(&g_afs);
    g_afs.g = keep;
    logline(why);
}

#ifndef A380X_SITUATION_TABLE_PASS   /* tools/build_situation_table.py reads the variables of this file */
#include "afs_situation.inc"
#else
static void sit_use_pending(void) {}
static void sit_register(void) {}
static void sit_unregister(void) {}
#endif

static int own_cmd(XPLMCommandRef c, XPLMCommandPhase ph, void *refcon)
{
    (void)refcon;
    if (ph != xplm_CommandBegin) return 0;
    if (c == g_c_save) gains_save();
    else if (c == g_c_reload) gains_load();
    else if (c == g_c_default) { afs_gains_default(&g_afs.g); logline("gains reset to the afs_config.h defaults"); }
    else if (c == g_c_reset) g_reset_pending = 1;
    return 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* Outputs                                                                                          */
/* ---------------------------------------------------------------------------------------------- */
static void release_all(void)
{
    if (g_l_pitch.held && g_w[W_YOKE_PITCH]) XPLMSetDataf(g_w[W_YOKE_PITCH], 0.0f);
    if (g_l_roll.held && g_w[W_YOKE_ROLL]) XPLMSetDataf(g_w[W_YOKE_ROLL], 0.0f);
    if (g_l_heading.held && g_w[W_YOKE_HEADING]) XPLMSetDataf(g_w[W_YOKE_HEADING], 0.0f);
    lease_release(&g_l_pitch, W_OVR_PITCH);
    lease_release(&g_l_roll, W_OVR_ROLL);
    lease_release(&g_l_heading, W_OVR_HEADING);
    lease_release(&g_l_thr, W_OVR_THROTTLE);
    a380x_spool_release(&g_spool, 0.0);
}

/* The HDG, NAV, APPR, ALT and V/S lights of autopilot panels are made from X-Plane's mode numbers. While
 * override_autopilot is held they are ours to write, unless another plugin held it before: once at every change, so
 * nothing fights if X-Plane keeps its own. */
static int g_xp_lat, g_xp_vert = 3, g_xp_checked;

static void write_panel_modes(int lat, int vert)
{
    if (!g_l_ap.held || g_l_ap.prev) return;
    if (!g_xp_checked && (g_xp_lat || g_xp_vert != 3)) {     /* one frame after the first mode */
        g_xp_checked = 1;
        if ((g_w[W_XP_HEADING_MODE] && XPLMGetDatai(g_w[W_XP_HEADING_MODE]) != g_xp_lat) ||
            (g_w[W_XP_ALTITUDE_MODE] && XPLMGetDatai(g_w[W_XP_ALTITUDE_MODE]) != g_xp_vert))
            logline("X-Plane does not take the mode numbers of this autopilot: the mode lights of stock panels stay dark");
    }
    if (lat != g_xp_lat && g_w[W_XP_HEADING_MODE]) XPLMSetDatai(g_w[W_XP_HEADING_MODE], lat);
    if (vert != g_xp_vert && g_w[W_XP_ALTITUDE_MODE]) XPLMSetDatai(g_w[W_XP_ALTITUDE_MODE], vert);
    g_xp_lat = lat;
    g_xp_vert = vert;
}

static int xp_heading_mode(AfsLat lat)
{
    switch (lat) {
    case AFS_LAT_HDG: case AFS_LAT_TRK: return 1;
    case AFS_LAT_NAV: case AFS_LAT_LOC_CPT: case AFS_LAT_LOC: case AFS_LAT_ROLLOUT: return 2;
    default: return 0;
    }
}

static int xp_altitude_mode(AfsVert vert)
{
    switch (vert) {
    case AFS_VERT_VS: case AFS_VERT_FPA: return 4;
    case AFS_VERT_CLB: case AFS_VERT_OP_CLB: case AFS_VERT_DES: case AFS_VERT_OP_DES: return 5;
    case AFS_VERT_ALT_CPT: case AFS_VERT_ALT: return 6;
    case AFS_VERT_GS_CPT: case AFS_VERT_GS: case AFS_VERT_FLARE: return 8;
    default: return 3;
    }
}

static void apply_outputs(void)
{
    const AfsOutputs *o = &g_afs.out;
    int i, n = g_s.n_eng;
    int direct = g_s.law_ready;   /* the flight law reads the state wire; the sidestick and the pedals stay still */
    if (o->ap_controls && !direct && g_w[W_YOKE_PITCH] && g_w[W_YOKE_ROLL]) {
        lease_take(&g_l_pitch, W_OVR_PITCH);
        lease_take(&g_l_roll, W_OVR_ROLL);
        XPLMSetDataf(g_w[W_YOKE_PITCH], (float)afs_clamp(o->stick_pitch, -1.0, 1.0));
        XPLMSetDataf(g_w[W_YOKE_ROLL], (float)afs_clamp(o->stick_roll, -1.0, 1.0));
    } else if (g_l_pitch.held || g_l_roll.held) {
        if (g_w[W_YOKE_PITCH]) XPLMSetDataf(g_w[W_YOKE_PITCH], 0.0f);
        if (g_w[W_YOKE_ROLL]) XPLMSetDataf(g_w[W_YOKE_ROLL], 0.0f);
        lease_release(&g_l_pitch, W_OVR_PITCH);
        lease_release(&g_l_roll, W_OVR_ROLL);
    }
    if (o->yaw_controls && !direct && g_w[W_YOKE_HEADING]) {
        lease_take(&g_l_heading, W_OVR_HEADING);
        XPLMSetDataf(g_w[W_YOKE_HEADING], (float)afs_clamp(o->pedals, -1.0, 1.0));
    } else if (g_l_heading.held) {
        if (g_w[W_YOKE_HEADING]) XPLMSetDataf(g_w[W_YOKE_HEADING], 0.0f);
        lease_release(&g_l_heading, W_OVR_HEADING);
    }
    if (o->athr_controls && g_dr[DR_THRO_USE]) {
        float t[16] = {0};
        double given[A380X_SPOOL_ENGINES];
        lease_take(&g_l_thr, W_OVR_THROTTLE);
        rdvf(DR_THRO_USE, t, 16);
        a380x_spool_step(&g_spool, o->throttle, t, NULL, g_s.eng_running, g_s.nz, g_s.dt, given);
        for (i = 0; i < n && i < A380X_SPOOL_ENGINES; ++i) t[i] = (float)given[i];
        XPLMSetDatavf(g_dr[DR_THRO_USE], t, 0, n);
    } else {
        lease_release(&g_l_thr, W_OVR_THROTTLE);
        a380x_spool_release(&g_spool, g_s.dt);
    }
    /* X-Plane's own autopilot stays off */
    if (AFS_OVERRIDE_XP_AUTOPILOT) lease_take(&g_l_ap, W_OVR_AP);
    write_panel_modes(xp_heading_mode(g_afs.lat), xp_altitude_mode(g_afs.vert));
    if (g_s.xp_servos) xp_command_once(AFS_XP_CMD_SERVOS_OFF);
    if (g_s.xp_athr) xp_command_once(AFS_XP_CMD_ATHR_OFF);
    /* leg sequencing */
    if (o->sequence_to >= 0) {
        if (g_source_used == AFS_FPLN_NATIVE && g_seq_ref) XPLMSetDatai(g_seq_ref, o->sequence_to);
        else if (g_source_used == AFS_FPLN_XPLANE && o->sequence_to < XPLMCountFMSEntries()) XPLMSetDestinationFMSEntry(o->sequence_to);
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Flight loop                                                                                      */
/* ---------------------------------------------------------------------------------------------- */
static float flight_loop(float since_last, float since_loop, int counter, void *refcon)
{
    double now = XPLMGetElapsedTime();
    char lines[AFS_LOG_MAX][160];
    int i, n;
    (void)since_loop; (void)counter; (void)refcon;
    if (!g_enabled) return -1.0f;
    if (now - g_resolve_t > 2.0) {
        resolve_refs();
        g_resolve_t = now;
        if (g_missing_logged_t < 0.0 && now > 20.0) { log_missing(); g_missing_logged_t = now; }
    }
    if (g_reset_pending) {
        g_reset_pending = 0;
        release_all();
        reset_afs("reset (aircraft / situation loaded)");
        g_qn = 0;
    }
    sit_use_pending();
    read_sensors(&g_s, since_last, now);
    g_have_sensors = 1;
    read_plan(now);
    g_afs.wall = now;
    g_afs.athr_disc_held = g_athr_held;
    for (i = 0; i < g_qn; ++i) afs_event(&g_afs, &g_s, &g_plan, g_q[i].ev, g_q[i].amount);
    g_qn = 0;
    afs_step(&g_afs, &g_s, &g_plan);
    apply_outputs();
    afs_fill_state_wire(&g_afs, &g_s, &g_plan, &g_state_wire, ++g_heartbeat);
    n = afs_take_log(&g_afs, lines, AFS_LOG_MAX);
    for (i = 0; i < n; ++i) logline(lines[i]);
    /* one sentence at a time, so that each can be read; only what dropped out does not wait for a refusal */
    i = g_afs.note_lost > 0;
    if ((now - g_note_t >= 2.0 || (i && !g_note_lost)) && afs_take_note(&g_afs, g_note)) { ++g_note_serial; g_note_t = now; g_note_lost = i; }
    if (g_afs.log_dropped) { logf_("%.0f log lines dropped", (double)g_afs.log_dropped); g_afs.log_dropped = 0; }
    return -1.0f;
}

/* ---------------------------------------------------------------------------------------------- */
/* Plugin entry points                                                                              */
/* ---------------------------------------------------------------------------------------------- */
static void find_plugin_dir(void)
{
    char path[1024] = "";
    char *s, *b;
    const char *last;
    XPLMGetPluginInfo(XPLMGetMyID(), NULL, path, NULL, NULL);
    s = strrchr(path, '/'); b = strrchr(path, '\\');
    if (b > s) s = b;
    if (s) *s = 0;
    s = strrchr(path, '/'); b = strrchr(path, '\\');
    if (b > s) s = b;
    last = s ? s + 1 : path;
    if (s && (!strcmp(last, "mac_x64") || !strcmp(last, "win_x64") || !strcmp(last, "lin_x64") || !strcmp(last, "64"))) *s = 0;
    snprintf(g_dir, sizeof(g_dir), "%s", path);
}

PLUGIN_API int XPluginStart(char *name, char *sig, char *desc)
{
    snprintf(name, 256, "%s", AFS_PLUGIN_NAME);
    snprintf(sig, 256, "%s", A380X_AFS_PLUGIN_SIGNATURE);
    snprintf(desc, 256, "%s", AFS_PLUGIN_DESC);
    a380x_version_start("A380XAFS", desc, XPLMDebugString);
    XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);
    find_plugin_dir();
    afs_init(&g_afs);
    gains_load();
    register_own_refs();
    sit_register();
    g_c_save = XPLMCreateCommand("a380x/afs/gains_save", "A380X AFS: save the gains to gains.ini");
    g_c_reload = XPLMCreateCommand("a380x/afs/gains_reload", "A380X AFS: read gains.ini");
    g_c_default = XPLMCreateCommand("a380x/afs/gains_default", "A380X AFS: gains back to the defaults");
    g_c_reset = XPLMCreateCommand("a380x/afs/reset", "A380X AFS: reset the AP/FD/A-THR state");
    XPLMRegisterCommandHandler(g_c_save, own_cmd, 1, NULL);
    XPLMRegisterCommandHandler(g_c_reload, own_cmd, 1, NULL);
    XPLMRegisterCommandHandler(g_c_default, own_cmd, 1, NULL);
    XPLMRegisterCommandHandler(g_c_reset, own_cmd, 1, NULL);
    {
        XPLMCreateFlightLoop_t p;
        memset(&p, 0, sizeof(p));
        p.structSize = sizeof(p);
        p.phase = xplm_FlightLoop_Phase_BeforeFlightModel;
        p.callbackFunc = flight_loop;
        g_loop = XPLMCreateFlightLoop(&p);
    }
    logline("started");
    return 1;
}

PLUGIN_API void XPluginStop(void)
{
    if (g_loop) XPLMDestroyFlightLoop(g_loop);
    g_loop = NULL;
    XPLMUnregisterCommandHandler(g_c_save, own_cmd, 1, NULL);
    XPLMUnregisterCommandHandler(g_c_reload, own_cmd, 1, NULL);
    XPLMUnregisterCommandHandler(g_c_default, own_cmd, 1, NULL);
    XPLMUnregisterCommandHandler(g_c_reset, own_cmd, 1, NULL);
    sit_unregister();
    unregister_own_refs();
}

PLUGIN_API int XPluginEnable(void)
{
    int i;
    resolve_refs();
    for (i = 0; i < N_CMDS; ++i) {
        /* XPLMCreateCommand returns the existing command, or creates it for A380XAvionics to find */
        g_cmds[i].ref = g_cmds[i].consume ? XPLMFindCommand(g_cmds[i].name)
                                          : XPLMCreateCommand(g_cmds[i].name, a380x_fcu_command_text(g_cmds[i].name));
        if (g_cmds[i].ref) XPLMRegisterCommandHandler(g_cmds[i].ref, cmd_cb, 1, &g_cmds[i]);
    }
    g_enabled = 1;
    g_reset_pending = 1;
    g_source_used = -1;
    if (g_loop) XPLMScheduleFlightLoop(g_loop, -1.0f, 1);
    notify_own_refs();
    logline("enabled");
    return 1;
}

PLUGIN_API void XPluginDisable(void)
{
    int i;
    for (i = 0; i < N_CMDS; ++i)
        if (g_cmds[i].ref) XPLMUnregisterCommandHandler(g_cmds[i].ref, cmd_cb, 1, &g_cmds[i]);
    if (g_loop) XPLMScheduleFlightLoop(g_loop, 0.0f, 0);
    release_all();
    write_panel_modes(0, 3);
    lease_release(&g_l_ap, W_OVR_AP);
    g_enabled = 0;
    logline("disabled: every override released");
}

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID from, int msg, void *param)
{
    (void)from;
    if ((msg == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0) || msg == XPLM_MSG_AIRPORT_LOADED ||
        msg == XPLM_MSG_PLANE_CRASHED)
        g_reset_pending = 1;
}
