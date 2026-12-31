/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_portable.h: numbers and letters in a process with a German, French or Russian locale. Then its Windows half
 * (a380x_portable_win.h) on a small Windows of this file: a drive E: in the folder given as argument, names of 16-bit letters,
 * three code pages, the limits for long names. No X-Plane and no real Windows.
 */
#include "a380x_portable.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *const locales[] = {"C", "de_DE.UTF-8", "fr_FR.UTF-8", "ru_RU.UTF-8"};
static char folder[1024];

/* ---- Numbers and letters: the header as this computer has it ------------------------------------------------------------- */
static __attribute__((format(printf, 3, 4))) int with_list(char *out, size_t size, const char *format, ...)
{
    va_list list;
    int n;
    va_start(list, format); n = vsnprintf(out, size, format, list); va_end(list);
    return n;
}
static __attribute__((format(printf, 2, 3))) void file_with_list(FILE *f, const char *format, ...)
{
    va_list list;
    va_start(list, format); vfprintf(f, format, list); va_end(list);
}
static int own_locale_writes(const char *wanted)      /* in brackets the name is the library's own function, as other add-ons call it */
{
    char text[40];
    (snprintf)(text, sizeof(text), "%.3f", 2.345);
    return !strcmp(text, wanted);
}
static int numbers(void)
{
    char text[200], word[8], path[1100], *end;
    double d;
    float f;
    int n, c, seen = 0;
    size_t k;
    snprintf(path, sizeof(path), "%s/numbers.txt", folder);
    for (k = 0; k < sizeof(locales) / sizeof(locales[0]); ++k) {
        const char *own = k ? "2,345" : "2.345";
        FILE *file;
        if (!setlocale(LC_ALL, locales[k])) continue;      /* not on this computer */
        ++seen;
        assert(own_locale_writes(own));
        n = snprintf(text, sizeof(text), "{\"pitch\":%.3f,\"n\":%.10g,\"k\":%+.1e,\"i\":%d,\"z\":%zu,\"l\":%lld,\"s\":\"%-3s|\"}",
                     2.345, 0.1, -12600.0, -7, (size_t)9, 1LL << 40, "ab");
        assert(!strcmp(text, "{\"pitch\":2.345,\"n\":0.1,\"k\":-1.3e+04,\"i\":-7,\"z\":9,\"l\":1099511627776,\"s\":\"ab |\"}"));
        assert(n == (int)strlen(text));
        assert(snprintf(text, 4, "%.3f", 2.345) == 5 && !strcmp(text, "2.3"));
        assert(with_list(text, sizeof(text), "%.2f %d", 0.25, 3) == 6 && !strcmp(text, "0.25 3"));
        assert(sprintf(text, "%.1f", 7.5) == 3 && !strcmp(text, "7.5"));
        file = fopen(path, "w+");
        assert(file && fprintf(file, "%.2f %s\n", 1.25, "x") == 7);
        file_with_list(file, "%.1f", 6.5);
        rewind(file);
        assert(fscanf(file, "%lf %7s %f", &d, word, &f) == 3 && d == 1.25 && !strcmp(word, "x") && f == 6.5f);
        assert(!fclose(file) && !remove(path));
        assert(sscanf("12.5 7 0.75", "%lf %d %f", &d, &n, &f) == 3 && d == 12.5 && n == 7 && f == 0.75f);
        assert(strtod("3.25e2,", &end) == 325 && *end == ',' && strtof("0.5", NULL) == 0.5f && atof(" 1.75 kg") == 1.75);
        assert(!strcmp(localeconv()->decimal_point, "."));
        for (c = -1; c < 256; ++c) {
            assert(!isdigit(c) == !isdigit_l(c, LC_C_LOCALE) && !islower(c) == !islower_l(c, LC_C_LOCALE));
            assert(!isupper(c) == !isupper_l(c, LC_C_LOCALE) && !isalpha(c) == !isalpha_l(c, LC_C_LOCALE));
            assert(!isalnum(c) == !isalnum_l(c, LC_C_LOCALE) && !isxdigit(c) == !isxdigit_l(c, LC_C_LOCALE));
            assert(!isspace(c) == !isspace_l(c, LC_C_LOCALE) && !isprint(c) == !isprint_l(c, LC_C_LOCALE));
            assert(!ispunct(c) == !ispunct_l(c, LC_C_LOCALE) && !isgraph(c) == !isgraph_l(c, LC_C_LOCALE));
            assert(!iscntrl(c) == !iscntrl_l(c, LC_C_LOCALE) && !isblank(c) == !isblank_l(c, LC_C_LOCALE));
            assert(tolower(c) == tolower_l(c, LC_C_LOCALE) && toupper(c) == toupper_l(c, LC_C_LOCALE));
        }
        assert(own_locale_writes(own));      /* and nobody else has noticed anything */
    }
    return seen;
}

