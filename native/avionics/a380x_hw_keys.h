/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane's own engine and brake commands, as hardware and the keyboard send them, and what they mean in this cockpit.
 * No X-Plane calls; the X-Plane side is a380x_hw_keys.inc.
 *
 * X-Plane assigns them by itself: engage_starter_N and shut_down_N to the ENG switches of a Thrustmaster TCA quadrant
 * ("Resources/joystick configs", TCA Q-Eng 1&2 and 3&4), engage_starter_N also to Ctrl+1..4, brakes_toggle_regular to B
 * and to the brake button of most joysticks. Its engage_starter only turns the starter: ENG MASTER stays where it is and
 * the engine never starts. Its brake key sets half a parking brake. */
#ifndef A380X_HW_KEYS_H
#define A380X_HW_KEYS_H

typedef enum { HWK_MASTER_ON, HWK_MASTER_OFF, HWK_PARK_BRAKE } HwKeyKind;
typedef struct { const char *name; HwKeyKind kind; int number; } HwKeyRow;   /* number of the ENG switch, 0: all engines */

static const HwKeyRow hwk_rows[] = {
    {"sim/starters/engage_starter_1", HWK_MASTER_ON, 1}, {"sim/starters/engage_starter_2", HWK_MASTER_ON, 2},
    {"sim/starters/engage_starter_3", HWK_MASTER_ON, 3}, {"sim/starters/engage_starter_4", HWK_MASTER_ON, 4},
    {"sim/engines/engage_starters", HWK_MASTER_ON, 0},   /* its counterpart sim/starters/shut_down does the right thing itself */
    {"sim/starters/shut_down_1", HWK_MASTER_OFF, 1}, {"sim/starters/shut_down_2", HWK_MASTER_OFF, 2},
    {"sim/starters/shut_down_3", HWK_MASTER_OFF, 3}, {"sim/starters/shut_down_4", HWK_MASTER_OFF, 4},
    {"sim/flight_controls/brakes_toggle_regular", HWK_PARK_BRAKE, 0},
};
enum { HWK_COUNT = (int)(sizeof(hwk_rows) / sizeof(hwk_rows[0])) };

/* The engines of one ENG switch, bit 0 = engine 1. When the flyPad's throttle calibration has two levers for four engines,
 * the switches below them go with the levers: ENG 1 has engines 1 and 2, ENG 2 has 3 and 4. */
static unsigned hwk_engines(int number, int two_levers)
{
    if (!number) return 15u;
    return two_levers && number <= 2 ? 3u << (2 * number - 2) : 1u << (number - 1);
}

typedef enum { HWK_BEGIN, HWK_CONTINUE, HWK_END } HwKeyPhase;
typedef struct { int passed, taken; } HwKeyPress;   /* presses under way (two devices: two): left to X-Plane, kept from it */

/* One call of a command. ours: the engine start itself turns the starter with it. starter_on: it does so now. rolling: the
 * aircraft moves faster than 5 kt. *act = 1: do what the row says. Returns 1: X-Plane gets the call too. X-Plane must see as
 * many ends as begins, also when two devices send the same command or the switch was on before the aircraft was loaded. */
static int hwk_decide(const HwKeyRow *r, HwKeyPhase phase, int enabled, int ours, int starter_on, int rolling,
                      HwKeyPress *press, int *act)
{
    *act = 0;
    if (ours) return 1;
    if (phase == HWK_BEGIN) {
        *act = enabled && !(r->kind == HWK_PARK_BRAKE && rolling);
        if (*act) ++press->taken; else ++press->passed;
        return !*act;
    }
    /* The switch of a quadrant stays pressed for the whole flight. The engine start holds the starter with the same command,
     * and only as long as it does the starter may turn, also when the switch went ON while the plugin was off. */
    if (phase == HWK_CONTINUE) return starter_on || (press->passed > 0 && !(enabled && r->kind == HWK_MASTER_ON));
    if (press->passed) { --press->passed; return 1; }
    if (press->taken) { --press->taken; return 0; }
    return 1;
}

/* ENG OFF while the aircraft moves waits for half a second: after a loose contact the switch is ON again by then. And when a
 * plug comes out, or goes in with its switches at OFF, several switches are OFF in the same frame: then no engine stops, and
 * the pilot hears it, for two fingers can do that as well. Standing, OFF is OFF at once. Bit 0 = engine 1. */
typedef struct { unsigned waiting, latest; int frame; } HwKeyOff;   /* latest: the engines that went OFF in this frame */

/* 1: these engines wait now; 0: several switches at once, those of this frame wait no longer */
static int hwk_off_waits(HwKeyOff *off, unsigned engines, int frame)
{
    if (off->frame != frame) off->latest = 0;
    off->frame = frame;
    off->latest |= engines;
    if (off->latest == engines) { off->waiting |= engines; return 1; }
    off->waiting &= ~off->latest;
    return 0;
}

#endif
