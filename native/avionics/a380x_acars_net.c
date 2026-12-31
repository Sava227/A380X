/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "a380x_acars_net.h"
#include "a380x_cpdlc.h"
#include <ctype.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(A380X_NET_OFFLINE)                            /* the checks: never the internet */
#elif defined(_WIN32)
#include <windows.h>
#include <winhttp.h>
#else
#include <curl/curl.h>
#endif

#define ACN_PATH "/acars/system/connect.html"
#define ACN_QUEUE 8
#define ACN_INBOX 64                                      /* more than the core keeps (CPD_RECORD) */
#define ACN_MAX_BYTES (256u * 1024u)

typedef struct { const char *host; int port, tls, post, code; } Provider;
static const Provider providers[ACN_PROVIDERS] = {
    {0, 0, 0, 0, 0},
    {"www.hoppie.nl", 443, 1, 1, 1},
    {"acars.sayintentions.ai", 443, 1, 0, 1},              /* GET: the only way FlyByWire's client uses it */
    {"localhost", 57698, 0, 0, 0},                         /* BeyondATC on this computer, no code */
};
typedef struct { unsigned ticket, session; int ping, tries; double due; char to[12], type[8], *packet; } Job;
typedef struct { char *data; size_t len; } Body;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static pthread_t thread;
static int running, stop, enabled;                         /* everything from here on: under lock */
static atomic_int abort_now;                               /* also read without the lock, inside a transfer */
static AcnProvider provider;
static char code[80], callsign[12];
static unsigned session, next_ticket, seed;
static int active, first_poll, failures;                   /* active: the crew has used the link in this session */
static double next_request, next_poll, fast_until;
static Job queue[ACN_QUEUE];
static int queued;
static AcnResult results[2 * ACN_QUEUE];
static int nresults;
static AcnMessage inbox[ACN_INBOX];                        /* a ring: the main thread waits for the lock while a full one is filled */
static int ninbox, first_in;
static AcnStatus status = {ACN_OFF, 0, 1, ""};
#if defined(A380X_ACARS_TEST)
static const char *test_url;                               /* http://127.0.0.1:port of the fake server */
static double speed = 1;                                   /* this many times faster */
#else
static const double speed = 1;
#endif

static double clock_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return ((double)t.tv_sec + 1e-9 * (double)t.tv_nsec) * speed; }
double acn_poll_interval(unsigned *s, int fast)
{
    *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5;         /* xorshift: any value but 0 */
    return fast ? 20 + (double)(*s % 3000) / 1000 : 45 + (double)(*s % 30001) / 1000;
}
int acn_code_ok(const char *s)
{
    size_t i, n = s ? strlen(s) : 0;
    if (n < 4 || n >= sizeof code) return 0;
    for (i = 0; i < n; ++i) if (!isalnum((unsigned char)s[i]) && !strchr("._~-", s[i])) return 0;
    return 1;
}
static char *escape(char *o, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    for (; *s; ++s) {
        unsigned char ch = (unsigned char)*s;
        if (isalnum(ch) || strchr("-_.~", ch)) *o++ = (char)ch;
        else { *o++ = '%'; *o++ = hex[ch >> 4]; *o++ = hex[ch & 15]; }
    }
    *o = 0;
    return o;
}
char *acn_form(const char *logon, const char *from, const char *to, const char *type, const char *packet)
{
    const char *part[10] = {"logon=", logon, "&from=", from, "&to=", to, "&type=", type, "&packet=", packet};
    size_t n = 1, i;
    char *out, *o;
    for (i = 0; i < 10; ++i) n += strlen(part[i]) * (i & 1 ? 3 : 1);
    if (!(o = out = (char *)malloc(n))) return NULL;
    for (i = 0; i < 10; ++i) {
        if (i & 1) o = escape(o, part[i]);
        else { memcpy(o, part[i], strlen(part[i]) + 1); o += strlen(part[i]); }
    }
    return out;
}
static int body_add(Body *b, const void *p, size_t n)
{
    char *d;
    if (b->len + n + 1 > ACN_MAX_BYTES || !(d = (char *)realloc(b->data, b->len + n + 1))) return 0;
    memcpy(d + b->len, p, n);
    b->data = d;
    b->len += n;
    d[b->len] = 0;
    return 1;
}

