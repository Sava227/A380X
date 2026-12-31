/* SPDX-License-Identifier: GPL-3.0-or-later
 * The rows of one airport out of the apt.dat files of the scenery packs, for the airport map of the NDs on the Mac
 * (a380x_xpkit_airport.inc): find_airport of tools/nd_airport_preview.py in C, with the same choice among airports of one code and
 * the same text in the end (test_airport_reader.py compares both). X-Plane's own file has 380 MB: it passes by in pieces, only the
 * airport itself is held. Takes up to half a second: never on a thread that draws. */
#ifndef A380X_AIRPORT_BLOCK_H
#define A380X_AIRPORT_BLOCK_H
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ABK_FOUND, ABK_MISSING, ABK_NO_RUNWAY, ABK_BROKEN, ABK_TOO_LARGE };
enum { ABK_PIECE = 1 << 20, ABK_MAX = 16 << 20, ABK_PATH = 2048, ABK_FIELDS = 20 };   /* the largest airport of X-Plane 12.4 has 1.3 MB */

/* What the rows of the airport that passes by say about the code that is looked for */
typedef struct {
    const char *code;
    size_t code_size;
    int open, header, icao, icao_seen, local, local_seen, closed, runway, known;
    long long begin;
    int best;                      /* rank of the best one of this file; abk_best_begin and end tell where it is */
    long long best_begin, best_end;
} AbkSearch;
typedef struct { const char *at; size_t size; } AbkField;

static inline int abk_blank(unsigned char c) { return (c >= 9 && c <= 13) || (c >= 28 && c <= 32) || c == 0x85 || c == 0xA0; }
static inline int abk_fields(const char *p, size_t n, AbkField *f, int most)
{
    int count = 0;
    size_t i = 0;
    while (count < most) {
        while (i < n && abk_blank((unsigned char)p[i])) ++i;
        if (i >= n) break;
        f[count].at = p + i;
        while (i < n && !abk_blank((unsigned char)p[i])) ++i;
        f[count].size = (size_t)(p + i - f[count].at);
        ++count;
    }
    return count;
}
static inline int abk_is(AbkField f, const char *word) { return f.size == strlen(word) && !memcmp(f.at, word, f.size); }

/* [+-]digits[.digits][e[+-]digits] and finite, nothing else that strtod would take */
static inline int abk_number(AbkField f, double *value)
{
    char s[400];
    size_t i = 0, digits = 0;
    if (f.size >= sizeof(s)) return 0;
    memcpy(s, f.at, f.size); s[f.size] = 0;
    if (s[i] == '+' || s[i] == '-') ++i;
    while (s[i] >= '0' && s[i] <= '9') { ++i; ++digits; }
    if (s[i] == '.') for (++i; s[i] >= '0' && s[i] <= '9'; ++i) ++digits;
    if (!digits) return 0;
    if (s[i] == 'e' || s[i] == 'E') {
        ++i;
        if (s[i] == '+' || s[i] == '-') ++i;
        if (s[i] < '0' || s[i] > '9') return 0;
        while (s[i] >= '0' && s[i] <= '9') ++i;
    }
    if (i != f.size) return 0;
    *value = strtod(s, NULL);
    return isfinite(*value);
}
/* A row 100 that can be a runway: both ends on the earth, 10 m to 20 km long, up to 3 km wide */
static inline int abk_runway(const char *row, size_t n)
{
    const double rad = 3.14159265358979323846 / 180;
    AbkField f[ABK_FIELDS];
    double width, a, b, c, d, dot;
    if (abk_fields(row, n, f, ABK_FIELDS) < 20 || !abk_number(f[1], &width) || !(width > 0 && width <= 3000)
        || !abk_number(f[9], &a) || !abk_number(f[10], &b) || !abk_number(f[18], &c) || !abk_number(f[19], &d)
        || fabs(a) > 90 || fabs(c) > 90 || fabs(b) > 360 || fabs(d) > 360) return 0;
    dot = sin(a * rad) * sin(c * rad) + cos(a * rad) * cos(c * rad) * cos(d * rad - b * rad);
    dot = 6371000 * acos(fmin(1, fmax(-1, dot)));
    return dot >= 10 && dot <= 20000;
}

