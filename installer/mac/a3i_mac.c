/* SPDX-License-Identifier: GPL-3.0-or-later
 * macOS platform layer of the A380X installer: libcurl (system), POSIX files, X-Plane 12 detection.
 */
#include "../core/a3i.h"
#include "../core/a3i_platform.h"
#define CURL_DISABLE_DEPRECATION        /* CURLOPT_PROTOCOLS is the only form that the curl of macOS 11 and 12 knows */
#include <copyfile.h>
#include <curl/curl.h>
#include <dirent.h>
#include <errno.h>
#include <libproc.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

#ifndef A3I_PROTOCOLS                   /* the tests of this layer (test/test_http.py) talk to a server on this computer, without TLS */
#define A3I_PROTOCOLS CURLPROTO_HTTPS
#endif

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
void a3i_lock(void) { pthread_mutex_lock(&lock); }
void a3i_unlock(void) { pthread_mutex_unlock(&lock); }

struct A3iThreadData { pthread_t thread; void (*fn)(void *); void *arg; };
static void *trampoline(void *data) { A3iThread t = data; t->fn(t->arg); return NULL; }
int a3i_thread_start(void (*fn)(void *), void *arg, A3iThread *thread)
{
    A3iThread t = calloc(1, sizeof(*t));
    if (!t) return -1;
    t->fn = fn; t->arg = arg;
    if (pthread_create(&t->thread, NULL, trampoline, t) != 0) { free(t); return -1; }
    *thread = t;
    return 0;
}
void a3i_thread_join(A3iThread t) { pthread_join(t->thread, NULL); free(t); }
void a3i_sleep_ms(int ms) { usleep((useconds_t)ms * 1000); }

/* ---- HTTP ---- */
typedef struct { const A3iRequest *request; A3iHead *head; int judged, refused, moved; } Transfer;
/* Shows the head of the final answer to the engine, once. 1 = the body is wanted. */
static int judge(Transfer *t)
{
    if (!t->judged) {
        t->judged = 1;
        t->refused = t->request->head && !t->request->head(t->request->context, t->head);
    }
    return !t->refused;
}
/* The header lines of every answer, redirects and "100 Continue" too: a new status line starts a new head. The empty line ends it: a
 * body nobody wants is refused here, before its first byte is read. */
static size_t on_header(char *data, size_t size, size_t count, void *user)
{
    Transfer *t = user;
    size_t n = size * count, length = n < 511 ? n : 511;
    char line[512], *value;
    memcpy(line, data, length);                 /* long values are cut: none of those is of interest */
    line[length] = 0;
    line[strcspn(line, "\r\n")] = 0;
    if (t->judged) return n;                    /* trailers behind a body */
    if (!strncmp(line, "HTTP/", 5)) {
        value = strchr(line, ' ');
        a3i_head_start(t->head, value ? atoi(value) : 0);
        t->moved = 0;
    } else if (!line[0]) {
        if (t->head->status >= 200 && !(t->moved && t->head->status < 400) && !judge(t)) return 0;
    } else if ((value = strchr(line, ':'))) {
        *value++ = 0;
        a3i_head_field(t->head, line, value);
        if (!strcasecmp(line, "location")) t->moved = 1;
    }
    return n;
}
static size_t on_write(char *data, size_t size, size_t count, void *user)
{
    Transfer *t = user;
    return judge(t) && t->request->sink(t->request->context, data, size * count) ? size * count : 0;
}
/* curl asks at least once a second, also while nothing comes. */
static int on_progress(void *user, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
{
    const Transfer *t = user;
    (void)a; (void)b; (void)c; (void)d;
    return t->request->cancel && *t->request->cancel;
}
/* One curl handle per thread (connections are reused), freed when the thread ends. */
static pthread_once_t curl_once = PTHREAD_ONCE_INIT;
static pthread_key_t curl_key;
static void curl_free_handle(void *handle) { curl_easy_cleanup(handle); }
static void curl_setup(void) { curl_global_init(CURL_GLOBAL_DEFAULT); pthread_key_create(&curl_key, curl_free_handle); }
int a3i_http_get(const A3iRequest *request, A3iHead *head, char *err, size_t err_size)
{
    struct curl_slist *headers = NULL;
    char accept_header[160], range[64];
    Transfer t = {request, head, 0, 0, 0};
    CURLcode rc;
    CURL *curl;
    a3i_head_start(head, 0);
    pthread_once(&curl_once, curl_setup);
    curl = pthread_getspecific(curl_key);
    if (!curl) {
        curl = curl_easy_init();
        if (!curl) { snprintf(err, err_size, "network library unavailable"); return -1; }
        pthread_setspecific(curl_key, curl);
    }
    curl_easy_reset(curl);
    if (request->accept) {
        snprintf(accept_header, sizeof(accept_header), "Accept: %s", request->accept);
        headers = curl_slist_append(headers, accept_header);
    }
    curl_easy_setopt(curl, CURLOPT_URL, request->url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, A3I_USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)(A3I_PROTOCOLS));
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)(A3I_PROTOCOLS));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);     /* stalled 60 s: give up (retried) */
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (request->end) {                                       /* curl sends it again to the address it is redirected to */
        snprintf(range, sizeof(range), "%lld-%lld", request->first, request->end - 1);
        curl_easy_setopt(curl, CURLOPT_RANGE, range);
    }
    curl_easy_setopt(curl, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);       /* the "200" of a proxy is no answer to this request */
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &t);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &t);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &t);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    if (headers) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    rc = curl_easy_perform(curl);
    if (headers) curl_slist_free_all(headers);
    if (t.refused || (rc == CURLE_OK && !judge(&t))) return 1;
    if (rc != CURLE_OK) { snprintf(err, err_size, "%s", curl_easy_strerror(rc)); return -1; }
    return 0;
}

