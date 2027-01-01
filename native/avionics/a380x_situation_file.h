/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_situation_file.h: the situation file around its sections, the names of the files and the list of them. No X-Plane
 * and no disk in here (docs/SITUATIONS.md).
 *   "A380SIT" 0, u32 format, u32 length + header text ("key=value" lines), u32 sections,
 *   each: u32 length + tag, u32 version, u32 length, u32 CRC-32, bytes;   u32 CRC-32 of everything before
 * Numbers are little endian. The list of the files needs only the first SIT_HEAD bytes of each. A section holds the blocks of
 * one module (a380x_situation_fmt.h) or named values (below). */
#ifndef A380X_SITUATION_FILE_H
#define A380X_SITUATION_FILE_H
#include <stdio.h>
#include <time.h>
#include "../afs/a380x_situation_fmt.h"

enum { SIT_FORMAT = 1, SIT_HEAD = 4096, SIT_HEAD_TEXT = 1024, SIT_MAX_SECTIONS = 32, SIT_MAX_FILE = 64 << 20 };
enum { SIT_NO_FILE = 0, SIT_NEWER = -1, SIT_DAMAGED = -2 };      /* why a file is not read; else a positive number */
typedef struct { char tag[SIT_MAX_NAME]; uint32_t version; const unsigned char *p; size_t n; } SitSection;

static inline void sit_file_begin(SitBuf *b, const char *header, int sections)
{
    sb_put(b, "A380SIT", 8); sb_u32(b, SIT_FORMAT); sb_str(b, header); sb_u32(b, (uint32_t)sections);
}
static inline void sit_file_section(SitBuf *b, const char *tag, uint32_t version, const void *p, size_t n)
{
    sb_str(b, tag); sb_u32(b, version); sb_u32(b, (uint32_t)n);
    sb_u32(b, sit_crc((const unsigned char *)p, n)); sb_put(b, p, n);
}
static inline void sit_file_end(SitBuf *b) { if (!b->bad) sb_u32(b, sit_crc(b->p, b->n)); }
/* The header text; returns where the sections begin, or one of the reasons above. */
static inline int sit_file_header(const unsigned char *p, size_t n, char *text, size_t size)
{
    SitIn s = {0};
    uint32_t l, format;
    const unsigned char *m;
    text[0] = 0;
    s.p = p; s.n = n;
    m = si_get(&s, 8);
    if (!m || memcmp(m, "A380SIT", 8)) return SIT_NO_FILE;
    format = si_u32(&s);
    if (!s.bad && format > SIT_FORMAT) return SIT_NEWER;
    l = si_u32(&s);
    if (s.bad || format != SIT_FORMAT || l >= size || !(m = si_get(&s, l))) return SIT_DAMAGED;
    memcpy(text, m, l); text[l] = 0;
    return (int)s.i;
}
/* The number of sections (at least 1), or a reason. Every length is checked and both check sums hold before anything is used. */
static inline int sit_file_parse(const unsigned char *p, size_t n, char *text, size_t size, SitSection *o)
{
    SitIn s = {0};
    uint32_t i, k, l, crc;
    int at;
    if (n < 24 || n > SIT_MAX_FILE) return SIT_DAMAGED;
    if ((at = sit_file_header(p, n - 4, text, size)) <= 0) return at;
    s.p = p; s.n = n; s.i = n - 4;
    if (si_u32(&s) != sit_crc(p, n - 4)) return SIT_DAMAGED;
    s.n = n - 4; s.i = (size_t)at;
    k = si_u32(&s);
    if (s.bad || !k || k > SIT_MAX_SECTIONS) return SIT_DAMAGED;
    for (i = 0; i < k; ++i) {
        si_str(&s, o[i].tag); o[i].version = si_u32(&s); l = si_u32(&s); crc = si_u32(&s);
        o[i].p = si_get(&s, l); o[i].n = l;
        if (s.bad || sit_crc(o[i].p, l) != crc) return SIT_DAMAGED;
    }
    return s.i == s.n ? (int)k : SIT_DAMAGED;
}

