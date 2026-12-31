/* SPDX-License-Identifier: GPL-3.0-or-later
 * openSAM's list of aircraft (planes.cfg in its folder): where it brings the second jet bridge of our A380, and the four lines that put a wrong place
 * right. The file is another author's: it is changed only when the pilot asks for it, only when it looks exactly as known, and the old one is kept. */
#ifndef A380X_OPENSAM_LIST_H
#define A380X_OPENSAM_LIST_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a380x_prefs_file.h"

#define SAM_LIST_MOST 65536      /* bytes; the real one has 3000 */
#define SAM_LIST_KEPT ".before-A380X"
/* Metres from the aircraft's reference point: right, up, aft; the floor of the cabin comes within 4 cm of the sill. The second one is 0.6 m forward of the
 * middle of the door: the open leaf stays between the bellows, and our bridge to the upper deck finds room beside that bridge at a fifth more stands */
static const char *const sam_lines[4] = {"icao A388", "studio Non-commercial open-source", "door_1 -3.05 -0.21 -23.98", "door_2 -3.58 -0.06 -14.37"};

/* What openSAM looks at in the .acf */
typedef struct { char icao[8], studio[128]; double door2; } SamAircraft;      /* door2: _board_2, metres aft of the reference point (negative) */
static inline int sam_aircraft(const char *acf, SamAircraft *a)
{
    char line[512];
    double board = NAN, cg = NAN;
    FILE *f = fopen(acf, "rb");
    memset(a, 0, sizeof *a); a->door2 = NAN;
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "P acf/_", 7)) continue;
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line + 7, "ICAO ", 5)) snprintf(a->icao, 5, "%.4s", line + 12);      /* it compares four letters */
        else if (!strncmp(line + 7, "studio ", 7)) snprintf(a->studio, sizeof a->studio, "%.127s", line + 14);
        else if (!strncmp(line + 7, "board_2/2 ", 10)) board = atof(line + 17);
        else if (!strncmp(line + 7, "cgZ ", 4)) cg = atof(line + 11);
    }
    fclose(f);
    a->door2 = (board - cg) * 0.3048;
    return a->icao[0] != 0;
}

/* The patterns of the list: letters, digits, ., [0-9N], each with + * or ?. Anything else is not understood */
static inline size_t sam_unit(const char *p, size_t n)      /* length of the first piece, without its + * ?; 0 = not understood */
{
    size_t i;
    if (!n) return 0;
    if (p[0] != '[') return (p[0] >= '0' && p[0] <= '9') || (p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z') || p[0] == '.' || p[0] == '-' || p[0] == '_';
    for (i = 1; i < n && p[i] != ']'; ++i) if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'A' && p[i] <= 'Z') || (p[i] == '-' && i > 1 && (i + 1 == n || p[i + 1] == ']' || p[i - 1] <= p[i + 1])))) return 0;
    return i < n && i > 1 ? i + 1 : 0;
}
static inline int sam_known(const char *p, size_t n)
{
    size_t u;
    while (n) { u = sam_unit(p, n); if (!u) return 0; if (u < n && strchr("+*?", p[u])) ++u; p += u; n -= u; }
    return 1;
}
static inline int sam_one(const char *p, size_t u, char c)
{
    size_t i;
    if (p[0] != '[') return p[0] == '.' || p[0] == c;
    for (i = 1; i + 1 < u; ++i) {
        if (i + 3 < u && p[i + 1] == '-') { if (c >= p[i] && c <= p[i + 2]) return 1; i += 2; } else if (p[i] == c) return 1;
    }
    return 0;
}
static inline int sam_match(const char *p, size_t n, const char *s)      /* all of s; p is sam_known() */
{
    size_t u;
    char many;
    if (!n) return !*s;
    u = sam_unit(p, n); many = u < n && strchr("+*?", p[u]) ? p[u] : 0;
    if (!many) return *s && sam_one(p, u, *s) && sam_match(p + u, n - u, s + 1);
    if (many != '+' && sam_match(p + u + 1, n - u - 1, s)) return 1;
    while (*s && sam_one(p, u, *s)) { ++s; if (sam_match(p + u + 1, n - u - 1, s)) return 1; if (many == '?') break; }
    return 0;
}

typedef enum {
    SAM_LIST_UNCLEAR,            /* not there, or not a list as we know it */
    SAM_LIST_SILENT,             /* no second door for us: openSAM takes the .acf's */
    SAM_LIST_PLACE,              /* a second door that is not the known wrong one: ours after the correction, or somebody's own */
    SAM_LIST_WRONG               /* the known wrong place, 1.3 m too far aft */
} SamListSays;
typedef struct { SamListSays says; double door2; size_t at; } SamList;      /* metres aft; where the wrong entry begins */

