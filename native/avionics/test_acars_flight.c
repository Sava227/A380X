/* core + network worker + the scripted station of fake_station.py: a whole small flight */
#include "a380x_acars_net.h"
#include "a380x_cpdlc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static double real(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec; }
static Cpdlc c;
static double t0;
static double now(void) { return (real() - t0) * atof(getenv("A380X_ACARS_TEST_SPEED")); }
static unsigned out(void *ctx, const char *to, const char *type, const char *packet) { (void)ctx; acn_expect_answer(180); return acn_send(to, type, packet); }
static int frame(void)                                     /* what the adapter does every simulator frame */
{
    AcnResult r; AcnMessage m; struct timespec s = {0, 5000000};
    while (acn_result(&r)) cpd_sent(&c, r.ticket, r.ok, now());
    while (acn_receive(&m)) cpd_receive(&c, m.from, m.type, m.text, now(), now());
    cpd_update(&c, now(), now());
    nanosleep(&s, NULL);
    return 1;
}
#define UNTIL(x) do { double e = real() + 5; while (!(x)) { frame(); if (real() > e) { printf("TIMEOUT line %d: %s\n", __LINE__, #x); return 1; } } } while (0)
int main(void)
{
    unsigned id;
    t0 = real();
    acn_init(); cpd_init(&c); c.send = out;
    cpd_callsign(&c, "TEST388", now(), now());
    acn_configure(ACN_HOPPIE, getenv("FAKE_CODE"), "TEST388"); acn_enable(1);
    id = cpd_compose_dcl(&c, "XXAA", "A388", "XXAA", "XXBB", "B12", 'N', "", now(), now()); cpd_send(&c, id, now());
    UNTIL(cpd_box(&c, 0) && strstr(cpd_box(&c, 0)->text, "RCD RECEIVED")); cpd_close(&c, cpd_box(&c, 0)->id, now());
    UNTIL(cpd_box(&c, 0) && strstr(cpd_box(&c, 0)->text, "SQUAWK")); id = cpd_box(&c, 0)->id; cpd_answer(&c, id, CPD_WILCO, now());
    UNTIL(cpd_find(&c, id)->status == CPD_CLOSED);
    cpd_notify(&c, "XXBB", now(), now()); UNTIL(c.link == CPD_CONNECTED);
    id = cpd_compose(&c, NULL, "Y", "REQUEST DIRECT TO ABCDE", now(), now()); cpd_send(&c, id, now());
    UNTIL(cpd_find(&c, id)->status == CPD_CLOSED); cpd_answer(&c, cpd_find(&c, id)->link, CPD_WILCO, now());
    UNTIL(!strcmp(c.atc, "XXCC"));                         /* handed over by itself */
    cpd_disconnect(&c, now(), now()); { double e = real() + 0.3; while (real() < e) frame(); }
    acn_shutdown();
    puts("PASS flight");
    return 0;
}
