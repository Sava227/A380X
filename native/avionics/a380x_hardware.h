/* SPDX-License-Identifier: GPL-3.0-or-later
 * Hardware that knows only X-Plane's own commands and datarefs (docs/HARDWARE.md): which A380 control each standard command
 * means, one command per position of the rotary switches, and the rule that keeps X-Plane's autopilot dials and the FCU
 * windows the same. No X-Plane calls here; the X-Plane side is a380x_hardware.inc. */
#ifndef A380X_HARDWARE_H
#define A380X_HARDWARE_H
#include <math.h>

/* ---- X-Plane's standard commands ---- */
enum {   /* what has to be done or known before the buttons are pressed */
    A380X_HW_KEY,           /* nothing: one press */
    A380X_HW_KNOB,          /* one detent, and more of them while the button is held */
    A380X_HW_HOLD,          /* held as long as the button */
    A380X_HW_HEADING,       /* the present heading (track with TRK/FPA) into its window */
    A380X_HW_SPEED,         /* the present speed */
    A380X_HW_ALTITUDE,      /* the present altitude */
    A380X_HW_VS,            /* the present vertical speed */
    A380X_HW_TRKFPA,        /* TRK/FPA on */
    A380X_HW_INTERVENE,     /* selected when managed, else managed again */
    A380X_HW_FD_ON, A380X_HW_FD_OFF, A380X_HW_GLIDE,   /* only when it is not so already */
    A380X_HW_GO_AROUND, A380X_HW_RTO,
};
enum {
    A380X_HW_AFS = 1,       /* belongs to the autopilot: X-Plane's own while the bridge to it is switched on */
    A380X_HW_ALSO = 2,      /* X-Plane gets the command as well */
};
/* The buttons of the A380: `own`, and with INTERVENE `other` instead of it, else after it. */
typedef struct { const char *stock; int act, flags; const char *own, *other; } A380XHwCommand;

