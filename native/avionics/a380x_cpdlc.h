/* SPDX-License-Identifier: GPL-3.0-or-later
 * CPDLC / ACARS message core of the A380X: no XPLM, no network, no clock of its own (time is passed in).
 * Rules and texts follow FlyByWire's datalink (fbw-common/src/systems/datalink, GPL-3.0) and Hoppie's public API page. */
#ifndef A380X_CPDLC_H
#define A380X_CPDLC_H
#include <stddef.h>

#define CPD_CALL 12                 /* callsign or station, 11 characters */
#define CPD_TEXT 2048
#define CPD_RECORD 50               /* messages kept (MSG RECORD) */
#define CPD_BOX 5                   /* messages of one direction in the mailbox */

typedef enum { CPD_RA_NONE, CPD_RA_WU, CPD_RA_AN, CPD_RA_R, CPD_RA_Y } CpdRa;      /* answer the ground wants */
typedef enum { CPD_WILCO, CPD_UNABLE, CPD_STANDBY, CPD_ROGER, CPD_AFFIRM, CPD_NEGATIVE, CPD_ANSWERS } CpdAnswer;
typedef enum { CPD_UP, CPD_DOWN } CpdDir;
typedef enum { CPD_ATC, CPD_TELEX, CPD_OTHER } CpdKind; /* OTHER: a CPDLC text of a station that is not our ATC: no answer keys */
typedef enum { CPD_OPEN, CPD_DRAFT, CPD_SENDING, CPD_SENT, CPD_FAILED, CPD_WAITING, CPD_CLOSED, CPD_ABORTED } CpdStatus;
typedef enum { CPD_NO_ATC, CPD_NOTIFIED, CPD_CONNECTED, CPD_TRANSFER } CpdLink;
typedef enum {                      /* what the aircraft tells the crew: footer messages of the ATCCOM pages */
    CPD_NOTE_NONE, CPD_NOTE_NO_LINK, CPD_NOTE_FLT_NBR, CPD_NOTE_STATION, CPD_NOTE_NO_ANSWER, CPD_NOTE_REJECTED,
    CPD_NOTE_ABORTED, CPD_NOTE_BOX_FULL, CPD_NOTE_NO_ATC
} CpdNote;
enum { CPD_EV_RING = 1, CPD_EV_RING_URGENT = 2, CPD_EV_READ = 4, CPD_EV_CHANGED = 8, CPD_EV_TELEX = 16 };

typedef struct {
    unsigned id;                    /* 0 = free */
    CpdDir dir;
    CpdKind kind;
    CpdStatus status;
    CpdRa ra;
    int min, mrn;                   /* -1 = none */
    int box, urgent, read, standby;
    int failed;                     /* an uplink: its answer could not be sent, it is open again */
    int answer;                     /* CpdAnswer given, -1 none */
    unsigned ticket, link;          /* running transmission; the message that answers this request */
    unsigned reply_to;              /* a report: the question it answers */
    int done;                       /* a request that has its final answer */
    double since, utc;
    char station[CPD_CALL], type[8], ra_text[4];
    char text[CPD_TEXT];
} CpdMsg;

typedef struct {
    /* the adapter's side */
    unsigned (*send)(void *ctx, const char *to, const char *type, const char *packet);   /* ticket, 0 = refused */
    void *ctx;
    /* state, read by the pages */
    CpdLink link;
    char callsign[CPD_CALL], atc[CPD_CALL], next[CPD_CALL], unit[48], clearance[CPD_CALL];
    CpdNote note;
    unsigned events, note_serial, show;       /* show: id of the message in the mailbox window */
    CpdMsg msg[CPD_RECORD];
    /* private */
    unsigned next_id;
    int next_min, logon_min;
    double logon_at, transfer_at, quiet_at, clearance_at;
} Cpdlc;

/* ---- texts ---- */
int  cpd_reply(const char *reply, const char **rest, char *err, size_t errn);   /* 1 "ok ...", 0 "error {..}" / anything else */
const char *cpd_reply_next(const char *p, char from[CPD_CALL], char type[8], char *text, size_t cap);   /* NULL = no more */
int  cpd_packet(const char *packet, int *min, int *mrn, char ra[4], const char **text);   /* 0 = no /data2/ header */
int  cpd_station_ok(const char *s);
int  cpd_frequency_khz(const char *text);      /* of CONTACT / MONITOR / NEXT FREQ(UENCY), 0 = none */
char cpd_atis(const char *in, char *out, size_t n);   /* a network's ATIS: upper case, one line; returns its letter, 0 = none found */
typedef enum {
    CPD_REP_FREE, CPD_REP_POSITION_REPORT, CPD_REP_POSITION, CPD_REP_LEVEL, CPD_REP_SPEED, CPD_REP_HEADING, CPD_REP_TRACK, CPD_REP_SQUAWK,
    CPD_REP_ASSIGNED_LEVEL, CPD_REP_ASSIGNED_SPEED, CPD_REP_NEXT_WPT, CPD_REP_NEXT_ETA, CPD_REP_ENSUING_WPT, CPD_REP_FUEL_POB, CPD_REP_TOD
} CpdReport;
CpdReport cpd_report_wanted(const char *text);     /* which report answers this question; FREE = the crew writes it */
int  cpd_layout(const char *text, int width, char rows[][64], int max);   /* \1 .. \2 = highlighted (cyan) */

typedef enum { CPD_V_NONE, CPD_V_LEVEL, CPD_V_SPEED, CPD_V_PLACE, CPD_V_OFFSET, CPD_V_DEGREES, CPD_V_TIME, CPD_V_LETTER, CPD_V_FREE } CpdValue;
int  cpd_value(CpdValue kind, const char *in, char *out, size_t n);   /* what the crew typed -> message text; 0 = wrong format, -1 = out of range */

/* ---- the system ---- */
void cpd_init(Cpdlc *c);
void cpd_callsign(Cpdlc *c, const char *callsign, double now, double utc);
void cpd_receive(Cpdlc *c, const char *from, const char *type, const char *text, double now, double utc);
void cpd_sent(Cpdlc *c, unsigned ticket, int ok, double now);
void cpd_update(Cpdlc *c, double now, double utc);
int  cpd_notify(Cpdlc *c, const char *station, double now, double utc);
void cpd_disconnect(Cpdlc *c, double now, double utc);
int  cpd_answers(const CpdMsg *m, CpdAnswer out[3]);
int  cpd_answer(Cpdlc *c, unsigned id, CpdAnswer a, double now);
int  cpd_closable(const Cpdlc *c, const CpdMsg *m);
void cpd_close(Cpdlc *c, unsigned id, double now);
void cpd_read(Cpdlc *c, unsigned id);
unsigned cpd_compose(Cpdlc *c, const char *to, const char *ra, const char *text, double now, double utc);   /* to NULL = active ATC */
unsigned cpd_compose_dcl(Cpdlc *c, const char *to, const char *actype, const char *dep, const char *dest, const char *gate,
                         char atis, const char *freetext, double now, double utc);
unsigned cpd_compose_ocl(Cpdlc *c, const char *to, const char *entry, const char *time, const char *mach, const char *level,
                         const char *freetext, double now, double utc);
unsigned cpd_compose_reply(Cpdlc *c, unsigned question, const char *text, double now, double utc);   /* a report the ATC asked for */
int  cpd_send(Cpdlc *c, unsigned id, double now);
CpdMsg *cpd_find(Cpdlc *c, unsigned id);
CpdMsg *cpd_box(Cpdlc *c, int step);           /* the shown mailbox message, step -1 / +1 = previous / next */
#endif
