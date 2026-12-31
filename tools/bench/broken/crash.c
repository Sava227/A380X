/* SPDX-License-Identifier: GPL-3.0-or-later
 * Writes to nowhere in its flight loop.
 * FINDS crash: crash: flight loop
 */
#include "plugin.h"
static int *volatile nowhere;
static void begin(void) { }
static void each_frame(int n) { if (n == 5) *nowhere = 1; }
static void finish(void) { }