/* ---- one request ---------------------------------------------------------------------------------------------- */
#if defined(A380X_NET_OFFLINE)
static int http(const Provider *p, const char *form, Body *b, long *code_out, char *err, size_t errn)
{
    (void)p; (void)form; (void)b; (void)code_out; (void)body_add;
    snprintf(err, errn, "No connection (offline check)");
    return 0;
}
#elif defined(_WIN32)
static HINTERNET open_request;                             /* under lock */
static int http(const Provider *p, const char *form, Body *b, long *code_out, char *err, size_t errn)
{
    HINTERNET s = NULL, c = NULL, r = NULL;
    DWORD st = 0, size = sizeof st, avail = 0, got = 0, never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    double end = clock_s() + 30;                           /* in all, as with libcurl: WinHTTP's own limits are for each step */
    wchar_t *path = NULL, host[96];
    char chunk[8192], *text = NULL;
    size_t n = strlen(form) + sizeof ACN_PATH + 2;
    int ok = 0, mine;
    if ((text = (char *)malloc(n)) && (path = (wchar_t *)malloc(n * sizeof *path)) && MultiByteToWideChar(CP_UTF8, 0, p->host, -1, host, 96)) {
        snprintf(text, n, "%s%s%s", ACN_PATH, p->post ? "" : "?", p->post ? "" : form);
        if (MultiByteToWideChar(CP_UTF8, 0, text, -1, path, (int)n))
            s = WinHttpOpen(L"A380X-XP12", p->tls ? WINHTTP_ACCESS_TYPE_DEFAULT_PROXY : WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (s) WinHttpSetTimeouts(s, 15000, 15000, 15000, 30000);
        if (s) c = WinHttpConnect(s, host, (INTERNET_PORT)p->port, 0);
        if (c) r = WinHttpOpenRequest(c, p->post ? L"POST" : L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, p->tls ? WINHTTP_FLAG_SECURE : 0);
        pthread_mutex_lock(&lock); open_request = r; pthread_mutex_unlock(&lock);
        /* the code goes to this host only: no redirection, or no request. abort_now before every call: acn_shutdown closes the handle */
        if (r && WinHttpSetOption(r, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never) &&
            !abort_now && WinHttpSendRequest(r, L"Accept: text/plain\r\nContent-Type: application/x-www-form-urlencoded\r\n", (DWORD)-1L,
                                                  p->post ? (LPVOID)form : WINHTTP_NO_REQUEST_DATA, p->post ? (DWORD)strlen(form) : 0, p->post ? (DWORD)strlen(form) : 0, 0) &&
            !abort_now && WinHttpReceiveResponse(r, NULL) &&
            !abort_now && WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &size, WINHTTP_NO_HEADER_INDEX)) {
            while (!abort_now && clock_s() < end && WinHttpQueryDataAvailable(r, &avail)) {
                if (!avail) { ok = 1; break; }             /* only now it is the whole answer */
                if (avail > sizeof chunk) avail = sizeof chunk;
                if (abort_now || !WinHttpReadData(r, chunk, avail, &got) || !body_add(b, chunk, got)) break;
            }
        }
    }
    if (!ok) snprintf(err, errn, "No connection to %s (WinHTTP error %lu)", p->host, (unsigned long)GetLastError());
    *code_out = (long)st;
    pthread_mutex_lock(&lock); mine = open_request == r; open_request = NULL; pthread_mutex_unlock(&lock);
    if (r && mine) WinHttpCloseHandle(r);                  /* else acn_shutdown has closed it */
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    free(path);
    free(text);
    return ok;
}
#else
static size_t on_data(char *p, size_t size, size_t n, void *user) { return body_add((Body *)user, p, size * n) ? size * n : 0; }
static int on_progress(void *u, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) { (void)u; (void)a; (void)b; (void)c; (void)d; return abort_now; }
static int http(const Provider *p, const char *form, Body *b, long *code_out, char *err, size_t errn)
{
    CURL *h = curl_easy_init();
    struct curl_slist *hdr = curl_slist_append(NULL, "Accept: text/plain");
    size_t n = strlen(form) + 160;
    char *url = (char *)malloc(n);
    CURLcode rc = CURLE_FAILED_INIT;
    if (h && url) {
        snprintf(url, n, "%s://%s:%d%s%s%s", p->tls ? "https" : "http", p->host, p->port, ACN_PATH, p->post ? "" : "?", p->post ? "" : form);
#if defined(A380X_ACARS_TEST)
        if (test_url) snprintf(url, n, "%s%s%s%s", test_url, ACN_PATH, p->post ? "" : "?", p->post ? "" : form);
        if (getenv("A380X_ACARS_TEST_CA")) curl_easy_setopt(h, CURLOPT_CAINFO, getenv("A380X_ACARS_TEST_CA"));
#endif
        curl_easy_setopt(h, CURLOPT_URL, url);
        curl_easy_setopt(h, CURLOPT_HTTPHEADER, hdr);
        curl_easy_setopt(h, CURLOPT_USERAGENT, "A380X-XP12");
        curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 0L);   /* the code goes to this host only */
        curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, p->tls && url[4] == 's' ? "https" : "http");
        if (!p->tls) curl_easy_setopt(h, CURLOPT_PROXY, "");
        if (p->post) curl_easy_setopt(h, CURLOPT_POSTFIELDS, form);
        curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT_MS, (long)(15000 / speed));
        curl_easy_setopt(h, CURLOPT_TIMEOUT_MS, (long)(30000 / speed));
        curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
