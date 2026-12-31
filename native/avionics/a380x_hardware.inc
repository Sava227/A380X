/* SPDX-License-Identifier: GPL-3.0-or-later
 * Hardware panels, the X-Plane side (tables and the rule for the dials: a380x_hardware.h; for users: docs/HARDWARE.md).
 * X-Plane's standard commands are taken here and press the A380's own buttons, so that animation, sound, refusals and the
 * autopilot in charge are the same as with the mouse. Nothing in our plugins sends one of these commands except the bridge to
 * X-Plane's autopilot, and while that is on they pass. X-Plane's dials are written only after a panel was used: for a pilot with
 * nothing but a mouse they stay as they are. Include of a380x_avionics.c after the modules whose commands are used here. */
#include "a380x_hardware.h"

#define HW_POSITIONS 128
#define HW_REPEAT_FIRST_S 0.4f      /* a held knob button, as the FCU's own commands */
#define HW_REPEAT_S 0.08f
#define HW_ANSWER_S 0.3             /* the brake computer answers the RTO button a few pictures later */
#define HW_SETTLE_S 3.0f            /* X-Plane sets its dials itself after a new flight */
#define HW_CALM_S 0.3f              /* ... and may do so when a mode changes */
#define HW_UNIT_S 2.0f              /* X-Plane's unit is not ours: from one attempt to put it right to the next */

enum { HW_SPEED, HW_HEADING, HW_HEADING_2, HW_ALTITUDE, HW_VS, HW_FPA, HW_DIALS };
typedef struct { const A380XHwCommand *row; XPLMCommandRef stock, own, other; float next; int held; } HwStock;
typedef struct { int selector, position; XPLMCommandRef handle; } HwPosition;
typedef struct { XPLMDataRef ref; int sent; float wait; } HwUnit;

static struct {
    HwStock stock[ARRAY_LEN(a380x_hw_commands)];
    struct { XPLMDataRef state; XPLMCommandRef down, up; } selector[ARRAY_LEN(a380x_hw_selectors)];
    HwPosition position[HW_POSITIONS];
    int positions;
    XPLMCommandRef trk_fpa, step, rto;
    int rto_want; double rto_until;
    XPLMDataRef dial_ref[HW_DIALS];
    A380XHwDial dial[HW_DIALS];
    HwUnit is_mach, is_track;
    int in_use;
    unsigned modes;
    float settle, calm;
} hwp;

static void hw_press(XPLMCommandRef command) { if (command) XPLMCommandOnce(command); }

/* A pushbutton that only toggles, to a state. */
static void hw_want(int which, int want, XPLMCommandRef button) { if (fcu_toggle_is(which) != want) hw_press(button); }
static void hw_want_rto(int want, XPLMCommandRef button)    /* what was asked for counts until the answer has come */
{
    int is = fcu_authority.clock < hwp.rto_until ? hwp.rto_want : center_right.rto_arm != 0;
    if (is == want) return;
    hwp.rto_want = want; hwp.rto_until = fcu_authority.clock + HW_ANSWER_S;
    hw_press(button);
}

/* The FCU's heading is magnetic, except with TRUE selected. */
static double hw_true_offset(void)
{
    return guidance.true_heading ? guidance_inputs.true_heading_deg - guidance_inputs.heading_deg : 0.0;
}

/* What the aircraft does now into the FCU window (the "sync" buttons of other autopilots). */
static void hw_present(int act)
{
    const A380XGuidanceInputs *in = &guidance_inputs;
    switch (act) {
    case A380X_HW_HEADING:
        fcu_set_value(A380X_AFS_SET_HEADING,
                      normalized_heading(roundf((float)((guidance.trk_fpa_mode ? in->track_deg : in->heading_deg) + hw_true_offset()))));
        break;
    case A380X_HW_SPEED:
        if (guidance.mach_mode) fcu_set_value(A380X_AFS_SET_MACH, round(in->mach * 100.0) * 0.01);
        else fcu_set_value(A380X_AFS_SET_SPEED, round(in->ias_knots));
        break;
    case A380X_HW_ALTITUDE: fcu_set_value(A380X_AFS_SET_ALTITUDE, round(in->altitude_ft * 0.01) * 100.0); break;
    default:
        if (guidance.trk_fpa_mode)
            fcu_set_value(A380X_AFS_SET_FPA, round(atan2(in->vertical_speed_fpm, fmax(in->ground_speed_knots, 60.0) * 101.269) * 572.9578) * 0.1);
        else fcu_set_value(A380X_AFS_SET_VS, round(in->vertical_speed_fpm * 0.01) * 100.0);
        break;
    }
}

