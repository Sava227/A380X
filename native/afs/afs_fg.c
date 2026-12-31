/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS flight guidance (FG): FCU, AP / FD / A-THR engagement, mode logic, protections, FMA.
 *
 * References: A380 TTM T1&T2 ATA 22 Auto Flight (L1W06161, April 2006), printed page numbers.
 *   p.4   FCU = short-term interface; the AFS acts through the flight-control system and the FADECs;
 *         the sidesticks and thrust levers do not move.
 *   p.10  FE: alpha floor detection -> FG -> A/THR TOGA thrust on all engines; characteristic speeds.
 *   p.12  FG = AP, FD, A/THR; "A/THR does not manage a throttle displacement but a thrust value".
 *   p.14  AP: engageable 5 s after lift-off with the FCU pb; one AP at a time, two only in approach and
 *         go-around; disengaged by the instinctive pb, a sidestick / pedal movement, the FCU pb, or
 *         automatically (failure, protection e.g. overspeed). FD: engaged at power-up, orders shown from
 *         takeoff; FCU pb. A/THR: speed / Mach or thrust; idle in autoland flare; alpha floor TOGA.
 *   p.15  A/THR: engaged in TO/GA or with the FCU pb; engaged-not-active = thrust by the levers; active
 *         follows the target; disengaged by the instinctive pbs, the FCU pb, all levers at idle, both
 *         inner levers in reverse, failure. Landing capability shown in approach.
 *   p.22  Takeoff: levers TOGA or FLX/MCT -> A/THR engaged not active, FD symbols; thrust reduction
 *         altitude -> levers to CL, A/THR active; RETARD before touchdown, levers idle -> A/THR off;
 *         AP 5 s after lift-off, last selected = last engaged; APPR pb allows the second AP, both stay
 *         engaged in roll-out; pilots disengage at low speed; selected (FCU, knob pulled) vs managed
 *         (FM, knob pushed).
 *   p.23  The speed is held by the AP/FD pitch or by the A/THR; the reference speed is always limited by
 *         the FE characteristic speeds.
 * Behaviour the manual does not describe is marked TODO with the choice made (Airbus-consistent). */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "afs_core.h"

#define TOL AFS_TLA_TOL

/* ---------------------------------------------------------------------------------------------- */
/* Log (Log.txt through the plugin; never a popup)                                                 */
/* ---------------------------------------------------------------------------------------------- */
static void lg(AfsState *a, const char *fmt, ...)
{
    va_list ap;
    if (a->log_count >= AFS_LOG_MAX) { a->log_dropped++; return; }
    va_start(ap, fmt);
    vsnprintf(a->log[a->log_count], sizeof(a->log[0]), fmt, ap);
    va_end(ap);
    a->log_count++;
}

int afs_take_log(AfsState *a, char out[][160], int max)
{
    int n = a->log_count < max ? a->log_count : max, i;
    if (n <= 0) return 0;
    for (i = 0; i < n; ++i) memcpy(out[i], a->log[i], sizeof(a->log[0]));
    if (n < a->log_count) memmove(a->log[0], a->log[n], (size_t)(a->log_count - n) * sizeof(a->log[0]));
    a->log_count -= n;
    return n;
}

/* A sentence for the pilot (afs_core.h, AFS_NOTE_*), and the same line in the log. What dropped out goes before the refusals
 * that still wait, and takes the place of the last of them when there is no other. */
static void tell(AfsState *a, AfsNote id, const char *fmt, ...)
{
    char text[AFS_NOTE_LEN];
    int lost = id == AFS_NOTE_LOST, at = lost ? a->note_lost : a->note_count, i;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    lg(a, "%s", text);
    if (at >= AFS_NOTE_MAX || (!lost && a->wall < a->note_next[id])) return;
    if (!lost) a->note_next[id] = a->wall + AFS_NOTE_HOLD;
    if (a->note_count < AFS_NOTE_MAX) ++a->note_count;
    for (i = a->note_count - 1; i > at; --i) memcpy(a->note[i], a->note[i - 1], AFS_NOTE_LEN);
    memcpy(a->note[at], text, sizeof(text));
    a->note_lost += lost;
}

int afs_take_note(AfsState *a, char out[AFS_NOTE_LEN])
{
    if (a->note_count <= 0) return 0;
    memcpy(out, a->note[0], AFS_NOTE_LEN);
    memmove(a->note[0], a->note[1], (size_t)--a->note_count * AFS_NOTE_LEN);
    if (a->note_lost > 0) --a->note_lost;
    return 1;
}

const char *afs_lat_name(AfsLat m)
{
    static const char *n[] = { "-", "RWY", "RWY TRK", "NAV", "HDG", "TRACK", "LOC*", "LOC", "ROLL OUT", "GA TRK" };
    return (unsigned)m < sizeof(n) / sizeof(n[0]) ? n[m] : "?";
}

const char *afs_vert_name(AfsVert m)
{
    static const char *n[] = { "-", "SRS", "SRS GA", "CLB", "OP CLB", "DES", "OP DES", "ALT*", "ALT", "V/S",
                               "FPA", "G/S*", "G/S", "FLARE", "ROLL OUT" };
    return (unsigned)m < sizeof(n) / sizeof(n[0]) ? n[m] : "?";
}

const char *afs_thr_name(AfsThr m)
{
    static const char *n[] = { "-", "SPEED", "THR CLB", "THR IDLE", "THR MCT", "RETARD", "A.FLOOR", "TOGA LK", "THR LK" };
    return (unsigned)m < sizeof(n) / sizeof(n[0]) ? n[m] : "?";
}

/* ---------------------------------------------------------------------------------------------- */
/* Helpers                                                                                          */
/* ---------------------------------------------------------------------------------------------- */
static int neng(const AfsSensors *s) { return s->n_eng >= 1 && s->n_eng <= 4 ? s->n_eng : 4; }

static double tla_max(const AfsSensors *s)
{
    double m = -1e9;
    int i;
    for (i = 0; i < neng(s); ++i) m = fmax(m, s->tla[i]);
    return m;
}

static double tla_min(const AfsSensors *s)
{
    double m = 1e9;
    int i;
    for (i = 0; i < neng(s); ++i) m = fmin(m, s->tla[i]);
    return m;
}

static int all_idle(const AfsSensors *s) { return tla_max(s) <= AFS_TLA_IDLE + TOL; }

static int inner_reverse(const AfsSensors *s)
{
    int n = neng(s);
    if (n >= 4) return s->tla[1] < AFS_TLA_IDLE - TOL && s->tla[2] < AFS_TLA_IDLE - TOL;
    if (n >= 2) return s->tla[0] < AFS_TLA_IDLE - TOL && s->tla[1] < AFS_TLA_IDLE - TOL;
    return s->tla[0] < AFS_TLA_IDLE - TOL;
}

static int running(const AfsSensors *s)
{
    int i, r = 0;
    for (i = 0; i < neng(s); ++i) r += s->eng_running[i] ? 1 : 0;
    return r;
}

static int engine_out(const AfsSensors *s, const AfsPlan *p)
{
    int r = running(s);
    return (!s->on_ground && r > 0 && r < neng(s)) || (p->fm_valid && p->engine_out);
}

static double cur_trk(const AfsSensors *s) { return (s->gs > 40.0 && !s->on_ground) ? s->trk_true : s->hdg_true; }
static double to_mag(double t, const AfsSensors *s) { return afs_wrap360(t - s->magvar); }
static double to_true(double m, const AfsSensors *s) { return afs_wrap360(m + s->magvar); }
static double rnd(double v, double step) { return floor(v / step + 0.5) * step; }
static double rnd_hdg(double v) { double h = afs_wrap360(rnd(v, 1.0)); return h < 0.5 ? 360.0 : h; }
static int is_ap(const AfsState *a) { return a->ap1 || a->ap2; }

static double mach_to_ias(const AfsSensors *s, double m)
{
    if (s->mach > 0.15 && s->ias > 50.0) return m * s->ias / s->mach;
    return m * 661.5;
}

static double ias_to_mach(const AfsSensors *s, double v)
{
    if (s->mach > 0.15 && s->ias > 50.0) return v * s->mach / s->ias;
    return v / 661.5;
}

static void set_lat(AfsState *a, AfsLat m, const char *why)
{
    if (a->lat == m) return;
    lg(a, "lateral %s -> %s (%s)", afs_lat_name(a->lat), afs_lat_name(m), why);
    a->lat = m;
}

static void set_vert(AfsState *a, AfsVert m, const char *why)
{
    if (a->vert == m) return;
    lg(a, "vertical %s -> %s (%s)", afs_vert_name(a->vert), afs_vert_name(m), why);
    a->vert = m;
    if (m != AFS_VERT_ALT && m != AFS_VERT_ALT_CPT) { a->alt_cst = 0; a->alt_crz = 0; a->alt_target_is_cst = 0; }
    if (m == AFS_VERT_DES) { a->des_sub = 0; a->des_thr_speed = 0; a->des_idle_t = 0.0; }
}

static void reversion(AfsState *a, const char *what)
{
    a->mode_reversion = 1;
    a->mode_reversion_t = 10.0;   /* TODO: FMA box / flash duration not in the manual */
    lg(a, "mode reversion: %s", what);
}

/* Basic modes (TODO: manual silent - the Airbus HDG-V/S or TRK-FPA with the present values). */
static void basic_lateral(AfsState *a, const AfsSensors *s, const char *why)
{
    if (a->trk_fpa) { a->sel_hdg = rnd_hdg(to_mag(cur_trk(s), s)); set_lat(a, AFS_LAT_TRK, why); }
    else            { a->sel_hdg = rnd_hdg(to_mag(s->hdg_true, s)); set_lat(a, AFS_LAT_HDG, why); }
    a->hdg_dashes = 0;
    a->hdg_preview_t = 0.0;
}

static void basic_vertical(AfsState *a, const AfsSensors *s, const char *why)
{
    if (a->trk_fpa) { a->sel_fpa = afs_clamp(rnd(s->fpa, 0.1), -9.9, 9.9); set_vert(a, AFS_VERT_FPA, why); }
    else            { a->sel_vs = afs_clamp(rnd(s->vs, 100.0), -6000.0, 6000.0); set_vert(a, AFS_VERT_VS, why); }
    a->vs_dashes = 0;
    a->vs_preview_t = 0.0;
}

