/* SPDX-License-Identifier: GPL-3.0-or-later
 * The WinHTTP half of a380x_acars_net.c on a computer without Windows: a stand-in for WinHTTP that knows which handles are open, can fail,
 * hang or drip at any call. It proves this code (every handle closed once, nothing called with a closed one, half an answer is no answer,
 * the end does not wait), not Windows itself. Built by fake_acars.py with -D_WIN32; no network at all. */
#if defined(STAND_IN)                                      /* this part is <windows.h> */
#include <stddef.h>
typedef void *HINTERNET, *LPVOID; typedef const wchar_t *LPCWSTR; typedef unsigned long DWORD; typedef int BOOL; typedef unsigned short INTERNET_PORT;
enum { WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_FLAG_SECURE = 0x800000, WINHTTP_OPTION_REDIRECT_POLICY = 88, WINHTTP_OPTION_REDIRECT_POLICY_NEVER = 0,
       WINHTTP_QUERY_STATUS_CODE = 19, WINHTTP_QUERY_FLAG_NUMBER = 0x20000000, CP_UTF8 = 65001 };
#define WINHTTP_NO_PROXY_NAME NULL
#define WINHTTP_NO_PROXY_BYPASS NULL
#define WINHTTP_NO_REFERER NULL
#define WINHTTP_DEFAULT_ACCEPT_TYPES NULL
#define WINHTTP_NO_REQUEST_DATA NULL
#define WINHTTP_HEADER_NAME_BY_INDEX NULL
#define WINHTTP_NO_HEADER_INDEX NULL
HINTERNET WinHttpOpen(LPCWSTR agent, DWORD access, LPCWSTR proxy, LPCWSTR bypass, DWORD flags);
BOOL WinHttpSetTimeouts(HINTERNET h, int resolve, int connect, int send, int receive);
HINTERNET WinHttpConnect(HINTERNET h, LPCWSTR host, INTERNET_PORT port, DWORD zero);
HINTERNET WinHttpOpenRequest(HINTERNET h, LPCWSTR verb, LPCWSTR path, LPCWSTR version, LPCWSTR referer, LPCWSTR *types, DWORD flags);
BOOL WinHttpSetOption(HINTERNET h, DWORD option, LPVOID value, DWORD n);
BOOL WinHttpSendRequest(HINTERNET h, LPCWSTR headers, DWORD nh, LPVOID body, DWORD n, DWORD total, unsigned long long ctx);
BOOL WinHttpReceiveResponse(HINTERNET h, LPVOID zero);
BOOL WinHttpQueryHeaders(HINTERNET h, DWORD what, LPCWSTR name, LPVOID out, DWORD *n, DWORD *index);
BOOL WinHttpQueryDataAvailable(HINTERNET h, DWORD *n);
BOOL WinHttpReadData(HINTERNET h, LPVOID out, DWORD n, DWORD *got);
BOOL WinHttpCloseHandle(HINTERNET h);
DWORD GetLastError(void);
int MultiByteToWideChar(unsigned page, DWORD flags, const char *s, int n, wchar_t *o, int cap);
void Sleep(DWORD ms);
#else
#include "../../a380x_acars_net.c"

