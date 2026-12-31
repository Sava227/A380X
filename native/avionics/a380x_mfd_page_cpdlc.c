/* SPDX-License-Identifier: GPL-3.0-or-later
 * Layout and wording after FlyByWire's ATCCOM prototype (fbw-a380x/src/systems/instruments/src/ATCCOM, GPL-3.0). */
#include "a380x_mfd_page_cpdlc.h"
#include "a380x_mfd_page_atccom.h"
#include <stdio.h>
#include <string.h>

#define CID(n) MFD_ID(MFD_PAGE_ID_ATCCOM_CONNECT, 100 + (n))
#define QID(n) MFD_ID(MFD_PAGE_ID_ATCCOM_CONNECT, 200 + (n))
#define LID(n) MFD_ID(MFD_PAGE_ID_ATCCOM_MSG_RECORD, 100 + (n))

static A380XMfdAtcLink lk;
static Cpdlc *C;
#define MAX_LINES 5
/* What a pilot has typed, each side for itself. It stays when he looks at another page, which clears MFD_PAGE_STATE. */
typedef struct {
    char station[26];
    struct { int n, form; struct { int e; char v[2][26]; } line[MAX_LINES]; } req;       /* form: 1 DEPARTURE, 2 OCEANIC */
    struct { char to[26], dep[26], gate[26], atis[26], type[26], dest[26], entry[26], time[26], mach[26], level[26], text[26]; } clr;
    char report[2][26];
    unsigned record;                                       /* the message on the EXPAND page */
} Typed;
static Typed typed[2], *T = typed;                         /* T: of the side whose page is drawn */
void a380x_mfd_cpdlc_set_link(const A380XMfdAtcLink *l) { if (l) lk = *l; else memset(&lk, 0, sizeof lk); C = lk.core; }

static MfdMsgQueue *atcq(MfdPageContext *ctx) { return ctx->mfd ? ctx->mfd->atc_msgs : NULL; }
static void tell(MfdPageContext *ctx, MfdMsgId id) { if (atcq(ctx)) mfd_msg_add(atcq(ctx), id, NULL, NULL, NULL, NULL, NULL); }
/* A text field; the answer is checked by cpd_value. store: at least 26 bytes. 1 = changed. */
static int entry(MfdPageContext *ctx, MfdId id, float x, float y, float w, int digits, CpdValue kind, char *store, size_t n, int must)
{
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue v;
    MfdFieldResult r;
    char s[32];
    int ok;
    mfd_field_desc_init(&fd, MFD_FMT_TXT_LONG_ALNUM);
    fd.fmt.max_digits = digits;
    fd.fmt.placeholder = &"----------"[digits < 10 ? 10 - digits : 0];         /* as long as the entry */
    fd.width = w;
    fd.flags = (must ? MFD_FIELD_MANDATORY : 0u) | (kind == CPD_V_FREE ? MFD_FIELD_FREE_TEXT : 0u);
    fd.align = kind == CPD_V_FREE ? MFD_ANCHOR_LEFT : MFD_ANCHOR_CENTER;
    memset(&fv, 0, sizeof fv);
    fv.has_value = store[0] != 0;
    fv.text = store;
    r = mfd_input_field(ctx->ui, id, x, y, &fd, &fv, &v);
    if (r == MFD_FIELD_CLEARED) { store[0] = 0; return 1; }
    if (r != MFD_FIELD_COMMITTED) return 0;
    ok = cpd_value(kind, v.str, s, sizeof s);
    if (ok != 1) { tell(ctx, ok < 0 ? MFD_MSG_ATC_ENTRY_OUT_OF_RANGE : MFD_MSG_ATC_FORMAT_ERROR); return 0; }
    snprintf(store, n, "%.*s", (int)n - 1, s);
    return 1;
}
static void label(MfdPageContext *ctx, float x, float y, MfdAnchor a, const char *s) { mfd_text(ctx->ui, x, y, a, 22, MFD_COL_WHITE, s); }
static void no_atc(MfdPageContext *ctx, float x, float y, MfdAnchor a) { if (!C->atc[0]) label(ctx, x, y, a, "NO ACTIVE ATC"); }      /* why a key is grey */
static const char *unmarked(char *row)                     /* a row of cpd_layout without the highlighting of the mailbox */
{
    int a, b = 0;
    for (a = 0; row[a]; ++a) if (row[a] > 2) row[b++] = row[a];
    row[b] = 0;
    return row;
}

