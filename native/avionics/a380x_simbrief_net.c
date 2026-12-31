/* SPDX-License-Identifier: GPL-3.0-or-later
 * SimBrief fetch: see a380x_simbrief_net.h. */
#include "a380x_simbrief_net.h"
#include "a380x_prefs_file.h"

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
#define WEB_HOST "api.flybywiresim.com"   /* FlyByWire's public API: METAR / TAF / ATIS / controllers, on the pilot's request */
#define WEB_MAX_BYTES (1024u * 1024u)
#define WEB_SLOTS 3

typedef struct { char *data; size_t len, cap, max; } Buf;

static pthread_mutex_t sb_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t sb_thread;
static int sb_thread_running;            /* main thread: a worker was started and not joined */
static volatile int sb_abort;
static char sb_prefs[1200], sb_id[48], sb_fetching[48], sb_message[160];
static A380XSimbriefStatus sb_status;
static A380XOfp *sb_ofp, *sb_pending;   /* sb_pending / sb_worker_done / sb_worker_message: under sb_lock */
static int sb_worker_done;
static char sb_worker_message[160];
static char *sb_raw, *sb_pending_raw;      /* SimBrief's JSON text of sb_ofp / sb_pending (the flyPad page parses it itself) */
static size_t sb_raw_len, sb_pending_raw_len;
static int sb_checking;                    /* the running or last fetch only checks an ID; written while no worker runs */
static char *sb_checked;                   /* ... and its answer */
static size_t sb_checked_len;
static unsigned sb_revision;
#if !defined(_WIN32)
static int sb_curl_ready;
#endif

static int buf_add(Buf *b, const void *p, size_t n)
{
    if (b->len + n + 1 > (b->max ? b->max : SB_MAX_BYTES)) return 0;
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

/* ---- HTTP GET https://<host><path> ------------------------------------------------------------------- */
#if defined(A380X_NET_OFFLINE)
/* Test builds (tools/efb_session.m): no network. The answer is the file $A380X_NET_OFFLINE/<host><path>, with every
 * character that does not belong in a file name written as '_'; without that file the request fails. */
static int http_get(const char *host, const char *path, Buf *b, long *status, char *err, size_t errn)
{
    const char *dir = getenv("A380X_NET_OFFLINE");
    char name[1200], chunk[4096];
    size_t n, i, at;
    FILE *f;
    snprintf(name, sizeof name, "%s/", dir ? dir : ".");
    at = strlen(name);
    snprintf(name + at, sizeof name - at, "%s%s", host, path);
    for (i = at; name[i]; ++i) if (!isalnum((unsigned char)name[i]) && !strchr("._-", name[i])) name[i] = '_';
    *status = 0;
    if (!(f = fopen(name, "rb"))) {
        snprintf(err, errn, "No connection to %s (offline test)", strcmp(host, SB_HOST) ? host : "SimBrief");
        return 0;
    }
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) if (!buf_add(b, chunk, n)) break;
    fclose(f);
    *status = 200;
    return 1;
}
#elif defined(_WIN32)
/* The requests that run. WinHTTP's calls wait for the server; closing the request from another thread ends them, so that
 * X-Plane does not stand still for the timeouts when it quits or changes the aircraft (a380x_simbrief_shutdown). */
static HINTERNET net_request[1 + WEB_SLOTS];
static void net_request_open(HINTERNET r)
{
    int i;
    pthread_mutex_lock(&sb_lock);
    for (i = 0; i < 1 + WEB_SLOTS; ++i) if (!net_request[i]) { net_request[i] = r; break; }
    pthread_mutex_unlock(&sb_lock);
}
static void net_request_close(HINTERNET r)
{
    int i, open = 0;
    pthread_mutex_lock(&sb_lock);
    for (i = 0; i < 1 + WEB_SLOTS; ++i) if (net_request[i] == r) { net_request[i] = NULL; open = 1; }
    pthread_mutex_unlock(&sb_lock);
    if (open) WinHttpCloseHandle(r);      /* else net_cancel has closed it */
}
/* sb_abort is set: a request that gets its answer ends by itself within a moment. Only one that hangs in a WinHTTP call is
 * closed: between two calls that is not allowed. */
