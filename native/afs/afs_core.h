/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS core: XPLM-free (the offline closed-loop simulator links the same code as the plugin).
 *
 * Module boundaries (the state machine of the spec):
 *   afs_fg.c     FCU inputs (knobs / pushbuttons), AP/FD/A-THR engagement, lateral / vertical / thrust
 *                mode logic, transitions and reversions, protections, FMA            -> AfsState
 *   afs_lnav.c   flight-plan lateral guidance: leg geometry, turn anticipation, sequencing, holds
 *   afs_vnav.c   flight-plan vertical guidance: constraints, descent path
 *   afs_laws.c   control laws: FPA / bank inner loops through the sidestick, outer loops, A/THR
 *   afs_plan.c   the flight plan as the AFS sees it (native wire or X-Plane FMS)
 *   afs_geo.c    spherical / local geometry
 * Units: deg, kt, ft, fpm, nm, s unless a name says otherwise. Angles of tracks / headings are TRUE. */
#ifndef AFS_CORE_H
#define AFS_CORE_H

#include <stddef.h>
#include <stdint.h>
#include "afs_config.h"
#include "a380x_afs_wire.h"

#define AFS_PI   3.14159265358979323846
#define AFS_D2R  (AFS_PI / 180.0)
#define AFS_R2D  (180.0 / AFS_PI)
#define AFS_G    9.80665
#define AFS_KT   0.5144444444     /* m/s per kt */
#define AFS_FT   0.3048           /* m per ft */
#define AFS_NM   1852.0           /* m per nm */
#define AFS_G_KTS 19.0626         /* 1 g in kt/s */
#define AFS_MAX_LEGS A380X_AFS_WIRE_MAX_LEGS

/* ------------------------------------------------------------------------------------------------ */
/* Gains                                                                                            */
/* ------------------------------------------------------------------------------------------------ */
typedef struct {
#define AFS_G_FIELD(n, d, lo, hi, desc) double n;
    AFS_GAINS(AFS_G_FIELD)
#undef AFS_G_FIELD
} AfsGains;

void afs_gains_default(AfsGains *g);
int afs_gains_count(void);
const char *afs_gain_name(int i);
const char *afs_gain_desc(int i);
double afs_gain_min(int i);
double afs_gain_max(int i);
double *afs_gain_ptr(AfsGains *g, int i);
int afs_gain_index(const char *name);
void afs_gains_clamp(AfsGains *g);

/* ------------------------------------------------------------------------------------------------ */
/* Geometry                                                                                         */
/* ------------------------------------------------------------------------------------------------ */
double afs_wrap180(double deg);
double afs_wrap360(double deg);
double afs_clamp(double v, double lo, double hi);
double afs_lag(double y, double x, double tau, double dt);
double afs_rate_limit(double y, double target, double rate, double dt);
double afs_gc_dist_nm(double lat1, double lon1, double lat2, double lon2);
double afs_gc_brg(double lat1, double lon1, double lat2, double lon2);           /* initial true course */
void afs_gc_dest(double lat, double lon, double brg, double dist_nm, double *lat2, double *lon2);
/* Great circle A->B and point P: cross-track (+ right of A->B, nm), along-track from A (nm), and the
 * course of the great circle at the projection of P (deg true). */
void afs_gc_xtk(double alat, double alon, double blat, double blon, double plat, double plon,
                double *xtk_nm, double *atk_nm, double *crs_at_p);
/* Local tangent plane around (lat0, lon0): x east, y north, nm. Accurate to ~0.1 % within 50 nm. */
void afs_to_local(double lat0, double lon0, double lat, double lon, double *x_nm, double *y_nm);
void afs_from_local(double lat0, double lon0, double x_nm, double y_nm, double *lat, double *lon);