/* ---- Named values, the second kind of section: X-Plane's values, the place, the time, failures, the pages of the MFDs.
 * name, u32 kind (i 32-bit, f 32-bit, d 64-bit, b bytes), u32 count, the numbers. In binary: no decimal comma, no rounding. */
static inline size_t sit_value_size(char kind) { return kind == 'b' ? 1 : kind == 'd' ? 8 : kind == 'i' || kind == 'f' ? 4 : 0; }
static inline void sit_value_put(SitBuf *b, const char *name, char kind, uint32_t count, const void *p)
{
    sb_str(b, name); sb_u32(b, (uint32_t)kind); sb_u32(b, count); sb_put(b, p, count * sit_value_size(kind));
}
static inline void sit_value_put_d(SitBuf *b, const char *name, double v) { sit_value_put(b, name, 'd', 1, &v); }
typedef struct { char name[SIT_MAX_NAME]; char kind; uint32_t count; const unsigned char *p; } SitNamed;
static inline int sit_value_next(SitIn *s, SitNamed *v)   /* 0 at the end or when it is damaged (s->bad) */
{
    if (s->bad || s->i == s->n) return 0;
    si_str(s, v->name); v->kind = (char)si_u32(s); v->count = si_u32(s);
    if (s->bad || !sit_value_size(v->kind) || v->count > 65536) { s->bad = 1; return 0; }
    v->p = si_get(s, v->count * sit_value_size(v->kind));
    return !s->bad;
}
static inline int sit_value_find(const unsigned char *p, size_t n, const char *name, SitNamed *v)
{
    SitIn s = {0};
    s.p = p; s.n = n;
    while (sit_value_next(&s, v)) if (!strcmp(v->name, name)) return 1;
    return 0;
}
static inline double sit_value_num(const SitNamed *v, uint32_t k, double fallback)   /* number k, whatever type X-Plane had it in */
{
    double d = fallback;
    float f;
    int32_t i;
    if (k >= v->count) return fallback;
    if (v->kind == 'd') memcpy(&d, v->p + 8 * (size_t)k, 8);
    else if (v->kind == 'f') { memcpy(&f, v->p + 4 * (size_t)k, 4); d = (double)f; }
    else if (v->kind == 'i') { memcpy(&i, v->p + 4 * (size_t)k, 4); d = i; }
    return isfinite(d) ? d : fallback;
}
static inline double sit_value_d(const unsigned char *p, size_t n, const char *name, double fallback)
{
    SitNamed v;
    double d;
    if (!sit_value_find(p, n, name, &v) || v.kind != 'd' || v.count != 1) return fallback;
    memcpy(&d, v.p, 8);
    return isfinite(d) ? d : fallback;
}

/* ---- The header text ---- */
static inline int sit_text(const char *text, const char *key, char *out, size_t size)   /* value of a "key=value" line */
{
    size_t k = strlen(key), l;
    while (*text) {
        const char *e = strchr(text, '\n');
        if (!e) e = text + strlen(text);
        if ((size_t)(e - text) > k && !strncmp(text, key, k) && text[k] == '=') {
            l = (size_t)(e - text) - k - 1;
            if (l >= size) l = size - 1;
            memcpy(out, text + k + 1, l); out[l] = 0;
            return 1;
        }
        text = *e ? e + 1 : e;
    }
    out[0] = 0;
    return 0;
}
static inline long long sit_text_int(const char *text, const char *key)   /* 0 when it is not there */
{
    char v[32];
    return sit_text(text, key, v, sizeof v) ? atoll(v) : 0;
}

