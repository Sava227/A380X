/* SPDX-License-Identifier: GPL-3.0-or-later
 * Forgets 20 kB in every frame.
 * FINDS memory grows: simulator with its plugins
 * SCRIPT rate 5
 * SCRIPT draw_every 1000
 * SCRIPT wait 2000
 */
#include "plugin.h"
#include <stdlib.h>
static char *volatile last;
static void begin(void) { }
static void each_frame(int n) { last = malloc(20000); if (last) memset(last, n, 20000); }
static void finish(void) { }
