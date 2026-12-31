/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_situation_disk.h: the situation files on the disk, for macOS and Windows. No X-Plane in here; the worker thread and
 * the main thread both use it, never at the same time. A file is written beside the old one, brought to the disk and only then
 * put in its place: a full disk, a folder that cannot be written or a crash leave the old file whole. */
#ifndef A380X_SITUATION_DISK_H
#define A380X_SITUATION_DISK_H
#include <errno.h>
#include "a380x_situation_file.h"
#if defined(SIT_WINDOWS_STAND_IN)     /* test_part_situation_windows.c brings these calls of Windows itself */
#elif defined(_WIN32)
#include <windows.h>
#include <io.h>
#else
#include <dirent.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
enum { SIT_PATH_ROOM = 1400, SIT_SCAN_MAX = 5000 };

#if defined(_WIN32)
/* X-Plane's paths are UTF-8; one in the computer's own letters is taken as well. */
static int sit_wide(const char *path, wchar_t *out)
{
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, out, SIT_PATH_ROOM) > 0 ||
           MultiByteToWideChar(CP_ACP, 0, path, -1, out, SIT_PATH_ROOM) > 0;
}
static FILE *sit_fopen(const char *path, int write) { wchar_t w[SIT_PATH_ROOM]; return sit_wide(path, w) ? _wfopen(w, write ? L"wb" : L"rb") : NULL; }
/* A virus scanner or the search index opens a file for a moment right after it was written: such a refusal is waited for, up to a second. */
static int sit_once_more(int *tries)
{
    const DWORD e = GetLastError();
    if (++*tries > 20 || (e != ERROR_SHARING_VIOLATION && e != ERROR_ACCESS_DENIED && e != ERROR_LOCK_VIOLATION)) return 0;
    Sleep(50);
    return 1;
}
static int sit_remove(const char *path)
{
    wchar_t w[SIT_PATH_ROOM];
    int ok = 0, n = 0;
    if (sit_wide(path, w)) while (!(ok = DeleteFileW(w) != 0) && sit_once_more(&n)) ;
    return ok;
}
static void sit_mkdir(const char *path) { wchar_t w[SIT_PATH_ROOM]; if (sit_wide(path, w)) CreateDirectoryW(w, NULL); }
static int sit_rename(const char *from, const char *to)
{
    wchar_t a[SIT_PATH_ROOM], b[SIT_PATH_ROOM];
    int ok = 0, n = 0;
    if (sit_wide(from, a) && sit_wide(to, b))
        while (!(ok = MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) && sit_once_more(&n)) ;
    return ok;
}
static int sit_sync(FILE *f) { return !_commit(_fileno(f)) || errno != ENOSPC; }
typedef struct { HANDLE d; WIN32_FIND_DATAW e; int first; char name[3 * MAX_PATH]; } SitDir;
static int sit_dir_open(SitDir *s, const char *folder)
{
    char all[SIT_PATH_ROOM];
    wchar_t w[SIT_PATH_ROOM];
    s->first = 1;
    return snprintf(all, sizeof all, "%s/*", folder) < (int)sizeof all && sit_wide(all, w) &&
           (s->d = FindFirstFileW(w, &s->e)) != INVALID_HANDLE_VALUE;
}
static const char *sit_dir_next(SitDir *s)
{
    if (!s->first && !FindNextFileW(s->d, &s->e)) return NULL;
    s->first = 0;
    if (!WideCharToMultiByte(CP_UTF8, 0, s->e.cFileName, -1, s->name, sizeof s->name, NULL, NULL)) s->name[0] = 0;
    return s->name;
}
static void sit_dir_close(SitDir *s) { FindClose(s->d); }
/* X-Plane may stop this plugin and load it again from inside a start that the plugin has asked for: one more use of the library
 * keeps the code there that the start returns to. */
static inline void *sit_library_hold(void)
{
    HMODULE m = NULL;
    return GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCSTR)(uintptr_t)sit_library_hold, &m) ? (void *)m : NULL;
}
static inline void sit_library_let_go(void *m) { FreeLibrary((HMODULE)m); }
#else
static FILE *sit_fopen(const char *path, int write) { return fopen(path, write ? "wb" : "rb"); }
static int sit_remove(const char *path) { return !unlink(path); }
static void sit_mkdir(const char *path) { mkdir(path, 0777); }
static int sit_rename(const char *from, const char *to) { return !rename(from, to); }
static int sit_sync(FILE *f) { return !fsync(fileno(f)) || (errno != ENOSPC && errno != EDQUOT && errno != EIO); }   /* some network disks cannot */
typedef struct { DIR *d; } SitDir;
static int sit_dir_open(SitDir *s, const char *folder) { return (s->d = opendir(folder)) != NULL; }
static const char *sit_dir_next(SitDir *s) { struct dirent *e = readdir(s->d); return e ? e->d_name : NULL; }
static void sit_dir_close(SitDir *s) { closedir(s->d); }
static inline void *sit_library_hold(void)   /* see above */
{
    Dl_info i;
    return dladdr((void *)(uintptr_t)sit_library_hold, &i) && i.dli_fname ? dlopen(i.dli_fname, RTLD_NOW | RTLD_NOLOAD) : NULL;
}
static inline void sit_library_let_go(void *m) { dlclose(m); }
#endif

