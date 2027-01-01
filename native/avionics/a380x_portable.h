/* SPDX-License-Identifier: GPL-3.0-or-later
 * Numbers in texts always with a point, files in folders of any name. The compiler puts this in front of every C file of the
 * plugins (-include in the build scripts), so no source file names it: the usual functions simply are safe ones.
 *   - All plugins share one process, and with it one locale: an add-on that sets the pilot's German or French one makes
 *     snprintf write 2,345 and strtod stop at the point. Here numbers always follow the "C" locale. The process's own is left
 *     alone, so no other add-on and no other thread notices.
 *   - On Windows the usual file functions take names in the system's code page, X-Plane gives UTF-8: a folder named "Flüge"
 *     is not found. Here they take UTF-8 (a380x_portable_win.h).
 * What it covers, what not, and how it is checked: docs/PORTABLE_FILES_AND_NUMBERS.md, tools/check_portable.py.
 */
#ifndef A380X_PORTABLE_H
#define A380X_PORTABLE_H
#if !defined(__cplusplus) && !defined(__OBJC__)      /* the display helpers are programs of their own: nobody sets their locale */

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1     /* newlocale, strtod_l, M_PI with -std=c11: before the first header of the library */
#endif

#ifdef _WIN32
/* The library's functions for files are declared under other names, so that ours have the usual ones. Real functions, not
 * macros: "remove", "access" or "stat" are good names for other things too (a380x_ff.remove), and a pointer to one works. */
#define fopen a3p_crt_fopen
#define rename a3p_crt_rename
#define remove a3p_crt_remove
#define unlink a3p_crt_unlink
#define _unlink a3p_crt__unlink
#define mkdir a3p_crt_mkdir
#define _mkdir a3p_crt__mkdir
#define rmdir a3p_crt_rmdir
#define _rmdir a3p_crt__rmdir
#define access a3p_crt_access
#define _access a3p_crt__access
#define opendir a3p_crt_opendir
#define readdir a3p_crt_readdir
#define closedir a3p_crt_closedir
#define dirent a3p_crt_dirent
#define DIR a3p_crt_DIR
#endif
#include <ctype.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#define NO_OLDNAMES      /* io.h would declare read, write, open, tell, eof and more: they stay free for a source's own functions */
#include <direct.h>
#include <dirent.h>
#include <io.h>
#undef NO_OLDNAMES
#include <sys/stat.h>
#undef fopen
#undef rename
#undef remove
#undef unlink
#undef _unlink
#undef mkdir
#undef _mkdir
#undef rmdir
#undef _rmdir
#undef access
#undef _access
#undef opendir
#undef readdir
#undef closedir
#undef dirent
#undef DIR
/* The few functions of Windows itself. <windows.h> stays out: it is slow, and it takes names like near, far and small. */
struct _WIN32_FIND_DATAW;
#define A3P_KERNEL __declspec(dllimport)
A3P_KERNEL int __stdcall MultiByteToWideChar(unsigned, unsigned long, const char *, int, wchar_t *, int);
A3P_KERNEL int __stdcall WideCharToMultiByte(unsigned, unsigned long, const wchar_t *, int, char *, int, const char *, int *);
A3P_KERNEL unsigned long __stdcall GetFullPathNameW(const wchar_t *, unsigned long, wchar_t *, wchar_t **);
A3P_KERNEL int __stdcall MoveFileExW(const wchar_t *, const wchar_t *, unsigned long);
A3P_KERNEL void *__stdcall FindFirstFileW(const wchar_t *, struct _WIN32_FIND_DATAW *);
A3P_KERNEL int __stdcall FindNextFileW(void *, struct _WIN32_FIND_DATAW *);
A3P_KERNEL int __stdcall FindClose(void *);
A3P_KERNEL unsigned long __stdcall GetLastError(void);
#define A3P_ONE_PER_PLUGIN __declspec(selectany)
#include "a380x_portable_win.h"
_Static_assert(sizeof(A3PFound) == 592, "this is what FindFirstFileW fills in");

A3P_OWN FILE *fopen(const char *path, const char *mode) { return a3p_fopen(path, mode); }
A3P_OWN int rename(const char *from, const char *to) { return a3p_rename(from, to); }
A3P_OWN int remove(const char *path) { return a3p_remove(path); }
A3P_OWN int unlink(const char *path) { return a3p_remove(path); }
A3P_OWN int _unlink(const char *path) { return a3p_remove(path); }
A3P_OWN int mkdir(const char *path, ...) { return a3p_mkdir(path); }
A3P_OWN int _mkdir(const char *path) { return a3p_mkdir(path); }
A3P_OWN int rmdir(const char *path) { return a3p_rmdir(path); }
A3P_OWN int _rmdir(const char *path) { return a3p_rmdir(path); }
A3P_OWN int access(const char *path, int mode) { return a3p_access(path, mode); }
A3P_OWN int _access(const char *path, int mode) { return a3p_access(path, mode); }
#define stat(path, out) a3p_stat((path), (out))      /* "struct stat" keeps its name */
#define dirent a3p_dirent
typedef A3PDir DIR;
A3P_OWN DIR *opendir(const char *path) { return a3p_opendir(path); }
A3P_OWN struct dirent *readdir(DIR *dir) { return a3p_readdir(dir); }
A3P_OWN int closedir(DIR *dir) { return a3p_closedir(dir); }
#endif

