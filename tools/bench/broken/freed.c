/* SPDX-License-Identifier: GPL-3.0-or-later
 * Reads memory that it gave back: only guard malloc stops it there.
 * FINDS crash: freed: flight loop
 * GUARD
 */
#include "plugin.h"
#include <stdlib.h>
static char *volatile block; static volatile char seen;
static void begin(void) { block = malloc(64); free(block); }
static void each_frame(int n) { if (n == 5) seen = block[1]; }
static void finish(void) { }