/* The airport that just passed by: how well it fits, 5 best (rank() in the Python reader tells why) */
static inline void abk_close(AbkSearch *s, long long end)
{
    const int fits = !s->open ? 0 : s->icao ? (s->closed ? 3 : s->header ? 5 : 4) : s->header ? 2 : s->local;
    s->open = 0;
    if (!fits) return;
    s->known = 1;
    if (fits > s->best && s->runway) { s->best = fits; s->best_begin = s->begin; s->best_end = end; }
}
static inline void abk_row(AbkSearch *s, const char *p, size_t n, long long at)
{
    AbkField f[6];
    int count;
    while (n && abk_blank((unsigned char)*p)) { ++p; --n; }
    if (n < 1 || (*p != '1' && *p != '9') || (n > 4 && !abk_blank((unsigned char)p[1]) && !abk_blank((unsigned char)p[2])
                                              && !abk_blank((unsigned char)p[3]) && !abk_blank((unsigned char)p[4]))) return;
    count = abk_fields(p, n, f, 6);
    if (abk_is(f[0], "1") || abk_is(f[0], "16") || abk_is(f[0], "17") || abk_is(f[0], "99")) {
        abk_close(s, at);
        s->open = count > 4 && *p != '9';
        s->begin = at;
        s->header = s->open && f[4].size == s->code_size && !memcmp(f[4].at, s->code, s->code_size);
        s->closed = count > 5 && f[5].size >= 3 && !memcmp(f[5].at, "[X]", 3);
        s->icao = s->icao_seen = s->local = s->local_seen = s->runway = 0;
    } else if (s->open && count > 2 && abk_is(f[0], "1302")) {
        const int same = f[2].size == s->code_size && !memcmp(f[2].at, s->code, s->code_size);
        if (abk_is(f[1], "icao_code") && !s->icao_seen) { s->icao_seen = 1; s->icao = same; }
        if (abk_is(f[1], "local_code") && !s->local_seen) { s->local_seen = 1; s->local = same; }
    } else if (s->open && !s->runway && abk_is(f[0], "100")) s->runway = abk_runway(p, n);
}
/* One file from its beginning to the airport that fits best. 0: it could not be read. */
static inline int abk_search(AbkSearch *s, FILE *f, char *buffer)
{
    size_t held = 0, got;
    long long at = 0;              /* where buffer[0] is in the file */
    int tail = 0;                  /* the rest of a row longer than the buffer passes by */
    s->open = s->best = 0;
    while (s->best < 5 && (got = fread(buffer + held, 1, ABK_PIECE - held, f)) > 0) {
        const char *p = buffer, *end = buffer + held + got, *lf = NULL;
        while (p < end && s->best < 5) {
            const char *stop, *cr;
            if (!lf || lf < p) lf = memchr(p, '\n', (size_t)(end - p));   /* old files end their rows with \r only */
            if (!lf) lf = end;
            cr = memchr(p, '\r', (size_t)(lf - p));
            stop = cr ? cr : lf;
            if (stop == end) break;
            if (!tail) abk_row(s, p, (size_t)(stop - p), at + (p - buffer));
            tail = 0;
            p = stop + 1;
        }
        held = (size_t)(end - p);
        if (held == ABK_PIECE) {   /* no end in a whole piece */
            if (!tail) abk_row(s, p, held, at);
            tail = 1; p = end; held = 0;
        }
        memmove(buffer, p, held);
        at += p - buffer;
    }
    if (s->best < 5 && !ferror(f)) {   /* an airport without its end is none when the disk fails */
        if (held && !tail) abk_row(s, buffer, held, at);
        abk_close(s, at + (long long)held);
    }
    return !ferror(f) || errno == EISDIR;
}

/* 1: the bytes are UTF-8 (as strict as Python: no half characters, none of the surrogates) */
static inline int abk_utf8(const unsigned char *p, size_t n)
{
    size_t i = 0;
    while (i < n) {
        const unsigned char c = p[i++];
        size_t more = c < 0x80 ? 0 : c >= 0xC2 && c <= 0xDF ? 1 : (c & 0xF0) == 0xE0 ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : n;
        if (more > n - i) return 0;
        if (more > 1 && ((c == 0xE0 && p[i] < 0xA0) || (c == 0xED && p[i] > 0x9F) || (c == 0xF0 && p[i] < 0x90) || (c == 0xF4 && p[i] > 0x8F))) return 0;
        for (; more; --more, ++i) if ((p[i] & 0xC0) != 0x80) return 0;
    }
    return 1;
}
/* A row as UTF-8 into out, which has room for 2 n bytes: what is none is Latin-1, as older files have it; how many bytes */
static inline size_t abk_text(char *out, const char *row, size_t n)
{
    const unsigned char *p = (const unsigned char *)row;
    size_t k = 0, i;
    if (abk_utf8(p, n)) { memmove(out, row, n); return n; }
    for (i = 0; i < n; ++i) {
        if (p[i] < 0x80) out[k++] = (char)p[i];
        else { out[k++] = (char)(0xC0 | p[i] >> 6); out[k++] = (char)(0x80 | (p[i] & 0x3F)); }
    }
    return k;
}
static inline int abk_edge(char c) { return c == ' ' || (c >= 9 && c <= 13); }
/* The rows from begin to end without comments, empty ones and blanks at their ends, a line feed between them. free() it. */
static inline char *abk_rows(FILE *f, long long begin, long long end, size_t *size)
{
    const size_t n = (size_t)(end - begin);
    char *raw = (char *)malloc(n + 1), *out = (char *)malloc(2 * n + 1), *p = raw, *stop;
    size_t k = 0;
    if (!raw || !out || fseek(f, (long)begin, SEEK_SET) || fread(raw, 1, n, f) != n) { free(raw); free(out); return NULL; }
    for (; p < raw + n; p = stop + 1) {
        char *last;
        for (stop = p; stop < raw + n && *stop != '\n' && *stop != '\r'; ++stop) { }
        for (last = stop; last > p && abk_edge(last[-1]); --last) { }
        while (p < last && abk_edge(*p)) ++p;
        if (p == last || *p == '#') continue;
        if (k) out[k++] = '\n';
        k += abk_text(out + k, p, (size_t)(last - p));
    }
    out[k] = 0;
    free(raw);
    *size = k;
    return out;
}

