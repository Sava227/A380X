/* SPDX-License-Identifier: GPL-3.0-or-later
 * One line in Log.txt every frame.
 * FINDS too much in Log.txt: Log.txt
 * SCRIPT wait 20
 */
#include "plugin.h"
static void begin(void) { }
static void each_frame(int n) { char s[80]; snprintf(s, sizeof s, "Broken: frame %d\n", n); XPLMDebugString(s); }
static void finish(void) { }