/* ------------------------------------------------------------------------------------------------ */
/* Sensors (one snapshot per frame, filled by the plugin or the simulator)                            */
/* ------------------------------------------------------------------------------------------------ */
typedef struct {
    double dt;                    /* s of simulated time since the last step (0 = paused) */
    double time;                  /* s, monotonic */
    int powered;
    int ap_dark[2];               /* AP 1 / AP 2: its side has no power (AP 2 on the RAT) */
    double ias, mach, tas, gs;    /* kt */
    double alt, vs, ra;           /* ft baro, fpm (inertial), ft */
    double elev_ft;               /* geometric altitude MSL, ft */
    double pitch, roll;           /* deg */
    double hdg_true, magvar;      /* deg; true = magnetic + magvar */
    double trk_true, fpa;         /* deg, ground track and inertial flight-path angle */
    double aoa, nz, p, q, r;      /* deg, g, deg/s */
    int accel_valid;
    double accel_inertial;        /* kt/s: rate of TAS from the inertial acceleration along the air path */
    double lat, lon;
    int on_ground;
    double mass_kg;
    double flap_handle;           /* 0 = clean */
    int gear_down;
    int n_eng;
    int eng_running[4];
    double tla[4];                /* thrust-lever angle, deg (A380 detents in afs_config.h) */
    int tla_valid;
    double lever_thr[4];          /* FADEC throttle ratio at the lever position = A/THR ceiling */
    int lever_thr_valid;
    double thr_use[4];            /* throttle applied to X-Plane's engines now (bumpless A/THR start) */
    /* ILS on NAV1: geometric deviations from the localizer / glide-slope antennas */
    int loc_valid, gs_valid;
    double loc_course;            /* deg true, inbound */
    double loc_lat, loc_lon;      /* localizer antenna */
    double loc_xtk_m;             /* + aircraft right of the inbound centreline */
    double loc_dev_deg;           /* angular, + right */
    double gs_dev_ft;             /* + above the beam */
    double gs_dev_deg;            /* + above */
    double gs_angle;              /* deg */
    double gs_dist_nm;            /* along the course to the GS antenna */
    /* Runway of that ILS (A380XAvionics' airport data): a localizer in the navigation data can point a few
     * metres beside the runway it belongs to, so close to the ground the runway itself is the reference. */
    int rwy_valid;
    int rwy_ls;                   /* the tuned localizer is +1 that runway's own, -1 another one, 0 not known */
    double rwy_course;            /* deg true, landing direction */
    double rwy_xtk_m;             /* + aircraft right of the centreline */
    double rwy_thr_m;             /* along the runway from the landing threshold, + beyond it */
    double beta;                  /* sideslip, deg: + nose right of the path through the air */
    int nose_on_ground;
    int law_present;              /* A380XAvionics publishes whether its flight law takes the AP orders */
    int law_ready;                /* it does, now: the orders go there and the sidestick stays still */
    /* pilot hardware: the physical axes (the overridden yoke ratios are this plugin's own output).
     * Deflection = distance of the calibrated 0..1 value from the nearer of the two possible centres
     * (0.5 for 0..1 axes, 0 for X-Plane 12 centred axes) - the A380XAvionics method. 0 .. 0.5. */
    int joy_valid;
    double joy_pitch, joy_roll, joy_yaw;
    int xp_servos, xp_athr;       /* X-Plane's AP / autothrottle engaged (must stay 0) */
    int controls_taken;           /* another add-on holds the joystick override */
} AfsSensors;

/* ------------------------------------------------------------------------------------------------ */
/* Flight plan                                                                                      */
/* ------------------------------------------------------------------------------------------------ */
typedef struct {
    int type;                     /* A380X_AFS_LEG_* */
    uint32_t flags;
    int segment, turn;            /* turn 0 either 1 left 2 right */
    char ident[12];
    int has_fix, has_nav, has_arc, has_start, has_term, has_course, has_theta;
    double fix_lat, fix_lon, nav_lat, nav_lon, arc_lat, arc_lon;
    double start_lat, start_lon, term_lat, term_lon;
    double course;                /* deg TRUE */
    double magvar;
    double theta;                 /* radial, deg TRUE */
    double rho_nm, arc_radius_nm, length_nm, length_min, vpa;
    int alt_desc;                 /* 0, '@', '+', '-', 'B' (B: alt1 upper, alt2 lower) */
    double alt1, alt2;
    int spd_desc;
    double speed;                 /* kt (Mach if < 2) */
    int hold_valid, hold_turn;
    double hold_inbound, hold_dist_nm, hold_time_min;   /* inbound TRUE */
    double leg_dist_nm;           /* NAN if unknown */
} AfsLeg;

