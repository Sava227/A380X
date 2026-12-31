/* SPDX-License-Identifier: GPL-3.0-or-later
 * The ready cockpit views for an aircraft that is already installed. X-Plane keeps them in a file of settings that the
 * installer never replaces, so they are written into it: only under numbers where the pilot has stored no view of his
 * own. Same rules as tools/quick_views.py; docs/COCKPIT_VIEWS.md.
 */
#include "a3i.h"
#include "a3i_platform.h"
#include "a3i_views.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VIEWS ((int)(sizeof(a3i_views) / sizeof(a3i_views[0])))

static int is_free(const char *text, int number)
{
    char line[40];
    snprintf(line, sizeof(line), "\n_iql_view_type_%d ", number);
    return strstr(text, line) == NULL;
}
static int put(const char *from, const char *to, FILE *f)
{
    return fwrite(from, 1, (size_t)(to - from), f) == (size_t)(to - from);
}

/* One file of settings. Returns the number of views added, 0 = none (all numbers taken, no such file, not a file of X-Plane),
 * -1 = it cannot be read or written; then it is as it was. */
static int add_to(const char *path)
{
    long long size = a3i_file_size(path);
    char part[A3I_PATH_MAX], *text, *second, *at;
    const char *eol;
    int n, added = 0, ok;
    FILE *f;
    if (size < 1 || size > 4000000 || snprintf(part, sizeof(part), "%s.new", path) >= (int)sizeof(part)) return 0;
    text = malloc((size_t)size + 1);
    f = text ? a3i_fopen(path, "rb") : NULL;
    ok = f && fread(text, 1, (size_t)size, f) == (size_t)size;
    if (f) fclose(f);
    if (!ok) { free(text); return -1; }
    text[size] = 0;
    /* the second line of X-Plane's file is "10 Version" */
    second = strchr(text, '\n');
    at = second ? strchr(second + 1, '\n') : NULL;
    if (at) {
        const char *version = strstr(second, "Version");
        if (version && version < at) for (n = 0; n < VIEWS; ++n) added += is_free(text, n);
    }
    if (!added) { free(text); return 0; }
    eol = at[-1] == '\r' ? "\r\n" : "\n";
    second = strstr(text, "\n_hobs_time");              /* X-Plane has the views behind this line */
    if (second) at = strchr(second + 1, '\n');
    at = at ? at + 1 : text + size;
    f = a3i_fopen(part, "wb");
    if (f) {
        ok = put(text, at, f) && (at[-1] == '\n' || fputs(eol, f) >= 0);
        for (n = 0; n < VIEWS && ok; ++n) {
            const char *line = a3i_views[n], *end;
            if (!is_free(text, n)) continue;
            for (; ok && (end = strchr(line, '\n')) != NULL; line = end + 1) ok = put(line, end, f) && fputs(eol, f) >= 0;
        }
        ok = ok && put(at, text + size, f);
        ok = fclose(f) == 0 && ok;
        if (!ok || a3i_replace(part, path) != 0) { a3i_remove(part); ok = 0; }
    } else ok = 0;
    free(text);
    return ok ? added : -1;
}

int a3i_add_views(const char *aircraft)
{
    static const char *const files[] = {"A380X-XP12_prefs.txt", "A380X-XP12_NoCabin_prefs.txt"};     /* one for each aircraft file */
    char path[A3I_PATH_MAX];
    int i, n, most = 0;
    for (i = 0; i < (int)(sizeof(files) / sizeof(files[0])); ++i) {
        snprintf(path, sizeof(path), "%s/%s", aircraft, files[i]);
        n = add_to(path);
        if (n < 0 || (n > most && most >= 0)) most = n;
    }
    return most;
}
