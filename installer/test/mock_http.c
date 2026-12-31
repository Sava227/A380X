/* SPDX-License-Identifier: GPL-3.0-or-later
 * GitHub for the installer tests (test_installer.py), without a network: every address is a file below $A3I_MOCK. A file
 * "<address>.answers" says what happens instead, one line for each request; a line that begins with * stays:
 *   status 429 30 text    this status, Retry-After 30 (0 = none) and this body
 *   to https://...        a redirect
 *   whole                 the server does not know Range: 200 and everything
 *   total 99              a wrong size in Content-Range
 *   short 99              the file ends after 99 bytes, and the server says so
 *   cut 99                the connection breaks after 99 bytes
 *   stall 99              nothing comes after 99 bytes, until the run is cancelled
 * $A3I_MOCK_LOG gets a line for each request, with its range, and for each pause, which lasts a hundredth of its time here.
 */
#include "../core/a3i.h"
#include "../core/a3i_platform.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void note(const char *fmt, ...)
{
    va_list args;
    FILE *f;
    a3i_lock();
    if ((f = fopen(getenv("A3I_MOCK_LOG"), "a"))) {
        va_start(args, fmt);
        vfprintf(f, fmt, args);
        va_end(args);
        fclose(f);
    }
    a3i_unlock();
}
static void next_answer(const char *path, char *line, int size)
{
    char name[A3I_PATH_MAX * 3 + 16], rest[4096];
    size_t n = 0;
    FILE *f;
    line[0] = 0;
    snprintf(name, sizeof(name), "%s.answers", path);
    a3i_lock();
    if ((f = fopen(name, "r"))) {
        if (!fgets(line, size, f)) line[0] = 0;
        n = fread(rest, 1, sizeof(rest), f);
        fclose(f);
        if (line[0] == '*') memmove(line, line + 1, strlen(line));
        else if (!n) remove(name);
        else if ((f = fopen(name, "w"))) { fwrite(rest, 1, n, f); fclose(f); }
    }
    a3i_unlock();
    line[strcspn(line, "\n")] = 0;
}
int a3i_http_get(const A3iRequest *q, A3iHead *head, char *err, size_t err_size)
{
    char url[A3I_PATH_MAX * 3], path[A3I_PATH_MAX * 3], line[512], block[1 << 14], text[256] = "";
    const char *root = getenv("A3I_MOCK");
    long long pos = q->first, end = q->end, size, stop;
    int status = 0, wait = 0, whole;
    FILE *f;
    snprintf(url, sizeof(url), "%s", q->url);
    for (;;) {
        const char *u = strstr(url, "://") + 3;
        size_t n = (size_t)snprintf(path, sizeof(path), "%s/", root);
        for (; *u && *u != '?' && n + 1 < sizeof(path); ++u) {
            unsigned c = (unsigned char)*u;
            if (c == '%' && sscanf(u + 1, "%2x", &c) == 1) u += 2;
            path[n++] = (char)c;
        }
        path[n] = 0;
        if (end) note("%s %lld-%lld\n", path + strlen(root) + 1, pos, end - 1); else note("%s\n", path + strlen(root) + 1);
        next_answer(path, line, sizeof(line));
        if (strncmp(line, "to ", 3)) break;
        snprintf(url, sizeof(url), "%s", line + 3);
    }
    sscanf(line, "status %d %d %255[^\n]", &status, &wait, text);
    f = status ? NULL : fopen(path, "rb");
    if (!f) {
        a3i_head_start(head, status ? status : 404);
        head->length = (long long)strlen(text);
        head->retry_after = wait;
        if (q->head && !q->head(q->context, head)) return 1;
        return !text[0] || q->sink(q->context, text, strlen(text)) ? 0 : -1;
    }
    size = a3i_file_size(path);
    whole = !end || !strcmp(line, "whole");
    if (whole) { pos = 0; end = size; }
    if (sscanf(line, "short %lld", &stop) == 1) end = stop;
    a3i_head_start(head, whole ? 200 : 206);
    head->length = end - pos;
    if (!whole) {
        head->first = pos; head->last = end - 1; head->total = size;
        sscanf(line, "total %lld", &head->total);
    }
    if (q->head && !q->head(q->context, head)) { fclose(f); return 1; }
    if (sscanf(line, "cut %lld", &stop) != 1 && sscanf(line, "stall %lld", &stop) != 1) stop = end - pos;
    stop += pos;
    fseek(f, (long)pos, SEEK_SET);
    while (pos < end && pos < stop) {
        size_t want = sizeof(block), got;
        if ((long long)want > stop - pos) want = (size_t)(stop - pos);
        if (!(got = fread(block, 1, want, f)) || !q->sink(q->context, block, got)) { snprintf(err, err_size, "aborted"); fclose(f); return -1; }
        pos += (long long)got;
    }
    fclose(f);
    if (pos >= end) return 0;
    if (line[0] == 's') {
        note("stalled\n");
        while (!*q->cancel) usleep(1000);
    }
    snprintf(err, err_size, "connection lost");
    return -1;
}
void a3i_sleep_ms(int ms) { note("pause %d\n", ms); usleep((useconds_t)ms * 10); }
void a3i_cache_dir(char *out, size_t size) { snprintf(out, size, "%s", getenv("A3I_MOCK_CACHE")); a3i_mkdirs(out); }