/* ---- CONNECT (geometry: spec 06 section 7) ------------------------------------------------------------------------ */
static void connect_page(MfdPageContext *ctx)
{
    MfdUi *ui = ctx->ui;
    static char list[5][CPD_CALL];
    const char *values[6], *st = lk.status ? lk.status(lk.ctx) : "NOT AVAILABLE";
    MfdDropdownDesc dd;
    char text[26] = "", s[80];
    int i, n = 0, idx = -1, busy = C && C->link == CPD_NOTIFIED;
    T = &typed[ctx->side];
    for (i = 0; i < 5; ++i) if (lk.station && lk.station(lk.ctx, i, list[n])) { values[n] = list[n]; ++n; }
    label(ctx, 285, 196.6f, MFD_ANCHOR_RIGHT, "NOTIFY TO ATC :");
    memset(&dd, 0, sizeof dd);
    dd.values = values; dd.count = n; dd.selected = -1; dd.free_text = 1; dd.digits = 4;
    for (i = 0; i < n; ++i) if (!strcmp(values[i], T->station)) dd.selected = i;
    if (dd.selected < 0 && T->station[0]) { values[n] = T->station; dd.selected = n; dd.count = ++n; }      /* typed: shown like a chosen one */
    if (mfd_dropdown(ui, CID(1), mfd_rect(305, 168, 150, 44), &dd, &idx, text, sizeof text)) {
        if (idx >= 0) { if (values[idx] != T->station) snprintf(T->station, sizeof T->station, "%s", values[idx]); }
        else if (cpd_station_ok(text)) snprintf(T->station, sizeof T->station, "%s", text);
        else tell(ctx, MFD_MSG_ATC_FORMAT_ERROR);
    }
    if (mfd_button(ui, CID(2), mfd_rect(555, 170, 120, 40), "NOTIFY", C && T->station[0] && strcmp(T->station, C->atc) && !busy && !st[0] ? 0u : MFD_BTN_DISABLED)) lk.notify(lk.ctx, T->station);
    if (st[0]) mfd_text(ui, 305, 239.6f, MFD_ANCHOR_LEFT, 20, MFD_COL_AMBER, st);
    else if (busy) { i = (int)((lk.now(lk.ctx) - C->logon_at) / 60); snprintf(s, sizeof s, "%s NOTIFIED, WAITING %d MIN", C->next, i); mfd_text(ui, 305, 239.6f, MFD_ANCHOR_LEFT, 20, MFD_COL_CYAN, s); }
    else if (lk.asked && lk.asked(lk.ctx)[0]) { snprintf(s, sizeof s, "LOOKING FOR %s", lk.asked(lk.ctx)); mfd_text(ui, 305, 239.6f, MFD_ANCHOR_LEFT, 20, MFD_COL_CYAN, s); }
    label(ctx, 285, 323.1f, MFD_ANCHOR_RIGHT, "ACTIVE ATC :");
    label(ctx, 285, 378.1f, MFD_ANCHOR_RIGHT, "NEXT ATC :");
    if (C && C->atc[0]) {
        mfd_text(ui, 305, 323.1f, MFD_ANCHOR_LEFT, 22, MFD_COL_GREEN, C->atc);
        i = (int)strlen(C->atc);                           /* "XXCC TEST CONTROL": the name without the code, 16 characters fit */
        snprintf(s, sizeof s, "%.16s", !strncmp(C->unit, C->atc, (size_t)i) ? C->unit + i + (C->unit[i] == ' ') : C->unit);
        mfd_text(ui, 305, 349, MFD_ANCHOR_LEFT, 18, MFD_COL_GREEN, s);
    }
    if (C && C->next[0]) mfd_text(ui, 305, 378.1f, MFD_ANCHOR_LEFT, 22, C->link == CPD_NOTIFIED ? MFD_COL_CYAN : MFD_COL_WHITE, C->next);
    if (mfd_button(ui, CID(3), mfd_rect(495.2f, 324, 260, 40), "DISCONNECT ALL", C && C->link != CPD_NO_ATC ? 0u : MFD_BTN_DISABLED)) lk.disconnect(lk.ctx);
    mfd_button(ui, CID(4), mfd_rect(495.2f, 394, 260, 62), "MODIFY\nMAX UPLINK DELAY", MFD_BTN_DISABLED);
    mfd_draw_fill_rect(ctx->dl, mfd_rect(0, 476, 768, 2), MFD_COL_LIGHT_GREY);
    a380x_mfd_atccom_adsc(ctx, MFD_PAGE_STATE(ctx, MfdAtcConnectState));       /* the lower half as before: its keys only show */
}

