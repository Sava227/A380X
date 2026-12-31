/* SPDX-License-Identifier: GPL-3.0-or-later
 * The sound part of the broken plugins. Each of them shows one family of faults, and "bench.py prove" looks whether the
 * bench writes them down: the FINDS lines at the top of a file say what must be found (nothing: no fault at all), SCRIPT
 * lines what the pilot does meanwhile, GUARD asks for guard malloc, TWICE loads the file as two plugins, HANG says how
 * many seconds without a frame count as a hang. */
#include <stdio.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMInstance.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMScenery.h"
#include "XPLMSound.h"
#include "XPLMUtilities.h"
#include "XPLMWeather.h"
#ifndef START
#define START 1
#endif
#ifndef ENABLE
#define ENABLE 1
#endif

static void begin(void); static void each_frame(int n); static void finish(void);
static float loop(float since, float since_loop, int counter, void *ref) { static int n; (void)since; (void)since_loop; (void)counter; (void)ref; each_frame(++n); return -1; }
PLUGIN_API int XPluginStart(char *name, char *sig, char *text)
{
    strcpy(name, "Broken"); strcpy(sig, "bench.broken"); strcpy(text, "Shows the test bench a fault");
#ifndef OLD_PATHS
    XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);
#endif
    begin(); return START;
}
PLUGIN_API void XPluginStop(void) { finish(); }
PLUGIN_API int XPluginEnable(void) { if (ENABLE) XPLMRegisterFlightLoopCallback(loop, -1, NULL); return ENABLE; }
PLUGIN_API void XPluginDisable(void) { XPLMUnregisterFlightLoopCallback(loop, NULL); }
#ifndef NO_MESSAGES
PLUGIN_API void XPluginReceiveMessage(XPLMPluginID from, int message, void *param) { (void)from; (void)message; (void)param; }
#endif
