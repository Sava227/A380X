/* SPDX-License-Identifier: GPL-3.0-or-later
 * SimBrief fetch: see a380x_simbrief_net.h. */
#include "a380x_simbrief_net.h"

#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#include <winhttp.h>
#else
#include <curl/curl.h>
#endif

#define SB_HOST "www.simbrief.com"
#define SB_CLIENT "a380x-xp12"
#define SB_MAX_BYTES (24u * 1024u * 1024u)

typedef struct { char *data; size_t len, cap; } Buf;

static pthread_mutex_t sb_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t sb_thread;
static int sb_thread_running;            /* main thread: a worker was started and not joined */
static volatile int sb_abort;
static char sb_prefs[1200], sb_id[48], sb_message[160];
static A380XSimbriefStatus sb_status;
static A380XOfp *sb_ofp, *sb_pending;   /* sb_pending / sb_worker_done / sb_worker_message: under sb_lock */
static int sb_worker_done;
static char sb_worker_message[160];
static unsigned sb_revision;
#if !defined(_WIN32)
static int sb_curl_ready;
#endif

static int buf_add(Buf *b, const void *p, size_t n)
{
    if (b->len + n + 1 > SB_MAX_BYTES) return 0;
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 262144;
        char *d;
        while (cap < b->len + n + 1) cap *= 2;
        if (!(d = (char *)realloc(b->data, cap))) return 0;
        b->data = d;
        b->cap = cap;
    }
    memcpy(b->data + b->len, p, n);
    b->len += n;
    b->data[b->len] = 0;
    return 1;
}

static int valid_id(const char *id)
{
    size_t i, n = id ? strlen(id) : 0;
    if (n == 0 || n >= sizeof sb_id) return 0;
    for (i = 0; i < n; ++i)
        if (!isalnum((unsigned char)id[i]) && id[i] != '_' && id[i] != '-' && id[i] != '.') return 0;
    return 1;
}

static int all_digits(const char *s)
{
    for (; *s; ++s) if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}

/* ---- HTTP GET https://www.simbrief.com<path> --------------------------------------------------------- */
#if defined(_WIN32)
static int http_get(const char *path, Buf *b, long *status, char *err, size_t errn)
{
    HINTERNET s = NULL, c = NULL, r = NULL;
    wchar_t wpath[512];
    DWORD code = 0, size = sizeof code, avail = 0, got = 0;
    int ok = 0;
    char chunk[16384];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 512)) { snprintf(err, errn, "bad request"); return 0; }
    s = WinHttpOpen(L"A380X-XP12", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (s) WinHttpSetTimeouts(s, 15000, 15000, 30000, 45000);
    if (s) c = WinHttpConnect(s, L"" SB_HOST, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (c) r = WinHttpOpenRequest(c, L"GET", wpath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (r && WinHttpSendRequest(r, L"Accept: application/json\r\n", (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, NULL) &&
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size,
                            WINHTTP_NO_HEADER_INDEX)) {
        ok = 1;
        while (!sb_abort && WinHttpQueryDataAvailable(r, &avail) && avail > 0) {
            if (avail > sizeof chunk) avail = sizeof chunk;
            if (!WinHttpReadData(r, chunk, avail, &got) || !buf_add(b, chunk, got)) { ok = 0; break; }
        }
        if (sb_abort) ok = 0;
    }
    if (!ok) snprintf(err, errn, "No connection to SimBrief (WinHTTP error %lu)", (unsigned long)GetLastError());
    *status = (long)code;
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    return ok;
}
#else
static size_t curl_write(char *p, size_t size, size_t n, void *user)
{
    return buf_add((Buf *)user, p, size * n) ? size * n : 0;
}
static int curl_progress(void *user, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
{
    (void)user; (void)a; (void)b; (void)c; (void)d;
    return sb_abort;   /* non-zero aborts the transfer */
}
static int http_get(const char *path, Buf *b, long *status, char *err, size_t errn)
{
    char url[640];
    CURL *h = curl_easy_init();
    struct curl_slist *hdr = NULL;
    CURLcode rc;
    if (!h) { snprintf(err, errn, "No connection to SimBrief (curl)"); return 0; }
    snprintf(url, sizeof url, "https://" SB_HOST "%s", path);
    hdr = curl_slist_append(hdr, "Accept: application/json");
    curl_easy_setopt(h, CURLOPT_URL, url);
    curl_easy_setopt(h, CURLOPT_HTTPHEADER, hdr);
    curl_easy_setopt(h, CURLOPT_USERAGENT, "A380X-XP12");
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(h, CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, curl_write);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, b);
    curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, curl_progress);
    rc = curl_easy_perform(h);
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, status);
    if (rc != CURLE_OK) snprintf(err, errn, "No connection to SimBrief (%s)", curl_easy_strerror(rc));
    curl_slist_free_all(hdr);
    curl_easy_cleanup(h);
    return rc == CURLE_OK;
}
#endif

