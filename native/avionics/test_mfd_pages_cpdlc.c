/* the live ATCCOM pages in the MFD's own software renderer: clicks, typed entries, the messages that come out, pictures */
#define PAGES_H_MAIN pages_h_main
#include "test_mfd_pages_h.c"
#include "a380x_mfd_page_cpdlc.h"

static Cpdlc core;
static char sent[8][300]; static int nsent;
static char last_print[20];
static const char *status_text = "", *from_airport = "XXDP";
static unsigned k_send(void *x, const char *to, const char *type, const char *packet) { (void)x; snprintf(sent[nsent % 8], 300, "%s %s %s", to, type, packet); return (unsigned)++nsent; }
static int k_notify(void *x, const char *s) { (void)x; return cpd_notify(&core, s, g_t, 52920); }
static void k_disconnect(void *x) { (void)x; cpd_disconnect(&core, g_t, 52920); }
static int k_station(void *x, int i, char o[CPD_CALL]) { static const char *const s[2] = {"XXAA", "XXBB"}; (void)x; if (i > 1) return 0; snprintf(o, CPD_CALL, "%s", s[i]); return 1; }
static int k_value(void *x, int what, char *o, size_t n)
{
    const char *const v[] = {from_airport, "XXAR", "ALPHA", "BRAVO", "CHARL", NULL, "K", "FL350", "M.85"};
    (void)x;
    if (!v[what]) return 0;
    snprintf(o, n, "%s", v[what]);
    return 1;
}
static int k_report(void *x, CpdReport r, char *o, size_t n) { (void)x; if (r == CPD_REP_SQUAWK) return 0; snprintf(o, n, "%s", r == CPD_REP_LEVEL ? "PRESENT LEVEL FL350" : "POSITION REPORT OVHD: ALPHA AT 1440Z/FL350"); return 1; }
static int k_print(void *x, unsigned id) { (void)x; snprintf(last_print, sizeof last_print, "%u", id); return 1; }
static const char *k_status(void *x) { (void)x; return status_text; }
static const char *asked_text = "";
static const char *k_asked(void *x) { (void)x; return asked_text; }
static double k_now(void *x) { (void)x; return g_t; }
static double k_utc(void *x) { (void)x; return 52920; }
static int says_on(MfdSide s, const char *words)           /* a text of the page shown last */
{
    const MfdDrawList *dl = a380x_mfd_display_list(&g_mfd, s);
    size_t n = strlen(words); uint32_t i, k;
    for (i = 0; i < dl->cmd_count; ++i) if (dl->cmds[i].kind == MFD_CMD_TEXT) for (k = 0; k + n <= dl->cmds[i].count; ++k) if (!memcmp(dl->text + dl->cmds[i].first + k, words, n)) return 1;
    return 0;
}
static int says(const char *words) { return says_on(MFD_CAPT, words); }
static int clean(void)                                     /* no marker of the mailbox in a text: it moves the letters, and another program may refuse it */
{
    const MfdDrawList *dl = a380x_mfd_display_list(&g_mfd, MFD_CAPT); uint32_t i;
    for (i = 0; i < dl->text_len; ++i) if ((unsigned char)dl->text[i] < 32) return 0;
    return !dl->overflowed;
}
#define shot(name) do { shot(name); CHECK(clean()); } while (0)
static const char *green(void)                             /* the green lines of a page as one text */
{
    static char o[2000]; const MfdDrawList *dl = a380x_mfd_display_list(&g_mfd, MFD_CAPT); uint32_t i;
    for (o[0] = 0, i = 0; i < dl->cmd_count; ++i) if (dl->cmds[i].kind == MFD_CMD_TEXT && dl->cmds[i].color == MFD_COL_GREEN && dl->cmds[i].a[1] > 720) snprintf(o + strlen(o), sizeof o - strlen(o), "%s%.*s", o[0] ? " " : "", (int)dl->cmds[i].count, dl->text + dl->cmds[i].first);
    return o;
}
static MfdColor ink(const char *word)                      /* the colour of a text, MFD_COL_COUNT: it is not there */
{
    const MfdDrawList *dl = a380x_mfd_display_list(&g_mfd, MFD_CAPT); uint32_t i;
    for (i = 0; i < dl->cmd_count; ++i) if (dl->cmds[i].kind == MFD_CMD_TEXT && dl->cmds[i].count == strlen(word) && !memcmp(dl->text + dl->cmds[i].first, word, dl->cmds[i].count)) return (MfdColor)dl->cmds[i].color;
    return MFD_COL_COUNT;
}
static MfdColor arrow(int k)                               /* of the four at the right of MSG RECORD */
{
    const MfdDrawList *dl = a380x_mfd_display_list(&g_mfd, MFD_CAPT); uint32_t i; float y = 161 + 42.0f * (float)k;
    for (i = 0; i < dl->cmd_count; ++i) if (dl->cmds[i].kind == MFD_CMD_TRIANGLE || dl->cmds[i].kind == MFD_CMD_POLYGON) { const MfdPoint *p = &dl->points[dl->cmds[i].first]; if (p->x > 710 && p->x < 752 && p->y > y && p->y < y + 42) return (MfdColor)dl->cmds[i].color; }
    return MFD_COL_COUNT;
}
static void pick(float group, int nth, float below) { click(668, group); frames(2); click(648, group + below + 36.0f * (float)nth); frames(2); }
static const char *draft(void) { CpdMsg *m = cpd_box(&core, 0); return m && m->status == CPD_DRAFT ? m->text : ""; }