/* ---- A Windows for the other half. A wchar_t has 32 bits here: each holds one 16-bit letter ------------------------------- */
typedef locale_t _locale_t;
struct _WIN32_FIND_DATAW;
#define A3P_ONE_PER_PLUGIN static
#define _CRT_INTERNAL_PRINTF_STANDARD_SNPRINTF_BEHAVIOR 2
#define _CRT_INTERNAL_LOCAL_PRINTF_OPTIONS 36ull      /* as MinGW's: tools/test_portable_windows.py compares the two */
#define _CRT_INTERNAL_LOCAL_SCANF_OPTIONS 2ull
static unsigned long last_error;
static int code_page = 1252, locales_made, locales_freed, no_locale, pieces, no_memory, lists_open;
static char last_mode[80], start[300] = "start";      /* the current folder, on E: */

static _locale_t _create_locale(int what, const char *name)
{
    assert(what == LC_ALL && !strcmp(name, "C"));
    if (no_locale) return NULL;
    __atomic_add_fetch(&locales_made, 1, __ATOMIC_RELAXED);
    sched_yield();
    return newlocale(LC_ALL_MASK, name, NULL);
}
static void _free_locale(_locale_t l) { __atomic_add_fetch(&locales_freed, 1, __ATOMIC_RELAXED); freelocale(l); }
/* Without a locale of its own (NULL) each of them takes the process's, as Windows' library does. */
static int __stdio_common_vsprintf(unsigned long long how, char *out, size_t size, const char *format, _locale_t l, va_list list)
{
    assert(how == 38);      /* without 2 no closing zero, and -1 when it is too long; without 32 a half always goes up: 2.5 is "3" */
    if (size == (size_t)-1) return vsprintf_l(out, l ? l : uselocale(NULL), format, list);
    return vsnprintf_l(out, size, l ? l : uselocale(NULL), format, list);
}
static int __stdio_common_vfprintf(unsigned long long how, FILE *f, const char *format, _locale_t l, va_list list) { assert(how == 36); return vfprintf_l(f, l, format, list); }
static int __stdio_common_vfscanf(unsigned long long how, FILE *f, const char *format, _locale_t l, va_list list) { assert(how == 2); return vfscanf_l(f, l, format, list); }
static int __stdio_common_vsscanf(unsigned long long how, const char *text, size_t size, const char *format, _locale_t l, va_list list)
{
    assert(how == 2 && size == (size_t)-1);
    return vsscanf_l(text, l, format, list);
}
static double _strtod_l(const char *text, char **end, _locale_t l) { return strtod_l(text, end, l); }
static float _strtof_l(const char *text, char **end, _locale_t l) { return strtof_l(text, end, l); }

