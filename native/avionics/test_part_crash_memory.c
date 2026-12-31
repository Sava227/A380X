/* SPDX-License-Identifier: GPL-3.0-or-later
 * The crash memory (a380x_crash_memory.h) with programs that really die: argument 1 is an empty folder. */
#include "a380x_crash_memory.h"
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>

static int bad, checks;
#define CHECK(x) do { ++checks; if (!(x)) { ++bad; printf("line %d: %s\n", __LINE__, #x); } } while (0)
enum { LAW, CAMERA, SOUND, PARTS };
static const char *const names[PARTS] = {"flight law", "taxi camera", "a name that is far too long for its place in the page"};
static char path[1024];
static int calls;
static void dies(int how)
{
    if (how == 1) kill(getpid(), SIGTERM);     /* no real fault in the code: macOS would write a crash report at every build */
    if (how == 2) kill(getpid(), SIGKILL);     /* the pilot ends a program that hangs */
    ++calls;
}
static CrashMemoryLast run(int part, int how, int normal)            /* a session of its own, then the next start */
{
    CrashMemoryLast last;
    int status;
    pid_t child = fork();
    if (!child) {
        int i;
        cm_begin(path, "2026-12-24", names, PARTS);
        for (i = 0; i < 100; ++i) { CM_PART(LAW, dies(0)); CM_PART(SOUND, dies(0)); cm_page->seconds += 0.05f; }
        if (part >= 0) CM_PART(LAW, CM_PART(part, dies(how)));        /* a part that was called by another */
        else dies(how);
        if (normal) cm_end();
        _exit(0);
    }
    waitpid(child, &status, 0);
    CHECK(how ? WIFSIGNALED(status) : WIFEXITED(status));
    last = cm_begin(path, "2026-12-25", names, PARTS);
    cm_end();
    return last;
}

int main(int argc, char **argv)
{
    CrashMemoryLast last;
    FILE *f;
    char long_path[1100];
    int i;
    if (argc < 2) return 2;
    snprintf(path, sizeof path, "%s/session.bin", argv[1]);
    remove(path);
    last = cm_begin(path, "1", names, PARTS);                         /* the very first start */
    CHECK(last.end == CM_NOTHING && !last.part[0]);
    CHECK(cm_page != &cm_none && cm_page->state == CM_RUNS && cm_page->part == 0);
    CM_PART(CAMERA, CHECK(cm_page->part == CAMERA + 1); CM_PART(SOUND, CHECK(cm_page->part == SOUND + 1)); CHECK(cm_page->part == CAMERA + 1));
    CHECK(cm_page->part == 0);
    cm_end();
    CHECK(cm_page == &cm_none);
    CM_PART(CAMERA, dies(0));                                         /* after the end: harmless */
    cm_end();
    last = run(-1, 0, 1);  CHECK(last.end == CM_NORMAL && !strcmp(last.version, "2026-12-24"));
    last = run(-1, 0, 0);  CHECK(last.end == CM_NOT_OURS && !last.part[0] && last.seconds > 4.9f && last.seconds < 5.1f);
    last = run(-1, 2, 0);  CHECK(last.end == CM_NOT_OURS);
    last = run(CAMERA, 1, 0); CHECK(last.end == CM_OURS && !strcmp(last.part, "taxi camera") && !strcmp(last.version, "2026-12-24"));
    last = run(CAMERA, 2, 0); CHECK(last.end == CM_OURS && !strcmp(last.part, "taxi camera"));
    last = run(SOUND, 1, 0); CHECK(last.end == CM_OURS && !strcmp(last.part, "a name that is far too long"));
    last = run(-1, 0, 1);  CHECK(last.end == CM_NORMAL);
    /* damaged, empty, too long, and other people's files */
    f = fopen(path, "wb"); CHECK(f != NULL); if (f) fclose(f);
    last = cm_begin(path, "1", names, PARTS); CHECK(last.end == CM_NOTHING); cm_end();
    f = fopen(path, "wb"); if (f) { for (i = 0; i < 9000; ++i) fputc(i * 7 & 255, f); fclose(f); }
    last = cm_begin(path, "1", names, PARTS); CHECK(last.end == CM_NOTHING); cm_end();
    f = fopen(path, "r+b"); if (f) { const uint32_t much = 4000000000u, runs = CM_RUNS; fseek(f, 8, SEEK_SET); fwrite(&runs, 4, 1, f); fwrite(&much, 4, 1, f); fclose(f); }
    last = cm_begin(path, "1", names, PARTS); CHECK(last.end == CM_NOT_OURS); cm_end();
    /* no file possible: everything works on the page that is not kept */
    snprintf(long_path, sizeof long_path, "%s/no folder/session.bin", argv[1]);
    last = cm_begin(long_path, "1", names, PARTS); CHECK(last.end == CM_NOTHING && cm_page == &cm_none);
    CM_PART(CAMERA, CHECK(cm_page->part == CAMERA + 1)); CHECK(cm_page->part == 0);
    cm_end();
    last = cm_begin(argv[1], "1", names, PARTS); CHECK(last.end == CM_NOTHING && cm_page == &cm_none);   /* a folder */
    cm_end();
    last = cm_begin(path, "1", names, PARTS + 0); cm_end();
    CHECK(cm_begin(path, "2", names, PARTS).end == CM_NORMAL);
    CHECK(cm_begin(path, "3", names, PARTS).end == CM_NOT_OURS);      /* started twice without an end: the same page goes on */
    cm_end();
    printf("%s: %d checks, %d wrong\n", bad ? "FAILED" : "crash memory ok", checks, bad);
    return bad != 0;
}
