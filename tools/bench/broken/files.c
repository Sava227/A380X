/* SPDX-License-Identifier: GPL-3.0-or-later
 * Files that are missing or no objects, old paths, functions at the wrong moment, nonsense as argument.
 * FINDS old paths: XPLMGetSystemPath
 * FINDS missing file: bench/none.obj
 * FINDS bad file: Resources/plugins/Commands.txt
 * FINDS wrong moment: XPLMGetWeatherAtLocation
 * FINDS too often: XPLMGetWeatherAtLocation
 * FINDS unknown function: XPLMNoSuchFunction
 * FINDS not modelled: XPLMCountHotKeys
 * FINDS bad argument: XPLMDebugString
 * FINDS left behind: an object
 * FINDS left behind: a playing sound
 * FINDS too many sounds: XPLMPlayPCMOnBus
 */
#define OLD_PATHS
#include "plugin.h"
#include <stdlib.h>
static short tone[800];
static void begin(void) { char p[2048]; XPLMGetSystemPath(p); XPLMLoadObject("bench/none.obj"); XPLMLoadObject("Resources/plugins/Commands.txt"); XPLMFindSymbol("XPLMNoSuchFunction"); XPLMCountHotKeys(); XPLMDebugString(NULL); }
static float late(float a, float b, int n, void *ref) { XPLMWeatherInfo_t w = {.structSize = sizeof w}; (void)a; (void)b; (void)n; (void)ref; XPLMGetWeatherAtLocation(48, 11, 1000, &w); return 0; }
static void each_frame(int n)
{
    XPLMWeatherInfo_t w = {.structSize = sizeof w}; int i;
    XPLMGetWeatherAtLocation(48, 11, 1000, &w);
    if (n == 5) { XPLMCreateFlightLoop_t p = {sizeof p, xplm_FlightLoop_Phase_AfterFlightModel, late, NULL}; XPLMScheduleFlightLoop(XPLMCreateFlightLoop(&p), -1, 1); }
    if (n == 6) for (i = 0; i < 200; ++i) XPLMPlayPCMOnBus(tone, sizeof tone, FMOD_SOUND_FORMAT_PCM16, 8000, 1, 1, xplm_AudioInterior, NULL, NULL);
}
static void finish(void) { }
