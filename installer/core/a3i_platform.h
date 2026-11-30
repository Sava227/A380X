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

/* HTTPS GET following redirects. accept may be NULL. Returns 0 when the transfer completed (whatever the
 * status), -1 on a network error / abort (error text in err). *status gets the HTTP status. */
int a3i_http_get(const char *url, const char *accept, A3iSink sink, void *context, int *status,
                 char *err, size_t err_size);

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
