/* SPDX-License-Identifier: GPL-3.0-or-later
 * The DEMO service: any station answers, no network. Everything it says is invented; the mailbox shows DEMO all the time. */
#include "a380x_cpdlc_demo.h"
#include <stdio.h>
#include <string.h>

static void say(CpdDemo *d, const char *from, double at, int mrn, const char *ra, const char *text)
{
    CpdDemoReply *r;
    char m[12] = "";
    if (d->n == CPD_DEMO_QUEUE) return;
    r = &d->q[d->n++];
    if (mrn >= 0) snprintf(m, sizeof m, "%d", mrn);
    r->at = at;
    snprintf(r->from, sizeof r->from, "%s", from);
    snprintf(r->text, sizeof r->text, "/DATA2/%d/%s/%s/%s", ++d->min, m, ra, text);
}
static const char *after(const char *text, const char *start) { size_t n = strlen(start); return strncmp(text, start, n) ? NULL : text + n; }
unsigned cpd_demo_send(CpdDemo *d, const char *callsign, const char *to, const char *type, const char *packet, double now)
{
    static const struct { const char *request, *answer; } table[] = {
        {"REQUEST DIRECT TO ", "PROCEED DIRECT TO @%s@"}, {"REQUEST CLIMB TO ", "CLIMB TO @%s@"}, {"REQUEST DESCEND TO ", "DESCEND TO @%s@"},
        {"REQUEST HEADING ", "FLY HEADING @%s@"}, {"REQUEST WEATHER DEVIATION UP TO ", "CLEARED TO DEVIATE UP TO @%s@"}, {"REQUEST ", "UNABLE DUE TO TRAFFIC"},
        {"WHEN CAN WE EXPECT HIGHER LEVEL", "EXPECT HIGHER LEVEL IN 20 MINUTES"}, {"WHEN CAN WE EXPECT ", "UNABLE TO SAY YET"},
    };
    char text[160], first[64];
    const char *rest;
    int min = -1, mrn = -1;
    char ra[4];
    size_t i;
    if (!strcmp(type, "telex") && after(packet, "REQUEST PREDEP CLEARANCE")) {
        say(d, to, now + 5, -1, "NE", "FSM 1200 010126 DEMO @RCD RECEIVED@ REQUEST BEING PROCESSED STANDBY");
        snprintf(text, sizeof text, "CLD 1201 010126 DEMO PDC 001 %.11s CLRD OFF @RWY 25R@ VIA @DEMO1A@ SQUAWK @2471@ NEXT FREQ @121.755@ ATIS @A@", callsign);
        say(d, to, now + 25, -1, "WU", text);
        d->clearance = d->min;
        return ++d->ticket;
    }
    if (!after(packet, "/data2/")) return ++d->ticket;
    {
        char up[160];                              /* the parser reads received messages: upper case */
        snprintf(up, sizeof up, "/DATA2/%s", packet + 7);
        if (!cpd_packet(up, &min, &mrn, ra, &rest)) return ++d->ticket;
        snprintf(first, sizeof first, "%s", packet + (rest - up));
        first[strcspn(first, "\n")] = 0;
    }
    if (after(first, "REQUEST LOGON")) {
        say(d, to, now + 5, min, "NE", "LOGON ACCEPTED");
        snprintf(text, sizeof text, "CURRENT ATC UNIT@_@%.11s@_@DEMO CONTROL", to);
        say(d, to, now + 7, -1, "NE", text);
        say(d, to, now + 40, -1, "WU", d->airborne ? "MAINTAIN @PRESENT SPEED@" : "SQUAWK @2471@");     /* the code of the DEMO clearance above */
    } else if (after(first, "LOGOFF")) {                  /* this unit says nothing more, another one may still owe a clearance */
        int k, n = 0;
        for (k = 0; k < d->n; ++k) if (strcmp(d->q[k].from, to)) d->q[n++] = d->q[k];
        d->n = n;
    } else if (after(first, "OCEANIC REQUEST")) say(d, to, now + 15, min, "WU", "CLEARED AS REQUESTED, DEMO OCEANIC CLEARANCE");
    else if (mrn >= 0 && mrn == d->clearance && after(first, "WILCO")) { say(d, to, now + 5, -1, "NE", "FSM 1202 010126 DEMO @CDA RECEIVED@ CLEARANCE CONFIRMED"); d->clearance = -1; }
    else for (i = 0; i < sizeof table / sizeof table[0]; ++i)
        if ((rest = after(first, table[i].request))) {
            char value[48];
            const char *due = strstr(rest, " DUE TO ");
            snprintf(value, sizeof value, "%.*s", due ? (int)(due - rest) : (int)strcspn(rest, "\n"), rest);
            snprintf(text, sizeof text, table[i].answer, value);
            say(d, to, now + 8, min, strchr(table[i].answer, '%') ? "WU" : "NE", text);
            break;
        }
    return ++d->ticket;
}
int cpd_demo_poll(CpdDemo *d, double now, char from[CPD_CALL], char *text, size_t n)
{
    int i;
    for (i = 0; i < d->n; ++i) if (now >= d->q[i].at) {
        snprintf(from, CPD_CALL, "%s", d->q[i].from);
        snprintf(text, n, "%s", d->q[i].text);
        memmove(&d->q[i], &d->q[i + 1], sizeof d->q[0] * (size_t)(--d->n - i));
        return 1;
    }
    return 0;
}