#define HW_FCU(name) "a380x/xp12/fcu/" name
#define HW_AP(stock, act, own) {"sim/autopilot/" stock, A380X_HW_##act, A380X_HW_AFS, own, 0}
#define HW_AP2(stock, act, own, other) {"sim/autopilot/" stock, A380X_HW_##act, A380X_HW_AFS, own, other}
static const A380XHwCommand a380x_hw_commands[] = {
    /* knobs */
    HW_AP("airspeed_up", KNOB, HW_FCU("speed_up")), HW_AP("airspeed_down", KNOB, HW_FCU("speed_down")),
    HW_AP("heading_up", KNOB, HW_FCU("heading_up")), HW_AP("heading_down", KNOB, HW_FCU("heading_down")),
    HW_AP("heading_copilot_up", KNOB, HW_FCU("heading_up")), HW_AP("heading_copilot_down", KNOB, HW_FCU("heading_down")),
    HW_AP("altitude_up", KNOB, HW_FCU("altitude_up")), HW_AP("altitude_down", KNOB, HW_FCU("altitude_down")),
    HW_AP("vertical_speed_up", KNOB, HW_FCU("vertical_speed_up")), HW_AP("vertical_speed_down", KNOB, HW_FCU("vertical_speed_down")),
    HW_AP("nose_up", KNOB, HW_FCU("vertical_speed_up")), HW_AP("nose_down", KNOB, HW_FCU("vertical_speed_down")),
    HW_AP("nose_up_pitch_mode", KNOB, HW_FCU("vertical_speed_up")), HW_AP("nose_down_pitch_mode", KNOB, HW_FCU("vertical_speed_down")),
    /* lateral */
    HW_AP("heading", KEY, HW_FCU("heading_pull")), HW_AP("track", TRKFPA, HW_FCU("heading_pull")),
    HW_AP("heading_hold", HEADING, HW_FCU("heading_pull")), HW_AP("wing_leveler", HEADING, HW_FCU("heading_pull")),
    HW_AP("rate_hold", HEADING, HW_FCU("heading_pull")),
    HW_AP2("attitude", HEADING, HW_FCU("heading_pull"), HW_FCU("vertical_speed_pull")),
    HW_AP2("return_to_level", HEADING, HW_FCU("heading_pull"), HW_FCU("vertical_speed_push")),
    HW_AP("heading_sync", HEADING, 0), HW_AP("heading_sync_pilot", HEADING, 0), HW_AP("heading_sync_copilot", HEADING, 0),
    HW_AP("hdg_nav", KEY, HW_FCU("heading_push")), HW_AP("gpss", KEY, HW_FCU("heading_push")),
    HW_AP("NAV", KEY, HW_FCU("loc_toggle")), HW_AP("back_course", KEY, HW_FCU("loc_toggle")),
    HW_AP("approach", KEY, HW_FCU("approach_toggle")), HW_AP("glide_slope", GLIDE, HW_FCU("approach_toggle")),
    /* vertical */
    HW_AP("altitude_hold", KEY, HW_FCU("altitude_hold")), HW_AP("altitude_arm", KEY, HW_FCU("altitude_pull")),
    HW_AP("level_change", KEY, HW_FCU("altitude_pull")), HW_AP("alt_intv", KEY, HW_FCU("altitude_pull")),
    HW_AP("altitude_sync", ALTITUDE, 0),
    HW_AP("vnav", KEY, HW_FCU("altitude_push")), HW_AP("vnav_spd", KEY, HW_FCU("altitude_push")), HW_AP("FMS", KEY, HW_FCU("altitude_push")),
    HW_AP("vertical_speed", KEY, HW_FCU("vertical_speed_pull")), HW_AP("alt_vs", KEY, HW_FCU("vertical_speed_pull")),
    HW_AP("vertical_speed_pre_sel", KEY, HW_FCU("vertical_speed_pull")),
    HW_AP("vertical_speed_sync", VS, 0), HW_AP("pitch_sync", VS, 0),
    HW_AP("fpa", TRKFPA, HW_FCU("vertical_speed_pull")), HW_AP("trkfpa", KEY, HW_FCU("trk_fpa_toggle")),
    /* speed */
    HW_AP("airspeed_sync", SPEED, HW_FCU("speed_pull")), HW_AP("knots_mach_toggle", KEY, HW_FCU("speed_mach_toggle")),
    HW_AP2("spd_intv", INTERVENE, HW_FCU("speed_pull"), HW_FCU("speed_push")),
    /* flight directors: one pushbutton for both sides, as on the FCU */
    HW_AP("fdir_on", FD_ON, HW_FCU("fd_toggle")), HW_AP("fdir2_on", FD_ON, HW_FCU("fd_toggle")),
    HW_AP("fdir_command_bars_on", FD_ON, HW_FCU("fd_toggle")), HW_AP("fdir2_command_bars_on", FD_ON, HW_FCU("fd_toggle")),
    HW_AP("fdir_command_bars_off", FD_OFF, HW_FCU("fd_toggle")), HW_AP("fdir2_command_bars_off", FD_OFF, HW_FCU("fd_toggle")),
    HW_AP("fdir_toggle", KEY, HW_FCU("fd_toggle")), HW_AP("fdir2_toggle", KEY, HW_FCU("fd_toggle")),
    HW_AP("fdir_command_bars_toggle", KEY, HW_FCU("fd_toggle")), HW_AP("fdir2_command_bars_toggle", KEY, HW_FCU("fd_toggle")),
    HW_AP("take_off_go_around", GO_AROUND, "a380x/xp12/thrust/levers_toga"),
    /* the red button of an Airbus sidestick; which stick has priority is X-Plane's as before */
    {"sim/autopilot/priority_pb_left", A380X_HW_HOLD, A380X_HW_ALSO, "a380x/xp12/glareshield/takeover_left", 0},
    {"sim/autopilot/priority_pb_right", A380X_HW_HOLD, A380X_HW_ALSO, "a380x/xp12/glareshield/takeover_right", 0},
    /* wipers and ENG START selector: X-Plane's own switches turn as before */
    {"sim/systems/wipers_up", A380X_HW_KEY, A380X_HW_ALSO, "a380x/xp12/wipers/captain_selector_right", 0},
    {"sim/systems/wipers_dn", A380X_HW_KEY, A380X_HW_ALSO, "a380x/xp12/wipers/captain_selector_left", 0},
    {"sim/systems/wipers2_up", A380X_HW_KEY, A380X_HW_ALSO, "a380x/xp12/wipers/first_officer_selector_right", 0},
    {"sim/systems/wipers2_dn", A380X_HW_KEY, A380X_HW_ALSO, "a380x/xp12/wipers/first_officer_selector_left", 0},
    {"sim/starters/eng_mode_crank", A380X_HW_KEY, 0, "a380x/xp12/eng_start/selector_crank", 0},
    {"sim/starters/eng_mode_norm", A380X_HW_KEY, 0, "a380x/xp12/eng_start/selector_norm", 0},
    {"sim/starters/eng_mode_start", A380X_HW_KEY, 0, "a380x/xp12/eng_start/selector_start", 0},
    /* autobrake: X-Plane's own switch rests at OFF here, so that its "off", "up" and "down" would do nothing or arm RTO */
    {"sim/flight_controls/brakes_off_auto", A380X_HW_KEY, 0, "a380x/xp12/center_right/autobrake_disarm", 0},
    {"sim/flight_controls/brakes_1_auto", A380X_HW_KEY, 0, "a380x/xp12/center_right/autobrake_lo", 0},
    {"sim/flight_controls/brakes_2_auto", A380X_HW_KEY, 0, "a380x/xp12/center_right/autobrake_2", 0},
    {"sim/flight_controls/brakes_3_auto", A380X_HW_KEY, 0, "a380x/xp12/center_right/autobrake_3", 0},
    {"sim/flight_controls/brakes_max_auto", A380X_HW_KEY, 0, "a380x/xp12/center_right/autobrake_hi", 0},
    {"sim/flight_controls/brakes_up_auto", A380X_HW_KEY, 0, "a380x/xp12/center_right/autobrake_up", 0},
    {"sim/flight_controls/brakes_dn_auto", A380X_HW_KEY, 0, "a380x/xp12/center_right/autobrake_down", 0},
    /* In flight there is no RTO: then it comes from a quadrant with the A380's selector, where X-Plane's profile has it for BTV. */
    {"sim/flight_controls/brakes_rto_auto", A380X_HW_RTO, 0, "a380x/xp12/center_right/rto_toggle", "a380x/xp12/center_right/autobrake_btv"},
    /* ND mode: X-Plane's own steps leave ARC out */
    {"sim/instruments/EFIS_mode_up", A380X_HW_KEY, 0, "a380x/xp12/efis/captain/mode_up", 0},
    {"sim/instruments/EFIS_mode_dn", A380X_HW_KEY, 0, "a380x/xp12/efis/captain/mode_down", 0},
    {"sim/instruments/EFIS_copilot_mode_up", A380X_HW_KEY, 0, "a380x/xp12/efis/first_officer/mode_up", 0},
    {"sim/instruments/EFIS_copilot_mode_dn", A380X_HW_KEY, 0, "a380x/xp12/efis/first_officer/mode_down", 0},
};
#undef HW_AP
#undef HW_AP2
#undef HW_FCU

