/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS configuration: EVERY dataref / command name, the flight-plan source and EVERY gain and limit.
 * Edit this file to remap the aircraft; edit gains in flight through the a380x/afs/gain/<name> datarefs
 * (DataRefTool) and save them with the command a380x/afs/gains_save (written to gains.ini next to the
 * plugin, read at every start).
 *
 * Name tags:  [XP]   standard X-Plane dataref / command (DataRefs.txt / Commands.txt of X-Plane 12).
 *             [A380] published by this A380X's A380XAvionics plugin - NOT standard X-Plane: confirm in
 *                    DataRefTool when you remap to another aircraft.
 *             [AFS]  published by this plugin. */
#ifndef AFS_CONFIG_H
#define AFS_CONFIG_H

#include "a380x_afs_wire.h"

/* ------------------------------------------------------------------------------------------------ */
/* Plugin                                                                                            */
/* ------------------------------------------------------------------------------------------------ */
#define AFS_PLUGIN_NAME "A380X AFS (AP/FD/A-THR)"
#define AFS_PLUGIN_DESC "A380 auto flight system: AP1/AP2, FD, A/THR, FCU, FMA, LNAV/VNAV along the FMS flight plan."
#define AFS_GAINS_FILE  "gains.ini"
/* Raise it when a gain changes its meaning or its scale: a gains.ini saved by an older plugin is then left alone. */
#define AFS_GAINS_VERSION 2
#define AFS_LOG_PREFIX  "A380X AFS: "

/* ------------------------------------------------------------------------------------------------ */
/* Flight-plan source (swappable)                                                                    */
/*   AFS_FPLN_AUTO    the native FMS of A380XAvionics while it publishes a380x/afs/wire/fpln, else    */
/*                    X-Plane's FMS (XPLMNavigation)                                                   */
/*   AFS_FPLN_NATIVE  only the native FMS (full ARINC 424 legs: SID/STAR/approach path terminators,   */
/*                    constraints, holds)                                                              */
/*   AFS_FPLN_XPLANE  only X-Plane's FMS: entries become TF legs (fix + altitude, no leg types, no     */
/*                    speed constraints) - ASSUMPTION: the entries are the route as flown              */
/* Runtime: dataref a380x/afs/fpln_source (0 auto, 1 native, 2 X-Plane).                              */
/* ------------------------------------------------------------------------------------------------ */
enum { AFS_FPLN_AUTO = 0, AFS_FPLN_NATIVE = 1, AFS_FPLN_XPLANE = 2 };
#define AFS_FPLN_SOURCE_DEFAULT AFS_FPLN_AUTO

/* Take X-Plane's own autopilot out of the loop while this plugin runs (override_autopilot = 1 and the
 * servos / autothrottle forced off if anything turns them on). 0 = only force servos/autothrottle off. */
#define AFS_OVERRIDE_XP_AUTOPILOT 1