static atomic_int fails, checks;                             /* the worker counts as well */
#define CHECK(x) do { ++checks; if (!(x)) { ++fails; printf("FAILED line %d: %s\n", __LINE__, #x); fflush(stdout); } } while (0)
enum { SESSION = 1, CONNECTION, REQUEST };
static struct { int kind, closed; } handle[4000];          /* a number is never used again */
static pthread_mutex_t w = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t moved = PTHREAD_COND_INITIALIZER;      /* the stand-in's own */
static int handles, wrong, open_now, call, fail_at, hang_at, requests, never_redirected, options, drip_ms, http_status = 200;
static size_t given; static const char *answer = "ok"; static char last_verb[8], last_host[40], last_path[400], last_body[400]; static int last_port, last_secure, last_access;
static HINTERNET make(int kind, HINTERNET parent, int parent_kind)
{
    int n = 0, p = (int)(size_t)parent;
    pthread_mutex_lock(&w);
    if (parent_kind && (!p || handle[p].kind != parent_kind || handle[p].closed)) ++wrong;
    if (++call != fail_at) { n = ++handles; handle[n].kind = kind; ++open_now; }
    pthread_mutex_unlock(&w);
    return (HINTERNET)(size_t)n;
}
static int step(HINTERNET h, int kind)                     /* one call: it may fail, or hang until its handle is closed */
{
    int n = (int)(size_t)h, ok;
    pthread_mutex_lock(&w);
    if (!n || handle[n].kind != kind || handle[n].closed) ++wrong;
    ok = ++call != fail_at;
    if (call == hang_at) { while (!handle[n].closed) pthread_cond_wait(&moved, &w); ok = 0; }
    pthread_mutex_unlock(&w);
    return ok;
}
static void narrow(char *o, size_t cap, LPCWSTR s) { size_t i = 0; for (; s && s[i] && i + 1 < cap; ++i) o[i] = (char)s[i]; o[i] = 0; }
HINTERNET WinHttpOpen(LPCWSTR a, DWORD access, LPCWSTR p, LPCWSTR b, DWORD f) { (void)a; last_access = (int)access; CHECK(!p && !b && !f); return make(SESSION, NULL, 0); }
BOOL WinHttpSetTimeouts(HINTERNET h, int r, int c, int s, int g) { CHECK(r > 0 && c > 0 && s > 0 && g > 0 && r + c + s + g <= 90000); return step(h, SESSION); }
HINTERNET WinHttpConnect(HINTERNET h, LPCWSTR host, INTERNET_PORT port, DWORD z) { CHECK(!z); narrow(last_host, sizeof last_host, host); last_port = port; return make(CONNECTION, h, SESSION); }
HINTERNET WinHttpOpenRequest(HINTERNET h, LPCWSTR verb, LPCWSTR path, LPCWSTR v, LPCWSTR r, LPCWSTR *t, DWORD flags)
{ (void)v; (void)r; (void)t; narrow(last_verb, sizeof last_verb, verb); narrow(last_path, sizeof last_path, path); last_secure = (flags & WINHTTP_FLAG_SECURE) != 0; never_redirected = 0; return make(REQUEST, h, CONNECTION); }
BOOL WinHttpSetOption(HINTERNET h, DWORD o, LPVOID v, DWORD n)
{ int ok = step(h, REQUEST); ++options; if (ok && o == WINHTTP_OPTION_REDIRECT_POLICY && n == sizeof(DWORD) && *(DWORD *)v == WINHTTP_OPTION_REDIRECT_POLICY_NEVER) never_redirected = 1; else if (o != WINHTTP_OPTION_REDIRECT_POLICY) ++wrong; return ok; }      /* no other option: nothing weakens the certificate checks */
BOOL WinHttpSendRequest(HINTERNET h, LPCWSTR hd, DWORD nh, LPVOID body, DWORD n, DWORD total, unsigned long long x)
{ (void)x; CHECK(hd && nh == (DWORD)-1L && n == total && never_redirected); snprintf(last_body, sizeof last_body, "%.*s", (int)n, body ? (char *)body : ""); ++requests; given = 0; return step(h, REQUEST); }
BOOL WinHttpReceiveResponse(HINTERNET h, LPVOID z) { CHECK(!z); return step(h, REQUEST); }
BOOL WinHttpQueryHeaders(HINTERNET h, DWORD what, LPCWSTR name, LPVOID out, DWORD *n, DWORD *i) { CHECK(what == (WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER) && !name && !i && *n == sizeof(DWORD)); *(DWORD *)out = (DWORD)http_status; return step(h, REQUEST); }
BOOL WinHttpQueryDataAvailable(HINTERNET h, DWORD *n)
{ size_t left = strlen(answer) - given; if (drip_ms) nanosleep(&(struct timespec){drip_ms / 1000, drip_ms % 1000 * 1000000L}, NULL); *n = (DWORD)(drip_ms ? 1 : left > 7 ? 7 : left); return step(h, REQUEST); }
BOOL WinHttpReadData(HINTERNET h, LPVOID out, DWORD n, DWORD *got)
{ int ok = step(h, REQUEST); if (drip_ms) { memset(out, 'x', n); *got = n; return ok; } if (ok) { memcpy(out, answer + given, n); given += n; *got = n; } return ok; }
BOOL WinHttpCloseHandle(HINTERNET h)
{ int n = (int)(size_t)h; pthread_mutex_lock(&w); if (!n || handle[n].closed++) ++wrong; else --open_now; pthread_cond_broadcast(&moved); pthread_mutex_unlock(&w); return 1; }
DWORD GetLastError(void) { return 12002; }
int MultiByteToWideChar(unsigned page, DWORD f, const char *s, int n, wchar_t *o, int cap) { int i = 0; CHECK(page == CP_UTF8 && !f && n == -1); do { if (i == cap) return 0; o[i] = (wchar_t)(unsigned char)s[i]; } while (s[i++]); return i; }
void Sleep(DWORD ms) { nanosleep(&(struct timespec){0, (long)ms * 100000}, NULL); }      /* ten times faster */