static void net_cancel(void)
{
    int i, wait, open = 1;
    for (wait = 0; open && wait <= 20; ++wait) {
        if (wait) Sleep(100);
        open = 0;
        pthread_mutex_lock(&sb_lock);
        for (i = 0; i < 1 + WEB_SLOTS; ++i) {
            if (!net_request[i]) continue;
            open = 1;
            if (wait == 20) { WinHttpCloseHandle(net_request[i]); net_request[i] = NULL; }
        }
        pthread_mutex_unlock(&sb_lock);
    }
}
static int http_get(const char *host, const char *path, Buf *b, long *status, char *err, size_t errn)
{
    HINTERNET s = NULL, c = NULL, r = NULL;
    wchar_t wpath[512], whost[96];
    DWORD code = 0, size = sizeof code, avail = 0, got = 0;
    int ok = 0;
    char chunk[16384];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 512) || !MultiByteToWideChar(CP_UTF8, 0, host, -1, whost, 96)) {
        snprintf(err, errn, "bad request");
        return 0;
    }
    s = WinHttpOpen(L"A380X-XP12", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (s) WinHttpSetTimeouts(s, 15000, 15000, 30000, 45000);
    if (s) c = WinHttpConnect(s, whost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (c) r = WinHttpOpenRequest(c, L"GET", wpath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (r) net_request_open(r);           /* before sb_abort is read: net_cancel either finds it or has set sb_abort */
    if (r && !sb_abort && WinHttpSendRequest(r, L"Accept: application/json\r\n", (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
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
    if (!ok) snprintf(err, errn, "No connection to %s (WinHTTP error %lu)", strcmp(host, SB_HOST) ? host : "SimBrief", (unsigned long)GetLastError());
    *status = (long)code;
    if (r) net_request_close(r);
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
static int http_get(const char *host, const char *path, Buf *b, long *status, char *err, size_t errn)
{
    char url[640];
    CURL *h = curl_easy_init();
    struct curl_slist *hdr = NULL;
    CURLcode rc;
    const char *who = strcmp(host, SB_HOST) ? host : "SimBrief";
    if (!h) { snprintf(err, errn, "No connection to %s (curl)", who); return 0; }
    snprintf(url, sizeof url, "https://%s%s", host, path);
    hdr = curl_slist_append(hdr, "Accept: application/json");
    curl_easy_setopt(h, CURLOPT_URL, url);
    curl_easy_setopt(h, CURLOPT_HTTPHEADER, hdr);
    curl_easy_setopt(h, CURLOPT_USERAGENT, "A380X-XP12");
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(h, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(h, CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
#if defined(__APPLE__)
    curl_easy_setopt(h, CURLOPT_QUICK_EXIT, 1L);   /* the end does not wait for a dead name server (why only here: a380x_acars_net.c) */
#endif
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, curl_write);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, b);
    curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, curl_progress);
    rc = curl_easy_perform(h);
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, status);
    if (rc != CURLE_OK) snprintf(err, errn, "No connection to %s (%s)", who, curl_easy_strerror(rc));
    curl_slist_free_all(hdr);
    curl_easy_cleanup(h);
    return rc == CURLE_OK;
}
#endif

static void *worker(void *arg)
{
    char path[256], err[160] = "";
    const char *id = (const char *)arg;
    Buf b = {0, 0, 0, 0};
    long status = 0;
    A380XOfp *o = NULL;
    int ok;
    snprintf(path, sizeof path, "/api/xml.fetcher.php?%s=%s&json=1&client=" SB_CLIENT, all_digits(id) ? "userid" : "username", id);
    ok = http_get(SB_HOST, path, &b, &status, err, sizeof err);
    if (ok && sb_checking) {       /* the page reads SimBrief's own words: a user without a flight plan is a user too */
        ok = b.len && b.data[0] == '{';
        if (!ok) snprintf(err, sizeof err, "SimBrief refused the request (HTTP %ld)", status);
    } else if (ok) {
        o = (A380XOfp *)calloc(1, sizeof *o);
        if (o && !a380x_ofp_parse(b.data, b.len, o, err, sizeof err)) {
            free(o);
            o = NULL;
            if (status != 200 && !strncmp(err, "SimBrief reply is not", 21))
                snprintf(err, sizeof err, "SimBrief refused the request (HTTP %ld): check the pilot ID", status);
        }
        ok = o != NULL;
    }
    if (!ok) { free(b.data); b.data = NULL; b.len = 0; }
    free(arg);
    pthread_mutex_lock(&sb_lock);
    sb_pending = o;
    free(sb_pending_raw);
    sb_pending_raw = b.data;
    sb_pending_raw_len = b.len;
    snprintf(sb_worker_message, sizeof sb_worker_message, "%s", ok ? "" : err[0] ? err : "SimBrief fetch failed");
    sb_worker_done = 1;
    pthread_mutex_unlock(&sb_lock);
    return NULL;
}

/* ---- Text for the flyPad page: GETs of FlyByWire's public API, one at a time per tablet ------------------ */
typedef struct {
    pthread_t thread;
    int running;          /* main thread: a worker was started and not joined */
    int state;            /* main thread: 0 idle, 1 busy, 2 done, 3 failed */
    int worker_done, worker_ok;   /* under sb_lock */
    char path[128], error[120];
    Buf body;
} WebSlot;
static WebSlot web[WEB_SLOTS];

static int web_path_ok(const char *path)
{
    static const char *const allowed[] = {"/metar", "/taf", "/atis", "/api/v1/atc"};
    size_t n = path ? strlen(path) : 0, i, k;
    if (n < 4 || n >= sizeof web[0].path) return 0;
    for (i = 0; i < n; ++i)
        if (!isalnum((unsigned char)path[i]) && !strchr("/?=&._-", path[i])) return 0;
    if (strstr(path, "..") || strstr(path, "//")) return 0;
    for (k = 0; k < sizeof allowed / sizeof allowed[0]; ++k) {
        size_t m = strlen(allowed[k]);
        if (!strncmp(path, allowed[k], m) && (path[m] == 0 || path[m] == '/' || path[m] == '?')) return 1;
    }
    return 0;
}

static void *web_worker(void *arg)
{
    WebSlot *w = (WebSlot *)arg;
    Buf b = {0, 0, 0, WEB_MAX_BYTES};
    char err[120] = "";
    long status = 0;
    int ok = http_get(WEB_HOST, w->path, &b, &status, err, sizeof err);
    if (ok && status != 200) {
        ok = 0;
        snprintf(err, sizeof err, status == 404 ? "Not found" : "The service answered HTTP %ld", status);
    }
    if (ok && !b.len) { ok = 0; snprintf(err, sizeof err, "Empty answer"); }
    pthread_mutex_lock(&sb_lock);
    free(w->body.data);
    w->body = b;
    if (!ok) { free(w->body.data); memset(&w->body, 0, sizeof w->body); }
    snprintf(w->error, sizeof w->error, "%s", ok ? "" : err[0] ? err : "Request failed");
    w->worker_ok = ok;
    w->worker_done = 1;
    pthread_mutex_unlock(&sb_lock);
    return NULL;
}

static void web_join(WebSlot *w)
{
    if (!w->running) return;
    pthread_join(w->thread, NULL);
    w->running = 0;
}

int a380x_web_get(int slot, const char *path)
{
    WebSlot *w;
    if (slot < 0 || slot >= WEB_SLOTS || !web_path_ok(path)) return 0;
    w = &web[slot];
    if (w->state == 1) return 0;   /* one request at a time */
    web_join(w);
    free(w->body.data);
    memset(&w->body, 0, sizeof w->body);
    snprintf(w->path, sizeof w->path, "%s", path);
    w->worker_done = w->worker_ok = 0;
    w->error[0] = 0;
    if (pthread_create(&w->thread, NULL, web_worker, w) != 0) return 0;
    w->running = 1;
    w->state = 1;
    return 1;
}

int a380x_web_poll(int slot, const char **data, size_t *size, const char **error)
{
    WebSlot *w;
    int done;
    if (slot < 0 || slot >= WEB_SLOTS) return 0;
    w = &web[slot];
    if (w->state == 1) {
        pthread_mutex_lock(&sb_lock);
        done = w->worker_done;
        pthread_mutex_unlock(&sb_lock);
        if (!done) return 0;
        web_join(w);
        w->state = w->worker_ok ? 2 : 3;
    }
    if (w->state == 2) { if (data) *data = w->body.data; if (size) *size = w->body.len; return 1; }
    if (w->state == 3) { if (error) *error = w->error; return -1; }
    return 0;
}

void a380x_web_free(int slot)
{
    WebSlot *w;
    if (slot < 0 || slot >= WEB_SLOTS) return;
    w = &web[slot];
    if (w->state == 1) return;     /* still running: its answer is dropped by the next a380x_web_get / shutdown */
    free(w->body.data);
    memset(&w->body, 0, sizeof w->body);
    w->state = 0;
}

static void web_shutdown(void)
{
    int i;
    for (i = 0; i < WEB_SLOTS; ++i) {
        web_join(&web[i]);         /* sb_abort is set: the transfer stops */
        free(web[i].body.data);
        memset(&web[i], 0, sizeof web[i]);
    }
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
#if defined(_WIN32) && !defined(A380X_NET_OFFLINE)
    net_cancel();
#endif
    join_worker();
    web_shutdown();
    sb_abort = 0;                  /* not before: the weather requests stop by it as well */
    pthread_mutex_lock(&sb_lock);
    if (sb_pending) { a380x_ofp_free(sb_pending); free(sb_pending); sb_pending = NULL; }
    free(sb_pending_raw);
    sb_pending_raw = NULL;
    sb_pending_raw_len = 0;
    sb_worker_done = 0;
    pthread_mutex_unlock(&sb_lock);
    if (sb_ofp) { a380x_ofp_free(sb_ofp); free(sb_ofp); sb_ofp = NULL; }
    free(sb_raw);
    sb_raw = NULL;
    sb_raw_len = 0;
    free(sb_checked);
    sb_checked = NULL;
    sb_checked_len = 0;
    sb_checking = 0;
    sb_status = A380X_SB_IDLE;
#if !defined(_WIN32)
    if (sb_curl_ready) { curl_global_cleanup(); sb_curl_ready = 0; }
#endif
}

int a380x_simbrief_set_pilot_id(const char *id)
{
    char part[1210];
    FILE *f;
    if (!id || (id[0] && !valid_id(id))) return 0;
    snprintf(sb_id, sizeof sb_id, "%s", id);
    if (sb_prefs[0] && (f = a380x_prefs_begin(sb_prefs, part, sizeof part))) {
        if (sb_id[0]) fprintf(f, "pilot_id %s\n", sb_id);
        a380x_prefs_end(f, sb_prefs, part);
    }
    return 1;
}

const char *a380x_simbrief_pilot_id(void) { return sb_id; }

static int fetch_start(const char *id, int check)
{
    char *arg;
    if (sb_status == A380X_SB_BUSY) return 0;
    if (!valid_id(id)) {
        snprintf(sb_message, sizeof sb_message, id && id[0] ? "This SimBrief ID is not valid" : "No SimBrief pilot ID");
        sb_status = A380X_SB_FAILED;
        return 0;
    }
    join_worker();   /* a finished worker not yet joined */
    if (!(arg = (char *)malloc(strlen(id) + 1))) return 0;
    strcpy(arg, id);
    snprintf(sb_fetching, sizeof sb_fetching, "%s", id);
    sb_checking = check;
    if (check) { free(sb_checked); sb_checked = NULL; sb_checked_len = 0; }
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

int a380x_simbrief_fetch_for(const char *id) { return fetch_start(id, 0); }
int a380x_simbrief_fetch(void) { return a380x_simbrief_fetch_for(sb_id); }
int a380x_simbrief_check(const char *id) { return fetch_start(id, 1); }
const char *a380x_simbrief_checked(size_t *size)
{
    if (size) *size = sb_checked_len;
    return sb_checked;
}
const char *a380x_simbrief_fetching(void) { return sb_fetching; }
int a380x_simbrief_checking(void) { return sb_checking; }

A380XSimbriefStatus a380x_simbrief_poll(void)
{
    A380XOfp *o = NULL;
    char *raw = NULL;
    size_t raw_len = 0;
    int done;
    if (sb_status != A380X_SB_BUSY) return sb_status;
    pthread_mutex_lock(&sb_lock);
    done = sb_worker_done;
    if (done) {
        o = sb_pending;
        sb_pending = NULL;
        raw = sb_pending_raw;
        raw_len = sb_pending_raw_len;
        sb_pending_raw = NULL;
        sb_pending_raw_len = 0;
        sb_worker_done = 0;
        snprintf(sb_message, sizeof sb_message, "%s", sb_worker_message);
    }
    pthread_mutex_unlock(&sb_lock);
    if (!done) return sb_status;
    join_worker();
    if (sb_checking) {              /* the plan taken in before stays */
        sb_checked = raw;
        sb_checked_len = raw_len;
        sb_status = !raw ? A380X_SB_FAILED : sb_ofp ? A380X_SB_DONE : A380X_SB_IDLE;
    } else if (o) {
        if (sb_ofp) { a380x_ofp_free(sb_ofp); free(sb_ofp); }
        sb_ofp = o;
        free(sb_raw);
        sb_raw = raw;
        sb_raw_len = raw_len;
        ++sb_revision;
        sb_status = A380X_SB_DONE;
    } else {
        free(raw);
        sb_status = A380X_SB_FAILED;
    }
    return sb_status;
}

A380XSimbriefStatus a380x_simbrief_status(void) { return sb_status; }
const A380XOfp *a380x_simbrief_ofp(void) { return sb_ofp; }
unsigned a380x_simbrief_revision(void) { return sb_revision; }
const char *a380x_simbrief_message(void) { return sb_message; }
const char *a380x_simbrief_raw(size_t *size)
{
    if (size) *size = sb_ofp && sb_raw ? sb_raw_len : 0;
    return sb_ofp ? sb_raw : NULL;
}

static int sb_uplink_posted;
void a380x_simbrief_post_uplink(void) { sb_uplink_posted = 1; }
int a380x_simbrief_take_uplink(void)
{
    int posted = sb_uplink_posted;
    sb_uplink_posted = 0;
    return posted;
}