typedef struct { const char *icao, *studio, *door; size_t icao_n, studio_n, door_n, at; int lines; } SamEntry;
/* An entry has ended: 1 = it is the one for this aircraft, 0 = it is not, -1 = nobody can tell */
static inline int sam_entry(const SamEntry *e, const char *icao, const char *studio, SamList *r)
{
    double x = 0.0, y = 0.0, z = 0.0;
    char door[64];
    if (!e->icao) return 0;
    if (!sam_known(e->icao, e->icao_n)) return -1;
    if (!sam_match(e->icao, e->icao_n, icao) || (e->studio && strncmp(studio, e->studio, e->studio_n))) return 0;
    r->says = SAM_LIST_SILENT;
    if (!e->door) return 1;
    snprintf(door, sizeof door, "%.*s", (int)(e->door_n < 60 ? e->door_n : 60), e->door);
    if (sscanf(door, "%lf %lf %lf", &x, &y, &z) != 3) return -1;
    r->says = SAM_LIST_PLACE; r->door2 = z; r->at = e->at;
    if (e->lines == 2 && !e->studio && e->icao_n == 4 && !strncmp(e->icao, "A388", 4) && fabs(x + 3.50) < 0.005 && fabs(y - 0.83) < 0.005 && fabs(z + 12.50) < 0.005)
        r->says = SAM_LIST_WRONG;
    return 1;
}
/* As openSAM reads it (5.5, dgs/plane.cpp GetPlaneConfig): an empty line or one that begins with # ends an entry, the first entry that fits counts */
static inline SamList sam_list_read(const char *text, size_t size, const char *icao, const char *studio)
{
    SamList r = {SAM_LIST_UNCLEAR, NAN, 0};
    SamEntry e;
    size_t at = 0;
    memset(&e, 0, sizeof e);
    if (!text || !size || size > SAM_LIST_MOST || memchr(text, 0, size)) return r;
    while (at <= size) {                                  /* one turn more than lines: the end of the file ends the last entry */
        const char *s = text + at, *end = at < size ? (const char *)memchr(s, '\n', size - at) : NULL, *v;
        size_t n = (size_t)((end ? end : text + size) - s), k, next = at + n + 1;
        while (n && strchr(" \t\r", s[n - 1])) --n;
        while (n && strchr(" \t", *s)) { ++s; --n; }
        if (n && *s != '#') {
            for (k = 0; k < n && s[k] != ' ' && s[k] != '\t'; ++k) { }
            v = s + k;
            while (v < s + n && (*v == ' ' || *v == '\t')) ++v;
            if (!e.lines++) e.at = at;
            if (k == 4 && !strncmp(s, "icao", 4)) { e.icao = v; e.icao_n = (size_t)(s + n - v); }
            if (k == 6 && !strncmp(s, "studio", 6)) { e.studio = v; e.studio_n = (size_t)(s + n - v); }
            if (k == 6 && !strncmp(s, "door_2", 6)) { e.door = v; e.door_n = (size_t)(s + n - v); }
        }
        if (!n || *s == '#' || next > size) {
            const int said = sam_entry(&e, icao, studio, &r);
            if (said < 0) r.says = SAM_LIST_UNCLEAR;
            if (said) return r;
            memset(&e, 0, sizeof e);
        }
        at = next;
    }
    r.says = SAM_LIST_SILENT;
    return r;
}
/* The text with our four lines above the wrong entry; free() it. NULL: nothing to correct, or the result does not say what it should */
static inline char *sam_list_corrected(const char *text, size_t size, const char *icao, const char *studio, size_t *out)
{
    const SamList was = sam_list_read(text, size, icao, studio);
    const char *end, *eol;
    char *t;
    SamList ours, others;
    size_t n, added;
    int i;
    if (was.says != SAM_LIST_WRONG || (was.at && text[was.at - 1] != '\n')) return NULL;
    end = (const char *)memchr(text + was.at, '\n', size - was.at);
    eol = end && end > text && end[-1] == '\r' ? "\r\n" : "\n";
    t = (char *)malloc(size + 256);
    if (!t) return NULL;
    memcpy(t, text, was.at); n = was.at;
    for (i = 0; i < 4; ++i) n += (size_t)snprintf(t + n, 60, "%s%s", sam_lines[i], eol);
    n += (size_t)snprintf(t + n, 4, "%s", eol);
    added = n - was.at;
    memcpy(t + n, text + was.at, size - was.at); n += size - was.at;
    ours = sam_list_read(t, n, icao, studio); others = sam_list_read(t, n, icao, "another author");
    if (ours.says == SAM_LIST_PLACE && fabs(ours.door2 + 14.37) < 0.005 && others.says == SAM_LIST_WRONG && others.at == was.at + added) { *out = n; return t; }
    free(t);
    return NULL;
}

static inline char *sam_list_load(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    char *t = f ? (char *)malloc(SAM_LIST_MOST + 1) : NULL;
    *size = t ? fread(t, 1, SAM_LIST_MOST + 1, f) : 0;
    if (t && (ferror(f) || !*size || *size > SAM_LIST_MOST)) { free(t); t = NULL; }
    if (f) fclose(f);
    return t;
}
static inline int sam_list_write(const char *path, const char *text, size_t size)      /* 1 = it is there, byte for byte */
{
    char part[1400];
    size_t n;
    char *back;
    int same;
    FILE *f = snprintf(part, sizeof part, "%s.A380X-part", path) < (int)sizeof part ? fopen(part, "wb") : NULL;
    if (!f) return 0;
    if (fwrite(text, 1, size, f) != size) { fclose(f); remove(part); return 0; }
    if (!a380x_prefs_end(f, path, part)) return 0;
    back = sam_list_load(path, &n);
    same = back && n == size && !memcmp(back, text, n);
    free(back);
    return same;
}
typedef enum { SAM_FIXED, SAM_FIX_UNKNOWN, SAM_FIX_LOCKED } SamFix;
/* The pilot asked for it. Anything unexpected: the list stays as it is */
static inline SamFix sam_list_correct(const char *path, const char *icao, const char *studio)
{
    char kept[1400];
    size_t size, n = 0;
    char *text = sam_list_load(path, &size), *better = text ? sam_list_corrected(text, size, icao, studio, &n) : NULL;
    SamFix r = SAM_FIX_UNKNOWN;
    if (better) {
        FILE *f = fopen(path, "r+b");                     /* write-protected on purpose? */
        r = SAM_FIX_LOCKED;
        if (f) {
            fclose(f);
            if (snprintf(kept, sizeof kept, "%s" SAM_LIST_KEPT, path) < (int)sizeof kept && sam_list_write(kept, text, size) && sam_list_write(path, better, n)) r = SAM_FIXED;
        }
    }
    free(better); free(text);
    return r;
}
#endif