/* ---- one command for each position ---- */
enum {
    A380X_HW_TURN,          /* the control has a command for one step each way: turn it there, with its click */
    A380X_HW_SET,           /* X-Plane's switch, set by value */
    A380X_HW_MASTER,        /* one of X-Plane's four fuel levers */
    A380X_HW_AUTOBRAKE, A380X_HW_ND_MODE, A380X_HW_ND_RANGE, A380X_HW_BARO_UNIT, A380X_HW_ALTITUDE_STEP,
};
/* Command a380x/xp12/<path><key>, one per word of `keys`; the words of `names` say the positions as on the panel. */
typedef struct {
    const char *path, *label, *keys, *names;
    int how, side;
    const char *state, *down, *up;
} A380XHwSelector;

#define HW_X "a380x/xp12/"
#define HW_LR(ref) HW_X ref, HW_X ref "_left", HW_X ref "_right"
#define HW_UD(ref) HW_X ref, HW_X ref "_down", HW_X ref "_up"
#define HW_MASTER(n) {"eng_master/" #n "_", "ENG " #n " MASTER switch", "off on", "OFF ON", A380X_HW_MASTER, n - 1, \
                      "sim/cockpit2/engine/actuators/mixture_ratio", 0, 0}
#define HW_ADIRS(n) {"adirs/ir" n "_mode_", "IR " n " mode selector", "off nav att", "OFF NAV ATT", A380X_HW_TURN, 0, \
                     HW_X "adirs/ir" n "_mode", HW_X "adirs/ir" n "_mode_down", HW_X "adirs/ir" n "_mode_up"}