/* ---- REQUEST -------------------------------------------------------------------------------------------------------- */
enum { G_VERTICAL, G_LATERAL, G_SPEED, G_CLEARANCE, G_WHEN, G_OTHER, G_ADD, G_COUNT };
typedef struct { unsigned char group; char ra; const char *menu, *label, *text, *mid; CpdValue v[2]; } Element;   /* text value [mid value] */
static const Element elements[] = {
    {G_VERTICAL, 'Y', "CLIMB TO", "CLIMB TO", "REQUEST CLIMB TO ", NULL, {CPD_V_LEVEL, CPD_V_NONE}},
    {G_VERTICAL, 'Y', "DESCEND TO", "DESCEND TO", "REQUEST DESCEND TO ", NULL, {CPD_V_LEVEL, CPD_V_NONE}},
    {G_VERTICAL, 'Y', "ALT/FL", "ALT/FL", "REQUEST ", NULL, {CPD_V_LEVEL, CPD_V_NONE}},
    {G_VERTICAL, 'Y', "BLOCK ALT/FL", "BLOCK ALT/FL", "REQUEST BLOCK ", " TO ", {CPD_V_LEVEL, CPD_V_LEVEL}},
    {G_VERTICAL, 'Y', "CRUISE CLIMB", "CRZ CLIMB TO", "REQUEST CRUISE CLIMB TO ", NULL, {CPD_V_LEVEL, CPD_V_NONE}},
    {G_LATERAL, 'Y', "DIRECT TO", "DIRECT TO", "REQUEST DIRECT TO ", NULL, {CPD_V_PLACE, CPD_V_NONE}},
    {G_LATERAL, 'Y', "WX DEVIATION", "WX DEV UP TO", "REQUEST WEATHER DEVIATION UP TO ", NULL, {CPD_V_OFFSET, CPD_V_NONE}},
    {G_LATERAL, 'Y', "OFFSET", "OFFSET", "REQUEST OFFSET ", NULL, {CPD_V_OFFSET, CPD_V_NONE}},
    {G_LATERAL, 'Y', "HEADING", "HEADING", "REQUEST HEADING ", NULL, {CPD_V_DEGREES, CPD_V_NONE}},
    {G_LATERAL, 'Y', "TRACK", "GROUND TRACK", "REQUEST GROUND TRACK ", NULL, {CPD_V_DEGREES, CPD_V_NONE}},
    {G_SPEED, 'Y', "SPEED", "SPEED", "REQUEST ", NULL, {CPD_V_SPEED, CPD_V_NONE}},
    {G_WHEN, 'Y', "HIGHER ALT", "WHEN HIGHER ALT", "WHEN CAN WE EXPECT HIGHER LEVEL", NULL, {CPD_V_NONE, CPD_V_NONE}},
    {G_WHEN, 'Y', "LOWER ALT", "WHEN LOWER ALT", "WHEN CAN WE EXPECT LOWER LEVEL", NULL, {CPD_V_NONE, CPD_V_NONE}},
    {G_WHEN, 'Y', "CLIMB TO", "WHEN CLIMB TO", "WHEN CAN WE EXPECT CLIMB TO ", NULL, {CPD_V_LEVEL, CPD_V_NONE}},
    {G_WHEN, 'Y', "DESCEND TO", "WHEN DESCEND TO", "WHEN CAN WE EXPECT DESCEND TO ", NULL, {CPD_V_LEVEL, CPD_V_NONE}},
    {G_WHEN, 'Y', "SPEED", "WHEN SPEED", "WHEN CAN WE EXPECT ", NULL, {CPD_V_SPEED, CPD_V_NONE}},
    {G_WHEN, 'Y', "BACK ON ROUTE", "WHEN BACK ON RTE", "WHEN CAN WE EXPECT BACK ON ROUTE", NULL, {CPD_V_NONE, CPD_V_NONE}},
    {G_OTHER, 'Y', "VOICE CONTACT", "VOICE CONTACT", "REQUEST VOICE CONTACT", NULL, {CPD_V_NONE, CPD_V_NONE}},
    {G_OTHER, 'N', "FREETEXT", "FREETEXT", "", " ", {CPD_V_FREE, CPD_V_FREE}},
    {G_ADD, 0, "DUE TO WEATHER", "DUE TO WEATHER", "DUE TO WEATHER", NULL, {CPD_V_NONE, CPD_V_NONE}},
    {G_ADD, 0, "DUE TO A/C PERF", "DUE TO A/C PERF", "DUE TO AIRCRAFT PERFORMANCE", NULL, {CPD_V_NONE, CPD_V_NONE}},
    {G_ADD, 0, "DUE TO TURBULENCE", "DUE TO TURBULENCE", "DUE TO TURBULENCE", NULL, {CPD_V_NONE, CPD_V_NONE}},
    {G_ADD, 0, "AT PILOTS DISCR", "AT PILOTS DISCR", "AT PILOTS DISCRETION", NULL, {CPD_V_NONE, CPD_V_NONE}},
};
#define ELEMENTS ((int)(sizeof elements / sizeof elements[0]))
static int digits_of(CpdValue v) { return v == CPD_V_LEVEL ? 6 : v == CPD_V_SPEED ? 6 : v == CPD_V_OFFSET ? 10 : v == CPD_V_DEGREES ? 3 : v == CPD_V_FREE ? 24 : 10; }
static int complete(void)
{
    int i;
    for (i = 0; i < T->req.n; ++i) {
        const Element *e = &elements[T->req.line[i].e];
        if (e->v[0] != CPD_V_NONE && !T->req.line[i].v[0][0]) return 0;
        if (e->v[1] != CPD_V_NONE && e->v[1] != CPD_V_FREE && !T->req.line[i].v[1][0]) return 0;
    }
    return T->req.n > 0;
}
static void compose(char *o, size_t n, char *ra)
{
    int i, pass;
    o[0] = 0; *ra = 'N';
    for (pass = 0; pass < 2; ++pass)                       /* the reasons at the end */
        for (i = 0; i < T->req.n; ++i) {
            const Element *e = &elements[T->req.line[i].e];
            const char *a = T->req.line[i].v[0], *b = T->req.line[i].v[1];
            size_t len = strlen(o);
            if ((e->group == G_ADD) != pass) continue;
            if (e->ra == 'Y') *ra = 'Y';
            snprintf(o + len, n - len, "%s%s%s%s%s%s", len ? " " : "", e->text, a, b[0] && e->mid ? e->mid : "", b,
                     e->v[0] == CPD_V_OFFSET ? " OF ROUTE" : "");
        }
}
static void prefill(int what, char *store) { if (!store[0] && lk.value && !lk.value(lk.ctx, what, store, 26)) store[0] = 0; }
static void form_row(MfdPageContext *ctx, int row, const char *name, float w, int digits, CpdValue kind, char *store, int must)
{
    float y = 175.0f + 50.0f * (float)row;
    label(ctx, 300, y + 27, MFD_ANCHOR_RIGHT, name);
    entry(ctx, QID(60 + row), 315, y, w, digits, kind, store, 26, must);
}
static void clearance_form(MfdPageContext *ctx)
{
    unsigned id = 0;
    int oceanic = T->req.form == 2, ready;
    double now = lk.now(lk.ctx), utc = lk.utc(lk.ctx);
    if (!oceanic) {
        prefill(ATC_V_FROM, T->clr.dep); prefill(ATC_V_TO, T->clr.dest); prefill(ATC_V_DATIS, T->clr.atis);
        if (!T->clr.type[0]) snprintf(T->clr.type, sizeof T->clr.type, "A388");
        if (!T->clr.to[0]) snprintf(T->clr.to, sizeof T->clr.to, "%s", T->clr.dep);                 /* the tower of the departure airport */
        form_row(ctx, 0, "SEND TO :", 130, 8, CPD_V_PLACE, T->clr.to, 1);
        form_row(ctx, 1, "DEPARTURE ARPT :", 130, 4, CPD_V_PLACE, T->clr.dep, 1);
        form_row(ctx, 2, "GATE :", 130, 6, CPD_V_PLACE, T->clr.gate, 0);
        form_row(ctx, 3, "D-ATIS CODE :", 60, 1, CPD_V_LETTER, T->clr.atis, 1);
        form_row(ctx, 4, "ACFT CODE :", 130, 4, CPD_V_PLACE, T->clr.type, 1);
        form_row(ctx, 5, "DESTINATION :", 130, 4, CPD_V_PLACE, T->clr.dest, 1);
        form_row(ctx, 6, "FREETEXT :", 380, 24, CPD_V_FREE, T->clr.text, 0);
        ready = T->clr.to[0] && T->clr.dep[0] && T->clr.atis[0] && T->clr.type[0] && T->clr.dest[0];
        mfd_text(ctx->ui, 384, 560, MFD_ANCHOR_CENTER, 20, MFD_COL_WHITE, "(NO NOTIFICATION REQUIRED)");
    } else {
        prefill(ATC_V_LEVEL, T->clr.level); prefill(ATC_V_MACH, T->clr.mach);
        form_row(ctx, 0, "OCEANIC CENTER :", 130, 8, CPD_V_PLACE, T->clr.to, 1);
        form_row(ctx, 1, "ENTRY POINT :", 130, 10, CPD_V_PLACE, T->clr.entry, 1);
        form_row(ctx, 2, "ETA :", 110, 5, CPD_V_TIME, T->clr.time, 1);
        form_row(ctx, 3, "MACH :", 110, 5, CPD_V_SPEED, T->clr.mach, 1);
        form_row(ctx, 4, "FL :", 110, 6, CPD_V_LEVEL, T->clr.level, 1);
        form_row(ctx, 5, "FREETEXT :", 380, 24, CPD_V_FREE, T->clr.text, 0);
        ready = T->clr.to[0] && T->clr.entry[0] && T->clr.time[0] && T->clr.mach[0] && T->clr.level[0];
    }
    if (mfd_button(ctx->ui, QID(1), mfd_rect(3, 884, 184, 64), "CANCEL", 0)) { memset(&T->clr, 0, sizeof T->clr); T->req.form = 0; }
    if (mfd_button(ctx->ui, QID(2), mfd_rect(582, 884, 184, 64), "XFR TO\nMAILBOX", ready ? 0u : MFD_BTN_DISABLED)) {
        id = oceanic ? cpd_compose_ocl(C, T->clr.to, T->clr.entry, T->clr.time, T->clr.mach, T->clr.level, T->clr.text, now, utc)
                     : cpd_compose_dcl(C, T->clr.to, T->clr.type, T->clr.dep, T->clr.dest, T->clr.gate, T->clr.atis[0], T->clr.text, now, utc);
        if (id) { memset(&T->clr, 0, sizeof T->clr); T->req.form = 0; }
    }
}
static void request_page(MfdPageContext *ctx)
{
    static const char *const group_names[G_COUNT] = {"VERTICAL", "LATERAL", "SPEED", "CLEARANCE", "WHEN CAN WE\nEXPECT", "OTHER", "ADD TEXT"};
    static const MfdMenuItem clearances[2] = {{"DEPARTURE", 0}, {"OCEANIC", 0}};
    MfdUi *ui = ctx->ui;
    char text[400], ra;
    int g, i, k;
    float y = 150;
    if (!C) return;
    T = &typed[ctx->side];
    if (T->req.form) { clearance_form(ctx); return; }
    for (g = 0; g < G_COUNT; ++g) {
        MfdMenuItem items[12];
        int of[12], n = 0;
        float h = g == G_WHEN ? 64.0f : 42.0f;
        for (i = 0; i < ELEMENTS && n < 12; ++i) if (elements[i].group == g) { items[n].label = elements[i].menu; items[n].disabled = T->req.n >= MAX_LINES; of[n++] = i; }
        k = mfd_menu_button(ui, QID(10 + g), mfd_rect(573, y, 190, h), group_names[g], g == G_CLEARANCE ? clearances : items, g == G_CLEARANCE ? 2 : n, MFD_BTN_MENU_RIGHT);
        if (k >= 0 && g == G_CLEARANCE) { T->req.form = k + 1; memset(&T->clr, 0, sizeof T->clr); }
        else if (k >= 0 && k < n && T->req.n < MAX_LINES) { memset(&T->req.line[T->req.n], 0, sizeof T->req.line[0]); T->req.line[T->req.n++].e = of[k]; }
        y += h + 4.0f;
    }
    if (!T->req.n) mfd_text(ui, 280, 300, MFD_ANCHOR_CENTER, 22, MFD_COL_LIGHT_GREY, "SELECT A REQUEST");
    for (i = 0; i < T->req.n; ++i) {
        const Element *e = &elements[T->req.line[i].e];
        float top = 150.0f + 110.0f * (float)i;
        int j;
        mfd_draw_stroke_rect(ctx->dl, mfd_rect(4, top, 560, 102), 2, MFD_COL_DARK_GREY);
        if (e->v[0] != CPD_V_FREE) mfd_text(ui, 16, top + 30, MFD_ANCHOR_LEFT, 22, MFD_COL_CYAN, e->label);
        for (j = 0; j < 2; ++j) if (e->v[j] != CPD_V_NONE) {
            float w = e->v[j] == CPD_V_FREE ? 480.0f : 200.0f;
            entry(ctx, QID(20 + 4 * i + j), e->v[j] == CPD_V_FREE ? 16.0f : 16.0f + 230.0f * (float)j, e->v[j] == CPD_V_FREE ? top + 10.0f + 44.0f * (float)j : top + 50.0f, w, digits_of(e->v[j]), e->v[j], T->req.line[i].v[j], 26, j == 0 || e->v[j] != CPD_V_FREE);
        }
        if (e->v[0] == CPD_V_PLACE) {                      /* the next waypoints as a menu */
            static char next[4][26];
            MfdMenuItem items[4];
            int n = 0;
            for (j = 0; j < 4; ++j) if (lk.value && lk.value(lk.ctx, ATC_V_NEXT0 + j, next[n], 26)) { items[n].label = next[n]; items[n].disabled = 0; ++n; }
            if (n && (k = mfd_menu_button(ui, QID(22 + 4 * i), mfd_rect(250, top + 48, 170, 42), "F-PLN", items, n, 0)) >= 0) snprintf(T->req.line[i].v[0], 26, "%s", next[k]);
        }
        if (mfd_button(ui, QID(23 + 4 * i), mfd_rect(500, top + 48, 56, 42), "X", 0)) {      /* taken out: the ones below move up */
            memmove(&T->req.line[i], &T->req.line[i + 1], sizeof T->req.line[0] * (size_t)(T->req.n - i - 1));
            --T->req.n;
            break;
        }
    }
    compose(text, sizeof text, &ra);
    if (T->req.n) { char rows[6][64]; int n = cpd_layout(text, 58, rows, 6); for (i = 0; i < n; ++i) mfd_text(ui, 16, 730 + 26.0f * (float)i, MFD_ANCHOR_LEFT, 20, MFD_COL_GREEN, rows[i]); }
    if (mfd_button(ui, QID(1), mfd_rect(3, 884, 184, 64), "CANCEL", T->req.n ? 0u : MFD_BTN_DISABLED)) T->req.n = 0;
    if (T->req.n) no_atc(ctx, 384, 923, MFD_ANCHOR_CENTER);
    if (mfd_button(ui, QID(2), mfd_rect(582, 884, 184, 64), "XFR TO\nMAILBOX", complete() && C->atc[0] ? 0u : MFD_BTN_DISABLED)) {
        char r[2] = {ra, 0};
        if (cpd_compose(C, NULL, r, text, lk.now(lk.ctx), lk.utc(lk.ctx))) T->req.n = 0;
    }
}