static int MultiByteToWideChar(unsigned page, unsigned long how, const char *text, int bytes, wchar_t *out, int room)
{
    const unsigned char *s = (const unsigned char *)text;
    int i = 0, n = 0, utf8 = page == 65001 || code_page == 65001;
    assert(bytes > 0 && (how == 8) == (page == 65001) && (page == 65001 || page == 0));
    while (i < bytes) {
        unsigned c = s[i], more = 0, least = 0;
        if (utf8 && c >= 0x80) {
            int k, good;
            more = c >= 0xF0 && c < 0xF8 ? 3 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xC0 && c < 0xE0 ? 1 : 0;
            least = more == 3 ? 0x10000 : more == 2 ? 0x800 : 0x80;
            c &= more == 3 ? 7u : more == 2 ? 15u : 31u;
            for (k = 1, good = more > 0 && i + (int)more < bytes; good && k <= (int)more; ++k)
                { good = (s[i + k] & 0xC0) == 0x80; c = c << 6 | (s[i + k] & 63u); }
            if (!good || c < least || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) {
                if (how) { last_error = 1113; return 0; }
                c = 0xFFFD; more = 0;
            }
        } else if (code_page == 1251 && c >= 0xC0) c += 0x410 - 0xC0;
        else if (code_page == 932 && ((c > 0x80 && c < 0xA0) || (c >= 0xE0 && c < 0xFD)) && i + 1 < bytes)
            { c = 0x3000 + (c - 0x81) * 256 + s[i + 1]; more = 1; }      /* a letter of two bytes, the second may be a \ */
        i += 1 + (int)more;
        if (n + (c >= 0x10000) >= room) { last_error = 122; return 0; }
        if (c >= 0x10000) { out[n++] = (wchar_t)(0xD800 + ((c - 0x10000) >> 10)); c = 0xDC00 + ((c - 0x10000) & 1023); }
        out[n++] = (wchar_t)c;
    }
    return n;
}
static int WideCharToMultiByte(unsigned page, unsigned long how, const wchar_t *w, int n, char *out, int room, const char *other, int *used)
{
    int k = 0;
    unsigned c;
    assert(page == 65001 && how == 128 && n == -1 && !other && !used);
    do {
        c = (unsigned)*w++;
        if (c >= 0xD800 && c < 0xE000) {
            if (c >= 0xDC00 || *w < 0xDC00 || *w >= 0xE000) { last_error = 1113; return 0; }
            c = 0x10000 + ((c - 0xD800) << 10) + ((unsigned)*w++ - 0xDC00);
        }
        if (k + 4 > room) { last_error = 122; return 0; }
        if (c < 0x80) out[k++] = (char)c;
        else {
            int more = c >= 0x10000 ? 3 : c >= 0x800 ? 2 : 1;
            out[k++] = (char)((more == 3 ? 0xF0 : more == 2 ? 0xE0 : 0xC0) | c >> 6 * more);
            while (more--) out[k++] = (char)(0x80 | (c >> 6 * more & 63));
        }
    } while (c);
    return k;
}
/* The name on the Mac's disk. Windows finds no name with more than `most` letters, except behind \\?\ : there it takes the name
 * letter by letter, so only backslashes part the folders. */