/* root/pack/Earth nav data/apt.dat with single slashes; an absolute pack (another drive) stays as it is. 0: too long */
static inline int abk_path(char *path, const char *root, const char *pack)
{
    char all[2 * ABK_PATH];
    size_t k = 0, i;
    if (!strcmp(pack, "*GLOBAL_AIRPORTS*")) pack = "Global Scenery/Global Airports";
    if (snprintf(all, sizeof(all), "%s/%s/Earth nav data/apt.dat", pack[0] == '/' ? "" : root, pack) >= (int)sizeof(all)) return 0;
    for (i = 0; all[i] && k < ABK_PATH - 1; ++i) if (all[i] != '/' || !k || path[k - 1] != '/') path[k++] = all[i];
    path[k] = 0;
    return !all[i];
}
/* The next line of the list without its end, cut where room ends. 0: no more. X-Plane ends lines with \n, an editor perhaps with \r. */
static inline int abk_line(FILE *f, char *line, size_t room)
{
    size_t n = 0;
    int c;
    while ((c = getc(f)) != EOF && c != '\n' && c != '\r') if (n < room - 1) line[n++] = (char)c;
    line[n] = 0;
    return n || c != EOF;
}
/* The apt.dat of every scenery pack that is switched on, in X-Plane's order, X-Plane's own last; how many. free() it. */
static inline int abk_sources(const char *root, char (**paths)[ABK_PATH])
{
    char ini[ABK_PATH], line[ABK_PATH], pack[2 * ABK_PATH];
    int count = 0, room = 0, more = 1, i;
    FILE *f = NULL;
    if (snprintf(ini, sizeof(ini), "%s/Custom Scenery/scenery_packs.ini", root) < (int)sizeof(ini)) f = fopen(ini, "rb");
    *paths = NULL;
    while (more) {
        more = f && abk_line(f, line, sizeof(line));
        if (more) {
            const char *p = line + 13;
            size_t n = strlen(line);
            if (n < 13 || memcmp(line, "SCENERY_PACK ", 13)) continue;
            n -= 13;
            while (n && abk_edge(*p)) { ++p; --n; }
            while (n && abk_edge(p[n - 1])) --n;
            pack[abk_text(pack, p, n)] = 0;
        } else strcpy(pack, "*GLOBAL_AIRPORTS*");
        if (count == room) {
            void *larger = realloc(*paths, sizeof(**paths) * (size_t)(room += 256));
            if (!larger) break;
            *paths = (char (*)[ABK_PATH])larger;
        }
        if (!abk_path((*paths)[count], root, pack)) continue;
        for (i = 0; i < count && strcmp((*paths)[i], (*paths)[count]); ++i) { }
        if (i == count) ++count;
    }
    if (f) fclose(f);
    return count;
}

/* The airport out of the first scenery pack that has it with a runway: its rows (free() them) and its file. */
static inline int a380x_airport_block(const char *root, const char *code, char **rows, size_t *size, char file[ABK_PATH])
{
    AbkSearch s;
    FILE *found = NULL;   /* stays open: an update may put another file in its place meanwhile */
    char (*paths)[ABK_PATH] = NULL, *buffer = (char *)malloc(ABK_PIECE);
    int count = buffer ? abk_sources(root, &paths) : 0, unread = !count, i;
    long long begin = 0, end = 0;
    memset(&s, 0, sizeof(s));
    s.code = code; s.code_size = strlen(code);
    *rows = NULL;
    for (i = 0; i < count; ++i) {
        FILE *f = fopen(paths[i], "rb");
        if (f ? !abk_search(&s, f, buffer) : errno != ENOENT && errno != ENOTDIR) unread = 1;
        if (!f) continue;
        if (!s.best || (s.best == 1 && found)) { fclose(f); continue; }   /* a pack that shares only the local code comes after all others */
        if (found) fclose(found);
        found = f; begin = s.best_begin; end = s.best_end;
        strcpy(file, paths[i]);
        if (s.best > 1) break;
    }
    free(paths); free(buffer);
    if (!found) return s.known ? ABK_NO_RUNWAY : unread ? ABK_BROKEN : ABK_MISSING;
    if (end - begin <= ABK_MAX) *rows = abk_rows(found, begin, end, size);
    fclose(found);
    return end - begin > ABK_MAX ? ABK_TOO_LARGE : *rows ? ABK_FOUND : ABK_BROKEN;
}
#endif
