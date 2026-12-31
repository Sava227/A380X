/* Driven by fake_acars.py: argv[1] = scenario. Prints every text it gets; the server's side is checked in Python. */
#include "a380x_acars_net.h"
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(SLOW_NAMES)
/* a library of its own, put in front by fake_acars.py: a name server that does not answer. No query leaves this computer. */
static int slow_names(const char *n, const char *s, const struct addrinfo *h, struct addrinfo **r)
{
    if (!n || !strstr(n, ".invalid")) return getaddrinfo(n, s, h, r);
    printf("asked for %s\n", n); fflush(stdout);
    nanosleep(&(struct timespec){5, 0}, NULL);
    return EAI_NONAME;
}
__attribute__((used, section("__DATA,__interpose"))) static const struct { const void *mine, *theirs; } names = {(const void *)slow_names, (const void *)getaddrinfo};
#else
static void nap(double s) { struct timespec t = {(time_t)s, (long)((s - (double)(time_t)s) * 1e9)}; nanosleep(&t, NULL); }
static double real(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec; }
static int result(unsigned ticket, double wait, AcnResult *r)
{
    double end = real() + wait;
    do { while (acn_result(r)) { printf("result %u ok %d text [%s]\n", r->ticket, r->ok, r->text); if (r->ticket == ticket) return 1; } nap(0.01); } while (real() < end);
    printf("no result for %u\n", ticket);
    return 0;
}
static int message(double wait, AcnMessage *m)
{
    double end = real() + wait;
    do { if (acn_receive(m)) { printf("message from %s type %s [%s]\n", m->from, m->type, m->text); return 1; } nap(0.01); } while (real() < end);
    return 0;
}
static AcnState state(void) { AcnStatus s; acn_status(&s); printf("state %d [%s]\n", (int)s.state, s.text); return s.state; }
#define NEED(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "", *secret = getenv("FAKE_CODE");
    AcnProvider p = !strcmp(what, "get") ? ACN_SAI : ACN_HOPPIE;
    AcnResult r; AcnMessage m; unsigned t, t2; double t0; int i;
    NEED(acn_init());
    NEED(!acn_send("XXAA", "cpdlc", "x"));                    /* no provider yet */
    acn_configure(p, secret, "TEST388");
    NEED(!acn_send("XXAA", "cpdlc", "x") && state() == ACN_OFF);   /* VHF 3 not in data mode */
    acn_enable(1);
    NEED(state() == ACN_READY);
    if (!strcmp(what, "quiet")) { nap(1.5); NEED(state() == ACN_READY); }
    if (!strcmp(what, "ok") || !strcmp(what, "get")) {
        t = acn_send("XXAA", "cpdlc", "/data2/1//Y/REQUEST LOGON & {A} 100%\nTWO");
        acn_expect_answer(180);
        NEED(t && result(t, 2, &r) && r.ok);
        NEED(message(2, &m) && !strcmp(m.from, "XXAA") && !strcmp(m.text, "/DATA2/0//NE/LOGON ACCEPTED"));   /* the old one was dropped */
        NEED(state() == ACN_ONLINE);
        nap(5);
    }
    if (!strcmp(what, "badcode")) { t = acn_send("XXAA", "cpdlc", "x"); t2 = acn_send("XXAA", "telex", "y"); NEED(result(t, 2, &r) && !r.ok && result(t2, 2, &r) && !r.ok && state() == ACN_BAD_CODE); nap(2);
        acn_configure(p, "another-code", "TEST388"); NEED(state() == ACN_READY); }
    if (!strcmp(what, "inuse")) { t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 2, &r) && !r.ok && state() == ACN_CALLSIGN); nap(2.5); }
    if (!strcmp(what, "http500") || !strcmp(what, "garbage") || !strcmp(what, "redirect") || !strcmp(what, "slow") || !strcmp(what, "huge")) {
        t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 8, &r) && !r.ok && r.text[0] && state() == ACN_LOST); }
    if (!strcmp(what, "retry")) { t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 4, &r) && r.ok && state() == ACN_ONLINE); }   /* two errors, then fine */
    if (!strcmp(what, "ping")) { t = acn_ping(""); NEED(result(t, 2, &r) && r.ok); t = acn_ping("XXAA"); NEED(result(t, 2, &r) && r.ok && !strcmp(r.text, "XXAA")); t = acn_ping("XXNO"); NEED(result(t, 2, &r) && r.ok && !r.text[0]); nap(1.5); }
    if (!strcmp(what, "change")) {                            /* another callsign while a request hangs */
        t = acn_send("XXAA", "cpdlc", "x"); nap(0.1); acn_configure(p, secret, "TEST999"); NEED(result(t, 0.2, &r) && !r.ok);
        for (i = 0; i < 12; ++i) t2 = acn_send("XXAA", "cpdlc", "x");
        NEED(!t2);                                            /* the queue holds eight */
    }
    if (!strcmp(what, "half")) {                              /* the connection ends in the middle of a message */
        t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 2, &r) && r.ok);
        NEED(message(3, &m) && !strcmp(m.text, "/DATA2/5//WU/CLIMB TO FL350") && !message(2.5, &m) && state() == ACN_ONLINE); }
    if (!strcmp(what, "drip")) { t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 3, &r) && !r.ok && state() == ACN_LOST); }       /* 30 s in all, however much still comes */
    if (!strcmp(what, "dead")) { t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 3, &r) && !r.ok); nap(4); NEED(state() == ACN_LOST); }
    if (!strcmp(what, "gone")) {                              /* the service is away for ten minutes and comes back with 40 messages */
        t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 2, &r) && r.ok && message(2, &m)); nap(4); NEED(state() == ACN_LOST);
        NEED(message(8, &m) && !strcmp(m.text, "/DATA2/0//NE/WAITED 0") && state() == ACN_ONLINE); for (i = 1; i < 40; ++i) NEED(message(0.2, &m)); }
    if (!strcmp(what, "off")) { t = acn_send("XXAA", "cpdlc", "x"); nap(0.05); acn_enable(0); NEED(result(t, 0.05, &r) && !r.ok); nap(0.5); NEED(state() == ACN_OFF); }      /* VHF 3 taken in the middle of a request */
    if (!strcmp(what, "again")) {                             /* the plugin is loaded again: quiet until the crew uses the link */
        acn_configure(ACN_BATC, "", "TEST388"); t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 2, &r) && r.ok); acn_shutdown();
        NEED(acn_init()); acn_configure(ACN_BATC, "", "TEST388"); acn_enable(1); NEED(state() == ACN_READY); nap(1.5); NEED(state() == ACN_READY && !acn_receive(&m)); }
    if (!strcmp(what, "echo")) { t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 2, &r) && !r.ok && r.text[0] && state() == ACN_BAD_CODE); }      /* fake_acars.py looks for the code in what is printed */
    if (!strcmp(what, "hang") || !strcmp(what, "dns")) { t = acn_send("XXAA", "cpdlc", "x"); nap(0.5); }      /* X-Plane is left while nobody answers */
    if (!strcmp(what, "tls_good")) { t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 3, &r) && r.ok); }
    if (!strcmp(what, "tls_refused")) { t = acn_send("XXAA", "cpdlc", "x"); NEED(result(t, 3, &r) && !r.ok && strstr(r.text, "No connection") && state() == ACN_LOST); }
    t0 = real();
    acn_shutdown();
    printf("shutdown %.2f s\n", real() - t0);
    NEED(real() - t0 < 1.5);
    printf("PASS %s\n", what);
    return 0;
}
#endif