typedef struct {
    int valid;
    int source;                   /* AFS_FPLN_NATIVE / AFS_FPLN_XPLANE */
    uint32_t serial, version;
    int active, count, first_missed, destination;
    AfsLeg leg[AFS_MAX_LEGS];
    /* FM values (0 = none) */
    int fm_valid, flight_phase, managed_valid, managed_is_mach, engine_out, to_power;
    double managed_kt, managed_mach;
    double v2, vapp, vls, vmax, vfe_next, gd;
    int thr_red_valid, acc_valid, missed_thr_red_valid, missed_acc_valid;
    double thr_red_alt, acc_alt, eo_acc_alt, missed_thr_red_alt, missed_acc_alt;
    double cruise_alt, trans_alt, dest_elev, flex_temp;
    int rwy_valid;                /* destination runway: landing threshold, true course, length */
    double rwy_lat, rwy_lon, rwy_course, rwy_length_m;
    int rwy_ls_freq[3];          /* its localizers, 10 kHz; 0 = none */
} AfsPlan;

/* The runway that the sensors measure from: the flight plan's, kept from LAND to the end of ROLL OUT. The FMS clears
 * its plan 30 s after the touchdown (flight phase DONE), when the aircraft can still roll at 60 kt. */
typedef struct { int valid, ls_freq[3]; double lat, lon, course, length_m; } AfsRunway;

void afs_plan_clear(AfsPlan *p);
/* 1 = parsed; 0 = refused (size / magic / version mismatch). */
int afs_plan_from_wire(AfsPlan *p, const void *buf, size_t len);
int afs_leg_is_disco(const AfsLeg *l);
int afs_leg_ends_at_fix(const AfsLeg *l);

/* ------------------------------------------------------------------------------------------------ */
/* LNAV                                                                                             */
/* ------------------------------------------------------------------------------------------------ */
typedef enum { AFS_PATH_NONE = 0, AFS_PATH_LINE, AFS_PATH_ARC, AFS_PATH_HEADING, AFS_PATH_TRACK } AfsPathKind;

typedef struct {
    AfsPathKind kind;
    double a_lat, a_lon, b_lat, b_lon;  /* LINE: great circle A -> B (B = end) */
    double crs;                         /* HEADING / TRACK: the heading / track to fly (true) */
    double c_lat, c_lon, radius_nm;     /* ARC */
    int dir;                            /* ARC: +1 clockwise (right turn), -1 anticlockwise */
    int end_fix;                        /* the leg terminates at (end_lat, end_lon) */
    double end_lat, end_lon;
} AfsPath;

typedef struct {
    double xtk_nm;      /* + right of the path */
    double trk;         /* path track at the aircraft's projection, deg true */
    double dtg_nm;      /* along the path to its end point, NAN if none */
    double curv_dir;    /* ARC: +1 right / -1 left turn, 0 straight */
    double radius_nm;
} AfsPathEval;

enum { AFS_HOLD_ENTRY_DIRECT = 0, AFS_HOLD_ENTRY_TEARDROP, AFS_HOLD_ENTRY_PARALLEL };
enum { AFS_HP_TO_FIX = 0, AFS_HP_ENTRY_OUT, AFS_HP_ENTRY_TURN, AFS_HP_OUTBOUND_TURN, AFS_HP_OUTBOUND,
       AFS_HP_INBOUND_TURN, AFS_HP_INBOUND };

typedef struct {
    int leg;                    /* the leg the state below belongs to (the AFS's TO leg) */
    uint32_t plan_serial, plan_version;
    int nav_prev;
    int requested;              /* sequence request not yet confirmed by the plan source, -1 */
    double requested_t;
    double act_lat, act_lon, act_trk;   /* aircraft at leg activation */
    int transition;             /* flying the fly-by arc into `leg` */
    AfsPath tr_arc;
    double tr_out_trk;
    int df_built, df_on_line;   /* DF: initial turn then straight line to the fix */
    AfsPath df_arc, df_line;
    int radial_side;            /* CR / VR: side of the radial at activation */
    /* hold */
    int hold_phase, hold_entry, hold_exit;
    double hold_t, hold_trk;
    AfsPath hold_path;
    double hold_ref_lat, hold_ref_lon;
    double hold_r, hold_l;      /* racetrack turn radius and straight-leg length, nm (fixed at entry) */
} AfsLnav;