static const A380XHwSelector a380x_hw_selectors[] = {
    {"center_right/autobrake_", "AUTO BRK selector", "disarm btv lo 2 3 hi", "DISARM BTV LO 2 3 HI", A380X_HW_AUTOBRAKE, 0, 0, 0, 0},
    {"center_right/antiskid_", "A/SKID switch", "off on", "OFF ON", A380X_HW_TURN, 0, HW_X "center_right/antiskid_on",
     HW_X "center_right/antiskid_toggle", HW_X "center_right/antiskid_toggle"},
    {"efis/captain/mode_", "ND mode CAPT", "ls vor nav arc plan", "LS VOR NAV ARC PLAN", A380X_HW_ND_MODE, 0, 0, 0, 0},
    {"efis/captain/range_", "ND range CAPT", "zoom 10 20 40 80 160 320 640", "ZOOM 10 20 40 80 160 320 640", A380X_HW_ND_RANGE, 0, 0, 0, 0},
    {"efis/captain/baro_", "Barometer unit CAPT", "hpa inhg", "hPa inHg", A380X_HW_BARO_UNIT, 0, 0, 0, 0},
    {"efis/first_officer/mode_", "ND mode F/O", "ls vor nav arc plan", "LS VOR NAV ARC PLAN", A380X_HW_ND_MODE, 1, 0, 0, 0},
    {"efis/first_officer/range_", "ND range F/O", "zoom 10 20 40 80 160 320 640", "ZOOM 10 20 40 80 160 320 640", A380X_HW_ND_RANGE, 1, 0, 0, 0},
    {"efis/first_officer/baro_", "Barometer unit F/O", "hpa inhg", "hPa inHg", A380X_HW_BARO_UNIT, 1, 0, 0, 0},
    {"fcu/altitude_step_", "FCU altitude knob steps", "100 1000", "100 1000", A380X_HW_ALTITUDE_STEP, 0, 0, 0, 0},
    {"wipers/captain_", "WIPER CAPT", "off slow fast", "OFF SLOW FAST", A380X_HW_TURN, 0, HW_LR("wipers/captain_selector")},
    {"wipers/first_officer_", "WIPER F/O", "off slow fast", "OFF SLOW FAST", A380X_HW_TURN, 0, HW_LR("wipers/first_officer_selector")},
    HW_ADIRS("1"), HW_ADIRS("2"), HW_ADIRS("3"),
    {"eng_start/selector_", "ENG START selector", "crank norm start", "CRANK NORM IGN_START", A380X_HW_TURN, 0, HW_LR("eng_start/selector")},
    HW_MASTER(1), HW_MASTER(2), HW_MASTER(3), HW_MASTER(4),
    {"elec/bat_selector_", "BAT voltage selector", "ess apu off bat1 bat2", "ESS APU OFF BAT_1 BAT_2", A380X_HW_TURN, 0,
     HW_X "elec/bat/selector", HW_X "elec/bat_selector_left", HW_X "elec/bat_selector_right"},
    {"elec/lights/nose_", "NOSE light switch", "off taxi to", "OFF TAXI T.O", A380X_HW_TURN, 0,
     HW_X "elec/lights/nose_switch", HW_X "elec/lights/nose_down", HW_X "elec/lights/nose_up"},
    {"elec/lights/strobe_", "STROBE light switch", "off auto on", "OFF AUTO ON", A380X_HW_TURN, 0,
     HW_X "elec/lights/strobe_switch", HW_X "elec/lights/strobe_down", HW_X "elec/lights/strobe_up"},
    {"cockpit/logo_lt_", "LOGO light switch", "off auto on", "OFF AUTO ON", A380X_HW_TURN, 0, HW_UD("cockpit/logo_lt")},
    {"cockpit/wing_lt_", "WING light switch", "off on", "OFF ON", A380X_HW_TURN, 0, HW_UD("cockpit/wing_lt")},
    {"cockpit/rwy_turn_off_", "RWY TURN OFF light switch", "off on", "OFF ON", A380X_HW_TURN, 0, HW_UD("cockpit/rwy_turn_off")},
    {"cockpit/storm_lt_", "STORM light switch", "off on", "OFF ON", A380X_HW_TURN, 0, HW_UD("cockpit/storm_lt")},
    {"cockpit/stby_compass_lt_", "STBY COMPASS light switch", "off ice compass", "OFF ICE_IND STBY_COMPASS", A380X_HW_TURN, 0, HW_UD("cockpit/stby_compass_lt")},
    {"cockpit/emer_exit_lt_", "EMER EXIT light switch", "off arm on", "OFF ARM ON", A380X_HW_TURN, 0, HW_UD("cockpit/emer_exit_lt")},
    {"ovhd/seat_belts_", "SEAT BELTS signs", "off auto on", "OFF AUTO ON", A380X_HW_SET, 0, "sim/cockpit2/switches/fasten_seat_belts", 0, 0},
    {"ovhd/no_mobile_", "NO MOBILE signs", "off auto on", "OFF AUTO ON", A380X_HW_SET, 0, "sim/cockpit2/switches/no_smoking", 0, 0},
    {"ovhd/ann_lt_", "ANN LT switch", "test bright dim", "TEST BRT DIM", A380X_HW_TURN, 0,    /* TEST is 0 and at the top */
     HW_X "ovhd/ann_lt", HW_X "ovhd/ann_lt_up", HW_X "ovhd/ann_lt_down"},
    {"cockpit/xbleed_", "X BLEED selector", "shut auto open", "CLOSE AUTO OPEN", A380X_HW_TURN, 0, HW_LR("cockpit/xbleed")},
    {"switching/att_hdg_", "SWITCHING ATT HDG", "captain norm first_officer", "CAPT NORM F/O", A380X_HW_TURN, 0, HW_LR("switching/att_hdg")},
    {"switching/air_data_", "SWITCHING AIR DATA", "captain norm first_officer", "CAPT NORM F/O", A380X_HW_TURN, 0, HW_LR("switching/air_data")},
    {"switching/fms_", "SWITCHING FMS", "both_on_2 norm both_on_1", "BOTH_ON_2 NORM BOTH_ON_1", A380X_HW_TURN, 0, HW_LR("switching/fms")},
};
#undef HW_ADIRS
#undef HW_MASTER
#undef HW_UD
#undef HW_LR
#undef HW_X

