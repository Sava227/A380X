/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "a380x_adirs.h"
#include <math.h>
#include <string.h>

static int valid_unit(int n) { return n >= 0 && n < A380X_ADIRS_UNITS; }
static double bounded(double x, double lo, double hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}
static double heading(double x) {
    x = fmod(x, 360.0);
    return x < 0.0 ? x + 360.0 : x;
}
static double heading_delta(double a, double b) {
    double d = heading(a) - heading(b);
    return d > 180.0 ? d - 360.0 : (d < -180.0 ? d + 360.0 : d);
}
static double nav_duration(const A380XAdirsInputs *i) {
    if (isfinite(i->nav_alignment_seconds) && i->nav_alignment_seconds > 0.0)
        return bounded(i->nav_alignment_seconds, .01, 86400.0);
    return A380X_ADIRS_NAV_ALIGN_S;
}
static double att_duration(const A380XAdirsInputs *i) {
    if (isfinite(i->att_alignment_seconds) && i->att_alignment_seconds > 0.0)
        return bounded(i->att_alignment_seconds, .01, 86400.0);
    return 28.0;
}
static double adr_duration(const A380XAdirsInputs *i) {
    if (isfinite(i->adr_init_seconds) && i->adr_init_seconds > 0.0)
        return bounded(i->adr_init_seconds, .01, 86400.0);
    return A380X_ADIRS_ADR_INIT_S;
}
static int moving(const A380XAdirsInputs *i) {
    return !i->on_ground || !isfinite(i->ground_speed_knots) ||
        fabs(i->ground_speed_knots) > A380X_ADIRS_MAX_ALIGN_GS_KT;
}
static int latitude_ok(const A380XAdirsInputs *i) {
    return isfinite(i->latitude_deg) && fabs(i->latitude_deg) <= A380X_ADIRS_MAX_ALIGN_LAT_DEG;
}
static int stationary(const A380XAdirsInputs *i) { return !moving(i) && latitude_ok(i); }
static void reset_alignment(A380XAdirsUnitState *u) {
    u->aligned = u->att_ready = u->aligning = 0;
    u->alignment_elapsed = u->alignment_remaining = u->alignment_progress = 0.0;
    u->att_heading_entered = u->att_heading_required = u->att_heading_reminder = 0;
    u->heading_age_seconds = 0.0;
    u->previous_raw_heading_valid = 0;
}

void a380x_adirs_init(A380XAdirsState *s, const A380XAdirsInputs *i, int hot_start) {
    if (!s) return;
    memset(s, 0, sizeof(*s));
    s->adr_source[1] = s->ir_source[1] = 1;
    for (int n = 0; n < A380X_ADIRS_UNITS; ++n) {
        A380XAdirsUnitState *u = &s->unit[n];
        u->mode = hot_start ? A380X_ADIRS_NAV : A380X_ADIRS_OFF;
        u->knob_ratio = hot_start ? .5 : 0.0;
        if (hot_start) {
            u->aligned = u->att_ready = 1;
            u->alignment_progress = 1.0;
            u->alignment_elapsed = i ? nav_duration(i) : A380X_ADIRS_NAV_ALIGN_S;
            u->previous_ir_running = i && i->unit[n].ir_powered && !i->unit[n].ir_fault;
            u->ir_run_s = u->adr_run_s = u->att_init_s = 3600.0;   /* past every initialisation / ON BAT window */
        }
    }
    if (i) a380x_adirs_update(s, i, 0.0);
}