/* ------------------------------------------------------------------------------------------------ */
/* Datarefs read (X(name, enum id))                                                                   */
/* ------------------------------------------------------------------------------------------------ */
#define AFS_READ_DATAREFS(X) \
    X("sim/cockpit2/gauges/indicators/airspeed_kts_pilot",            DR_IAS)        /* [XP] kt */ \
    X("sim/cockpit2/gauges/indicators/mach_pilot",                    DR_MACH)       /* [XP] */ \
    X("sim/flightmodel/position/true_airspeed",                       DR_TAS)        /* [XP] m/s */ \
    X("sim/cockpit2/gauges/indicators/altitude_ft_pilot",             DR_ALT)        /* [XP] ft, pilot baro */ \
    X("sim/cockpit2/gauges/indicators/radio_altimeter_height_ft_pilot", DR_RA)       /* [XP] ft */ \
    X("sim/flightmodel/position/true_theta",                          DR_PITCH)      /* [XP] deg, against the true vertical */ \
    X("sim/flightmodel/position/true_phi",                            DR_ROLL)       /* [XP] deg, against the true vertical */ \
    X("sim/flightmodel/position/psi",                                 DR_PSI_OGL)    /* [XP] deg, OpenGL frame */ \
    X("sim/flightmodel/position/true_psi",                            DR_TRUE_PSI)   /* [XP] deg true */ \
    X("sim/flightmodel/position/mag_psi",                             DR_MAG_PSI)    /* [XP] deg magnetic */ \
    X("sim/flightmodel/position/local_vx",                            DR_VX)         /* [XP] m/s east */ \
    X("sim/flightmodel/position/local_vy",                            DR_VY)         /* [XP] m/s up */ \
    X("sim/flightmodel/position/local_vz",                            DR_VZ)         /* [XP] m/s south */ \
    X("sim/flightmodel/position/local_x",                             DR_LX)         /* [XP] m, for the true vertical */ \
    X("sim/flightmodel/position/local_z",                             DR_LZ)         /* [XP] m */ \
    X("sim/flightmodel/position/local_ax",                            DR_AX)         /* [XP] m/s2 east (inertial speed rate) */ \
    X("sim/flightmodel/position/local_ay",                            DR_AY)         /* [XP] m/s2 up */ \
    X("sim/flightmodel/position/local_az",                            DR_AZ)         /* [XP] m/s2 south */ \
    X("sim/flightmodel/position/latitude",                            DR_LAT)        /* [XP] double */ \
    X("sim/flightmodel/position/longitude",                           DR_LON)        /* [XP] double */ \
    X("sim/flightmodel/position/elevation",                           DR_ELEV)       /* [XP] m MSL (geometric) */ \
    X("sim/flightmodel2/misc/AoA_angle_degrees",                      DR_AOA)        /* [XP] deg */ \
    X("sim/flightmodel/forces/g_nrml",                                DR_NZ)         /* [XP] g */ \
    X("sim/flightmodel/position/P",                                   DR_P)          /* [XP] deg/s */ \
    X("sim/flightmodel/position/Q",                                   DR_Q)          /* [XP] deg/s */ \
    X("sim/flightmodel/position/R",                                   DR_R)          /* [XP] deg/s */ \
    X("sim/flightmodel/failures/onground_any",                        DR_ON_GROUND)  /* [XP] */ \
    X("sim/flightmodel/weight/m_total",                               DR_MASS)       /* [XP] kg */ \
    X("sim/cockpit2/controls/flap_handle_request_ratio",              DR_FLAP_HANDLE) /* [XP] 0..1 */ \
    X("sim/cockpit2/controls/gear_handle_down",                       DR_GEAR_DOWN)  /* [XP] */ \
    X("sim/flightmodel/engine/ENGN_N1_",                              DR_N1)         /* [XP] float[16] % */ \
    X("sim/flightmodel/engine/ENGN_running",                          DR_ENG_RUNNING) /* [XP] int[16] */ \
    X("sim/flightmodel/engine/ENGN_thro_use",                         DR_THRO_USE)   /* [XP] float[16], read+write */ \
    X("sim/cockpit2/engine/actuators/throttle_ratio",                 DR_THRO_HANDLE) /* [XP] float[16] fallback lever */ \
    X("sim/cockpit2/radios/actuators/nav1_frequency_hz",              DR_NAV1_FREQ)  /* [XP] 10 kHz units */ \
    X("sim/cockpit2/radios/indicators/nav1_hdef_dots_pilot",          DR_NAV1_HDEF)  /* [XP] dots */ \
    X("sim/cockpit2/radios/indicators/nav1_vdef_dots_pilot",          DR_NAV1_VDEF)  /* [XP] dots */ \
    X("sim/cockpit2/radios/indicators/nav1_display_horizontal",       DR_NAV1_HVALID) /* [XP] */ \
    X("sim/cockpit2/radios/indicators/nav1_display_vertical",         DR_NAV1_VVALID) /* [XP] */ \
    X("sim/joystick/joystick_axis_assignments",                       DR_JOY_ASSIGN) /* [XP] int[500]: 1 pitch, 2 roll, 3 yaw (physical axes) */ \
    X("sim/joystick/joystick_axis_values",                            DR_JOY_VALUES) /* [XP] float[500] raw deflection */ \
    X("sim/joystick/joystick_axis_minimum",                           DR_JOY_MIN)    /* [XP] float[500] calibration */ \
    X("sim/joystick/joystick_axis_maximum",                           DR_JOY_MAX)    /* [XP] float[500] calibration */ \
    X("sim/time/paused",                                              DR_PAUSED)     /* [XP] */ \
    X("sim/time/is_in_replay",                                        DR_REPLAY)     /* [XP] */ \
    X("sim/time/sim_speed_actual",                                    DR_SIM_SPEED)  /* [XP] */ \
    X("sim/cockpit2/autopilot/servos_on",                             DR_XP_SERVOS)  /* [XP] */ \
    X("sim/cockpit2/autopilot/servos2_on",                            DR_XP_SERVOS2) /* [XP] */ \
    X("sim/cockpit2/autopilot/autothrottle_on",                       DR_XP_ATHR)    /* [XP] */ \
    X("sim/cockpit2/electrical/bus_volts",                            DR_BUS_VOLTS)  /* [XP] float[6] (power) */ \
    X("sim/cockpit2/switches/avionics_power_on",                      DR_AVIONICS_ON) /* [XP] (power) */ \
    X("a380x/xp12/elec/network_active",                               DR_ELEC_ON)    /* [A380] the A380's electrical network runs */ \
    X("a380x/xp12/elec/bus/dc_ess_inflt_powered",                     DR_BUS_AP1)    /* [A380] FMGC side 1: PRIM 1 */ \
    X("a380x/xp12/elec/bus/dc2_powered",                              DR_BUS_AP2)    /* [A380] FMGC side 2: PRIM 2, dead on the RAT */ \
    X("sim/aircraft/engine/acf_num_engines",                          DR_NUM_ENG)    /* [XP] */ \
    X("a380x/xp12/thrust/tla_1",                                      DR_TLA1)       /* [A380] deg: IDLE 0, CL 25, FLX/MCT 35, TOGA 45, REV < 0 */ \
    X("a380x/xp12/thrust/tla_2",                                      DR_TLA2)       /* [A380] */ \
    X("a380x/xp12/thrust/tla_3",                                      DR_TLA3)       /* [A380] */ \
    X("a380x/xp12/thrust/tla_4",                                      DR_TLA4)       /* [A380] */ \
    X("a380x/xp12/thrust/engine_command_1",                           DR_ECMD1)      /* [A380] FADEC throttle for the lever (A/THR ceiling) */ \
    X("a380x/xp12/thrust/engine_command_2",                           DR_ECMD2)      /* [A380] */ \
    X("a380x/xp12/thrust/engine_command_3",                           DR_ECMD3)      /* [A380] */ \
    X("a380x/xp12/thrust/engine_command_4",                           DR_ECMD4)      /* [A380] */ \
    X("sim/flightmodel/position/beta",                                DR_BETA)       /* [XP] deg, + nose right of the path */ \
    X("sim/flightmodel2/gear/on_ground",                              DR_GEAR_WOW)   /* [XP] int[10], 0 = nose gear */ \
    X("sim/time/total_flight_time_sec",                               DR_FLIGHT_TIME) /* [XP] simulated time */ \
    X(A380X_AFS_LAW_DATAREF,                                          DR_LAW_READY)  /* [A380] its flight law takes the AP orders */