static void hw_act(const HwStock *h)
{
    int act = h->row->act;
    switch (act) {
    case A380X_HW_FD_ON: case A380X_HW_FD_OFF:
        hw_want(FCUT_FD, act == A380X_HW_FD_ON, h->own);
        return;
    case A380X_HW_GLIDE: hw_want(FCUT_APPR, 1, h->own); return;
    case A380X_HW_INTERVENE: hw_press(guidance.speed_managed ? h->own : h->other); return;
    case A380X_HW_RTO:
        if (XPLMGetDatai(refs.on_ground)) hw_want_rto(1, h->own);
        else hw_press(h->other);
        return;
    case A380X_HW_GO_AROUND:   /* in the air only: at the gate a touch of this button must not run up four engines */
        if (guidance_inputs.on_ground) afs_notice("No take-off thrust from the TO/GA button: set the thrust levers to FLX or TOGA.");
        else if (guidance_inputs.flap_handle_index < 1)
            afs_notice("No go-around with the flaps up. For full thrust set the thrust levers to TOGA.");
        else hw_press(h->own);
        return;
    case A380X_HW_TRKFPA: hw_want(FCUT_TRKFPA, 1, hwp.trk_fpa); break;
    case A380X_HW_HEADING: case A380X_HW_SPEED: case A380X_HW_ALTITUDE: case A380X_HW_VS: hw_present(act); break;
    default: break;
    }
    hw_press(h->own);
    hw_press(h->other);
}

static void hw_let_go(HwStock *h) { if (h->held) { h->held = 0; XPLMCommandEnd(h->own); } }

/* The mirror of the dials starts: every window but the one that was just taken is written. */
static void hw_panel_used(int taken)
{
    int i;
    if (hwp.in_use) return;
    hwp.in_use = 1;
    for (i = 0; i < HW_DIALS; ++i) if (i != taken) hwp.dial[i].known = 0;
    XPLMDebugString("A380X hardware: an autopilot panel is in use; X-Plane's dials follow the FCU from now on\n");
}

static int hw_stock_command(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    HwStock *h = (HwStock *)refcon;
    int flags = h->row->flags, act = h->row->act;
    float now = XPLMGetElapsedTime();
    (void)command;
    if (phase == xplm_CommandEnd) hw_let_go(h);
    if (!plugin_enabled || ((flags & A380X_HW_AFS) && xpap_on())) return 1;
    if (act == A380X_HW_HOLD) {
        if (phase == xplm_CommandBegin && !h->held) { h->held = 1; XPLMCommandBegin(h->own); }
    } else if (phase == xplm_CommandBegin || (phase == xplm_CommandContinue && act == A380X_HW_KNOB && now >= h->next)) {
        h->next = now + (phase == xplm_CommandBegin ? HW_REPEAT_FIRST_S : HW_REPEAT_S);
        hw_act(h);
        if (flags & A380X_HW_AFS) hw_panel_used(-1);
    }
    return (flags & A380X_HW_ALSO) != 0;
}

static int hw_position_command(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    const HwPosition *p = (const HwPosition *)refcon;
    const A380XHwSelector *row = &a380x_hw_selectors[p->selector];
    XPLMDataRef state = hwp.selector[p->selector].state;
    int to = p->position, side = row->side, at, k;
    float value = (float)to;
    (void)command;
    if (!plugin_enabled || phase != xplm_CommandBegin) return 1;
    switch (row->how) {
    case A380X_HW_TURN:   /* step by step, as the hand does; a selector that stays where it is ends it */
        for (k = 0, at = XPLMGetDatai(state); k < 8 && at != to; ++k) {
            int was = at;
            hw_press(at < to ? hwp.selector[p->selector].up : hwp.selector[p->selector].down);
            if ((at = XPLMGetDatai(state)) == was) break;
        }
        break;
    case A380X_HW_SET: XPLMSetDatai(state, to); break;
    case A380X_HW_MASTER: XPLMSetDatavf(state, &value, side, 1); break;
    case A380X_HW_AUTOBRAKE:
        if (!to) hw_want_rto(0, hwp.rto);
        center_right_autobrake_set(to);
        break;
    case A380X_HW_ND_MODE: efis_set_position(side, EFIS_MODE_UP, to); break;
    case A380X_HW_ND_RANGE: efis_set_position(side, EFIS_RANGE_UP, to); break;
    case A380X_HW_BARO_UNIT: efis_set_position(side, EFIS_BARO_UNIT, to); break;
    default: hw_want(FCUT_STEP, to, hwp.step); break;
    }
    return 1;
}