static void clear_modes(AfsState *a, const char *why)
{
    if (a->lat != AFS_LAT_NONE || a->vert != AFS_VERT_NONE) lg(a, "AP/FD modes cleared (%s)", why);
    a->lat = AFS_LAT_NONE;
    a->vert = AFS_VERT_NONE;
    a->nav_armed = a->loc_armed = a->gs_armed = a->clb_armed = a->des_armed = 0;
    a->land = a->flare = a->align = a->retard = 0;
    a->alt_cst = a->alt_crz = 0;
    a->appr_pb = a->loc_pb = 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* Engagement                                                                                       */
/* ---------------------------------------------------------------------------------------------- */
static const char *ap_name(int which) { return which == 3 ? "AP1 and AP2" : which == 2 ? "AP2" : "AP1"; }

/* The engaged ones of these APs (bit 0 AP1, bit 1 AP2) off; returns them. */
static int ap_off(AfsState *a, int which)
{
    int was = which & ((a->ap1 ? 1 : 0) | (a->ap2 ? 2 : 0));
    if (was & 1) a->ap1 = 0;
    if (was & 2) a->ap2 = 0;
    return was;
}

/* Off by the pilot's order or as a normal change: nothing to explain. */
static void ap_disengage(AfsState *a, int which, const char *why)
{
    which = ap_off(a, which);
    if (which) lg(a, "%s disengaged (%s)", ap_name(which), why);
}

/* "AP1 not engaged: ..." and "AP1 disconnected: ..." */
static void tell_ap(AfsState *a, AfsNote id, int which, const char *what, const char *fmt, va_list ap)
{
    char why[AFS_NOTE_LEN];
    vsnprintf(why, sizeof(why), fmt, ap);
    tell(a, id, "%s %s: %s", ap_name(which), what, why);
}

/* Off by itself: the AP OFF warning, and the pilot is told why. An AP that leaves the other one flying warns nobody. */
static void ap_drop(AfsState *a, int which, const char *fmt, ...)
{
    va_list ap;
    which = ap_off(a, which);
    if (!which) return;
    if (!is_ap(a)) { a->ap_disc_warn = 1; a->ap_disc_warn_t = 0.0; }
    va_start(ap, fmt);
    tell_ap(a, AFS_NOTE_LOST, which, "disconnected", fmt, ap);
    va_end(ap);
}

static double off_centre(double deflection) { return fabs(deflection) * 200.0; }     /* % of the travel */
static double stick_off_centre(const AfsSensors *s) { return off_centre(fmax(fabs(s->joy_pitch), fabs(s->joy_roll))); }
/* What disconnects an AP in flight also refuses it (manual p.14). */
static int stick_moved(const AfsState *a, const AfsSensors *s) { return s->joy_valid && fmax(fabs(s->joy_pitch), fabs(s->joy_roll)) > a->g.takeover_stick; }
static int pedals_moved(const AfsState *a, const AfsSensors *s) { return s->joy_valid && !s->on_ground && fabs(s->joy_yaw) > a->g.takeover_pedal; }
static int too_fast(const AfsState *a, const AfsSensors *s) { return a->vmo_ias > 0 && s->ias > a->vmo_ias + a->g.ap_off_overspeed; }
static int near_stall(const AfsState *a, const AfsSensors *s) { return a->law.aoa > (s->flap_handle > 0.05 ? a->g.afloor_aoa_flaps : a->g.afloor_aoa_clean) + 1.0; }

static int dual_ap_allowed(const AfsState *a)
{
    /* manual p.14 / p.22: two APs only in approach (APPR pb) and go-around; both stay in roll-out */
    return (a->appr_pb && (a->loc_armed || a->gs_armed || a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC)) ||
           a->land || a->lat == AFS_LAT_ROLLOUT || a->vert == AFS_VERT_GS_CPT || a->vert == AFS_VERT_GS ||
           a->vert == AFS_VERT_FLARE || a->vert == AFS_VERT_SRS_GA || a->lat == AFS_LAT_GA_TRK;
}

static int ap_refuse(AfsState *a, AfsNote id, int which, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    tell_ap(a, which == 2 ? id + AFS_NOTE_COUNT : id, which, "not engaged", fmt, ap);
    va_end(ap);
    return 0;
}

static int ap_engage_ok(AfsState *a, const AfsSensors *s, int which)
{
    if (s->ap_dark[which - 1])
        return ap_refuse(a, AFS_NOTE_AP_SIDE, which, "its side has no electrical power. Use %s.", ap_name(3 - which));
    if (s->controls_taken)
        return ap_refuse(a, AFS_NOTE_AP_HELD, which, "another add-on holds the flight controls. Switch that add-on off, then press AP%d again.", which);
    if (s->on_ground)      /* manual p.14 */
        return ap_refuse(a, AFS_NOTE_AP_GROUND, which, "the aircraft is on the ground. The autopilot is available 5 seconds after lift-off.");
    if (s->law_present && !s->law_ready)
        return ap_refuse(a, AFS_NOTE_AP_LAW, which, "the flight controls are not in normal law. Set the ADIRS to NAV, let them align, and switch off add-ons that fly the aircraft.");
    if (a->airborne_t < 5.0)
        return ap_refuse(a, AFS_NOTE_AP_EARLY, which, "it is available 5 seconds after lift-off. Press it again in a moment.");
    /* TODO: the attitude / stick limits for engagement are not in the manual */
    if (fabs(s->roll) > 45.0)
        return ap_refuse(a, AFS_NOTE_AP_BANK, which, "the bank angle is %.0f degrees, the limit is 45. Level the wings, then press AP%d again.", fabs(s->roll), which);
    if (s->pitch > 25.0 || s->pitch < -13.0)
        return ap_refuse(a, AFS_NOTE_AP_PITCH, which, "the pitch is %.0f degrees %s, the limit is %d. Bring the nose to the horizon, then press AP%d again.",
                         fabs(s->pitch), s->pitch > 0 ? "up" : "down", s->pitch > 0 ? 25 : 13, which);
    if (stick_moved(a, s))
        return ap_refuse(a, AFS_NOTE_AP_STICK, which, "the sidestick is %.0f %% off centre. Let it go and press AP%d again. If you do not touch it, calibrate it in X-Plane's settings.",
                         stick_off_centre(s), which);
    if (pedals_moved(a, s))
        return ap_refuse(a, AFS_NOTE_AP_PEDALS, which, "the rudder pedals are %.0f %% off centre. Let them go and press AP%d again. If you do not touch them, calibrate them in X-Plane's settings.",
                         off_centre(s->joy_yaw), which);
    if (too_fast(a, s))
        return ap_refuse(a, AFS_NOTE_AP_SPEED, which, "the speed is %.0f kt above the maximum. Slow down, then press AP%d again.", s->ias - a->vmo_ias, which);
    if (near_stall(a, s))
        return ap_refuse(a, AFS_NOTE_AP_STALL, which, "the aircraft is close to the stall, angle of attack %.0f degrees. Lower the nose and add thrust.", a->law.aoa);
    return 1;
}

static void ap_engage(AfsState *a, const AfsSensors *s, int which)
{
    int other = which == 1 ? a->ap2 : a->ap1;
    if (!ap_engage_ok(a, s, which)) return;
    if (other && !dual_ap_allowed(a)) ap_disengage(a, 3 - which, "last selected AP is the engaged AP (manual p.22)");
    if (which == 1) a->ap1 = 1; else a->ap2 = 1;
    a->ap_last = which;
    a->ap_disc_warn = 0;
    a->law.fpa_int = 0.0;
    lg(a, "AP%d engaged", which);
    if (a->lat == AFS_LAT_NONE) basic_lateral(a, s, "AP engaged without FD mode");
    if (a->vert == AFS_VERT_NONE) basic_vertical(a, s, "AP engaged without FD mode");
}

static void athr_engage(AfsState *a, const AfsSensors *s, const char *why)
{
    if (a->athr || running(s) == 0) return;
    if (a->athr_inhibit) { lg(a, "A/THR stays off: locked out (%s)", why); return; }
    a->athr = 1;
    a->thr_lk = 0;
    a->athr_disc_warn = 0;
    lg(a, "A/THR engaged (%s)", why);
}

/* The A/THR pb while the A/THR is off. */
static void athr_press(AfsState *a, const AfsSensors *s)
{
    if (running(s) == 0) {
        tell(a, AFS_NOTE_ATHR_ENGINES, "Autothrust not engaged: no engine is running.");
    } else if (a->athr_inhibit) {
        tell(a, AFS_NOTE_ATHR_LOCKED, "Autothrust not engaged: it is off for this flight, the disconnect button was held for 15 seconds. It is available again after the landing.");
    } else if (all_idle(s) && !a->afloor) {     /* manual p.15 */
        tell(a, AFS_NOTE_ATHR_IDLE, s->on_ground ? "Autothrust not engaged: the thrust levers are at IDLE. On the ground it arms by itself when you set take-off thrust."
                                                 : "Autothrust not engaged: the thrust levers are at IDLE. Move them to CL, then press A/THR again.");
    } else {
        athr_engage(a, s, "FCU A/THR pb");
        a->athr_press_t = 2.0;
    }
}

static void athr_disengage(AfsState *a, int lock, int warn, const char *why)
{
    int i;
    if (!a->athr) return;
    if (lock && a->athr_active && !a->afloor && !a->toga_lk) {
        /* TODO: THR LK (thrust frozen until a lever moves) is not in the manual; Airbus-family behaviour */
        a->thr_lk = 1;
        a->thr_lk_value = a->law.throttle;
    }
    a->athr = 0;
    a->athr_active = 0;
    a->afloor = 0;
    a->toga_lk = 0;
    a->retard = 0;
    for (i = 0; i < 4; ++i) a->thr_lk_tla[i] = NAN;
    if (warn) { a->athr_disc_warn = 1; a->athr_disc_warn_t = 0.0; }
    lg(a, "A/THR disengaged (%s)%s%s", why, a->thr_lk ? " - THR LK" : "", warn ? " - warning" : "");
}

/* What the flight plan does at the TO leg when NAV cannot go on. */
static const char *plan_stops(const AfsState *a, const AfsPlan *p)
{
    int i = a->ln.to_leg;
    if (!p->valid || p->count <= 0) return "is gone";
    return i >= 0 && i < p->count && afs_leg_is_disco(&p->leg[i]) ? "has a discontinuity here" : "ends here";
}

/* ---------------------------------------------------------------------------------------------- */
/* Init                                                                                             */
/* ---------------------------------------------------------------------------------------------- */
void afs_init(AfsState *a)
{
    memset(a, 0, sizeof(*a));
    afs_gains_default(&a->g);
    afs_lnav_reset(&a->lnav);
    afs_laws_reset(&a->law);
    a->out.sequence_to = -1;
    a->ln.sequence_to = -1;
    a->ln.to_leg = -1;
    a->ln.dtg_nm = NAN;
    a->vn.path_alt = NAN;
    a->ap_last = 1;
}

static void first_frame(AfsState *a, const AfsSensors *s)
{
    int i;
    a->initialized = 1;
    a->sel_spd = 250.0;
    a->sel_mach = 0.80;
    a->spd_managed = 1;
    a->sel_hdg = rnd_hdg(to_mag(s->hdg_true, s));
    a->hdg_dashes = 1;
    a->fcu_alt = 5000.0;          /* TODO: FCU power-up altitude not in the manual */
    a->alt_step_1000 = 1;
    a->vs_dashes = 1;
    a->fd = 1;                    /* manual p.14: FD engaged automatically at power-up */
    a->was_on_ground = s->on_ground;
    a->was_powered = s->powered;
    a->airborne_t = s->on_ground ? -1.0 : 1000.0;
    for (i = 0; i < 4; ++i) a->thr_lk_tla[i] = NAN;
    if (!s->on_ground) {          /* situation started in flight */
        a->takeoff = 1;
        a->thr_red_done = a->acc_done = 1;
        a->liftoff_alt = s->alt;
        a->fcu_alt = fmax(100.0, rnd(s->alt, 100.0));
        basic_lateral(a, s, "started in flight");
        basic_vertical(a, s, "started in flight");
    }
    lg(a, "initialized (%s)", s->on_ground ? "on ground" : "in flight");
}

/* ---------------------------------------------------------------------------------------------- */
/* FCU                                                                                              */
/* ---------------------------------------------------------------------------------------------- */
static double spd_target_now(const AfsState *a) { return a->speed_target > 0 ? a->speed_target : a->sel_spd; }

static int land_locked(const AfsState *a)
{
    /* TODO: in LAND (below 400 ft) only a go-around changes the modes (Airbus; the manual is silent) */
    return a->land || a->flare || a->lat == AFS_LAT_ROLLOUT;
}

/* An FCU button that has no effect now: the pilot is told, and the caller leaves the modes alone. */
static int locked(AfsState *a, const AfsSensors *s)
{
    if (!land_locked(a)) return 0;
    if (s->on_ground) tell(a, AFS_NOTE_ROLLOUT, "ROLL OUT is active: the FCU modes are locked. Press the autopilot disconnect button to take over.");
    else tell(a, AFS_NOTE_LAND, "LAND is active: the FCU modes are locked until the landing. To go around, set the thrust levers to TOGA.");
    return 1;
}

static int in_flight_only(AfsState *a, const AfsSensors *s, const char *what)
{
    if (locked(a, s)) return 0;
    if (!s->on_ground) return 1;
    tell(a, AFS_NOTE_GROUND, "%s only in flight. On the ground the FCU values can be set, the modes follow with take-off thrust.", what);
    return 0;
}

/* FD and AP are off: the next step clears the mode that was just asked for. */
static void nobody_flies(AfsState *a)
{
    if (!a->fd && !is_ap(a))
        tell(a, AFS_NOTE_ALL_OFF, "The flight directors and the autopilot are off, so this FCU button has no effect. Press FD or an AP button first.");
}

/* LOC or APPR was just armed: it waits for ever when nothing is received, or nobody flies. Then it stays armed for the FD or the
 * AP to come, and a second press would disarm it: not a button without effect. */
static void armed_for_ils(AfsState *a, const AfsSensors *s, const char *what)
{
    if (!a->fd && !is_ap(a))
        tell(a, AFS_NOTE_ALL_OFF, "The flight directors and the autopilot are off: %s is armed, but nobody flies it. Press FD or an AP button.", what);
    else if (!s->loc_valid)
        tell(a, AFS_NOTE_NO_LOC, "%s is armed, but no localizer is received yet. Check the ILS on the MFD. For an approach without ILS use NAV and V/S.", what);
}

/* A new FCU altitude (knob or typed). */
static void set_fcu_altitude(AfsState *a, const AfsSensors *s, double ft)
{
    double old = a->fcu_alt;
    a->fcu_alt = afs_clamp(ft, 100.0, 45000.0);
    if (a->vert == AFS_VERT_ALT_CPT && !a->alt_target_is_cst && fabs(a->fcu_alt - old) > 1.0) {
        /* TODO: an FCU altitude change during ALT* reverts to V/S (Airbus; manual silent) */
        basic_vertical(a, s, "FCU altitude changed during ALT*");
    }
}

static void leave_approach(AfsState *a, const AfsSensors *s, const char *why)
{
    int lat_appr = a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC;
    int vert_appr = a->vert == AFS_VERT_GS_CPT || a->vert == AFS_VERT_GS;
    a->loc_armed = a->gs_armed = 0;
    a->appr_pb = a->loc_pb = 0;
    if (lat_appr) basic_lateral(a, s, why);
    if (vert_appr) basic_vertical(a, s, why);
}

void afs_event(AfsState *a, const AfsSensors *s, const AfsPlan *p, AfsEventType ev, int amount)
{
    double v;
    if (!a->initialized) first_frame(a, s);
    if (!s->powered && ev != AFS_EV_AP_INSTINCTIVE && ev != AFS_EV_ATHR_INSTINCTIVE) {
        int turned = ev == AFS_EV_SPD_ROTATE || ev == AFS_EV_HDG_ROTATE || ev == AFS_EV_ALT_ROTATE || ev == AFS_EV_VS_ROTATE || ev >= AFS_EV_SPD_SET;
        if (!turned) tell(a, AFS_NOTE_POWER, "The FCU has no electrical power. Switch on external power, the APU generator or an engine generator.");
        return;
    }
    switch (ev) {
    /* ---- speed / Mach (manual p.22: pulled = selected, pushed = managed) ---- */
    case AFS_EV_SPD_ROTATE:
        if (a->spd_managed && a->spd_preview_t <= 0.0) {
            /* TODO: preview of the selected value while managed - 10 s (manual silent) */
            a->mach_mode = a->speed_target_mach;    /* the window shows the managed target: turn that one */
            if (a->mach_mode) a->sel_mach = rnd(a->mach_target, 0.01);
            else a->sel_spd = rnd(spd_target_now(a), 1.0);
        }
        if (a->mach_mode) a->sel_mach = afs_clamp(a->sel_mach + 0.01 * amount, 0.10, 0.99);
        else a->sel_spd = afs_clamp(a->sel_spd + amount, 100.0, 399.0);
        if (a->spd_managed) a->spd_preview_t = 10.0;
        break;
    case AFS_EV_SPD_SET:
    case AFS_EV_MACH_SET:
        a->mach_mode = ev == AFS_EV_MACH_SET;
        if (a->mach_mode) a->sel_mach = afs_clamp(rnd(amount * 0.001, 0.01), 0.10, 0.99);
        else a->sel_spd = afs_clamp(amount, 100.0, 399.0);
        if (a->spd_managed) a->spd_preview_t = 10.0;
        break;
    case AFS_EV_SPD_PULL:
        if (a->spd_managed) {
            if (a->spd_preview_t <= 0.0) {
                if (a->speed_target_mach) { a->mach_mode = 1; a->sel_mach = rnd(a->mach_target, 0.01); }
                else { a->mach_mode = 0; a->sel_spd = afs_clamp(rnd(spd_target_now(a), 1.0), 100.0, 399.0); }
            }
            a->spd_managed = 0;
            a->spd_preview_t = 0.0;
            lg(a, "speed selected %s", a->mach_mode ? "Mach" : "IAS");
        }
        break;
    case AFS_EV_SPD_PUSH:
        if (!(p->fm_valid && p->managed_valid)) {
            a->managed_unavail_t = 5.0;
            tell(a, AFS_NOTE_SPEED, "Managed speed is not available: the FMS has no speed target. Enter the flight plan and the performance data on the MFD, or pull the speed knob.");
            break;
        }
        a->spd_managed = 1;
        a->spd_preview_t = 0.0;
        lg(a, "speed managed");
        break;
    case AFS_EV_SPD_MACH:
        if (a->mach_mode) { a->sel_spd = afs_clamp(rnd(mach_to_ias(s, a->sel_mach), 1.0), 100.0, 399.0); a->mach_mode = 0; }
        else { a->sel_mach = afs_clamp(rnd(ias_to_mach(s, a->sel_spd), 0.01), 0.10, 0.99); a->mach_mode = 1; }
        break;
    /* ---- heading / track ---- */
    case AFS_EV_HDG_ROTATE:
        if (a->hdg_dashes && a->hdg_preview_t <= 0.0)
            a->sel_hdg = rnd_hdg(to_mag(a->trk_fpa ? cur_trk(s) : s->hdg_true, s));
        a->sel_hdg = rnd_hdg(a->sel_hdg + amount);
        if (a->hdg_dashes) a->hdg_preview_t = 10.0;   /* TODO: preview time */
        break;
    case AFS_EV_HDG_SET:
        a->sel_hdg = rnd_hdg(amount);
        if (a->hdg_dashes) a->hdg_preview_t = 10.0;
        break;
    case AFS_EV_HDG_PULL:
        if (locked(a, s)) break;
        if (a->hdg_dashes && a->hdg_preview_t <= 0.0) a->sel_hdg = rnd_hdg(to_mag(a->trk_fpa ? cur_trk(s) : s->hdg_true, s));
        a->hdg_dashes = 0;
        a->hdg_preview_t = 0.0;
        a->nav_armed = 0;
        if (s->on_ground) { lg(a, "heading preset %03.0f", a->sel_hdg); break; }   /* engaged at 30 ft */
        if (a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC) leave_approach(a, s, "HDG pulled");
        set_lat(a, a->trk_fpa ? AFS_LAT_TRK : AFS_LAT_HDG, "FCU knob pulled");
        nobody_flies(a);
        break;
    case AFS_EV_HDG_PUSH:
        if (locked(a, s)) break;
        if (a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC) {
            tell(a, AFS_NOTE_ON_LOC, "The localizer is captured: pushing the heading knob has no effect. Pull it to leave the localizer, then push it for NAV.");
            break;
        }
        if (!p->valid || p->count <= 0) {
            a->managed_unavail_t = 5.0;
            tell(a, AFS_NOTE_NAV, "NAV is not available: there is no flight plan. Enter one on the MFD, or pull the heading knob to fly a heading.");
            break;
        }
        a->hdg_dashes = 1;
        a->hdg_preview_t = 0.0;
        if (a->lat != AFS_LAT_NAV) {
            a->nav_armed = 1;
            lg(a, "NAV armed");
            if (!s->on_ground && a->ln.end_of_route && !a->ln.valid)
                tell(a, AFS_NOTE_NAV_STOPS, "NAV is armed but cannot start: the flight plan %s. Use DIR TO on the MFD.", plan_stops(a, p));
        }
        break;
    /* ---- altitude ---- */
    case AFS_EV_ALT_ROTATE:
        v = a->alt_step_1000 ? (amount > 0 ? floor(a->fcu_alt / 1000.0 + 1e-6) * 1000.0 + 1000.0 * amount
                                           : ceil(a->fcu_alt / 1000.0 - 1e-6) * 1000.0 + 1000.0 * amount)
                             : a->fcu_alt + 100.0 * amount;
        set_fcu_altitude(a, s, v);
        break;
    case AFS_EV_ALT_SET:
        set_fcu_altitude(a, s, rnd(amount, 100.0));
        break;
    case AFS_EV_ALT_STEP:
        a->alt_step_1000 = !a->alt_step_1000;
        break;
    case AFS_EV_ALT_PULL:
    case AFS_EV_ALT_PUSH: {
        int push = ev == AFS_EV_ALT_PUSH, climb = a->fcu_alt > s->alt;
        if (!in_flight_only(a, s, "The altitude knob engages climb and descent")) break;
        if (a->vert == AFS_VERT_GS_CPT || a->vert == AFS_VERT_GS) {
            if (push) {
                tell(a, AFS_NOTE_ON_GS, "The glide slope is captured: pushing the altitude knob has no effect. Pull it, or press APPR, to leave the approach.");
                break;
            }
            leave_approach(a, s, "ALT pulled");
        }
        if (fabs(a->fcu_alt - s->alt) <= 50.0) {
            tell(a, AFS_NOTE_ALTITUDE, "The FCU altitude is your present altitude of %.0f ft: no climb or descent. Turn the altitude knob first.", a->fcu_alt);
            break;
        }
        /* TODO: CLB / DES need NAV (Airbus); without NAV the push gives OP CLB / OP DES (manual silent) */
        if (push && a->lat == AFS_LAT_NAV) set_vert(a, climb ? AFS_VERT_CLB : AFS_VERT_DES, "FCU ALT pushed");
        else set_vert(a, climb ? AFS_VERT_OP_CLB : AFS_VERT_OP_DES, push ? "FCU ALT pushed" : "FCU ALT pulled");
        if (push && a->lat != AFS_LAT_NAV && (a->fd || is_ap(a)))
            tell(a, AFS_NOTE_MANAGED, "A managed %s needs NAV. The aircraft flies an open %s, without the altitude constraints.%s",
                 climb ? "climb" : "descent", climb ? "climb" : "descent",
                 a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC ? "" : a->nav_armed ? " NAV is only armed: push again when it is engaged." : " Push the heading knob for NAV.");
        nobody_flies(a);
        break;
    }
    case AFS_EV_ALT_HOLD:
        if (!in_flight_only(a, s, "ALT holds the altitude")) break;
        if (a->vert == AFS_VERT_GS_CPT || a->vert == AFS_VERT_GS) leave_approach(a, s, "ALT hold");
        a->alt_target = rnd(s->alt, 10.0);
        a->alt_target_is_cst = 0;
        set_vert(a, AFS_VERT_ALT, "ALT hold");
        nobody_flies(a);
        break;
    /* ---- V/S / FPA ---- */
    case AFS_EV_VS_ROTATE:
        if (a->vert != AFS_VERT_VS && a->vert != AFS_VERT_FPA && a->vs_preview_t <= 0.0) {
            if (a->trk_fpa) a->sel_fpa = afs_clamp(rnd(s->fpa, 0.1), -9.9, 9.9);
            else a->sel_vs = afs_clamp(rnd(s->vs, 100.0), -6000.0, 6000.0);
        }
        if (a->trk_fpa) a->sel_fpa = afs_clamp(a->sel_fpa + 0.1 * amount, -9.9, 9.9);
        else a->sel_vs = afs_clamp(a->sel_vs + 100.0 * amount, -6000.0, 6000.0);
        if (a->vert != AFS_VERT_VS && a->vert != AFS_VERT_FPA) a->vs_preview_t = 10.0;   /* TODO: preview time */
        break;
    case AFS_EV_VS_SET:
    case AFS_EV_FPA_SET:
        if (ev == AFS_EV_FPA_SET) a->sel_fpa = afs_clamp(rnd(amount * 0.01, 0.1), -9.9, 9.9);
        else a->sel_vs = afs_clamp(rnd(amount, 100.0), -6000.0, 6000.0);
        if (a->vert != AFS_VERT_VS && a->vert != AFS_VERT_FPA) a->vs_preview_t = 10.0;
        break;
    case AFS_EV_VS_PULL:
        if (!in_flight_only(a, s, "The V/S knob engages V/S")) break;
        if (a->vert == AFS_VERT_GS_CPT || a->vert == AFS_VERT_GS) leave_approach(a, s, "V/S pulled");
        if (a->vs_preview_t <= 0.0 && a->vert != AFS_VERT_VS && a->vert != AFS_VERT_FPA) {
            if (a->trk_fpa) a->sel_fpa = afs_clamp(rnd(s->fpa, 0.1), -9.9, 9.9);
            else a->sel_vs = afs_clamp(rnd(s->vs, 100.0), -6000.0, 6000.0);
        }
        a->vs_preview_t = 0.0;
        a->vs_dashes = 0;
        set_vert(a, a->trk_fpa ? AFS_VERT_FPA : AFS_VERT_VS, "FCU V/S pulled");
        nobody_flies(a);
        break;
    case AFS_EV_VS_PUSH:      /* TODO: push = level off (V/S 0) - Airbus; manual silent */
        if (!in_flight_only(a, s, "The V/S knob levels off")) break;
        if (a->vert == AFS_VERT_GS_CPT || a->vert == AFS_VERT_GS) leave_approach(a, s, "V/S pushed");
        a->sel_vs = 0.0;
        a->sel_fpa = 0.0;
        a->vs_preview_t = 0.0;
        a->vs_dashes = 0;
        set_vert(a, a->trk_fpa ? AFS_VERT_FPA : AFS_VERT_VS, "FCU V/S pushed (level off)");
        nobody_flies(a);
        break;
    case AFS_EV_TRK_FPA:
        a->trk_fpa = !a->trk_fpa;
        if (a->lat == AFS_LAT_HDG && a->trk_fpa) { a->sel_hdg = rnd_hdg(to_mag(cur_trk(s), s)); set_lat(a, AFS_LAT_TRK, "TRK-FPA"); }
        else if (a->lat == AFS_LAT_TRK && !a->trk_fpa) { a->sel_hdg = rnd_hdg(to_mag(s->hdg_true, s)); set_lat(a, AFS_LAT_HDG, "HDG-V/S"); }
        if (a->vert == AFS_VERT_VS && a->trk_fpa) { a->sel_fpa = afs_clamp(rnd(s->fpa, 0.1), -9.9, 9.9); set_vert(a, AFS_VERT_FPA, "TRK-FPA"); }
        else if (a->vert == AFS_VERT_FPA && !a->trk_fpa) { a->sel_vs = afs_clamp(rnd(s->vs, 100.0), -6000.0, 6000.0); set_vert(a, AFS_VERT_VS, "HDG-V/S"); }
        break;
    /* ---- approach ---- */
    case AFS_EV_LOC:
        if (!in_flight_only(a, s, "LOC can be armed")) break;
        if (a->loc_armed || a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC || a->appr_pb) {
            leave_approach(a, s, "LOC pb");
            lg(a, "LOC disarmed");
        } else {
            a->loc_armed = 1;
            a->loc_pb = 1;
            lg(a, "LOC armed");
            armed_for_ils(a, s, "LOC");
        }
        break;
    case AFS_EV_APPR:
        if (!in_flight_only(a, s, "APPR can be armed")) break;
        if (a->appr_pb) {
            leave_approach(a, s, "APPR pb");
            lg(a, "APPR disarmed");
            if (a->ap1 && a->ap2) ap_disengage(a, a->ap_last == 1 ? 2 : 1, "one AP outside approach (manual p.14)");
        } else {
            a->appr_pb = 1;
            a->loc_pb = 0;
            if (a->lat != AFS_LAT_LOC_CPT && a->lat != AFS_LAT_LOC) a->loc_armed = 1;
            a->gs_armed = 1;
            lg(a, "APPR: LOC and G/S armed");
            armed_for_ils(a, s, "APPR");
        }
        break;
    /* ---- engagement ---- */
    case AFS_EV_AP1:
    case AFS_EV_AP2: {
        int which = ev == AFS_EV_AP1 ? 1 : 2;
        if (which == 1 ? a->ap1 : a->ap2) ap_disengage(a, which, "FCU AP pb");
        else ap_engage(a, s, which);
        break;
    }
    case AFS_EV_AP_BUTTON:
        if (is_ap(a)) ap_disengage(a, 3, "AP button");
        else ap_engage(a, s, 1);
        break;
    case AFS_EV_FD:
        a->fd = !a->fd;
        lg(a, "FD %s", a->fd ? "on" : "off");
        if (a->fd && !s->on_ground) {
            if (a->lat == AFS_LAT_NONE) basic_lateral(a, s, "FD on");
            if (a->vert == AFS_VERT_NONE) basic_vertical(a, s, "FD on");
        }
        break;
    case AFS_EV_ATHR:
        if (a->athr) athr_disengage(a, 1, 0, "FCU A/THR pb");
        else athr_press(a, s);
        break;
    case AFS_EV_ATHR_ON:
        if (!a->athr) athr_press(a, s);
        break;
    case AFS_EV_AP_INSTINCTIVE:
        ap_disengage(a, 3, "instinctive disconnect pb");
        a->ap_disc_warn = 0;
        break;
    case AFS_EV_ATHR_INSTINCTIVE:
        if (a->athr) athr_disengage(a, 0, 0, "instinctive disconnect pb");
        if (a->thr_lk) { a->thr_lk = 0; lg(a, "THR LK cleared"); }
        a->athr_disc_warn = 0;
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Phases: takeoff, lift-off, thrust reduction / acceleration, go-around, touchdown                 */
/* ---------------------------------------------------------------------------------------------- */
static void takeoff_modes(AfsState *a, const AfsSensors *s, const AfsPlan *p)
{
    if (p->v2 > 0.0) set_vert(a, AFS_VERT_SRS, "takeoff thrust");     /* manual p.22: V1 / VR / V2 prepared */
    else tell(a, AFS_NOTE_LOST, "No SRS for this take-off: V1, VR and V2 are not entered on the MFD PERF page. The flight directors give no pitch order.");
    a->rwy_course = s->hdg_true;
    if (s->loc_valid && fabs(afs_wrap180(s->loc_course - s->hdg_true)) < 20.0) {
        set_lat(a, AFS_LAT_RWY, "takeoff thrust, localizer on the runway");
        a->rwy_course = s->loc_course;
    }
    a->nav_armed = a->hdg_dashes && p->valid && p->count > 0;
}

static void go_around_start(AfsState *a, const AfsSensors *s, const AfsPlan *p, int *force_leg)
{
    double vapp = p->vapp > 0 ? p->vapp : s->ias;
    lg(a, "go-around");
    a->go_around = 1;
    a->ga_alt = s->alt;
    a->thr_red_done = a->acc_done = 0;
    a->land = a->flare = a->align = a->retard = 0;
    a->loc_armed = a->gs_armed = 0;
    a->appr_pb = a->loc_pb = 0;
    a->ga_trk = cur_trk(s);
    /* TODO: SRS GA target = max(VAPP, IAS) within VLS .. VLS + 25 (Airbus; the manual is silent) */
    a->ga_spd = fmax(vapp, s->ias);
    if (a->vls > 0) a->ga_spd = afs_clamp(a->ga_spd, a->vls, a->vls + 25.0);
    set_vert(a, AFS_VERT_SRS_GA, "TOGA");
    set_lat(a, AFS_LAT_GA_TRK, "TOGA");
    a->hdg_dashes = 1;
    a->nav_armed = p->valid && p->first_missed >= 0;
    athr_engage(a, s, "go-around");
    if (p->valid && p->first_missed >= 0 && p->first_missed < p->count) *force_leg = p->first_missed;
}

void afs_landing_runway(AfsRunway *r, const AfsPlan *p, const AfsState *a)
{
    if (r->valid && (a->land || a->flare || a->vert == AFS_VERT_ROLLOUT || a->lat == AFS_LAT_ROLLOUT)) return;
    r->valid = p->rwy_valid;
    r->lat = p->rwy_lat; r->lon = p->rwy_lon; r->course = p->rwy_course; r->length_m = p->rwy_length_m;
    memcpy(r->ls_freq, p->rwy_ls_freq, sizeof(r->ls_freq));
}

/* The tuned localizer and the runway of the flight plan belong together: told by the frequency, else by the place
 * (the beam may be 80 m beside its runway at the touchdown, and a parallel runway's is further than 110 m). */
static int same_runway(const AfsSensors *s)
{
    return s->rwy_valid && s->loc_valid && s->rwy_ls >= 0 && fabs(afs_wrap180(s->rwy_course - s->loc_course)) < 4.0 &&
           (s->rwy_ls > 0 || fabs(s->rwy_xtk_m - s->loc_xtk_m) < 110.0);
}

/* Lateral reference of an approach: the localizer, and from 8.7 to 2.9 km before the threshold (1500 to 500 ft on 3 deg;
 * the radio height can fall over a ridge far out) more and more the runway itself. The wheels
 * have to meet the centreline, and where the localizer of the navigation data disagrees with the runway by more than 40 m
 * (offset approaches, wrong data: 57 runways), X-Plane's scenery agrees with the runway data in all but two cases. On the
 * ground the runway is the line to the end of the roll-out. 0: neither is available. */
static int centreline(const AfsSensors *s, double *crs, double *xtk)
{
    double w = 0.0;
    *crs = s->loc_course;
    *xtk = s->loc_valid ? s->loc_xtk_m : NAN;
    if (!s->rwy_valid || s->rwy_ls < 0) return s->loc_valid;
    if (!s->loc_valid) w = 1.0;
    else if (s->on_ground) w = fabs(s->rwy_xtk_m) < 60.0 && fabs(afs_wrap180(s->rwy_course - s->loc_course)) < 4.0;
    else if (same_runway(s)) {
        w = afs_clamp((s->rwy_thr_m + 8700.0) / 5800.0, 0.0, 1.0);
        if (!s->rwy_ls) w *= afs_clamp((110.0 - fabs(s->rwy_xtk_m - s->loc_xtk_m)) / 30.0, 0.0, 1.0);
    }
    if (w >= 1.0) { *crs = s->rwy_course; *xtk = s->rwy_xtk_m; return 1; }
    if (w > 0.0) {
        *crs = afs_wrap360(s->loc_course + w * afs_wrap180(s->rwy_course - s->loc_course));
        *xtk = (1.0 - w) * s->loc_xtk_m + w * s->rwy_xtk_m;
    }
    return 1;
}

/* In the air again after an automatic touchdown: ROLL OUT stays, the flare law sets the aircraft down once more. */
static int bounced(const AfsState *a) { return a->landed && a->vert == AFS_VERT_ROLLOUT; }

static void touchdown(AfsState *a, const AfsSensors *s, double air_t)
{
    /* A main-gear touch within seconds of the take-off lift-off (a bounce during the rotation, 2026-12-17 log)
     * is not a landing: SRS / RWY stay, or the AP then engages in V/S without the FD modes. */
    if (a->takeoff && !a->go_around && !a->land && air_t >= 0.0 && air_t < 15.0 && s->ias > 80.0) {
        lg(a, "main gear touched %.1f s after lift-off: take-off modes kept", air_t);
        return;
    }
    if (bounced(a)) { lg(a, "touchdown after the bounce, %.0f fpm", s->vs); return; }
    if (a->go_around && a->vert == AFS_VERT_SRS_GA && tla_max(s) >= AFS_TLA_FLX - TOL) { lg(a, "wheels touched in the go-around: SRS / GA TRK stay"); return; }
    lg(a, "touchdown");
    a->landed = 1;
    a->takeoff = 0;
    if (a->land || a->flare || a->vert == AFS_VERT_GS || a->vert == AFS_VERT_FLARE) {
        double crs, xtk;
        a->rwy_course = centreline(s, &crs, &xtk) ? crs : s->hdg_true;
        a->td_t = 0.0;
        if (isfinite(xtk)) lg(a, "touchdown %.0f fpm, %.1f m %s of the centreline, pitch %.1f bank %.1f", s->vs, fabs(xtk), xtk < 0 ? "left" : "right", s->pitch, s->roll);
        set_vert(a, AFS_VERT_ROLLOUT, "touchdown");
        set_lat(a, AFS_LAT_ROLLOUT, "touchdown");
    } else if (a->vert != AFS_VERT_NONE || a->lat != AFS_LAT_NONE) {
        clear_modes(a, "touchdown without LAND");
    }
    a->land = a->flare = a->align = 0;
}

static void ground_reset(AfsState *a)
{
    lg(a, "on ground, stopped: takeoff / landing phase reset");
    clear_modes(a, "ground reset");
    a->takeoff = a->landed = a->go_around = 0;
    a->thr_red_done = a->acc_done = 0;
    a->lvr_clb = a->lvr_mct = a->lvr_asym = 0;
    a->flex_active = 0;
    a->athr_inhibit = 0;          /* TODO: Airbus resets the A/THR inhibition on ground */
    a->hdg_dashes = 1;
}

static int phase_update(AfsState *a, const AfsSensors *s, const AfsPlan *p)
{
    int force_leg = -1, eo = engine_out(s, p);
    double mx = tla_max(s), air_t = a->airborne_t;

    if (a->was_on_ground && !s->on_ground) {
        a->airborne_t = 0.0;
        a->liftoff_alt = s->alt;
        lg(a, bounced(a) ? "bounce: the landing goes on" : "lift-off");
    } else if (!s->on_ground) {
        a->airborne_t += s->dt;
    } else {
        a->airborne_t = -1.0;
    }
    if (!a->was_on_ground && s->on_ground) touchdown(a, s, air_t);
    if (s->on_ground && a->go_around && !a->landed && a->vert == AFS_VERT_SRS_GA && mx < AFS_TLA_FLX - TOL) {   /* the levers came back on the runway: a landing after all */
        ap_drop(a, 3, "the go-around was given up on the runway. Brake and steer by hand.");
        touchdown(a, s, -1.0);
        a->go_around = 0;
    }
    a->was_on_ground = s->on_ground;

    /* takeoff thrust on ground (manual p.22) */
    if (s->on_ground && !a->takeoff && running(s) > 0 && mx >= AFS_TLA_FLX - TOL && (s->gs < 100.0 || a->landed)) {
        if (a->landed) ap_drop(a, 3, "take-off thrust was set after the touchdown. Fly by hand and press AP1 again after the lift-off.");
        if (a->landed) clear_modes(a, "take-off thrust after touchdown");   /* ROLL OUT and RETARD must not go into the air */
        a->takeoff = 1;
        a->thr_red_done = a->acc_done = 0;
        a->go_around = 0;
        a->landed = 0;
        a->flex_active = mx < AFS_TLA_TOGA - TOL && p->flex_temp > 0.0;
        athr_engage(a, s, "takeoff thrust (manual p.22)");
        if (a->fd || is_ap(a)) takeoff_modes(a, s, p);
    }
    if (a->flex_active && (mx < AFS_TLA_FLX - TOL || mx > AFS_TLA_FLX + TOL)) a->flex_active = 0;
    if (mx < AFS_TLA_TOGA - TOL) a->toga_flown = 0;
    else if (a->go_around || (a->takeoff && !a->acc_done)) a->toga_flown = 1;

    /* stopped on ground: new phase */
    if (s->on_ground && s->gs < 30.0 && all_idle(s) && !is_ap(a) &&
        (a->takeoff || a->landed || a->lat != AFS_LAT_NONE || a->vert != AFS_VERT_NONE))
        ground_reset(a);

    if (!s->on_ground && (a->takeoff || a->go_around)) {
        double thr_red, acc;
        if (a->go_around) {
            /* TODO: defaults when the FM has no missed-approach altitudes */
            double def = fmax(a->ga_alt + 1000.0, p->dest_elev + 1500.0);
            thr_red = p->missed_thr_red_valid ? p->missed_thr_red_alt : def;
            acc = p->missed_acc_valid ? p->missed_acc_alt : def;
        } else {
            /* TODO: defaults (1500 ft above lift-off) when the FM has no THR RED / ACC altitudes */
            thr_red = p->thr_red_valid ? p->thr_red_alt : a->liftoff_alt + 1500.0;
            acc = eo && p->eo_acc_alt > 0 ? p->eo_acc_alt : (p->acc_valid ? p->acc_alt : a->liftoff_alt + 1500.0);
        }
        if (!a->thr_red_done && s->alt >= thr_red) {
            a->thr_red_done = 1;
            lg(a, "thrust reduction altitude %.0f ft", thr_red);
        }
        if (!a->acc_done && s->alt >= acc) {
            a->acc_done = 1;
            lg(a, "acceleration altitude %.0f ft", acc);
            if (a->vert == AFS_VERT_SRS || a->vert == AFS_VERT_SRS_GA) {
                if (a->fcu_alt > s->alt + 50.0)
                    set_vert(a, a->lat == AFS_LAT_NAV ? AFS_VERT_CLB : AFS_VERT_OP_CLB, "acceleration altitude");
                else
                    basic_vertical(a, s, "acceleration altitude, FCU altitude not above");
            }
            if (a->go_around) a->go_around = 0;
        }
    }

    /* go-around: TOGA in flight with slats/flaps out in approach (TODO: arming conditions not in manual). Levers that simply
     * stay there past the acceleration altitude, gear still down, are not another one: its track would be the present one. */
    if (!s->on_ground && mx >= AFS_TLA_TOGA - TOL && !a->toga_flown && a->vert != AFS_VERT_SRS && a->vert != AFS_VERT_SRS_GA &&
        !(a->takeoff && !a->acc_done) && s->flap_handle > 0.05 &&
        (a->appr_pb || a->land || a->flare || s->gear_down || a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC ||
         a->vert == AFS_VERT_GS_CPT || a->vert == AFS_VERT_GS))
        go_around_start(a, s, p, &force_leg);
    return force_leg;
}

/* ---------------------------------------------------------------------------------------------- */
/* A/THR logic                                                                                      */
/* ---------------------------------------------------------------------------------------------- */
/* Where the A/THR begins: what the engines get, or the order of the levers they are still coming up to (TOGA for a
 * second, then CL: THR CLB would take a quarter of a minute from where the engines happen to be). */
static double thrust_start(const AfsState *a, const AfsSensors *s)
{
    double sum = 0.0;
    int i, n = 0;
    for (i = 0; i < neng(s); ++i) if (s->eng_running[i]) {
        sum += s->lever_thr_valid && !a->thr_lk ? fmax(s->thr_use[i], s->lever_thr[i]) : s->thr_use[i];
        ++n;
    }
    return n ? sum / n : 0.0;
}

static void athr_logic(AfsState *a, const AfsSensors *s, const AfsPlan *p)
{
    const AfsGains *g = &a->g;
    double mx = tla_max(s), mn = tla_min(s);
    double aoa_lim = s->flap_handle > 0.05 ? g->afloor_aoa_flaps : g->afloor_aoa_clean;
    int prev = a->athr_active, eo = engine_out(s, p), i;

    if (a->athr_disc_held > 15.0 && !a->athr_inhibit) {
        a->athr_inhibit = 1;
        if (a->athr) athr_disengage(a, 0, 0, "instinctive pb held");
        a->afloor = a->toga_lk = 0;
        tell(a, AFS_NOTE_ATHR_LOCKED, "Autothrust and alpha floor are off until the landing: the autothrust disconnect button was held for 15 seconds.");
    }

    /* alpha floor (manual p.10: FE detects, FG commands TOGA on all engines through the A/THR) */
    if (!a->afloor && !a->athr_inhibit && s->powered && !s->on_ground && s->ra > 100.0 && s->mach < 0.6 &&
        a->law.aoa > aoa_lim && running(s) > 0) {
        /* TODO: A380 alpha-floor AoA, the RA > 100 ft and M < 0.6 inhibitions are not in the manual */
        if (!a->athr) { a->athr = 1; a->athr_disc_warn = 0; }
        a->afloor = 1;
        a->toga_lk = 0;
        a->thr_lk = 0;
        lg(a, "ALPHA FLOOR (AoA %.1f > %.1f)", a->law.aoa, aoa_lim);
    }
    if (a->afloor && a->law.aoa < aoa_lim - 2.0) {
        a->afloor = 0;
        a->toga_lk = 1;   /* TODO: TOGA LK after alpha floor until the A/THR is disconnected (Airbus) */
        tell(a, AFS_NOTE_TOGA_LK, "TOGA LK: after alpha floor the thrust stays at TOGA, whatever the levers say. Press the autothrust disconnect button to end it.");
    }

    if (a->athr) {
        if (running(s) == 0) {
            athr_disengage(a, 0, 1, "failure: no engine");
            tell(a, AFS_NOTE_LOST, "Autothrust disconnected: no engine is running.");
        } else if (inner_reverse(s)) {
            athr_disengage(a, 0, 0, "both inner levers in reverse (manual p.15)");
        } else if (all_idle(s) && !a->afloor && !a->toga_lk) {
            athr_disengage(a, 0, 0, "all levers at idle (manual p.15)");
            if (!s->on_ground && s->ra > 200.0 && !a->land)     /* lower down it is the landing */
                tell(a, AFS_NOTE_LOST, "Autothrust disconnected: the thrust levers are at IDLE. To use it again, move them to CL and press A/THR.");
        }
    }

    /* active: levers at or below CL (manual p.15: engaged-not-active = thrust by the lever) */
    a->athr_active = a->athr && (a->afloor || a->toga_lk ||
                                 (mx <= AFS_TLA_CL + TOL && !all_idle(s)) ||
                                 (eo && !s->on_ground && mx <= AFS_TLA_FLX + TOL && !all_idle(s)));   /* TODO: engine out MCT */
    if (a->athr_active && !prev) {
        a->law.throttle = thrust_start(a, s);
        a->thr_lk = 0;
        lg(a, "A/THR active");
    } else if (!a->athr_active && prev && a->athr) {
        lg(a, "A/THR engaged, not active (levers above CL)");
    }
    if (a->athr_press_t > 0.0 && (a->athr_press_t -= s->dt) <= 0.0 && a->athr && !a->athr_active) {
        const char *detent = eo && !s->on_ground ? "FLX/MCT" : "CL";
        tell(a, AFS_NOTE_ATHR_LEVERS, "Autothrust is armed but not active: the thrust levers are above %s. Move them to %s.", detent, detent);
    }

    a->lvr_clb = a->athr && !a->athr_active && !s->on_ground && a->thr_red_done && mx > AFS_TLA_CL + TOL && !eo;
    a->lvr_mct = a->athr && eo && !s->on_ground && a->thr_red_done && ((a->takeoff && !a->acc_done) || a->go_around || s->ra > 100.0) &&     /* lower down they go to IDLE */
                 (mx < AFS_TLA_FLX - TOL || mx > AFS_TLA_FLX + TOL);                     /* TODO */
    a->lvr_asym = a->athr_active && !a->afloor && !a->toga_lk && (mx - mn) > 3.0 && !eo;  /* TODO */

    if (a->thr_lk) {
        for (i = 0; i < neng(s); ++i) {
            if (!isfinite(a->thr_lk_tla[i])) a->thr_lk_tla[i] = s->tla[i];
            else if (fabs(s->tla[i] - a->thr_lk_tla[i]) > 1.5) { a->thr_lk = 0; lg(a, "THR LK released (lever moved)"); break; }
        }
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* AP automatic disconnection (manual p.14)                                                        */
/* ---------------------------------------------------------------------------------------------- */
static void ap_monitor(AfsState *a, const AfsSensors *s, const AfsPlan *p)
{
    double off, moved;
    int i;
    if (s->law_present && !s->law_ready) a->law_lost_t += s->dt; else a->law_lost_t = 0.0;
    if (!is_ap(a)) { a->bank_from = s->roll; a->bank_t = 0.0; return; }
    for (i = 1; i <= 2; ++i) {
        if (!(i == 1 ? a->ap1 : a->ap2) || !s->ap_dark[i - 1]) continue;
        if (a->ap1 && a->ap2) ap_drop(a, i, "its side has lost its electrical power. %s stays engaged.", ap_name(3 - i));
        else ap_drop(a, i, "its side has lost its electrical power. Press %s.", ap_name(3 - i));
    }
    if (!is_ap(a)) return;
    if (a->law_lost_t > 0.5) { ap_drop(a, 3, "the flight controls are no longer in normal law. Fly by hand and check the ADIRS."); return; }
    if (s->controls_taken) { ap_drop(a, 3, "another add-on took the flight controls. Switch that add-on off, then press AP%d again.", a->ap_last); return; }
    if (stick_moved(a, s)) {     /* manual p.14 */
        ap_drop(a, 3, "the sidestick was moved, %.0f %% off centre. If you did not touch it, calibrate it in X-Plane's settings.", stick_off_centre(s));
        return;
    }
    if (pedals_moved(a, s)) {
        ap_drop(a, 3, "the rudder pedals were moved, %.0f %% off centre. If you did not touch them, calibrate them in X-Plane's settings.", off_centre(s->joy_yaw));
        return;
    }
    if (!s->on_ground) {
        if (too_fast(a, s)) {
            ap_drop(a, 3, "the speed is %.0f kt above the maximum. Slow down, then press AP%d again.", s->ias - a->vmo_ias, a->ap_last);
            return;
        }
        /* TODO: attitude / AoA limits not in the manual */
        if (fabs(s->roll) > 45.0) { ap_drop(a, 3, "the bank angle is %.0f degrees, more than 45. Level the wings, then press AP%d again.", fabs(s->roll), a->ap_last); return; }
        if (s->pitch > 25.0 || s->pitch < -13.0) {
            ap_drop(a, 3, "the pitch is %.0f degrees %s. Bring the nose to the horizon, then press AP%d again.", fabs(s->pitch), s->pitch > 0 ? "up" : "down", a->ap_last);
            return;
        }
        if (near_stall(a, s)) { ap_drop(a, 3, "the aircraft is close to the stall, angle of attack %.0f degrees. Lower the nose and add thrust.", a->law.aoa); return; }
        /* Both engines of one side out, slow, the others at TOGA: rudder and ailerons at their stops do not hold the aircraft. Only
         * the pilot can take thrust away, so he has to know it while the bank is small. */
        off = a->bank_cmd - s->roll;
        moved = (s->roll - a->bank_from) * (off < 0.0 ? -1.0 : 1.0);
        if (fabs(off) < 20.0 || moved > 1.0 || !afs_thrust_uneven(s, p)) { a->bank_from = s->roll; a->bank_t = 0.0; }
        else if ((a->bank_t += s->dt) > 4.0 || moved < -6.0) {
            ap_drop(a, 3, "the ailerons cannot hold the bank against the uneven thrust. Take thrust off or lower the nose for more speed.");
            return;
        }
    }
    if (a->ap1 && a->ap2 && !dual_ap_allowed(a))
        ap_disengage(a, a->ap_last == 1 ? 2 : 1, "one AP outside approach / go-around (manual p.14)");
}

/* ---------------------------------------------------------------------------------------------- */
/* Speed target (manual p.22-23)                                                                   */
/* ---------------------------------------------------------------------------------------------- */
static void speed_target(AfsState *a, const AfsSensors *s, const AfsPlan *p)
{
    const AfsGains *g = &a->g;
    double tgt = s->ias, mach_t = 0.0;
    int is_mach = 0, eo = engine_out(s, p), managed_ok = p->fm_valid && p->managed_valid;

    if (!eo) a->eo_ias = s->ias;

    a->vmo_ias = fmin(g->vmo_kt, mach_to_ias(s, g->mmo));
    a->vmax = p->vmax > 0 ? fmin(p->vmax, a->vmo_ias) : a->vmo_ias;
    a->vls = p->vls > 0 ? p->vls : 0.0;

    /* managed speed lost in flight: selected (TODO: Airbus reversion; manual silent) */
    if (a->spd_managed && !managed_ok && !s->on_ground &&
        a->vert != AFS_VERT_SRS && a->vert != AFS_VERT_SRS_GA) {
        a->spd_managed = 0;
        a->mach_mode = 0;
        a->sel_spd = afs_clamp(rnd(s->ias, 1.0), 100.0, 399.0);
        a->managed_unavail_t = 5.0;
        reversion(a, "managed speed lost: selected speed = present speed");
        if (a->had_managed || a->athr)      /* without either nobody waits for it: a start in the air without FMS data */
            tell(a, AFS_NOTE_LOST, "No managed speed: the FMS has no speed target. The present speed, %.0f kt, is selected now.", a->sel_spd);
    }
    a->had_managed = managed_ok;
    if (a->vert == AFS_VERT_SRS) {
        /* V2 + 10; an engine out: the speed it had then, V2 at least, V2 + 15 at most (Airbus; manual p.22 only names V2) */
        tgt = (p->v2 > 0 ? p->v2 : s->ias) + (!eo ? g->srs_speed_add : p->v2 > 0 ? afs_clamp(a->eo_ias - p->v2, 0.0, 15.0) : 0.0);
    } else if (a->vert == AFS_VERT_SRS_GA) {
        tgt = a->ga_spd;
    } else if (a->spd_managed && managed_ok) {
        if (p->managed_is_mach && p->managed_mach > 0.2) { is_mach = 1; mach_t = p->managed_mach; }
        else tgt = p->managed_kt;
    } else if (a->mach_mode) {
        is_mach = 1;
        mach_t = a->sel_mach;
    } else {
        tgt = a->sel_spd;
    }
    /* TODO: automatic selected IAS/Mach changeover in climb / descent (Airbus; manual silent) */
    if (!a->spd_managed && !s->on_ground) {
        double xover = p->managed_mach > 0.2 ? p->managed_mach : 0.85;
        if (!a->mach_mode && (a->vert == AFS_VERT_CLB || a->vert == AFS_VERT_OP_CLB) && s->mach >= xover &&
            ias_to_mach(s, a->sel_spd) >= xover - 0.005) {
            a->mach_mode = 1;
            a->sel_mach = rnd(s->mach, 0.01);
            lg(a, "selected speed: IAS -> Mach %.2f", a->sel_mach);
            is_mach = 1; mach_t = a->sel_mach;
        } else if (a->mach_mode && (a->vert == AFS_VERT_DES || a->vert == AFS_VERT_OP_DES) && s->ias >= a->sel_spd) {
            a->mach_mode = 0;
            lg(a, "selected speed: Mach -> IAS %.0f", a->sel_spd);
            is_mach = 0; tgt = a->sel_spd;
        }
    }
    if (is_mach) tgt = mach_to_ias(s, mach_t);
    /* manual p.23: the reference speed is always limited by the FE characteristic speeds */
    if (!s->on_ground) {
        if (a->vls > 0) tgt = fmax(tgt, a->vls);
        tgt = fmin(tgt, a->vmax);
    }
    a->speed_target = tgt;
    a->speed_target_mach = is_mach;
    a->mach_target = is_mach ? mach_t : ias_to_mach(s, tgt);
}

/* ---------------------------------------------------------------------------------------------- */
/* Vertical modes                                                                                   */
/* ---------------------------------------------------------------------------------------------- */
static double clb_target(const AfsState *a, const AfsSensors *s, int *is_cst)
{
    double t = a->fcu_alt;
    *is_cst = 0;
    if (a->vn.clb_cst && a->vn.clb_cst_alt < t && a->vn.clb_cst_alt > s->alt - 250.0) { t = a->vn.clb_cst_alt; *is_cst = 1; }
    return t;
}

static double des_target(const AfsState *a, const AfsSensors *s, int *is_cst)
{
    double t = a->fcu_alt;
    *is_cst = 0;
    if (a->vn.des_cst && a->vn.des_cst_alt > t && a->vn.des_cst_alt < s->alt + 250.0) { t = a->vn.des_cst_alt; *is_cst = 1; }
    return t;
}

static int try_capture(AfsState *a, const AfsSensors *s, double target, int is_cst)
{
    if (!afs_law_alt_capture_starts(s, &a->g, target)) return 0;
    a->cpt_from = a->vert;
    a->alt_target = target;
    a->alt_cpt_vs0 = s->vs;
    set_vert(a, AFS_VERT_ALT_CPT, is_cst ? "altitude constraint capture" : "FCU altitude capture");
    a->alt_target_is_cst = is_cst;
    return 1;
}

static void des_submode(AfsState *a, const AfsSensors *s)
{
    const AfsGains *g = &a->g;
    double err;
    int prev = a->des_sub;
    if (!a->vn.path_valid) { a->des_sub = 1; a->des_thr_speed = 0; return; }
    err = s->alt - a->vn.path_alt;
    switch (a->des_sub) {
    case 0: if (err > g->des_dev_on) a->des_sub = 1; else if (err < -g->des_dev_on) a->des_sub = 2; break;
    case 1: if (err < g->des_dev_off) a->des_sub = 0; break;
    default: if (err > -g->des_dev_off) a->des_sub = 0; break;
    }
    if (a->des_sub != prev) lg(a, "DES: %s", a->des_sub == 0 ? "on path" : a->des_sub == 1 ? "above path" : "below path");
    if (a->des_sub == 0) {
        if (!a->des_thr_speed && s->ias < a->speed_target - g->des_spd_margin) { a->des_thr_speed = 1; a->des_idle_t = 0.0; }
        if (a->des_thr_speed) {
            a->des_idle_t = a->law.throttle < 0.03 ? a->des_idle_t + s->dt : 0.0;
            if (a->des_idle_t > 10.0) a->des_thr_speed = 0;
        }
    } else {
        a->des_thr_speed = a->des_sub == 2;
    }
}

static void vertical_modes(AfsState *a, const AfsSensors *s, const AfsPlan *p)
{
    int cst = 0;
    double t, dh;
    if (s->on_ground) return;
    switch (a->vert) {
    case AFS_VERT_SRS:
    case AFS_VERT_SRS_GA:
        if (a->fcu_alt > s->alt) try_capture(a, s, a->fcu_alt, 0);
        break;
    case AFS_VERT_CLB:
        if (a->lat != AFS_LAT_NAV) { set_vert(a, AFS_VERT_OP_CLB, "NAV lost"); reversion(a, "CLB -> OP CLB"); break; }   /* TODO */
        if (a->fcu_alt < s->alt - 50.0) { basic_vertical(a, s, "FCU altitude below"); reversion(a, "CLB -> V/S"); break; }
        t = clb_target(a, s, &cst);
        try_capture(a, s, t, cst);
        break;
    case AFS_VERT_OP_CLB:
        if (a->fcu_alt < s->alt - 50.0) { basic_vertical(a, s, "FCU altitude below"); reversion(a, "OP CLB -> V/S"); break; }
        try_capture(a, s, a->fcu_alt, 0);
        break;
    case AFS_VERT_DES:
        if (a->lat != AFS_LAT_NAV) { set_vert(a, AFS_VERT_OP_DES, "NAV lost"); reversion(a, "DES -> OP DES"); break; }    /* TODO */
        if (a->fcu_alt > s->alt + 50.0) { basic_vertical(a, s, "FCU altitude above"); reversion(a, "DES -> V/S"); break; }
        t = des_target(a, s, &cst);
        if (!try_capture(a, s, t, cst)) des_submode(a, s);
        break;
    case AFS_VERT_OP_DES:
        if (a->fcu_alt > s->alt + 50.0) { basic_vertical(a, s, "FCU altitude above"); reversion(a, "OP DES -> V/S"); break; }
        try_capture(a, s, a->fcu_alt, 0);
        break;
    case AFS_VERT_VS:
        if ((a->fcu_alt - s->alt) * a->sel_vs > 0.0) try_capture(a, s, a->fcu_alt, 0);
        break;
    case AFS_VERT_FPA:
        if ((a->fcu_alt - s->alt) * a->sel_fpa > 0.0) try_capture(a, s, a->fcu_alt, 0);
        break;
    case AFS_VERT_ALT_CPT:
        dh = a->alt_target - s->alt;
        if (fabs(dh) < 15.0 || (fabs(dh) < 60.0 && fabs(s->vs) < 120.0)) {
            int was_cst = a->alt_target_is_cst;
            set_vert(a, AFS_VERT_ALT, "altitude captured");
            a->alt_target_is_cst = was_cst;
            a->alt_cst = was_cst;
            a->alt_crz = !was_cst && p->cruise_alt > 0 && fabs(a->alt_target - p->cruise_alt) < 60.0 &&
                         a->cpt_from == AFS_VERT_CLB;
        }
        break;
    case AFS_VERT_ALT:
        /* ALT CST: resume CLB / DES when the constraint is sequenced (TODO: Airbus; manual p.18 only
         * lists the constraints) */
        if (a->alt_cst && a->lat == AFS_LAT_NAV) {
            if (a->cpt_from == AFS_VERT_CLB) {
                t = clb_target(a, s, &cst);
                if (t > s->alt + 100.0) set_vert(a, AFS_VERT_CLB, "constraint sequenced");
            } else if (a->cpt_from == AFS_VERT_DES) {
                t = des_target(a, s, &cst);
                if (t < s->alt - 100.0) set_vert(a, AFS_VERT_DES, "constraint sequenced");
            }
        }
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Lateral modes and approach                                                                       */
/* ---------------------------------------------------------------------------------------------- */
static void lateral_modes(AfsState *a, const AfsSensors *s, const AfsPlan *p)
{
    const AfsGains *g = &a->g;
    int fd_or_ap = a->fd || is_ap(a);
    if (s->on_ground) return;

    /* 30 ft after takeoff (TODO: the 30 ft RA NAV engagement height is Airbus, not in the manual) */
    if (a->takeoff && !a->go_around && fd_or_ap && (a->lat == AFS_LAT_RWY || a->lat == AFS_LAT_NONE) && s->ra >= 30.0) {
        if (a->nav_armed && a->ln.valid && a->ln.capture_zone) { set_lat(a, AFS_LAT_NAV, "30 ft, NAV armed"); a->nav_armed = 0; a->hdg_dashes = 1; }
        else if (!a->hdg_dashes) set_lat(a, a->trk_fpa ? AFS_LAT_TRK : AFS_LAT_HDG, "30 ft, heading preset");
        else { a->rwy_trk_mem = cur_trk(s); set_lat(a, AFS_LAT_RWY_TRK, "30 ft"); }
    }
    /* NAV engagement from the armed state */
    if (a->nav_armed && a->ln.valid && a->ln.capture_zone && !a->ln.end_of_route &&
        (a->lat == AFS_LAT_HDG || a->lat == AFS_LAT_TRK || a->lat == AFS_LAT_RWY_TRK ||
         (a->lat == AFS_LAT_GA_TRK && s->ra >= 100.0))) {   /* TODO: 100 ft in go-around */
        set_lat(a, AFS_LAT_NAV, "NAV capture");
        a->nav_armed = 0;
        a->hdg_dashes = 1;
    }
    /* NAV lost: discontinuity / end of route (TODO: reversion to HDG, Airbus; manual silent) */
    if (a->lat == AFS_LAT_NAV && (a->ln.end_of_route || !a->ln.valid)) {
        basic_lateral(a, s, a->ln.end_of_route ? "flight-plan discontinuity / end" : "no flight plan");
        reversion(a, "NAV -> HDG");
        tell(a, AFS_NOTE_LOST, "NAV has stopped: the flight plan %s. %s %03.0f is flown now. Use DIR TO on the MFD, or turn the heading knob.",
             plan_stops(a, p), a->trk_fpa ? "Track" : "Heading", a->sel_hdg);
    }
    /* LOC capture */
    if (a->loc_armed && s->loc_valid && a->lat != AFS_LAT_LOC_CPT && a->lat != AFS_LAT_LOC &&
        fabs(afs_wrap180(s->loc_course - cur_trk(s))) < 90.0) {
        double xtk = s->loc_xtk_m / AFS_NM, dchi = afs_wrap180(s->loc_course - cur_trk(s));
        double r = afs_turn_radius_nm(s->gs, g->bank_turn);
        double reach = r * (1.0 - cos(fmin(fabs(dchi), 90.0) * AFS_D2R)) + 0.15;
        /* TODO: LOC capture law (beam / geometry) not in the manual */
        if (fabs(s->loc_dev_deg) < 2.0 && (fabs(xtk) < 0.1 || (xtk * dchi > 0.0 && fabs(xtk) <= reach))) {
            set_lat(a, AFS_LAT_LOC_CPT, "localizer capture");
            a->loc_armed = 0;
            a->nav_armed = 0;
            a->hdg_dashes = 1;
            a->loc_trk_t = 0.0;
        }
    }
    if (a->lat == AFS_LAT_LOC_CPT) {
        if (fabs(s->loc_dev_deg) < 0.15 && fabs(afs_wrap180(s->loc_course - cur_trk(s))) < 7.0) a->loc_trk_t += s->dt;
        else a->loc_trk_t = 0.0;
        if (a->loc_trk_t > 2.0) set_lat(a, AFS_LAT_LOC, "on the localizer");
    }
    if ((a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC) && !s->loc_valid) {
        a->loc_lost_t += s->dt;
        if (a->loc_lost_t > 2.0 && !a->land) {
            basic_lateral(a, s, "localizer lost");
            reversion(a, "LOC -> HDG");
            /* the whole ILS gone in the same moment: one sentence, approach_vertical() stays quiet */
            tell(a, AFS_NOTE_LOST, "The %s signal is lost. %s %03.0f %s flown now. Go around, or land by hand if you see the runway.",
                 a->gs_lost_t + s->dt > 2.0 && !s->gs_valid ? "ILS" : "localizer", a->trk_fpa ? "Track" : "Heading", a->sel_hdg,
                 a->gs_lost_t + s->dt > 2.0 && !s->gs_valid ? "and the present vertical speed are" : "is");
        }
    } else {
        a->loc_lost_t = 0.0;
    }
    a->rwy_course = (s->loc_valid && (a->lat == AFS_LAT_LOC || a->lat == AFS_LAT_LOC_CPT)) ? s->loc_course : a->rwy_course;
}

static void approach_vertical(AfsState *a, const AfsSensors *s)
{
    const AfsGains *g = &a->g;
    if (s->on_ground) return;
    if (a->gs_armed && s->gs_valid && (a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC) &&
        a->vert != AFS_VERT_GS_CPT && a->vert != AFS_VERT_GS) {
        double angle = s->gs_angle > 1.0 ? s->gs_angle : 3.0;
        double beam = -fmax(s->gs, 60.0) * (6076.12 / 60.0) * tan(angle * AFS_D2R);
        double rel = s->vs - beam;   /* fpm relative to the beam, + = moving up through it */
        /* TODO: G/S capture law not in the manual: within 0.08 deg, or converging within 6 s */
        if (fabs(s->gs_dev_deg) < 0.08 ||
            (fabs(s->gs_dev_deg) < 0.8 && s->gs_dev_ft * rel < 0.0 && fabs(s->gs_dev_ft) <= fabs(rel) / 60.0 * 6.0 + 20.0)) {
            set_vert(a, AFS_VERT_GS_CPT, "glide-slope capture");
            a->gs_armed = 0;
            a->gs_trk_t = 0.0;
        }
    }
    if (a->vert == AFS_VERT_GS_CPT) {
        if (fabs(s->gs_dev_deg) < 0.05) a->gs_trk_t += s->dt; else a->gs_trk_t = 0.0;
        if (a->gs_trk_t > 2.0) set_vert(a, AFS_VERT_GS, "on the glide slope");
    }
    if ((a->vert == AFS_VERT_GS_CPT || a->vert == AFS_VERT_GS) && !s->gs_valid) {
        a->gs_lost_t += s->dt;
        if (a->gs_lost_t > 2.0 && !a->land) {
            basic_vertical(a, s, "glide slope lost");
            reversion(a, "G/S -> V/S");
            if (a->loc_lost_t <= 2.0) tell(a, AFS_NOTE_LOST, "The glide slope signal is lost. The present vertical speed is flown now. Go around, or land by hand if you see the runway.");
        }
    } else {
        a->gs_lost_t = 0.0;
    }
    /* LAND / FLARE / ALIGN / RETARD (TODO: 400 / flare_height / align_height / retard_height ft are Airbus-like
     * values; the manual (p.14) only names the autoland idle in the flare and the roll-out) */
    if (!a->land && (a->lat == AFS_LAT_LOC || a->lat == AFS_LAT_LOC_CPT) &&
        (a->vert == AFS_VERT_GS || a->vert == AFS_VERT_GS_CPT) && s->ra > 0.0 && s->ra < 400.0) {
        /* Still capturing at 400 ft: LAND when the aircraft is on both beams, so that it always flares. */
        int steady = a->lat == AFS_LAT_LOC && a->vert == AFS_VERT_GS;
        a->land_t += s->dt;             /* as FlyByWire's PRIM: 1.2 s below 400 ft */
        if (a->land_t > 1.2 && (steady || (fabs(s->loc_dev_deg) < 0.6 && fabs(s->gs_dev_deg) < 0.35))) {
            a->land = 1;
            a->rwy_course = s->loc_course;
            lg(a, steady ? "LAND" : "LAND (beams captured late)");
        }
    }
    /* FLARE: exponential (sink = RA / tau + touchdown rate). It starts where this exponential meets the present
     * sink rate, flare_lead seconds early because the aircraft first has to pitch up (TODO: the manual gives no
     * flare law). An AP on the glide slope flares in any case: it never flies the beam into the runway. */
    if (!a->flare && (a->land || (is_ap(a) && (a->vert == AFS_VERT_GS || a->vert == AFS_VERT_GS_CPT))) && s->ra < g->flare_height) {
        double sink = fmax(-s->vs / 60.0, 0.0), td = g->flare_vs_td / 60.0, lead = sink * g->flare_lead;
        if (s->ra < fmax(g->flare_tau * (sink - td) + lead, g->flare_min_height)) {
            a->flare = 1;
            a->flare_t = 0.0;
            a->flare_tau = afs_clamp((s->ra - lead) / fmax(sink - td, 2.0), 2.8, 7.0);
            if (!a->land) { a->land = 1; lg(a, "LAND was not active"); }
            lg(a, "FLARE at %.0f ft, %.0f fpm, %.0f kt", s->ra, s->vs, s->ias);
            set_vert(a, AFS_VERT_FLARE, "flare height");
        }
    }
    if (s->ra > 450.0) a->land_t = a->no_land_t = 0.0;
    if (!a->land && a->appr_pb && is_ap(a) && s->ra < 350.0 && s->vs < 0.0 && a->no_land_t <= 2.5 && (a->no_land_t += s->dt) > 2.5)
        tell(a, AFS_NOTE_LOST, "No automatic landing: at %.0f ft the aircraft is not steady on the localizer and the glide slope. Go around or land by hand.", s->ra);
    if (a->flare) a->flare_t += s->dt;
    if (a->land && !a->align && s->ra < g->align_height && is_ap(a)) { a->align = 1; lg(a, "ALIGN"); }
    if ((a->land || a->flare) && !a->retard && s->ra < g->retard_height && is_ap(a) && a->athr_active) {
        a->retard = 1;
        lg(a, "RETARD (A/THR idle, manual p.14)");
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Guidance laws                                                                                    */
/* ---------------------------------------------------------------------------------------------- */
static double speed_protect(const AfsState *a, const AfsSensors *s, double fpa)
{
    /* TODO: AP/FD speed protection in V/S, FPA, DES below path (Airbus; the manual names "speed
     * protections" without detail): the pitch order never lets the speed go below VLS / above VMAX */
    if (a->vls > 0 && s->ias < a->vls) fpa = fmin(fpa, afs_law_speed_fpa(&a->law, s, &a->g, a->vls));
    if (s->ias > a->vmax) fpa = fmax(fpa, afs_law_speed_fpa(&a->law, s, &a->g, a->vmax));
    return fpa;
}

static double des_law(AfsState *a, const AfsSensors *s)
{
    const AfsGains *g = &a->g;
    double tgt = a->speed_target, fpa, vs, err;
    if (!a->vn.path_valid) return fmin(afs_law_speed_fpa(&a->law, s, g, tgt), 0.0);
    err = s->alt - a->vn.path_alt;
    switch (a->des_sub) {
    case 0:
        vs = afs_clamp(a->vn.path_vs - g->des_path_k * err * 60.0, a->vn.path_vs - 1500.0, 0.0);
        fpa = afs_law_vs_to_fpa(vs, s->gs);
        if (s->ias > tgt + g->des_spd_margin) fpa = fmax(fpa, afs_law_speed_fpa(&a->law, s, g, tgt + g->des_spd_margin));
        if (a->vls > 0 && s->ias < a->vls) fpa = fmin(fpa, afs_law_speed_fpa(&a->law, s, g, a->vls));
        break;
    case 1:
        fpa = fmin(afs_law_speed_fpa(&a->law, s, g, tgt + g->des_spd_margin), afs_law_vs_to_fpa(a->vn.path_vs, s->gs));
        break;
    default:
        fpa = speed_protect(a, s, afs_law_vs_to_fpa(g->des_vs_below, s->gs));
        break;
    }
    return fmin(fpa, 0.0);
}

static double vertical_law(AfsState *a, const AfsSensors *s, double *nz, double *rate, double *k, double *ki, double *int_max)
{
    const AfsGains *g = &a->g;
    double tgt = a->speed_target, fpa = s->fpa, vs;
    *nz = g->nz_max;
    *rate = g->nz_rate;
    *k = g->fpa_k;
    *ki = g->fpa_ki;
    *int_max = g->fpa_int_max;
    a->law.gdot_ff = 0.0;
    switch (a->vert) {
    case AFS_VERT_SRS:
    case AFS_VERT_SRS_GA:
        *nz = g->nz_max_capture;
        *rate = g->nz_rate_capture;
        fpa = afs_law_speed_fpa(&a->law, s, g, tgt);
        fpa = fmin(fpa, g->srs_pitch_max - a->law.alpha_f);
        fpa = fmax(fpa, afs_law_vs_to_fpa(g->srs_vs_min, s->gs));
        break;
    case AFS_VERT_CLB:
    case AFS_VERT_OP_CLB:
        *nz = g->nz_max_climb; *rate = g->nz_rate_climb;
        fpa = afs_law_speed_fpa(&a->law, s, g, tgt);
        fpa = afs_clamp(fpa, (a->vls > 0 && s->ias < a->vls - 3.0) ? -3.0 : 0.0, 15.0);   /* TODO: never descend in CLB */
        break;
    case AFS_VERT_DES:
        *nz = g->nz_max_climb; *rate = g->nz_rate_climb;
        fpa = des_law(a, s);
        break;
    case AFS_VERT_OP_DES:
        *nz = g->nz_max_climb; *rate = g->nz_rate_climb;
        fpa = afs_clamp(afs_law_speed_fpa(&a->law, s, g, tgt), -15.0, 0.0);
        break;
    case AFS_VERT_ALT_CPT:
        vs = afs_law_alt_capture_vs(s, g, a->alt_target, a->alt_cpt_vs0);
        fpa = afs_law_vs_to_fpa(vs, s->gs);
        /* A fast descent is caught thousands of feet above the altitude, and at idle that path is too steep once the speed brakes
         * are in: the aircraft would pass VMO + 6, where the autopilot leaves, and fall through the altitude. So the path is flatter
         * where the speed would run into its limit; never steeper, and never away from the altitude. */
        {
            const double path = fpa, limit = fpa < 0.0 ? a->vmax : a->vls;
            if (limit > 0.0) fpa = afs_clamp(afs_law_speed_fpa(&a->law, s, g, limit), fmin(path, 0.0), fmax(path, 0.0));
            if (path < 0.0 && fpa > path + 0.1) { *nz = g->nz_max_capture; *rate = g->nz_rate_capture; }     /* there is no time to lose */
        }
        break;
    case AFS_VERT_ALT:
        fpa = afs_law_vs_to_fpa(afs_law_alt_hold_vs(s, g, a->alt_target), s->gs);
        break;
    case AFS_VERT_VS:
        fpa = speed_protect(a, s, afs_law_vs_to_fpa(a->sel_vs, s->gs));
        break;
    case AFS_VERT_FPA:
        fpa = speed_protect(a, s, a->sel_fpa);
        break;
    case AFS_VERT_GS_CPT:
    case AFS_VERT_GS: {
        double angle = s->gs_angle > 1.0 ? s->gs_angle : 3.0;
        *nz = g->nz_max_approach;
        *rate = g->nz_rate_approach;
        double beam = -fmax(s->gs, 60.0) * (6076.12 / 60.0) * tan(angle * AFS_D2R);
        double corr = afs_clamp(-g->gs_k * s->gs_dev_ft * 60.0, -g->gs_corr_max, g->gs_corr_max);
        if (!s->gs_valid) corr = 0.0;
        fpa = afs_law_vs_to_fpa(beam + corr, s->gs);
        break;
    }
    case AFS_VERT_ROLLOUT:
        if (s->on_ground) { fpa = s->fpa; break; }
        /* a bounce is flown down with the flare law */
        /* fall through */
    case AFS_VERT_FLARE: {
        double slope = afs_clamp(a->law.ra_vs, -g->flare_ra_vs_max / 60.0, g->flare_ra_vs_max / 60.0);   /* ft/s, + runway falling away */
        double sink = -s->vs / 60.0 - slope, td = g->flare_vs_td / 60.0, tau = a->flare_tau > 1.0 ? a->flare_tau : g->flare_tau;
        double h = fmax(s->ra, 0.0), ahead = fmax(h - fmax(sink, 0.0) * g->flare_lead, 0.0), want;
        *nz = g->flare_nz_max;
        *rate = g->flare_nz_rate;
        *k = g->flare_k;
        *ki = g->flare_ki;
        *int_max = g->flare_int_max;
        /* never steeper than now: above the exponential the aircraft simply waits for it */
        want = fmin(td + h / tau, fmax(sink, td));
        fpa = afs_law_vs_to_fpa(-(want + slope) * 60.0, s->gs);
        /* feed-forward: the flight-path rate of the exponential where the aircraft will be when it has answered */
        a->law.gdot_ff = afs_clamp((fmin(td + ahead / tau, fmax(sink, td)) - td) / tau / (fmax(s->gs, 60.0) * 1.68781) * AFS_R2D, 0.0, 3.0);
        break;
    }
    default:
        fpa = s->fpa;
        break;
    }
    return afs_clamp(fpa, -15.0, 20.0);
}

/* LOC: back to the centreline with loc_tlook / trk_tau far out and land_tlook / land_trk_tau close to the ground. */
static double loc_bank(const AfsState *a, const AfsSensors *s, double lim)
{
    const AfsGains *g = &a->g;
    double crs, xtk, trk, w = afs_clamp((1200.0 - s->ra) / 700.0, 0.0, 1.0);
    if (!centreline(s, &crs, &xtk)) return 0.0;
    trk = afs_law_nav_track(s, g, crs, xtk / AFS_NM, g->loc_tlook + w * (g->land_tlook - g->loc_tlook));
    return afs_law_track_bank(s, g->trk_tau + w * (g->land_trk_tau - g->trk_tau), trk, 0.0, lim);
}

/* With an engine out the rudder also pushes the aircraft sideways: it flies straight with 1 deg of bank on the approach, with 4 in
 * a go-around. A law that only knows its error needs one for them (4 m beside the localizer, 7 deg of track): the bank that does
 * not turn the aircraft is measured and added. On four engines what is below a degree stays out (gusts, a little sideslip). */
static double side_bank(AfsState *a, const AfsSensors *s, const AfsPlan *p)
{
    AfsLaws *l = &a->law;
    const double small = afs_thrust_uneven(s, p) ? 0.0 : 1.0;
    double turn;
    if (s->on_ground || s->gs < 60.0) { l->side_init = 0; l->side_b = 0.0; return 0.0; }
    if (s->dt > 0.0) {
        turn = l->side_init ? afs_clamp(afs_wrap180(s->trk_true - l->side_trk) / s->dt, -6.0, 6.0) : 0.0;
        if (l->side_init && !a->align)
            l->side_b = afs_lag(l->side_b, afs_clamp(s->roll - atan(s->gs * AFS_KT * turn * AFS_D2R / AFS_G) * AFS_R2D, -10.0, 10.0), 3.0, s->dt);
        l->side_trk = s->trk_true;
        l->side_init = 1;
    }
    return afs_clamp(l->side_b - afs_clamp(l->side_b, -small, small), -5.0, 5.0);
}

static double lateral_law(AfsState *a, const AfsSensors *s, const AfsPlan *p)
{
    const AfsGains *g = &a->g;
    double lim = afs_bank_limit(s, p, g), bank = 0.0, trk_cmd = cur_trk(s), side = side_bank(a, s, p);
    if ((a->lat == AFS_LAT_RWY_TRK || a->lat == AFS_LAT_GA_TRK) && afs_thrust_uneven(s, p)) lim = fmin(lim, 8.0);   /* close to the ground: 10 deg with the overshoot */
    if (a->lat == AFS_LAT_LOC_CPT) lim = g->bank_max;   /* its turn starts where 25 deg are enough; with the thrust of an approach the rudder has some left */
    switch (a->lat) {
    case AFS_LAT_HDG:
        trk_cmd = to_true(a->sel_hdg, s);
        bank = afs_law_heading_bank(s, g, trk_cmd, lim);
        break;
    case AFS_LAT_TRK:
        trk_cmd = to_true(a->sel_hdg, s);
        bank = afs_law_track_bank(s, g->trk_tau, trk_cmd, 0.0, lim);
        break;
    case AFS_LAT_RWY_TRK:
        trk_cmd = a->rwy_trk_mem;
        bank = afs_law_track_bank(s, g->trk_tau, trk_cmd, 0.0, lim);
        break;
    case AFS_LAT_GA_TRK:
        trk_cmd = a->ga_trk;
        bank = afs_law_track_bank(s, g->trk_tau, trk_cmd, 0.0, lim);
        break;
    case AFS_LAT_NAV:
        if (a->ln.heading_guidance) {
            trk_cmd = a->ln.desired_hdg;
            bank = afs_law_heading_bank(s, g, trk_cmd, lim);
        } else {
            trk_cmd = a->ln.desired_trk;
            bank = afs_law_track_bank(s, g->trk_tau, trk_cmd, a->ln.bank_ff, lim);
        }
        if (a->ln.turn_force) {
            double err = afs_wrap180(trk_cmd - (a->ln.heading_guidance ? s->hdg_true : cur_trk(s)));
            if (fabs(err) > 20.0 && (err * a->ln.turn_force < 0.0 || fabs(err) > 90.0))
                bank = a->ln.turn_force * fmin(a->ln.turn_bank, lim);
        }
        break;
    case AFS_LAT_RWY:
        if (!s->on_ground && s->loc_valid) bank = loc_bank(a, s, 10.0);   /* TODO: bank limit near the ground */
        trk_cmd = a->rwy_course;
        break;
    case AFS_LAT_LOC_CPT:
        trk_cmd = s->loc_course;
        bank = s->loc_valid ? loc_bank(a, s, 25.0) : 0.0;   /* TODO: LOC* / LOC bank limits */
        break;
    case AFS_LAT_LOC:
        trk_cmd = s->loc_course;
        bank = loc_bank(a, s, a->land ? 10.0 : 15.0);
        if (a->align) bank = afs_clamp(bank - g->align_bank * a->law.align_b, -5.0, 5.0);   /* wing into the wind */
        break;
    case AFS_LAT_ROLLOUT:
        trk_cmd = a->rwy_course;
        if (!s->on_ground) bank = loc_bank(a, s, 4.0);   /* a bounce */
        break;
    default:
        bank = 0.0;
        break;
    }
    a->trk_cmd = trk_cmd;
    return afs_clamp(bank + (a->lat == AFS_LAT_NONE ? 0.0 : side), -lim, lim);
}

/* ALIGN through the flight law: the sideslip that puts the nose on the runway course, whatever the aircraft has
 * now (present sideslip + heading still missing). Filtered: a gust changes both, not their sum for long. */
static void align_law(AfsState *a, const AfsSensors *s)
{
    double crs, xtk, want;
    if (!centreline(s, &crs, &xtk)) crs = a->rwy_course;
    want = afs_clamp(s->beta + afs_wrap180(crs - s->hdg_true), -a->g.align_beta_max, a->g.align_beta_max);
    a->law.align_b = afs_lag(a->law.align_b, want, 0.8, s->dt);
}

/* ROLL OUT: rudder and nose wheel, as a pedal. The nose points at the centreline rollout_tlook seconds ahead; the
 * yaw-rate term damps it. In the air (only for a law that reads the pedals) the rudder sets a sideslip, so the
 * decrab needs an integral instead. TODO (manual silent): ALIGN / ROLL OUT laws.
 * GA TRK (the wheels touch with an engine out): the track is held and above all the yaw stopped. The nose stays where the wind
 * has it, because the aircraft flies again within seconds. */
static double pedal_law(AfsState *a, const AfsSensors *s, int with_dev)
{
    const AfsGains *g = &a->g;
    const int ga = a->lat == AFS_LAT_GA_TRK;
    double crs, xtk, e, out, v = fmax(s->gs, 1.0) * AFS_KT;
    if (ga) { crs = a->ga_trk; xtk = 0.0; }
    else if (!centreline(s, &crs, &xtk)) { crs = a->rwy_course; xtk = 0.0; }
    e = afs_wrap180(crs - (ga ? s->trk_true : s->hdg_true));
    if (!s->on_ground) {
        a->law.align_i = afs_clamp(a->law.align_i + g->align_ki * e * s->dt, -0.8, 0.8);
        return afs_clamp(g->rollout_k_hdg * e + a->law.align_i - (with_dev ? g->rollout_k_dev * xtk : 0.0), -1.0, 1.0);
    }
    a->law.align_i = 0.0;
    if (with_dev) e -= afs_clamp(atan2(xtk, fmax(v * g->rollout_tlook, 45.0)) * AFS_R2D, -12.0, 12.0);
    out = g->rollout_k_hdg * e - (ga ? 2.0 : 1.0) * g->rollout_k_r * s->r + a->law.roll_i;
    /* The fin turns the aircraft into a crosswind all the way down: the integral holds the pedal for it. */
    if (with_dev && (fabs(out) < 1.0 || out * e < 0.0))
        a->law.roll_i = afs_clamp(a->law.roll_i + g->rollout_ki * afs_clamp(e, -4.0, 4.0) * s->dt, -0.8, 0.8);
    return afs_clamp(out, -1.0, 1.0);
}

/* ---------------------------------------------------------------------------------------------- */
/* A/THR mode and law                                                                               */
/* ---------------------------------------------------------------------------------------------- */
static AfsThr thr_mode(const AfsState *a)
{
    if (a->afloor) return AFS_THR_AFLOOR;
    if (a->toga_lk) return AFS_THR_TOGA_LK;
    if (a->retard) return AFS_THR_RETARD;
    switch (a->vert) {
    case AFS_VERT_SRS: case AFS_VERT_SRS_GA: case AFS_VERT_CLB: case AFS_VERT_OP_CLB:
        return AFS_THR_CLB;
    case AFS_VERT_DES:
        return a->des_thr_speed ? AFS_THR_SPEED : AFS_THR_IDLE;
    case AFS_VERT_OP_DES:
        return AFS_THR_IDLE;
    case AFS_VERT_ROLLOUT:
        return AFS_THR_RETARD;
    default:
        return AFS_THR_SPEED;
    }
}

static void athr_law(AfsState *a, const AfsSensors *s)
{
    const AfsGains *g = &a->g;
    double ceiling = 0.0, c;
    int i, n = neng(s);
    AfsOutputs *o = &a->out;
    for (i = 0; i < n; ++i) ceiling = fmax(ceiling, s->lever_thr_valid ? s->lever_thr[i] : afs_clamp(s->tla[i] / AFS_TLA_TOGA, 0.0, 1.0));
    a->thr = thr_mode(a);
    switch (a->thr) {
    case AFS_THR_AFLOOR:
    case AFS_THR_TOGA_LK: c = afs_law_athr_fixed(&a->law, s, g, 1.0, 3.0 * g->athr_rate); break;
    /* THR CLB / MCT / IDLE: the thrust moves to the fixed value at athr_mode_rate so that the speed on
     * elevator (pitch limited to nz_max) can follow without a large speed excursion (TODO: the manual
     * gives no thrust rates) */
    case AFS_THR_CLB:
    case AFS_THR_MCT:     c = afs_law_athr_fixed(&a->law, s, g, ceiling, g->athr_mode_rate); break;
    case AFS_THR_IDLE:    c = afs_law_athr_fixed(&a->law, s, g, 0.0, g->athr_mode_rate); break;
    case AFS_THR_RETARD:  c = afs_law_athr_fixed(&a->law, s, g, 0.0, 3.0 * g->athr_rate); break;
    default:              c = afs_law_athr_speed(&a->law, s, g, a->speed_target, 0.0, ceiling); break;
    }
    o->athr_controls = 1;
    for (i = 0; i < 4; ++i) {
        double lim = i < n ? (s->lever_thr_valid ? s->lever_thr[i] : afs_clamp(s->tla[i] / AFS_TLA_TOGA, 0.0, 1.0)) : 0.0;
        if (i >= n) o->throttle[i] = 0.0;
        else if (a->thr == AFS_THR_AFLOOR || a->thr == AFS_THR_TOGA_LK) o->throttle[i] = c;
        else o->throttle[i] = fmin(c, lim);
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Landing capability (manual p.15: computed by the FCGU / FCDC, shown in approach)               */
/* ---------------------------------------------------------------------------------------------- */
static void land_capability(AfsState *a, const AfsSensors *s)
{
    int appr = a->appr_pb || a->land || a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC ||
               a->vert == AFS_VERT_GS_CPT || a->vert == AFS_VERT_GS || a->vert == AFS_VERT_FLARE;
    int cap;
    if (a->lat == AFS_LAT_ROLLOUT && s->on_ground) return;      /* shown until the end of the roll-out */
    if (a->land_cap_frozen && !s->on_ground && s->ra < 200.0 && appr) return;   /* as FlyByWire: memorised below 200 ft */
    a->land_cap_frozen = 0;
    if (!appr || !s->loc_valid || !s->gs_valid) { a->land_cap = AFS_CAP_NONE; return; }
    /* TODO: the A380 capability logic (redundancy of sensors / computers) is not in the manual: the
     * engaged automation decides here */
    if (s->law_present && !s->law_ready) cap = AFS_CAP_APPR1;
    else if (a->ap1 && a->ap2 && a->athr_active) cap = AFS_CAP_LAND3_DUAL;
    else if (is_ap(a) && a->athr_active) cap = AFS_CAP_LAND3_SINGLE;
    else if (is_ap(a)) cap = AFS_CAP_LAND2;
    else cap = AFS_CAP_APPR1;
    a->land_cap = cap;
    if (!s->on_ground && s->ra < 200.0) a->land_cap_frozen = 1;
}

/* AUTOLAND warning light, as FlyByWire's: below 200 ft in LAND with an AP when the AP is lost, the aircraft leaves
 * the runway's centreline (the localizer when the runway is not known; above 15 ft) or the glide slope (above 100 ft), or a beam is lost. */
static void autoland_warning(AfsState *a, const AfsSensors *s)
{
    int in = !s->on_ground && s->ra < 200.0 && (a->land || a->flare);
    double xtk = same_runway(s) ? s->rwy_xtk_m : s->loc_xtk_m;   /* the runway itself: the beam may lie beside it */
    if (in && is_ap(a)) a->autoland_ap = 1;
    if (!in && (s->on_ground || s->ra > 250.0 || a->go_around)) a->autoland_ap = 0;
    a->autoland_light = !s->on_ground && a->autoland_ap && !a->go_around &&
        (!is_ap(a) || (s->ra > 15.0 && (!s->loc_valid || fabs(xtk) > 15.0)) ||
         (s->ra > 100.0 && (!s->gs_valid || fabs(s->gs_dev_deg) > 0.4)));
}

/* ---------------------------------------------------------------------------------------------- */
/* Step                                                                                             */
/* ---------------------------------------------------------------------------------------------- */
static void tick(double *t, double dt) { if (*t > 0.0) *t = fmax(0.0, *t - dt); }

void afs_step(AfsState *a, const AfsSensors *s, const AfsPlan *p)
{
    AfsGains *g = &a->g;
    AfsOutputs *o = &a->out;
    double dt = s->dt, fpa_cmd, bank_cmd, nz_lim = 0.0, nz_rate = 0.0, k = 0.0, ki = 0.0, int_max = 0.0, sp = 0.0, sr = 0.0;
    int force_leg, i, fd_orders, ap, fly, near_ground, steer;

    if (!a->initialized) first_frame(a, s);
    afs_gains_clamp(g);
    afs_laws_sense(&a->law, s, g);

    /* power (manual p.14: FD engaged at power-up; AP / A/THR lost on failure) */
    if (!s->powered) {
        if (a->was_powered) {
            int aps = ap_off(a, 3), athr = a->athr;
            if (aps) { a->ap_disc_warn = 1; a->ap_disc_warn_t = 0.0; }
            athr_disengage(a, 0, 1, "failure: no power");
            a->thr_lk = 0;
            if (aps || athr)
                tell(a, AFS_NOTE_LOST, "%s%s%s disconnected: the FCU has lost its electrical power. Fly by hand and set the thrust with the levers.",
                     aps ? ap_name(aps) : "", aps && athr ? " and autothrust" : "", !aps ? "Autothrust" : "");
            lg(a, "AFS unpowered");
        }
        a->was_powered = 0;
        memset(o, 0, sizeof(*o));
        o->sequence_to = -1;
        return;
    }
    if (!a->was_powered) { a->was_powered = 1; a->fd = 1; lg(a, "AFS powered, FD on (manual p.14)"); }
    if (dt <= 0.0) return;   /* paused: the outputs stay as they are */

    tick(&a->spd_preview_t, dt);
    tick(&a->hdg_preview_t, dt);
    tick(&a->vs_preview_t, dt);
    tick(&a->managed_unavail_t, dt);
    tick(&a->mode_reversion_t, dt);
    if (a->mode_reversion_t <= 0.0) a->mode_reversion = 0;
    if (a->ap_disc_warn) a->ap_disc_warn_t += dt;
    if (a->athr_disc_warn) {
        a->athr_disc_warn_t += dt;
        if (a->athr_disc_warn_t > 9.0) a->athr_disc_warn = 0;   /* TODO: warning duration */
    }

    /* phases, FE speeds, flight-plan guidance */
    force_leg = phase_update(a, s, p);
    speed_target(a, s, p);
    afs_lnav_update(&a->lnav, p, s, g, a->lat == AFS_LAT_NAV, &a->ln);
    if (force_leg >= 0) afs_lnav_force(&a->lnav, force_leg, s, &a->ln);
    afs_vnav_update(p, a->ln.to_leg, a->ln.dtg_nm, s, g,
                    a->vert == AFS_VERT_DES || a->vert == AFS_VERT_OP_DES, &a->vn);

    /* engagement and modes */
    athr_logic(a, s, p);
    ap_monitor(a, s, p);
    if (!a->fd && !is_ap(a) && (a->lat != AFS_LAT_NONE || a->vert != AFS_VERT_NONE) && !s->on_ground)
        clear_modes(a, "FD off and AP off");
    lateral_modes(a, s, p);
    approach_vertical(a, s);
    vertical_modes(a, s, p);
    speed_target(a, s, p);   /* again: the vertical mode may have changed (SRS -> CLB) */
    land_capability(a, s);
    autoland_warning(a, s);

    /* guidance */
    ap = is_ap(a);
    fly = ap && !s->on_ground;
    if (fly && a->align) align_law(a, s); else a->law.align_b = 0.0;
    fpa_cmd = vertical_law(a, s, &nz_lim, &nz_rate, &k, &ki, &int_max);
    bank_cmd = lateral_law(a, s, p);
    a->fpa_cmd = fpa_cmd;
    a->bank_cmd = bank_cmd;

    /* AP: load factor and bank for the flight-control law (manual p.4) */
    near_ground = a->land || a->flare || a->lat == AFS_LAT_LOC || a->lat == AFS_LAT_LOC_CPT;
    o->ap_controls = ap;
    if (fly && a->vert != AFS_VERT_NONE) afs_law_nz(&a->law, s, fpa_cmd, k, ki, int_max, nz_lim);
    else a->law.fpa_int = a->law.nz = 0.0;
    o->law_nz = a->law.nz;
    o->law_nz_rate = nz_rate;
    o->law_bank = fly && a->lat != AFS_LAT_NONE ? bank_cmd : 0.0;
    o->law_roll_rate = near_ground ? g->roll_rate_appr : g->roll_rate_max;
    o->law_roll_acc = near_ground ? g->roll_acc_appr : g->roll_acc_max;
    o->law_align = fly && a->align;
    o->law_beta = o->law_align ? a->law.align_b : 0.0;
    o->law_flare = fly && (a->flare || a->vert == AFS_VERT_ROLLOUT);
    if (a->landed) a->td_t += dt;
    o->law_derotate = ap && s->on_ground && a->vert == AFS_VERT_ROLLOUT && !s->nose_on_ground;

    /* the same through the virtual sidestick and the pedals */
    a->law.nz_stick = fly ? afs_rate_limit(a->law.nz_stick, a->law.nz, nz_rate, dt) : 0.0;
    if (fly && a->vert != AFS_VERT_NONE) sp = afs_law_stick_nz(g, a->law.nz_stick);
    if (fly && a->lat != AFS_LAT_NONE) sr = afs_law_roll(s, g, bank_cmd);
    a->law.stick_pitch = ap ? afs_rate_limit(a->law.stick_pitch, sp, 1.0, dt) : 0.0;
    a->law.stick_roll = ap ? afs_rate_limit(a->law.stick_roll, sr, 2.0, dt) : 0.0;
    o->stick_pitch = a->law.stick_pitch;
    o->stick_roll = a->law.stick_roll;
    /* The wheels touch in a go-around with an engine out: until they leave the runway only rudder and nose wheels keep it there. */
    steer = a->lat == AFS_LAT_ROLLOUT || (a->lat == AFS_LAT_GA_TRK && s->on_ground && afs_thrust_uneven(s, p));
    o->yaw_controls = ap && (a->align || steer);
    if (!o->yaw_controls) a->law.align_i = a->law.roll_i = 0.0;
    a->law.pedals = o->yaw_controls ? afs_rate_limit(a->law.pedals, pedal_law(a, s, steer), 2.0, dt) : 0.0;
    o->pedals = a->law.pedals;

    /* A/THR */
    o->athr_controls = 0;
    if (a->athr && a->athr_active) {
        athr_law(a, s);
    } else if (a->thr_lk) {
        a->thr = AFS_THR_LK;
        o->athr_controls = 1;
        for (i = 0; i < 4; ++i) o->throttle[i] = i < neng(s) ? a->thr_lk_value : 0.0;
    } else {
        a->thr = AFS_THR_NONE;
        a->law.throttle = thrust_start(a, s);   /* bumpless start */
        for (i = 0; i < 4; ++i) o->throttle[i] = 0.0;
    }

    /* FD (manual p.14: orders shown from takeoff) */
    fd_orders = a->fd && (a->takeoff || a->lat == AFS_LAT_ROLLOUT || !s->on_ground) && (a->lat != AFS_LAT_NONE || a->vert != AFS_VERT_NONE);
    o->fd_valid = fd_orders;
    o->fd_pitch = 0.0;
    o->fd_roll = 0.0;
    if (fd_orders && !s->on_ground && a->vert != AFS_VERT_NONE && a->vert != AFS_VERT_ROLLOUT)
        o->fd_pitch = afs_clamp(fpa_cmd + a->law.alpha_f - s->pitch, -15.0, 15.0);
    /* TODO: on the ground (SRS before rotation) the pitch bar is centred - the manual is silent */
    if (fd_orders && !s->on_ground && a->lat != AFS_LAT_NONE && a->lat != AFS_LAT_ROLLOUT)
        o->fd_roll = afs_clamp(bank_cmd - s->roll, -45.0, 45.0);
    o->fd_yaw_valid = fd_orders && ((a->lat == AFS_LAT_RWY && s->on_ground && s->loc_valid) || a->align ||
                                     a->lat == AFS_LAT_ROLLOUT);
    o->fd_yaw = !o->fd_yaw_valid ? 0.0 : o->yaw_controls ? o->pedals : pedal_law(a, s, a->lat != AFS_LAT_RWY || s->on_ground);

    o->sequence_to = a->ln.sequence_to;
}

/* ---------------------------------------------------------------------------------------------- */
/* FMA / state wire                                                                                 */
/* ---------------------------------------------------------------------------------------------- */
static int fma_a1a2(const AfsState *a, const AfsSensors *s)
{
    double mx = tla_max(s);
    if (!a->athr) return AFS_A1A2_NONE;
    if (!a->athr_active) {
        if (mx >= AFS_TLA_TOGA - TOL) return AFS_A1A2_MAN_TOGA;
        if (mx >= AFS_TLA_FLX - TOL && mx <= AFS_TLA_FLX + TOL) return a->flex_active ? AFS_A1A2_MAN_FLEX : AFS_A1A2_MAN_MCT;
        if (mx > AFS_TLA_CL + TOL) return AFS_A1A2_MAN_THR;
        return AFS_A1A2_NONE;
    }
    switch (a->thr) {
    case AFS_THR_AFLOOR: return AFS_A1A2_A_FLOOR;
    case AFS_THR_TOGA_LK: return AFS_A1A2_TOGA_LK;
    case AFS_THR_CLB:
        if (mx < AFS_TLA_CL - TOL) return AFS_A1A2_THR_LVR;
        return mx > AFS_TLA_CL + TOL ? AFS_A1A2_THR_MCT : AFS_A1A2_THR_CLB;
    case AFS_THR_MCT: return AFS_A1A2_THR_MCT;
    case AFS_THR_IDLE:
    case AFS_THR_RETARD: return AFS_A1A2_THR_IDLE;
    default: return a->speed_target_mach ? AFS_A1A2_MACH : AFS_A1A2_SPEED;
    }
}

static int fma_b1(const AfsState *a)
{
    switch (a->vert) {
    case AFS_VERT_SRS: case AFS_VERT_SRS_GA: return AFS_B1_SRS;
    case AFS_VERT_CLB: return AFS_B1_CLB;
    case AFS_VERT_OP_CLB: return AFS_B1_OP_CLB;
    case AFS_VERT_DES: return AFS_B1_DES;
    case AFS_VERT_OP_DES: return AFS_B1_OP_DES;
    case AFS_VERT_ALT_CPT: return a->alt_target_is_cst ? AFS_B1_ALT_CST_STAR : AFS_B1_ALT_STAR;
    case AFS_VERT_ALT: return a->alt_cst ? AFS_B1_ALT_CST : (a->alt_crz ? AFS_B1_ALT_CRZ : AFS_B1_ALT);
    case AFS_VERT_VS: return AFS_B1_VS;
    case AFS_VERT_FPA: return AFS_B1_FPA;
    case AFS_VERT_GS_CPT: return AFS_B1_GS_STAR;
    case AFS_VERT_GS: case AFS_VERT_FLARE: return AFS_B1_GS;
    default: return AFS_B1_NONE;
    }
}

static int fma_c1(const AfsState *a)
{
    switch (a->lat) {
    case AFS_LAT_RWY: return AFS_C1_RWY;
    case AFS_LAT_RWY_TRK: return AFS_C1_RWY_TRK;
    case AFS_LAT_NAV: return AFS_C1_NAV;
    case AFS_LAT_HDG: return AFS_C1_HDG;
    case AFS_LAT_TRK: return AFS_C1_TRACK;
    case AFS_LAT_LOC_CPT: return AFS_C1_LOC_STAR;
    case AFS_LAT_LOC: return AFS_C1_LOC;
    case AFS_LAT_GA_TRK: return AFS_C1_GA_TRK;
    default: return AFS_C1_NONE;
    }
}

static int fma_a3(const AfsState *a)
{
    if (a->thr_lk) return AFS_A3_THR_LK;
    if (a->lvr_asym) return AFS_A3_LVR_ASYM;
    if (a->lvr_mct) return AFS_A3_LVR_MCT;
    if (a->lvr_clb) return AFS_A3_LVR_CLB;
    return AFS_A3_NONE;
}

void afs_fill_state_wire(const AfsState *a, const AfsSensors *s, const AfsPlan *p, A380XAfsStateWire *w, uint32_t heartbeat)
{
    int climbing = a->vert == AFS_VERT_SRS || a->vert == AFS_VERT_SRS_GA || a->vert == AFS_VERT_CLB || a->vert == AFS_VERT_OP_CLB;
    int descending = a->vert == AFS_VERT_DES || a->vert == AFS_VERT_OP_DES;
    int vs_mode = a->vert == AFS_VERT_VS || a->vert == AFS_VERT_FPA;
    double vs_sel = a->vert == AFS_VERT_FPA ? a->sel_fpa : a->sel_vs;
    double alt_tgt = a->fcu_alt;
    int cst = 0;
    memset(w, 0, sizeof(*w));
    w->magic = A380X_AFS_STATE_MAGIC;
    w->wire_version = A380X_AFS_WIRE_VERSION;
    w->state_size = sizeof(*w);
    w->heartbeat = heartbeat;
    w->powered = s->powered;
    w->initialized = a->initialized;
    w->sel_speed_kt = (float)a->sel_spd;
    w->sel_mach = (float)a->sel_mach;
    w->sel_heading_deg = (float)a->sel_hdg;
    w->sel_altitude_ft = (float)a->fcu_alt;
    w->sel_vs_fpm = (float)a->sel_vs;
    w->sel_fpa_deg = (float)a->sel_fpa;
    w->speed_managed = a->spd_managed;
    w->heading_managed = a->lat == AFS_LAT_NAV || a->nav_armed || a->hdg_dashes;
    w->altitude_managed = a->vert == AFS_VERT_CLB || a->vert == AFS_VERT_DES || (a->vert == AFS_VERT_ALT && a->alt_cst);
    w->mach_mode = a->spd_managed && a->spd_preview_t <= 0.0 ? a->speed_target_mach : a->mach_mode;
    w->trk_fpa = a->trk_fpa;
    w->alt_increment_1000 = a->alt_step_1000;
    w->speed_dashes = a->spd_managed && a->spd_preview_t <= 0.0;
    w->heading_dashes = a->hdg_dashes && a->hdg_preview_t <= 0.0;
    w->vs_dashes = !vs_mode && a->vs_preview_t <= 0.0;
    w->ap1 = a->ap1;
    w->ap2 = a->ap2;
    w->fd1 = a->fd;
    w->fd2 = a->fd;
    w->athr_armed = a->athr;
    w->athr_active = a->athr && a->athr_active;
    w->loc_pb = a->loc_pb || ((a->loc_armed || a->lat == AFS_LAT_LOC_CPT || a->lat == AFS_LAT_LOC) && !a->appr_pb);
    w->appr_pb = a->appr_pb;
    w->fma_a1a2 = fma_a1a2(a, s);
    w->fma_b1 = fma_b1(a);
    w->fma_c1 = fma_c1(a);
    w->fma_a3 = fma_a3(a);
    w->nav_armed = a->nav_armed;
    w->loc_armed = a->loc_armed;
    w->gs_armed = a->gs_armed;
    if (a->vert == AFS_VERT_CLB) alt_tgt = clb_target(a, s, &cst);
    else if (a->vert == AFS_VERT_DES) alt_tgt = des_target(a, s, &cst);
    else if (a->vert == AFS_VERT_ALT_CPT || a->vert == AFS_VERT_ALT) { alt_tgt = a->alt_target; cst = a->alt_target_is_cst; }
    w->alt_armed = (climbing && alt_tgt > s->alt) || (descending && alt_tgt < s->alt) ||
                   (vs_mode && (a->fcu_alt - s->alt) * vs_sel > 0.0);
    w->clb_armed = (a->vert == AFS_VERT_SRS && (a->nav_armed || a->lat == AFS_LAT_NAV) && a->fcu_alt > s->alt) ||
                   (a->vert == AFS_VERT_ALT && a->alt_cst && a->cpt_from == AFS_VERT_CLB);
    w->des_armed = a->vert == AFS_VERT_ALT && a->alt_cst && a->cpt_from == AFS_VERT_DES;
    w->land_armed = a->appr_pb && !a->land && (a->gs_armed || a->vert == AFS_VERT_GS_CPT || a->vert == AFS_VERT_GS);
    w->alt_cst = a->alt_cst || (a->vert == AFS_VERT_ALT_CPT && a->alt_target_is_cst);
    w->alt_crz = a->alt_crz;
    w->mode_reversion = a->mode_reversion;
    w->ap_disconnect_warning = a->ap_disc_warn;
    w->athr_disconnect_warning = a->athr_disc_warn;
    w->managed_unavailable = a->managed_unavail_t > 0.0;
    w->land_active = a->land || a->flare || (a->landed && a->lat == AFS_LAT_ROLLOUT);
    w->autoland_light = a->autoland_light;
    w->flare_active = a->flare;
    w->rollout_active = a->lat == AFS_LAT_ROLLOUT || a->vert == AFS_VERT_ROLLOUT;
    w->align_active = a->align;
    w->retard_active = a->retard;
    w->go_around_active = a->go_around;
    w->land_capability = a->land_cap;
    w->des_submode = a->des_sub;
    w->fd_valid = a->out.fd_valid;
    w->fd_yaw_valid = a->out.fd_yaw_valid;
    w->vertical_guidance = a->vert != AFS_VERT_NONE;
    w->athr_driving = a->out.athr_controls;
    w->ap_controls = a->out.ap_controls;
    w->law_orders = a->out.ap_controls && s->law_ready;
    w->law_nz = (float)a->out.law_nz;
    w->law_nz_rate = (float)a->out.law_nz_rate;
    w->law_bank_deg = (float)a->out.law_bank;
    w->law_roll_rate = (float)a->out.law_roll_rate;
    w->law_roll_acc = (float)a->out.law_roll_acc;
    w->law_align = a->out.law_align;
    w->law_beta_deg = (float)a->out.law_beta;
    w->law_flare = a->out.law_flare;
    w->law_derotate = a->out.law_derotate;
    w->law_yaw = (a->lat == AFS_LAT_ROLLOUT || a->lat == AFS_LAT_GA_TRK) && a->out.yaw_controls;
    w->law_pedals = (float)a->out.pedals;
    w->speed_target_kt = (float)a->speed_target;
    w->altitude_target_ft = (float)alt_tgt;
    w->fm_altitude_constraint_ft = cst ? (float)alt_tgt : NAN;
    w->fd_pitch_error_deg = (float)a->out.fd_pitch;
    w->fd_roll_error_deg = (float)a->out.fd_roll;
    w->fd_yaw_cmd = (float)a->out.fd_yaw;
    w->xtk_nm = a->ln.valid ? (float)a->ln.xtk_nm : NAN;
    w->path_vdev_ft = (descending && a->vn.path_valid) ? (float)(s->alt - a->vn.path_alt) : NAN;
    w->active_leg = a->ln.to_leg;
    (void)p;
}