/* Datarefs written. */
#define AFS_W_OVERRIDE_PITCH    "sim/operation/override/override_joystick_pitch"    /* [XP] */
#define AFS_W_OVERRIDE_ROLL     "sim/operation/override/override_joystick_roll"     /* [XP] */
#define AFS_W_OVERRIDE_HEADING  "sim/operation/override/override_joystick_heading"  /* [XP] */
#define AFS_W_OVERRIDE_ALL      "sim/operation/override/override_joystick"          /* [XP] read: another add-on */
#define AFS_W_OVERRIDE_THROTTLE "sim/operation/override/override_throttles"         /* [XP] */
#define AFS_W_OVERRIDE_AP       "sim/operation/override/override_autopilot"         /* [XP] */
#define AFS_W_YOKE_PITCH        "sim/joystick/yoke_pitch_ratio"                     /* [XP] the virtual sidestick */
#define AFS_W_YOKE_ROLL         "sim/joystick/yoke_roll_ratio"                      /* [XP] */
#define AFS_W_YOKE_HEADING      "sim/joystick/yoke_heading_ratio"                   /* [XP] the pedals (roll-out) */
/* X-Plane's mode numbers, writable under override_autopilot: what the mode lights of autopilot panels are made from. */
#define AFS_W_XP_HEADING_MODE   "sim/cockpit2/autopilot/heading_mode"               /* [XP] 0 none, 1 heading, 2 NAV */
#define AFS_W_XP_ALTITUDE_MODE  "sim/cockpit2/autopilot/altitude_mode"              /* [XP] 3 none, 4 V/S, 5 level change, 6 ALT, 8 G/S */

