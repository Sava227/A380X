/* SPDX-License-Identifier: GPL-3.0-or-later
 * Runs native/avionics/a380x_portable.h as MinGW compiles it for Windows, on a Mac: 16-bit letters, Windows' way to hand over
 * arguments, MinGW's own code around it. This one file is both sides. For Windows it becomes a DLL with the tests. For the Mac
 * (x86_64, by Rosetta) it is a loader: it maps the DLL, moves it to where there is room and gives it the functions it asks for
 * by name. They are here too, written after Microsoft's public pages; the files of C:\ and \\server\share are in a folder given
 * as argument. The process's own locale is German: a call that names no locale writes 2,5.
 * The crash memory (a380x_crash_memory.h) runs here too: it is the one other file with a Windows half of its own for a file.
 * tools/test_portable_windows.py builds and starts it.
 */
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* What both sides see. No long: it has 4 bytes there and 8 here. */
enum { CODE_PAGE, NO_LOCALE, NO_MEMORY, IN_USE, MOVE_ERROR, HALF_A_LETTER, SETTINGS };
enum { BLOCKS, LISTS, FILES, LOCALES, LOCALES_MADE, COUNTS };
struct Seen { unsigned long long options, size; const void *out, *locale; const char *format; int kind; char name[4000]; };
struct Host {
    void (__attribute__((ms_abi)) *fault)(int line, const char *what);
    struct Seen seen;                       /* the last call of a function for numbers or files */
    volatile int set[SETTINGS], count[COUNTS];
};

#ifdef _WIN32
#if defined(SECOND)      /* another source of the same plugin */
int second(char *out, double x);
int second(char *out, double x) { return snprintf(out, 40, "%.3f", x); }
#else
/* ---- The same calls with the header and, in a source of its own (-DPLAIN), with MinGW's own functions ---------------------- */
#ifdef PLAIN
#define NAME(x) plain_##x
#else
#define NAME(x) ours_##x
#endif
static int text_with_list(char *o, size_t n, const char *f, ...) { va_list a; int r; va_start(a, f); r = vsnprintf(o, n, f, a); va_end(a); return r; }
static int long_text_with_list(char *o, const char *f, ...) { va_list a; int r; va_start(a, f); r = vsprintf(o, f, a); va_end(a); return r; }
static int file_with_list(FILE *h, const char *f, ...) { va_list a; int r; va_start(a, f); r = vfprintf(h, f, a); va_end(a); return r; }
static int read_with_list(const char *t, const char *f, ...) { va_list a; int r; va_start(a, f); r = vsscanf(t, f, a); va_end(a); return r; }
enum { CALLS = 17, READS_TEXT = 14 };       /* from there on they read */
int plain_call(int k, char *o, FILE *h, double *x, int *n);
int NAME(call)(int k, char *o, FILE *h, double *x, int *n);
int NAME(call)(int k, char *o, FILE *h, double *x, int *n)
{
    volatile size_t none = 0;               /* so that gcc does not work the length out by itself */
    switch (k) {
    case 0: return snprintf(o, 200, "%.2f %d %s", 2.345, 7, "abc");
    case 1: return snprintf(o, 5, "%.3f", 1234.5);
    case 2: return sprintf(o, "%g %lld %zu %hhd %c", 0.25, -5000000000LL, (size_t)-1, (signed char)44, 'x');
    case 3: return snprintf(NULL, none, "%e", 1.5);
    case 4: return snprintf(o, none, "%d", 12345);
    case 5: return snprintf(o, none + 1, "%.3f", 1.5);
    case 6: return snprintf(o, 40, "%*.*f %% %-*d|", 9, 2, 1.25, 5, 7);
    case 7: return snprintf(o, 100, "%.17g %g %g %g %.1f", 0.1, HUGE_VAL, 1e-320, -0.0, 1e15);
    case 8: return snprintf(o, 100, "%.0f %.0f %.1f %.2f %.1e %.2g %.0f", 2.5, 0.5, 0.25, -0.125, 1.25, 2.25, 3.5);      /* halves */
    case 9: return text_with_list(o, 9, "%s%5.1f", "abcdef", 9.75);
    case 10: return long_text_with_list(o, "%a %+05d %-6s|", 1.5, 42, "ab");
    case 11: return fprintf(h, "%.1f %s\n", 2.5, "line");
    case 12: return file_with_list(h, "%08.3f %u\n", -3.14159, 4000000000u);
    case 13: return printf("%.0f%s", 2.5, "\n");
    case 14: return sscanf("2.5 7", "%lf %d", x, n);
    case 15: return read_with_list("7;2.5", "%d;%lf", n, x);
    default: return fscanf(h, "%lf", x);
    }
}
#ifndef PLAIN
/* ---- The tests: in a Windows of the loader -------------------------------------------------------------------------------- */
#include <direct.h>
#define EXPORT __declspec(dllexport)
int second(char *out, double x);
int DllMainCRTStartup(void *dll, unsigned long why, void *more);
int DllMainCRTStartup(void *dll, unsigned long why, void *more) { (void)dll; (void)why; (void)more; return 1; }
EXPORT void first(char *out, int n);
EXPORT void first(char *out, int n) { snprintf(out, (size_t)n, "%.2f", 2.5); }
EXPORT void test(struct Host *host);

