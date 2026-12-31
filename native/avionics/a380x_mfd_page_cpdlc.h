/* SPDX-License-Identifier: GPL-3.0-or-later
 * ATCCOM pages with a live datalink: CONNECT, REQUEST (with DEPARTURE and OCEANIC), REPORT & MODIFY, MSG RECORD.
 * Registered after a380x_mfd_page_atccom_register(): they replace its offline pages. D-ATIS stays there. */
#ifndef A380X_MFD_PAGE_CPDLC_H
#define A380X_MFD_PAGE_CPDLC_H
#include "a380x_cpdlc.h"
#include "a380x_mfd.h"

enum { ATC_V_FROM, ATC_V_TO, ATC_V_NEXT0, ATC_V_NEXT1, ATC_V_NEXT2, ATC_V_NEXT3, ATC_V_DATIS, ATC_V_LEVEL, ATC_V_MACH };
typedef struct {
    void *ctx;
    Cpdlc *core;
    int  (*notify)(void *ctx, const char *station);              /* messages for the crew come through the ATC queue */
    void (*disconnect)(void *ctx);
    int  (*station)(void *ctx, int i, char out[CPD_CALL]);       /* the ones notified last; 1 = there is one */
    int  (*value)(void *ctx, int what, char *out, size_t n);     /* prefill, 1 = known */
    int  (*report)(void *ctx, CpdReport r, char *out, size_t n); /* a report from the aircraft's values */
    int  (*print)(void *ctx, unsigned id);
    const char *(*status)(void *ctx);                            /* "" or why nothing can be sent */
    const char *(*asked)(void *ctx);                             /* "" or the unit the service is asked for before it is notified */
    double (*now)(void *ctx), (*utc)(void *ctx);
} A380XMfdAtcLink;
void a380x_mfd_cpdlc_set_link(const A380XMfdAtcLink *l);
void a380x_mfd_cpdlc_reset(void);        /* a new flight: half filled forms of the old one */
void a380x_mfd_page_cpdlc_register(void);
#endif