/* ---- REPORT & MODIFY ------------------------------------------------------------------------------------------------- */
static void report_page(MfdPageContext *ctx)
{
    static const struct { const char *name; CpdReport r; } reports[] = {{"POSITION\nREPORT", CPD_REP_POSITION_REPORT}, {"LEVEL", CPD_REP_LEVEL}, {"SPEED", CPD_REP_SPEED},
        {"POSITION", CPD_REP_POSITION}, {"ASSIGNED\nLEVEL", CPD_REP_ASSIGNED_LEVEL}, {"SQUAWK", CPD_REP_SQUAWK}};
    char text[600];
    const CpdMsg *q = NULL;
    uint32_t off;
    int i;
    double now, utc;
    if (!C) return;
    T = &typed[ctx->side];
    now = lk.now(lk.ctx); utc = lk.utc(lk.ctx);
    for (i = 0; i < CPD_RECORD; ++i) if (C->msg[i].id && C->msg[i].box && C->msg[i].dir == CPD_UP && C->msg[i].ra == CPD_RA_Y && C->msg[i].status == CPD_OPEN && (!q || C->msg[i].id > q->id)) q = &C->msg[i];
    off = q || C->atc[0] ? 0u : MFD_BTN_DISABLED;
    if (off) no_atc(ctx, 20, 175, MFD_ANCHOR_LEFT); else label(ctx, 20, 175, MFD_ANCHOR_LEFT, q ? "REPLY TO :" : "REPORT TO ACTIVE ATC");
    if (q) {                                               /* its beginning; all of it is in the mailbox */
        char rows[3][64], s[70];
        int n = cpd_layout(q->text, 42, rows, 3);
        for (i = 0; i < n && i < 2; ++i) { snprintf(s, sizeof s, "%.63s%s", unmarked(rows[i]), i && n > 2 ? " ..." : ""); mfd_text(ctx->ui, 180, 175 + 26.0f * (float)i, MFD_ANCHOR_LEFT, 20, MFD_COL_CYAN, s); }
    }
    for (i = 0; i < 6; ++i) if (mfd_button(ctx->ui, QID(70 + i), mfd_rect(20 + 245.0f * (float)(i % 3), 230 + 84.0f * (float)(i / 3), 235, 64), reports[i].name, off)) {
        if (!lk.report(lk.ctx, reports[i].r, text, sizeof text)) tell(ctx, MFD_MSG_ATC_NO_SYS_DATA);
        else if (q) cpd_compose_reply(C, q->id, text, now, utc);
        else cpd_compose(C, NULL, reports[i].r == CPD_REP_POSITION_REPORT ? "R" : "N", text, now, utc);
    }
    label(ctx, 20, 440, MFD_ANCHOR_LEFT, "FREETEXT :");
    entry(ctx, QID(80), 20, 455, 480, 24, CPD_V_FREE, T->report[0], 26, 0);
    entry(ctx, QID(81), 20, 499, 480, 24, CPD_V_FREE, T->report[1], 26, 0);
    if (mfd_button(ctx->ui, QID(82), mfd_rect(582, 884, 184, 64), "XFR TO\nMAILBOX", T->report[0][0] ? off : MFD_BTN_DISABLED)) {
        snprintf(text, sizeof text, "%s%s%s", T->report[0], T->report[1][0] ? " " : "", T->report[1]);
        if (q ? cpd_compose_reply(C, q->id, text, now, utc) : cpd_compose(C, NULL, "N", text, now, utc)) memset(T->report, 0, sizeof T->report);
    }
}