#if defined(__APPLE__)
        /* the end does not wait for a name server that does not answer. A thread stays behind in libcurl then: macOS never
         * unloads that library, Linux could together with the plugin */
        curl_easy_setopt(h, CURLOPT_QUICK_EXIT, 1L);
#endif
        curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, on_data);
        curl_easy_setopt(h, CURLOPT_WRITEDATA, b);
        curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, on_progress);
        rc = curl_easy_perform(h);
        curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, code_out);
    }
    if (rc != CURLE_OK) snprintf(err, errn, "No connection to %s (%s)", p->host, curl_easy_strerror(rc));
    curl_slist_free_all(hdr);
    if (h) curl_easy_cleanup(h);
    free(url);
    return rc == CURLE_OK;
}
#endif

/* ---- state, under lock ------------------------------------------------------------------------------------------ */
static void set_state(AcnState s, const char *text)
{
    if (status.state == s && !strcmp(status.text, text)) return;
    status.state = s;
    snprintf(status.text, sizeof status.text, "%s", text);
    ++status.revision;
}
static void give_result(unsigned ticket, int ok, const char *text)
{
    AcnResult *r;
    if (nresults == 2 * ACN_QUEUE) { memmove(results, results + 1, sizeof results[0] * (size_t)--nresults); }
    r = &results[nresults++];
    r->ticket = ticket; r->ok = ok;
    snprintf(r->text, sizeof r->text, "%s", text);
}
static void drop_job(int i) { free(queue[i].packet); memmove(&queue[i], &queue[i + 1], sizeof queue[0] * (size_t)(--queued - i)); }
static void flush_queue(const char *why) { while (queued) { give_result(queue[0].ticket, 0, why); drop_job(0); } }
static void rest(double s) { double t = clock_s() + s; if (t > next_poll) next_poll = t; }

static int holds_code(const char *s)                       /* a service may repeat what it was sent */
{
    size_t i, n = strlen(code);
    for (; n && *s; ++s) {
        for (i = 0; i < n && tolower((unsigned char)s[i]) == tolower((unsigned char)code[i]); ++i) {}
        if (i == n) return 1;
    }
    return 0;
}
/* What an answer means. *text: for the ticket. Returns 1 ok, 0 refused for good, -1 try again. */
static int judge(int sent, long http_code, const char *neterr, const Body *b, const char **messages, char *text, size_t n)
{
    char err[96], low[96];
    size_t i;
    *messages = NULL;
    if (sent && http_code == 200 && cpd_reply(b->data, messages, err, sizeof err)) {
        failures = 0;
        set_state(ACN_ONLINE, "");
        text[0] = 0;
        return 1;
    }
    if (!sent) snprintf(err, sizeof err, "%s", neterr);
    else if (http_code != 200) snprintf(err, sizeof err, "The service answered HTTP %ld", http_code);
    for (i = 0; err[i] && i + 1 < sizeof low; ++i) low[i] = (char)tolower((unsigned char)err[i]);
    low[i] = 0;
    if (sent && http_code == 200 && b->data && holds_code(b->data)) snprintf(err, sizeof err, "The service refused the %s", strstr(low, "logon") ? "logon code" : "request");
    snprintf(text, n, "%s", err);
    if (sent && http_code == 200) {
        if (strstr(low, "in use")) { failures = 0; set_state(ACN_CALLSIGN, err); rest(100); return 0; }      /* locked for 100 s */
        if (strstr(low, "logon")) { set_state(ACN_BAD_CODE, err); active = 0; return 0; }                    /* never ask again with it */
        if (strcmp(low, "unexpected answer")) { failures = 0; return 0; }
    }
    if (++failures >= 3) set_state(ACN_LOST, err);
    return -1;
}

