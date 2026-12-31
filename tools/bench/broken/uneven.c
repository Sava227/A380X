/* SPDX-License-Identifier: GPL-3.0-or-later
 * Two clocks: the loops hear the whole time of a frame, the simulator goes on by a twentieth of a second at most.
 * FINDS unknown value: sim/bench/two_clocks
 * FINDS dead handle: bench/orphan
 * FINDS unknown value: sim/bench/orphan_works_again
 * SCRIPT rate 12 50
 * SCRIPT wait 5
 */
#include "plugin.h"
static XPLMDataRef period, own, seen; static float one(void *ref) { (void)ref; return 1; }
static XPLMDataRef offer(void) { return XPLMRegisterDataAccessor("bench/orphan", xplmType_Float, 0, NULL, NULL, one, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL); }
static void begin(void) { period = XPLMFindDataRef("sim/operation/misc/frame_rate_period"); own = offer(); seen = XPLMFindDataRef("bench/orphan"); }
static void each_frame(int n)
{
    static float last; float now = XPLMGetElapsedTime();
    if (n > 60 && now - last > 1.4f * XPLMGetDataf(period)) XPLMFindDataRef("sim/bench/two_clocks");
    last = now;
    if (n == 3) { XPLMUnregisterDataAccessor(own); XPLMUnregisterDataAccessor(own); }   /* the second time there is nothing to give back */
    if (n == 4 && XPLMGetDataf(seen) == 0 && XPLMFindDataRef("bench/orphan") == seen) own = offer();
    if (n == 5 && XPLMGetDataf(seen) == 1) XPLMFindDataRef("sim/bench/orphan_works_again");
}
static void finish(void) { XPLMUnregisterDataAccessor(own); }
