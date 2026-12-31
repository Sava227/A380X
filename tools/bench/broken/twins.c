/* SPDX-License-Identifier: GPL-3.0-or-later
 * Two plugins that move the same lever to different places in one frame.
 * FINDS two writers: sim/cockpit2/controls/speedbrake_ratio
 * TWICE
 */
#include "plugin.h"
static XPLMDataRef lever;
static void begin(void) { lever = XPLMFindDataRef("sim/cockpit2/controls/speedbrake_ratio"); }
static void each_frame(int n) { (void)n; XPLMSetDataf(lever, XPLMGetMyID() % 2 ? 0.25f : 0.75f); }
static void finish(void) { }
