/* with: a380x_cpdlc.c a380x_cpdlc_demo.c a380x_cpdlc_box.c a380x_mfd_draw.c */
#include "a380x_cpdlc.h"
#include "a380x_cpdlc_demo.h"
#include "a380x_cpdlc_box.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fails, checks;
#define CHECK(x) do { ++checks; if (!(x)) { ++fails; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static struct { char to[16], type[8], packet[2200]; } sent[64];
static int nsent, refuse;
static unsigned out(void *ctx, const char *to, const char *type, const char *packet)
{
    (void)ctx;
    if (refuse || nsent == 64) return 0;
    snprintf(sent[nsent].to, 16, "%s", to); snprintf(sent[nsent].type, 8, "%s", type); snprintf(sent[nsent].packet, sizeof sent[0].packet, "%s", packet);
    return (unsigned)++nsent;
}
#define LAST(p) (nsent > 0 && !strcmp(sent[nsent - 1].packet, p))
static Cpdlc c;
static double t;
static void start(void) { cpd_init(&c); c.send = out; nsent = refuse = 0; t = 1000; cpd_callsign(&c, "TEST388", t, 0); }
static void tick(double s) { double e = t + s; for (; t < e; t += 0.5) cpd_update(&c, t, t); }
static void up(const char *from, const char *text) { cpd_receive(&c, from, "cpdlc", text, t, t); }
static void ack(void) { cpd_sent(&c, (unsigned)nsent, 1, t); }
static unsigned events(void) { unsigned e = c.events; c.events = 0; return e; }
static void connect_atc(const char *s) { cpd_notify(&c, s, t, t); ack(); up(s, "/DATA2/0//NE/LOGON ACCEPTED"); }

