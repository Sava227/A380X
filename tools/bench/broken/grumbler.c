/* SPDX-License-Identifier: GPL-3.0-or-later
 * Something goes wrong, and only Log.txt hears of it.
 * FINDS tells of a trouble: Broken: the page # could not be read
 */
#include "plugin.h"
static void begin(void) { }
static void each_frame(int n) { if (n == 5) XPLMDebugString("Broken: the page 7 could not be read\n"); }
static void finish(void) { }