/* Word n of a list into out, 0 when there is none. An underscore in a panel name is a space (`spaces`). */
static int a380x_hw_word(const char *list, int n, int spaces, char *out, int size)
{
    int i = 0;
    while (n > 0 && *list) if (*list++ == ' ') --n;
    for (; *list && *list != ' ' && i < size - 1; ++list) out[i++] = spaces && *list == '_' ? ' ' : *list;
    out[i] = 0;
    return i > 0;
}

/* ---- X-Plane's autopilot dials and the FCU windows ----
 * Panels with a display read X-Plane's dials, and some software writes them. Whoever changed last wins, and nobody answers his own
 * echo: what X-Plane makes of our value in the next frames is no wish, and what the autopilot has not taken goes back. */
enum { A380X_HW_NOTHING, A380X_HW_WRITE, A380X_HW_TAKE };
typedef struct { int known, quiet, wait, differs; double fcu, dial; } A380XHwDial;
#define A380X_HW_QUIET 3    /* frames in which X-Plane may round what was written */
#define A380X_HW_WAIT 5     /* frames in which the autopilot answers (its state comes a frame or two later) */

static int a380x_hw_same(double a, double b, double step, double round_trip)
{
    double d = fabs(a - b);
    if (round_trip > 0.0) { d = fmod(d, round_trip); d = fmin(d, round_trip - d); }
    return d < step * 0.02;
}

/* One frame of one window. fcu: its value, dial: X-Plane's; step: one detent; round_trip: 360 for a heading, else 0;
 * listen: a change from outside is the pilot's wish now; drive: X-Plane's dial is kept at our value. */
static int a380x_hw_dial(A380XHwDial *d, double fcu, double dial, double step, double round_trip, int listen, int drive)
{
    int moved, turned, write = 0;
    if (!isfinite(fcu) || !isfinite(dial)) return A380X_HW_NOTHING;
    moved = d->known && !a380x_hw_same(dial, d->dial, step, round_trip);
    turned = !d->known || !a380x_hw_same(fcu, d->fcu, step, round_trip);
    d->known = 1; d->fcu = fcu; d->dial = dial;
    if (a380x_hw_same(fcu, dial, step, round_trip)) {
        d->wait = d->differs = 0;
        if (d->quiet) --d->quiet;
        return A380X_HW_NOTHING;
    }
    if (moved && listen && !d->quiet && fabs(dial / step - floor(dial / step + 0.5)) < 0.02) {
        d->wait = A380X_HW_WAIT; d->differs = 0;
        return A380X_HW_TAKE;
    }
    if (d->wait) write = --d->wait == 0;             /* no answer, or another value */
    else if (turned) { write = 1; d->differs = 0; }
    else if (moved && !d->differs) d->differs = 1;   /* X-Plane moved it by itself: put right once, when things are calm */
    else if (d->differs == 1 && listen && !d->quiet) { write = 1; d->differs = 2; }
    if (d->quiet) --d->quiet;
    if (!write || !drive) return A380X_HW_NOTHING;
    d->dial = fcu; d->quiet = A380X_HW_QUIET;
    return A380X_HW_WRITE;
}
#endif