/* Commands: X(name, AfsFcuEvent, amount). The FCU of A380XAvionics [A380]; this plugin adds a "before"
 * handler that never consumes them (A380XAvionics still animates the knobs). */
#define AFS_FCU_COMMANDS(X) \
    X("a380x/xp12/fcu/speed_up",            AFS_EV_SPD_ROTATE,  1)  X("a380x/xp12/fcu/speed_down",          AFS_EV_SPD_ROTATE, -1) \
    X("a380x/xp12/fcu/speed_push",          AFS_EV_SPD_PUSH,    0)  X("a380x/xp12/fcu/speed_pull",          AFS_EV_SPD_PULL,    0) \
    X("a380x/xp12/fcu/heading_up",          AFS_EV_HDG_ROTATE,  1)  X("a380x/xp12/fcu/heading_down",        AFS_EV_HDG_ROTATE, -1) \
    X("a380x/xp12/fcu/heading_push",        AFS_EV_HDG_PUSH,    0)  X("a380x/xp12/fcu/heading_pull",        AFS_EV_HDG_PULL,    0) \
    X("a380x/xp12/fcu/altitude_up",         AFS_EV_ALT_ROTATE,  1)  X("a380x/xp12/fcu/altitude_down",       AFS_EV_ALT_ROTATE, -1) \
    X("a380x/xp12/fcu/altitude_push",       AFS_EV_ALT_PUSH,    0)  X("a380x/xp12/fcu/altitude_pull",       AFS_EV_ALT_PULL,    0) \
    X("a380x/xp12/fcu/vertical_speed_up",   AFS_EV_VS_ROTATE,   1)  X("a380x/xp12/fcu/vertical_speed_down", AFS_EV_VS_ROTATE,  -1) \
    X("a380x/xp12/fcu/vertical_speed_push", AFS_EV_VS_PUSH,     0)  X("a380x/xp12/fcu/vertical_speed_pull", AFS_EV_VS_PULL,     0) \
    X("a380x/xp12/fcu/altitude_step_toggle",AFS_EV_ALT_STEP,    0)  X("a380x/xp12/fcu/ap1_toggle",          AFS_EV_AP1,         0) \
    X("a380x/xp12/fcu/ap2_toggle",          AFS_EV_AP2,         0)  X("a380x/xp12/fcu/fd_toggle",           AFS_EV_FD,          0) \
    X("a380x/xp12/fcu/athr_toggle",         AFS_EV_ATHR,        0)  X("a380x/xp12/fcu/speed_mach_toggle",   AFS_EV_SPD_MACH,    0) \
    X("a380x/xp12/fcu/trk_fpa_toggle",      AFS_EV_TRK_FPA,     0)  X("a380x/xp12/fcu/altitude_hold",       AFS_EV_ALT_HOLD,    0) \
    X("a380x/xp12/fcu/loc_toggle",          AFS_EV_LOC,         0)  X("a380x/xp12/fcu/approach_toggle",     AFS_EV_APPR,        0) \
    X("a380x/xp12/fcu/ap_disconnect",       AFS_EV_AP_INSTINCTIVE, 0) X("a380x/xp12/fcu/athr_disconnect",   AFS_EV_ATHR_INSTINCTIVE, 0)

/* X-Plane autopilot commands taken over (consumed) while this plugin runs: X(name, event, amount). */
#define AFS_XP_COMMANDS(X) \
    X("sim/autopilot/servos_off_any",        AFS_EV_AP_INSTINCTIVE,   0) /* [XP] the usual joystick AP-disconnect binding */ \
    X("sim/autopilot/servos_toggle",         AFS_EV_AP_BUTTON,        0) /* [XP] a panel's one AP button */ \
    X("sim/autopilot/autothrottle_off",      AFS_EV_ATHR_INSTINCTIVE, 0) /* [XP] the usual A/T-disconnect binding */ \
    X("sim/autopilot/autothrottle_hard_off", AFS_EV_ATHR_INSTINCTIVE, 0) /* [XP] */ \
    X("sim/autopilot/autothrottle_toggle",   AFS_EV_ATHR,             0) /* [XP] */ \
    X("sim/autopilot/autothrottle_on",       AFS_EV_ATHR_ON,          0) /* [XP] a switch: never off */ \
    X("sim/autopilot/autothrottle_arm",      AFS_EV_ATHR_ON,          0) /* [XP] the same: panels send both together */ \
    X("sim/autopilot/autothrottle_n1epr",    AFS_EV_ATHR_ON,          0) /* [XP] */ \
    X("sim/autopilot/fdir_toggle",           AFS_EV_FD,               0) /* [XP] */