static void hw_dials_forget(void)
{
    memset(hwp.dial, 0, sizeof(hwp.dial));
    hwp.is_mach.sent = hwp.is_track.sent = -1;
    hwp.settle = HW_SETTLE_S;
}

/* X-Plane puts its dials, its autobrake switch, its transponder and its audio panel where a new flight wants them; nobody asked
 * for that in the cockpit. */
static void hw_new_flight(void)
{
    hw_dials_forget();
    center_right.ab_quiet = CR_NEW_FLIGHT_S;
    survh_new_flight();
    rmpa_new_flight();
}

/* X-Plane's unit of a dial follows the FCU; 1 when they agree. X-Plane or a panel may insist on another one: no contest in every frame. */
static int hw_unit(HwUnit *u, int ours, float dt)
{
    if (!u->ref || (XPLMGetDatai(u->ref) != 0) == ours) { u->sent = ours; return 1; }
    if (hwp.in_use && (u->sent != ours || (u->wait -= dt) <= 0.0f)) { u->sent = ours; u->wait = HW_UNIT_S; XPLMSetDatai(u->ref, ours); }
    return 0;
}

/* Every frame, after the FCU has its values. Before a panel was used: four dials and a unit are read, nothing is written. */
static void hw_update(float dt)
{
    static const int set[HW_DIALS] = {A380X_AFS_SET_SPEED, A380X_AFS_SET_HEADING, A380X_AFS_SET_HEADING, A380X_AFS_SET_ALTITUDE,
                                      A380X_AFS_SET_VS, A380X_AFS_SET_FPA};
    int managed = guidance.speed_dashes, mach = guidance.mach_mode && !managed, track = guidance.trk_fpa_mode != 0;
    int open = !guidance.vs_dashes, i;
    double offset = hw_true_offset(), speed = managed ? round(guidance.speed_target_knots) : mach ? guidance.selected_mach : guidance.selected_speed_knots;
    double window[HW_DIALS] = {speed, guidance.selected_heading_deg - offset, guidance.selected_heading_deg - offset, guidance.selected_altitude_ft,
                               open && !track ? guidance.selected_vs_fpm : 0.0, open && track ? guidance.selected_fpa_deg : 0.0};
    const double step[HW_DIALS] = {mach ? 0.01 : 1.0, 1.0, 1.0, 100.0, 100.0, 0.1};
    unsigned modes = (unsigned)guidance.lateral_mode | (unsigned)guidance.vertical_mode << 8 | (unsigned)(guidance.ap1 != 0) << 16
        | (unsigned)(guidance.ap2 != 0) << 17 | (unsigned)(guidance.athr_armed != 0) << 18 | (unsigned)managed << 19
        | (unsigned)track << 20 | (unsigned)open << 21 | (unsigned)(guidance.fd1 != 0) << 22 | (unsigned)(guidance.heading_dashes != 0) << 23;
    if (!guidance_inputs.powered || xpap_on() || wasm_owned(A380X_WASM_OWNS_AUTOPILOT) || center_right_sim_flag(0)) { hw_dials_forget(); return; }
    if (center_right_sim_flag(1)) return;   /* paused: nobody takes a value now; what a panel sets meanwhile counts afterwards */
    dt = isfinite(dt) && dt > 0.0f ? fminf(dt, 0.1f) : 0.0f;
    if (hwp.settle > 0.0f) hwp.settle -= dt;
    if (modes != hwp.modes) { hwp.modes = modes; hwp.calm = HW_CALM_S; } else if (hwp.calm > 0.0f) hwp.calm -= dt;
    if (!hw_unit(&hwp.is_mach, mach, dt) || speed <= 0.0) { hwp.dial[HW_SPEED].known = 0; window[HW_SPEED] = NAN; }    /* the speed waits for its unit */
    if (hwp.in_use) hw_unit(&hwp.is_track, track, dt);
    for (i = 0; i < (hwp.in_use ? HW_DIALS : HW_VS); ++i) {
        int listen = hwp.settle <= 0.0f && hwp.calm <= 0.0f && (i < HW_VS || (open && track == (i == HW_FPA)));
        double dial;
        if (!hwp.dial_ref[i]) continue;
        dial = XPLMGetDataf(hwp.dial_ref[i]);
        switch (a380x_hw_dial(&hwp.dial[i], window[i], dial, step[i], i == HW_HEADING || i == HW_HEADING_2 ? 360.0 : 0.0, listen, hwp.in_use)) {
        case A380X_HW_TAKE:
            fcu_set_value(i == HW_SPEED && mach ? A380X_AFS_SET_MACH : set[i], i == HW_HEADING || i == HW_HEADING_2 ? dial + offset : dial);
            hw_panel_used(i);
            break;
        case A380X_HW_WRITE: XPLMSetDataf(hwp.dial_ref[i], (float)window[i]); break;
        default: break;
        }
    }
}