typedef struct {
    int valid;                  /* the plan can be flown from here (NAV available) */
    int heading_guidance;       /* 1: fly desired_hdg (V* legs); 0: fly desired_trk */
    double desired_trk, desired_hdg;
    double xtk_nm, path_trk, bank_ff;
    double dtg_nm;              /* to the TO leg's termination (NAN = not a fix-terminated leg) */
    int to_leg;                 /* the TO leg (for displays) */
    int sequence_to;            /* >= 0: ask the plan source to make this the TO leg */
    int end_of_route;           /* NAV cannot continue: discontinuity / end of the route */
    int capture_zone;           /* close enough to the path for NAV to engage */
    int turn_force;             /* +1 / -1: turn this way at turn_bank while the track error > 90 deg */
    double turn_bank;
    int in_transition, in_hold;
} AfsLnavOut;

void afs_lnav_reset(AfsLnav *ln);
/* Make leg idx the TO leg now (go-around: the missed approach) and ask the plan source to follow. */
void afs_lnav_force(AfsLnav *ln, int idx, const AfsSensors *s, AfsLnavOut *o);
void afs_lnav_update(AfsLnav *ln, const AfsPlan *p, const AfsSensors *s, const AfsGains *g,
                     int nav_active, AfsLnavOut *o);
/* Exposed for tests. */
void afs_path_eval(const AfsPath *path, double lat, double lon, AfsPathEval *e);
double afs_turn_radius_nm(double gs_kt, double bank_deg);
int afs_thrust_uneven(const AfsSensors *s, const AfsPlan *p);     /* an engine is out, or its lever far behind the others */
double afs_bank_limit(const AfsSensors *s, const AfsPlan *p, const AfsGains *g);   /* deg, AP modes at this altitude and speed */

/* ------------------------------------------------------------------------------------------------ */
/* VNAV                                                                                             */
/* ------------------------------------------------------------------------------------------------ */
typedef struct {
    int clb_cst;  double clb_cst_alt;   /* next "at or below" / "at" limit of the climb, ahead */
    int des_cst;  double des_cst_alt;   /* next "at or above" / "at" floor of the descent, ahead */
    int path_valid;
    double path_alt, path_vs;           /* managed descent path at the present position, ft and fpm */
    double dist_dest_nm;
    int spd_cst; double spd_cst_kt;     /* most restrictive speed constraint of the TO leg */
} AfsVnavOut;

void afs_vnav_update(const AfsPlan *p, int to_leg, double dtg_to_leg, const AfsSensors *s,
                     const AfsGains *g, int descending, AfsVnavOut *o);

/* ------------------------------------------------------------------------------------------------ */
/* Laws                                                                                             */
/* ------------------------------------------------------------------------------------------------ */
typedef struct {
    double fpa_int;             /* g */
    double nz, nz_stick;        /* g: load-factor increment ordered; the same for the virtual sidestick */
    double gdot_prev_fpa, gdot; /* measured flight-path rate */
    double accel, ias_prev;     /* filtered speed rate kt/s */
    double athr_accel, athr_ias_prev;
    int init;
    double throttle;            /* A/THR command, ratio */
    int throttle_init;
    double alpha_f;             /* filtered AoA for the FD pitch bar */
    double aoa_wind, aoa;       /* deg: AoA of the protections, inertial plus slow wind changes (no single gust) */
    double ias_f;               /* complementary-filtered IAS (inertial rate + slow IAS correction) */
    double gdot_ff;             /* deg/s flight-path-rate feed-forward for this frame (flare) */
    double ra_prev, ra_vs;      /* ft; ft/s: sink rate seen by the radio altimeter minus the inertial one, filtered */
    int ra_init;
    double stick_pitch, stick_roll, pedals;
    double align_i;             /* ALIGN integral of the heading error (pedal) */
    double roll_i;              /* ROLL OUT: the same against a steady crosswind (pedal) */
    double align_b;             /* deg: ALIGN sideslip order */
    double side_trk, side_b;    /* deg: track of the last step; bank that does not turn the aircraft (engine out), filtered */
    int side_init;
} AfsLaws;

