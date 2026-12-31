/* SPDX-License-Identifier: GPL-3.0-or-later
 * The Windows half of a380x_situation_disk.h, on any computer (docs/SITUATIONS.md). Its dozen calls of Windows are stand-ins with
 * the manners of Windows: wide names, a text mode that would spoil a file, and a file that somebody has open for a moment is
 * neither replaced nor deleted. */
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wchar.h>

static int bad;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); ++bad; } } while (0)

typedef void *HANDLE, *HMODULE;
typedef const char *LPCSTR;
typedef unsigned long DWORD;
enum { CP_ACP = 0, CP_UTF8 = 65001, MB_ERR_INVALID_CHARS = 8, MAX_PATH = 260, MOVEFILE_REPLACE_EXISTING = 1, MOVEFILE_WRITE_THROUGH = 8,
       GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS = 4,
       ERROR_FILE_NOT_FOUND = 2, ERROR_ACCESS_DENIED = 5, ERROR_SHARING_VIOLATION = 32, ERROR_LOCK_VIOLATION = 33 };
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
typedef struct { wchar_t cFileName[MAX_PATH]; } WIN32_FIND_DATAW;
static struct { DWORD error, as; int open_for, slept; } win;   /* open_for: so many calls find the file in use, with the error `as` */

static int MultiByteToWideChar(int code, DWORD flags, const char *s, int n, wchar_t *out, int room)
{
    const unsigned char *p = (const unsigned char *)s;
    int k = 0;
    (void)flags; (void)n;
    for (;; ++k) {
        unsigned c = *p++;
        int more = c < 0x80 || code == CP_ACP ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : -1;
        if (more < 0 || k >= room) return 0;
        if (more) for (c &= more == 1 ? 0x1Fu : 0x0Fu; more; --more, ++p) { if ((*p & 0xC0) != 0x80) return 0; c = c << 6 | (*p & 0x3Fu); }
        out[k] = (wchar_t)c;
        if (!c) return k + 1;
    }
}
static int WideCharToMultiByte(int code, DWORD flags, const wchar_t *w, int n, char *out, int room, const char *none, int *used)
{
    int k = 0;
    (void)code; (void)flags; (void)n; (void)none; (void)used;
    for (;; ++w) {
        const unsigned c = (unsigned)*w;
        if (k + 3 >= room) return 0;
        if (c < 0x80) out[k++] = (char)c;
        else if (c < 0x800) { out[k++] = (char)(0xC0 | c >> 6); out[k++] = (char)(0x80 | (c & 0x3F)); }
        else { out[k++] = (char)(0xE0 | c >> 12); out[k++] = (char)(0x80 | (c >> 6 & 0x3F)); out[k++] = (char)(0x80 | (c & 0x3F)); }
        if (!c) return k;
    }
}
static const char *narrow(const wchar_t *w)
{
    static char text[2][3 * 1400];
    static int k;
    k = !k;
    CHECK(WideCharToMultiByte(CP_UTF8, 0, w, -1, text[k], sizeof text[k], NULL, NULL) > 1);
    return text[k];
}
static int done(int ok) { win.error = ok ? 0 : ERROR_FILE_NOT_FOUND; return ok; }
static int in_use(void) { if (win.open_for <= 0) return 0; --win.open_for; win.error = win.as; return 1; }
static DWORD GetLastError(void) { return win.error; }
static void Sleep(DWORD ms) { win.slept += (int)ms; }
static int DeleteFileW(const wchar_t *w) { return in_use() ? 0 : done(!unlink(narrow(w))); }
static int MoveFileExW(const wchar_t *from, const wchar_t *to, DWORD how)
{
    CHECK(how & MOVEFILE_REPLACE_EXISTING);
    return in_use() ? 0 : done(!rename(narrow(from), narrow(to)));
}
static int CreateDirectoryW(const wchar_t *w, void *rights) { (void)rights; return done(!mkdir(narrow(w), 0777)); }
static FILE *_wfopen(const wchar_t *w, const wchar_t *mode) { CHECK(mode[1] == L'b'); return fopen(narrow(w), mode[0] == L'w' ? "wb" : "rb"); }
static int _fileno(FILE *f) { return fileno(f); }
static int _commit(int file) { return fsync(file); }
static int FindNextFileW(HANDLE d, WIN32_FIND_DATAW *e)
{
    struct dirent *o = readdir((DIR *)d);
    return o && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, o->d_name, -1, e->cFileName, MAX_PATH) > 0;
}
static HANDLE FindFirstFileW(const wchar_t *w, WIN32_FIND_DATAW *e)
{
    char folder[3 * 1400];
    DIR *d;
    snprintf(folder, sizeof folder, "%s", narrow(w));
    CHECK(strlen(folder) > 2 && !strcmp(folder + strlen(folder) - 2, "/*"));
    folder[strlen(folder) - 2] = 0;
    if (!(d = opendir(folder))) return INVALID_HANDLE_VALUE;
    return FindNextFileW(d, e) ? (HANDLE)d : INVALID_HANDLE_VALUE;
}
static int FindClose(HANDLE d) { return !closedir((DIR *)d); }
static int GetModuleHandleExA(DWORD how, LPCSTR at, HMODULE *m) { CHECK(how == GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS); *m = (HMODULE)(uintptr_t)at; return at != NULL; }
static int FreeLibrary(HMODULE m) { return m != NULL; }