static void *worker(void *arg)
{
    char path[256], err[160] = "";
    const char *id = (const char *)arg;
    Buf b = {0, 0, 0};
    long status = 0;
    A380XOfp *o = NULL;
    snprintf(path, sizeof path, "/api/xml.fetcher.php?%s=%s&json=1&client=" SB_CLIENT, all_digits(id) ? "userid" : "username", id);
    if (http_get(path, &b, &status, err, sizeof err)) {
        o = (A380XOfp *)calloc(1, sizeof *o);
        if (o && !a380x_ofp_parse(b.data, b.len, o, err, sizeof err)) {
            free(o);
            o = NULL;
            if (status != 200 && !strncmp(err, "SimBrief reply is not", 21))
                snprintf(err, sizeof err, "SimBrief refused the request (HTTP %ld): check the pilot ID", status);
        }
    }
    free(b.data);
    free(arg);
    pthread_mutex_lock(&sb_lock);
    sb_pending = o;
    snprintf(sb_worker_message, sizeof sb_worker_message, "%s", o ? "" : err[0] ? err : "SimBrief fetch failed");
    sb_worker_done = 1;
    pthread_mutex_unlock(&sb_lock);
    return NULL;
}

static void join_worker(void)
{
    if (!sb_thread_running) return;
    pthread_join(sb_thread, NULL);
    sb_thread_running = 0;
}

/* ---- API ------------------------------------------------------------------------------------------------ */
void a380x_simbrief_init(const char *prefs_file)
{
    FILE *f;
    char line[96];
    snprintf(sb_prefs, sizeof sb_prefs, "%s", prefs_file ? prefs_file : "");
    sb_id[0] = 0;
#if !defined(_WIN32)
    if (!sb_curl_ready) sb_curl_ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
#endif
    if (!sb_prefs[0] || !(f = fopen(sb_prefs, "r"))) return;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, "pilot_id ", 9)) {
            line[strcspn(line, "\r\n")] = 0;
            if (valid_id(line + 9)) memcpy(sb_id, line + 9, strlen(line + 9) + 1);   /* valid_id: shorter than sb_id */
        }
    fclose(f);
}

void a380x_simbrief_shutdown(void)
{
    sb_abort = 1;
    join_worker();
    sb_abort = 0;
    pthread_mutex_lock(&sb_lock);
    if (sb_pending) { a380x_ofp_free(sb_pending); free(sb_pending); sb_pending = NULL; }
    sb_worker_done = 0;
    pthread_mutex_unlock(&sb_lock);
    if (sb_ofp) { a380x_ofp_free(sb_ofp); free(sb_ofp); sb_ofp = NULL; }
    sb_status = A380X_SB_IDLE;
#if !defined(_WIN32)
    if (sb_curl_ready) { curl_global_cleanup(); sb_curl_ready = 0; }
#endif
}

int a380x_simbrief_set_pilot_id(const char *id)
{
    FILE *f;
    if (!valid_id(id)) return 0;
    snprintf(sb_id, sizeof sb_id, "%s", id);
    if (sb_prefs[0] && (f = fopen(sb_prefs, "w"))) {
        fprintf(f, "pilot_id %s\n", sb_id);
        fclose(f);
    }
    return 1;
}

const char *a380x_simbrief_pilot_id(void) { return sb_id; }

int a380x_simbrief_fetch(void)
{
    char *arg;
    if (!sb_id[0]) { snprintf(sb_message, sizeof sb_message, "No SimBrief pilot ID"); sb_status = A380X_SB_FAILED; return 0; }
    if (sb_status == A380X_SB_BUSY) return 0;
    join_worker();   /* a finished worker not yet joined */
    if (!(arg = (char *)malloc(strlen(sb_id) + 1))) return 0;
    strcpy(arg, sb_id);
    sb_worker_done = 0;
    if (pthread_create(&sb_thread, NULL, worker, arg) != 0) {
        free(arg);
        snprintf(sb_message, sizeof sb_message, "SimBrief fetch could not start");
        sb_status = A380X_SB_FAILED;
        return 0;
    }
    sb_thread_running = 1;
    sb_message[0] = 0;
    sb_status = A380X_SB_BUSY;
    return 1;
}

A380XSimbriefStatus a380x_simbrief_poll(void)
{
    A380XOfp *o = NULL;
    int done;
    if (sb_status != A380X_SB_BUSY) return sb_status;
    pthread_mutex_lock(&sb_lock);
    done = sb_worker_done;
    if (done) {
        o = sb_pending;
        sb_pending = NULL;
        sb_worker_done = 0;
        snprintf(sb_message, sizeof sb_message, "%s", sb_worker_message);
    }
    pthread_mutex_unlock(&sb_lock);
    if (!done) return sb_status;
    join_worker();
    if (o) {
        if (sb_ofp) { a380x_ofp_free(sb_ofp); free(sb_ofp); }
        sb_ofp = o;
        ++sb_revision;
        sb_status = A380X_SB_DONE;
    } else sb_status = A380X_SB_FAILED;
    return sb_status;
}

A380XSimbriefStatus a380x_simbrief_status(void) { return sb_status; }
const A380XOfp *a380x_simbrief_ofp(void) { return sb_ofp; }
unsigned a380x_simbrief_revision(void) { return sb_revision; }
const char *a380x_simbrief_message(void) { return sb_message; }

static int sb_uplink_posted;
void a380x_simbrief_post_uplink(void) { sb_uplink_posted = 1; }
int a380x_simbrief_take_uplink(void)
{
    int posted = sb_uplink_posted;
    sb_uplink_posted = 0;
    return posted;
}