static struct Host *h;
#define CHECK(x) do { if (!(x)) h->fault(__LINE__, #x); } while (0)
#define FAILS(x, why) do { errno = 0; if (x) h->fault(__LINE__, #x " went well"); else if (errno != (why)) h->fault(__LINE__, #x ": not " #why); } while (0)
#define XP "C:\\X-Plane 12/"
#define FOLDER XP "Fl\xC3\xBCge"

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    CHECK(f);
    if (!f) return;
    CHECK(fwrite(text, 1, strlen(text), f) == strlen(text));
    fclose(f);
}
static int holds(const char *path, const char *text)
{
    char all[100];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(all, 1, sizeof(all) - 1, f) : 0;
    if (f) fclose(f);
    all[n] = 0;
    return f && !strcmp(all, text);
}
static int listed(const char *path, const char *name, int *count)
{
    DIR *d = opendir(path);
    struct dirent *e;
    int there = 0;
    *count = 0;
    if (!d) return -1;
    while ((e = readdir(d))) { ++*count; there += !strcmp(e->d_name, name); }
    CHECK(!readdir(d));
    CHECK(!closedir(d));
    return there;
}
static void numbers(void)
{
    char a[200], b[200], *end;
    int k, made;
    for (k = 0; k < CALLS; ++k) {
        double x = -1, y = -1;
        int n = -1, m = -1, r, s, to_file = k == 11 || k == 12;
        FILE *f = NULL;
        struct Seen ours;
        memset(a, 'Q', sizeof(a)); memset(b, 'Q', sizeof(b));
        if (k == 16) put(XP "n.txt", "2.5");
        if (to_file || k == 16) f = fopen(XP "n.txt", to_file ? "w+b" : "rb");
        r = ours_call(k, a, f, &x, &n);
        ours = h->seen;
        if (f) rewind(f);
        if (to_file) { a[fread(a, 1, sizeof(a) - 1, f)] = 0; rewind(f); }
        s = plain_call(k, b, f, &y, &m);
        if (to_file) { rewind(f); b[fread(b, 1, sizeof(b) - 1, f)] = 0; }
        if (f) fclose(f);
        for (end = b; end < b + sizeof(b); ++end) if (*end == ',') *end = '.';
        /* The library gets the same from both but for the locale, and so writes the same but for the comma. */
        CHECK(ours.locale && !h->seen.locale);
        if (ours.options != h->seen.options || ours.size != h->seen.size || ours.kind != h->seen.kind || (ours.out == a) != (h->seen.out == b)
            || strcmp(ours.format, h->seen.format) || (k < READS_TEXT ? r != s || (!to_file && memcmp(a, b, sizeof(a))) || (to_file && strcmp(a, b))
                                                                      : r != (k == 14 ? 2 : k == 15 ? 2 : 1) || x != 2.5 || y != 2)) {
            char what[600];
            snprintf(what, sizeof(what), "call %d: %d with options %llu writes <%.60s>, MinGW's own: %d with options %llu <%.60s>", k, r, ours.options, a, s,
                     h->seen.options, b);
            h->fault(__LINE__, what);
        }
    }
    made = h->count[LOCALES_MADE];
    CHECK(second(a, 2.5) == 5 && !strcmp(a, "2.500") && h->count[LOCALES_MADE] == made);      /* one locale for all sources */
    CHECK(strtod("  -1.5e2x", &end) == -150 && *end == 'x' && strtof("0.1", &end) == 0.1f && !*end && atof("7.25,") == 7.25);
    CHECK(!strcmp(localeconv()->decimal_point, ".") && !*localeconv()->thousands_sep && !*localeconv()->grouping);
}
static void without_a_locale(void)      /* no memory for it: as without the header, and the next call tries again */
{
    char a[40];
    _locale_t kept = a3p_c_made;
    a3p_c_made = NULL; h->set[NO_LOCALE] = 1;
    CHECK(snprintf(a, sizeof(a), "%.2f", 2.5) == 4 && !strcmp(a, "2,50") && atof("2,5") == 2.5);
    h->set[NO_LOCALE] = 0;
    CHECK(snprintf(a, sizeof(a), "%.2f", 2.5) == 4 && !strcmp(a, "2.50"));
    _free_locale(a3p_c_made); a3p_c_made = kept;
}
static void files(void)
{
    static const char *const modes[] = {"r", "rb", "r+", "r+b", "rb+", "a", "ab", "a+", "a+b", "w", "wb", "w+", "wb+", "rt", "wt", "at", "rt, ccs=UTF-8"};
    static const char f[] = FOLDER "/data.txt", g[] = FOLDER "/other.txt";
    static const struct { int windows, c; } reasons[] = {{2, ENOENT}, {3, ENOENT}, {5, EACCES}, {8, ENOMEM}, {14, ENOMEM}, {15, ENOENT}, {32, EACCES}, {33, EACCES},
        {39, ENOSPC}, {53, ENOENT}, {67, ENOENT}, {80, EEXIST}, {112, ENOSPC}, {123, ENOENT}, {145, ENOTEMPTY}, {161, ENOENT}, {183, EEXIST}, {206, ENAMETOOLONG}, {267, ENOTDIR}};
    char t[80];
    FILE *o;
    struct stat st;
    size_t i;
    int n;
    CHECK(!mkdir(FOLDER)); put(f, "abc\r\ndef\n");
    for (i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {      /* each mode arrives as it was written */
        o = fopen(f, modes[i]);
        CHECK(o && !strcmp(strrchr(h->seen.name, '|') + 1, modes[i]));
        if (o) fclose(o);
    }
    put(f, "abc\r\ndef\n"); CHECK(holds(f, "abc\r\ndef\n"));
    o = fopen(f, "a+b"); CHECK(o && fwrite("X", 1, 1, o) == 1); rewind(o); CHECK(fread(t, 1, 3, o) == 3 && !memcmp(t, "abc", 3)); fclose(o);
    CHECK(holds(f, "abc\r\ndef\nX"));
    o = fopen(f, "r+b"); CHECK(o && !fseek(o, 1, 0) && fwrite("YY", 1, 2, o) == 2); fclose(o);
    CHECK(holds(f, "aYY\r\ndef\nX"));
    memset(t, 'b', 70); t[0] = 'r'; t[70] = 0;
    FAILS(fopen(NULL, "r"), ENOENT); FAILS(fopen("", "r"), ENOENT); FAILS(fopen(f, NULL), EINVAL); FAILS(fopen(f, ""), EINVAL); FAILS(fopen(f, t), EINVAL);
    FAILS(fopen(FOLDER "/none.txt", "rb"), ENOENT); FAILS(fopen(XP "none/a.txt", "wb"), ENOENT); FAILS(fopen(FOLDER, "rb"), EACCES); FAILS(fopen(XP "a?b", "rb"), ENOENT);
    CHECK(!stat(f, &st) && st.st_size == 10 && S_ISREG(st.st_mode) && st.st_mtime > 1700000000);
    CHECK(!stat(FOLDER, &st) && S_ISDIR(st.st_mode) && !stat(FOLDER "/", &st) && S_ISDIR(st.st_mode) && !stat("C:/", &st) && S_ISDIR(st.st_mode));
    FAILS(!stat(XP "none", &st), ENOENT); FAILS(!stat("", &st), ENOENT); FAILS(!stat(NULL, &st), ENOENT);
    for (n = 0; n < 8; ++n) CHECK(!access(f, n));                /* 1, "can be run", would end the program there */
    CHECK(!access(FOLDER "/", 0)); FAILS(!access(XP "none", 0), ENOENT); FAILS(!access("", 0), ENOENT);
    put(g, "new"); CHECK(!rename(g, f) && h->seen.options == 3 && holds(f, "new") && access(g, 0) == -1);
    FAILS(!rename(g, f), ENOENT); FAILS(!rename(NULL, f), ENOENT); FAILS(!rename(f, NULL), ENOENT); FAILS(!rename(f, FOLDER "/no/x"), ENOENT); FAILS(!rename(f, FOLDER), EACCES);
    h->set[IN_USE] = 1;                                          /* another program has it open */
    FAILS(fopen(f, "wb"), EACCES); FAILS(!rename(f, g), EACCES); FAILS(!remove(f), EACCES);
    h->set[IN_USE] = 0; CHECK(holds(f, "new"));
    for (i = 0; i < sizeof(reasons) / sizeof(reasons[0]); ++i) { h->set[MOVE_ERROR] = reasons[i].windows; FAILS(!rename(f, g), reasons[i].c); }
    h->set[MOVE_ERROR] = 0;
    FAILS(!remove(FOLDER), EACCES); FAILS(!remove(XP "none"), ENOENT); FAILS(!unlink(""), ENOENT);
    FAILS(!mkdir(FOLDER), EEXIST); FAILS(!mkdir(XP "no/no", 0777), ENOENT); FAILS(!_mkdir(""), ENOENT); FAILS(!rmdir(FOLDER), ENOTEMPTY);
    CHECK(!mkdir(FOLDER "/sub/", 0755) && !rmdir(FOLDER "/sub/"));
    CHECK(listed(FOLDER, "data.txt", &n) == 1 && n == 3 && listed(FOLDER "/", "data.txt", &n) == 1 && n == 3 && listed("C:/", "X-Plane 12", &n) == 1);
    h->set[HALF_A_LETTER] = 1; CHECK(listed(FOLDER, "data.txt", &n) == 1 && n == 3); h->set[HALF_A_LETTER] = 0;
    CHECK(listed("C:/empty", "x", &n) == 0 && !n);               /* an empty drive has not even "." */
    FAILS(opendir(XP "none"), ENOENT); FAILS(opendir(f), ENOTDIR); FAILS(opendir(""), ENOENT); FAILS(opendir(NULL), ENOENT);
    CHECK(!remove(f) && !rmdir(FOLDER)); FAILS(!access(f, 0), ENOENT);
}
/* In UTF-8, in the code page, and X-Plane's folder in one with a pack's name in the other */
static void names(void)
{
    static const struct { int page; const char *utf8, *local; } n[] = {
        {1252, "Fl\xC3\xBCge \xC3\x9F\xE2\x82\xAC", "Fl\xFCge \xDF\x80"}, {1251, "\xD0\x9F\xD0\xBE\xD0\xBB\xD1\x91\xD1\x82", "\xCF\xEE\xEB\xB8\xF2"},
        {932, "\xE8\xA1\xA8\xE3\x82\xBD\xE8\x83\xBD x", "\x95\x5C\x83\x5C\x94\x5C x"},      /* three letters whose second byte is a \ */
        {936, "\xE4\xB8\xAD\xE6\x96\x87\xE9\xA3\x9E", "\xD6\xD0\xCE\xC4\xB7\xC9"}, {1254, "\xC4\xB0\xC5\x9F", "\xDD\xFE"},
        {1252, "\xF0\x9F\x9B\xAB plane", NULL}, {1252, "e\xCC\x81 two parts", NULL}};
    char a[200], b[200], c[200], d[200];
    size_t i;
    int count;
    for (i = 0; i < sizeof(n) / sizeof(n[0]); ++i) {
        h->set[CODE_PAGE] = n[i].page;
        snprintf(a, sizeof(a), XP "%s", n[i].utf8); snprintf(b, sizeof(b), "%s/%s.txt", a, n[i].utf8);
        CHECK(!mkdir(a, 0777)); put(b, n[i].utf8);
        CHECK(holds(b, n[i].utf8) && listed(a, b + strlen(a) + 1, &count) == 1 && count == 3 && listed(XP, n[i].utf8, &count) == 1);
        if (n[i].local) {
            snprintf(c, sizeof(c), XP "%s/%s.txt", n[i].local, n[i].local); CHECK(holds(c, n[i].utf8));
            snprintf(c, sizeof(c), "%s/%s.txt", a, n[i].local); CHECK(holds(c, n[i].utf8));
            snprintf(c, sizeof(c), XP "%s/%s.txt", n[i].local, n[i].utf8); CHECK(holds(c, n[i].utf8));
            snprintf(d, sizeof(d), XP "%s/new.txt", n[i].local); CHECK(!rename(c, d) && !rename(d, b) && holds(b, n[i].utf8));
        }
        CHECK(!remove(b) && !rmdir(a));
    }
    h->set[CODE_PAGE] = 1252;
    put(XP "\xC3\xBC", "u"); CHECK(!strcmp(h->seen.name, "C:\\X-Plane 12/\xC3\xBC|wb") && !remove(XP "\xC3\xBC"));      /* a name in both: UTF-8 */
    CHECK(!fopen(XP "\xC0\xAF", "rb") && strstr(h->seen.name, "\xC3\x80\xC2\xAF"));                                        /* broken UTF-8: the code page */
    CHECK(!fopen(XP "\xED\xA0\x80", "rb") && strstr(h->seen.name, "\xC3\xAD"));
}
/* Every length over the limits of 248 letters (a folder), 260 (a file) and 600 (the room in a3p_path) */
static void lengths(const char *top)
{
    char base[700], p[760], q[760], part[51];
    size_t at, len;
    int n;
    struct stat st;
    memset(part, 'd', 50); part[50] = 0;
    snprintf(base, sizeof(base), "%s", top);
    while ((at = strlen(base)) < 600) {
        for (len = at + 2; len <= at + 52; ++len) {
            if (len < 235 || (len > 270 && len < 590)) continue;
            snprintf(p, sizeof(p), "%s/", base); memset(p + at + 1, 'f', len - at - 1); p[len] = 0;
            snprintf(q, sizeof(q), "%s", p); q[len - 1] = 'g';
            put(p, "long"); CHECK(holds(p, "long") && !stat(p, &st) && st.st_size == 4 && !access(p, 0));
            CHECK(!rename(p, q) && holds(q, "long") && access(p, 0) == -1 && !remove(q));
            CHECK(!mkdir(p, 0777) && !stat(p, &st) && S_ISDIR(st.st_mode) && listed(p, "..", &n) == 1 && n == 2 && !rmdir(p));
        }
        snprintf(base + at, sizeof(base) - at, "/%s", part); CHECK(!mkdir(base, 0777));
    }
    for (; strlen(base) > strlen(top); base[strlen(base) - 51] = 0) CHECK(!rmdir(base));
}
static void other_paths(void)
{
    static char p[98400];
    A3PPath a;
    wchar_t *w;
    struct stat st;
    FILE *f;
    int i, n;
    put("here.txt", "here"); CHECK(holds(XP "here.txt", "here") && holds("./here.txt", "here") && holds(XP "Aircraft/../here.txt", "here") && holds("/X-Plane 12/here.txt", "here"));
    CHECK(!remove("here.txt") && !mkdir("//server/share/Fl\xC3\xBCge") && !rmdir("\\\\server\\share/Fl\xC3\xBCge/") && !stat("\\\\?\\C:\\X-Plane 12", &st));
    /* 32000 letters become the long form, with backslashes only; more bytes than any path has are refused */
    memset(p, 'a', 98302); memcpy(p, "C:/", 3);
    for (i = 203; i < 98301; i += 200) p[i] = '/';
    p[32000] = 0; w = a3p_path(&a, p); CHECK(w && w[0] == '\\' && w[1] == '\\' && w[2] == '?' && w[3] == '\\' && w[4] == 'C');
    for (n = 0; w && w[n] && w[n] != '/'; ++n) {}
    CHECK(n == 32004); a3p_path_end(&a);
    p[32000] = 'a'; FAILS(a3p_path(&a, p), ENAMETOOLONG); a3p_path_end(&a);
    /* a name that means a device: Windows opens that, wherever the file would be. Its answer \\.\nul is not taken for a server */
    p[300] = 0; memcpy(p + 296, "/nul", 4); w = a3p_path(&a, p); CHECK(w && w[0] == 'C'); a3p_path_end(&a);
    CHECK((f = fopen("nul", "wb")) && !strcmp(h->seen.name, "nul|wb") && !fclose(f));
    memset(p + 296, 'a', 5); p[900] = 0; h->set[NO_MEMORY] = 1;
    FAILS(fopen(p, "rb"), ENOMEM); FAILS(opendir(XP), ENOMEM); FAILS(!mkdir(p), ENOMEM); FAILS(!rename(p, XP "a"), ENOMEM); FAILS(!rename(XP "a", p), ENOMEM);
    p[400] = 0; FAILS(fopen(p, "rb"), ENOENT); h->set[NO_MEMORY] = 0;
}
/* a3p_wide on random bytes: never past its room, a valid text as a whole, otherwise each part between two / by itself */
static void random_names(void)
{
    static const int pages[] = {1252, 1251, 932, 936, 949, 950, 1250, 1253, 1255, 1256};
    static const char *const pieces[] = {"a", "/", "\xC3\xBC", "\xE8\xA1\xA8", "\xF0\x9F\x9B\xAB", "\xFC", "\x95\x5C", "\xD6\xD0", "\\", " ", "\xE2\x82", "\xC3", "\x81", "\xFF", ".", "x/y"};
    unsigned long long dice = 123456789;
    int round;
    for (round = 0; round < 20000; ++round) {
        char p[100];
        wchar_t got[102], want[102];
        int n = 0, k, m, at = 0, from, to;
        h->set[CODE_PAGE] = pages[round % 10];
        for (k = 1 + (int)(round % 12); k > 0; --k) {
            dice = dice * 6364136223846793005ULL + 1442695040888963407ULL;
            memcpy(p + n, pieces[dice >> 60], strlen(pieces[dice >> 60])); n += (int)strlen(pieces[dice >> 60]);
        }
        for (k = 0; k < 102; ++k) got[k] = 0x7777;
        m = a3p_wide(p, n, got + 1);
        CHECK(m > 0 && m <= n && got[0] == 0x7777 && got[n + 1] == 0x7777);
        k = MultiByteToWideChar(65001, 8, p, n, want, 102);
        if (k > 0) at = k;
        else for (from = 0; from < n; from = to, at += k) {
            for (to = from + 1; to < n && p[to] != '/'; ++to) {}
            if ((k = MultiByteToWideChar(65001, 8, p + from, to - from, want + at, 102 - at)) <= 0) k = MultiByteToWideChar(0, 0, p + from, to - from, want + at, 102 - at);
        }
        CHECK(at == m && !memcmp(got + 1, want, (size_t)m * sizeof(*want)));
    }
    h->set[CODE_PAGE] = 1252;
}
#if __has_include("../native/avionics/a380x_crash_memory.h")
#include "../native/avionics/a380x_crash_memory.h"
/* X-Plane's folder in UTF-8 and in the code page: the same file, and the next start reads which part was at work */
static void crash_memory(void)
{
    static const char *const parts[] = {"taxi camera"}, *const files[] = {FOLDER "/session.bin", XP "Fl\xFCge/session.bin"};
    CrashMemoryLast last;
    int i;
    CHECK(!mkdir(FOLDER));
    for (i = 0; i < 2; ++i) {
        last = cm_begin(files[i], "1", parts, 1);
        CHECK(last.end == CM_NOTHING && cm_page != &cm_none && !access(files[0], 0));
        if (cm_page == &cm_none) continue;
        cm_page->part = 1; UnmapViewOfFile(cm_page); CloseHandle(cm_map); CloseHandle(cm_file); cm_page = &cm_none;      /* it dies there */
        last = cm_begin(files[i], "2", parts, 1);
        CHECK(last.end == CM_OURS && !strcmp(last.part, "taxi camera") && !strcmp(last.version, "1")); cm_end();
        last = cm_begin(files[i], "2", parts, 1);
        CHECK(last.end == CM_NORMAL && !strcmp(last.version, "2")); cm_end();
        CHECK(!remove(files[0]));
    }
    last = cm_begin(XP "none/session.bin", "1", parts, 1); CHECK(last.end == CM_NOTHING && cm_page == &cm_none); cm_end();
    CHECK(!rmdir(FOLDER));
}
#else
static void crash_memory(void) { }
#endif
#define RUN(x) do { int b = h->count[BLOCKS], f = h->count[FILES], l = h->count[LISTS], c = h->count[LOCALES]; x; \
    if (h->count[BLOCKS] != b || h->count[FILES] != f || h->count[LISTS] != l || h->count[LOCALES] != c) h->fault(__LINE__, #x " leaves something behind"); } while (0)
EXPORT void test(struct Host *host)
{
    h = host;
    RUN(numbers()); RUN(without_a_locale()); RUN(files()); RUN(names()); RUN(other_paths()); RUN(random_names()); RUN(crash_memory());
    RUN(lengths("C:\\X-Plane 12")); RUN(lengths("//server/share")); RUN(lengths("\\\\server\\share"));
}
#endif
#endif

#else      /* ---- The Mac's side ------------------------------------------------------------------------------------------- */
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <iconv.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xlocale.h>
#define MS static __attribute__((ms_abi))
typedef uint16_t Letter;
static struct Host host;
static char root[600];
static locale_t german;
static int faults, meet, met;
static _Thread_local unsigned last_error;
static _Thread_local int crt_errno;
static void add(int what, int n) { __atomic_add_fetch(&host.count[what], n, __ATOMIC_RELAXED); }
MS void fault(int line, const char *what)
{
    ++faults;
    printf("line %d: %s   [errno %d, Windows' error %u, last name <%s>]\n", line, what, crt_errno, last_error, host.seen.name);
}

/* ---- Letters ---------------------------------------------------------------------------------------------------------------- */
static int length(const Letter *w) { int n = 0; while (w[n]) ++n; return n; }
/* Strict UTF-8 (the Unicode standard's table 3-7). -1: broken, -2: no room */
static int from_utf8(const char *text, int n, Letter *o, int room)
{
    const unsigned char *s = (const unsigned char *)text;
    int i = 0, k = 0, j;
    while (i < n) {
        unsigned c = s[i++], v = c, low = 0x80, high = 0xBF;
        int more = c < 0x80 ? 0 : c >= 0xC2 && c <= 0xDF ? 1 : (c & 0xF0) == 0xE0 ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : -1;
        if (more < 0 || i + more > n) return -1;
        if (more) v = c & (0x3Fu >> more);
        if (c == 0xE0) low = 0xA0; else if (c == 0xED) high = 0x9F; else if (c == 0xF0) low = 0x90; else if (c == 0xF4) high = 0x8F;
        for (j = 0; j < more; ++j, low = 0x80, high = 0xBF) { if (s[i] < low || s[i] > high) return -1; v = v << 6 | (s[i++] & 63u); }
        if (k + (v > 0xFFFF) >= room) return -2;
        if (v > 0xFFFF) { o[k++] = (Letter)(0xD7C0 + (v >> 10)); v = 0xDC00 | (v & 0x3FF); }
        o[k++] = (Letter)v;
    }
    return k;
}
static int to_utf8(const Letter *w, int n, char *o, int room)
{
    static const unsigned char first_of[] = {0, 0xC0, 0xE0, 0xF0};
    int i, k = 0, j;
    for (i = 0; i < n; ++i) {
        unsigned v = w[i];
        int more;
        if (v >= 0xD800 && v < 0xDC00 && i + 1 < n && w[i + 1] >= 0xDC00 && w[i + 1] < 0xE000) v = 0x10000 + ((v & 0x3FF) << 10) + (w[++i] & 0x3FFu);
        else if (v >= 0xD800 && v < 0xE000) return -1;
        more = v < 0x80 ? 0 : v < 0x800 ? 1 : v < 0x10000 ? 2 : 3;
        if (k + more >= room) return -2;
        o[k++] = (char)(first_of[more] | v >> 6 * more);
        for (j = more - 1; j >= 0; --j) o[k++] = (char)(0x80 | (v >> 6 * j & 63));
    }
    return k;
}
static int from_page(const char *s, int n, Letter *o, int room)
{
    char page[16], *out = (char *)o, *in = (char *)(uintptr_t)s;
    size_t left = (size_t)n, have = (size_t)room * 2;
    iconv_t c;
    snprintf(page, sizeof(page), "CP%d", host.set[CODE_PAGE]);
    c = iconv_open("UTF-16LE", page); assert(c != (iconv_t)-1);
    while (left && iconv(c, &in, &left, &out, &have) == (size_t)-1) {
        if (have < 2) break;
        *out++ = '?'; *out++ = 0; have -= 2; ++in; --left;      /* no letter there: Windows' default one */
    }
    iconv_close(c);
    return left ? -2 : room - (int)(have / 2);
}
MS int multi_byte_to_wide_char(unsigned page, unsigned how, const char *s, int n, Letter *o, int room)
{
    int k;
    assert(s && (n > 0 || n == -1) && o && room > 0 && how == (page == 65001 ? 8 : 0));      /* without the 8 broken letters became U+FFFD */
    if (n < 0) n = (int)strlen(s) + 1;
    k = page == 65001 ? from_utf8(s, n, o, room) : from_page(s, n, o, room);
    if (k < 0) last_error = k == -2 ? 122 : 1113;
    return k < 0 ? 0 : k;
}
MS int wide_char_to_multi_byte(unsigned page, unsigned how, const Letter *w, int n, char *o, int room, const char *other, int *used)
{
    int k;
    assert(page == 65001 && how == 128 && n == -1 && !other && !used);
    k = to_utf8(w, length(w) + 1, o, room);
    if (k < 0) last_error = k == -2 ? 122 : 1113;
    return k < 0 ? 0 : k;
}

/* ---- Names of files --------------------------------------------------------------------------------------------------------- */
static void saw(int kind, const Letter *w)
{
    int k = to_utf8(w, length(w), host.seen.name, sizeof(host.seen.name) - 100);
    host.seen.kind = kind; host.seen.name[k > 0 ? k : 0] = 0;
}
static int is_device(const char *part)
{
    size_t n = strcspn(part, ".: ");
    return (n == 3 && (!strncasecmp(part, "CON", 3) || !strncasecmp(part, "PRN", 3) || !strncasecmp(part, "AUX", 3) || !strncasecmp(part, "NUL", 3)))
        || (n == 4 && part[3] > '0' && part[3] <= '9' && (!strncasecmp(part, "COM", 3) || !strncasecmp(part, "LPT", 3)));
}
/* The whole name as GetFullPathNameW gives it: backslashes, without . and .. and without dots at the end; the \\?\ form as it is */
static char *whole(const Letter *w)
{
    static _Thread_local char out[100000];
    char in[100000], *part[2000], *p, *rest = in;
    int n = to_utf8(w, length(w), in + 20, sizeof(in) - 30), k = 0, keep = 0, i, folder;
    size_t at;
    if (n <= 0) return NULL;
    rest = in + 20; rest[n] = 0;
    if (!strncmp(rest, "\\\\?\\", 4)) return strcpy(out, rest);
    for (p = rest; *p; ++p) if (*p == '/') *p = '\\';
    folder = p[-1] == '\\';
    if (rest[0] == '\\' && rest[1] == '\\') { strcpy(out, "\\\\"); rest += 2; keep = 2; }
    else {
        snprintf(out, sizeof(out), "%c:\\", rest[1] == ':' ? rest[0] : 'C');
        if (rest[1] == ':' ? rest[2] != '\\' : rest[0] != '\\') { rest += rest[1] == ':' ? 2 : 0; rest -= 12; memcpy(rest, "\\X-Plane 12\\", 12); }
        else if (rest[1] == ':') rest += 2;
    }
    for (p = strtok(rest, "\\"); p; p = strtok(NULL, "\\")) {
        if (!strcmp(p, "..")) { if (k > keep) --k; continue; }
        for (at = strlen(p); at && p[at - 1] == '.'; ) p[--at] = 0;
        if (at) part[k++] = p;
    }
    if (k && !folder && is_device(part[k - 1])) { snprintf(out, sizeof(out), "\\\\.\\%s", part[k - 1]); return out; }
    for (i = 0, at = strlen(out); i < k; ++i) at += (size_t)snprintf(out + at, sizeof(out) - at, "%s%s", i ? "\\" : "", part[i]);
    if (folder && k) strcpy(out + at, "\\");
    return out;
}
/* The Mac's file for it: 0, or Windows' error. A name of `most` letters or more is too long, but not behind \\?\ */
static unsigned place(const Letter *w, char *o, size_t room, int most)
{
    static Letter counted[100000];
    char *p = whole(w), *q;
    int long_form;
    if (!p) return 3;
    long_form = !strncmp(p, "\\\\?\\", 4);
    if (!strncmp(p, "\\\\.\\", 4)) { snprintf(o, room, "/dev/null"); return 0; }
    if (!long_form && from_utf8(p, (int)strlen(p), counted, 100000) >= most) return 3;
    p += long_form ? 4 : 0;
    if (strchr(p, '/') || strstr(p, "\\.\\") || strstr(p, "\\..\\")) return 123;      /* only behind \\?\ : there nobody tidies up */
    if (long_form && !strncmp(p, "UNC\\", 4)) snprintf(o, room, "%s/net/%s", root, p + 4);
    else if (!long_form && *p == '\\') snprintf(o, room, "%s/net/%s", root, p + 2);
    else if (p[1] == ':' && p[2] == '\\') snprintf(o, room, "%s/%c/%s", root, p[0], p + 3);
    else return 123;
    for (q = o + strlen(root); *q; ++q) { if (strchr("<>:\"|?*", *q)) return 123; if (*q == '\\') *q = '/'; }
    return 0;
}
static int fails(unsigned error)      /* the library's own table from Windows' error to errno */
{
    last_error = error;
    crt_errno = error == 5 || error == 32 ? 13 : error == 183 ? 17 : error == 145 ? 41 : error == 2 || error == 3 || error == 123 ? 2 : 22;
    return -1;
}
static unsigned not_there(const char *f)      /* 2: only the last part, 3: a folder on the way */
{
    char t[4000], *cut;
    struct stat st;
    snprintf(t, sizeof(t), "%s", f);
    if (t[strlen(t) - 1] == '/') t[strlen(t) - 1] = 0;
    cut = strrchr(t, '/'); *cut = 0;
    return stat(t, &st) || !S_ISDIR(st.st_mode) ? 3 : 2;
}
MS unsigned get_last_error(void) { return last_error; }
MS unsigned get_full_path_name(const Letter *w, unsigned room, Letter *o, Letter **file)
{
    static _Thread_local Letter all[100000];
    char *p = whole(w);
    int n;
    assert(!file);
    if (!p) { last_error = 3; return 0; }
    n = from_utf8(p, (int)strlen(p), all, 100000); assert(n > 0);
    if ((unsigned)n >= room) return (unsigned)n + 1;
    memcpy(o, all, (size_t)n * 2); o[n] = 0;
    return (unsigned)n;
}
MS void *w_fopen(const Letter *w, const Letter *how)
{
    char f[4000], mode[70], *cut;
    struct stat st;
    unsigned error;
    FILE *file;
    int i;
    assert(w && *w && how && (*how == 'r' || *how == 'w' || *how == 'a'));      /* anything else ends the program */
    for (i = 0; how[i]; ++i) mode[i] = (char)how[i];
    mode[i] = 0; saw('o', w); strcat(strcat(host.seen.name, "|"), mode);
    if (host.set[IN_USE]) { fails(32); return NULL; }
    if ((error = place(w, f, sizeof(f), 260))) { fails(error); return NULL; }
    if (!stat(f, &st) && S_ISDIR(st.st_mode)) { fails(5); return NULL; }
    if ((cut = strpbrk(mode, "t,"))) *cut = 0;
    if (!(file = fopen(f, mode))) { fails(not_there(f)); return NULL; }
    add(FILES, 1);
    return file;
}
MS int c_fclose(FILE *f) { add(FILES, -1); return fclose(f); }
MS int w_remove(const Letter *w)
{
    char f[4000];
    struct stat st;
    unsigned error = place(w, f, sizeof(f), 260);
    saw('d', w);
    if (host.set[IN_USE]) return fails(32);
    if (error || stat(f, &st)) return fails(error ? error : not_there(f));
    return S_ISDIR(st.st_mode) || unlink(f) ? fails(5) : 0;
}
MS int w_mkdir(const Letter *w)
{
    char f[4000];
    unsigned error = place(w, f, sizeof(f), 248);      /* "MAX_PATH minus 12": a file with a short name must still fit */
    saw('m', w);
    return error ? fails(error) : mkdir(f, 0777) ? fails(errno == EEXIST ? 183 : 3) : 0;
}
MS int w_rmdir(const Letter *w)
{
    char f[4000];
    unsigned error = place(w, f, sizeof(f), 260);
    saw('x', w);
    return error ? fails(error) : rmdir(f) ? fails(errno == ENOTEMPTY ? 145 : errno == ENOENT ? not_there(f) : 267) : 0;
}
MS int w_access(const Letter *w, int mode)
{
    char f[4000];
    unsigned error = place(w, f, sizeof(f), 260);
    assert(!(mode & ~6));      /* anything else ends the program */
    saw('a', w);
    return error ? fails(error) : access(f, F_OK) ? fails(not_there(f)) : access(f, mode) ? fails(5) : 0;
}
struct Stat64i32 { unsigned device; uint16_t node, mode; int16_t links, user, group; unsigned special; int size; long long read, written, made; };
MS int w_stat(const Letter *w, struct Stat64i32 *o)
{
    char f[4000];
    struct stat st;
    unsigned error = place(w, f, sizeof(f), 260);
    saw('s', w); memset(o, 0, sizeof(*o));
    if (error || stat(f, &st)) return fails(error ? error : not_there(f));
    o->mode = S_ISDIR(st.st_mode) ? 0x41FF : 0x81B6; o->size = S_ISDIR(st.st_mode) ? 0 : (int)st.st_size; o->written = st.st_mtime;
    return 0;
}
MS int move_file(const Letter *from, const Letter *to, unsigned how)
{
    char a[4000], b[4000];
    struct stat st, there;
    saw('r', to); host.seen.options = how;
    if ((last_error = host.set[MOVE_ERROR] ? (unsigned)host.set[MOVE_ERROR] : host.set[IN_USE] ? 32 : 0)) return 0;
    if ((last_error = place(from, a, sizeof(a), 260)) || (last_error = place(to, b, sizeof(b), 260))) return 0;
    if (stat(a, &st)) { last_error = not_there(a); return 0; }
    if (!stat(b, &there) && (!(how & 1) || S_ISDIR(there.st_mode))) { last_error = how & 1 ? 5 : 183; return 0; }
    if (rename(a, b)) last_error = 3;
    return !last_error;
}
struct Found { unsigned attributes, times[6], size_high, size_low, reserved[2]; Letter name[260], short_name[14]; };      /* WIN32_FIND_DATAW */
struct List { DIR *folder; int half; };
MS int find_next(struct List *l, struct Found *o)
{
    static const Letter half[] = {'x', 0xD83D, '.', 't', 'x', 't', 0};
    struct dirent *e;
    assert(l != (void *)-1);
    memset(o, 0xEE, sizeof(*o));
    if (host.set[HALF_A_LETTER] && !l->half) { l->half = 1; memcpy(o->name, half, sizeof(half)); return 1; }
    if (!(e = readdir(l->folder))) { last_error = 18; return 0; }
    o->name[from_utf8(e->d_name, (int)strlen(e->d_name), o->name, 259)] = 0;
    return 1;
}
MS void *find_first(const Letter *w, struct Found *o)
{
    static Letter folder[40000];
    char f[4000];
    struct stat st;
    struct List *l;
    int n = length(w);
    _Static_assert(sizeof(struct Found) == 592, "as Windows' own");
    saw('f', w);
    assert(n > 1 && w[n - 1] == '*' && (w[n - 2] == '\\' || w[n - 2] == '/'));
    if (n >= 260 && w[2] != '?') { last_error = 3; return (void *)-1; }
    memcpy(folder, w, (size_t)n * 2); folder[n - 1] = 0;
    if ((last_error = place(folder, f, sizeof(f), 260))) return (void *)-1;
    f[strlen(f) - (f[strlen(f) - 1] == '/')] = 0;
    if (stat(f, &st)) { last_error = 3; return (void *)-1; }
    if (!S_ISDIR(st.st_mode)) { last_error = 267; return (void *)-1; }
    if (!strcmp(f + strlen(root), "/C/empty")) { last_error = 2; return (void *)-1; }
    l = calloc(1, sizeof(*l)); l->folder = opendir(f);
    add(LISTS, 1);
    return find_next(l, o) ? l : (void *)-1;
}
MS int find_close(struct List *l) { assert(l != (void *)-1); closedir(l->folder); free(l); add(LISTS, -1); return 1; }

/* ---- A page of a file as memory --------------------------------------------------------------------------------------------- */
MS void *create_file(const Letter *w, unsigned want, unsigned share, const void *safety, unsigned how, unsigned kind, const void *like)
{
    char f[4000];
    int d;
    assert(want == 0xC0000000u /* read and write */ && share == 1 && !safety && how == 4 /* opens it or makes it */ && kind == 128 && !like);
    saw('c', w);
    if ((last_error = place(w, f, sizeof(f), 260))) return (void *)-1;
    if ((d = open(f, O_RDWR | O_CREAT, 0666)) < 0) { last_error = not_there(f); return (void *)-1; }
    add(FILES, 1);
    return (void *)(intptr_t)d;
}
MS int set_file_pointer(void *h, int64_t to, int64_t *now, unsigned from) { assert(!now && !from); return lseek((int)(intptr_t)h, to, SEEK_SET) == to; }
MS int set_end_of_file(void *h) { return !ftruncate((int)(intptr_t)h, lseek((int)(intptr_t)h, 0, SEEK_CUR)); }
MS void *create_file_mapping(void *h, const void *safety, unsigned protect, unsigned high, unsigned low, const Letter *name)
{
    assert(!safety && protect == 4 /* read and write */ && !high && low == 4096 && !name);
    add(FILES, 1);
    return (void *)(intptr_t)dup((int)(intptr_t)h);
}
MS void *map_view(void *h, unsigned want, unsigned high, unsigned low, uint64_t n)
{
    void *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_SHARED, (int)(intptr_t)h, 0);
    assert(want & 2 && !high && !low && n == 4096 && p != MAP_FAILED);
    add(FILES, 1);
    return p;
}
MS int unmap_view(void *p) { add(FILES, -1); return !munmap(p, 4096); }
MS int close_handle(void *h) { add(FILES, -1); return !close((int)(intptr_t)h); }

/* ---- Numbers ---------------------------------------------------------------------------------------------------------------- */
MS void *create_locale(int what, const char *name)
{
    assert(!what /* LC_ALL */ && !strcmp(name, "C"));
    add(LOCALES_MADE, 1);
    if (host.set[NO_LOCALE]) return NULL;
    if (meet) { __atomic_add_fetch(&met, 1, __ATOMIC_ACQ_REL); while (__atomic_load_n(&met, __ATOMIC_ACQUIRE) < 2) sched_yield(); }
    add(LOCALES, 1);
    return malloc(1);
}
MS void free_locale(void *l) { assert(l); add(LOCALES, -1); free(l); }
static locale_t of(const void *l) { return l ? LC_C_LOCALE : german; }
static void saw_number(int kind, uint64_t options, const void *out, uint64_t size, const char *format, const void *l)
{
    host.seen.kind = kind; host.seen.options = options; host.seen.out = out; host.seen.size = size; host.seen.format = format; host.seen.locale = l;
}
/* "Exactly representable floating point numbers ending in '5' would always round up", unless the caller asks for the standard's way */
static double half_goes_up(double v, const char *format, char how)
{
    char t[1600];
    const char *dot = strchr(format, '.');
    int after = dot ? (int)strtol(dot + 1, NULL, 10) : 6, i;
    if (v - v != 0 || v == 0 || strchr("aA", how)) return v;
    if (strchr("gG", how) && after) --after;
    snprintf_l(t, sizeof(t), LC_C_LOCALE, strchr("fF", how) ? "%.1100f" : "%.1100e", v);
    i = (int)(strchr(t, '.') - t) + 1 + after;
    if (t[i++] != '5') return v;
    while (t[i] == '0') ++i;
    return t[i] >= '1' && t[i] <= '9' ? v : nextafter(v, v > 0 ? INFINITY : -INFINITY);
}
/* Writes as much as fits and gives the whole length. The arguments are where Windows' va_list points: 8 bytes each */
static int print(char *o, uint64_t room, const char *f, const void *l, const uint64_t *a, uint64_t options)
{
    char t[2000], one[64];
    uint64_t at = 0;
    while (*f) {
        int n = 0, m, k;
        double d;
        if (*f != '%') { if (at + 1 < room) o[at] = *f; ++at; ++f; continue; }
        do {
            one[n++] = *f++;
            if (*f == '*') { n += snprintf(one + n, 12, "%d", (int)*a++); ++f; }
        } while (strchr("-+ #0123456789.hljzt*", *f));
        one[n++] = *f; one[n] = 0;
        if (*f == '%') m = snprintf(t, sizeof(t), "%%");
        else if (strchr("eEfFgGaA", *f)) { memcpy(&d, a++, 8); m = snprintf_l(t, sizeof(t), of(l), one, options & 32 ? d : half_goes_up(d, one, *f)); }
        else m = snprintf_l(t, sizeof(t), of(l), one, *a++);
        ++f; assert(m >= 0 && m < (int)sizeof(t));
        for (k = 0; k < m; ++k, ++at) if (at + 1 < room) o[at] = t[k];
    }
    if (room) o[at < room ? at : room - 1] = 0;
    return (int)at;
}
MS int print_text(uint64_t options, char *o, uint64_t size, const char *f, void *l, const uint64_t *a)
{
    saw_number('p', options, o, size, f, l);
    assert(options & 2 && f && (o || !size));      /* without the 2: no closing zero, and -1 when it is too long */
    return print(o, size, f, l, a, options);
}
MS int print_file(uint64_t options, FILE *file, const char *f, void *l, const uint64_t *a)
{
    char t[2000];
    saw_number('P', options, NULL, 0, f, l);
    print(t, sizeof(t), f, l, a, options);
    return fputs(t, file) < 0 ? -1 : (int)strlen(t);
}
MS int read_text(uint64_t options, const char *t, uint64_t size, const char *f, void *l, void *const *a)
{
    saw_number('r', options, NULL, size, f, l);
    return sscanf_l(t, of(l), f, a[0], a[1]);
}
MS int read_file(uint64_t options, FILE *file, const char *f, void *l, void *const *a) { saw_number('R', options, NULL, 0, f, l); return fscanf_l(file, of(l), f, a[0], a[1]); }
MS double c_strtod(const char *t, char **end, void *l) { return strtod_l(t, end, of(l)); }
MS float c_strtof(const char *t, char **end, void *l) { return strtof_l(t, end, of(l)); }

/* ---- The rest of the library ------------------------------------------------------------------------------------------------ */
MS void *c_malloc(size_t n)
{
    void *p = host.set[NO_MEMORY] ? NULL : malloc(n);
    if (p) { add(BLOCKS, 1); memset(p, 0xDD, n); } else crt_errno = 12;
    return p;
}
MS void c_free(void *p) { if (p) add(BLOCKS, -1); free(p); }
MS void *c_memcpy(void *a, const void *b, size_t n) { return memcpy(a, b, n); }
MS void *c_memset(void *a, int c, size_t n) { return memset(a, c, n); }
MS int c_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
MS size_t c_strlen(const char *s) { return strlen(s); }
MS size_t c_wcslen(const Letter *s) { return (size_t)length(s); }
MS int c_strcmp(const char *a, const char *b) { return strcmp(a, b); }
MS char *c_strstr(const char *a, const char *b) { return strstr(a, b); }
MS char *c_strrchr(const char *a, int c) { return strrchr(a, c); }
MS int *c_errno(void) { return &crt_errno; }
MS void *c_iob(unsigned i) { return i ? stdout : stdin; }
MS size_t c_fread(void *p, size_t a, size_t b, FILE *f) { return fread(p, a, b, f); }
MS size_t c_fwrite(const void *p, size_t a, size_t b, FILE *f) { return fwrite(p, a, b, f); }
MS int c_fseek(FILE *f, int at, int from) { return fseek(f, at, from); }
MS void c_rewind(FILE *f) { rewind(f); }
MS void nobody(const char *name) { fprintf(stderr, "the DLL calls %s, which is not here\n", name); abort(); }
static const struct { const char *name; void *address; } functions[] = {
    {"MultiByteToWideChar", multi_byte_to_wide_char}, {"WideCharToMultiByte", wide_char_to_multi_byte}, {"GetLastError", get_last_error}, {"GetFullPathNameW", get_full_path_name},
    {"MoveFileExW", move_file}, {"FindFirstFileW", find_first}, {"FindNextFileW", find_next}, {"FindClose", find_close},
    {"CreateFileW", create_file}, {"SetFilePointerEx", set_file_pointer}, {"SetEndOfFile", set_end_of_file}, {"CreateFileMappingW", create_file_mapping}, {"MapViewOfFile", map_view},
    {"UnmapViewOfFile", unmap_view}, {"CloseHandle", close_handle}, {"_wfopen", w_fopen}, {"fclose", c_fclose},
    {"_wremove", w_remove}, {"_wmkdir", w_mkdir}, {"_wrmdir", w_rmdir}, {"_waccess", w_access}, {"_wstat64i32", w_stat}, {"_create_locale", create_locale}, {"_free_locale", free_locale},
    {"__stdio_common_vsprintf", print_text}, {"__stdio_common_vfprintf", print_file}, {"__stdio_common_vsscanf", read_text}, {"__stdio_common_vfscanf", read_file},
    {"_strtod_l", c_strtod}, {"_strtof_l", c_strtof}, {"malloc", c_malloc}, {"free", c_free}, {"memcpy", c_memcpy}, {"memset", c_memset}, {"memcmp", c_memcmp}, {"strlen", c_strlen},
    {"wcslen", c_wcslen}, {"strcmp", c_strcmp}, {"strstr", c_strstr}, {"strrchr", c_strrchr}, {"_errno", c_errno}, {"__acrt_iob_func", c_iob}, {"fread", c_fread}, {"fwrite", c_fwrite},
    {"fseek", c_fseek}, {"rewind", c_rewind}};

/* ---- The loader: Microsoft's "PE Format" ------------------------------------------------------------------------------------ */
#define AT(type, offset) (*(type *)(base + (offset)))
static unsigned char *base;
static void *room(size_t n) { void *p = mmap(NULL, n, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0); assert(p != MAP_FAILED); return p; }
static void *function(const char *name)
{
    static unsigned char *stubs;
    unsigned char *stub;
    void *last = nobody;
    size_t i;
    for (i = 0; i < sizeof(functions) / sizeof(functions[0]); ++i) if (!strcmp(functions[i].name, name)) return functions[i].address;
    if (!stubs) stubs = room(65536);
    stub = stubs; stubs += 24;                                                   /* mov rcx, name; mov rax, nobody; jmp rax */
    memcpy(stub, "\x48\xB9", 2); memcpy(stub + 2, &name, 8); memcpy(stub + 10, "\x48\xB8", 2); memcpy(stub + 12, &last, 8); memcpy(stub + 20, "\xFF\xE0", 2);
    return stub;
}
static void load(const char *path)
{
    static unsigned char raw[2 << 20];
    FILE *f = fopen(path, "rb");
    uint32_t pe, at, end, k, import;
    unsigned char *section;
    int i;
    int64_t moved;
    assert(f && fread(raw, 1, sizeof(raw), f) > 1000); fclose(f);
    pe = *(uint32_t *)(raw + 60); assert(!memcmp(raw + pe, "PE\0\0\x64\x86", 6));
    base = room(*(uint32_t *)(raw + pe + 80));
    memcpy(base, raw, *(uint32_t *)(raw + pe + 84));
    section = base + pe + 24 + AT(uint16_t, pe + 20);
    for (i = 0; i < AT(uint16_t, pe + 6); ++i, section += 40) {
        uint32_t *s = (uint32_t *)section;                                       /* 2: size there, 3: place there, 4: size in the file, 5: place in the file */
        memcpy(base + s[3], raw + s[5], s[4] < s[2] ? s[4] : s[2]);
    }
    moved = (int64_t)(uintptr_t)base - AT(int64_t, pe + 48);
    for (at = AT(uint32_t, pe + 176), end = at + AT(uint32_t, pe + 180); at < end; at += AT(uint32_t, at + 4))
        for (k = 8; k < AT(uint32_t, at + 4); k += 2) {
            uint16_t r = AT(uint16_t, at + k);
            assert(r >> 12 == 10 || !r);
            if (r) AT(int64_t, AT(uint32_t, at) + (r & 4095)) += moved;
        }
    for (import = AT(uint32_t, pe + 144); AT(uint32_t, import + 12); import += 20)
        for (at = AT(uint32_t, import + 16), k = AT(uint32_t, import); AT(uint64_t, k); at += 8, k += 8) AT(void *, at) = function((char *)base + AT(uint64_t, k) + 2);
}
static void *exported(const char *name)
{
    uint32_t e = AT(uint32_t, AT(uint32_t, 60) + 136), i;
    for (i = 0; i < AT(uint32_t, e + 24); ++i)
        if (!strcmp((char *)base + AT(uint32_t, AT(uint32_t, e + 32) + 4 * i), name))
            return base + AT(uint32_t, AT(uint32_t, e + 28) + 4 * AT(uint16_t, AT(uint32_t, e + 36) + 2 * i));
    abort();
}
static void *first_number(void *out) { ((__attribute__((ms_abi)) void (*)(char *, int))exported("first"))(out, 20); return NULL; }
int main(int argc, char **argv)
{
    static const char *const folders[] = {"C", "C/X-Plane 12", "C/X-Plane 12/Aircraft", "C/empty", "net", "net/server", "net/server/share"};
    char path[700], number[2][20];
    pthread_t thread[2];
    size_t i;
    assert(argc == 3 && strlen(argv[2]) < 300);
    snprintf(root, sizeof(root), "%s", argv[2]);
    for (i = 0; i < sizeof(folders) / sizeof(folders[0]); ++i) { snprintf(path, sizeof(path), "%s/%s", root, folders[i]); assert(!mkdir(path, 0777)); }
    german = newlocale(LC_ALL_MASK, "de_DE.UTF-8", NULL); assert(german);
    host.fault = fault; host.set[CODE_PAGE] = 1252;
    load(argv[1]);
    meet = 1;      /* two threads make the locale at the same time: one stays, both have a point */
    for (i = 0; i < 2; ++i) assert(!pthread_create(&thread[i], NULL, first_number, number[i]));
    for (i = 0; i < 2; ++i) assert(!pthread_join(thread[i], NULL));
    meet = 0;
    if (strcmp(number[0], "2.50") || strcmp(number[1], "2.50") || host.count[LOCALES_MADE] != 2 || host.count[LOCALES] != 1) fault(__LINE__, "two threads at the first number");
    ((__attribute__((ms_abi)) void (*)(struct Host *))exported("test"))(&host);
    if (!faults) printf("a380x_portable.h in a Windows DLL: the same options as MinGW's own functions, files, names, long names, errors: passed\n");
    return faults != 0;
}
#endif