void afs_laws_reset(AfsLaws *l);
void afs_laws_sense(AfsLaws *l, const AfsSensors *s, const AfsGains *g);
/* Sidestick law inverse: the stick deflection that makes the law command `ratio` (-1..1) of its range. */
double afs_stick_for(double ratio, const AfsGains *g);
/* Pitch: load-factor increment (g) for an FPA order (deg): k in 1/s, limit in g. Updates the integral when `integrate`. */
double afs_law_nz(AfsLaws *l, const AfsSensors *s, double fpa_cmd, double k, double ki, double int_max, double nz_lim);
/* The sidestick that asks the flight law for this load-factor increment. */
double afs_law_stick_nz(const AfsGains *g, double nz);
/* Roll: stick for a bank order (deg). */
double afs_law_roll(const AfsSensors *s, const AfsGains *g, double bank_cmd);
/* Outer loops. */
double afs_law_vs_to_fpa(double vs_fpm, double gs_kt);
double afs_law_speed_fpa(const AfsLaws *l, const AfsSensors *s, const AfsGains *g, double v_target);
double afs_law_alt_hold_vs(const AfsSensors *s, const AfsGains *g, double alt_target);
double afs_law_alt_capture_vs(const AfsSensors *s, const AfsGains *g, double alt_target, double vs_start);
int afs_law_alt_capture_starts(const AfsSensors *s, const AfsGains *g, double alt_target);
double afs_law_track_bank(const AfsSensors *s, double trk_tau, double trk_cmd, double bank_ff, double bank_lim);
double afs_law_heading_bank(const AfsSensors *s, const AfsGains *g, double hdg_cmd, double bank_lim);
double afs_law_nav_track(const AfsSensors *s, const AfsGains *g, double path_trk, double xtk_nm, double tlook);
/* A/THR: throttle (0..1) for a speed target (kt IAS) between floor and ceiling. */
double afs_law_athr_speed(AfsLaws *l, const AfsSensors *s, const AfsGains *g, double v_target,
                          double floor, double ceiling);
/* A/THR: throttle moving toward a fixed value (THR CLB / IDLE / TOGA) at the A/THR rate. */
double afs_law_athr_fixed(AfsLaws *l, const AfsSensors *s, const AfsGains *g, double value, double rate);

/* ------------------------------------------------------------------------------------------------ */
/* FCU events                                                                                       */
/* ------------------------------------------------------------------------------------------------ */
typedef enum {
    AFS_EV_NONE = 0,
    AFS_EV_SPD_ROTATE, AFS_EV_SPD_PUSH, AFS_EV_SPD_PULL,
    AFS_EV_HDG_ROTATE, AFS_EV_HDG_PUSH, AFS_EV_HDG_PULL,
    AFS_EV_ALT_ROTATE, AFS_EV_ALT_PUSH, AFS_EV_ALT_PULL,
    AFS_EV_VS_ROTATE, AFS_EV_VS_PUSH, AFS_EV_VS_PULL,
    AFS_EV_ALT_STEP, AFS_EV_AP1, AFS_EV_AP2, AFS_EV_FD, AFS_EV_ATHR,
    AFS_EV_SPD_MACH, AFS_EV_TRK_FPA, AFS_EV_ALT_HOLD, AFS_EV_LOC, AFS_EV_APPR,
    AFS_EV_AP_INSTINCTIVE, AFS_EV_ATHR_INSTINCTIVE,
    /* One button for "the autopilot" (X-Plane's servos_toggle) and an A/THR switch that only engages (autothrottle_on) */
    AFS_EV_AP_BUTTON, AFS_EV_ATHR_ON,
    /* A value for a window instead of clicks (MFD FCU BKUP page, hardware): kt, 1/1000 Mach, deg MAG, ft, fpm, 1/100 deg */
    AFS_EV_SPD_SET, AFS_EV_MACH_SET, AFS_EV_HDG_SET, AFS_EV_ALT_SET, AFS_EV_VS_SET, AFS_EV_FPA_SET,
    AFS_EV_COUNT
} AfsEventType;

/* Notes: why the AFS refused something or gave it up, one sentence each for the pilot. A380XAvionics shows them on the
 * screen and on both tablets (a380x/afs/notice). The same refusal is told again after AFS_NOTE_HOLD seconds at the
 * earliest, each autopilot for itself; something that dropped out by itself is always told, and before the refusals. */
