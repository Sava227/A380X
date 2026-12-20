/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS <-> A380XAvionics wire format (two byte-array datarefs and one int dataref).
 *
 *   a380x/afs/wire/fpln         byte[]  written by A380XAvionics: the ACTIVE flight plan of the native FMS
 *                                       (header + legs) and the FM performance values the FG needs.
 *   a380x/afs/wire/sequence_to  int     owned by A380XAvionics, written by A380XAFS: "make leg N the TO leg"
 *                                       (the AFS is the leg sequencer while it runs; the native FMGC stops
 *                                       sequencing while the AFS state below is fresh).
 *   a380x/afs/wire/state        byte[]  written by A380XAFS: FCU values, AP/FD/A-THR engagement, FMA modes,
 *                                       FD orders; A380XAvionics shows them on the FCU and the PFD.
 *
 * Both plugins compile this header with the same compiler per platform; sizes are checked at run time
 * (header_size / leg_size / state_size), so a version mismatch is refused, never misread.
 * A380XAFS does not need A380XAvionics to fly: without the fpln wire it reads X-Plane's FMS instead
 * (afs_config.h, AFS_FPLN_SOURCE), and without a reader of the state wire it still flies (no FMA). */
#ifndef A380X_AFS_WIRE_H
#define A380X_AFS_WIRE_H

#include <stdint.h>

#define A380X_AFS_FPLN_DATAREF   "a380x/afs/wire/fpln"
#define A380X_AFS_SEQ_DATAREF    "a380x/afs/wire/sequence_to"
#define A380X_AFS_STATE_DATAREF  "a380x/afs/wire/state"
#define A380X_AFS_PLUGIN_SIGNATURE "a380x.afs"

#define A380X_AFS_FPLN_MAGIC   0x4e4c5046u   /* "FPLN" */
#define A380X_AFS_STATE_MAGIC  0x53464641u   /* "AFFS" */
#define A380X_AFS_WIRE_VERSION 2u

/* int, published by A380XAvionics: its flight law takes the autopilot's orders from the state wire (law_* below).
 * While it is 0 the AFS flies through the virtual sidestick and the pedals. */
#define A380X_AFS_LAW_DATAREF    "a380x/xp12/fbw/afs_orders"
#define A380X_AFS_WIRE_MAX_LEGS 200

/* Leg types: ARINC 424 path terminators, same numbering as A380XLegType (a380x_navdata.h). */
enum {
    A380X_AFS_LEG_NONE = 0, A380X_AFS_LEG_IF, A380X_AFS_LEG_TF, A380X_AFS_LEG_CF, A380X_AFS_LEG_DF,
    A380X_AFS_LEG_AF, A380X_AFS_LEG_RF, A380X_AFS_LEG_HF, A380X_AFS_LEG_HA, A380X_AFS_LEG_HM,
    A380X_AFS_LEG_CA, A380X_AFS_LEG_CD, A380X_AFS_LEG_CI, A380X_AFS_LEG_CR, A380X_AFS_LEG_FA,
    A380X_AFS_LEG_FC, A380X_AFS_LEG_FD, A380X_AFS_LEG_FM, A380X_AFS_LEG_PI, A380X_AFS_LEG_VA,
    A380X_AFS_LEG_VD, A380X_AFS_LEG_VI, A380X_AFS_LEG_VM, A380X_AFS_LEG_VR, A380X_AFS_LEG_COUNT
};
/* Leg flags: same bits as A380X_LEGF_* (a380x_fms_fpln.h). */
enum {
    A380X_AFS_LEGF_OVERFLY = 1u << 0, A380X_AFS_LEGF_ORIGIN = 1u << 1, A380X_AFS_LEGF_DIRTO_TP = 1u << 2,
    A380X_AFS_LEGF_HOLD_IMM_EXIT = 1u << 4, A380X_AFS_LEGF_CALC_VALID = 1u << 5,
    A380X_AFS_LEGF_DISCONTINUITY = 1u << 7, A380X_AFS_LEGF_DESTINATION = 1u << 9,
    A380X_AFS_LEGF_MISSED_START = 1u << 13, A380X_AFS_LEGF_EST_GEOMETRY = 1u << 14,
    A380X_AFS_LEGF_FIX_UNRESOLVED = 1u << 15, A380X_AFS_LEGF_DIRTO_FIX = 1u << 16
};
/* Segments: same order as A380XFplnSegment. */
enum {
    A380X_AFS_SEG_ORIGIN = 0, A380X_AFS_SEG_DEP_RWY_TRANS, A380X_AFS_SEG_SID, A380X_AFS_SEG_SID_TRANS,
    A380X_AFS_SEG_ENROUTE, A380X_AFS_SEG_STAR_TRANS, A380X_AFS_SEG_STAR, A380X_AFS_SEG_STAR_RWY_TRANS,
    A380X_AFS_SEG_APPR_VIA, A380X_AFS_SEG_APPROACH, A380X_AFS_SEG_DESTINATION, A380X_AFS_SEG_MISSED
};

