/* pictures and keys of the mailbox; the renderer is the project's own test renderer */
#define main mfd_render_main
#include "test_mfd_render.c"
#undef main
#include "a380x_cpdlc_box.h"
static int fails, checks;
#define CHECK(x) do { ++checks; if (!(x)) { ++fails; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static char last[2300];
static unsigned sent_n;
static unsigned out(void *ctx, const char *to, const char *type, const char *packet) { (void)ctx; (void)to; (void)type; snprintf(last, sizeof last, "%s", packet); return ++sent_n; }
static Cpdlc c; static CpdBox v; static MfdDrawList dl;
static double t = 52920;
static const char *dir;
static int clash(void)                                     /* texts of one line that run into one another */
{
    uint32_t i, k;
    for (i = 0; i < dl.cmd_count; ++i) for (k = 0; k < i; ++k) {
        const MfdCmd *t[2] = {&dl.cmds[i], &dl.cmds[k]};
        float x[2], w[2];
        int n;
        if (t[0]->kind != MFD_CMD_TEXT || t[1]->kind != MFD_CMD_TEXT || fabsf(t[0]->a[1] - t[1]->a[1]) > 14) continue;
        for (n = 0; n < 2; ++n) {
            w[n] = (float)t[n]->count * mfd_char_advance(t[n]->size);
            x[n] = t[n]->a[0] - w[n] * (t[n]->anchor == MFD_ANCHOR_CENTER ? 0.5f : t[n]->anchor == MFD_ANCHOR_RIGHT ? 1.0f : 0.0f);
        }
        if (x[0] + 1 < x[1] + w[1] && x[1] + 1 < x[0] + w[0]) { printf("%.*s | %.*s\n", (int)t[1]->count, dl.text + t[1]->first, (int)t[0]->count, dl.text + t[0]->first); return 1; }
    }
    return 0;
}
static MfdColor ink(const char *word)                      /* the colour of a text, MFD_COL_COUNT: it is not there */
{
    uint32_t i;
    mfd_draw_reset(&dl); cpd_box_draw(&dl, &c, &v);
    for (i = 0; i < dl.cmd_count; ++i) if (dl.cmds[i].kind == MFD_CMD_TEXT && dl.cmds[i].count == strlen(word) && !memcmp(dl.text + dl.cmds[i].first, word, dl.cmds[i].count)) return (MfdColor)dl.cmds[i].color;
    return MFD_COL_COUNT;
}
static void shot(const char *name)
{
    mfd_draw_reset(&dl); cpd_box_draw(&dl, &c, &v); CHECK(dl.cmd_count > 0 && dl.cmd_count < 200); CHECK(!clash());
    memset(g_img, 0, sizeof g_img); render(&dl); if (dir) write_ppm(dir, name);
}
static int shown(const char *words) { mfd_draw_reset(&dl); cpd_box_draw(&dl, &c, &v); dl.text[dl.text_len] = 0; return strstr(dl.text, words) != NULL; }
static CpdDo press(float x, float y) { return cpd_box_key(&c, &v, cpd_box_hit(x, y), t); }
static void up(const char *from, const char *text) { cpd_receive(&c, from, "cpdlc", text, t, t); }
static void run(double s) { double e = t + s; cpd_sent(&c, sent_n, 1, t); for (; t < e; t += 0.5) cpd_update(&c, t, t); }
int main(int argc, char **argv)
{
    unsigned id;
    dir = argc > 1 ? argv[1] : NULL;
    mfd_font_decode(g_atlas);
    cpd_init(&c); c.send = out; cpd_box_init(&v); cpd_callsign(&c, "TEST388", t, t);
    snprintf(v.service, sizeof v.service, "NO DATALINK"); shot("0_off"); v.service[0] = 0;
    /* over the live page of the helper, which draws a frame and RECALL, CLOSE and PRINT of its own: nothing of it is left at the edges */
    mfd_draw_reset(&dl); mfd_draw_fill_rect(&dl, mfd_rect(0, 0, 768, 1024), MFD_COL_WHITE); cpd_box_draw(&dl, &c, &v); render(&dl);
    { int y, left = 0; for (y = 768; y < 1024; ++y) left += g_img[y * 768 * 3] > 250 || g_img[(y * 768 + 767) * 3] > 250; CHECK(!left); }
    CHECK(ink("RECALL") == MFD_COL_DARK_GREY && ink("CLOSE") == MFD_COL_DARK_GREY && ink("PRINT") == MFD_COL_DARK_GREY);      /* nothing to show again, close or print */
    CHECK(cpd_box_hit(50, 1000) == CPD_KEY_RECALL && cpd_box_hit(700, 990) == CPD_KEY_PRINT && cpd_box_hit(300, 900) == CPD_KEY_NONE && cpd_box_hit(700, 845) == CPD_KEY_1);
    cpd_notify(&c, "XXAA", t, t); shot("1_notify"); run(1); up("XXAA", "/DATA2/0//NE/LOGON ACCEPTED");
    up("XXAA", "/DATA2/56//WU/CLD 1455 261223 XXAA PDC 018 @TEST388@ CLRD TO @XXBB@ OFF @26R@ VIA @ABCD1N@ SQUAWK @2547@ ADT @MDI@ NEXT FREQUENCY @118.705@ ATIS @N@ REPORT READY ON @121.980@ INITIAL CLIMB @5000FT@ QNH @1013@ AND THEN SOME MORE WORDS TO FILL A SECOND PAGE OF THIS MAILBOX MESSAGE FOR THE TEST");
    shot("2_long"); CHECK(press(700, 845) == CPD_DO_NOTHING && cpd_box_pick(&c, &v, CPD_WILCO, t) == CPD_DO_NOTHING); CHECK(press(50, 895) == CPD_DO_DRAW); shot("3_page2");
    CHECK(press(700, 845) == CPD_DO_DRAW && v.pick == CPD_WILCO); shot("4_picked"); CHECK(sent_n == 1);
    press(700, 895); CHECK(v.pick < 0 && sent_n == 1);                   /* CANCEL */
    press(700, 845); press(700, 845); CHECK(sent_n == 2 && !strcmp(last, "/data2/2/56/N/WILCO")); shot("5_sending");
    cpd_sent(&c, sent_n, 1, t); v.tuned_khz = 118705; shot("6_sent"); run(6); v.tuned_khz = 0; CHECK(!cpd_box(&c, 0));
    v.now = t; CHECK(ink("RECALL") == MFD_COL_WHITE); v.now = t + 301; CHECK(ink("RECALL") == MFD_COL_DARK_GREY); v.now = t;      /* five minutes long */
    CHECK(press(50, 990) == CPD_DO_DRAW && v.recall); shot("7_recall"); press(700, 790); CHECK(!v.recall);
    up("XXAA", "/DATA2/60//Y/CONFIRM ASSIGNED LEVEL"); CHECK(press(700, 845) == CPD_DO_REPLY); id = cpd_box(&c, 0)->id;
    CHECK(cpd_compose_reply(&c, id, "ASSIGNED LEVEL FL370", t, t)); v.demo = 1; shot("8_reply"); press(700, 845); CHECK(!strcmp(last, "/data2/3/60/N/ASSIGNED LEVEL FL370")); run(6); CHECK(!cpd_box(&c, 0));
    up("JOKER", "/DATA2/9//WU/DESCEND TO @FL100@"); up("XXAA", "/DATA2/61//WU/IMMEDIATELY DESCEND TO @FL330@"); shot("9_stranger");
    CHECK(cpd_box_pick(&c, &v, CPD_WILCO, t) == CPD_DO_NOTHING); press(50, 845); shot("10_urgent");
    CHECK(cpd_box_pick(&c, &v, CPD_WILCO, t) == CPD_DO_DRAW && cpd_box_pick(&c, &v, CPD_WILCO, t) == CPD_DO_DRAW && !strcmp(last, "/data2/4/61/N/WILCO"));
    run(6); press(700, 790); CHECK(!cpd_box(&c, 0));       /* the stranger's text needs no answer */
    up("XXAA", "/DATA2/62//WU/CLIMB TO @FL350@"); press(700, 845); press(700, 845); cpd_sent(&c, sent_n, 0, t);
    CHECK(shown("SEND FAILED") && shown("WILCO") && shown("UNABLE")); shot("11_answer_failed"); press(700, 790); CHECK(cpd_box(&c, 0));       /* all keys again, CLOSE is off */
    press(700, 845); CHECK(shown("WILCO ?")); press(700, 845); CHECK(sent_n == 6 && !strcmp(last, "/data2/6/62/N/WILCO") && !shown("SEND FAILED"));
    run(6); for (id = 0; id < 5; ++id) { up("XXAA", "/DATA2/70//WU/CLIMB TO @FL350@"); cpd_compose(&c, NULL, "Y", "REQUEST FL390", t, t); }
    CHECK(shown("10/10")); v.tuned_khz = 128705; shot("12_ten"); v.tuned_khz = 0;                       /* the frequency can be read next to the number of messages */
    snprintf(v.service, sizeof v.service, "VHF3 NOT IN DATA"); shot("13_ten"); snprintf(v.service, sizeof v.service, "FLT NBR IN USE"); shot("14_ten"); v.service[0] = 0;
    v.demo = 1; shot("15_ten"); CHECK(ink("PREV") == MFD_COL_WHITE && ink("CLOSE") == MFD_COL_WHITE);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