#define AFS_XP_CMD_SERVOS_OFF   "sim/autopilot/servos_off_any"          /* [XP] used to switch X-Plane's AP off */
#define AFS_XP_CMD_ATHR_OFF     "sim/autopilot/autothrottle_hard_off"   /* [XP] */

/* ------------------------------------------------------------------------------------------------ */
/* Thrust-lever detents of this A380X (a380x_thrust.h, TLA degrees) [A380]                           */
/* ------------------------------------------------------------------------------------------------ */
#define AFS_TLA_IDLE   0.0
#define AFS_TLA_CL    25.0
#define AFS_TLA_FLX   35.0      /* FLX/MCT */
#define AFS_TLA_TOGA  45.0
#define AFS_TLA_TOL    0.6      /* detent tolerance */

/* ------------------------------------------------------------------------------------------------ */
/* Gains and limits: G(name, default, min, max, unit and meaning). Every one is a writable dataref     */
/* a380x/afs/gain/<name> and a line of gains.ini. TODO-marked values are not in the ATA 22 manual.   */
/* ------------------------------------------------------------------------------------------------ */
#define AFS_GAINS(G) \
    /* --- virtual sidestick: how the flight-control law reads the stick (A380XAvionics C law values) --- */ \
    G(law_nz_aft,        1.5,   0.3,  3.0, "g of load-factor increment at full aft stick (C law: 2.5 g - 1 g)") \
    G(law_nz_fwd,        2.0,   0.3,  3.0, "g of load-factor decrement at full forward stick (C law: 1 g - (-1 g))") \
    G(law_deadband,      0.03,  0.0,  0.2, "stick deadband of the law (C law 3 %)") \
    G(law_cubic,         0.5,   0.0,  1.0, "cubic share of the law's stick shaping (C law 0.5)") \
    G(law_roll_rate,    15.0,   5.0, 30.0, "deg/s roll rate at full lateral stick (normal law 15)") \
    /* --- pitch inner loop (flight-path angle) --- */ \
    G(fpa_k,             0.34,  0.05, 2.0, "1/s: flight-path rate commanded per deg of FPA error") \
    G(fpa_ki,            0.04,  0.0,  0.5, "1/s: integral of FPA error (trim bias of the flight law)") \
    G(fpa_int_max,       0.03,  0.0,  0.2, "g: authority of that integral") \
    G(nz_max,            0.07,  0.02, 0.4, "g: AP load-factor increment limit, normal modes (TODO: not in manual)") \
    G(nz_rate,           0.035, 0.005,0.5, "g/s: how fast the AP lets the load factor build up, normal modes (TODO)") \
    G(nz_max_climb,      0.10,  0.02, 0.4, "g: limit while the elevator holds the speed: CLB, OP CLB, DES, OP DES (TODO)") \
    G(nz_rate_climb,     0.055, 0.005,0.5, "g/s: the same (TODO)") \
    G(nz_max_approach,   0.10,  0.03, 0.4, "g: limit on the glide slope (TODO)") \
    G(nz_rate_approach,  0.06,  0.01, 0.5, "g/s: the same on the glide slope (TODO)") \
    G(nz_max_capture,    0.20,  0.03, 0.5, "g: limit in SRS and go-around (TODO)") \
    G(nz_rate_capture,   0.12,  0.02, 0.6, "g/s: the same in SRS and go-around (TODO)") \
    /* --- vertical outer loops --- */ \
    G(alt_k,             0.07,  0.01, 0.5, "1/s: ALT hold, vertical speed per ft of altitude error") \
    G(alt_cap_g,         0.04,  0.01, 0.2, "g: ALT* capture vertical acceleration (starts the capture)") \
    G(alt_cap_k,         0.10,  0.02, 0.5, "1/s: ALT* final exponential gain") \
    G(spd_kv,            0.10,  0.02, 0.5, "1/s: speed on elevator, acceleration target per kt of speed error") \
    G(spd_acc_max,       1.5,   0.3,  4.0, "kt/s: speed on elevator, acceleration target limit") \
    G(accel_tau,         0.8,   0.1,  3.0, "s: filter of the measured speed rate") \
    G(spd_cf_tau,        5.0,   0.5, 20.0, "s: complementary filter IAS / inertial acceleration (gust rejection of the speed loops)") \
    G(srs_pitch_max,    18.0,  10.0, 25.0, "deg: SRS pitch attitude limit (TODO)") \
    G(srs_vs_min,      120.0,   0.0, 600.0,"fpm: SRS minimum vertical speed (TODO)") \
    G(srs_speed_add,    10.0,   0.0, 25.0, "kt: SRS target above V2, all engines (TODO)") \
    G(gs_k,              0.10,  0.02, 0.6, "1/s: G/S, vertical speed correction per ft of beam deviation") \
    G(gs_corr_max,     500.0, 100.0,1500.0,"fpm: G/S correction limit") \
    G(flare_height,     75.0,  20.0,110.0, "ft RA: highest FLARE engagement; it engages where the exponential flare meets the sink rate (TODO)") \
    G(flare_min_height, 30.0,  10.0, 60.0, "ft RA: lowest FLARE engagement (TODO)") \
    G(flare_tau,         4.2,   2.0, 10.0, "s: flare exponential time constant") \
    G(flare_vs_td,     110.0,  30.0, 300.0,"fpm: flare touchdown sink rate target") \
    G(flare_lead,        0.9,   0.0,  2.0, "s: the flare starts this much before the exponential: the aircraft has to pitch up first (TODO)") \
    G(flare_k,           1.5,   0.1,  2.5, "1/s: flight-path rate per deg of FPA error in the flare (TODO)") \
    G(flare_ki,          0.28,  0.0,  1.0, "1/s2: integral of the same (ground effect, loss of speed) (TODO)") \
    G(flare_int_max,     0.12,  0.0,  0.3, "g: authority of that integral (TODO)") \
    G(flare_ra_vs_max, 250.0,   0.0, 800.0,"fpm: how much the radio altimeter may correct the sink rate (sloping runway) (TODO)") \
    G(flare_nz_max,      0.25,  0.05, 0.5, "g: load-factor increment limit in the flare (TODO)") \
    G(flare_nz_rate,     0.40,  0.02, 1.0, "g/s: how fast it builds up (TODO)") \
    G(retard_height,    30.0,   5.0, 60.0, "ft RA: RETARD (A/THR to idle) in autoland (TODO)") \
    G(des_fpa,           2.8,   1.5,  4.0, "deg: managed descent path gradient behind each constraint (TODO)") \
    G(des_path_k,        0.06,  0.01, 0.3, "1/s: DES path tracking, vertical speed per ft of path error") \
    G(des_dev_on,      500.0, 100.0,2000.0,"ft: DES above/below-path sub-mode entry") \
    G(des_dev_off,     150.0,  50.0,1000.0,"ft: DES back on path") \
    G(des_vs_below,  -1000.0,-3000.0,-300.0,"fpm: DES below path / early descent vertical speed") \
    G(des_spd_margin,   10.0,   0.0, 20.0, "kt: DES speed margin around the managed target") \
    /* --- roll / lateral --- */ \
    G(bank_k,            0.6,   0.1,  2.0, "1/s: roll rate per deg of bank error (virtual sidestick)") \
    G(roll_rate_max,     3.0,   1.0, 10.0, "deg/s: AP roll rate limit (TODO)") \
    G(roll_acc_max,      1.2,   0.3, 10.0, "deg/s2: how fast the AP lets the roll rate build up (TODO)") \
    G(roll_rate_appr,    4.0,   1.0, 10.0, "deg/s: the same on the localizer (TODO)") \
    G(roll_acc_appr,     2.5,   0.3, 10.0, "deg/s2: the same on the localizer (TODO)") \
    G(bank_max,         25.0,  10.0, 35.0, "deg: AP bank limit in HDG/TRK/NAV (TODO)") \
    G(bank_max_cruise,  17.0,   8.0, 35.0, "deg: the same at high altitude, blended in between FL200 and FL280 (TODO)") \
    G(bank_turn,        25.0,  10.0, 30.0, "deg: nominal bank of managed turns (turn anticipation radius)") \
    G(trk_tau,           7.0,   2.0, 20.0, "s: heading / track error time constant") \
    G(xtk_tlook,        20.0,   5.0, 60.0, "s: NAV cross-track look-ahead time (capture/track law)") \
    G(xtk_icpt_max,     45.0,  15.0, 90.0, "deg: NAV/LOC maximum intercept angle") \
    G(loc_tlook,        14.0,   4.0, 40.0, "s: LOC look-ahead time") \
    G(land_tlook,        8.0,   3.0, 40.0, "s: the same close to the ground (blended in below 1200 ft)") \
    G(land_trk_tau,      3.4,   1.5, 20.0, "s: track error time constant close to the ground") \
    G(align_height,     35.0,   5.0, 80.0, "ft RA: ALIGN, the nose is turned onto the runway course (TODO)") \
    G(align_bank,        0.55,  0.0,  2.0, "deg of bank into the wind per deg of sideslip in ALIGN (TODO)") \
    G(align_beta_max,    8.0,   0.0, 15.0, "deg: largest sideslip in ALIGN; the rest of the drift stays (TODO)") \
    G(rollout_k_hdg,     0.20,  0.0,  0.5, "pedal per deg of heading error, ALIGN / ROLL OUT (TODO)") \
    G(rollout_k_dev,     0.006, 0.0,  0.05,"pedal per m of runway-centreline deviation, virtual pedals only (TODO)") \
    G(rollout_k_r,       0.30,  0.0,  0.6, "pedal per deg/s of yaw rate, ROLL OUT damping (TODO)") \
    G(rollout_ki,        0.05,  0.0,  0.3, "pedal per deg per s: ROLL OUT integral, holds a steady crosswind (TODO)") \
    G(rollout_tlook,     3.5,   1.0, 15.0, "s: ROLL OUT look-ahead time back to the centreline (TODO)") \
    G(align_ki,          0.04,  0.0,  0.3, "pedal per deg per s: ALIGN integral, virtual pedals only (TODO)") \
    /* --- A/THR --- */ \
    G(athr_kv,           0.10,  0.02, 0.6, "1/s: A/THR acceleration target per kt of speed error") \
    G(athr_acc_max,      1.0,   0.2,  3.0, "kt/s: A/THR acceleration / deceleration target limit") \
    G(athr_wc,           0.35,  0.05, 1.0, "rad/s: A/THR thrust-loop crossover (scheduled by thrust/mass)") \
    G(athr_rate,         0.12,  0.02, 0.5, "throttle ratio per s: A/THR rate limit") \
    G(athr_mode_rate,    0.033,  0.01, 0.5, "throttle ratio per s: move to the fixed thrust of THR CLB / MCT / IDLE (TODO)") \
    G(athr_t0_kn,     1240.0, 400.0,2000.0,"kN: total static maximum thrust used to schedule the A/THR gain") \
    G(athr_lapse,        0.75,  0.3,  1.2, "thrust lapse exponent on density ratio (gain schedule)") \
    G(athr_accel_tau,    0.7,   0.1,  3.0, "s: A/THR filter of the measured speed rate") \
    /* --- engagement, disconnection, protections --- */ \
    G(takeover_stick,    0.20,  0.05, 0.45,"sidestick deflection off centre (calibrated 0..1 axis, both centres) that disconnects the AP (TODO; A380XAvionics value)") \
    G(takeover_pedal,    0.20,  0.05, 0.45,"pedal deflection off centre that disconnects the AP (TODO)") \
    G(aoa_wind_tau,      2.5,   0.2, 10.0, "s: how slowly the wind enters the AoA of alpha floor and AP disconnection (TODO)") \
    G(afloor_aoa_clean, 11.8,   5.0, 16.0, "deg AoA: alpha floor, clean (TODO: A380 value not in manual)") \
    G(afloor_aoa_flaps, 12.6,   6.0, 18.0, "deg AoA: alpha floor, slats/flaps out (TODO)") \
    G(vmo_kt,          340.0, 250.0, 400.0,"kt: VMO when the FM gives no VMAX") \
    G(mmo,               0.89,  0.6,  0.95,"MMO") \
    G(ap_off_overspeed,  6.0,   0.0, 30.0, "kt above VMO: high-speed protection disconnects the AP (TODO)")

#endif
