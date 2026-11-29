/* SPDX-License-Identifier: GPL-3.0-or-later
 * Simulator-independent ADIRS controls, availability and alignment model.
 * NAV alignment 8 minutes (A380); the other timings follow the pinned FlyByWire
 * reference model (adirs.rs). Not a complete maintenance or electrical simulation.
 */
#ifndef A380X_ADIRS_H
#define A380X_ADIRS_H
#ifdef __cplusplus
extern "C" {
#endif

enum { A380X_ADIRS_UNITS = 3, A380X_ADIRS_SIDES = 2 };
typedef enum {
    A380X_ADIRS_OFF = 0, A380X_ADIRS_NAV = 1, A380X_ADIRS_ATT = 2
} A380XAdirsMode;

typedef struct {
    int adr_powered, ir_powered, on_battery;
    int adr_fault, ir_fault;
    int adr_sensor_valid, attitude_sensor_valid;
    int heading_sensor_valid, navigation_sensor_valid;
    double heading_deg; /* Raw magnetic gyro heading, never crew-entered. */
} A380XAdirsUnitInputs;

typedef struct {
    A380XAdirsUnitInputs unit[A380X_ADIRS_UNITS];
    int on_ground, paused;
    double ground_speed_knots, latitude_deg;
    /* Positive overrides support test/installation configuration. Defaults:
     * NAV 8 minutes (A380); latitude above 82 cannot align. Attitude
     * initialisation 28 seconds (NAV and ATT); ADR initialisation 18 seconds. */
    double nav_alignment_seconds, att_alignment_seconds, adr_init_seconds;
} A380XAdirsInputs;

/* FBW adirs.rs timings (InertialReference / AirDataReference / overhead panel). */
#define A380X_ADIRS_ADR_INIT_S 18.0            /* AirDataReference::INITIALISATION_DURATION */
#define A380X_ADIRS_ON_BAT_DELAY_S 10.5        /* DURATION_AFTER_WHICH_ON_BAT_ILLUMINATES */
#define A380X_ADIRS_ON_BAT_LIT_S 5.5           /* ON_BAT_ILLUMINATION_DURATION */
#define A380X_ADIRS_HEADING_BEFORE_END_S 120.0 /* NAV heading valid in the last 2 minutes */
#define A380X_ADIRS_QUICK_REALIGN_WINDOW_S 5.0 /* QUICK_REALIGN_AVAILABLE_TIME */
#define A380X_ADIRS_QUICK_REALIGN_S 180.0      /* QUICK_REALIGN_ALIGN_TIME */
#define A380X_ADIRS_NAV_ALIGN_S 480.0          /* A380 full NAV alignment: 8 minutes */
#define A380X_ADIRS_MAX_ALIGN_GS_KT 0.5        /* faster than this on the ground = excess motion */
#define A380X_ADIRS_MAX_ALIGN_LAT_DEG 82.0     /* FBW MAX_LATITUDE_FOR_ALIGNMENT */

/* Why an instant (flyPad quick) alignment can or cannot be done now. */
typedef enum {
    A380X_ADIRS_QUICK_OK = 0,       /* at least one powered IR in NAV still aligning */
    A380X_ADIRS_QUICK_MOVING = 1,   /* on the ground, ground speed above 0.5 kt */
    A380X_ADIRS_QUICK_AIRBORNE = 2,
    A380X_ADIRS_QUICK_LATITUDE = 3, /* above 82 degrees */
    A380X_ADIRS_QUICK_NO_NAV = 4,   /* no IR selector in NAV */
    A380X_ADIRS_QUICK_NO_POWER = 5, /* IRs in NAV, none powered / healthy / unlocked */
    A380X_ADIRS_QUICK_ALIGNED = 6   /* every usable IR in NAV is already aligned */
} A380XAdirsQuickAlign;

typedef struct {
    int mode, ir_off, adr_off;
    int ir_pressed, adr_pressed;
    double knob_ratio, ir_press_ratio, adr_press_ratio; /* All 0..1. */
    int nav_locked; /* Cleared only by a new-flight init, never by landing. */
    int adr_valid, attitude_valid, heading_valid, nav_valid;
    int ir_fault_lit, adr_fault_lit, ir_off_lit, adr_off_lit;
    int aligned, att_ready, aligning;
    double alignment_elapsed, alignment_remaining, alignment_progress;
    double on_batt_test_remaining;
    int att_heading_entered, att_heading_required, att_heading_reminder;
    double heading_deg, heading_age_seconds;
    double previous_raw_heading_deg;
    int previous_raw_heading_valid, previous_ir_running;
    /* Time the IR / ADR has been running (powered, selector not OFF): ADR initialisation and
     * the ON BAT self-test window. att_init_s: time in the current NAV/ATT mode (attitude
     * erection restarts on a mode change). Quick re-alignment window after an aligned unit
     * left NAV. */
    double ir_run_s, adr_run_s, att_init_s, quick_realign_remaining;
    int attitude_initialised, adr_initialised;
    /* FBW EXCESS_MOTION_ERROR: the aircraft moved while this IR was aligning in NAV, so the
     * alignment restarted. Held until the IR is aligned or leaves NAV (ECAM NAV IR NOT ALIGNED,
     * MFD POSITION/IRS "EXCESS MOTION"). */
    int excess_motion;
} A380XAdirsUnitState;

typedef struct {
    A380XAdirsUnitState unit[A380X_ADIRS_UNITS];
    int adr_source[A380X_ADIRS_SIDES], ir_source[A380X_ADIRS_SIDES];
    int on_batt;
} A380XAdirsState;

/* hot_start seeds all three NAV units aligned for an engine-running load.
 * A normal cold init selects OFF, with both independent pushbuttons enabled. */
void a380x_adirs_init(A380XAdirsState *, const A380XAdirsInputs *, int hot_start);
void a380x_adirs_update(A380XAdirsState *, const A380XAdirsInputs *, double dt);
int a380x_adirs_set_mode(A380XAdirsState *, const A380XAdirsInputs *, int unit, int mode);
void a380x_adirs_toggle_ir(A380XAdirsState *, int unit);
void a380x_adirs_toggle_adr(A380XAdirsState *, int unit);
void a380x_adirs_set_pressed(A380XAdirsState *, int unit, int is_ir, int pressed);
/* side: captain=0/FO=1; source switches select own side or unit 3 only. */
int a380x_adirs_set_source(A380XAdirsState *, int side, int is_ir, int use_third);
/* Crew magnetic heading is accepted only in a powered, healthy ATT unit. */
int a380x_adirs_enter_heading(A380XAdirsState *, const A380XAdirsInputs *, int unit, double heading);
/* Explicit simulator convenience (flyPad quick align); cannot clear airborne NAV lockout and,
 * like a real alignment, needs the aircraft stopped on the ground. Returns the units aligned. */
int a380x_adirs_align_now(A380XAdirsState *, const A380XAdirsInputs *);
/* A380XAdirsQuickAlign: whether a380x_adirs_align_now would align anything now, and why not. */
int a380x_adirs_quick_align_check(const A380XAdirsState *, const A380XAdirsInputs *);

#ifdef __cplusplus
}
#endif
#endif
