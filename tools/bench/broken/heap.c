/* SPDX-License-Identifier: GPL-3.0-or-later
 * Writes one byte behind its memory: only guard malloc stops it there.
 * FINDS crash: heap: flight loop
 * GUARD
 */
#include "plugin.h"
#include <stdlib.h>
static char *volatile block;
static void begin(void) { block = malloc(64); }
static void each_frame(int n) { if (n == 5) block[64] = 1; }
static void finish(void) { free(block); }