static int on_disk(const wchar_t *w, char *out, int most)
{
    char name[4000], *p = name;
    int n = 0;
    while (w[n]) ++n;
    if (n > 3 && w[0] == '\\' && w[1] == '\\' && w[2] == '?' && w[3] == '\\') {
        const wchar_t *c;
        for (c = w; *c; ++c) assert(*c != '/');
        w += 4;
        if (w[0] == 'U' && w[1] == 'N' && w[2] == 'C' && w[3] == '\\') w += 2;      /* leaves "C\server": below as \\server */
        else assert(w[1] == ':' && w[2] == '\\');
    } else if (n > most) { last_error = 3; return 0; }
    if (!WideCharToMultiByte(65001, 128, w, -1, name, sizeof(name), NULL, NULL)) return 0;
    for (; *p; ++p) if (*p == '\\') *p = '/';
    if (name[1] == '/') snprintf(out, 5000, "%s/%s", folder, name + 2);                           /* \\server\share */
    else if (name[1] == ':') { name[1] = name[0]; snprintf(out, 5000, "%s/%s", folder, name + 1); }  /* E:\ */
    else if (n + (int)strlen(start) + 4 > most) { last_error = 3; return 0; }
    else snprintf(out, 5000, "%s/E/%s/%s", folder, start, name);
    return 1;
}
static unsigned long GetFullPathNameW(const wchar_t *w, unsigned long room, wchar_t *out, wchar_t **part)
{
    char before[320] = "";
    unsigned long n, i;
    assert(!part);
    if (w[1] != ':' && !((w[0] == '\\' || w[0] == '/') && (w[1] == '\\' || w[1] == '/'))) snprintf(before, sizeof(before), "E:\\%s\\", start);
    for (i = 0; w[i]; ++i) {}
    if (strlen(before) + i >= room) return strlen(before) + i + 1;
    for (n = 0; before[n]; ++n) out[n] = before[n];
    for (i = 0; w[i]; ++i) out[n++] = w[i];
    out[n] = 0;
    for (i = 0; i < n; ++i) if (out[i] == '/') out[i] = '\\';
    return n;
}
static unsigned long GetLastError(void) { return last_error; }
static FILE *_wfopen(const wchar_t *w, const wchar_t *how)
{
    char path[5000], mode[8] = "";
    int i, k = 0;
    assert(how[0] == 'r' || how[0] == 'w' || how[0] == 'a');      /* Windows ends the program */
    for (i = 0; how[i]; ++i) last_mode[i] = (char)how[i];
    last_mode[i] = 0;
    for (i = 0; last_mode[i] && last_mode[i] != ','; ++i) if (last_mode[i] != 't') mode[k++] = last_mode[i];
    if (!on_disk(w, path, 259)) { errno = ENOENT; return NULL; }
    return fopen(path, mode);
}
static int MoveFileExW(const wchar_t *from, const wchar_t *to, unsigned long how)
{
    char a[5000], b[5000];
    assert(how == 3);
    if (!on_disk(from, a, 259) || !on_disk(to, b, 259)) return 0;
    if (!rename(a, b)) return 1;
    last_error = errno == ENOENT ? 2 : 5;
    return 0;
}
static int _wremove(const wchar_t *w) { char p[5000]; return on_disk(w, p, 259) ? unlink(p) : (errno = ENOENT, -1); }
static int _wmkdir(const wchar_t *w) { char p[5000]; return on_disk(w, p, 247) ? mkdir(p, 0777) : (errno = ENOENT, -1); }
static int _wrmdir(const wchar_t *w) { char p[5000]; return on_disk(w, p, 259) ? rmdir(p) : (errno = ENOENT, -1); }
static int wstat(const wchar_t *w, struct stat *out) { char p[5000]; return on_disk(w, p, 259) ? stat(p, out) : (errno = ENOENT, -1); }
static int _waccess(const wchar_t *w, int mode)
{
    char p[5000];
    assert(!(mode & ~6));      /* Windows ends the program */
    return on_disk(w, p, 259) ? access(p, mode) : (errno = ENOENT, -1);
}
static void *FindFirstFileW(const wchar_t *w, struct _WIN32_FIND_DATAW *out);
static int FindNextFileW(void *list, struct _WIN32_FIND_DATAW *out);
static int FindClose(void *list) { --lists_open; return !closedir(list); }
static void *counted_malloc(size_t n)
{
    if (no_memory) { errno = ENOMEM; return NULL; }
    ++pieces;
    return malloc(n);
}
static void counted_free(void *p) { if (p) --pieces; free(p); }

#define malloc(n) counted_malloc(n)
#define free(p) counted_free(p)
#include "a380x_portable_win.h"
#undef malloc
#undef free

static int FindNextFileW(void *list, struct _WIN32_FIND_DATAW *out)
{
    A3PFound *f = (A3PFound *)out;
    struct dirent *e = readdir(list);
    if (e && !strcmp(e->d_name, "half")) { f->name[0] = 'x'; f->name[1] = 0xD83D; f->name[2] = 0; return 1; }      /* no such name on a Mac */
    if (e) { f->name[MultiByteToWideChar(65001, 8, e->d_name, (int)strlen(e->d_name), f->name, 259)] = 0; return 1; }
    last_error = 18;
    return 0;
}
static void *FindFirstFileW(const wchar_t *w, struct _WIN32_FIND_DATAW *out)
{
    wchar_t all[4000];
    char path[5000];
    DIR *d;
    int n = 0;
    if (w[0] == 'F') { last_error = 2; return (void *)(intptr_t)-1; }      /* an empty drive */
    while (w[n]) { all[n] = w[n]; ++n; }
    assert(w[n - 1] == '*' && (w[n - 2] == '\\' || w[n - 2] == '/') && w[n - 3] != '\\' && w[n - 3] != '/');
    all[n - 1] = 0;
    if (!on_disk(all, path, 258)) return (void *)(intptr_t)-1;
    d = opendir(path);
    if (!d) { last_error = errno == ENOTDIR ? 267 : 3; return (void *)(intptr_t)-1; }
    ++lists_open;
    FindNextFileW(d, out);
    return d;
}

