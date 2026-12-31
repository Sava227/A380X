/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane side of a380x_hw_keys.h: ENG switches and brake key of hardware work ENG MASTER and the parking brake.
 * Unity-build include of a380x_avionics.c after a380x_eng_start.inc and a380x_thrust.inc (the throttle calibration). */
#include "a380x_hw_keys.h"

#define HWK_ROLLING_MPS 2.6f    /* 5 kt */
#define HWK_BRAKE_SET 0.1f      /* X-Plane's own key leaves a part of 1 */
#define HWK_OFF_S 0.5f          /* so long an OFF waits while the aircraft moves */
#define HWK_OFF_OLD_S 5.0f      /* the plugin was off in between: forget it */
#define HWK_SAY_AGAIN_S 5.0f    /* the same words again: a contact may tremble */

static struct {
    struct { XPLMCommandRef handle; HwKeyPress press; } row[HWK_COUNT];
    XPLMCommandRef brake_set, brake_release;             /* of the handle in the cockpit */
    XPLMDataRef mixture, park_brake, ground_speed, on_ground;
    HwKeyOff off;
    float off_time, said_time;
    const char *said;
    int timer;
} hwk;

static void hwk_set(unsigned engines, int on)
{
    float v = (float)on;
    for (int i = 0; i < 4; ++i) if (engines >> i & 1u) XPLMSetDatavf(hwk.mixture, &v, i, 1);
}

/* X-Plane calls it once, HWK_OFF_S after the last OFF while the aircraft moved */
static float hwk_off_now(float since_call, float since_loop, int loops, void *refcon)
{
    (void)since_call; (void)since_loop; (void)loops; (void)refcon;
    if (plugin_enabled && XPLMGetElapsedTime() - hwk.off_time < HWK_OFF_OLD_S) hwk_set(hwk.off.waiting, 0);
    hwk.off.waiting = 0;
    return 0.0f;
}

/* ENG MASTER stays: a line in the log and a few words */
static void hwk_refuse(const char *line, const char *words)
{
    const float now = XPLMGetElapsedTime();
    if (hwk.said == words && now - hwk.said_time < HWK_SAY_AGAIN_S) return;
    hwk.said = words; hwk.said_time = now;
    XPLMDebugString(line);
    XPLMSpeakString(words);
}

/* Does one of these engines have to move? */
static int hwk_differs(unsigned engines, int on)
{
    float now[4] = {0};
    int i, differs = 0;
    XPLMGetDatavf(hwk.mixture, now, 0, 4);
    for (i = 0; i < 4; ++i) differs |= (engines >> i & 1u) && (now[i] > 0.5f) != on;
    return differs;
}

static void hwk_master(int number, int on, int rolling)
{
    const unsigned engines = hwk_engines(number, tcal.used.on && tcal.used.axes == 2);
    if (on) hwk.off.waiting &= ~engines;                 /* the OFF was a loose contact */
    if (number && (engines & (engines - 1)) && !(hwk.on_ground && XPLMGetDatai(hwk.on_ground))) {
        if (hwk_differs(engines, on))                    /* a failed engine must not take its neighbour with it */
            hwk_refuse("A380X hardware switches: ENG MASTER not moved, one switch for two engines works on the ground only\n",
                       "This switch has two engines. In flight use ENG MASTER in the cockpit.");
    } else if (on || !rolling) hwk_set(engines, on);
    else if (hwk_off_waits(&hwk.off, engines, XPLMGetCycleNumber())) {
        hwk.off_time = XPLMGetElapsedTime();
        XPLMSetFlightLoopCallbackInterval(hwk_off_now, HWK_OFF_S, 1, NULL);
    } else if (hwk_differs(hwk.off.latest, 0))
        hwk_refuse("A380X hardware switches: ENG MASTER not moved, several switches went OFF in one frame, as when a plug comes out\n",
                   "Several engine switches went off at once. ENG MASTER stays as it is.");
}

/* PARK BRK as with the handle in the cockpit, whose commands work the valve that keeps the pressure; fully, and at once */
static void hwk_park_brake(void)
{
    const int set = !(XPLMGetDataf(hwk.park_brake) > HWK_BRAKE_SET);
    const XPLMCommandRef handle = set ? hwk.brake_set : hwk.brake_release;
    if (handle) XPLMCommandOnce(handle);
    XPLMSetDataf(hwk.park_brake, (float)set);
}

static int hwk_handler(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    const int k = (int)(intptr_t)refcon;
    const HwKeyRow *r = &hwk_rows[k];
    const int brake = r->kind == HWK_PARK_BRAKE;
    const int ready = plugin_enabled && (brake ? hwk.park_brake != NULL : engs.initialized && hwk.mixture != NULL);
    const float speed = hwk.ground_speed ? XPLMGetDataf(hwk.ground_speed) : NAN;
    const int rolling = !(speed <= HWK_ROLLING_MPS);
    int act, through;
    (void)command;
    through = hwk_decide(r, phase == xplm_CommandBegin ? HWK_BEGIN : phase == xplm_CommandEnd ? HWK_END : HWK_CONTINUE, ready,
                         engs_own_command, r->kind == HWK_MASTER_ON && r->number && engs.starter_on[r->number - 1],
                         rolling, &hwk.row[k].press, &act);
    if (act && brake) hwk_park_brake();
    else if (act) hwk_master(r->number, r->kind == HWK_MASTER_ON, rolling);
    return through;
}

static void hwk_init(void)
{
    int k, missing;
    char line[120];
    memset(&hwk, 0, sizeof(hwk));
    hwk.mixture = XPLMFindDataRef("sim/cockpit2/engine/actuators/mixture_ratio");
    hwk.park_brake = XPLMFindDataRef("sim/flightmodel/controls/parkbrake");
    hwk.ground_speed = XPLMFindDataRef("sim/flightmodel/position/groundspeed");
    hwk.on_ground = XPLMFindDataRef("sim/flightmodel/failures/onground_any");
    hwk.brake_set = XPLMFindCommand("sim/flight_controls/park_brake_set");
    hwk.brake_release = XPLMFindCommand("sim/flight_controls/park_brake_release");
    missing = !hwk.park_brake + !hwk.brake_set + !hwk.brake_release;
    XPLMRegisterFlightLoopCallback(hwk_off_now, 0.0f, NULL);       /* sleeps until an OFF asks for it */
    hwk.timer = 1;
    for (k = 0; k < HWK_COUNT; ++k) {
        hwk.row[k].handle = XPLMFindCommand(hwk_rows[k].name);
        if (hwk.row[k].handle) XPLMRegisterCommandHandler(hwk.row[k].handle, hwk_handler, 1, (void *)(intptr_t)k);
        else ++missing;
    }
    if (!missing) return;
    snprintf(line, sizeof(line), "A380X hardware switches: X-Plane does not have %d of the %d commands and values that they need\n", missing, (int)HWK_COUNT + 3);
    XPLMDebugString(line);
}

static void hwk_shutdown(void)
{
    int k;
    for (k = 0; k < HWK_COUNT; ++k)
        if (hwk.row[k].handle) XPLMUnregisterCommandHandler(hwk.row[k].handle, hwk_handler, 1, (void *)(intptr_t)k);
    if (hwk.timer) XPLMUnregisterFlightLoopCallback(hwk_off_now, NULL);
    memset(&hwk, 0, sizeof(hwk));
}
