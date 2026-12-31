/* SPDX-License-Identifier: GPL-3.0-or-later
 * XPluginEnable says no.
 * FINDS refused to run: Broken
 */
#define ENABLE 0
#include "plugin.h"
static void begin(void) { }
static void each_frame(int n) { (void)n; }
static void finish(void) { }