void a380x_adirs_update(A380XAdirsState *s, const A380XAdirsInputs *i, double dt) {
    if (!s || !i) return;
    if (!isfinite(dt) || dt < 0.0 || i->paused) dt = 0.0;
    dt = bounded(dt, 0.0, 86400.0);
    double anim = 1.0 - exp(-18.0 * dt);
    s->on_batt = 0;
    for (int n = 0; n < A380X_ADIRS_UNITS; ++n) {
        A380XAdirsUnitState *u = &s->unit[n];
        const A380XAdirsUnitInputs *v = &i->unit[n];
        int switched_on = u->mode != A380X_ADIRS_OFF;
        int ir_running = switched_on && v->ir_powered && !v->ir_fault;
        int adr_running = switched_on && v->adr_powered && !v->adr_fault;
        int raw_heading_valid = v->heading_sensor_valid && isfinite(v->heading_deg);
        u->knob_ratio += (.5 * u->mode - u->knob_ratio) * anim;
        u->ir_press_ratio += ((u->ir_pressed ? 1.0 : 0.0) - u->ir_press_ratio) * anim;
        u->adr_press_ratio += ((u->adr_pressed ? 1.0 : 0.0) - u->adr_press_ratio) * anim;
        u->ir_fault_lit = switched_on && v->ir_powered && v->ir_fault;
        u->adr_fault_lit = switched_on && v->adr_powered && v->adr_fault;
        u->ir_off_lit = v->ir_powered && u->ir_off;
        u->adr_off_lit = v->adr_powered && u->adr_off;
        /* FBW AirDataReference: ADR outputs after an 18 s initialisation. It restarts when the
         * unit loses power or is selected OFF; a cleared ADR fault does not restart it (FBW). */
        u->adr_run_s = switched_on && v->adr_powered ? fmin(86400.0, u->adr_run_s + dt) : 0.0;
        u->adr_initialised = adr_running && u->adr_run_s >= adr_duration(i);
        u->adr_valid = u->adr_initialised && !u->adr_off && v->adr_sensor_valid;
        u->attitude_valid = u->heading_valid = u->nav_valid = 0;
        u->quick_realign_remaining = fmax(0.0, u->quick_realign_remaining - dt);

        if (!ir_running) {
            reset_alignment(u);
            u->excess_motion = 0;
            u->ir_run_s = u->att_init_s = 0.0;
            u->attitude_initialised = 0;
            u->on_batt_test_remaining = 0.0;
        } else {
            /* FBW InertialReference: attitude after a 28 s initialisation in NAV or ATT; ON BAT
             * lit from 10.5 s to 16 s after the unit starts. A NAV <-> ATT change restarts the
             * attitude erection (real ATT procedure: keep level 30 s; FBW keeps its timer). */
            u->ir_run_s = fmin(86400.0, u->ir_run_s + dt);
            u->att_init_s = fmin(86400.0, u->att_init_s + dt);
            u->attitude_initialised = u->att_init_s >= att_duration(i);
            u->on_batt_test_remaining =
                u->ir_run_s >= A380X_ADIRS_ON_BAT_DELAY_S &&
                u->ir_run_s < A380X_ADIRS_ON_BAT_DELAY_S + A380X_ADIRS_ON_BAT_LIT_S
                ? A380X_ADIRS_ON_BAT_DELAY_S + A380X_ADIRS_ON_BAT_LIT_S - u->ir_run_s : 0.0;
            double duration = u->mode == A380X_ADIRS_NAV ? nav_duration(i) : att_duration(i);
            if (u->mode == A380X_ADIRS_NAV) {
                /* Only unfinished alignment restarts with movement; taxi and
                 * takeoff must not invalidate a previously aligned unit. */
                if (!u->aligned && (!stationary(i) || u->nav_locked))
                    u->alignment_elapsed = 0.0;
                /* FBW: movement during the alignment restarts it and flags EXCESS MOTION until the
                 * unit is aligned (or leaves NAV). */
                if (!u->aligned && !u->nav_locked && moving(i)) u->excess_motion = 1;
                if (!u->aligned && stationary(i) && !u->nav_locked) {
                    u->alignment_elapsed = fmin(duration, u->alignment_elapsed + dt);
                    u->aligned = u->alignment_elapsed >= duration;
                }
                if (u->aligned) { u->alignment_elapsed = duration; u->excess_motion = 0; }
                u->att_ready = u->aligned || u->attitude_initialised;
                /* Still "in align" while taxiing (FBW: the alignment keeps restarting), but only
                 * on the ground below 82 degrees. */
                u->aligning = !u->aligned && !u->nav_locked && i->on_ground && latitude_ok(i);
                /* FBW: attitude once initialised (28 s), magnetic heading in the last two
                 * minutes of the alignment, navigation data only when fully aligned. */
                u->attitude_valid = !u->ir_off && u->att_ready && !u->nav_locked &&
                    v->attitude_sensor_valid;
                u->heading_valid = !u->ir_off && !u->nav_locked && raw_heading_valid &&
                    (u->aligned || (u->aligning &&
                        duration - u->alignment_elapsed < A380X_ADIRS_HEADING_BEFORE_END_S));
                u->nav_valid = !u->ir_off && u->aligned && !u->nav_locked &&
                    raw_heading_valid && v->navigation_sensor_valid;
                if (raw_heading_valid) u->heading_deg = heading(v->heading_deg);
                u->att_heading_required = u->att_heading_reminder = 0;
            } else if (u->mode == A380X_ADIRS_ATT) {
                u->excess_motion = 0;
                u->alignment_elapsed = fmin(duration, u->att_init_s);
                u->att_ready = u->attitude_initialised;
                u->aligning = !u->att_ready;
                if (u->att_heading_entered) {
                    if (raw_heading_valid && u->previous_raw_heading_valid && dt > 0.0)
                        u->heading_deg = heading(u->heading_deg +
                            heading_delta(v->heading_deg, u->previous_raw_heading_deg));
                    u->heading_age_seconds = fmin(86400.0, u->heading_age_seconds + dt);
                }
                u->att_heading_required = !u->att_heading_entered;
                u->att_heading_reminder = u->att_heading_entered && u->heading_age_seconds >= 600.0;
                u->attitude_valid = !u->ir_off && u->att_ready && v->attitude_sensor_valid;
                u->heading_valid = !u->ir_off && u->att_ready && u->att_heading_entered && raw_heading_valid;
                if (dt > 0.0 || !u->previous_raw_heading_valid) {
                    if (raw_heading_valid) u->previous_raw_heading_deg = heading(v->heading_deg);
                    u->previous_raw_heading_valid = raw_heading_valid;
                }
            }
            u->alignment_progress = bounded(u->alignment_elapsed / duration, 0.0, 1.0);
            u->alignment_remaining = fmax(0.0, duration - u->alignment_elapsed);
        }
        u->previous_ir_running = ir_running;
        if ((ir_running && u->on_batt_test_remaining > 0.0) ||
            (v->on_battery && (ir_running || (adr_running && !u->adr_off)))) s->on_batt = 1;
    }
}

