/* SPDX-License-Identifier: GPL-3.0-or-later
 * Asks X-Plane from a thread of its own.
 * FINDS wrong thread: XPLMGetElapsedTime
 */
#include "plugin.h"
#include <pthread.h>
static void *other(void *ref) { XPLMGetElapsedTime(); return ref; }
static void begin(void) { }
static void each_frame(int n) { pthread_t t; if (n == 5 && !pthread_create(&t, NULL, other, NULL)) pthread_join(t, NULL); }
static void finish(void) { }