#define AFS_NOTE_MAX  8
#define AFS_NOTE_LEN  A380X_AFS_NOTICE_BYTES
#define AFS_NOTE_HOLD 5.0
typedef enum {
    AFS_NOTE_LOST = 0,          /* something engaged dropped out */
    AFS_NOTE_POWER,             /* the FCU is dark */
    AFS_NOTE_AP_SIDE, AFS_NOTE_AP_HELD, AFS_NOTE_AP_GROUND, AFS_NOTE_AP_LAW, AFS_NOTE_AP_EARLY, AFS_NOTE_AP_BANK, AFS_NOTE_AP_PITCH,
    AFS_NOTE_AP_STICK, AFS_NOTE_AP_PEDALS, AFS_NOTE_AP_SPEED, AFS_NOTE_AP_STALL,
    AFS_NOTE_ATHR_IDLE, AFS_NOTE_ATHR_ENGINES, AFS_NOTE_ATHR_LOCKED, AFS_NOTE_ATHR_LEVERS, AFS_NOTE_TOGA_LK,
    AFS_NOTE_LAND, AFS_NOTE_ROLLOUT, AFS_NOTE_GROUND, AFS_NOTE_ALL_OFF,     /* FCU buttons: locked, on the ground, FD and AP off */
    AFS_NOTE_SPEED, AFS_NOTE_NAV, AFS_NOTE_NAV_STOPS, AFS_NOTE_ON_LOC, AFS_NOTE_ALTITUDE, AFS_NOTE_ON_GS, AFS_NOTE_MANAGED, AFS_NOTE_NO_LOC,
    AFS_NOTE_COUNT              /* a refusal of AP2: this and its number */
} AfsNote;

/* ------------------------------------------------------------------------------------------------ */
/* Modes                                                                                            */
/* ------------------------------------------------------------------------------------------------ */
typedef enum {
    AFS_LAT_NONE = 0, AFS_LAT_RWY, AFS_LAT_RWY_TRK, AFS_LAT_NAV, AFS_LAT_HDG, AFS_LAT_TRK,
    AFS_LAT_LOC_CPT, AFS_LAT_LOC, AFS_LAT_ROLLOUT, AFS_LAT_GA_TRK
} AfsLat;

typedef enum {
    AFS_VERT_NONE = 0, AFS_VERT_SRS, AFS_VERT_SRS_GA, AFS_VERT_CLB, AFS_VERT_OP_CLB, AFS_VERT_DES,
    AFS_VERT_OP_DES, AFS_VERT_ALT_CPT, AFS_VERT_ALT, AFS_VERT_VS, AFS_VERT_FPA, AFS_VERT_GS_CPT,
    AFS_VERT_GS, AFS_VERT_FLARE, AFS_VERT_ROLLOUT
} AfsVert;

/* A/THR law in use (what the FMA A1/A2 cell then shows is derived in afs_fg.c). */
typedef enum {
    AFS_THR_NONE = 0, AFS_THR_SPEED, AFS_THR_CLB, AFS_THR_IDLE, AFS_THR_MCT, AFS_THR_RETARD,
    AFS_THR_AFLOOR, AFS_THR_TOGA_LK, AFS_THR_LK
} AfsThr;

/* FMA enumerations: A380XAvionics numbering (a380x_avionics_core.h), checked by static asserts there. */
enum { AFS_A1A2_NONE = 0, AFS_A1A2_MAN_TOGA, AFS_A1A2_MAN_GA_SOFT, AFS_A1A2_MAN_FLEX, AFS_A1A2_MAN_MCT,
       AFS_A1A2_MAN_THR, AFS_A1A2_SPEED, AFS_A1A2_MACH, AFS_A1A2_THR_MCT, AFS_A1A2_THR_CLB, AFS_A1A2_THR_LVR,
       AFS_A1A2_THR_IDLE, AFS_A1A2_A_FLOOR, AFS_A1A2_TOGA_LK };
enum { AFS_B1_NONE = 0, AFS_B1_GS, AFS_B1_F_GS, AFS_B1_GS_STAR, AFS_B1_F_GS_STAR, AFS_B1_SRS, AFS_B1_TCAS,
       AFS_B1_APP_DES, AFS_B1_DES, AFS_B1_OP_DES, AFS_B1_CLB, AFS_B1_OP_CLB, AFS_B1_ALT, AFS_B1_ALT_STAR,
       AFS_B1_ALT_CST, AFS_B1_ALT_CST_STAR, AFS_B1_ALT_CRZ, AFS_B1_ALT_CRZ_STAR, AFS_B1_FPA, AFS_B1_VS };
