/* SPDX-License-Identifier: GPL-3.0-or-later
 * One of the five functions that X-Plane asks for is missing.
 * FINDS bad plugin file: XPluginReceiveMessage
 */
#define NO_MESSAGES
#include "plugin.h"
static void begin(void) { }
static void each_frame(int n) { (void)n; }
static void finish(void) { }