static void test_reply(void)
{
    const char *rest, *p; char err[80], from[CPD_CALL], type[8], text[CPD_TEXT];
    CHECK(cpd_reply("ok", &rest, err, sizeof err) && !cpd_reply_next(rest, from, type, text, sizeof text));
    CHECK(!cpd_reply("error {callsign already in use}", &rest, err, sizeof err) && !strcmp(err, "callsign already in use"));
    CHECK(!cpd_reply("<html>login</html>", &rest, err, sizeof err) && !strcmp(err, "unexpected answer"));
    CHECK(cpd_reply("ok {XXAA cpdlc {/data2/7//WU/CLIMB TO @FL350@}} {OPS telex {LOAD {A} 12/34\nEND}} {XXBB cpdlc {hello}}", &rest, err, sizeof err));
    p = cpd_reply_next(rest, from, type, text, sizeof text);
    CHECK(p && !strcmp(from, "XXAA") && !strcmp(type, "cpdlc") && !strcmp(text, "/DATA2/7//WU/CLIMB TO @FL350@"));
    p = cpd_reply_next(p, from, type, text, sizeof text);
    CHECK(p && !strcmp(from, "OPS") && !strcmp(type, "telex") && !strcmp(text, "LOAD {A} 12/34\nEND"));
    p = cpd_reply_next(p, from, type, text, sizeof text);
    CHECK(p && !strcmp(from, "XXBB") && !strcmp(text, "HELLO"));
    CHECK(!cpd_reply_next(p, from, type, text, sizeof text));
    p = cpd_reply_next(" {ENDS telex {BRACE }}}", from, type, text, sizeof text);
    CHECK(p && !strcmp(text, "BRACE }"));
    /* cut in the middle: what is whole arrives, of the rest nothing ("CLIMB TO FL3" could be answered with WILCO) */
    p = cpd_reply_next(" {XXAA cpdlc {/data2/7//WU/CLIMB TO FL350}} {XXAA cpdlc {/data2/8//WU/CLIMB TO FL3", from, type, text, sizeof text);
    CHECK(p && !strcmp(text, "/DATA2/7//WU/CLIMB TO FL350") && !cpd_reply_next(p, from, type, text, sizeof text));
    CHECK(!cpd_reply_next(" {XXAA telex {SAY {AGAIN} CLIMB TO FL3", from, type, text, sizeof text));
    CHECK(cpd_reply_next(" {XXAA telex {CLIMB TO FL350}\r\n", from, type, text, sizeof text) && !strcmp(text, "CLIMB TO FL350"));     /* a service with one brace too few */
    CHECK(cpd_reply_next(" {XXAA telex {FIRST}} <!-- 7 ms -->", from, type, text, sizeof text) && !strcmp(text, "FIRST"));
    CHECK(cpd_reply_next(" {X\xdcX\x01" "A telex {A\xdc" "B}}", from, type, text, sizeof text) && !strcmp(from, "XXA") && !strcmp(text, "A B"));       /* the MFD refuses a picture with such a letter */
}
static void test_packet(void)
{
    int min, mrn; char ra[4]; const char *text;
    CHECK(cpd_packet("/DATA2/1103//WU/PROCEED DIRECT TO @ABCDE@", &min, &mrn, ra, &text) && min == 1103 && mrn == -1 && !strcmp(ra, "WU") && !strcmp(text, "PROCEED DIRECT TO @ABCDE@"));
    CHECK(cpd_packet("/DATA2/0/0/NE/LOGON ACCEPTED", &min, &mrn, ra, &text) && min == 0 && mrn == 0);
    CHECK(cpd_packet("/DATA2/313//NE/LOAD\nZFW/300 A/B", &min, &mrn, ra, &text) && !strcmp(text, "LOAD\nZFW/300 A/B"));
    CHECK(!cpd_packet("UNABLE CALL ON FREQ", &min, &mrn, ra, &text) && min == -1 && !strcmp(text, "UNABLE CALL ON FREQ"));
    CHECK(!cpd_packet("/DATA2/12", &min, &mrn, ra, &text));
    CHECK(cpd_frequency_khz("CONTACT XX CONTROL ON @128.275@") == 128275 && cpd_frequency_khz("MONITOR XX TWR 118.7") == 118700);
    CHECK(cpd_frequency_khz("CLRD TO @XXAA@ OFF @26R@ NEXT FREQUENCY @118.705@ ATIS @N@") == 118705);
    CHECK(cpd_frequency_khz("CLIMB TO FL350") == 0 && cpd_frequency_khz("SQUAWK 1234 QNH 129.92") == 0 && cpd_frequency_khz("CONTACT 135.020") == 0);
    CHECK(cpd_frequency_khz("CONTACT XX 132.17") == 132175);
    { static const char cut[] = "CONTACT XX 118.\0 118.705"; CHECK(cpd_frequency_khz(cut) == 0); }      /* never past the end */
    /* a wild number is none: the answer would name another message (4294967297 was 1, on Windows 2147483647) */
    CHECK(cpd_packet("/DATA2/4294967297/4294967299/WU/CLIMB", &min, &mrn, ra, &text) && min == -1 && mrn == -1 && !strcmp(text, "CLIMB"));
    CHECK(cpd_packet("/DATA2/000000000012/99999999/WU/A", &min, &mrn, ra, &text) && min == 12 && mrn == 99999999);
    CHECK(!cpd_packet("/DATA2/7/3/WILCO/TEXT", &min, &mrn, ra, &text) && min == -1 && mrn == -1 && !ra[0]);      /* a broken head has no numbers */
}
static void test_layout(void)
{
    char r[12][64]; int n = cpd_layout("CLIMB TO @FL350@ REPORT LEVEL", 20, r, 12);
    CHECK(n == 2 && !strcmp(r[0], "CLIMB TO \1FL350\2") && !strcmp(r[1], "REPORT LEVEL"));
    n = cpd_layout("CURRENT ATC UNIT@_@XXAA@_@TEST CTL", 40, r, 12);
    CHECK(n == 1 && !strcmp(r[0], "CURRENT ATC UNIT \1XXAA\2 TEST CTL"));
    n = cpd_layout("LINE ONE\nLINE TWO", 40, r, 12);
    CHECK(n == 2 && !strcmp(r[1], "LINE TWO"));
    { /* many short values: their markers fill a row before its letters do. Every letter appears, nothing is written behind the rows */
        static struct { char rows[90][64]; char behind[64]; } g; static char s[CPD_TEXT]; int w, i, k, m, letters, bad = 0;
        for (w = 20; w <= 60; ++w) for (m = 1; m < 4; ++m) {
            for (s[0] = 0, i = 0; i < 400 / m; ++i) snprintf(s + strlen(s), sizeof s - strlen(s), "@%.*s@%s", m, "XYZ", i % 5 ? " " : "@_@");
            memset(&g, 0, sizeof g); memset(g.behind, 'b', sizeof g.behind);
            n = cpd_layout(s, w, g.rows, 90);
            for (letters = i = 0; i < n; ++i) for (k = 0; k < 64 && g.rows[i][k]; ++k) letters += g.rows[i][k] >= 'X';
            bad += n >= 90 || letters != 400 / m * m;
            cpd_layout(s, w, g.rows + 87, 3);
            for (i = 0; i < 64; ++i) bad += g.behind[i] != 'b';
        }
        CHECK(!bad);
    }
}
static int val(CpdValue k, const char *in, const char *want) { char o[40] = ""; int r = cpd_value(k, in, o, sizeof o); return want ? r == 1 && !strcmp(o, want) : r != 1; }
static void test_values(void)
{
    CHECK(val(CPD_V_LEVEL, "350", "FL350") && val(CPD_V_LEVEL, "FL90", "FL090") && val(CPD_V_LEVEL, "5000", "5000FT") && val(CPD_V_LEVEL, "990", 0) && val(CPD_V_LEVEL, "FL", 0) && val(CPD_V_LEVEL, "35A", 0));
    CHECK(val(CPD_V_SPEED, ".85", "M.85") && val(CPD_V_SPEED, "M.85", "M.85") && val(CPD_V_SPEED, "0.85", "M.85") && val(CPD_V_SPEED, "M85", "M.85") && val(CPD_V_SPEED, "250", "250KTS") && val(CPD_V_SPEED, "999", 0) && val(CPD_V_SPEED, ".8", 0));
    CHECK(val(CPD_V_OFFSET, "20L", "20NM LEFT") && val(CPD_V_OFFSET, "R15", "15NM RIGHT") && val(CPD_V_OFFSET, "20 NM", 0) && val(CPD_V_OFFSET, "20NM LEFT", "20NM LEFT") && val(CPD_V_OFFSET, "20", 0) && val(CPD_V_OFFSET, "300R", 0));
    CHECK(val(CPD_V_TIME, "-123", 0) && val(CPD_V_TIME, "+123", 0));
    CHECK(val(CPD_V_DEGREES, "5", "005") && val(CPD_V_DEGREES, "361", 0) && val(CPD_V_TIME, "1432", "1432Z") && val(CPD_V_TIME, "2460", 0) && val(CPD_V_PLACE, "ABCDE", "ABCDE") && val(CPD_V_PLACE, "AB{CD", 0) && val(CPD_V_PLACE, "", 0));
}
static void test_logon(void)
{
    unsigned id;
    start();
    CHECK(cpd_notify(&c, "XXAA", t, t) && LAST("/data2/1//Y/REQUEST LOGON") && !strcmp(sent[0].to, "XXAA") && c.link == CPD_NOTIFIED);
    up("XXBB", "/DATA2/5/1/NE/LOGON ACCEPTED");               /* a stranger cannot log us on */
    CHECK(c.link == CPD_NOTIFIED && cpd_box(&c, 0)->kind == CPD_OTHER);
    cpd_close(&c, cpd_box(&c, 0)->id, t);
    up("XXAA", "/DATA2/19/2/NE/LOGON ACCEPTED");              /* some units answer with their own idea of our number */
    CHECK(c.link == CPD_CONNECTED && !strcmp(c.atc, "XXAA"));
    up("XXAA", "/DATA2/20//NE/CURRENT ATC UNIT@_@XXAA@_@TEST CTL");
    CHECK(!strcmp(c.unit, "XXAA TEST CTL") && !cpd_box(&c, 0));
    events();
    up("XXAA", "/DATA2/21//WU/PROCEED DIRECT TO @ABCDE@");
    CHECK((events() & CPD_EV_RING) && cpd_box(&c, 0));
    id = cpd_box(&c, 0)->id;
    { CpdAnswer a[3]; CHECK(cpd_answers(cpd_find(&c, id), a) == 3 && a[0] == CPD_WILCO && a[1] == CPD_UNABLE && a[2] == CPD_STANDBY); }
    CHECK(!cpd_answer(&c, id, CPD_ROGER, t));
    cpd_close(&c, id, t); CHECK(cpd_find(&c, id)->box);       /* it wants an answer first */
    CHECK(cpd_answer(&c, id, CPD_STANDBY, t) && LAST("/data2/2/21/N/STANDBY")); ack(); tick(6);
    { CpdAnswer a[3]; CHECK(cpd_find(&c, id)->box && cpd_answers(cpd_find(&c, id), a) == 2); }
    CHECK(cpd_answer(&c, id, CPD_WILCO, t) && LAST("/data2/3/21/N/WILCO") && cpd_find(&c, id)->status == CPD_SENDING);
    CHECK(!cpd_answer(&c, id, CPD_UNABLE, t));                /* never two answers */
    ack(); CHECK(events() & CPD_EV_READ);
    tick(6); CHECK(!cpd_find(&c, id)->box && cpd_find(&c, id)->status == CPD_CLOSED && !cpd_box(&c, 0));
    up("XXAA", "/DATA2/22//R/RADAR SERVICE TERMINATED");      /* a normal message, not the end of the connection */
    CHECK(c.link == CPD_CONNECTED && cpd_box(&c, 0));
    up("XXAA", "/DATA2/23//WU/ATC SERVICE TERMINATED, FREQ CHANGE APPROVED"); CHECK(c.link == CPD_CONNECTED);
    up("XXAA", "/DATA2/24//NE/CONTROLLER TERMINATED CPDLC"); CHECK(c.link == CPD_NO_ATC && !c.atc[0]);
    up("XXAA", "/DATA2/25//NE/LOGOFF"); CHECK(c.link == CPD_NO_ATC);
    start(); cpd_notify(&c, "XXAA", t, t); ack(); tick(299); CHECK(c.link == CPD_NOTIFIED); tick(2); CHECK(c.link == CPD_NO_ATC && c.note == CPD_NOTE_NO_ANSWER);
    start(); cpd_notify(&c, "XXAA", t, t); ack(); up("XXAA", "/DATA2/3//NE/CPDLC NOT IN USE. VOICE ONLY UNTIL NOTIFIED");
    CHECK(c.link == CPD_NO_ATC && c.note == CPD_NOTE_REJECTED && cpd_box(&c, 0));
    start(); refuse = 1; CHECK(!cpd_notify(&c, "XXAA", t, t) && c.link == CPD_NO_ATC && c.note == CPD_NOTE_NO_LINK);
    start(); cpd_callsign(&c, "", t, t); CHECK(!cpd_notify(&c, "XXAA", t, t) && c.note == CPD_NOTE_FLT_NBR);
}
static void test_handover(void)
{
    unsigned id;
    start(); connect_atc("XXAA");
    up("XXAA", "/DATA2/5//WU/CONTACT XX CONTROL @128.275@"); id = cpd_box(&c, 0)->id;
    up("XXAA", "/DATA2/6//NE/HANDOVER @XXBB@");
    CHECK(c.link == CPD_TRANSFER && !strcmp(c.next, "XXBB")); tick(30); CHECK(!strcmp(c.atc, "XXAA"));   /* the open message first */
    cpd_answer(&c, id, CPD_WILCO, t); ack(); tick(5.5); CHECK(!strcmp(c.atc, "XXAA")); tick(16);
    CHECK(c.link == CPD_NOTIFIED && !strcmp(c.next, "XXBB") && LAST("/data2/4//Y/REQUEST LOGON") && !strcmp(sent[nsent - 2].to, "XXAA") && strstr(sent[nsent - 2].packet, "/N/LOGOFF"));
    up("XXBB", "/DATA2/0//NE/LOGON ACCEPTED"); CHECK(c.link == CPD_CONNECTED && !strcmp(c.atc, "XXBB"));
    up("XXBB", "/DATA2/1//NE/NEXT DATA AUTHORITY @XXCC@"); CHECK(c.link == CPD_CONNECTED && !strcmp(c.next, "XXCC"));   /* shown only */
    cpd_disconnect(&c, t, t); CHECK(c.link == CPD_NO_ATC && strstr(sent[nsent - 1].packet, "//N/LOGOFF"));
    start(); connect_atc("XXAA"); up("XXAA", "/DATA2/6//NE/HANDOVER XXBB"); up("XXAA", "/DATA2/7//NE/LOGOFF"); tick(16);
    CHECK(c.link == CPD_NOTIFIED && !strcmp(c.next, "XXBB"));
}
/* the keys of the mailbox on a message whose answer did not go out, and on a unit that has left */
static CpdBox box;
static void key(CpdKey k) { cpd_box_message(&c, &box); cpd_box_key(&c, &box, k, t); tick(.5); cpd_box_message(&c, &box); }
static void test_failed_answer(void)
{
    unsigned id, q; int n;
    start(); cpd_box_init(&box); connect_atc("XXAA");
    up("XXAA", "/DATA2/21//WU/CLIMB TO @FL350@"); id = cpd_box(&c, 0)->id;
    key(CPD_KEY_1); key(CPD_KEY_1); CHECK(LAST("/data2/2/21/N/WILCO")); cpd_sent(&c, (unsigned)nsent, 0, t); tick(1);
    key(CPD_KEY_CLOSE); CHECK(cpd_find(&c, id)->box);         /* the controller has no answer yet: it cannot be put away */
    n = nsent; key(CPD_KEY_1); key(CPD_KEY_1); CHECK(nsent == n + 1 && strstr(sent[nsent - 1].packet, "/21/N/WILCO")); ack(); tick(6); CHECK(!cpd_find(&c, id)->box);
    up("XXAA", "/DATA2/22//WU/CLIMB TO @FL370@"); id = cpd_box(&c, 0)->id;
    cpd_answer(&c, id, CPD_STANDBY, t); ack(); tick(2); key(CPD_KEY_CLOSE); CHECK(cpd_find(&c, id)->box); tick(4);      /* STANDBY SENT is not the end */
    CHECK(cpd_answers(cpd_find(&c, id), (CpdAnswer[3]){0}) == 2); cpd_answer(&c, id, CPD_UNABLE, t); ack(); tick(6);
    up("XXAA", "/DATA2/23//Y/CONFIRM ASSIGNED LEVEL"); q = cpd_box(&c, 0)->id;       /* a question after a failed STANDBY: still to be answered with a report */
    refuse = 1; key(CPD_KEY_2); key(CPD_KEY_1); refuse = 0; CHECK(c.note == CPD_NOTE_NO_LINK); cpd_box_message(&c, &box);
    CHECK(cpd_box_key(&c, &box, CPD_KEY_1, t) == CPD_DO_REPLY); id = cpd_compose_reply(&c, q, "ASSIGNED LEVEL FL370", t, t); cpd_send(&c, id, t); ack(); tick(6);
    CHECK(!cpd_find(&c, q)->box && cpd_find(&c, q)->status == CPD_CLOSED);
    up("XXAA", "/DATA2/24//WU/CONTACT XX CONTROL @128.275@"); id = cpd_box(&c, 0)->id; up("XXAA", "/DATA2/25//NE/LOGOFF");
    CHECK(cpd_find(&c, id)->box && cpd_answers(cpd_find(&c, id), (CpdAnswer[3]){0}) == 3); key(CPD_KEY_CLOSE); CHECK(!cpd_find(&c, id)->box);      /* it has left: answer or close */
}
static void test_old_unit(void)              /* nothing for a unit that has left, nothing with an old flight number */
{
    unsigned id;
    start(); connect_atc("XXAA");
    id = cpd_compose(&c, NULL, "Y", "REQUEST CLIMB TO FL390", t, t); cpd_send(&c, id, t); cpd_sent(&c, (unsigned)nsent, 0, t);
    up("XXAA", "/DATA2/30//NE/NEXT DATA AUTHORITY @XXBB@"); up("XXAA", "/DATA2/31//NE/LOGOFF");
    CHECK(!cpd_send(&c, id, t) && !cpd_find(&c, id)->box && c.note == CPD_NOTE_ABORTED && !c.next[0]);
    start(); connect_atc("XXAA"); id = cpd_compose(&c, NULL, "Y", "REQUEST CLIMB TO FL390", t, t); cpd_send(&c, id, t);       /* on its way while the unit leaves */
    up("XXAA", "/DATA2/32//NE/LOGOFF"); cpd_sent(&c, (unsigned)nsent, 0, t); connect_atc("XXBB");
    CHECK(cpd_find(&c, id)->box && !cpd_send(&c, id, t)); cpd_close(&c, id, t); CHECK(!cpd_find(&c, id)->box);
    start(); id = cpd_compose_dcl(&c, "XXAA", "A388", "XXAA", "XXBB", "", 'A', "", t, t); cpd_callsign(&c, "TEST999", t, t);
    CHECK(!cpd_send(&c, id, t) && !nsent && !cpd_box(&c, 0));
}
static void test_requests(void)
{
    unsigned id, a;
    start();
    CHECK(!cpd_compose(&c, NULL, "Y", "REQUEST DIRECT TO ABCDE", t, t) && c.note == CPD_NOTE_NO_ATC);
    connect_atc("XXAA");
    id = cpd_compose(&c, NULL, "Y", "Request direct to ABCDE due to weather", t, t);
    CHECK(id && cpd_find(&c, id)->status == CPD_DRAFT && nsent == 1);
    CHECK(cpd_send(&c, id, t) && LAST("/data2/2//Y/REQUEST DIRECT TO ABCDE DUE TO WEATHER") && !cpd_send(&c, id, t)); ack(); tick(6);
    CHECK(cpd_find(&c, id)->status == CPD_WAITING && !cpd_find(&c, id)->box);
    up("XXAA", "/DATA2/8/2/NE/STANDBY"); CHECK(cpd_find(&c, id)->status == CPD_WAITING);
    up("XXAA", "/DATA2/9/2/WU/PROCEED DIRECT TO @ABCDE@"); CHECK(cpd_find(&c, id)->status == CPD_CLOSED && cpd_find(&c, cpd_find(&c, id)->link)->min == 9);
    id = cpd_compose(&c, NULL, "Y", "REQUEST CLIMB TO FL390", t, t); refuse = 1; CHECK(!cpd_send(&c, id, t) && cpd_find(&c, id)->status == CPD_FAILED);
    refuse = 0; CHECK(cpd_send(&c, id, t)); cpd_sent(&c, (unsigned)nsent, 0, t); CHECK(cpd_find(&c, id)->status == CPD_FAILED && cpd_find(&c, id)->box);
    CHECK(cpd_send(&c, id, t) && LAST("/data2/3//Y/REQUEST CLIMB TO FL390"));      /* the same number: it is the same message */
    for (a = 0; a < 6; ++a) cpd_compose(&c, NULL, "Y", "REQUEST CLIMB TO FL390", t, t);
    CHECK(c.note == CPD_NOTE_BOX_FULL);
    up("XXAA", "/DATA2/30//NE/LOGOFF"); CHECK(c.note == CPD_NOTE_ABORTED);
}
static void test_reports(void)
{
    unsigned q, id;
    CHECK(cpd_report_wanted("CONFIRM ASSIGNED LEVEL") == CPD_REP_ASSIGNED_LEVEL && cpd_report_wanted("REQUEST POSITION REPORT") == CPD_REP_POSITION_REPORT);
    CHECK(cpd_report_wanted("CONFIRM NEXT WAYPOINT ETA") == CPD_REP_NEXT_ETA && cpd_report_wanted("WHEN CAN YOU ACCEPT FL390") == CPD_REP_FREE);
    start(); connect_atc("XXAA");
    up("XXAA", "/DATA2/40//Y/CONFIRM ASSIGNED LEVEL"); q = cpd_box(&c, 0)->id;
    { CpdAnswer a[3]; CHECK(cpd_answers(cpd_find(&c, q), a) == 1 && a[0] == CPD_STANDBY); }
    id = cpd_compose_reply(&c, q, "ASSIGNED LEVEL FL370", t, t); CHECK(id && cpd_box(&c, 0)->id == id);
    CHECK(cpd_send(&c, id, t) && LAST("/data2/2/40/N/ASSIGNED LEVEL FL370")); ack(); tick(6);
    CHECK(cpd_find(&c, q)->status == CPD_CLOSED && cpd_find(&c, id)->status == CPD_CLOSED && !cpd_box(&c, 0));
    id = cpd_compose(&c, NULL, "Y", "REQUEST CLIMB TO FL390", t, t); cpd_send(&c, id, t); ack();       /* an answer that comes at once */
    up("XXAA", "/DATA2/41/3/WU/CLIMB TO @FL390@"); tick(6);
    CHECK(cpd_find(&c, id)->status == CPD_CLOSED && cpd_box(&c, 0) && cpd_box(&c, 0)->min == 41 && cpd_box(&c, 0)->status == CPD_OPEN);
}
static void test_clearance(void)
{
    unsigned id;
    start();
    id = cpd_compose_dcl(&c, "XXAA", "A388", "XXAA", "XXBB", "B12", 'N', "", t, t);
    CHECK(cpd_send(&c, id, t) && !strcmp(sent[0].type, "telex") && LAST("REQUEST PREDEP CLEARANCE \nTEST388 A388 TO XXBB \nAT XXAA STAND B12 \nATIS N")); ack(); tick(6);
    up("XXAA", "/DATA2/55//NE/FSM 1455 261223 XXAA TEST388@TEST388@ RCD RECEIVED @REQUEST BEING PROCESSED @STANDBY");
    id = cpd_box(&c, 0)->id; CHECK(cpd_answers(cpd_find(&c, id), (CpdAnswer[3]){0}) == 0); cpd_close(&c, id, t); CHECK(!cpd_find(&c, id)->box);
    up("XXAA", "/DATA2/56//WU/CLD 1455 261223 XXAA PDC 018 TEST388 CLRD TO @XXBB@ OFF @26R@ VIA @ABCD1N@ SQUAWK @2547@ NEXT FREQUENCY @118.705@ ATIS @N@");
    id = cpd_box(&c, 0)->id; CHECK(cpd_answers(cpd_find(&c, id), (CpdAnswer[3]){0}) == 3);   /* not logged on, still our clearance */
    CHECK(cpd_answer(&c, id, CPD_WILCO, t) && LAST("/data2/1/56/N/WILCO") && !strcmp(sent[nsent - 1].to, "XXAA")); ack();
    start(); id = cpd_compose_ocl(&c, "XXOO", "LIMRI", "1432Z", "M.85", "FL370", "", t, t);
    CHECK(cpd_send(&c, id, t) && LAST("/data2/1//N/OCEANIC REQUEST\nTEST388 \nENTRY POINT:LIMRI\nAT:1432Z \nREQ:M.85 FL370"));
}
static void test_strangers(void)
{
    int i, atc = 0; CpdMsg *m;
    start(); connect_atc("XXAA"); events();
    up("JOKER", "/DATA2/9//WU/DESCEND TO @FL100@");            /* a CPDLC text of someone else: to read, never to answer */
    m = cpd_box(&c, 0); CHECK(m && m->kind == CPD_OTHER && cpd_answers(m, (CpdAnswer[3]){0}) == 0 && !(events() & (CPD_EV_RING | CPD_EV_RING_URGENT)));
    up("JOKER", "/DATA2/10//NE/LOGOFF"); CHECK(c.link == CPD_CONNECTED);
    for (i = 0; i < 9; ++i) cpd_receive(&c, "OPS", "telex", "LOADSHEET 1/2", t, t);
    up("XXAA", "/DATA2/11//WU/IMMEDIATELY DESCEND TO @FL100@"); CHECK(events() & CPD_EV_RING_URGENT);
    for (i = 0; i < CPD_RECORD; ++i) if (c.msg[i].id && c.msg[i].box == 1 && c.msg[i].kind == CPD_ATC) ++atc;
    CHECK(atc == 1);                                          /* full of telexes: the ATC message has room at once */
    for (i = 0; i < 300; ++i) { char s[40]; snprintf(s, sizeof s, "/DATA2/%d//NE/INFO %d", 100 + i, i); up("XXAA", s); if ((m = cpd_box(&c, 0))) { cpd_read(&c, m->id); cpd_close(&c, m->id, t); } }
    CHECK(c.next_id > 300 && c.note == CPD_NOTE_BOX_FULL);
    m = cpd_box(&c, 0); CHECK(m && m->urgent && m->status == CPD_OPEN);      /* the unanswered clearance was never pushed out */
}
static CpdDemo demo;
static unsigned demo_out(void *ctx, const char *to, const char *type, const char *packet) { out(ctx, to, type, packet); return cpd_demo_send(&demo, c.callsign, to, type, packet, t); }
static void demo_run(double s)
{
    double e = t + s; char from[CPD_CALL], text[300];
    for (; t < e; t += 0.5) { cpd_sent(&c, demo.ticket, 1, t); while (cpd_demo_poll(&demo, t, from, text, sizeof text)) cpd_receive(&c, from, "cpdlc", text, t, t); cpd_update(&c, t, t); }
}
static void test_demo(void)
{
    unsigned id;
    start(); memset(&demo, 0, sizeof demo); demo.clearance = -1; c.send = demo_out;
    cpd_notify(&c, "XXAA", t, t); demo_run(10); CHECK(c.link == CPD_CONNECTED && !strcmp(c.unit, "XXAA DEMO CONTROL") && !cpd_box(&c, 0));
    demo_run(40); CHECK(cpd_box(&c, 0) && strstr(cpd_box(&c, 0)->text, "SQUAWK") && cpd_answer(&c, cpd_box(&c, 0)->id, CPD_WILCO, t)); demo_run(6); CHECK(!cpd_box(&c, 0));      /* at the gate */
    cpd_disconnect(&c, t, t); demo_run(60); demo.airborne = 1; cpd_notify(&c, "XXAA", t, t); demo_run(50);
    CHECK(cpd_box(&c, 0) && strstr(cpd_box(&c, 0)->text, "PRESENT SPEED") && cpd_answer(&c, cpd_box(&c, 0)->id, CPD_WILCO, t)); demo_run(6); CHECK(!cpd_box(&c, 0));      /* in the air */
    id = cpd_compose(&c, NULL, "Y", "REQUEST DIRECT TO ABCDE DUE TO WEATHER", t, t); cpd_send(&c, id, t); demo_run(10);
    CHECK(cpd_box(&c, 0) && !strcmp(cpd_box(&c, 0)->text, "PROCEED DIRECT TO @ABCDE@") && cpd_find(&c, id)->status == CPD_CLOSED);
    cpd_answer(&c, cpd_box(&c, 0)->id, CPD_UNABLE, t); demo_run(6);
    id = cpd_compose_dcl(&c, "XXAA", "A388", "XXAA", "XXBB", "", 'A', "", t, t); cpd_send(&c, id, t); demo_run(10); CHECK(cpd_box(&c, 0)); cpd_close(&c, cpd_box(&c, 0)->id, t);
    demo_run(20); CHECK(cpd_box(&c, 0) && cpd_answers(cpd_box(&c, 0), (CpdAnswer[3]){0}) == 3 && cpd_frequency_khz(cpd_box(&c, 0)->text) == 121755);
    cpd_answer(&c, cpd_box(&c, 0)->id, CPD_WILCO, t); demo_run(8); CHECK(cpd_box(&c, 0) && strstr(cpd_box(&c, 0)->text, "CONFIRMED"));
    cpd_disconnect(&c, t, t); demo_run(100); CHECK(c.link == CPD_NO_ATC && demo.n == 0);
    /* the LOGOFF to one unit does not take away the clearance another one still owes */
    cpd_notify(&c, "XXAA", t, t); demo_run(10); id = cpd_compose_dcl(&c, "XXDP", "A388", "XXDP", "XXBB", "", 'A', "", t, t); cpd_send(&c, id, t); demo_run(10); CHECK(demo.n == 2);
    cpd_disconnect(&c, t, t); CHECK(demo.n == 1); demo_run(30); CHECK(cpd_box(&c, -1) && strstr(cpd_box(&c, 0)->text, "CLD 1201") && cpd_answers(cpd_box(&c, 0), (CpdAnswer[3]){0}) == 3);
}
static void test_fuzz(void)
{
    static const char *const seeds[] = {"ok {XXAA cpdlc {/data2/21//WU/PROCEED DIRECT TO @ABCDE@}} {OPS telex {HELLO}}", "ok {XXAA cpdlc {/data2/6//NE/HANDOVER @XXBB@}}",
        "error {callsign already in use}", "ok {XXAA cpdlc {/data2/99999999999999999999/-1/Y/CONTACT @128.275@}}", "ok {{{{}}}} {", "/data2/////"};
    static char buf[5000]; int n, i, k; srand(7);
    start(); connect_atc("XXAA");
    for (n = 0; n < 200000; ++n) {
        const char *rest, *p; char err[40], from[CPD_CALL], type[8]; static char text[CPD_TEXT]; char rows[8][64];
        snprintf(buf, sizeof buf, "%s", seeds[rand() % 6]);
        k = (int)strlen(buf);
        for (i = rand() % 6; i > 0; --i) buf[rand() % k] = (char)(rand() % 3 ? "{}/@_ \n09A"[rand() % 10] : rand());
        if (!cpd_reply(buf, &rest, err, sizeof err)) continue;
        for (p = rest; (p = cpd_reply_next(p, from, type, text, sizeof text)); ) {
            cpd_receive(&c, from, type, text, t, t); cpd_layout(text, 1 + rand() % 60, rows, 8); cpd_frequency_khz(text);
        }
        if (!(rand() % 4)) { CpdMsg *m = cpd_box(&c, rand() % 3 - 1); if (m) { cpd_answer(&c, m->id, (CpdAnswer)(rand() % CPD_ANSWERS), t); if (nsent) cpd_sent(&c, (unsigned)nsent, rand() % 2, t); cpd_close(&c, m->id, t); } }
        if (nsent > 60) nsent = 0;
        t += rand() % 3; cpd_update(&c, t, t);
    }
    memset(buf, 'A', sizeof buf - 1); buf[sizeof buf - 1] = 0; cpd_receive(&c, "XXAA", "cpdlc", buf, t, t);
    CHECK(1);
}
static char atis_letter(const char *in, const char *want)
{
    char out[100]; char l = cpd_atis(in, out, sizeof out);
    if (strcmp(out, want)) { ++fails; printf("FAIL atis: %s\n", out); }
    ++checks; return l;
}
static void test_atis(void)
{
    char small[6];
    CHECK(atis_letter("XXA ATIS INFO V 1451Z. 27010KT", "XXA ATIS INFO V 1451Z. 27010KT") == 'V');
    CHECK(atis_letter("this is  Xx\ninformation Kilo\r\ntime 1220 ", "THIS IS XX INFORMATION KILO TIME 1220") == 'K');
    CHECK(atis_letter("XXAA ATIS X-RAY QNH 1013", "XXAA ATIS X-RAY QNH 1013") == 'X');
    CHECK(atis_letter("INFORMATION CALL TOWER. ATIS: B", "INFORMATION CALL TOWER. ATIS: B") == 'B');
    CHECK(atis_letter("INFO A AND LATER INFO B", "INFO A AND LATER INFO B") == 'A');
    CHECK(atis_letter("RWY 25C\xc2\xb0 IN USE", "RWY 25C IN USE") == 0 && atis_letter("", "") == 0 && atis_letter("INFO 7", "INFO 7") == 0);
    CHECK(cpd_atis("INFO C AND MORE", small, sizeof small) == 'C' && !strcmp(small, "INFO"));
}
int main(void)
{
    test_atis();
    test_reply(); test_packet(); test_layout(); test_values(); test_logon(); test_handover(); test_failed_answer(); test_old_unit(); test_requests(); test_reports(); test_clearance(); test_strangers(); test_demo(); test_fuzz();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