typedef struct {
    uint32_t magic, wire_version, header_size, leg_size;
    uint32_t serial;            /* changes whenever anything below changes (plan version, TO leg, perf) */
    uint32_t plan_version;      /* A380XFplnPlan.version of the ACTIVE plan */
    int32_t plan_exists, active_leg, count, first_missed, destination_leg, last_enroute;
    /* FM performance (A380XFmsOutputs); 0 = not available, never a placeholder */
    int32_t fm_valid, flight_phase, managed_speed_valid, managed_is_mach, engine_out, to_flaps, to_power;
    int32_t thr_red_valid, acc_valid, eo_acc_valid, missed_thr_red_valid, missed_acc_valid, landing_conf3;
    float managed_speed_kt, managed_mach, v1_kt, vr_kt, v2_kt, vapp_kt, vls_kt, vs_kt, f_kt, s_kt, gd_kt;
    float vmax_kt, vfe_next_kt, thr_red_alt_ft, acc_alt_ft, eo_acc_alt_ft, missed_thr_red_alt_ft;
    float missed_acc_alt_ft, cruise_alt_ft, trans_alt_ft, trans_level_ft, landing_elev_ft, flex_temp_c;
    float dh_ft, mda_ft, gross_weight_kg, origin_elev_ft, dest_elev_ft;
    float rwy_ls_mhz[3], spare_f[1];   /* frequencies of the destination runway's own localizers; 0 = none */
    double dest_lat, dest_lon;
    char origin[8], dest[8], origin_rwy[8], dest_rwy[8], approach[8], sid[8], star[8], spare_c[8];
    /* The destination runway (navigation data): landing threshold, true landing direction, length. */
    double rwy_lat, rwy_lon;
    int32_t rwy_valid;
    float rwy_course_true, rwy_length_m, rwy_elev_ft;
} A380XAfsFplnHeader;

typedef struct {
    double fix_lat, fix_lon;            /* termination fix (FA/FC/FD/FM: start fix); NAN if none */
    double navaid_lat, navaid_lon;      /* recommended navaid (CD/CR/FD/VD/VR/AF), NAN */
    double arc_lat, arc_lon;            /* RF centre, NAN */
    double term_lat, term_lon;          /* computed termination point, NAN if indeterminate */
    double start_lat, start_lon;        /* computed path start, NAN */
    uint32_t flags;
    int32_t type, segment, turn;        /* turn: 0 either, 1 left, 2 right */
    int32_t course_true, alt_desc, spd_desc, hold_valid, hold_turn;
    float course_deg;                   /* magnetic unless course_true; NAN */
    float magvar_deg;                   /* east positive: true = magnetic + magvar */
    float theta_deg, rho_nm, arc_radius_nm, length_nm, length_min, vertical_angle_deg, rnp_nm;
    float path_true_crs, leg_dist_nm, cum_dist_nm;
    float alt1_ft, alt2_ft;             /* effective altitude constraint (pilot, else database) */
    float speed;                        /* effective speed constraint, kt (Mach if < 2) */
    float hold_inbound_mag, hold_dist_nm, hold_time_min;
    float navaid_station_var;           /* VOR declination, NAN */
    char ident[12];
    char navaid_ident[8];
} A380XAfsWireLeg;

typedef struct {
    A380XAfsFplnHeader h;
    A380XAfsWireLeg leg[A380X_AFS_WIRE_MAX_LEGS];
} A380XAfsFplnWire;

/* AFS -> avionics. Enumerations use A380XAvionics' FMA enums (a380x_avionics_core.h). */
typedef struct {
    uint32_t magic, wire_version, state_size;
    uint32_t heartbeat;                 /* +1 every AFS frame; stale (unchanged > 1 s) = AFS gone */
    int32_t powered, initialized;
    /* FCU */
    float sel_speed_kt, sel_mach, sel_heading_deg, sel_altitude_ft, sel_vs_fpm, sel_fpa_deg;
    int32_t speed_managed, heading_managed, altitude_managed, mach_mode, trk_fpa, alt_increment_1000;
    int32_t speed_dashes, heading_dashes, vs_dashes;
    /* engagement */
    int32_t ap1, ap2, fd1, fd2, athr_armed, athr_active, loc_pb, appr_pb;
    /* FMA (A380XA1A2Message, A380XB1Message, A380XC1Message, A380XA3Message) */
    int32_t fma_a1a2, fma_b1, fma_c1, fma_a3;
    int32_t nav_armed, loc_armed, gs_armed, alt_armed, clb_armed, des_armed, land_armed;
    int32_t alt_cst, alt_crz, mode_reversion, ap_disconnect_warning, athr_disconnect_warning, managed_unavailable;
    int32_t land_active, flare_active, rollout_active, align_active, retard_active, go_around_active;
    int32_t land_capability;            /* A380XLandCapability */
    int32_t des_submode;                /* 0 on path, 1 above path (speed), 2 below path (V/S) */
    int32_t fd_valid, fd_yaw_valid, vertical_guidance, athr_driving, ap_controls;
    /* targets and FD orders */
    float speed_target_kt;              /* the PFD speed target (selected or managed, FE limited) */
    float altitude_target_ft;           /* the active altitude target (FCU or constraint) */
    float fm_altitude_constraint_ft;    /* NAN when no constraint limits the managed target */
    float fd_pitch_error_deg, fd_roll_error_deg, fd_yaw_cmd; /* + nose up / right / right */
    float xtk_nm, path_vdev_ft;
    int32_t active_leg;
    /* The autopilot's orders for the flight law (a380x_fctl.h). Valid with law_orders: the sidestick stays still. */
    int32_t law_orders;                 /* 1: the law flies these; 0: the AP is off or flies the virtual sidestick */
    int32_t law_align, law_flare, law_derotate, law_yaw;
    int32_t autoland_light;             /* AUTOLAND warning light on the glareshield */
    int32_t spare_i[8];
    float law_nz, law_nz_rate;          /* load-factor increment, g; g/s */
    float law_bank_deg, law_roll_rate, law_roll_acc;    /* deg right, deg/s, deg/s^2 */
    float law_beta_deg;                 /* ALIGN: sideslip, + nose right of the path */
    float law_pedals;                   /* ROLL OUT: rudder and nose wheel, -1..1 */
    float spare_f[8];
} A380XAfsStateWire;

#endif
