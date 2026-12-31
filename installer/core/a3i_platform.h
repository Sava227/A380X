/* SPDX-License-Identifier: GPL-3.0-or-later
 * What the installer engine needs from each platform (mac/a3i_mac.c, win/a3i_win.c). Paths are UTF-8 with
 * '/' separators (the Windows layer converts).
 */
#ifndef A3I_PLATFORM_H
#define A3I_PLATFORM_H
#include <stddef.h>
#include <stdio.h>

/* Receives the response body; return 0 to abort the transfer. */
typedef int (*A3iSink)(void *context, const void *data, size_t size);

/* What a server says before the body. */
typedef struct {
    int status;
    long long length;               /* Content-Length; -1 = not said */
    long long first, last, total;   /* Content-Range "bytes first-last/total"; -1 = not said */
    int retry_after;                /* seconds; 0 = not said */
} A3iHead;

typedef struct {
    const char *url, *accept;       /* accept may be NULL */
    long long first, end;           /* only the bytes first .. end - 1 (Range); end 0 = the whole file */
    int (*head)(void *context, const A3iHead *head);    /* the final answer, before its body; 0 refuses the body. May be NULL */
    A3iSink sink;
    void *context;                  /* for both */
    const volatile int *cancel;     /* set by another thread: the transfer ends. May be NULL */
} A3iRequest;

/* HTTPS GET following redirects, also to another host, with the Range. Returns 0 when the transfer completed (whatever the
 * status), 1 when request->head refused the body, -1 on a network error / abort (error text in err). *head gets the head of
 * the last answer (status 0: there was none). */
int a3i_http_get(const A3iRequest *request, A3iHead *head, char *err, size_t err_size);
/* For the platform layers (a3i_core.c): a new head, and one header line of it. */
void a3i_head_start(A3iHead *head, int status);
void a3i_head_field(A3iHead *head, const char *name, const char *value);
void a3i_sleep_ms(int ms);

FILE *a3i_fopen(const char *path, const char *mode);
int a3i_mkdirs(const char *dir);                      /* 0 = exists / created */
int a3i_replace(const char *from, const char *to);    /* rename over an existing file; 0 = ok */
int a3i_remove(const char *path);
int a3i_is_dir(const char *path);
int a3i_is_file(const char *path);
int a3i_is_link(const char *path);                    /* symbolic link or junction */
long long a3i_file_size(const char *path);            /* -1 when missing */
long long a3i_free_space(const char *dir);            /* -1 when unknown */
void a3i_finish_file(const char *path, int executable); /* chmod +x (Mac), drop the quarantine flag */
void a3i_lock(void);
void a3i_unlock(void);
/* Worker threads (each thread may use a3i_http_get on its own). */
typedef struct A3iThreadData *A3iThread;
int a3i_thread_start(void (*fn)(void *), void *arg, A3iThread *thread);   /* 0 = started */
void a3i_thread_join(A3iThread thread);

int a3i_rmdir(const char *dir);                      /* remove an empty folder; 0 = removed */
int a3i_list_dirs(const char *dir, char names[][256], int max);   /* sub-folder names */
int a3i_copy_tree(const char *from, const char *to);  /* copy a folder (new destination); 0 = done */
void a3i_cache_dir(char *out, size_t size);           /* per-user cache folder (created) */

/* Platform helpers for the user interfaces */
int a3i_detect_xplane(char list[][2048], int max);    /* candidate X-Plane 12 folders */
int a3i_xplane_running(void);

#endif