static void hw_shutdown(void)
{
    int i;
    for (i = 0; i < ARRAY_LEN(hwp.stock); ++i) if (hwp.stock[i].stock) {
        hw_let_go(&hwp.stock[i]);
        XPLMUnregisterCommandHandler(hwp.stock[i].stock, hw_stock_command, 1, &hwp.stock[i]);
    }
    for (i = 0; i < hwp.positions; ++i) XPLMUnregisterCommandHandler(hwp.position[i].handle, hw_position_command, 1, &hwp.position[i]);
    memset(&hwp, 0, sizeof(hwp));
}

/* Whatever is not there is left out; the rest works. */
static void hw_init(void)
{
    static const char *const dials[HW_DIALS] = {
        "sim/cockpit2/autopilot/airspeed_dial_kts_mach", "sim/cockpit2/autopilot/heading_dial_deg_mag_pilot",
        "sim/cockpit2/autopilot/heading_dial_deg_mag_copilot", "sim/cockpit2/autopilot/altitude_dial_ft",
        "sim/cockpit2/autopilot/vvi_dial_fpm", "sim/cockpit2/autopilot/fpa"};
    int i, n, commands = 0, missing = 0;
    char text[160];
    memset(&hwp, 0, sizeof(hwp));
    hwp.trk_fpa = XPLMFindCommand("a380x/xp12/fcu/trk_fpa_toggle");
    hwp.step = XPLMFindCommand("a380x/xp12/fcu/altitude_step_toggle");
    hwp.rto = XPLMFindCommand("a380x/xp12/center_right/rto_toggle");
    for (i = 0; i < ARRAY_LEN(a380x_hw_selectors); ++i) {   /* first: some standard commands use them */
        const A380XHwSelector *row = &a380x_hw_selectors[i];
        char name[128], key[24], word[24];
        if (row->state) hwp.selector[i].state = XPLMFindDataRef(row->state);
        if (row->down) { hwp.selector[i].down = XPLMFindCommand(row->down); hwp.selector[i].up = XPLMFindCommand(row->up); }
        if ((row->state && !hwp.selector[i].state) || (row->down && (!hwp.selector[i].down || !hwp.selector[i].up))) { ++missing; continue; }
        for (n = 0; hwp.positions < HW_POSITIONS && a380x_hw_word(row->keys, n, 0, key, sizeof(key)); ++n) {
            HwPosition *p = &hwp.position[hwp.positions];
            a380x_hw_word(row->names, n, 1, word, sizeof(word));
            snprintf(name, sizeof(name), "a380x/xp12/%s%s", row->path, key);
            snprintf(text, sizeof(text), "%s: %s", row->label, word);
            p->selector = i; p->position = n;
            if (!(p->handle = XPLMCreateCommand(name, text))) { ++missing; continue; }
            XPLMRegisterCommandHandler(p->handle, hw_position_command, 1, p);
            ++hwp.positions;
        }
    }
    for (i = 0; i < ARRAY_LEN(a380x_hw_commands); ++i) {
        HwStock *h = &hwp.stock[i];
        h->row = &a380x_hw_commands[i];
        if (h->row->own) h->own = XPLMFindCommand(h->row->own);
        if (h->row->other) h->other = XPLMFindCommand(h->row->other);
        if ((!h->own && h->row->own) || (!h->other && h->row->other) || !(h->stock = XPLMFindCommand(h->row->stock))) { ++missing; continue; }
        XPLMRegisterCommandHandler(h->stock, hw_stock_command, 1, h);
        ++commands;
    }
    for (i = 0; i < HW_DIALS; ++i) hwp.dial_ref[i] = XPLMFindDataRef(dials[i]);
    hwp.is_mach.ref = XPLMFindDataRef("sim/cockpit2/autopilot/airspeed_is_mach");
    hwp.is_track.ref = XPLMFindDataRef("sim/cockpit2/autopilot/trk_fpa");
    hw_dials_forget();
    snprintf(text, sizeof(text), "A380X hardware: %d of X-Plane's commands work the cockpit, %d direct switch positions, %d not available\n",
             commands, hwp.positions, missing);
    XPLMDebugString(text);
}