/* ---- What the Windows half must do --------------------------------------------------------------------------------------- */
static void put(const char *path, const char *text)
{
    FILE *f = a3p_fopen(path, "wb");
    assert(f && fputs(text, f) >= 0 && !fclose(f));
}
static int holds(const char *path, const char *text)
{
    char all[100] = "";
    FILE *f = a3p_fopen(path, "rb");
    if (!f) return 0;
    all[fread(all, 1, sizeof(all) - 1, f)] = 0;
    fclose(f);
    return !strcmp(all, text);
}
static int really_there(const char *path)
{
    char all[2200];
    snprintf(all, sizeof(all), "%s/%s", folder, path);
    return !access(all, F_OK);
}
static int fails(int result, int reason) { int why = errno; errno = 0; return result == -1 && why == reason; }
static int no_file(const char *path, const char *mode, int reason)
{
    FILE *f = a3p_fopen(path, mode);
    int why = errno;
    errno = 0;
    return !f && why == reason;
}

static void windows_numbers(void)
{
    char text[64], *end;
    double d;
    float f;
    int n;
    FILE *file;
    setlocale(LC_ALL, "de_DE.UTF-8");
    assert(a3p_snprintf(text, sizeof(text), "%.3f %zu %lld %s", 2.345, (size_t)9, 1LL << 40, "\xC3\xBC") == 24 && !strcmp(text, "2.345 9 1099511627776 \xC3\xBC"));
    assert(a3p_snprintf(text, 4, "%.3f", 2.345) == 5 && !strcmp(text, "2.3") && a3p_snprintf(NULL, 0, "%.1f", 1.5) == 3);
    assert(a3p_sprintf(text, "%.10g", 0.1) == 3 && !strcmp(text, "0.1"));
    assert(a3p_sscanf("12.5 7 ab", "%lf %d %63s", &d, &n, text) == 3 && d == 12.5 && n == 7 && !strcmp(text, "ab"));
    assert(a3p_strtod("3.25e2,", &end) == 325 && *end == ',' && a3p_strtof("0.5", NULL) == 0.5f);
    assert(!strcmp(a3p_localeconv()->decimal_point, ".") && !*a3p_localeconv()->thousands_sep);
    file = a3p_fopen("E:/numbers.txt", "w+");
    assert(file && a3p_fprintf(file, "%.2f\n", 1.25) == 5);
    rewind(file);
    assert(a3p_fscanf(file, "%f", &f) == 1 && f == 1.25f && !fclose(file) && !a3p_remove("E:/numbers.txt"));
}
static int go;
static void *asks_for_the_locale(void *out)
{
    while (!__atomic_load_n(&go, __ATOMIC_ACQUIRE)) {}
    *(_locale_t *)out = a3p_c();
    return NULL;
}
static void one_locale_for_all(void)
{
    enum { THREADS = 8, ROUNDS = 200 };
    pthread_t thread[THREADS];
    _locale_t got[THREADS];
    int round, i;
    char text[16];
    for (round = 0; round < ROUNDS; ++round) {
        a3p_c_made = NULL; locales_made = locales_freed = go = 0;
        for (i = 0; i < THREADS; ++i) assert(!pthread_create(&thread[i], NULL, asks_for_the_locale, &got[i]));
        __atomic_store_n(&go, 1, __ATOMIC_RELEASE);
        for (i = 0; i < THREADS; ++i) assert(!pthread_join(thread[i], NULL));
        for (i = 0; i < THREADS; ++i) assert(got[i] && got[i] == a3p_c_made);
        assert(locales_made - locales_freed == 1);
        freelocale(got[0]);
    }
    a3p_c_made = NULL; no_locale = 1;      /* no memory for it: as without the header, and the next call tries again */
    setlocale(LC_ALL, "de_DE.UTF-8");
    assert(a3p_snprintf(text, sizeof(text), "%.1f", 1.5) == 3 && text[0] == '1' && text[2] == '5');
    no_locale = 0;
    assert(a3p_snprintf(text, sizeof(text), "%.1f", 1.5) == 3 && !strcmp(text, "1.5"));
}

