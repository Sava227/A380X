/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "a380x_cpdlc_box.h"
#include <stdio.h>
#include <string.h>

#define BOX_CHARS 37           /* 528 px at 22 px letters (0.627 x size each) */
#define BOX_ROWS 7
#define BOX_MAX_ROWS 84        /* 12 pages */
static const char *const answer_name[CPD_ANSWERS] = {"WILCO", "UNABLE", "STANDBY", "ROGER", "AFFIRM", "NEGATIVE"};
/* the frame of FlyByWire's SD page: lines x 100, x 630, y 996; keys 50 px high */
static const struct { float x, y, w, h; } keys[CPD_KEYS] = {
    {0, 0, 0, 0}, {1, 769, 98, 50}, {1, 820, 98, 50}, {1, 871, 98, 50}, {1, 973, 98, 50},
    {631, 769, 136, 50}, {631, 820, 136, 50}, {631, 871, 136, 50}, {631, 922, 136, 50}, {631, 973, 136, 50},
};

static char rows[BOX_MAX_ROWS][64];

void cpd_box_init(CpdBox *v) { memset(v, 0, sizeof *v); v->pick = -1; v->pages = 1; }
CpdMsg *cpd_box_message(Cpdlc *c, CpdBox *v)
{
    CpdMsg *m = v->recall ? cpd_find(c, v->recall) : cpd_box(c, 0);
    if (!m) v->recall = 0;
    if ((m ? m->id : 0) != v->id) {                        /* another message: nothing is picked */
        v->id = m ? m->id : 0; v->pick = -1; v->page = v->seen = 0;
        v->pages = m ? (cpd_layout(m->text, BOX_CHARS, rows, BOX_MAX_ROWS) + BOX_ROWS - 1) / BOX_ROWS : 1;
        if (v->pages < 1) v->pages = 1;
    }
    if (v->pick >= 0 && (!m || m->status != CPD_OPEN)) v->pick = -1;
    return m;
}
static int all_seen(const CpdBox *v) { return v->seen + 1 >= v->pages; }
static int wants_reply(const CpdMsg *m) { return m->dir == CPD_UP && m->kind == CPD_ATC && m->min >= 0 && m->ra == CPD_RA_Y && m->status == CPD_OPEN; }
/* the labels of the keys 1 to 3 */
static void labels(const CpdMsg *m, const CpdBox *v, const char *l[3])
{
    CpdAnswer a[3];
    int i, n;
    l[0] = l[1] = l[2] = "";
    if (!m || v->recall) return;
    if (m->dir == CPD_DOWN) { if (m->status == CPD_DRAFT || m->status == CPD_FAILED) { l[0] = "SEND"; l[1] = "CANCEL"; } return; }
    if (!all_seen(v)) return;
    if (v->pick >= 0) { l[0] = "SEND"; l[1] = "CANCEL"; return; }
    n = cpd_answers(m, a);
    if (wants_reply(m)) { l[0] = "REPLY"; l[1] = n ? answer_name[a[0]] : ""; return; }
    for (i = 0; i < n; ++i) l[i] = answer_name[a[i]];
}
static int can_close(const Cpdlc *c, const CpdMsg *m, const CpdBox *v) { return m && (v->recall || cpd_closable(c, m)); }
/* what RECALL shows: the message closed last, not longer than five minutes ago */
static const CpdMsg *closed_last(const Cpdlc *c, double now)
{
    const CpdMsg *m = NULL;
    int i;
    for (i = 0; i < CPD_RECORD; ++i) {
        const CpdMsg *q = &c->msg[i];
        if (q->id && !q->box && (q->status == CPD_CLOSED || q->status == CPD_WAITING)
            && strcmp(q->text, "REQUEST LOGON") && strcmp(q->text, "LOGOFF") && now - q->since < 300 && (!m || q->since > m->since)) m = q;
    }
    return m;
}
static void key(MfdDrawList *dl, CpdKey k, const char *s, int enabled)      /* the colours of the MFD's keys */
{
    MfdRect r = mfd_rect(keys[k].x, keys[k].y, keys[k].w, keys[k].h);
    if (!s[0]) return;
    mfd_draw_box(dl, r, MFD_COL_DARKER_GREY, 2, MFD_COL_LIGHT_GREY, MFD_BEVEL_RAISED);
    mfd_draw_text(dl, MFD_FONT_ECAM, 21, enabled ? MFD_COL_WHITE : MFD_COL_DARK_GREY, MFD_ANCHOR_CENTER, r.x + r.w / 2, r.y + 33, s);
}
static MfdColor status_of(const CpdMsg *m, const CpdBox *v, char *out, size_t n)
{
    static const char *const names[] = {"OPEN", "READY TO SEND", "SENDING", "SENT", "SEND FAILED", "SENT", "CLOSED", "ABORTED"};
    if (v->recall) { snprintf(out, n, "RECALLED"); return MFD_COL_LIGHT_GREY; }
    if (v->pick >= 0) { snprintf(out, n, "%s ?", answer_name[v->pick]); return MFD_COL_CYAN; }
    if (m->status == CPD_FAILED || m->failed) { snprintf(out, n, "SEND FAILED"); return MFD_COL_AMBER; }
    if (m->dir == CPD_UP && m->answer >= 0) { snprintf(out, n, "%s %s", answer_name[m->answer], names[m->status]); return m->status == CPD_SENT ? MFD_COL_GREEN : MFD_COL_CYAN; }
    if (m->dir == CPD_UP && m->standby) { snprintf(out, n, "STANDBY SENT"); return MFD_COL_CYAN; }
    if (m->dir == CPD_UP) { snprintf(out, n, "%s", m->urgent ? "URGENT" : m->kind == CPD_OTHER ? "NOT ACTIVE ATC" : m->kind == CPD_TELEX ? "TELEX" : "OPEN"); return m->urgent || m->kind == CPD_OTHER ? MFD_COL_AMBER : MFD_COL_CYAN; }
    snprintf(out, n, "%s", names[m->status]);
    return m->status == CPD_SENT ? MFD_COL_GREEN : MFD_COL_CYAN;
}
static void row(MfdDrawList *dl, const char *s, float x, float y, float size, MfdColor normal)      /* \1 .. \2 in cyan */
{
    MfdColor col = normal;
    size_t i = 0, start;
    while (s[i]) {
        if (s[i] == 1) { col = MFD_COL_CYAN; ++i; continue; }
        if (s[i] == 2) { col = normal; ++i; continue; }
        for (start = i; s[i] > 2; ++i) {}
        if (!s[i] && start == i) break;
        mfd_draw_textn(dl, MFD_FONT_ECAM, size, col, MFD_ANCHOR_LEFT, x, y, s + start, i - start);
        x += mfd_char_advance(size) * (float)(i - start);
    }
}
void cpd_box_draw(MfdDrawList *dl, Cpdlc *c, CpdBox *v)
{
    CpdMsg *m = cpd_box_message(c, v);
    const char *l[3];
    char s[80];
    int i, n = 0, count = 0, place = 0;
    for (i = 0; i < CPD_RECORD; ++i) if (c->msg[i].id && c->msg[i].box == 1) { ++count; if (m && c->msg[i].id <= m->id) ++place; }
    mfd_draw_fill_rect(dl, mfd_rect(0, 768, 768, 256), MFD_COL_BLACK);      /* all of it: the live page has a frame and keys of its own here */
    mfd_draw_line(dl, 0, 765, 768, 765, 4, MFD_COL_WHITE);                   /* and this line in the same place */
    mfd_draw_line(dl, 100, 768, 100, 1024, 2, MFD_COL_WHITE);
    mfd_draw_line(dl, 630, 768, 630, 1024, 2, MFD_COL_WHITE);
    mfd_draw_line(dl, 100, 996, 630, 996, 2, MFD_COL_WHITE);
    mfd_draw_line(dl, 365, 996, 365, 1024, 2, MFD_COL_WHITE);
    if (m) {
        MfdColor sc = status_of(m, v, s, sizeof s), body = m->dir == CPD_DOWN ? MFD_COL_CYAN : m->status == CPD_SENT || m->status == CPD_CLOSED ? MFD_COL_GREEN : MFD_COL_WHITE;
        mfd_draw_text(dl, MFD_FONT_ECAM, 20, sc, MFD_ANCHOR_RIGHT, 622, 791, s);
        i = (int)(m->utc / 60) % 1440;
        snprintf(s, sizeof s, "%02d%02dZ %s %s", i / 60, i % 60, m->dir == CPD_UP ? "FROM" : "TO", m->station);
        mfd_draw_text(dl, MFD_FONT_ECAM, 20, MFD_COL_WHITE, MFD_ANCHOR_LEFT, 108, 791, s);
        n = cpd_layout(m->text, BOX_CHARS, rows, BOX_MAX_ROWS);
        if (v->page >= v->pages) v->page = 0;
        if (v->page > v->seen) v->seen = v->page;
        for (i = 0; i < BOX_ROWS && v->page * BOX_ROWS + i < n; ++i) row(dl, rows[v->page * BOX_ROWS + i], 108, 818.0f + 26.0f * (float)i, 22, body);
    }
    labels(m, v, l);
    key(dl, CPD_KEY_PREVIOUS, count > 1 ? "PREV" : "", 1);
    key(dl, CPD_KEY_NEXT, count > 1 ? "NEXT" : "", 1);
    snprintf(s, sizeof s, "PG %d/%d", v->page + 1, v->pages);
    key(dl, CPD_KEY_PAGE, v->pages > 1 ? s : "", 1);
    if (!all_seen(v) && m && m->dir == CPD_UP && m->ra != CPD_RA_NONE) mfd_draw_stroke_rect(dl, mfd_rect(1, 871, 98, 50), 3, MFD_COL_CYAN);   /* read on first */
    key(dl, CPD_KEY_RECALL, "RECALL", !v->recall && closed_last(c, v->now) != NULL);
    key(dl, CPD_KEY_CLOSE, "CLOSE", can_close(c, m, v));
    for (i = 0; i < 3; ++i) key(dl, (CpdKey)(CPD_KEY_1 + i), l[i], 1);
    key(dl, CPD_KEY_PRINT, "PRINT", m != NULL);
    if (c->link == CPD_NOTIFIED) snprintf(s, sizeof s, "NOTIFYING %s", c->next);
    else if (c->link == CPD_NO_ATC && !c->atc[0]) snprintf(s, sizeof s, "NO ACTIVE ATC");
    else snprintf(s, sizeof s, "ACTIVE ATC %s", c->atc);
    mfd_draw_text(dl, MFD_FONT_ECAM, 19, c->link >= CPD_CONNECTED ? MFD_COL_GREEN : MFD_COL_WHITE, MFD_ANCHOR_LEFT, 108, 1017, s);
    if (v->printed) mfd_draw_text(dl, MFD_FONT_ECAM, 19, v->printed > 0 ? MFD_COL_GREEN : MFD_COL_AMBER, MFD_ANCHOR_LEFT, 373, 1017, v->printed > 0 ? "PRINTING" : "PRINTER NOT AVAIL");
    else if (v->service[0]) mfd_draw_text(dl, MFD_FONT_ECAM, 19, MFD_COL_AMBER, MFD_ANCHOR_LEFT, 373, 1017, v->service);
    else if (v->tuned_khz) { snprintf(s, sizeof s, "VHF1 STBY %d.%03d", v->tuned_khz / 1000, v->tuned_khz % 1000); mfd_draw_text(dl, MFD_FONT_ECAM, 19, MFD_COL_GREEN, MFD_ANCHOR_LEFT, 373, 1017, s); }
    else if (v->demo) mfd_draw_text(dl, MFD_FONT_ECAM, 19, MFD_COL_MAGENTA, MFD_ANCHOR_LEFT, 373, 1017, "DEMO");
    if (count > 1 && !v->recall) {                         /* in the free place above RECALL */
        snprintf(s, sizeof s, "%d/%d", place, count);
        mfd_draw_text(dl, MFD_FONT_ECAM, 19, MFD_COL_WHITE, MFD_ANCHOR_CENTER, 50, 942, "MSG");
        mfd_draw_text(dl, MFD_FONT_ECAM, 19, MFD_COL_WHITE, MFD_ANCHOR_CENTER, 50, 965, s);
    }
}
CpdKey cpd_box_hit(float x, float y)
{
    int k;
    for (k = 1; k < CPD_KEYS; ++k) if (x >= keys[k].x && x < keys[k].x + keys[k].w && y >= keys[k].y && y < keys[k].y + keys[k].h) return (CpdKey)k;
    return CPD_KEY_NONE;
}
CpdDo cpd_box_key(Cpdlc *c, CpdBox *v, CpdKey k, double now)
{
    CpdMsg *m = cpd_box_message(c, v);
    const CpdMsg *closed;
    CpdAnswer a[3];
    int n, slot = (int)k - (int)CPD_KEY_1;
    if (m && k != CPD_KEY_NONE) cpd_read(c, m->id);
    switch (k) {
    case CPD_KEY_PREVIOUS: case CPD_KEY_NEXT:
        v->recall = 0;
        if ((m = cpd_box(c, k == CPD_KEY_NEXT ? 1 : -1))) cpd_read(c, m->id);
        return CPD_DO_DRAW;
    case CPD_KEY_PAGE: ++v->page; return CPD_DO_DRAW;      /* the picture wraps it */
    case CPD_KEY_RECALL: if ((closed = closed_last(c, now))) v->recall = closed->id; return CPD_DO_DRAW;
    case CPD_KEY_CLOSE:
        if (v->recall) v->recall = 0;
        else if (m) cpd_close(c, m->id, now);
        return CPD_DO_DRAW;
    case CPD_KEY_1: case CPD_KEY_2: case CPD_KEY_3:
        if (!m || v->recall || (m->dir == CPD_UP && !all_seen(v))) return CPD_DO_NOTHING;
        if (m->dir == CPD_DOWN) { if (slot == 0) cpd_send(c, m->id, now); else if (slot == 1) cpd_close(c, m->id, now); return CPD_DO_DRAW; }
        if (v->pick >= 0) { int pick = v->pick; if (slot < 2) v->pick = -1; if (slot == 0) cpd_answer(c, m->id, (CpdAnswer)pick, now); return CPD_DO_DRAW; }
        if (wants_reply(m)) { if (slot == 0) return CPD_DO_REPLY; --slot; }
        n = cpd_answers(m, a);
        if (slot < n) v->pick = (int)a[slot];
        return CPD_DO_DRAW;
    case CPD_KEY_PRINT: return m ? CPD_DO_PRINT : CPD_DO_NOTHING;
    default: return CPD_DO_NOTHING;
    }
}
CpdDo cpd_box_pick(Cpdlc *c, CpdBox *v, CpdAnswer a, double now)
{
    CpdMsg *m = cpd_box_message(c, v);
    CpdAnswer can[3];
    int i, n = m && !v->recall && all_seen(v) ? cpd_answers(m, can) : 0;
    for (i = 0; i < n; ++i) if (can[i] == a) {
        if (v->pick == (int)a) return cpd_box_key(c, v, CPD_KEY_1, now);
        cpd_read(c, m->id);
        v->pick = (int)a;
        return CPD_DO_DRAW;
    }
    return CPD_DO_NOTHING;
}