/* ---- The files ---- */
#define SIT_END ".a380sit"
#define SIT_AUTO_GROUND_NAME "AUTOSAVE GROUND"
#define SIT_LAST_NAME "LAST FLIGHT"
enum { SIT_NAME_ROOM = 64, SIT_RING = 3, SIT_LIST_MAX = 60 };
/* The order of the files is their serial number, never the computer's clock: that may be wrong or set back. */
typedef struct {
    char name[SIT_NAME_ROOM], from[8], to[8];
    int ground, alt_ft, std;
    long long saved, serial;                   /* unix time, for the pilot to read */
} SitEntry;
static inline void sit_entry(SitEntry *e, const char *name, const char *text)
{
    memset(e, 0, sizeof *e);
    snprintf(e->name, sizeof e->name, "%s", name);
    sit_text(text, "from", e->from, sizeof e->from);
    sit_text(text, "to", e->to, sizeof e->to);
    e->ground = sit_text_int(text, "ground") != 0;
    e->alt_ft = (int)sit_text_int(text, "alt_ft");
    e->std = sit_text_int(text, "std") != 0;
    e->saved = sit_text_int(text, "saved");
    e->serial = sit_text_int(text, "serial");
    if (e->serial < 0 || e->serial > 1000000000000LL) e->serial = 0;
}
static inline void sit_where(const SitEntry *e, char *out, size_t size)   /* as a pilot says it */
{
    if (e->ground) snprintf(out, size, "GND");
    else if (e->std) snprintf(out, size, "FL%03d", e->alt_ft > 0 ? (e->alt_ft + 50) / 100 : 0);
    else {
        long f = lround(e->alt_ft / 100.0) * 100;
        snprintf(out, size, "%ld FT", f > 99900 ? 99900 : f < -99900 ? -99900 : f);   /* GCC 16 -Wformat-truncation */
    }
}
static inline void sit_when(long long saved, char *out, size_t size)   /* "23DEC 2135", by the clock of the computer; main thread */
{
    static const char month[] = "JANFEBMARAPRMAYJUNJULAUGSEPOCTNOVDEC";
    const time_t t = (time_t)saved;
    const struct tm *m = saved > 0 ? localtime(&t) : NULL;
    out[0] = 0;
    if (m) snprintf(out, size, "%02d%.3s %02d%02d", m->tm_mday % 100, month + 3 * (m->tm_mon % 12), m->tm_hour % 100, m->tm_min % 100);
}
/* 1: going on after a crash or the next day ("Continue") may take it; 2: the way back from a load; 0: a file of the pilot.
 * Letters of both sizes are the same file on Windows and macOS. */