static void windows_names(void)
{
    static const char *const good[] = {"r", "rb", "rt", "r+", "r+b", "rb+", "a", "ab", "a+", "rt, ccs=UTF-8", "w", "wb", "wt", "w+", "w+b", "wbx"};
    char path[600], letters[70];
    struct stat s;
    size_t i;
    /* X-Plane's form: UTF-8, slashes both ways */
    assert(!a3p_mkdir("E:/X-Plane 12") && !a3p_mkdir("E:\\X-Plane 12/Flüge", 0777) && fails(a3p_mkdir("E:/X-Plane 12/Flüge"), EEXIST));
    assert(!a3p_mkdir("E:\\X-Plane 12/Flüge/Настройки 航空 ✈️🛫"));
    put("E:\\X-Plane 12/Flüge/Настройки 航空 ✈️🛫/été.txt", "1\r\n2\n\n");
    assert(really_there("E/X-Plane 12/Flüge/Настройки 航空 ✈️🛫/été.txt") && holds("E:/X-Plane 12/Flüge/Настройки 航空 ✈️🛫/été.txt", "1\r\n2\n\n"));
    assert(!a3p_stat("E:/X-Plane 12/Flüge/Настройки 航空 ✈️🛫/été.txt", &s) && s.st_size == 6 && !a3p_stat("E:/X-Plane 12/Flüge", &s) && S_ISDIR(s.st_mode));
    assert(!a3p_access("E:/X-Plane 12/Flüge", 0) && !a3p_access("E:/X-Plane 12/Flüge/Настройки 航空 ✈️🛫/été.txt", 7));
    /* in the system's code page; and a pack's name in it behind a folder in UTF-8 */
    code_page = 1252;
    put("E:/X-Plane 12/Fl\xFCge/a.txt", "west");
    assert(holds("E:/X-Plane 12/Flüge/a.txt", "west"));
    assert(!a3p_mkdir("E:/X-Plane 12/Flüge/Fl\xFCge") && really_there("E/X-Plane 12/Flüge/Flüge"));
    code_page = 1251;
    put("E:/X-Plane 12/Flüge/\xCF\xEE\xEB\xB8\xF2.txt", "cyr");      /* a letter outside C0..FF as well */
    assert(!a3p_remove("E:/X-Plane 12/Flüge/\xCF\xEE\xEB\xB8\xF2.txt"));
    put("E:/X-Plane 12/Flüge/\xCF\xEE\xEB.txt", "cyr");
    assert(holds("E:/X-Plane 12/Flüge/Пол.txt", "cyr"));
    code_page = 932;                                                   /* the second byte of its letter is a backslash: no folder ends there */
    put("E:/X-Plane 12/Flüge/\x83\x5C.txt", "two");
    assert(holds("E:/X-Plane 12/Flüge/\xE3\x89\x9C.txt", "two") && !a3p_remove("E:/X-Plane 12/Flüge/\x83\x5C.txt"));
    code_page = 65001;                                                 /* Windows can use UTF-8 itself: broken letters are nobody's name */
    assert(no_file("E:/X-Plane 12/Fl\xFCge/a.txt", "rb", ENOENT) && no_file("E:/X-Plane 12/\xC0\xAF.txt", "rb", ENOENT));
    code_page = 1252;
    /* a new file takes the old one's place */
    put("E:/X-Plane 12/Flüge/neu.tmp", "new");
    assert(!a3p_rename("E:/X-Plane 12/Flüge/neu.tmp", "E:/X-Plane 12/Flüge/a.txt") && holds("E:/X-Plane 12/Flüge/a.txt", "new"));
    assert(!really_there("E/X-Plane 12/Flüge/neu.tmp"));
    assert(fails(a3p_rename("E:/X-Plane 12/Flüge/neu.tmp", "E:/X-Plane 12/Flüge/a.txt"), ENOENT) && holds("E:/X-Plane 12/Flüge/a.txt", "new"));
    assert(fails(a3p_rename("E:/X-Plane 12/Flüge/a.txt", "E:/X-Plane 12/Flüge/Настройки 航空 ✈️🛫"), EACCES));
    /* every mode arrives as it was written */
    for (i = 0; i < sizeof(good) / sizeof(good[0]); ++i) {
        FILE *f = a3p_fopen("E:/X-Plane 12/Flüge/modes.txt", i < 4 ? "a" : good[i]);
        if (i == sizeof(good) / sizeof(good[0]) - 1) assert(!f && errno == EEXIST);      /* "x": it is there already */
        else assert(f && !fclose(f));
        if (i < 4) { f = a3p_fopen("E:/X-Plane 12/Flüge/modes.txt", good[i]); assert(f && !fclose(f)); }
        assert(!strcmp(last_mode, good[i]));
    }
    memset(letters, 'b', sizeof(letters) - 1); letters[sizeof(letters) - 1] = 0;
    assert(no_file("E:/a.txt", "", EINVAL) && no_file("E:/a.txt", NULL, EINVAL) && no_file("E:/a.txt", letters, EINVAL));
    /* not there */
    assert(no_file("E:/X-Plane 12/Flüge/none.txt", "rb", ENOENT) && no_file("E:/none/none.txt", "wb", ENOENT) && no_file("", "rb", ENOENT) && no_file(NULL, "rb", ENOENT));
    assert(fails(a3p_remove("E:/none"), ENOENT) && fails(a3p_rmdir("E:/none"), ENOENT) && fails(a3p_stat("E:/none", &s), ENOENT));
    assert(fails(a3p_access("E:/none", 0), ENOENT) && fails(a3p_mkdir("E:/none/none"), ENOENT) && fails(a3p_rename("E:/none", NULL), ENOENT));
    assert(!a3p_opendir("E:/none") && errno == ENOENT && !a3p_opendir("") && !a3p_opendir("E:/X-Plane 12/Flüge/a.txt"));
    /* started in a folder of its own; a network drive */
    assert(!a3p_mkdir("E:/start") && !mkdir(strcat(strcpy(path, folder), "/server"), 0777) && !a3p_mkdir("\\\\server\\share") && !a3p_mkdir("//server/share/Flüge"));
    put("lokal.txt", "here"); put("//server/share/Flüge/a.txt", "far");
    assert(really_there("E/start/lokal.txt") && holds("\\\\server\\share\\Flüge\\a.txt", "far") && really_there("server/share/Flüge/a.txt"));
}

