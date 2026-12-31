/* SPDX-License-Identifier: GPL-3.0-or-later
 * XPluginStart says no.
 * FINDS refused to start: Broken
 */
#define START 0
#include "plugin.h"
static void begin(void) { }
static void each_frame(int n) { (void)n; }
static void finish(void) { }