static int sit_path(const char *folder, const char *name, const char *end, char out[SIT_PATH_ROOM])
{
    return snprintf(out, SIT_PATH_ROOM, "%s/%s%s", folder, name, end) < SIT_PATH_ROOM - 4;      /* 4: ".tmp" */
}
static int sit_exists(const char *folder, const char *name)
{
    char path[SIT_PATH_ROOM];
    FILE *f = sit_path(folder, name, SIT_END, path) ? sit_fopen(path, 0) : NULL;
    if (f) fclose(f);
    return f != NULL;
}
static int sit_disk_write(const char *path, const void *p, size_t n)   /* 1: the new file is in its place */
{
    char part[SIT_PATH_ROOM];
    FILE *f;
    int ok;
    if (snprintf(part, sizeof part, "%s.tmp", path) >= (int)sizeof part || !(f = sit_fopen(part, 1))) return 0;
    ok = fwrite(p, 1, n, f) == n && !fflush(f) && sit_sync(f);
    if (fclose(f)) ok = 0;
    if (ok) ok = sit_rename(part, path);
    if (!ok) sit_remove(part);
    return ok;
}
static unsigned char *sit_disk_read(const char *path, size_t *n)   /* free() it; NULL: it cannot be read */
{
    FILE *f = sit_fopen(path, 0);
    unsigned char *p = NULL;
    long size;
    *n = 0;
    if (!f) return NULL;
    size = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    rewind(f);
    if (size > 0 && size <= SIT_MAX_FILE && (p = (unsigned char *)malloc((size_t)size)) != NULL) {
        *n = fread(p, 1, (size_t)size, f);
        if (*n != (size_t)size) { free(p); p = NULL; }
    }
    fclose(f);
    return p;
}
/* Every situation of the folder, in any order; of each only its first bytes are read. free(*all) */
static int sit_disk_list(const char *folder, SitEntry **all)
{
    const size_t end = sizeof SIT_END - 1;
    const char *file;
    SitDir d;
    int n = 0, room = 0;
    *all = NULL;
    if (!sit_dir_open(&d, folder)) return 0;
    while (n < SIT_SCAN_MAX && (file = sit_dir_next(&d)) != NULL) {
        unsigned char head[SIT_HEAD];
        char path[SIT_PATH_ROOM], text[SIT_HEAD_TEXT], name[SIT_NAME_ROOM];
        size_t l = strlen(file), got;
        FILE *f;
        if (l <= end || l - end >= sizeof name || strcmp(file + l - end, SIT_END) || !sit_path(folder, file, "", path)) continue;
        memcpy(name, file, l - end); name[l - end] = 0;
        if (!(f = sit_fopen(path, 0))) continue;
        got = fread(head, 1, sizeof head, f);
        fclose(f);
        if (sit_file_header(head, got, text, sizeof text) <= 0) continue;
        if (n == room) {
            SitEntry *more = (SitEntry *)realloc(*all, (size_t)(room = room ? 2 * room : 64) * sizeof *more);
            if (!more) break;
            *all = more;
        }
        sit_entry(&(*all)[n++], name, text);
    }
    sit_dir_close(&d);
    return n;
}
/* ---- "load this next" (a380x_situation_file.h) ---- */
static int sit_note_leave(const char *folder, const char *name, long process, double clock_s)
{
    char path[SIT_PATH_ROOM], text[256];
    return sit_path(folder, SIT_NOTE_NAME, "", path) && sit_note(text, sizeof text, name, process, clock_s) &&
           sit_disk_write(path, text, strlen(text));
}
static int sit_note_gone(const char *folder)   /* 1: there is none (any more) */
{
    char path[SIT_PATH_ROOM];
    FILE *f;
    if (!sit_path(folder, SIT_NOTE_NAME, "", path)) return 1;
    sit_remove(path);
    if ((f = sit_fopen(path, 0)) != NULL) fclose(f);
    return f == NULL;
}
/* 1: name is to be loaded next. The note is taken away first; one that stays there is not used: never twice. */
static int sit_note_take(const char *folder, long process, double clock_s, char *name, size_t size)
{
    char path[SIT_PATH_ROOM], text[256];
    size_t n;
    unsigned char *p;
    if (!sit_path(folder, SIT_NOTE_NAME, "", path) || !(p = sit_disk_read(path, &n))) return 0;
    snprintf(text, sizeof text, "%.*s", (int)(n < sizeof text ? n : sizeof text - 1), (const char *)p);
    free(p);
    return sit_note_gone(folder) && sit_note_read(text, process, clock_s, name, size);
}
#endif
