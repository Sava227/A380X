/* SPDX-License-Identifier: GPL-3.0-or-later
 * Holds on to its own file: after a reload the old variables are still there.
 * FINDS stays in memory: stays
 */
#include "plugin.h"
#include <dlfcn.h>
static void begin(void) { Dl_info me; if (dladdr((void *)begin, &me)) dlopen(me.dli_fname, RTLD_NOW); }
static void each_frame(int n) { (void)n; }
static void finish(void) { }
