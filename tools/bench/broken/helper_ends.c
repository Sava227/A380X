/* SPDX-License-Identifier: GPL-3.0-or-later
 * Its helper program ends in the middle of the flight.
 * FINDS helper ended: display helper
 * SCRIPT real_time 4
 * SCRIPT wait 25
 */
#include "plugin.h"
#include <spawn.h>
#include <sys/wait.h>
static pid_t helper;
static void begin(void) { char *words[] = {"sleep", "3", NULL}; posix_spawn(&helper, "/bin/sleep", NULL, NULL, words, NULL); }
static void each_frame(int n) { (void)n; if (helper && waitpid(helper, NULL, WNOHANG) == helper) helper = 0; }
static void finish(void) { }