#ifndef _WIN32
#define _WIN32 1
#endif
#define SIT_WINDOWS_STAND_IN 1
#include "a380x_situation_disk.h"

static int put(const char *folder, const char *name, long long serial, size_t fill)
{
    char head[200], path[SIT_PATH_ROOM];
    unsigned char *p = (unsigned char *)malloc(fill + 1);
    SitBuf b = {0};
    size_t i;
    int ok;
    for (i = 0; i <= fill; ++i) p[i] = i % 3 ? '\n' : 0x1A;                   /* what a text mode would spoil or stop at */
    snprintf(head, sizeof head, "name=%s\nserial=%lld\nfrom=EGLL\nto=OMDB\nground=0\nalt_ft=33000\nstd=1\nsaved=1700000000\n", name, serial);
    sit_file_begin(&b, head, 1); sit_file_section(&b, "VALUES", 1, p, fill); sit_file_end(&b);
    ok = sit_path(folder, name, SIT_END, path) && sit_disk_write(path, b.p, b.n);
    free(p); free(b.p);
    return ok;
}
static long long serial_of(const char *folder, const char *name)              /* 0: the file cannot be used */
{
    char path[SIT_PATH_ROOM], text[SIT_HEAD_TEXT];
    SitSection o[SIT_MAX_SECTIONS];
    unsigned char *p;
    size_t n;
    int k;
    if (!sit_path(folder, name, SIT_END, path) || !(p = sit_disk_read(path, &n))) return 0;
    k = sit_file_parse(p, n, text, sizeof text, o);
    free(p);
    return k == 1 ? sit_text_int(text, "serial") : 0;
}
static int temporary(const char *folder, const char *name)
{
    char path[SIT_PATH_ROOM];
    struct stat st;
    snprintf(path, sizeof path, "%s/%s%s.tmp", folder, name, SIT_END);
    return !stat(path, &st);
}
int main(int argc, char **argv)
{
    static const char *const flight = "M\xC3\xBCnchen + zur\xC3\xBC" "ck";
    char folder[1200], name[SIT_NAME_ROOM];
    SitEntry *all;
    void *library;
    int i, k;
    if (argc < 2) { puts("test_part_situation_windows <empty folder>"); return 2; }
    snprintf(folder, sizeof folder, "%s/A380X situations \xC3\xA9", argv[1]);
    CHECK(sit_disk_list(folder, &all) == 0 && !all && !put(folder, "One", 1, 10) && !win.slept);     /* no folder: known at once */
    sit_mkdir(folder); sit_mkdir(folder);
    CHECK(put(folder, "One", 1, 100000) && serial_of(folder, "One") == 1 && put(folder, flight, 2, 10) && serial_of(folder, flight) == 2);
    CHECK(put(folder, "One", 3, 200) && serial_of(folder, "One") == 3 && !temporary(folder, "One") && !win.slept);      /* replaced */
    k = sit_disk_list(folder, &all); CHECK(k == 2);
    for (i = 0; i < k && strcmp(all[i].name, flight); ++i) ;
    CHECK(i < k); free(all);
    /* a virus scanner has the new file open for a moment, the search index the old one */
    win.open_for = 3; win.as = ERROR_SHARING_VIOLATION;
    CHECK(put(folder, "One", 4, 5000) && serial_of(folder, "One") == 4 && !temporary(folder, "One") && win.slept > 0 && win.slept <= 200);
    win.open_for = 3; win.as = ERROR_ACCESS_DENIED; win.slept = 0;
    CHECK(sit_note_leave(folder, flight, 7, 100.0) && win.slept > 0);
    win.open_for = 2; win.slept = 0;
    CHECK(sit_note_take(folder, 7, 101.0, name, sizeof name) && !strcmp(name, flight) && win.slept > 0);
    win.slept = 0;
    CHECK(!sit_note_take(folder, 7, 101.0, name, sizeof name) && sit_note_gone(folder) && !win.slept);   /* never twice; nothing to wait for */
    /* somebody keeps it: it comes to an end, the old file is whole, and later it works again */
    win.open_for = 1000; win.as = ERROR_SHARING_VIOLATION;
    CHECK(!put(folder, "One", 5, 5000) && win.slept <= 2000 && serial_of(folder, "One") == 4);
    win.open_for = 0;
    CHECK(put(folder, "One", 6, 5000) && serial_of(folder, "One") == 6 && !temporary(folder, "One") && sit_exists(folder, "One"));
    library = sit_library_hold(); CHECK(library); sit_library_let_go(library);
    printf("situation files on Windows: names, binary, replaced, held by a virus scanner: %s\n", bad ? "FAILED" : "passed");
    return bad != 0;
}