int a380x_adirs_set_mode(A380XAdirsState *s, const A380XAdirsInputs *i, int n, int mode) {
    if (!s || !i || !valid_unit(n) || mode < A380X_ADIRS_OFF || mode > A380X_ADIRS_ATT) return 0;
    A380XAdirsUnitState *u = &s->unit[n];
    if (u->mode == mode) return 1;
    if (u->mode == A380X_ADIRS_NAV && mode != A380X_ADIRS_NAV) {
        if (!i->on_ground) u->nav_locked = 1;
        else if (u->aligned) u->quick_realign_remaining = A380X_ADIRS_QUICK_REALIGN_WINDOW_S;
    }
    u->mode = mode;
    reset_alignment(u);
    u->excess_motion = 0;
    u->att_init_s = 0.0;
    /* FBW quick re-alignment: an aligned unit taken out of NAV and back within 5 s
     * re-aligns in 3 minutes (at most the full alignment time). */
    if (mode == A380X_ADIRS_NAV && u->quick_realign_remaining > 0.0) {
        u->alignment_elapsed = fmax(0.0, nav_duration(i) - A380X_ADIRS_QUICK_REALIGN_S);
        u->quick_realign_remaining = 0.0;
    }
    a380x_adirs_update(s, i, 0.0);
    return 1;
}