static void test_cockpit(void)
{
    static const char *const lateral[5] = {"ABCDE1234", "20L", "30R", "270", "360"};
    char text[2100] = "", want[400]; int i;
    /* each pilot has his own page: what one types is not in the other's fields */
    a380x_mfd_navigate(&g_mfd, MFD_FO, "atccom/request"); go("atccom/request"); CHECK(says("SELECT A REQUEST") && says_on(MFD_FO, "SELECT A REQUEST"));
    pick(171, 0, 39); CHECK(!says("SELECT A REQUEST") && says_on(MFD_FO, "SELECT A REQUEST")); click(95, 916); frames(2);
    a380x_mfd_navigate(&g_mfd, MFD_FO, "atccom/report-modify"); go("atccom/report-modify"); click(100, 475); type("MY OWN WORDS"); commit_wait(); CHECK(says("MY OWN WORDS") && !says_on(MFD_FO, "MY OWN WORDS"));
    click(100, 475); for (i = 0; i < 12; ++i) key(MFD_KEY_BACKSPACE, 0); commit_wait();
    a380x_mfd_navigate(&g_mfd, MFD_FO, "atccom/connect"); go("atccom/connect"); click(360, 190); type("XXZZ"); commit_wait(); CHECK(says("XXZZ") && !says_on(MFD_FO, "XXZZ"));
    a380x_mfd_navigate(&g_mfd, MFD_FO, "atccom/msg-record"); frames(2);
    /* the finished text of five requests is all there */
    go("atccom/request"); for (i = 0; i < 5; ++i) { pick(217, i, 39); click(116, 219 + 110.0f * (float)i); type(lateral[i]); commit_wait(); }
    shot("18_request_five"); snprintf(want, sizeof want, "%s", green()); click(674, 916); frames(2); CHECK(!strcmp(want, draft()) && strstr(want, "GROUND TRACK 360")); if (draft()[0]) cpd_close(&core, cpd_box(&core, 0)->id, g_t);
    /* the letter of an ATIS */
    pick(309, 0, 39); click(345, 344); type("7"); commit_wait(); CHECK(mfd_msg_has_id(&g_atcq, MFD_MSG_ATC_FORMAT_ERROR)); mfd_msg_init(&g_atcq); click(95, 916); frames(2);
    /* a long question: its values without markers, its end is not lost in silence */
    cpd_receive(&core, "XXCC", "cpdlc", "/DATA2/20//Y/REPORT CROSSING @ALPHA@ AND THEN CONFIRM ASSIGNED LEVEL AND SPEED AND THE TIME OF YOUR NEXT WAYPOINT AND ALL OF THE OTHERS", g_t, 53100); frames(2);
    go("atccom/report-modify"); shot("19_report_long"); CHECK(says("ALPHA") && says("..."));
    /* a long text on more than one page, down to its last word */
    for (i = 0; i < 390; ++i) snprintf(text + strlen(text), sizeof text - strlen(text), "W%03d ", i);
    snprintf(text + strlen(text), sizeof text - strlen(text), "END");
    cpd_receive(&core, "XXCC", "telex", text, g_t, 53100); frames(2);
    for (i = 0; i < 20; ++i) { char m[60]; snprintf(m, sizeof m, "/DATA2/%d//NE/LINE %d", 30 + i, i); cpd_receive(&core, "XXCC", "cpdlc", m, g_t, 53100); }
    go("atccom/msg-record"); CHECK(arrow(0) == MFD_COL_CSS_GREY && arrow(1) == MFD_COL_CSS_GREY && arrow(2) == MFD_COL_WHITE && arrow(3) == MFD_COL_WHITE);       /* at the newest: nothing further up */
    for (i = 0; i < 12; ++i) { click(731, 161 + 42 * 3 + 21); } frames(2); CHECK(arrow(0) == MFD_COL_WHITE && arrow(2) == MFD_COL_CSS_GREY && arrow(3) == MFD_COL_CSS_GREY); shot("20_record_end");
    for (i = 0; i < 12; ++i) click(731, 161 + 21);
    for (i = 0; i < 20; ++i) click(731, 161 + 42 * 2 + 21);
    frames(2); CHECK(says("W000")); click(640, 239); frames(2); CHECK(says("W000") && !says("END")); shot("21_expand_long"); CHECK(says("PG 1/2")); click(384, 915); frames(2); CHECK(says("END") && says("PG 2/2") && !says("W000")); shot("22_expand_long_2");
    /* nobody to talk to: grey keys and one plain hint, not a message about a unit that never was there */
    cpd_disconnect(&core, g_t, 53100); core.note = CPD_NOTE_NONE; go("atccom/request"); pick(423, 0, 39); shot("23_no_atc");
    CHECK(says("NO ACTIVE ATC") && ink("MAILBOX") == MFD_COL_DARK_GREY); click(674, 916); frames(2); CHECK(core.note == CPD_NOTE_NONE); click(95, 916); frames(2);
    while (cpd_box(&core, 0)) { cpd_box(&core, 0)->status = CPD_CLOSED; cpd_close(&core, cpd_box(&core, 0)->id, g_t); }
    go("atccom/report-modify"); shot("24_no_atc_report"); CHECK(says("NO ACTIVE ATC") && !says("REPORT TO ACTIVE ATC") && ink("LEVEL") == MFD_COL_DARK_GREY);
    click(380, 262); frames(2); CHECK(core.note == CPD_NOTE_NONE);
}