/* ---- MSG RECORD -------------------------------------------------------------------------------------------------------- */
static const CpdMsg *nth(int k)                            /* newest first */
{
    unsigned below = 0xffffffffu;
    const CpdMsg *m = NULL;
    int i;
    for (; k >= 0; --k) {
        for (m = NULL, i = 0; i < CPD_RECORD; ++i) if (C->msg[i].id && C->msg[i].id < below && (!m || C->msg[i].id > m->id)) m = &C->msg[i];
        if (!m) return NULL;
        below = m->id;
    }
    return m;
}
static MfdColor record_head(MfdPageContext *ctx, const CpdMsg *m, float y)
{
    static const char *const status[] = {"OPEN", "NOT SENT", "SENDING", "SENT", "SEND FAILED", "SENT", "CLOSED", "ABORTED"};
    static const char *const answer[] = {"WILCO", "UNABLE", "STANDBY", "ROGER", "AFFIRM", "NEGATIVE"};
    MfdColor c = m->dir == CPD_UP ? MFD_COL_GREEN : MFD_COL_CYAN;
    const char *s = m->dir == CPD_UP && m->answer >= 0 ? answer[m->answer] : m->status == CPD_ABORTED && m->dir == CPD_DOWN && m->min < 0 ? "NOT SENT" : status[m->status];
    char head[60];
    int t = (int)(m->utc / 60) % 1440;
    snprintf(head, sizeof head, "%02d%02dZ  %s %s", t / 60, t % 60, m->dir == CPD_UP ? "FROM" : "TO", m->station);
    mfd_text(ctx->ui, 16, y + 24, MFD_ANCHOR_LEFT, 22, MFD_COL_WHITE, head);
    mfd_draw_fill_rect(ctx->dl, mfd_rect(515, y + 5, 165, 25), c);
    mfd_text(ctx->ui, 597, y + 24, MFD_ANCHOR_CENTER, 20, MFD_COL_BLACK, s);
    return c;
}
typedef struct { int top, asked; } RecordState;
MFD_PAGE_STATE_CHECK(RecordState);
static void record_page(MfdPageContext *ctx)
{
    static const MfdIcon icons[4] = {MFD_ICON_DOUBLE_UP, MFD_ICON_SINGLE_UP, MFD_ICON_SINGLE_DOWN, MFD_ICON_DOUBLE_DOWN};
    static const int step[4] = {-6, -1, 1, 6};
    RecordState *s = MFD_PAGE_STATE(ctx, RecordState);
    int i, k, count = 0;
    if (!C) return;
    T = &typed[ctx->side];
    for (i = 0; i < CPD_RECORD; ++i) count += C->msg[i].id != 0;
    for (k = 0; k < 4; ++k) if (mfd_icon_button(ctx->ui, LID(1 + k), mfd_rect(710, 161 + 42.0f * (float)k, 42, 42), icons[k], count <= 6 || (k < 2 ? s->top <= 0 : s->top >= count - 6))) s->top += step[k];
    if (s->top > count - 6) s->top = count - 6;
    if (s->top < 0) s->top = 0;
    for (k = 0; k < 6; ++k) {
        const CpdMsg *m = nth(s->top + k);
        float y = 145.0f + 122.0f * (float)k;
        char rows[3][64];
        int n, more = 0;
        MfdColor c;
        if (!m) break;
        c = record_head(ctx, m, y);
        n = cpd_layout(m->text, 42, rows, 3);
        if (n > 2) { n = 2; more = 1; }
        for (i = 0; i < n; ++i) mfd_text(ctx->ui, 16, y + 56 + 27.0f * (float)i, MFD_ANCHOR_LEFT, 22, c, unmarked(rows[i]));
        if (mfd_button(ctx->ui, LID(10 + k), mfd_rect(600, y + 74, 80, 40), more ? ">>>" : ">", 0)) { T->record = m->id; mfd_navigate(ctx, "atccom/msg-record/all-msg-expand"); }
        mfd_draw_fill_rect(ctx->dl, mfd_rect(0, y + 119, 690, 1), MFD_COL_DARK_GREY);
    }
    if (!count) mfd_text(ctx->ui, 344, 300, MFD_ANCHOR_CENTER, 22, MFD_COL_LIGHT_GREY, "NO MESSAGE");
    if (mfd_button(ctx->ui, LID(20), mfd_rect(0, 883, 190, 64), "ERASE ALL", count ? 0u : MFD_BTN_DISABLED)) s->asked = 1;
    if (s->asked) {
        int a = mfd_confirm_dialog(ctx->ui, LID(21), mfd_rect(184, 400, 400, 180), "ERASE ALL MSG ?", 0);
        if (a == MFD_DIALOG_CONFIRM) for (i = 0; i < CPD_RECORD; ++i) if (!C->msg[i].box && C->msg[i].status != CPD_SENDING) memset(&C->msg[i], 0, sizeof C->msg[i]);   /* open ones stay */
        if (a != MFD_DIALOG_NONE) s->asked = 0;
    }
}
typedef struct { int page; } ExpandState;
MFD_PAGE_STATE_CHECK(ExpandState);
static void expand_page(MfdPageContext *ctx)
{
    enum { ROWS = 26, PAGES = 4 };
    static char rows[ROWS * PAGES][64];
    ExpandState *st = MFD_PAGE_STATE(ctx, ExpandState);
    const CpdMsg *m;
    int i, n;
    T = &typed[ctx->side];
    m = C ? cpd_find(C, T->record) : NULL;
    if (m) {
        MfdColor c = record_head(ctx, m, 145);
        n = cpd_layout(m->text, 52, rows, ROWS * PAGES);
        if (n > ROWS) {                                    /* as on the mailbox: one key, after the last page the first */
            char s[24];
            snprintf(s, sizeof s, "PG %d/%d", st->page + 1, (n + ROWS - 1) / ROWS);
            if (mfd_button(ctx->ui, LID(32), mfd_rect(289, 883, 190, 64), s, 0)) st->page = (st->page + 1) * ROWS < n ? st->page + 1 : 0;
        }
        for (i = 0; i < ROWS && st->page * ROWS + i < n; ++i) mfd_text(ctx->ui, 16, 205 + 26.0f * (float)i, MFD_ANCHOR_LEFT, 22, c, unmarked(rows[st->page * ROWS + i]));
    }
    if (mfd_button(ctx->ui, LID(30), mfd_rect(0, 883, 190, 64), "RETURN\nTO LIST", 0)) mfd_navigate(ctx, "atccom/msg-record/all-msg");
    if (mfd_button(ctx->ui, LID(31), mfd_rect(578, 880, 190, 64), "PRINT", m ? 0u : MFD_BTN_DISABLED)) tell(ctx, lk.print(lk.ctx, m->id) ? MFD_MSG_ATC_PRINTING : MFD_MSG_ATC_PRINTER_NOT_AVAIL);
}