void a380x_adirs_toggle_ir(A380XAdirsState *s, int n) {
    if (!s || !valid_unit(n)) return;
    s->unit[n].ir_off = !s->unit[n].ir_off;
    if (s->unit[n].ir_off)
        s->unit[n].attitude_valid = s->unit[n].heading_valid = s->unit[n].nav_valid = 0;
}
void a380x_adirs_toggle_adr(A380XAdirsState *s, int n) {
    if (!s || !valid_unit(n)) return;
    s->unit[n].adr_off = !s->unit[n].adr_off;
    if (s->unit[n].adr_off) s->unit[n].adr_valid = 0;
}
void a380x_adirs_set_pressed(A380XAdirsState *s, int n, int is_ir, int pressed) {
    if (!s || !valid_unit(n)) return;
    if (is_ir) s->unit[n].ir_pressed = !!pressed;
    else s->unit[n].adr_pressed = !!pressed;
}
int a380x_adirs_set_source(A380XAdirsState *s, int side, int is_ir, int use_third) {
    if (!s || side < 0 || side >= A380X_ADIRS_SIDES) return 0;
    if (is_ir) s->ir_source[side] = use_third ? 2 : side;
    else s->adr_source[side] = use_third ? 2 : side;
    return 1;
}
int a380x_adirs_enter_heading(A380XAdirsState *s, const A380XAdirsInputs *i, int n, double h) {
    if (!s || !i || !valid_unit(n) || !isfinite(h) || h < 0.0 || h > 360.0) return 0;
    A380XAdirsUnitState *u = &s->unit[n];
    const A380XAdirsUnitInputs *v = &i->unit[n];
    if (u->mode != A380X_ADIRS_ATT || !v->ir_powered || v->ir_fault || u->ir_off ||
        !v->heading_sensor_valid || !isfinite(v->heading_deg)) return 0;
    u->att_heading_entered = 1;
    u->heading_deg = heading(h);
    u->heading_age_seconds = 0.0;
    u->previous_raw_heading_deg = heading(v->heading_deg);
    u->previous_raw_heading_valid = 1;
    a380x_adirs_update(s, i, 0.0);
    return 1;
}
static int quick_alignable(const A380XAdirsUnitState *u, const A380XAdirsUnitInputs *v) {
    return u->mode == A380X_ADIRS_NAV && !u->nav_locked && v->ir_powered && !v->ir_fault;
}
int a380x_adirs_quick_align_check(const A380XAdirsState *s, const A380XAdirsInputs *i) {
    int nav = 0, usable = 0, pending = 0;
    if (!s || !i) return A380X_ADIRS_QUICK_NO_NAV;
    for (int n = 0; n < A380X_ADIRS_UNITS; ++n) {
        const A380XAdirsUnitState *u = &s->unit[n];
        if (u->mode != A380X_ADIRS_NAV) continue;
        ++nav;
        if (!quick_alignable(u, &i->unit[n])) continue;
        ++usable;
        if (!u->aligned) ++pending;
    }
    if (!i->on_ground) return A380X_ADIRS_QUICK_AIRBORNE;
    if (moving(i)) return A380X_ADIRS_QUICK_MOVING;
    if (!latitude_ok(i)) return A380X_ADIRS_QUICK_LATITUDE;
    if (!nav) return A380X_ADIRS_QUICK_NO_NAV;
    if (!usable) return A380X_ADIRS_QUICK_NO_POWER;
    return pending ? A380X_ADIRS_QUICK_OK : A380X_ADIRS_QUICK_ALIGNED;
}
int a380x_adirs_align_now(A380XAdirsState *s, const A380XAdirsInputs *i) {
    if (!s || !i || !stationary(i)) return 0;
    int count = 0;
    for (int n = 0; n < A380X_ADIRS_UNITS; ++n) {
        A380XAdirsUnitState *u = &s->unit[n];
        if (!quick_alignable(u, &i->unit[n])) continue;
        u->alignment_elapsed = nav_duration(i);
        u->aligned = u->att_ready = 1;
        u->excess_motion = 0;
        u->att_init_s = fmax(u->att_init_s, att_duration(i));
        u->adr_run_s = fmax(u->adr_run_s, adr_duration(i));
        ++count;
    }
    a380x_adirs_update(s, i, 0.0);
    return count;
}