/* Numbers. Macros here: the library's headers insist on declaring snprintf themselves. The same names on both systems. */
#undef snprintf
#undef vsnprintf
#undef sprintf
#undef vsprintf
#undef fprintf
#undef vfprintf
#undef printf
#undef sscanf
#undef vsscanf
#undef fscanf
#undef strtod
#undef strtof
#undef atof
#undef localeconv
#if defined(_WIN32)
#define snprintf(...) a3p_snprintf(__VA_ARGS__)
#define vsnprintf(out, size, format, list) a3p_vsnprintf((out), (size), (format), (list))
#define sprintf(...) a3p_sprintf(__VA_ARGS__)
#define vsprintf(out, format, list) a3p_vsprintf((out), (format), (list))
#define fprintf(...) a3p_fprintf(__VA_ARGS__)
#define vfprintf(file, format, list) a3p_vfprintf((file), (format), (list))
#define printf(...) a3p_printf(__VA_ARGS__)
#define sscanf(...) a3p_sscanf(__VA_ARGS__)
#define vsscanf(text, format, list) a3p_vsscanf((text), (format), (list))
#define fscanf(...) a3p_fscanf(__VA_ARGS__)
#define strtod(text, end) a3p_strtod((text), (end))
#define strtof(text, end) a3p_strtof((text), (end))
#define atof(text) a3p_strtod((text), NULL)
#define localeconv() a3p_localeconv()
#elif defined(__APPLE__)
#include <xlocale.h>
#define snprintf(out, size, ...) snprintf_l((out), (size), LC_C_LOCALE, __VA_ARGS__)
#define vsnprintf(out, size, format, list) vsnprintf_l((out), (size), LC_C_LOCALE, (format), (list))
#define sprintf(out, ...) sprintf_l((out), LC_C_LOCALE, __VA_ARGS__)
#define vsprintf(out, format, list) vsprintf_l((out), LC_C_LOCALE, (format), (list))
#define fprintf(file, ...) fprintf_l((file), LC_C_LOCALE, __VA_ARGS__)
#define vfprintf(file, format, list) vfprintf_l((file), LC_C_LOCALE, (format), (list))
#define printf(...) printf_l(LC_C_LOCALE, __VA_ARGS__)
#define sscanf(text, ...) sscanf_l((text), LC_C_LOCALE, __VA_ARGS__)
#define vsscanf(text, format, list) vsscanf_l((text), LC_C_LOCALE, (format), (list))
#define fscanf(file, ...) fscanf_l((file), LC_C_LOCALE, __VA_ARGS__)
#define strtod(text, end) strtod_l((text), (end), LC_C_LOCALE)
#define strtof(text, end) strtof_l((text), (end), LC_C_LOCALE)
#define atof(text) strtod_l((text), NULL, LC_C_LOCALE)
#define localeconv() localeconv_l(LC_C_LOCALE)
#elif defined(__linux__)
/* glibc has strtod_l, but no snprintf_l: this thread has the "C" locale for the one call. Other threads do not notice. */
#include <stdarg.h>
static inline locale_t a3p_c_locale(void)
{
    static locale_t shared;
    locale_t c = __atomic_load_n(&shared, __ATOMIC_ACQUIRE), mine;
    if (c) return c;
    mine = newlocale(LC_ALL_MASK, "C", (locale_t)0);
    if (!mine) return LC_GLOBAL_LOCALE;                                  /* no memory: as without this header */
    if (__atomic_compare_exchange_n(&shared, &c, mine, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return mine;
    freelocale(mine);                                                    /* another thread was first */
    return c;
}
#define A3P_IN_C(type, call) locale_t was = uselocale(a3p_c_locale()); type result = call; uselocale(was)
#define A3P_LIKE(kind, format, first) __attribute__((format(kind, format, first), unused))
A3P_LIKE(printf, 3, 0) static inline int a3p_vsnprintf(char *out, size_t size, const char *format, va_list list)
{ A3P_IN_C(int, vsnprintf(out, size, format, list)); return result; }
A3P_LIKE(printf, 3, 4) static inline int a3p_snprintf(char *out, size_t size, const char *format, ...)
{ va_list list; va_start(list, format); A3P_IN_C(int, vsnprintf(out, size, format, list)); va_end(list); return result; }
A3P_LIKE(printf, 2, 0) static inline int a3p_vsprintf(char *out, const char *format, va_list list)
{ A3P_IN_C(int, vsprintf(out, format, list)); return result; }
A3P_LIKE(printf, 2, 3) static inline int a3p_sprintf(char *out, const char *format, ...)
{ va_list list; va_start(list, format); A3P_IN_C(int, vsprintf(out, format, list)); va_end(list); return result; }
A3P_LIKE(printf, 2, 0) static inline int a3p_vfprintf(FILE *file, const char *format, va_list list)
{ A3P_IN_C(int, vfprintf(file, format, list)); return result; }
A3P_LIKE(printf, 2, 3) static inline int a3p_fprintf(FILE *file, const char *format, ...)
{ va_list list; va_start(list, format); A3P_IN_C(int, vfprintf(file, format, list)); va_end(list); return result; }
A3P_LIKE(printf, 1, 2) static inline int a3p_printf(const char *format, ...)
{ va_list list; va_start(list, format); A3P_IN_C(int, vfprintf(stdout, format, list)); va_end(list); return result; }
A3P_LIKE(scanf, 2, 0) static inline int a3p_vsscanf(const char *text, const char *format, va_list list)
{ A3P_IN_C(int, vsscanf(text, format, list)); return result; }
A3P_LIKE(scanf, 2, 3) static inline int a3p_sscanf(const char *text, const char *format, ...)
{ va_list list; va_start(list, format); A3P_IN_C(int, vsscanf(text, format, list)); va_end(list); return result; }
A3P_LIKE(scanf, 2, 3) static inline int a3p_fscanf(FILE *file, const char *format, ...)
{ va_list list; va_start(list, format); A3P_IN_C(int, vfscanf(file, format, list)); va_end(list); return result; }
__attribute__((unused)) static inline struct lconv *a3p_localeconv(void)
{ A3P_IN_C(struct lconv *, localeconv()); return result; }
#define snprintf(...) a3p_snprintf(__VA_ARGS__)
#define vsnprintf(out, size, format, list) a3p_vsnprintf((out), (size), (format), (list))
#define sprintf(...) a3p_sprintf(__VA_ARGS__)
#define vsprintf(out, format, list) a3p_vsprintf((out), (format), (list))
#define fprintf(...) a3p_fprintf(__VA_ARGS__)
#define vfprintf(file, format, list) a3p_vfprintf((file), (format), (list))
#define printf(...) a3p_printf(__VA_ARGS__)
#define sscanf(...) a3p_sscanf(__VA_ARGS__)
#define vsscanf(text, format, list) a3p_vsscanf((text), (format), (list))
#define fscanf(...) a3p_fscanf(__VA_ARGS__)
#define strtod(text, end) strtod_l((text), (end), a3p_c_locale())
#define strtof(text, end) strtof_l((text), (end), a3p_c_locale())
#define atof(text) strtod_l((text), NULL, a3p_c_locale())
#define localeconv() a3p_localeconv()
#endif

/* Letters: with a foreign locale isspace takes the second byte of an "à" for a space, and toupper changes others. */
#undef isdigit
#undef islower
#undef isupper
#undef isalpha
#undef isalnum
#undef isxdigit
#undef isspace
#undef isprint
#undef ispunct
#undef isgraph
#undef iscntrl
#undef isblank
#undef tolower
#undef toupper
static inline int a3p_isdigit(int c) { return (unsigned)c - '0' < 10; }
static inline int a3p_islower(int c) { return (unsigned)c - 'a' < 26; }
static inline int a3p_isupper(int c) { return (unsigned)c - 'A' < 26; }
static inline int a3p_isalpha(int c) { return ((unsigned)c | 32) - 'a' < 26; }
static inline int a3p_isalnum(int c) { return a3p_isalpha(c) || a3p_isdigit(c); }
static inline int a3p_isxdigit(int c) { return a3p_isdigit(c) || ((unsigned)c | 32) - 'a' < 6; }
static inline int a3p_isspace(int c) { return c == ' ' || (unsigned)c - '\t' < 5; }
static inline int a3p_isprint(int c) { return (unsigned)c - ' ' < 95; }
static inline int a3p_isgraph(int c) { return (unsigned)c - '!' < 94; }
static inline int a3p_ispunct(int c) { return a3p_isgraph(c) && !a3p_isalnum(c); }
static inline int a3p_iscntrl(int c) { return (unsigned)c < ' ' || c == 127; }
static inline int a3p_isblank(int c) { return c == ' ' || c == '\t'; }
static inline int a3p_tolower(int c) { return a3p_isupper(c) ? c + 32 : c; }
static inline int a3p_toupper(int c) { return a3p_islower(c) ? c - 32 : c; }
#define isdigit(c) a3p_isdigit(c)
#define islower(c) a3p_islower(c)
#define isupper(c) a3p_isupper(c)
#define isalpha(c) a3p_isalpha(c)
#define isalnum(c) a3p_isalnum(c)
#define isxdigit(c) a3p_isxdigit(c)
#define isspace(c) a3p_isspace(c)
#define isprint(c) a3p_isprint(c)
#define ispunct(c) a3p_ispunct(c)
#define isgraph(c) a3p_isgraph(c)
#define iscntrl(c) a3p_iscntrl(c)
#define isblank(c) a3p_isblank(c)
#define tolower(c) a3p_tolower(c)
#define toupper(c) a3p_toupper(c)

#endif
#endif