/* ---- files ---- */
FILE *a3i_fopen(const char *path, const char *mode) { return fopen(path, mode); }
int a3i_mkdirs(const char *dir)
{
    char path[A3I_PATH_MAX];
    size_t i;
    snprintf(path, sizeof(path), "%s", dir);
    for (i = 1; path[i]; ++i) {
        if (path[i] != '/') continue;
        path[i] = 0;
        if (mkdir(path, 0755) != 0 && errno != EEXIST) return -1;
        path[i] = '/';
    }
    if (mkdir(path, 0755) != 0 && errno != EEXIST) return -1;
    return a3i_is_dir(path) ? 0 : -1;
}
int a3i_replace(const char *from, const char *to) { return rename(from, to); }
int a3i_remove(const char *path) { return unlink(path); }
int a3i_is_dir(const char *path) { struct stat s; return stat(path, &s) == 0 && S_ISDIR(s.st_mode); }
int a3i_is_file(const char *path) { struct stat s; return stat(path, &s) == 0 && S_ISREG(s.st_mode); }
int a3i_is_link(const char *path) { struct stat s; return lstat(path, &s) == 0 && S_ISLNK(s.st_mode); }
long long a3i_file_size(const char *path) { struct stat s; return stat(path, &s) == 0 && S_ISREG(s.st_mode) ? (long long)s.st_size : -1; }
long long a3i_free_space(const char *dir)
{
    struct statfs s;
    return statfs(dir, &s) == 0 ? (long long)s.f_bavail * (long long)s.f_bsize : -1;
}
void a3i_finish_file(const char *path, int executable)
{
    if (executable) chmod(path, 0755);
    removexattr(path, "com.apple.quarantine", 0);   /* X-Plane refuses quarantined plugins */
}

int a3i_rmdir(const char *dir) { return rmdir(dir); }
int a3i_list_dirs(const char *dir, char names[][256], int max)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;
    if (!d) return 0;
    while (n < max && (e = readdir(d)) != NULL) {
        char path[A3I_PATH_MAX];
        if (e->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (a3i_is_dir(path) && strlen(e->d_name) < 256) snprintf(names[n++], 256, "%s", e->d_name);
    }
    closedir(d);
    return n;
}
int a3i_copy_tree(const char *from, const char *to)
{
    return copyfile(from, to, NULL, COPYFILE_ALL | COPYFILE_RECURSIVE) == 0 ? 0 : -1;
}
void a3i_cache_dir(char *out, size_t size)
{
    const char *home = getenv("HOME");
    out[0] = 0;
    if (!home) return;
    snprintf(out, size, "%s/Library/Caches/com.flightcore.a380x-installer", home);
    if (a3i_mkdirs(out) != 0) out[0] = 0;
}

/* ---- X-Plane 12 ---- */
static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    char *text;
    long size;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); size = ftell(f); fseek(f, 0, SEEK_SET);
    if (size < 0 || size > (4L << 20) || !(text = malloc((size_t)size + 1))) { fclose(f); return NULL; }
    size = (long)fread(text, 1, (size_t)size, f);
    text[size] = 0;
    fclose(f);
    return text;
}
int a3i_detect_xplane(char list[][2048], int max)
{
    const char *home = getenv("HOME");
    char path[A3I_PATH_MAX];
    char *text;
    int n = 0;
    if (!home) return 0;
    snprintf(path, sizeof(path), "%s/Library/Preferences/x-plane_install_12.txt", home);
    if ((text = slurp(path))) { n = a3i_parse_install_txt(text, list, n, max); free(text); }
    snprintf(path, sizeof(path), "%s/Library/Application Support/Steam/steamapps/common/X-Plane 12", home);
    n = a3i_add_candidate(path, list, n, max);
    snprintf(path, sizeof(path), "%s/Library/Application Support/Steam/steamapps/libraryfolders.vdf", home);
    if ((text = slurp(path))) { n = a3i_parse_steam_libraries(text, list, n, max); free(text); }
    snprintf(path, sizeof(path), "%s/X-Plane 12", home); n = a3i_add_candidate(path, list, n, max);
    snprintf(path, sizeof(path), "%s/Desktop/X-Plane 12", home); n = a3i_add_candidate(path, list, n, max);
    n = a3i_add_candidate("/Applications/X-Plane 12", list, n, max);
    return n;
}
int a3i_xplane_running(void)
{
    int count = proc_listallpids(NULL, 0), i, found = 0;
    pid_t *pids;
    if (count <= 0 || !(pids = calloc((size_t)count + 64, sizeof(pid_t)))) return 0;
    count = proc_listallpids(pids, (int)((size_t)(count + 64) * sizeof(pid_t)));
    for (i = 0; i < count && !found; ++i) {
        char name[2 * MAXCOMLEN + 1];
        if (proc_name(pids[i], name, sizeof(name)) > 0 && !strcmp(name, "X-Plane")) found = 1;
    }
    free(pids);
    return found;
}