static void *worker(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&lock);
    while (!stop) {
        double now = clock_s(), until = now + 3600;
        Provider p = providers[provider];
        Job job = {0};
        Body b = {0, 0};
        char *form, neterr[96] = "", text[96];
        const char *messages;
        unsigned this_session = session;
        long http_code = 0;
        int i, take = -1, poll, sent, verdict;
        for (i = 0; i < queued && take < 0; ++i) {         /* a ping may go before the first poll, a message not */
            double due = queue[i].due > next_request ? queue[i].due : next_request;
            if (!queue[i].ping && first_poll) continue;
            if (due <= now) take = i; else if (due < until) until = due;
        }
        poll = take < 0 && active && callsign[0] && now >= next_request && now >= next_poll;
        if (take < 0 && active && !poll) { double due = next_poll > next_request ? next_poll : next_request; if (due < until) until = due; }
        if (!p.host || !enabled || (take < 0 && !poll)) {
            struct timespec ts;
            double s = !p.host || !enabled ? 1 : (until - now) / speed;
            if (s > 1) s = 1;                              /* the wall clock may jump: look again at least every second */
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += (time_t)s;
            ts.tv_nsec += (long)((s - (double)(time_t)s) * 1e9) + 1000000;
            if (ts.tv_nsec >= 1000000000) { ts.tv_nsec -= 1000000000; ++ts.tv_sec; }
            pthread_cond_timedwait(&wake, &lock, &ts);
            continue;
        }
        if (take >= 0) { job = queue[take]; form = acn_form(p.code ? code : "", job.ping && !callsign[0] ? "A380X" : callsign, job.ping ? "SERVER" : job.to, job.type, job.packet); }
        else form = acn_form(p.code ? code : "", callsign, "SERVER", "poll", "");
        status.busy = 1;
        pthread_mutex_unlock(&lock);
        sent = form && http(&p, form, &b, &http_code, neterr, sizeof neterr);
        free(form);
        pthread_mutex_lock(&lock);
        status.busy = 0;
        now = clock_s();
        next_request = now + 2;                            /* never many requests within two seconds */
        if (this_session != session) { free(b.data); continue; }       /* the queue was emptied with the old session */
        verdict = judge(sent, http_code, neterr, &b, &messages, text, sizeof text);
        if (!enabled) set_state(ACN_OFF, "");               /* switched off meanwhile: its messages still count */
        if (take >= 0) {
            for (i = 0; i < queued && queue[i].ticket != job.ticket; ++i) {}
            if (i < queued) {
                if (verdict < 0 && ++queue[i].tries < 3) queue[i].due = now + 5;
                else {
                    if (job.ping && verdict == 1 && messages) { while (isspace((unsigned char)*messages) || *messages == '{') ++messages; snprintf(text, sizeof text, "%.*s", (int)strcspn(messages, "}\n"), messages); }
                    give_result(job.ticket, verdict == 1, text);
                    drop_job(i);
                }
            }
        } else {
            double pause = acn_poll_interval(&seed, now < fast_until);
            if (verdict == 1) {
                static char body[CPD_TEXT];
                AcnMessage m;
                while ((messages = cpd_reply_next(messages, m.from, m.type, body, sizeof body))) {
                    if (first_poll || !m.type[0] || !m.from[0]) continue;      /* what waited from an earlier session is old */
                    snprintf(m.text, sizeof m.text, "%s", body);
                    if (ninbox == ACN_INBOX) { first_in = (first_in + 1) % ACN_INBOX; --ninbox; }
                    inbox[(first_in + ninbox++) % ACN_INBOX] = m;
                }
                first_poll = 0;
            } else if (first_poll && queued && verdict < 0 && failures < 3) pause = 5;     /* the crew waits for the first contact */
            else if (first_poll) { flush_queue(text); if (verdict < 0) failures = 0; }
            if (now + pause > next_poll || verdict != 0) next_poll = now + pause > next_poll ? now + pause : next_poll;
        }
        free(b.data);
        if (status.state == ACN_BAD_CODE) flush_queue(status.text);
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

/* ---- main thread -------------------------------------------------------------------------------------------------- */
static void new_session(void)
{
    ++session;
    flush_queue("Cancelled");
    ninbox = 0;
    active = failures = 0;
    first_poll = 1;
    next_poll = fast_until = 0;
    set_state(provider == ACN_NONE || !enabled ? ACN_OFF : ACN_READY, "");
    pthread_cond_signal(&wake);
}
int acn_init(void)
{
    if (running) return 1;
#if defined(A380X_ACARS_TEST)
    test_url = getenv("A380X_ACARS_TEST_URL");
    if (getenv("A380X_ACARS_TEST_SPEED")) speed = atof(getenv("A380X_ACARS_TEST_SPEED"));
#endif
#if !defined(_WIN32) && !defined(A380X_NET_OFFLINE)
    curl_global_init(CURL_GLOBAL_DEFAULT);                 /* counted: SimBrief's own pair stays valid */
#endif
    stop = 0;
    abort_now = 0;
    { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); seed = (unsigned)t.tv_nsec | 1u; }
    running = pthread_create(&thread, NULL, worker, NULL) == 0;
    return running;
}
void acn_shutdown(void)
{
    if (!running) return;
    pthread_mutex_lock(&lock);
    stop = 1;
    abort_now = 1;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
#if defined(_WIN32) && !defined(A380X_NET_OFFLINE)
    {
        int wait, open = 1;                                /* as in a380x_simbrief_net.c: one that gets its answer ends by itself, closed is only a call that hangs */
        for (wait = 0; open && wait <= 20; ++wait) {
            if (wait) Sleep(100);
            pthread_mutex_lock(&lock);
            open = open_request != NULL;
            if (open && wait == 20) { WinHttpCloseHandle(open_request); open_request = NULL; }
            pthread_mutex_unlock(&lock);
        }
    }
#endif
    pthread_join(thread, NULL);
    running = 0;
    provider = ACN_NONE;                                   /* loaded again it is silent until the crew uses the link, as the first time */
    enabled = 0;
    memset(code, 0, sizeof code);
    callsign[0] = 0;
    new_session();
    nresults = 0;
#if !defined(_WIN32) && !defined(A380X_NET_OFFLINE)
    curl_global_cleanup();
#endif
}
void acn_configure(AcnProvider p, const char *new_code, const char *new_callsign)
{
    if (p < ACN_NONE || p >= ACN_PROVIDERS) p = ACN_NONE;
    if (!new_code || (new_code[0] && !acn_code_ok(new_code))) new_code = "";
    if (!new_callsign) new_callsign = "";
    pthread_mutex_lock(&lock);
    if (p != provider || strcmp(code, new_code) || strcmp(callsign, new_callsign)) {
        provider = p;
        snprintf(code, sizeof code, "%s", new_code);
        snprintf(callsign, sizeof callsign, "%s", new_callsign);
        new_session();
    }
    pthread_mutex_unlock(&lock);
}
void acn_enable(int on)
{
    pthread_mutex_lock(&lock);
    if (enabled != !!on) {
        enabled = !!on;
        if (!on) { flush_queue("VHF 3 not in data mode"); set_state(ACN_OFF, ""); }
        else if (provider != ACN_NONE) set_state(ACN_READY, "");
        pthread_cond_signal(&wake);
    }
    pthread_mutex_unlock(&lock);
}
static unsigned add_job(const char *to, const char *type, const char *packet, int ping)
{
    unsigned ticket = 0;
    size_t n = strlen(packet) + 1;
    pthread_mutex_lock(&lock);
    if (running && provider != ACN_NONE && enabled && queued < ACN_QUEUE && (!providers[provider].code || code[0]) && (ping || callsign[0])) {
        Job *j = &queue[queued];
        memset(j, 0, sizeof *j);
        if ((j->packet = (char *)malloc(n))) {
            memcpy(j->packet, packet, n);
            snprintf(j->to, sizeof j->to, "%s", to);
            snprintf(j->type, sizeof j->type, "%s", type);
            if (!++next_ticket) ++next_ticket;
            j->ticket = ticket = next_ticket;
            j->session = session;
            j->ping = ping;
            ++queued;
            if (!ping) active = 1;
            pthread_cond_signal(&wake);
        }
    }
    pthread_mutex_unlock(&lock);
    return ticket;
}
unsigned acn_send(const char *to, const char *type, const char *packet) { return add_job(to, type, packet, 0); }
unsigned acn_ping(const char *station) { return add_job("SERVER", "ping", station, 1); }
void acn_expect_answer(double seconds)
{
    pthread_mutex_lock(&lock);
    { double now = clock_s(); fast_until = now + seconds; if (!first_poll && next_poll > now + 20) next_poll = now + 20; }
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}
int acn_result(AcnResult *r)
{
    int got;
    pthread_mutex_lock(&lock);
    if ((got = nresults > 0)) { *r = results[0]; memmove(results, results + 1, sizeof results[0] * (size_t)--nresults); }
    pthread_mutex_unlock(&lock);
    return got;
}
int acn_receive(AcnMessage *m)
{
    int got;
    pthread_mutex_lock(&lock);
    if ((got = ninbox > 0)) { *m = inbox[first_in]; first_in = (first_in + 1) % ACN_INBOX; --ninbox; }
    pthread_mutex_unlock(&lock);
    return got;
}
void acn_status(AcnStatus *s) { pthread_mutex_lock(&lock); *s = status; pthread_mutex_unlock(&lock); }