enum { AFS_C1_NONE = 0, AFS_C1_GA_TRK, AFS_C1_LOC_BC_STAR, AFS_C1_LOC_STAR, AFS_C1_F_LOC_STAR, AFS_C1_HDG,
       AFS_C1_RWY, AFS_C1_RWY_TRK, AFS_C1_TRACK, AFS_C1_LOC_BC, AFS_C1_LOC, AFS_C1_F_LOC, AFS_C1_NAV };
enum { AFS_A3_NONE = 0, AFS_A3_THR_LK, AFS_A3_LVR_TOGA, AFS_A3_LVR_CLB, AFS_A3_LVR_MCT, AFS_A3_LVR_ASYM };
enum { AFS_CAP_NONE = 0, AFS_CAP_APPR1, AFS_CAP_LAND2, AFS_CAP_LAND3_SINGLE, AFS_CAP_LAND3_DUAL };

/* Outputs to the aircraft (the plugin applies them; the simulator models them). */
typedef struct {
    int ap_controls;            /* an AP flies */
    /* Orders for the flight law (A380XAvionics takes them from the state wire; the sidestick stays still). */
    double law_nz, law_nz_rate; /* g around the present flight path, g/s */
    double law_bank, law_roll_rate, law_roll_acc;   /* deg, deg/s, deg/s2 */
    double law_beta;            /* deg: sideslip in ALIGN, + nose right of the path */
    int law_align;              /* law_beta is an order */
    int law_flare;              /* close to the ground: the law may act faster */
    int law_derotate;           /* main gear down, the nose still up: lower it gently */
    /* The same orders through the virtual sidestick, for a flight law that only reads a sidestick. */
    double stick_pitch, stick_roll;   /* -1..1, + aft / right */
    int yaw_controls;           /* roll-out / align: the pedals are flown */
    double pedals;              /* -1..1, + right */
    int athr_controls;          /* A/THR active: override the throttles */
    double throttle[4];
    int sequence_to;            /* >= 0: make this the TO leg (plan source) */
    /* FD (+ nose up / right) */
    int fd_valid, fd_yaw_valid;
    double fd_pitch, fd_roll, fd_yaw;
} AfsOutputs;

