/* SPDX-License-Identifier: GPL-3.0-or-later
 * The small files in X-Plane's preferences folder (saved settings, SimBrief ID, fuel): written beside the old file,
 * which the new one then replaces. A crash, a full disk or a locked file leaves the old one whole. */
#ifndef A380X_PREFS_FILE_H
#define A380X_PREFS_FILE_H
#include <stdio.h>

static inline FILE *a380x_prefs_begin(const char *path, char *part, size_t size)   /* part: the name it is written under */
{
    return snprintf(part, size, "%s.tmp", path) < (int)size ? fopen(part, "w") : NULL;
}
static inline int a380x_prefs_end(FILE *f, const char *path, const char *part)     /* 1: the new file is in its place */
{
    int ok = !ferror(f);
    if (fclose(f) != 0) ok = 0;
    if (ok) ok = rename(part, path) == 0;   /* replaces the old file, on Windows too (a380x_portable.h) */
    if (!ok) remove(part);
    return ok;
}
#endif