int main(int argc, char **argv)
{
    A380XMfdAtcLink l = {NULL, &core, k_notify, k_disconnect, k_station, k_value, k_report, k_print, k_status, k_asked, k_now, k_utc};
    snprintf(g_dir, sizeof g_dir, "%s", argc > 1 ? argv[1] : ".");
    if (!mfd_font_decode(g_atlas)) return 1;
    a380x_mfd_page_data_register(); a380x_mfd_page_position_register(); a380x_mfd_page_surv_register();
    a380x_mfd_page_atccom_register(); a380x_mfd_page_fcubkup_register();
    a380x_mfd_page_cpdlc_register();                                    /* after the old ones: they are replaced */
    h_values(); h_reset(); a380x_mfd_atccom_reset();
    go("atccom/connect"); go("atccom/request"); go("atccom/msg-record"); go("atccom/report-modify/position");       /* without a datalink: no crash */
    cpd_init(&core); core.send = k_send; cpd_callsign(&core, "TEST388", g_t, 52920);
    a380x_mfd_cpdlc_set_link(&l);

    status_text = "VHF3 NOT IN DATA"; go("atccom/connect"); shot("1_connect_off"); status_text = "";
    asked_text = "XXCC"; shot("1_connect_asked"); CHECK(says("LOOKING FOR XXCC")); asked_text = ""; frames(2); CHECK(!says("LOOKING"));
    click(360, 190); type("XX@"); type("CC"); commit_wait(); shot("2_connect_typed");
    click(615, 190); frames(2); CHECK(core.link == CPD_NOTIFIED && nsent == 1 && !strcmp(sent[0], "XXCC cpdlc /data2/1//Y/REQUEST LOGON"));
    cpd_sent(&core, 1, 1, g_t); shot("3_connect_waiting");
    cpd_receive(&core, "XXCC", "cpdlc", "/DATA2/5/1/NE/LOGON ACCEPTED", g_t, 52920);
    cpd_receive(&core, "XXCC", "cpdlc", "/DATA2/6//NE/CURRENT ATC UNIT@_@XXCC@_@TEST CONTROL", g_t, 52920); frames(2);
    CHECK(core.link == CPD_CONNECTED); shot("4_connect_active"); CHECK(says("XXCC") && ink("NOTIFY") == MFD_COL_DARK_GREY);      /* the unit is active already */

    go("atccom/request"); shot("5_request_empty");
    click(668, 217); frames(2); shot("6_request_menu"); click(648, 256); frames(2);                 /* LATERAL > DIRECT TO */
    click(335, 219); frames(2); shot("7_request_fpln"); click(335, 256); frames(2);                 /* F-PLN > first waypoint */
    click(668, 469); frames(2); click(648, 508); frames(2); shot("8_request_two");                  /* ADD TEXT > DUE TO WEATHER */
    click(674, 916); frames(2); CHECK(!strcmp(draft(), "REQUEST DIRECT TO ALPHA DUE TO WEATHER"));
    { CpdMsg *m = cpd_box(&core, 0); CHECK(m && !strcmp(m->ra_text, "Y") && !strcmp(m->station, "XXCC") && nsent == 1); if (m) { CHECK(cpd_send(&core, m->id, g_t) && !strcmp(sent[1], "XXCC cpdlc /data2/2//Y/REQUEST DIRECT TO ALPHA DUE TO WEATHER")); cpd_sent(&core, 2, 1, g_t); } }
    click(668, 171); frames(2); click(648, 210); frames(2);                                         /* VERTICAL > CLIMB TO, typed */
    click(116, 218); type("390"); commit_wait(); click(668, 309); frames(1); key(MFD_KEY_ESC, 0);
    shot("9_request_climb"); click(674, 916); frames(2); CHECK(!strcmp(draft(), "REQUEST CLIMB TO FL390"));
    cpd_close(&core, cpd_box(&core, 0)->id, g_t);
    click(668, 171); frames(2); click(648, 210); frames(2); click(116, 218); type("999"); commit_wait();
    CHECK(mfd_msg_has_id(&g_atcq, MFD_MSG_ATC_ENTRY_OUT_OF_RANGE)); shot("10_request_range"); mfd_msg_init(&g_atcq);
    click(674, 916); frames(2); CHECK(!draft()[0]); click(95, 916); frames(2);                      /* not complete: nothing; CANCEL */
    click(668, 171); frames(2); click(648, 318); frames(2); click(116, 218); type("350"); commit_wait(); click(346, 218); type("390"); commit_wait();
    click(674, 916); frames(2); CHECK(!strcmp(draft(), "REQUEST BLOCK FL350 TO FL390")); cpd_close(&core, cpd_box(&core, 0)->id, g_t);
    click(668, 217); frames(2); click(648, 292); frames(2); click(116, 218); type("20L"); commit_wait();
    click(674, 916); frames(2); CHECK(!strcmp(draft(), "REQUEST WEATHER DEVIATION UP TO 20NM LEFT OF ROUTE")); cpd_close(&core, cpd_box(&core, 0)->id, g_t);
    click(668, 423); frames(2); click(648, 498); frames(2); click(256, 180); type("GOOD MORNING FROM US"); commit_wait(); shot("11_request_free");
    click(674, 916); frames(2); CHECK(!strcmp(draft(), "GOOD MORNING FROM US") && !strcmp(cpd_box(&core, 0)->ra_text, "N")); cpd_close(&core, cpd_box(&core, 0)->id, g_t);

    click(668, 309); frames(2); click(648, 348); frames(2); shot("12_departure");                   /* CLEARANCE > DEPARTURE */
    click(380, 293); type("B26"); commit_wait(); click(674, 916); frames(2);
    CHECK(!strcmp(draft(), "REQUEST PREDEP CLEARANCE \nTEST388 A388 TO XXAR \nAT XXDP STAND B26 \nATIS K") && !strcmp(cpd_box(&core, 0)->station, "XXDP"));
    cpd_close(&core, cpd_box(&core, 0)->id, g_t);
    click(668, 309); frames(2); click(648, 384); frames(2);                                         /* CLEARANCE > OCEANIC */
    click(380, 193); type("XXOC"); commit_wait(); click(380, 243); type("MALOT"); commit_wait(); click(370, 293); type("1523"); commit_wait();
    shot("13_oceanic"); click(674, 916); frames(2);
    CHECK(strstr(draft(), "OCEANIC REQUEST\nTEST388 \nENTRY POINT:MALOT\nAT:1523") != NULL); cpd_close(&core, cpd_box(&core, 0)->id, g_t);
    click(668, 309); frames(2); click(648, 348); frames(2); click(380, 293); type("B26"); commit_wait();      /* left half filled, then a new flight from another airport */
    a380x_mfd_cpdlc_reset(); from_airport = "XXNW"; frames(2); click(668, 309); frames(2); click(648, 348); frames(2); click(674, 916); frames(2);
    CHECK(strstr(draft(), "AT XXNW") && !strstr(draft(), "B26") && !strcmp(cpd_box(&core, 0)->station, "XXNW")); if (draft()[0]) cpd_close(&core, cpd_box(&core, 0)->id, g_t);

    cpd_receive(&core, "XXCC", "cpdlc", "/DATA2/7//Y/CONFIRM LEVEL", g_t, 52980); frames(2);
    go("atccom/report-modify/position"); shot("14_report"); click(380, 262); frames(2);
    CHECK(!strcmp(draft(), "PRESENT LEVEL FL350") && cpd_box(&core, 0)->mrn == 7); cpd_close(&core, cpd_box(&core, 0)->id, g_t);
    click(620, 346); frames(2); CHECK(mfd_msg_has_id(&g_atcq, MFD_MSG_ATC_NO_SYS_DATA)); mfd_msg_init(&g_atcq);
    cpd_receive(&core, "XXCC", "cpdlc", "/DATA2/8//WU/CLIMB TO AND MAINTAIN @FL390@ REPORT REACHING. THEN PROCEED DIRECT TO @ALPHA@ AND CONTINUE AS FILED, EXPECT FURTHER CLIMB AFTER @BRAVO@", g_t, 53040);
    { unsigned id = 0; int i; for (i = 0; i < CPD_RECORD; ++i) if (core.msg[i].id && core.msg[i].min == 8 && core.msg[i].dir == CPD_UP) id = core.msg[i].id; CHECK(cpd_answer(&core, id, CPD_WILCO, g_t)); cpd_sent(&core, (unsigned)nsent, 1, g_t); }
    go("atccom/msg-record"); shot("15_record"); click(640, 239); frames(2); CHECK(!strcmp(a380x_mfd_active_uri(&g_mfd, MFD_CAPT), "atccom/msg-record/all-msg-expand")); shot("16_expand");
    click(672, 912); CHECK(last_print[0] && mfd_msg_has_id(&g_atcq, MFD_MSG_ATC_PRINTING)); mfd_msg_init(&g_atcq);
    click(95, 915); frames(2); click(95, 915); frames(2); shot("17_erase");
    test_cockpit();
    if (h_fail) { fprintf(stderr, "%d failed\n", h_fail); return 1; }
    printf("pages ok\n");
    return 0;
}
