/* SPDX-License-Identifier: GPL-3.0-or-later
 * The program file of the test bench. Everything is in the library beside it, because the aircraft's plugins look for
 * X-Plane's functions there. It starts itself again with the library patience.c in front of the system's, and with
 * --guard also the system's guard malloc (a program that starts it cannot pass that on: the system drops the variable).
 * --clock leaves the first one out. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int bench_main(int argc, char **argv);
int main(int argc, char **argv)
{
    char first[1200]; bool guard = false, clock = false; int i;
    for (i = 1; i < argc; ++i) { guard |= !strcmp(argv[i], "--guard"); clock |= !strcmp(argv[i], "--clock"); }
    if (!getenv("DYLD_INSERT_LIBRARIES") && (guard || !clock)) {
        snprintf(first, sizeof first, "%s%s%s%s", clock ? "" : argv[0], clock ? "" : ".patience.dylib", guard && !clock ? ":" : "", guard ? "/usr/lib/libgmalloc.dylib" : "");
        setenv("DYLD_INSERT_LIBRARIES", first, 1); execv(argv[0], argv); return 4;
    }
    return bench_main(argc, argv);
}
