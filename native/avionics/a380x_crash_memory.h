/* SPDX-License-Identifier: GPL-3.0-or-later
 * What was at work when X-Plane stopped? A page of memory that is also a file: the system writes it to the disk even when the
 * program dies in the middle of a frame. Before a part of the plugin works its number is stored there, afterwards the number that
 * was there before. The next start reads which part it was, so that part can be left out and the pilot told.
 * One store per part and frame. Without the file (locked, folder read-only) everything works on a page that is not kept.
 * It tells where the main thread was: a fault of a worker thread or of another add-on shows "not one of ours". */
#ifndef A380X_CRASH_MEMORY_H
#define A380X_CRASH_MEMORY_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

enum { CM_PARTS = 96, CM_NAME = 28, CM_SIZE = 4096 };
enum { CM_RUNS = 1, CM_ENDED = 2 };
typedef struct {
    char magic[8];
    uint32_t state;
    volatile uint32_t part;                 /* number of the part + 1; 0: none of ours */
    float seconds;                          /* how long this session has run */
    char version[32];
    char name[CM_PARTS][CM_NAME];           /* the names belong to the numbers: another version may count differently */
} CrashMemoryPage;
_Static_assert(sizeof(CrashMemoryPage) <= CM_SIZE, "fits the page");

typedef enum { CM_NOTHING, CM_NORMAL, CM_NOT_OURS, CM_OURS } CrashMemoryEnd;   /* no file, ended normally, stopped elsewhere, stopped in one of our parts */
typedef struct { CrashMemoryEnd end; char part[CM_NAME], version[32]; float seconds; } CrashMemoryLast;

static CrashMemoryPage cm_none, *cm_page = &cm_none;
#if defined(_WIN32)
static HANDLE cm_file = INVALID_HANDLE_VALUE, cm_map;
#endif

/* A part at work: CM_PART(PART_TAXI_CAMERA, etacs_update(dt)); parts may call others. */
#define CM_PART(number, call) do { const uint32_t cm_was = cm_page->part; cm_page->part = (uint32_t)(number) + 1u; call; cm_page->part = cm_was; } while (0)

static void *cm_attach(const char *path)
{
#if defined(_WIN32)
    wchar_t wide[1024];
    void *p = NULL;
    LARGE_INTEGER size;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, 1024) && !MultiByteToWideChar(CP_ACP, 0, path, -1, wide, 1024)) return NULL;   /* or the computer's own letters */
    cm_file = CreateFileW(wide, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (cm_file == INVALID_HANDLE_VALUE) return NULL;
    size.QuadPart = CM_SIZE;
    if (SetFilePointerEx(cm_file, size, NULL, FILE_BEGIN) && SetEndOfFile(cm_file)) cm_map = CreateFileMappingW(cm_file, NULL, PAGE_READWRITE, 0, CM_SIZE, NULL);
    if (cm_map) p = MapViewOfFile(cm_map, FILE_MAP_ALL_ACCESS, 0, 0, CM_SIZE);
    if (!p) { if (cm_map) CloseHandle(cm_map); CloseHandle(cm_file); cm_map = NULL; cm_file = INVALID_HANDLE_VALUE; }
    return p;
#else
    struct stat s;
    void *p;
    int f = open(path, O_RDWR | O_CREAT, 0644);
    if (f < 0) return NULL;
    /* a page beyond the end of the file would kill the program: only a file that really has the room is used */
    if (fstat(f, &s) || !S_ISREG(s.st_mode) || ftruncate(f, CM_SIZE) || fstat(f, &s) || s.st_size != CM_SIZE) { close(f); return NULL; }
    p = mmap(NULL, CM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0);
    close(f);
    return p == MAP_FAILED ? NULL : p;
#endif
}
static void cm_text(char *to, size_t size, const char *from) { snprintf(to, size, "%.*s", (int)size - 1, from); }

/* Once, at the start of the plugin. names[number] of every part. Returns how the session before ended. */
static CrashMemoryLast cm_begin(const char *path, const char *version, const char *const *names, int parts)
{
    static const char magic[8] = "A380CM1";
    CrashMemoryLast last = {CM_NOTHING, "", "", 0.0f};
    void *p = cm_page == &cm_none ? cm_attach(path) : cm_page;
    int i;
    if (!p) return last;
    cm_page = (CrashMemoryPage *)p;
    if (!memcmp(cm_page->magic, magic, sizeof magic) && (cm_page->state == CM_RUNS || cm_page->state == CM_ENDED)) {
        const uint32_t part = cm_page->part;
        last.end = cm_page->state == CM_ENDED ? CM_NORMAL : part && part <= CM_PARTS ? CM_OURS : CM_NOT_OURS;
        if (last.end == CM_OURS) cm_text(last.part, sizeof last.part, cm_page->name[part - 1]);
        cm_text(last.version, sizeof last.version, cm_page->version);
        last.seconds = cm_page->seconds;
        if (last.end == CM_OURS && !last.part[0]) last.end = CM_NOT_OURS;
    }
    memset(p, 0, CM_SIZE);
    for (i = 0; i < parts && i < CM_PARTS; ++i) cm_text(cm_page->name[i], CM_NAME, names[i]);
    cm_text(cm_page->version, sizeof cm_page->version, version);
    memcpy(cm_page->magic, magic, sizeof magic);
    cm_page->state = CM_RUNS;
    return last;
}
static void cm_end(void)   /* the plugin stops as it should */
{
    if (cm_page == &cm_none) return;
    cm_page->part = 0;
    cm_page->state = CM_ENDED;
#if defined(_WIN32)
    UnmapViewOfFile(cm_page); CloseHandle(cm_map); CloseHandle(cm_file);
    cm_map = NULL; cm_file = INVALID_HANDLE_VALUE;
#else
    munmap(cm_page, CM_SIZE);
#endif
    memset(&cm_none, 0, sizeof cm_none);
    cm_page = &cm_none;
}
#endif
