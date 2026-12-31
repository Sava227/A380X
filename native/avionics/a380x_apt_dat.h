/* SPDX-License-Identifier: GPL-3.0-or-later
 * One way through the apt.dat files of the scenery packs, in X-Plane's order, for all who need the rows of an airport: brake to vacate
 * (a380x_xwb_btv_adapter.inc) and the jet bridges (a380x_jetway.inc). X-Plane's own file has nearly 400 MB: only on a worker thread.
 * The three helpers for a row came with the port of Project XWB (docs/ATTRIBUTION.md). */
#ifndef A380X_APT_DAT_H
#define A380X_APT_DAT_H
#include <stdio.h>
#include <string.h>

typedef char AptPath[1024];
/* A copy of the list of files for a worker, free() it; NULL without scenery (a380x_efis_airport.inc) */
AptPath *a380x_airport_files(int *count);

static inline void xwb_copy(char *buf, size_t size, const char *line)   /* row prefix; tokens past it are unused */
{
    size_t n = strlen(line);
    if (n >= size) n = size - 1;
    memcpy(buf, line, n);
    buf[n] = 0;
}
static inline int xwb_tokens(char *line, char **t, int max)
{
    int k = 0;
    char *p = line;
    while (*p && k < max) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        t[k++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') ++p;
        if (*p) *p++ = 0;
    }
    return k;
}

/* The airport header row ("1 elev 0 0 ICAO name", also 16 / 17): its ICAO, or 0 for any other row. */
static inline int xwb_header_icao(const char *line, char *icao, size_t size)
{
    char buf[256], *t[6];
    int k;
    while (*line == ' ' || *line == '\t') ++line;
    if (*line != '1' || (line[1] != ' ' && line[1] != '\t' && line[1] != '6' && line[1] != '7')) return 0;      /* most rows, millions of them */
    xwb_copy(buf, sizeof(buf), line);
    k = xwb_tokens(buf, t, 6);
    if (k < 5 || (strcmp(t[0], "1") && strcmp(t[0], "16") && strcmp(t[0], "17"))) return 0;
    snprintf(icao, size, "%s", t[4]);
    return 1;
}

/* Gets every row of every airport, the header first with header = the number of its file, from 1, and line = NULL at the end of each file */
enum { APT_GO_ON, APT_ENOUGH, APT_AGAIN };                      /* APT_AGAIN: this airport once more, from its header */
typedef int (*AptRow)(void *who, int header, const char *icao, const char *line);
static inline int apt_stopped(const volatile int *stop) { return stop && __atomic_load_n(stop, __ATOMIC_RELAXED); }
/* Returns how many files could be read; `stop` (may be NULL) ends it from another thread */
static inline int apt_walk(AptPath *paths, int count, const volatile int *stop, AptRow row, void *who)
{
    char line[2048], icao[16];
    int p, said = APT_GO_ON, files = 0;
    for (p = 0; p < count && said != APT_ENOUGH && !apt_stopped(stop); ++p) {
        FILE *f = fopen(paths[p], "rb");
        long block = 0, pos = 0;
        if (!f) continue;
        ++files; icao[0] = 0;
        while (said != APT_ENOUGH && !apt_stopped(stop) && fgets(line, sizeof(line), f)) {
            const int header = xwb_header_icao(line, icao, sizeof(icao)) ? p + 1 : 0;
            if (header) block = pos;
            pos += (long)strlen(line);
            if (!icao[0]) continue;
            said = row(who, header, icao, line);
            if (said != APT_AGAIN) continue;
            if (fseek(f, block, SEEK_SET)) break;
            pos = block;
        }
        fclose(f);
        if (said != APT_ENOUGH && !apt_stopped(stop)) said = row(who, 0, icao, NULL);
    }
    return files;
}
#endif
