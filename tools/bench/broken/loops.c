/* SPDX-License-Identifier: GPL-3.0-or-later
 * Flight loops that change themselves, are used when they are gone, or stay behind.
 * FINDS loop changes itself: XPLMDestroyFlightLoop
 * FINDS loop changes itself: XPLMSetFlightLoopCallbackInterval
 * FINDS dead handle: XPLMScheduleFlightLoop
 * FINDS made twice: XPLMRegisterFlightLoopCallback
 * FINDS left behind: a flight loop
 */
#include "plugin.h"
static XPLMFlightLoopID self;
static float own(float a, float b, int n, void *ref) { (void)a; (void)b; (void)n; (void)ref; XPLMDestroyFlightLoop(self); return 0; }
static float old(float a, float b, int n, void *ref) { (void)a; (void)b; (void)n; (void)ref; XPLMSetFlightLoopCallbackInterval(old, 1, 1, NULL); return 1; }
static void begin(void) { XPLMCreateFlightLoop_t p = {sizeof p, xplm_FlightLoop_Phase_AfterFlightModel, own, NULL}; self = XPLMCreateFlightLoop(&p); XPLMScheduleFlightLoop(self, -1, 1); XPLMRegisterFlightLoopCallback(old, 1, NULL); XPLMRegisterFlightLoopCallback(old, 1, NULL); }
static void each_frame(int n) { if (n == 40) XPLMScheduleFlightLoop(self, -1, 1); }
static void finish(void) { }