#define AFS_LOG_MAX 32
typedef struct {
    AfsGains g;
    int initialized;
    /* ---- FCU ---- */
    double sel_spd, sel_mach;   /* selected targets */
    int spd_managed, mach_mode, spd_dashes;
    double spd_preview_t;       /* rotating in managed: the window shows the selected value for 10 s */
    double sel_hdg;             /* deg MAG (HDG) or deg MAG track (TRK) as the FCU shows it */
    int hdg_dashes;
    double hdg_preview_t;
    double fcu_alt;
    int alt_step_1000;
    double sel_vs, sel_fpa;     /* fpm, deg */
    int vs_dashes;
    double vs_preview_t;
    int trk_fpa;
    int loc_pb, appr_pb;
    /* ---- engagement ---- */
    int ap1, ap2, fd, athr;     /* engaged */
    int athr_active;
    int athr_inhibit;           /* instinctive disconnect held > 15 s */
    double athr_disc_held;
    int ap_disc_warn, athr_disc_warn;   /* involuntary disconnection, until acknowledged */
    double ap_disc_warn_t, athr_disc_warn_t;
    /* ---- phase / events ---- */
    int was_on_ground;
    double airborne_t;          /* s since lift-off, < 0 on the ground */
    int takeoff;                /* takeoff thrust was set on the ground (FD orders shown) */
    int thr_red_done, acc_done; /* thrust reduction / acceleration altitude reached */
    int go_around;              /* go-around phase */
    int toga_flown;             /* the levers are still at TOGA for the take-off or go-around that was flown */
    double eo_ias;              /* kt: speed when the engine failed */
    double ga_trk, ga_spd;
    double rwy_trk_mem;
    int approach_phase;
    int landed;
    /* ---- modes ---- */
    AfsLat lat;
    AfsVert vert;
    AfsThr thr;
    int nav_armed, loc_armed, gs_armed, clb_armed, des_armed;
    int land, flare, align, retard;
    int alt_cst, alt_crz, mode_reversion;
    double mode_reversion_t;
    double alt_target;          /* ALT* / ALT target */
    int alt_target_is_cst;
    double alt_cpt_vs0;         /* VS when ALT* engaged */
    double hold_hdg;            /* HDG/TRK target (true) */
    double vs_target, fpa_target;
    int des_sub;                /* 0 on path, 1 above (speed), 2 below (V/S) */
    int des_thr_speed;          /* DES on path with SPEED A/THR */
    double des_idle_t;
    int afloor;                 /* alpha floor latched */
    int toga_lk;
    double thr_lk_value;
    int lvr_clb, lvr_mct, lvr_asym;
    int thr_lk;                 /* THR LK: thrust frozen after an A/THR disconnection while active */
    double thr_lk_tla[4];
    double liftoff_alt, ga_alt;
    AfsVert cpt_from;           /* the mode ALT* was entered from (CLB / DES resume after a constraint) */
    double loc_trk_t, gs_trk_t, loc_lost_t, gs_lost_t;
    double flare_tau;           /* s: the exponential of this landing */
    double flare_t, td_t;       /* s since FLARE / touchdown */
    int land_cap_frozen;
    double land_t;              /* s established on both beams below 400 ft */
    int autoland_ap, autoland_light;    /* an AP flew LAND; AUTOLAND warning light */
    double law_lost_t;
    double bank_from, bank_t;   /* deg, s: an engine out, the bank is not going where the AP wants it, from here, for so long */
    double vmo_ias;             /* VMO / MMO as IAS now */
    double rwy_course;
    int was_powered;
    int ap_last;                /* 1 / 2: the AP engaged last (kept when the other must drop) */
    int flex_active;            /* takeoff in FLX: MAN FLX until the levers leave the detent */
    double managed_unavail_t;   /* "managed not available" indication, s left */
    double speed_target;        /* kt IAS, after FE limits */
    int speed_target_mach;
    double mach_target;
    double vls, vmax;
    int land_cap;
    /* ---- guidance ---- */
    AfsLnav lnav;
    AfsLnavOut ln;
    AfsVnavOut vn;
    AfsLaws law;
    AfsOutputs out;
    /* ---- debug / log ---- */
    double fpa_cmd, bank_cmd, trk_cmd;
    char log[AFS_LOG_MAX][160];
    int log_count;
    unsigned long log_dropped;
    /* ---- notes for the pilot ---- */
    double wall;                /* s: a clock that also runs while paused (the caller sets it) */
    double note_next[2 * AFS_NOTE_COUNT];   /* that clock: earliest repetition */
    char note[AFS_NOTE_MAX][AFS_NOTE_LEN];
    int note_count, note_lost;  /* the first note_lost of them tell what dropped out */
    double athr_press_t;        /* s left until an A/THR just armed by its pb has to be active */
    double no_land_t;           /* s below 350 ft with APPR, but without LAND */
    int had_managed;            /* the FMS gave a managed speed in the last frame */
} AfsState;

void afs_init(AfsState *a);
void afs_event(AfsState *a, const AfsSensors *s, const AfsPlan *p, AfsEventType ev, int amount);
void afs_step(AfsState *a, const AfsSensors *s, const AfsPlan *p);
void afs_landing_runway(AfsRunway *r, const AfsPlan *p, const AfsState *a);
/* The FMA / FCU / engagement picture for the A380XAvionics displays. */
void afs_fill_state_wire(const AfsState *a, const AfsSensors *s, const AfsPlan *p, A380XAfsStateWire *w, uint32_t heartbeat);
const char *afs_lat_name(AfsLat m);
const char *afs_vert_name(AfsVert m);
const char *afs_thr_name(AfsThr m);
/* Log lines produced since the last call (the plugin writes them to Log.txt). */
int afs_take_log(AfsState *a, char out[][160], int max);
/* The next note for the pilot: what dropped out, then the refusals, each in their order; 0 = none. */
int afs_take_note(AfsState *a, char out[AFS_NOTE_LEN]);

#endif
