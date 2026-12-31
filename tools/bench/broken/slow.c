/* SPDX-License-Identifier: GPL-3.0-or-later
 * One frame in the middle of the flight takes 70 ms of processor time.
 * FINDS slow frame: flight loop
 * SCRIPT wait 20
 */
#include "plugin.h"
#include <time.h>
static void begin(void) { }
static void each_frame(int n) { clock_t t = clock(); while (n == 500 && clock() - t < CLOCKS_PER_SEC * 70 / 1000) { } }
static void finish(void) { }