/* Folders inside each other until the name has far more letters than Windows takes as it is */
static void windows_long_names(const char *root, const char *disk)
{
    static const char *const step = "/Ein Ordner mit einem sehr langen Namen für Ф 航空";
    char path[2000], file[2100], other[2100], there[2200];
    struct stat s;
    A3PDir *d;
    struct a3p_dirent *e;
    int i, seen = 0;
    snprintf(path, sizeof(path), "%s/lang", root);
    assert(!a3p_mkdir(path));
    for (i = 0; i < 12; ++i) {
        strcat(path, step);
        assert(!a3p_mkdir(path));
        snprintf(file, sizeof(file), "%s/%d.txt", path, i);
        put(file, "deep");
        assert(holds(file, "deep") && !a3p_stat(file, &s) && s.st_size == 4 && !a3p_access(file, 4));
        snprintf(there, sizeof(there), "%s%s/%d.txt", disk, path + strlen(root), i);
        assert(really_there(there));
    }
    snprintf(other, sizeof(other), "%s/other.txt", path);
    put(other, "old");
    assert(!a3p_rename(file, other) && holds(other, "deep"));
    d = a3p_opendir(path);
    assert(d);
    while ((e = a3p_readdir(d)) != NULL) seen += !strcmp(e->d_name, "other.txt") ? 1 : e->d_name[0] == '.' ? 0 : 100;
    assert(seen == 1 && !a3p_closedir(d));
    no_memory = 1;
    assert(no_file(other, "rb", ENOMEM));      /* for so long a name */
    no_memory = 0;
    assert(!a3p_remove(other) && !a3p_rmdir(path) && fails(a3p_access(path, 0), ENOENT));
}
static void windows_edges(void)      /* one letter more each time, over both limits */
{
    char path[700], *too_long = malloc(200001);
    size_t n;
    int i;
    for (n = 240; n < 270; ++n) {
        snprintf(path, sizeof(path), "E:/start/");
        while (strlen(path) < n) strcat(path, strlen(path) % 100 == 60 ? "/" : "k");
        if (path[n - 1] == '/') continue;
        for (i = 10; path[i]; ++i) if (path[i] == '/') { path[i] = 0; (void)a3p_mkdir(path); path[i] = '/'; }
        put(path, "edge");
        assert(holds(path, "edge") && !a3p_remove(path) && !a3p_mkdir(path) && !a3p_rmdir(path));
    }
    memset(too_long, 'k', 200000); memcpy(too_long, "E:/", 3); too_long[200000] = 0;
    assert(no_file(too_long, "rb", ENAMETOOLONG));
    memcpy(too_long, "\\\\?\\E:\\", 7);                                  /* the long form given: taken as it is */
    for (n = 20; n < 300; n += 235) {
        too_long[n] = 0;
        put(too_long, "form");
        snprintf(path, sizeof(path), "E/%s", too_long + 7);
        assert(really_there(path) && !a3p_remove(too_long));
        too_long[n] = 'k';
    }
    free(too_long);
    strcpy(start, "start/"); memset(start + 6, 'k', 240); start[246] = 0;    /* short names in a long current folder */
    snprintf(path, sizeof(path), "E:/%s", start);
    assert(!a3p_mkdir(path) && !a3p_mkdir("Ein Ordner mit einem langen Namen"));
    put("Ein Ordner mit einem langen Namen/a.txt", "near");
    snprintf(path, sizeof(path), "E/%s/Ein Ordner mit einem langen Namen/a.txt", start);
    assert(really_there(path));
    strcpy(start, "start");
}
static void windows_lists(void)
{
    static const char *const names[] = {"Flüge", "Настройки", "航空.txt", "🛫", "plain.txt", "half"};
    char path[300];
    A3PDir *d;
    struct a3p_dirent *e;
    size_t i;
    int found, others, slash;
    assert(!a3p_mkdir("E:/liste"));
    for (i = 0; i < 6; ++i) { snprintf(path, sizeof(path), "E:/liste/%s", names[i]); put(path, "x"); }
    for (slash = 0; slash < 2; ++slash) {
        d = a3p_opendir(slash ? "E:\\liste/" : "E:/liste");
        assert(d);
        for (found = others = 0; (e = a3p_readdir(d)) != NULL;) {
            for (i = 0; i < 6 && strcmp(names[i], e->d_name); ++i) {}
            if (i < 6) found |= 1 << i; else others += strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
        }
        assert(found == 31 && !others && !a3p_readdir(d) && !a3p_closedir(d));      /* not "half", whose name nobody can say */
    }
    d = a3p_opendir("F:/");
    assert(d && !a3p_readdir(d) && !a3p_closedir(d));
}

int main(int argc, char **argv)
{
    char drive[1100];
    int seen;
    assert(argc > 1 && strlen(argv[1]) < sizeof(folder) - 100);
    strcpy(folder, argv[1]);
    seen = numbers();
    snprintf(drive, sizeof(drive), "%s/E", folder);
    assert(!mkdir(drive, 0777));
    one_locale_for_all();
    windows_numbers();
    windows_names();
    windows_long_names("E:", "E");
    windows_long_names("//server/share", "server/share");
    windows_long_names("E:/start", "E/start");
    windows_edges();
    windows_lists();
    assert(!pieces && !lists_open);
    printf("portable: numbers and letters in %d locales; on a small Windows names in UTF-8 and three code pages, long, broken and missing ones, "
           "every mode, lists, one locale for eight threads: passed\n", seen);
    return 0;
}
