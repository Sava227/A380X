/* SPDX-License-Identifier: GPL-3.0-or-later
 * Forgets to end its helper program.
 * FINDS helper stays: display helper
 */
#include "plugin.h"
#include <spawn.h>
static void begin(void) { pid_t p; char *words[] = {"sleep", "60", NULL}; posix_spawn(&p, "/bin/sleep", NULL, NULL, words, NULL); }
static void each_frame(int n) { (void)n; }
static void finish(void) { }
