/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef A380X_CPDLC_DEMO_H
#define A380X_CPDLC_DEMO_H
#include "a380x_cpdlc.h"
#define CPD_DEMO_QUEUE 12
typedef struct { double at; char from[CPD_CALL], text[220]; } CpdDemoReply;
typedef struct { CpdDemoReply q[CPD_DEMO_QUEUE]; int n, min, clearance, airborne; unsigned ticket; } CpdDemo;    /* zero = ready (clearance = -1) */
unsigned cpd_demo_send(CpdDemo *d, const char *callsign, const char *to, const char *type, const char *packet, double now);   /* always "sent" */
int cpd_demo_poll(CpdDemo *d, double now, char from[CPD_CALL], char *text, size_t n);     /* 1 = one message (type cpdlc) */
#endif
