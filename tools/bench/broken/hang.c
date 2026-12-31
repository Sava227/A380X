/* SPDX-License-Identifier: GPL-3.0-or-later
 * Never comes back.
 * FINDS hang: hang: flight loop
 * HANG 10
 */
#include "plugin.h"
static volatile int on = 1;
static void begin(void) { }
static void each_frame(int n) { while (n == 5 && on) { } }
static void finish(void) { }