void a380x_mfd_cpdlc_reset(void)
{
    memset(typed, 0, sizeof typed);
}
void a380x_mfd_page_cpdlc_register(void)
{
    mfd_register_page("atccom/connect", MFD_PAGE_ID_ATCCOM_CONNECT, "CONNECT", connect_page, MFD_PAGE_ATCCOM_FOOTER);
    mfd_register_page("atccom/request", MFD_PAGE_ID_ATCCOM_CONNECT, "REQUEST", request_page, MFD_PAGE_ATCCOM_FOOTER);
    mfd_register_page("atccom/report-modify", MFD_PAGE_ID_ATCCOM_CONNECT, "REPORT & MODIFY", report_page, MFD_PAGE_ATCCOM_FOOTER);
    mfd_register_page("atccom/report-modify/position", MFD_PAGE_ID_ATCCOM_CONNECT, "REPORT & MODIFY", report_page, MFD_PAGE_ATCCOM_FOOTER);
    mfd_register_page("atccom/msg-record", MFD_PAGE_ID_ATCCOM_MSG_RECORD, "MSG RECORD", record_page, MFD_PAGE_ATCCOM_FOOTER);
    mfd_register_page("atccom/msg-record/all-msg", MFD_PAGE_ID_ATCCOM_MSG_RECORD, "MSG RECORD/ALL MSG", record_page, MFD_PAGE_ATCCOM_FOOTER);
    mfd_register_page("atccom/msg-record/all-msg-expand", MFD_PAGE_ID_ATCCOM_MSG_RECORD, "MSG RECORD/ALL MSG/EXPAND", expand_page, MFD_PAGE_ATCCOM_FOOTER);
}
