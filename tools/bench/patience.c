/* SPDX-License-Identifier: GPL-3.0-or-later
 * Some plugins have a watchdog that counts the clock: the host of FlyByWire's modules ends a module for good when one call
 * takes too long. On a busy Mac a short wait for a processor would look like that. This small library is put in front of
 * the system's nanosleep: such a watchdog sleeps until the program has really worked for as long as it wanted to sleep. */
#include <mach/mach.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *const watchdogs[] = {"wasm-epoch"};
static thread_t program;   /* the thread that calls the plugins */

__attribute__((constructor)) static void loaded(void) { program = pthread_mach_thread_np(pthread_self()); }
static double worked(void)
{
    thread_basic_info_data_t t; mach_msg_type_number_t n = THREAD_BASIC_INFO_COUNT;
    if (thread_info(program, THREAD_BASIC_INFO, (thread_info_t)&t, &n) != KERN_SUCCESS) return 1e30;
    return t.user_time.seconds + t.system_time.seconds + (t.user_time.microseconds + t.system_time.microseconds) * 1e-6;
}
static int patient(const struct timespec *want, struct timespec *left)
{
    char name[64] = ""; size_t i; int tries = 0, r; double from;
    pthread_getname_np(pthread_self(), name, sizeof name);
    for (i = 0; i < sizeof watchdogs / sizeof *watchdogs && strcmp(name, watchdogs[i]); ++i) { }
    if (i == sizeof watchdogs / sizeof *watchdogs) return nanosleep(want, left);
    from = worked();
    do r = nanosleep(want, left); while (!r && worked() - from < (double)want->tv_sec + (double)want->tv_nsec * 1e-9 && ++tries < 50);
    return r;
}
__attribute__((used, section("__DATA,__interpose"))) static const struct { const void *ours, *theirs; } swap[] = {{(const void *)patient, (const void *)nanosleep}};
