/* SPDX-License-Identifier: GPL-3.0-or-later
 * The Windows half of a380x_portable.h (docs/PORTABLE_FILES_AND_NUMBERS.md): the C library's functions for numbers with the
 * "C" locale, those for files with names in UTF-8. It calls only what its includer has declared, so test_part_portable.c runs
 * it on a Mac against a Windows of its own.
 */
#ifndef A380X_PORTABLE_WIN_H
#define A380X_PORTABLE_WIN_H

#define A3P_OWN static __attribute__((unused))
#ifdef __clang__
#define A3P_PRINTS(text, first) __attribute__((unused, format(printf, text, first)))
#define A3P_SCANS(text, first) __attribute__((unused, format(scanf, text, first)))
#else   /* gcc's "printf" is the one of old Windows, without %zu and %lld */
#define A3P_PRINTS(text, first) __attribute__((unused, format(gnu_printf, text, first)))
#define A3P_SCANS(text, first) __attribute__((unused, format(gnu_scanf, text, first)))
#endif

/* ---- Numbers ------------------------------------------------------------------------------------------------------------- */

/* The "C" locale: made by the first call, one for the whole plugin. Without memory for it NULL, which the library takes as
 * the process's own locale: then everything is as it was without this file. */
A3P_ONE_PER_PLUGIN _locale_t a3p_c_made = NULL;
A3P_OWN _locale_t a3p_c(void)
{
    _locale_t made = __atomic_load_n(&a3p_c_made, __ATOMIC_ACQUIRE), mine;
    if (made) return made;
    mine = _create_locale(LC_ALL, "C");
    if (!mine || __atomic_compare_exchange_n(&a3p_c_made, &made, mine, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return mine;
    _free_locale(mine);      /* another thread was first */
    return made;
}

/* The options that MinGW's own functions give to the library. With them a half goes to the even digit, as on the Mac: "%.0f" of
 * 2.5 is 2, without them Windows writes 3. For a text also the closing zero and the full length when it is too long, which is
 * what _snprintf_l and its like do not give. */
#define A3P_TO_FILE _CRT_INTERNAL_LOCAL_PRINTF_OPTIONS
#define A3P_TO_TEXT (_CRT_INTERNAL_LOCAL_PRINTF_OPTIONS | _CRT_INTERNAL_PRINTF_STANDARD_SNPRINTF_BEHAVIOR)
#define A3P_TO_READ _CRT_INTERNAL_LOCAL_SCANF_OPTIONS
#define A3P_WITH_LIST(call) va_list list; int n; va_start(list, format); n = (call); va_end(list); return n
A3P_OWN A3P_PRINTS(3, 0) int a3p_vsnprintf(char *out, size_t size, const char *format, va_list list)
{
    return __stdio_common_vsprintf(A3P_TO_TEXT, out, size, format, a3p_c(), list);
}
static A3P_PRINTS(3, 4) int a3p_snprintf(char *out, size_t size, const char *format, ...)
{
    A3P_WITH_LIST(__stdio_common_vsprintf(A3P_TO_TEXT, out, size, format, a3p_c(), list));
}
A3P_OWN A3P_PRINTS(2, 0) int a3p_vsprintf(char *out, const char *format, va_list list)
{
    return __stdio_common_vsprintf(A3P_TO_TEXT, out, (size_t)-1, format, a3p_c(), list);
}
static A3P_PRINTS(2, 3) int a3p_sprintf(char *out, const char *format, ...)
{
    A3P_WITH_LIST(__stdio_common_vsprintf(A3P_TO_TEXT, out, (size_t)-1, format, a3p_c(), list));
}
A3P_OWN A3P_PRINTS(2, 0) int a3p_vfprintf(FILE *file, const char *format, va_list list)
{
    return __stdio_common_vfprintf(A3P_TO_FILE, file, format, a3p_c(), list);
}
static A3P_PRINTS(2, 3) int a3p_fprintf(FILE *file, const char *format, ...)
{
    A3P_WITH_LIST(__stdio_common_vfprintf(A3P_TO_FILE, file, format, a3p_c(), list));
}
static A3P_PRINTS(1, 2) int a3p_printf(const char *format, ...)
{
    A3P_WITH_LIST(__stdio_common_vfprintf(A3P_TO_FILE, stdout, format, a3p_c(), list));
}
A3P_OWN A3P_SCANS(2, 0) int a3p_vsscanf(const char *text, const char *format, va_list list)
{
    return __stdio_common_vsscanf(A3P_TO_READ, text, (size_t)-1, format, a3p_c(), list);
}
static A3P_SCANS(2, 3) int a3p_sscanf(const char *text, const char *format, ...)
{
    A3P_WITH_LIST(__stdio_common_vsscanf(A3P_TO_READ, text, (size_t)-1, format, a3p_c(), list));
}
static A3P_SCANS(2, 3) int a3p_fscanf(FILE *file, const char *format, ...)
{
    A3P_WITH_LIST(__stdio_common_vfscanf(A3P_TO_READ, file, format, a3p_c(), list));
}
A3P_OWN double a3p_strtod(const char *text, char **end) { return _strtod_l(text, end, a3p_c()); }
A3P_OWN float a3p_strtof(const char *text, char **end) { return _strtof_l(text, end, a3p_c()); }
A3P_OWN struct lconv *a3p_localeconv(void)
{
    static char point[] = ".", none[] = "";
    static struct lconv c = {.decimal_point = point, .thousands_sep = none, .grouping = none, .int_curr_symbol = none,
        .currency_symbol = none, .mon_decimal_point = none, .mon_thousands_sep = none, .mon_grouping = none, .positive_sign = none,
        .negative_sign = none, .int_frac_digits = 127, .frac_digits = 127, .p_cs_precedes = 127, .p_sep_by_space = 127,
        .n_cs_precedes = 127, .n_sep_by_space = 127, .p_sign_posn = 127, .n_sign_posn = 127};
    return &c;
}

/* ---- File names ---------------------------------------------------------------------------------------------------------- */

/* A path as Windows wants it. Nearly all fit into the room here; a longer one is in memory of its own. */
typedef struct { wchar_t *made, room[600]; } A3PPath;
enum { A3P_PATH_SPARE = 2,      /* for the \* that opendir puts behind the name */
       A3P_PATH_PLAIN = 248 };  /* from here on a folder needs the \\?\ form, a file from 260 */

/* X-Plane gives UTF-8. What is none comes from a file or a program that writes the system's code page: a pack's name from
 * scenery_packs.ini behind X-Plane's folder, so each part between two / is looked at. Not at a backslash: that is the second
 * half of some Japanese and Chinese letters. A path never has more letters than bytes, so `out` is as long as `path`. */
A3P_OWN int a3p_wide(const char *path, int bytes, wchar_t *out)
{
    int n = MultiByteToWideChar(65001 /* UTF-8 */, 8 /* no broken letters */, path, bytes, out, bytes), from, to, k;
    if (n > 0) return n;
    for (n = 0, from = 0; from < bytes; from = to) {
        for (to = from + 1; to < bytes && path[to] != '/'; ++to) {}
        k = MultiByteToWideChar(65001, 8, path + from, to - from, out + n, bytes - n);
        if (k <= 0) k = MultiByteToWideChar(0 /* the system's code page */, 0, path + from, to - from, out + n, bytes - n);
        if (k <= 0) return 0;
        n += k;
    }
    return n;
}
A3P_OWN void a3p_path_end(A3PPath *p) { free(p->made); }
/* NULL: errno says why. Always to be followed by a3p_path_end. */
A3P_OWN wchar_t *a3p_path(A3PPath *p, const char *path)
{
    size_t bytes = path ? strlen(path) : 0;
    wchar_t *w = p->room, *more;
    unsigned long full;
    int n;
    p->made = NULL;
    if (!bytes || bytes > 98301) { errno = bytes ? ENAMETOOLONG : ENOENT; return NULL; }      /* 32767 letters is the longest path */
    if (bytes + 1 + A3P_PATH_SPARE > sizeof(p->room) / sizeof(p->room[0])
        && !(w = p->made = (wchar_t *)malloc((bytes + 1 + A3P_PATH_SPARE) * sizeof(*w)))) return NULL;
    if (!(n = a3p_wide(path, (int)bytes, w))) { errno = ENOENT; return NULL; }
    w[n] = 0;
    if (w[0] == '\\' && w[1] == '\\' && (w[2] == '?' || w[2] == '.')) return w;               /* already in the long form */
    if (n < A3P_PATH_PLAIN && (w[1] == ':' || w[0] == '\\' || w[0] == '/')) return w;
    /* A long path (or one that starts in the current folder, which may be long): whole, with backslashes, behind \\?\ */
    full = GetFullPathNameW(w, 0, NULL, NULL);
    if (full < A3P_PATH_PLAIN || !(more = (wchar_t *)malloc((full + 8 + A3P_PATH_SPARE) * sizeof(*w)))) return w;
    n = (int)GetFullPathNameW(w, full, more + 8, NULL);
    if (n <= 0 || (unsigned long)n >= full) { free(more); return w; }
    free(p->made);
    p->made = more;
    if (more[8] == '\\' && more[9] == '\\') { memcpy(more + 2, L"\\\\?\\UNC", 7 * sizeof(*w)); return more + 2; }  /* \\server\share */
    memcpy(more + 4, L"\\\\?\\", 4 * sizeof(*w));
    return more + 4;
}
/* For the functions that Windows itself answers: -1 with the C library's reason. */
A3P_OWN int a3p_failed(void)
{
    switch (GetLastError()) {
    case 2: case 3: case 15: case 53: case 67: case 123: case 161: errno = ENOENT; break;
    case 8: case 14: errno = ENOMEM; break;
    case 39: case 112: errno = ENOSPC; break;
    case 80: case 183: errno = EEXIST; break;
    case 145: errno = ENOTEMPTY; break;
    case 206: errno = ENAMETOOLONG; break;
    case 267: errno = ENOTDIR; break;
    default: errno = EACCES; break;      /* read only, open in another program, no rights */
    }
    return -1;
}

A3P_OWN FILE *a3p_fopen(const char *path, const char *mode)
{
    A3PPath p;
    wchar_t how[64], *w = a3p_path(&p, path);      /* letters as they are: "rb", "wt", "rt, ccs=UTF-8" */
    FILE *file = NULL;
    size_t i = 0;
    while (mode && mode[i] && i < 63) { how[i] = (unsigned char)mode[i]; ++i; }
    how[i] = 0;
    if (w && (!i || mode[i])) errno = EINVAL;
    else if (w) file = _wfopen(w, how);
    a3p_path_end(&p);
    return file;
}
/* As on the Mac: a file that has the new name already is replaced, in one step. */
A3P_OWN int a3p_rename(const char *from, const char *to)
{
    A3PPath a, b;
    wchar_t *x = a3p_path(&a, from), *y = a3p_path(&b, to);
    int bad = !x || !y ? -1 : MoveFileExW(x, y, 1 /* replace */ | 2 /* also to another drive */) ? 0 : a3p_failed();
    a3p_path_end(&a);
    a3p_path_end(&b);
    return bad;
}
#define A3P_WITH_PATH(call) A3PPath p; wchar_t *w = a3p_path(&p, path); int bad = w ? (call) : -1; a3p_path_end(&p); return bad
A3P_OWN int a3p_remove(const char *path) { A3P_WITH_PATH(_wremove(w)); }
A3P_OWN int a3p_mkdir(const char *path, ...) { A3P_WITH_PATH(_wmkdir(w)); }     /* the Mac's has the rights behind it */
A3P_OWN int a3p_rmdir(const char *path) { A3P_WITH_PATH(_wrmdir(w)); }
A3P_OWN int a3p_stat(const char *path, struct stat *out) { A3P_WITH_PATH(wstat(w, out)); }
A3P_OWN int a3p_access(const char *path, int mode) { A3P_WITH_PATH(_waccess(w, mode & 6)); }   /* asked for "can be run", it ends the program */

/* ---- Folders ------------------------------------------------------------------------------------------------------------- */

/* What FindFirstFileW fills in (WIN32_FIND_DATAW), and an entry with its name in UTF-8: 255 letters are 765 bytes at most. */
typedef struct { unsigned long attributes, times[6], size[2], reserved[2]; wchar_t name[260], short_name[14]; } A3PFound;
struct a3p_dirent { char d_name[766]; };
typedef struct { void *find; int waiting; A3PFound found; struct a3p_dirent entry; } A3PDir;

A3P_OWN A3PDir *a3p_opendir(const char *path)
{
    A3PPath p;
    wchar_t *w = a3p_path(&p, path);
    size_t n = 0;
    A3PDir *dir = w ? (A3PDir *)malloc(sizeof(*dir)) : NULL;
    if (dir) {
        while (w[n]) ++n;
        if (w[n - 1] != '\\' && w[n - 1] != '/') w[n++] = '\\';
        w[n++] = '*';
        w[n] = 0;
        dir->find = FindFirstFileW(w, (struct _WIN32_FIND_DATAW *)&dir->found);
        dir->waiting = dir->find != (void *)(intptr_t)-1;
        if (!dir->waiting && GetLastError() != 2) { (void)a3p_failed(); free(dir); dir = NULL; }   /* 2: an empty drive */
    }
    a3p_path_end(&p);
    return dir;
}
A3P_OWN struct a3p_dirent *a3p_readdir(A3PDir *dir)
{
    while (dir->waiting || (dir->find != (void *)(intptr_t)-1 && FindNextFileW(dir->find, (struct _WIN32_FIND_DATAW *)&dir->found))) {
        dir->waiting = 0;      /* half a letter in the name: no UTF-8 can say it, the next one */
        if (WideCharToMultiByte(65001, 128 /* no broken letters */, dir->found.name, -1, dir->entry.d_name,
                                (int)sizeof(dir->entry.d_name), NULL, NULL) > 0) return &dir->entry;
    }
    return NULL;
}
A3P_OWN int a3p_closedir(A3PDir *dir)
{
    if (dir->find != (void *)(intptr_t)-1) FindClose(dir->find);
    free(dir);
    return 0;
}
#endif