static double real(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec; }
static void wait_ms(int ms) { nanosleep(&(struct timespec){ms / 1000, ms % 1000 * 1000000L}, NULL); }
static int seen(int *what) { int v; pthread_mutex_lock(&w); v = *what; pthread_mutex_unlock(&w); return v; }
static int one(AcnProvider p, AcnResult *r)                /* one ping, start to end */
{
    double end = real() + 5;
    unsigned t;
    acn_configure(p, p == ACN_BATC ? "" : "Fake.Code-1", "TEST388"); acn_enable(1);
    t = acn_ping("XXAA"); CHECK(t);
    while (!acn_result(r)) { if (real() > end) { CHECK(!"an answer in time"); return 0; } wait_ms(2); }
    CHECK(r->ticket == t);
    return r->ok;
}
int main(void)
{
    AcnResult r; AcnStatus s; AcnMessage m; double t0; int i, calls, k;
    setvbuf(stdout, NULL, _IOLBF, 0);
    setenv("A380X_ACARS_TEST_SPEED", "200", 1); CHECK(acn_init());
    answer = "ok {XXAA}"; CHECK(one(ACN_HOPPIE, &r) && !strcmp(r.text, "XXAA") && !strcmp(last_verb, "POST") && !strcmp(last_host, "www.hoppie.nl") && last_port == 443 && last_secure && last_access == WINHTTP_ACCESS_TYPE_DEFAULT_PROXY);
    CHECK(!strcmp(last_path, "/acars/system/connect.html") && !strcmp(last_body, "logon=Fake.Code-1&from=TEST388&to=SERVER&type=ping&packet=XXAA"));      /* the code is in the body, not in the address */
    calls = seen(&call); CHECK(calls > 8 && options == 1);
    CHECK(one(ACN_SAI, &r) && !strcmp(last_verb, "GET") && !strcmp(last_host, "acars.sayintentions.ai") && last_secure && !last_body[0] && strstr(last_path, "connect.html?logon=Fake.Code-1&"));
    CHECK(one(ACN_BATC, &r) && !strcmp(last_host, "localhost") && last_port == 57698 && !last_secure && last_access == WINHTTP_ACCESS_TYPE_NO_PROXY && !strstr(last_path, "Fake"));
    wait_ms(30); CHECK(seen(&open_now) == 0 && !seen(&wrong));
    /* every call fails once: no answer is reported, no handle is left or closed twice. The limits of time are no reason to stop. */
    for (k = 1; k <= calls; ++k) {
        pthread_mutex_lock(&w); call = 0; fail_at = k; i = requests; pthread_mutex_unlock(&w);
        CHECK(one(ACN_HOPPIE, &r) && !strcmp(r.text, "XXAA"));                      /* asked again after 5 s, that one arrives whole */
        if (k != 2) CHECK(seen(&requests) - i == (k <= 5 ? 1 : 2));                /* 1 open, 3 connect, 4 request, 5 no redirection: nothing was sent that time */
        wait_ms(5); CHECK(seen(&open_now) == 0 && !seen(&wrong));
        pthread_mutex_lock(&lock); new_session(); pthread_mutex_unlock(&lock);
    }
    /* a stream that never ends: given up after 30 s in all */
    pthread_mutex_lock(&w); fail_at = 0; drip_ms = 5; pthread_mutex_unlock(&w);
    t0 = real(); CHECK(!one(ACN_HOPPIE, &r)); CHECK(real() - t0 < 1.5); CHECK(strstr(r.text, "No connection to www.hoppie.nl")); acn_status(&s); CHECK(s.state == ACN_LOST);
    pthread_mutex_lock(&w); drip_ms = 0; answer = "ok {XXAA telex {HELLO}}"; pthread_mutex_unlock(&w);
    while (acn_receive(&m)) CHECK(!"nothing was received");
    acn_shutdown(); CHECK(open_now == 0 && !wrong);
    /* the end while a call hangs, each of them: only that one is closed from outside */
    for (k = 5; k <= calls; ++k) {
        CHECK(acn_init()); acn_configure(ACN_HOPPIE, "Fake.Code-1", "TEST388"); acn_enable(1);
        pthread_mutex_lock(&w); call = 0; hang_at = k; pthread_mutex_unlock(&w);
        CHECK(acn_ping("XXAA")); t0 = real(); while (seen(&call) < k && real() - t0 < 2) wait_ms(1);
        t0 = real(); acn_shutdown(); CHECK(real() - t0 < .6); CHECK(open_now == 0 && !wrong);      /* 20 x 0.1 s, here ten times faster */
    }
    hang_at = 0; t0 = real(); CHECK(acn_init()); acn_shutdown(); CHECK(real() - t0 < .05);       /* nothing runs: no wait */
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
#endif