static inline int sit_same(const char *a, const char *b)
{
    for (; *a && *b; ++a, ++b) if ((*a >= 'a' && *a <= 'z' ? *a - 32 : *a) != (*b >= 'a' && *b <= 'z' ? *b - 32 : *b)) return 0;
    return *a == *b;
}
static inline int sit_automatic(const char *name)
{
    char slot[SIT_NAME_ROOM];
    int i;
    for (i = 1; i <= 9; ++i) { snprintf(slot, sizeof slot, "AUTOSAVE %d", i); if (sit_same(name, slot)) return 1; }
    if (sit_same(name, SIT_AUTO_GROUND_NAME) || sit_same(name, SIT_LAST_NAME)) return 1;
    return sit_same(name, "BEFORE LOADING") || sit_same(name, "BEFORE LOADING 2") ? 2 : 0;
}
/* Files that take turns ("AUTOSAVE 1".."3", "BEFORE LOADING", "BEFORE LOADING 2"): the one that is missing, else the oldest. */
enum { SIT_TURN_NONE, SIT_TURN_AUTOSAVE, SIT_TURN_BEFORE };
static inline void sit_turn(int turn, const SitEntry *all, int n, const char *never, char out[SIT_NAME_ROOM])
{
    long long low = -1;
    int i, k, count = turn == SIT_TURN_AUTOSAVE ? SIT_RING : 2;
    for (i = 1; i <= count; ++i) {
        char name[SIT_NAME_ROOM];
        long long serial = -1;
        if (turn == SIT_TURN_AUTOSAVE) snprintf(name, sizeof name, "AUTOSAVE %d", i);
        else snprintf(name, sizeof name, i == 1 ? "BEFORE LOADING" : "BEFORE LOADING 2");
        if (never && sit_same(name, never)) continue;
        for (k = 0; k < n; ++k) if (sit_same(all[k].name, name)) serial = all[k].serial;
        if (serial < 0) { snprintf(out, SIT_NAME_ROOM, "%s", name); return; }
        if (low < 0 || serial < low) { low = serial; snprintf(out, SIT_NAME_ROOM, "%s", name); }
    }
}
static inline int sit_newer_first(const void *a, const void *b)
{
    const SitEntry *x = (const SitEntry *)a, *y = (const SitEntry *)b;
    return x->serial < y->serial ? 1 : x->serial > y->serial ? -1 : strcmp(x->name, y->name);
}
/* The newest SIT_LIST_MAX of all files, newest first; the automatic ones are always among them. Returns how many. */
static inline int sit_list(SitEntry *all, int n, SitEntry out[SIT_LIST_MAX])
{
    int i, k = 0, own = SIT_LIST_MAX;
    qsort(all, (size_t)n, sizeof *all, sit_newer_first);
    for (i = 0; i < n; ++i) own -= sit_automatic(all[i].name) != 0;
    for (i = 0; i < n && k < SIT_LIST_MAX; ++i) if (sit_automatic(all[i].name) || own-- > 0) out[k++] = all[i];
    return k;
}
/* File names: letters, digits, space, - and _, as Windows and macOS both take them; no folder can be named. 0: refused */
static inline int sit_name(const char *in, char *out, size_t size)
{
    static const char *const never[] = {"CON", "PRN", "AUX", "NUL", "COM#", "LPT#"};   /* devices on Windows; #: a digit */
    size_t n = 0, i, k;
    for (; *in == ' ' || *in == '+'; ++in) ;
    for (; *in; ++in) {
        char c = *in == '+' ? ' ' : *in;       /* a space in the page's messages */
        int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
        if (!ok || n + 1 >= size) return 0;
        out[n++] = c;
    }
    while (n && out[n - 1] == ' ') --n;
    out[n] = 0;
    for (i = 0; i < sizeof never / sizeof *never; ++i) {
        for (k = 0; never[i][k] && k < n; ++k)
            if (never[i][k] == '#' ? out[k] < '0' || out[k] > '9' : (out[k] & ~32) != never[i][k]) break;
        if (!never[i][k] && k == n) return 0;
    }
    return n > 0;
}

/* ---- "Load this next": written before X-Plane starts the flight, taken back at the end of the load. X-Plane may load the
 * aircraft again for the start and with it this plugin; the new one then goes on with the load. It counts only in the same
 * run of X-Plane (process, X-Plane's own clock) and only for SIT_NOTE_S: never a surprise later. */
#define SIT_NOTE_NAME "load this next.txt"
#define SIT_NOTE_S 180.0
static inline int sit_note(char *text, size_t size, const char *name, long process, double clock_s)
{
    return snprintf(text, size, "A380X situation\nname=%s\nprocess=%ld\nclock_ms=%lld\n", name, process, (long long)(clock_s * 1000.0)) < (int)size;
}
static inline int sit_note_read(const char *text, long process, double clock_s, char *name, size_t size)
{
    const double age = clock_s - 0.001 * (double)sit_text_int(text, "clock_ms");      /* read in the same moment: rounded, it may lie just ahead */
    /* a file that was renamed on the computer may have any letters; it only has to lie in the folder */
    return !strncmp(text, "A380X situation\n", 16) && sit_text_int(text, "process") == process && age > -1.0 && age <= SIT_NOTE_S &&
           sit_text(text, "name", name, size) && *name && !strchr(name, '/') && !strstr(name, "..\\");
}
#endif
