/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "a380x_cpdlc.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- texts ------------------------------------------------------------------------------------------------ */
int cpd_reply(const char *reply, const char **rest, char *err, size_t errn)
{
    const char *p = reply ? reply : "", *e;
    while (isspace((unsigned char)*p)) ++p;
    if (rest) *rest = NULL;
    if (errn) err[0] = 0;
    if (!strncmp(p, "ok", 2) && !isalnum((unsigned char)p[2])) { if (rest) *rest = p + 2; return 1; }
    if (!strncmp(p, "error", 5)) {
        for (p += 5; *p == ' ' || *p == '{'; ++p) {}
        e = strrchr(p, '}');
        if (errn) snprintf(err, errn, "%.*s", e ? (int)(e - p) : (int)strlen(p), p);
    } else if (errn) snprintf(err, errn, "unexpected answer");
    return 0;
}
/* A message ends at "}}" that is followed by the end or by " {CALL type {": the text itself may hold braces. */
static int next_starts(const char *p)
{
    int n;
    while (isspace((unsigned char)*p)) ++p;
    if (!*p) return 1;
    if (*p++ != '{') return 0;
    for (n = 0; *p && !isspace((unsigned char)*p) && *p != '{' && *p != '}'; ++p) ++n;
    if (!n || *p != ' ') return 0;
    for (++p, n = 0; isalpha((unsigned char)*p) || *p == '-'; ++p) ++n;
    while (*p == ' ') ++p;
    return n && *p == '{';
}
static const char *word(const char *p, char *out, size_t cap)
{
    size_t n = 0;
    while (*p == ' ') ++p;
    for (; *p && !isspace((unsigned char)*p) && *p != '{' && *p != '}'; ++p)
        if (n + 1 < cap && *p > 32 && *p < 127) out[n++] = (char)toupper((unsigned char)*p);      /* a display list with another byte is refused as a whole */
    out[n] = 0;
    return p;
}
const char *cpd_reply_next(const char *p, char from[CPD_CALL], char type[8], char *text, size_t cap)
{
    size_t n = 0, i;
    const char *end;
    if (!p) return NULL;
    while (*p && *p != '{') ++p;
    if (!*p) return NULL;
    p = word(p + 1, from, CPD_CALL);
    p = word(p, type, 8);
    for (i = 0; type[i]; ++i) type[i] = (char)tolower((unsigned char)type[i]);
    while (*p == ' ') ++p;
    if (*p != '{') { text[0] = 0; return p; }     /* damaged: the caller drops it (no type) and goes on */
    for (end = ++p; *end && !(*end == '}' && end[1] == '}' && next_starts(end + 2)); ++end) {}
    if (!*end) {                                   /* cut in the middle, "CLIMB TO FL3": nothing of it is shown. Only what follows the end may be odd. */
        while (end > p && *end != '}') --end;
        if (end == p || (end[-1] != '}' && end[1 + strspn(end + 1, " \r\n\t")])) return NULL;
        if (end[-1] == '}') --end;
    }
    for (; p < end; ++p) {
        int ch = (unsigned char)*p;
        if (ch == '\r') continue;
        if (ch != '\n' && (ch < 32 || ch > 126)) ch = ' ';
        if (n + 1 < cap) text[n++] = (char)toupper(ch);
    }
    while (n && isspace((unsigned char)text[n - 1])) --n;
    text[n] = 0;
    return p;
}
static int number(const char **p)                  /* -1: none, or a wild one: nobody could be answered with it */
{
    int v = isdigit((unsigned char)**p) ? 0 : -1;
    for (; isdigit((unsigned char)**p); ++*p) v = v >= 0 && v < 100000000 ? v * 10 + **p - '0' : -1;
    return v;
}
/* "/data2/<min>/<mrn>/<ra>/<text>"; the text may hold more slashes and line ends. */
int cpd_packet(const char *packet, int *min, int *mrn, char ra[4], const char **text)
{
    const char *p = packet;
    char asks[4] = "";
    int n = 0, own, to;
    *min = *mrn = -1; ra[0] = 0; *text = packet;
    while (isspace((unsigned char)*p)) ++p;
    if (strncmp(p, "/DATA2/", 7)) return 0;
    p += 7;
    own = number(&p);
    if (*p++ != '/') return 0;
    to = number(&p);
    if (*p != '/') return 0;
    for (++p; *p && *p != '/' && n < 3; ++p) asks[n++] = *p;
    if (*p != '/') return 0;
    memcpy(ra, asks, 4);
    *min = own; *mrn = to;
    *text = p + 1;
    return 1;
}
int cpd_station_ok(const char *s)
{
    size_t i, n = s ? strlen(s) : 0;
    if (n < 2 || n > 8) return 0;
    for (i = 0; i < n; ++i) if (!isupper((unsigned char)s[i]) && !isdigit((unsigned char)s[i]) && s[i] != '_' && s[i] != '-') return 0;
    return 1;
}
/* The letter stands after INFORMATION, INFO or ATIS, alone or spelt (KILO). */
char cpd_atis(const char *in, char *out, size_t n)
{
    static const char spelt[] = "ALF ALP BRA CHA DEL ECH FOX GOL HOT IND JUL KIL LIM MIK NOV OSC PAP QUE ROM SIE TAN UNI VIC WHI XRA X-R YAN ZUL ";
    char word[16], key[5], letter = 0;
    size_t used = 0, w = 0;
    int after = 0;
    for (;; ++in) {
        unsigned char ch = (unsigned char)*in;
        int part;
        if (ch >= 0x80) continue;
        if (ch && (isspace(ch) || iscntrl(ch))) ch = ' ';
        part = isalnum(ch) || ch == '-';
        if (part) { if (w + 1 < sizeof word) word[w++] = (char)toupper(ch); }
        else if (w) {
            word[w] = 0;
            if (after && !letter && isalpha((unsigned char)word[0])) {
                snprintf(key, sizeof key, "%.3s ", word);
                if (w == 1 || (w > 3 && strstr(spelt, key))) letter = word[0];
            }
            after = !strcmp(word, "INFORMATION") || !strcmp(word, "INFO") || !strcmp(word, "ATIS");
            w = 0;
        }
        if (!ch) break;
        if (used + 1 < n && !(ch == ' ' && (!used || out[used - 1] == ' '))) out[used++] = (char)toupper(ch);
    }
    while (used && out[used - 1] == ' ') --used;
    if (n) out[used] = 0;
    return letter;
}
static CpdRa ra_of(const char *ra)
{
    return !strcmp(ra, "WU") ? CPD_RA_WU : !strcmp(ra, "AN") ? CPD_RA_AN : !strcmp(ra, "R") ? CPD_RA_R : !strcmp(ra, "Y") ? CPD_RA_Y : CPD_RA_NONE;
}
static int channel_ok(int khz)
{
    int r = khz % 100;                             /* .x00 .x05 .x10 .x15, .x25 ... : not .x20 .x45 .x70 .x95 */
    return khz >= 118000 && khz <= 136975 && khz % 5 == 0 && r != 20 && r != 45 && r != 70 && r != 95;
}
int cpd_frequency_khz(const char *text)
{
    static const char *const words[] = {"CONTACT", "MONITOR", "NEXT FREQ"};
    size_t k;
    for (k = 0; k < sizeof words / sizeof words[0]; ++k) {
        const char *p = strstr(text, words[k]);
        for (; p && *p; ++p) {
            int mhz, khz = 0, n = 0;
            if (!isdigit((unsigned char)p[0]) || (p > text && (isalnum((unsigned char)p[-1]) || p[-1] == '.'))) continue;
            mhz = isdigit((unsigned char)p[1]) && isdigit((unsigned char)p[2]) && (p[3] == '.' || p[3] == ',') ? atoi(p) : 0;
            if (mhz < 118 || mhz > 136) continue;
            for (; isdigit((unsigned char)p[4 + n]) && n < 3; ++n) khz = khz * 10 + p[4 + n] - '0';
            if (!n || isalnum((unsigned char)p[4 + n])) continue;
            if (n == 1) khz *= 100;
            if (n == 2) khz = khz * 10 + (khz % 10 == 2 || khz % 10 == 7 ? 5 : 0);     /* 118.02 = 118.025 */
            if (channel_ok(mhz * 1000 + khz)) return mhz * 1000 + khz;
        }
    }
    return 0;
}
CpdReport cpd_report_wanted(const char *text)          /* FlyByWire: UplinkMessageInterpretation.ts; the longer phrase first */
{
    static const struct { const char *words; CpdReport r; } t[] = {
        {"POSITION REPORT", CPD_REP_POSITION_REPORT}, {"ASSIGNED LEVEL", CPD_REP_ASSIGNED_LEVEL}, {"ASSIGNED SPEED", CPD_REP_ASSIGNED_SPEED},
        {"NEXT WAYPOINT ETA", CPD_REP_NEXT_ETA}, {"NEXT WAYPOINT", CPD_REP_NEXT_WPT}, {"ENSUING WAYPOINT", CPD_REP_ENSUING_WPT},
        {"PERSONS ON BOARD", CPD_REP_FUEL_POB}, {"SOULS ON BOARD", CPD_REP_FUEL_POB}, {"TOP OF DESCENT", CPD_REP_TOD},
        {"GROUND TRACK", CPD_REP_TRACK}, {"HEADING", CPD_REP_HEADING}, {"SQUAWK", CPD_REP_SQUAWK}, {"PRESENT LEVEL", CPD_REP_LEVEL},
        {"PRESENT ALTITUDE", CPD_REP_LEVEL}, {"REPORT POSITION", CPD_REP_POSITION}, {"CONFIRM POSITION", CPD_REP_POSITION},
        {"REPORT SPEED", CPD_REP_SPEED}, {"CONFIRM SPEED", CPD_REP_SPEED},
    };
    size_t i;
    if (!strncmp(text, "WHEN CAN", 8) || !strncmp(text, "CAN YOU", 7)) return CPD_REP_FREE;
    for (i = 0; i < sizeof t / sizeof t[0]; ++i) if (strstr(text, t[i].words)) return t[i].r;
    return CPD_REP_FREE;
}
/* '@' marks a value (FlyByWire) or a new line (Hoppie), '_' a space: @X@ without a space is highlighted, the others are spaces. */
int cpd_layout(const char *text, int width, char rows[][64], int max)
{
    char clean[2 * CPD_TEXT], w[64];                    /* "@X@" grows from 3 to 5 */
    size_t n = 0, i;
    int row = 0, col = 0, len = 0, hi = 0;
    if (width > 60) width = 60;
    for (i = 0; text[i] && n + 4 < sizeof clean; ++i) {
        if (text[i] == '@') {
            size_t e = i + 1;
            while (text[e] && text[e] != '@' && !isspace((unsigned char)text[e])) ++e;
            if (text[e] == '@' && e > i + 1 && !(e == i + 2 && text[i + 1] == '_')) {
                clean[n++] = ' '; clean[n++] = 1;
                for (++i; i < e && n + 4 < sizeof clean; ++i) clean[n++] = text[i] == '_' ? ' ' : text[i];
                clean[n++] = 2; clean[n++] = ' ';
                i = e;
            } else clean[n++] = ' ';
        } else clean[n++] = text[i] == '_' ? ' ' : text[i];
    }
    clean[n] = 0;
    if (max < 1) return 0;
    memset(rows, 0, (size_t)max * 64);
    for (i = 0; ; ) {
        int vis = 0, wn = 0, nl = 0;
        while (clean[i] == ' ' || clean[i] == '\n') { if (clean[i] == '\n') nl = 1; ++i; }
        if (nl && col) { rows[row][len] = 0; if (++row >= max) return max; col = len = 0; if (hi) rows[row][len++] = 1; }
        if (!clean[i]) break;
        while (clean[i] && clean[i] != ' ' && clean[i] != '\n' && vis < width && wn < 60) {
            if (clean[i] > 2) ++vis;
            w[wn++] = clean[i++];
        }
        if (col && (col + 1 + vis > width || len + 1 + wn > 62)) {      /* the markers need room as well */
            if (hi) rows[row][len++] = 2;
            rows[row][len] = 0;
            if (++row >= max) return max;
            col = len = 0;
            if (hi) rows[row][len++] = 1;
        }
        if (col && vis) { rows[row][len++] = ' '; ++col; }
        for (int k = 0; k < wn; ++k) { if (w[k] == 1) hi = 1; if (w[k] == 2) hi = 0; rows[row][len++] = w[k]; }
        if (!(col += vis)) { memset(rows[row], 0, 64); len = 0; if (hi) rows[row][len++] = 1; }      /* only markers so far */
    }
    return row + (col > 0);
}

/* FlyByWire: InputValidation.ts, the forms used on the pages of the A380. */
int cpd_value(CpdValue kind, const char *in, char *out, size_t n)
{
    char s[32], *e;
    size_t len;
    long v;
    const char *p = in;
    while (*p == ' ') ++p;
    snprintf(s, sizeof s, "%s", p);
    for (len = strlen(s); len && s[len - 1] == ' '; ) s[--len] = 0;
    if (!len || strchr(s, '{') || strchr(s, '}')) return 0;
    switch (kind) {
    case CPD_V_LEVEL:                              /* 350, FL350 -> FL350; 5000, 5000FT -> 5000FT */
        p = s[0] == 'F' && s[1] == 'L' ? s + 2 : s;
        if (!isdigit((unsigned char)*p)) return 0;
        v = strtol(p, &e, 10);
        if (e - p <= 3 && !*e) { if (v < 30 || v > 430) return -1; snprintf(out, n, "FL%03ld", v); return 1; }
        if (p != s || (*e && strcmp(e, "FT"))) return 0;
        if (v < 1000 || v > 43000) return -1;
        snprintf(out, n, "%ldFT", v);
        return 1;
    case CPD_V_SPEED:                              /* .85, 0.85, M.85, M85 -> M.85; 250 -> 250KTS */
        p = s[0] == 'M' ? s + 1 : s;
        if (*p == '0' && p[1] == '.') ++p;
        if (*p == '.' || p != s) {
            if (*p == '.') ++p;
            v = strtol(p, &e, 10);
            if (*e || e - p != 2) return 0;
            if (v < 40 || v > 96) return -1;
            snprintf(out, n, "M.%02ld", v);
            return 1;
        }
        v = strtol(p, &e, 10);
        if (e == p || (*e && strcmp(e, "KT") && strcmp(e, "KTS"))) return 0;
        if (v < 100 || v > 350) return -1;
        snprintf(out, n, "%ldKTS", v);
        return 1;
    case CPD_V_PLACE:
        for (p = s; *p; ++p) if (!isalnum((unsigned char)*p) && *p != '/' && *p != '.') return 0;
        if (len > 15) return 0;
        snprintf(out, n, "%s", s);
        return 1;
    case CPD_V_OFFSET: {                           /* 20L, L20, 20NML, 20 LEFT -> 20NM LEFT */
        int left = 0, right = 0;
        p = s;
        if (*p == 'L') { left = 1; ++p; } else if (*p == 'R') { right = 1; ++p; }
        if (!isdigit((unsigned char)*p)) return 0;
        v = strtol(p, &e, 10);
        if (!strncmp(e, "NM", 2)) e += 2;
        while (*e == ' ') ++e;
        if (!strcmp(e, "L") || !strcmp(e, "LEFT")) left = 1; else if (!strcmp(e, "R") || !strcmp(e, "RIGHT")) right = 1; else if (*e) return 0;
        if (left + right != 1) return 0;
        if (v < 1 || v > 128) return -1;
        snprintf(out, n, "%ldNM %s", v, left ? "LEFT" : "RIGHT");
        return 1; }
    case CPD_V_DEGREES:
        v = strtol(s, &e, 10);
        if (e == s || *e || len > 3) return 0;
        if (v < 0 || v > 360) return -1;
        snprintf(out, n, "%03ld", v == 0 ? 360 : v);
        return 1;
    case CPD_V_TIME:                               /* 1432, 1432Z -> 1432Z */
        v = strtol(s, &e, 10);
        if (!isdigit((unsigned char)s[0]) || e - s != 4 || (*e && strcmp(e, "Z"))) return 0;
        if (v / 100 > 23 || v % 100 > 59) return -1;
        snprintf(out, n, "%04ldZ", v);
        return 1;
    case CPD_V_LETTER: if (len != 1 || !isalpha((unsigned char)s[0])) return 0; snprintf(out, n, "%s", s); return 1;      /* of an ATIS */
    case CPD_V_FREE: snprintf(out, n, "%s", s); return 1;
    default: return 0;
    }
}

/* ---- messages --------------------------------------------------------------------------------------------- */
static void note(Cpdlc *c, CpdNote n) { c->note = n; ++c->note_serial; c->events |= CPD_EV_CHANGED; }
CpdMsg *cpd_find(Cpdlc *c, unsigned id)
{
    int i;
    for (i = 0; id && i < CPD_RECORD; ++i) if (c->msg[i].id == id) return &c->msg[i];
    return NULL;
}
static int live(const CpdMsg *m) { return m->box || m->status == CPD_SENDING; }
static CpdMsg *new_msg(Cpdlc *c, CpdDir dir, CpdKind kind, const char *station, const char *type, double now, double utc)
{
    CpdMsg *m = NULL;
    int i;
    for (i = 0; i < CPD_RECORD; ++i) if (!c->msg[i].id) { m = &c->msg[i]; break; }
    if (!m) for (i = 0; i < CPD_RECORD; ++i) if (!live(&c->msg[i]) && (!m || c->msg[i].id < m->id)) m = &c->msg[i];
    if (!m) {                                      /* nobody answers for a long time: the oldest waiting one goes, telexes first */
        for (i = 0; i < CPD_RECORD; ++i)
            if (c->msg[i].box == 2 && (!m || (c->msg[i].kind != CPD_ATC) > (m->kind != CPD_ATC)
                                       || ((c->msg[i].kind != CPD_ATC) == (m->kind != CPD_ATC) && c->msg[i].id < m->id))) m = &c->msg[i];
        note(c, CPD_NOTE_BOX_FULL);
    }
    if (!m) m = &c->msg[0];                        /* cannot happen: at most 10 shown + 8 on their way */
    memset(m, 0, sizeof *m);
    m->id = ++c->next_id;
    m->dir = dir; m->kind = kind; m->since = now; m->utc = utc;
    m->min = m->mrn = m->answer = -1;
    snprintf(m->station, sizeof m->station, "%s", station);
    snprintf(m->type, sizeof m->type, "%s", type);
    c->events |= CPD_EV_CHANGED;
    return m;
}
static int box_count(const Cpdlc *c, CpdDir dir)
{
    int i, n = 0;
    for (i = 0; i < CPD_RECORD; ++i) if (c->msg[i].id && c->msg[i].box == 1 && c->msg[i].dir == dir) ++n;
    return n;
}
static int unread(const Cpdlc *c)
{
    int i;
    for (i = 0; i < CPD_RECORD; ++i) if (c->msg[i].id && c->msg[i].box && c->msg[i].dir == CPD_UP && !c->msg[i].read) return 1;
    return 0;
}
/* box 2 = waits for room. ATC messages first: a telex gives way. */
static void box_fill(Cpdlc *c)
{
    for (;;) {
        CpdMsg *in = NULL, *out = NULL;
        int i;
        for (i = 0; i < CPD_RECORD; ++i) {
            CpdMsg *m = &c->msg[i];
            if (!m->id || m->dir != CPD_UP) continue;
            if (m->box == 2 && (!in || (m->kind == CPD_ATC) > (in->kind == CPD_ATC) || ((m->kind == CPD_ATC) == (in->kind == CPD_ATC) && m->id < in->id))) in = m;
            if (m->box == 1 && m->kind != CPD_ATC && (!out || m->id < out->id)) out = m;
        }
        if (!in) return;
        if (box_count(c, CPD_UP) >= CPD_BOX) {
            if (in->kind != CPD_ATC || !out) return;
            out->box = 2;
            if (c->show == out->id) c->show = in->id;
        }
        in->box = 1;
        if (!cpd_find(c, c->show) || !cpd_find(c, c->show)->box) c->show = in->id;
        c->events |= CPD_EV_CHANGED;
    }
}
static void leave_box(Cpdlc *c, CpdMsg *m)
{
    m->box = 0;
    if (c->show == m->id) { c->show = 0; cpd_box(c, 0); }
    if (m->dir == CPD_UP) { m->read = 1; if (!unread(c)) c->events |= CPD_EV_READ; }
    c->events |= CPD_EV_CHANGED;
    box_fill(c);
}
CpdMsg *cpd_box(Cpdlc *c, int step)
{
    CpdMsg *best = NULL, *any = NULL;
    int i;
    for (i = 0; i < CPD_RECORD; ++i) {
        CpdMsg *m = &c->msg[i];
        if (!m->id || m->box != 1) continue;
        if (!any || (step < 0 ? m->id > any->id : m->id < any->id)) any = m;                /* wraps around */
        if (step > 0 && m->id > c->show && (!best || m->id < best->id)) best = m;
        if (step < 0 && m->id < c->show && (!best || m->id > best->id)) best = m;
        if (!step && m->id == c->show) best = m;
    }
    if (!best) best = any;
    if (best && c->show != best->id) { c->show = best->id; c->events |= CPD_EV_CHANGED; }
    if (!best) c->show = 0;
    return best;
}
void cpd_read(Cpdlc *c, unsigned id)
{
    CpdMsg *m = cpd_find(c, id);
    if (m && !m->read) { m->read = 1; c->events |= CPD_EV_CHANGED; }
    if (!unread(c)) c->events |= CPD_EV_READ;
}
/* Not while it is on its way, and not before the final answer the unit waits for has gone out; a unit that has left waits for nothing. */
int cpd_closable(const Cpdlc *c, const CpdMsg *m)
{
    int wanted = m->dir == CPD_UP && m->ra != CPD_RA_NONE && (m->status == CPD_OPEN || (m->status == CPD_SENT && m->answer == CPD_STANDBY));
    int there = !strcmp(m->station, c->atc) || !strcmp(m->station, c->clearance) || (c->link == CPD_NOTIFIED && !strcmp(m->station, c->next));
    return m->status != CPD_SENDING && !(wanted && there);
}
void cpd_close(Cpdlc *c, unsigned id, double now)
{
    CpdMsg *m = cpd_find(c, id);
    if (!m || !m->box || !cpd_closable(c, m)) return;
    if (m->dir == CPD_UP) m->status = CPD_CLOSED;
    else if (m->status == CPD_DRAFT || m->status == CPD_FAILED) m->status = CPD_ABORTED;       /* CANCEL */
    m->since = now;
    leave_box(c, m);
}

/* ---- transmission ----------------------------------------------------------------------------------------- */
static int next_min(Cpdlc *c) { if (++c->next_min > 9999) c->next_min = 1; return c->next_min; }
static int transmit(Cpdlc *c, CpdMsg *m, const char *net_text)
{
    char packet[CPD_TEXT + 48];
    if (!strcmp(m->type, "telex")) snprintf(packet, sizeof packet, "%s", net_text);
    else {
        char mrn[16] = "";
        if (m->min < 0) m->min = next_min(c);
        if (m->mrn >= 0) snprintf(mrn, sizeof mrn, "%d", m->mrn);
        snprintf(packet, sizeof packet, "/data2/%d/%s/%s/%s", m->min, mrn, m->ra_text, net_text);
    }
    m->ticket = c->send ? c->send(c->ctx, m->station, m->type, packet) : 0;
    m->status = m->ticket ? CPD_SENDING : CPD_FAILED;
    c->events |= CPD_EV_CHANGED;
    if (!m->ticket) note(c, CPD_NOTE_NO_LINK);
    return m->ticket != 0;
}
static int control(Cpdlc *c, const char *to, const char *ra, const char *text, double now, double utc)   /* logon, logoff: never in the mailbox */
{
    CpdMsg *m = new_msg(c, CPD_DOWN, CPD_ATC, to, "cpdlc", now, utc);
    snprintf(m->ra_text, sizeof m->ra_text, "%s", ra);
    snprintf(m->text, sizeof m->text, "%s", text);
    return transmit(c, m, text) ? m->min : -1;
}
static void answer_failed(CpdMsg *m) { m->status = CPD_OPEN; m->answer = -1; m->failed = 1; }     /* the unit still waits: every key is there again */
void cpd_sent(Cpdlc *c, unsigned ticket, int ok, double now)
{
    int i;
    for (i = 0; ticket && i < CPD_RECORD; ++i) {
        CpdMsg *m = &c->msg[i];
        if (!m->id || m->ticket != ticket) continue;
        m->ticket = 0;
        m->since = now;
        m->status = ok ? CPD_SENT : CPD_FAILED;
        if (!ok && m->dir == CPD_UP) answer_failed(m);
        if (m->dir == CPD_DOWN && !m->box && !ok && c->link == CPD_NOTIFIED && m->min == c->logon_min) { c->link = CPD_NO_ATC; c->next[0] = 0; note(c, CPD_NOTE_NO_LINK); }
        c->events |= CPD_EV_CHANGED;
    }
}

/* ---- connection with the ATC unit --------------------------------------------------------------------------- */
static void abort_drafts(Cpdlc *c, const char *station, double now)      /* NULL: all of them */
{
    int i, lost = 0;
    for (i = 0; i < CPD_RECORD; ++i) {
        CpdMsg *m = &c->msg[i];
        if (m->id && m->dir == CPD_DOWN && m->box && (m->status == CPD_DRAFT || m->status == CPD_FAILED) && (!station || !strcmp(m->station, station))) {
            m->status = CPD_ABORTED; m->since = now; lost = 1; leave_box(c, m);
        }
    }
    if (lost) note(c, CPD_NOTE_ABORTED);
}
static void drop_atc(Cpdlc *c, double now)
{
    abort_drafts(c, c->atc, now);
    c->atc[0] = c->unit[0] = 0;
    c->link = CPD_NO_ATC;
    c->events |= CPD_EV_CHANGED;
}
int cpd_notify(Cpdlc *c, const char *station, double now, double utc)
{
    if (!cpd_station_ok(c->callsign)) { note(c, CPD_NOTE_FLT_NBR); return 0; }
    if (!cpd_station_ok(station) || !strcmp(station, c->callsign)) { note(c, CPD_NOTE_STATION); return 0; }
    if (c->link == CPD_NOTIFIED || (c->link >= CPD_CONNECTED && !strcmp(c->atc, station))) return 0;
    if (c->atc[0]) { control(c, c->atc, "N", "LOGOFF", now, utc); drop_atc(c, now); }
    c->logon_min = control(c, station, "Y", "REQUEST LOGON", now, utc);
    if (c->logon_min < 0) return 0;
    snprintf(c->next, sizeof c->next, "%s", station);
    c->link = CPD_NOTIFIED;
    c->logon_at = now;
    return 1;
}
void cpd_disconnect(Cpdlc *c, double now, double utc)
{
    const char *to = c->atc[0] ? c->atc : c->link == CPD_NOTIFIED ? c->next : "";
    char station[CPD_CALL];
    snprintf(station, sizeof station, "%s", to);
    if (station[0]) control(c, station, "N", "LOGOFF", now, utc);
    drop_atc(c, now);
    c->next[0] = 0;
}
void cpd_callsign(Cpdlc *c, const char *callsign, double now, double utc)
{
    if (!strcmp(c->callsign, callsign)) return;
    if (c->link != CPD_NO_ATC) cpd_disconnect(c, now, utc);     /* still sent under the old name */
    abort_drafts(c, NULL, now);                    /* the old flight number is in the text of a clearance request */
    c->clearance[0] = 0;
    snprintf(c->callsign, sizeof c->callsign, "%.11s", callsign);
    c->events |= CPD_EV_CHANGED;
}
static void plain(const char *text, char *out, size_t cap)      /* no markers, single spaces, one line */
{
    size_t n = 0;
    for (; *text && n + 1 < cap; ++text) {
        char ch = *text == '@' || *text == '_' || *text == '\n' ? ' ' : *text;
        if (ch == ' ' && (!n || out[n - 1] == ' ')) continue;
        out[n++] = ch;
    }
    while (n && out[n - 1] == ' ') --n;
    out[n] = 0;
}
static int begins(const char *s, const char *with) { return !strncmp(s, with, strlen(with)); }
/* Texts about the connection itself. 1 = nothing for the mailbox. */
static int control_text(Cpdlc *c, const char *from, const char *t, CpdRa ra, double now)
{
    int notified = c->link == CPD_NOTIFIED && !strcmp(from, c->next), current = c->atc[0] && !strcmp(from, c->atc);
    if (begins(t, "LOGON ACCEPTED") || begins(t, "CURRENT ATC UNIT") || begins(t, "CURRENT ATC ")) {
        if (notified) { snprintf(c->atc, sizeof c->atc, "%s", from); c->next[0] = 0; c->link = CPD_CONNECTED; snprintf(c->unit, sizeof c->unit, "%s", from); current = 1; }
        if (current && begins(t, "CURRENT ATC")) snprintf(c->unit, sizeof c->unit, "%.47s", t + (begins(t, "CURRENT ATC UNIT ") ? 17 : 12));
        c->events |= CPD_EV_CHANGED;
        return 1;
    }
    if (notified && (begins(t, "UNABLE") || begins(t, "LOGON REJECTED") || begins(t, "LOGON DENIED") || strstr(t, "NOT IN USE") || strstr(t, "NOT AVAIL"))) {
        c->link = CPD_NO_ATC; c->next[0] = 0; note(c, CPD_NOTE_REJECTED);
        return 0;                                  /* the crew reads the reason */
    }
    if (!current || ra != CPD_RA_NONE) return 0;
    if (begins(t, "HANDOVER ") || begins(t, "NEXT DATA AUTHORITY ")) {
        char station[CPD_CALL];
        word(t + (t[0] == 'H' ? 9 : 20), station, sizeof station);
        if (cpd_station_ok(station)) {
            snprintf(c->next, sizeof c->next, "%s", station);
            if (t[0] == 'H') { c->link = CPD_TRANSFER; c->transfer_at = now; c->quiet_at = -1; }   /* NEXT DATA AUTHORITY: shown only */
            c->events |= CPD_EV_CHANGED;
        }
        return 1;
    }
    if (begins(t, "LOGOFF") || begins(t, "END SERVICE") || (strstr(t, "TERMINATED") && !begins(t, "RADAR SERVICE") && !begins(t, "IDENTIFICATION"))) {
        int again = c->link == CPD_TRANSFER;
        drop_atc(c, now);
        if (again) { c->link = CPD_TRANSFER; c->quiet_at = now; } else c->next[0] = 0;
        return 1;
    }
    return 0;
}
void cpd_receive(Cpdlc *c, const char *from, const char *type, const char *text, double now, double utc)
{
    char ra[4], line[CPD_TEXT];
    const char *body;
    int min, mrn, i, cpdlc = !strcmp(type, "cpdlc"), clearance, ours;
    CpdKind kind;
    CpdMsg *m;
    if ((!cpdlc && strcmp(type, "telex")) || !text[0] || !from[0]) return;
    clearance = c->clearance[0] && !strcmp(from, c->clearance) && now - c->clearance_at < 5400;
    ours = (c->atc[0] && !strcmp(from, c->atc)) || (c->link == CPD_NOTIFIED && !strcmp(from, c->next)) || clearance;
    kind = ours ? CPD_ATC : cpdlc ? CPD_OTHER : CPD_TELEX;
    if (!cpdlc) { min = mrn = -1; ra[0] = 0; body = text; }
    else cpd_packet(text, &min, &mrn, ra, &body);
    plain(body, line, sizeof line);
    if (!line[0]) return;
    if (ours && cpdlc && control_text(c, from, line, ra_of(ra), now)) return;
    m = new_msg(c, CPD_UP, kind, from, type, now, utc);
    m->min = min; m->mrn = mrn;
    m->ra = kind == CPD_ATC && cpdlc && min >= 0 ? ra_of(ra) : CPD_RA_NONE;    /* keys only for our own ATC */
    snprintf(m->ra_text, sizeof m->ra_text, "%s", ra);
    snprintf(m->text, sizeof m->text, "%s", body);
    m->urgent = kind == CPD_ATC && (strstr(line, "IMMEDIATELY") || strstr(line, "EXPEDITE") || strstr(line, "STUCK MICROPHONE") || strstr(line, "PERSONS ON BOARD"));
    m->status = CPD_OPEN;
    m->box = 2;
    if (kind == CPD_ATC && mrn >= 0)               /* the answer to one of our requests */
        for (i = 0; i < CPD_RECORD; ++i) {
            CpdMsg *q = &c->msg[i];
            if (q->id && q->dir == CPD_DOWN && q->min == mrn && !strcmp(q->station, from) && q->ra_text[0] == 'Y') {
                q->link = m->id;
                if (!begins(line, "STANDBY") && !begins(line, "REQUEST DEFERRED")) q->done = 1;
                if (q->status == CPD_WAITING && q->done) q->status = CPD_CLOSED;
            }
        }
    box_fill(c);
    c->events |= CPD_EV_CHANGED | (kind == CPD_ATC ? m->urgent ? CPD_EV_RING_URGENT : CPD_EV_RING : CPD_EV_TELEX);
}

/* ---- answers ---------------------------------------------------------------------------------------------- */
static const char *const answer_text[CPD_ANSWERS] = {"WILCO", "UNABLE", "STANDBY", "ROGER", "AFFIRM", "NEGATIVE"};
int cpd_answers(const CpdMsg *m, CpdAnswer out[3])
{
    int n = 0;
    if (m->dir != CPD_UP || m->kind != CPD_ATC || m->min < 0 || m->status == CPD_SENDING || m->status == CPD_SENT || m->status == CPD_CLOSED) return 0;
    if (m->ra == CPD_RA_WU) { out[n++] = CPD_WILCO; out[n++] = CPD_UNABLE; }
    if (m->ra == CPD_RA_AN) { out[n++] = CPD_AFFIRM; out[n++] = CPD_NEGATIVE; }
    if (m->ra == CPD_RA_R) out[n++] = CPD_ROGER;
    if (m->ra != CPD_RA_NONE && !m->standby) out[n++] = CPD_STANDBY;
    return n;
}
int cpd_answer(Cpdlc *c, unsigned id, CpdAnswer a, double now)
{
    CpdMsg *m = cpd_find(c, id);
    CpdAnswer allowed[3];
    char packet[64];
    int i, n = m ? cpd_answers(m, allowed) : 0;
    for (i = 0; i < n; ++i) if (allowed[i] == a) break;
    if (i == n) return 0;
    snprintf(packet, sizeof packet, "/data2/%d/%d/N/%s", next_min(c), m->min, answer_text[a]);
    m->ticket = c->send ? c->send(c->ctx, m->station, "cpdlc", packet) : 0;
    m->answer = (int)a;
    m->failed = 0;
    m->read = 1;
    m->since = now;
    m->status = CPD_SENDING;
    if (!m->ticket) answer_failed(m);
    c->events |= CPD_EV_CHANGED;
    if (!unread(c)) c->events |= CPD_EV_READ;
    if (!m->ticket) note(c, CPD_NOTE_NO_LINK);
    return m->ticket != 0;
}

/* ---- messages of the crew ----------------------------------------------------------------------------------- */
static void clean_text(char *s)            /* what no other program can take: braces, '|' stays */
{
    for (; *s; ++s) { if (*s == '{' || *s == '}' || (*s != '\n' && ((unsigned char)*s < 32 || (unsigned char)*s > 126))) *s = ' '; *s = (char)toupper((unsigned char)*s); }
}
static unsigned draft(Cpdlc *c, const char *to, const char *type, const char *ra, const char *text, double now, double utc)
{
    CpdMsg *m;
    if (!cpd_station_ok(c->callsign)) { note(c, CPD_NOTE_FLT_NBR); return 0; }
    if (!cpd_station_ok(to)) { note(c, CPD_NOTE_STATION); return 0; }
    if (box_count(c, CPD_DOWN) >= CPD_BOX) { note(c, CPD_NOTE_BOX_FULL); return 0; }
    m = new_msg(c, CPD_DOWN, CPD_ATC, to, type, now, utc);
    snprintf(m->ra_text, sizeof m->ra_text, "%s", ra);
    snprintf(m->text, sizeof m->text, "%s", text);
    clean_text(m->text);
    m->status = CPD_DRAFT;
    m->box = 1;
    c->show = m->id;
    return m->id;
}
unsigned cpd_compose(Cpdlc *c, const char *to, const char *ra, const char *text, double now, double utc)
{
    if (!to) {
        if (!c->atc[0]) { note(c, CPD_NOTE_NO_ATC); return 0; }
        to = c->atc;
    }
    return draft(c, to, "cpdlc", ra, text, now, utc);
}
unsigned cpd_compose_reply(Cpdlc *c, unsigned question, const char *text, double now, double utc)
{
    CpdMsg *q = cpd_find(c, question), *m;
    unsigned id;
    if (!q || q->dir != CPD_UP || q->kind != CPD_ATC || q->min < 0 || !q->box) return 0;
    id = draft(c, q->station, "cpdlc", "N", text, now, utc);
    m = cpd_find(c, id);
    q = cpd_find(c, question);
    if (!m || !q) return 0;
    m->mrn = q->min;
    m->reply_to = question;
    return id;
}
unsigned cpd_compose_dcl(Cpdlc *c, const char *to, const char *actype, const char *dep, const char *dest, const char *gate,
                         char atis, const char *freetext, double now, double utc)
{
    char t[600];
    snprintf(t, sizeof t, "REQUEST PREDEP CLEARANCE \n%s %.4s TO %.4s \nAT %.4s%s%.6s \nATIS %c%s%.200s", c->callsign, actype, dest, dep,
             gate[0] ? " STAND " : "", gate, atis, freetext[0] ? "\n" : "", freetext);
    return draft(c, to, "telex", "", t, now, utc);
}
unsigned cpd_compose_ocl(Cpdlc *c, const char *to, const char *entry, const char *time, const char *mach, const char *level,
                         const char *freetext, double now, double utc)
{
    char t[600];
    snprintf(t, sizeof t, "OCEANIC REQUEST\n%s \nENTRY POINT:%.15s\nAT:%.5s \nREQ:%.5s %.6s%s%.200s", c->callsign, entry, time, mach, level,
             freetext[0] ? "\n" : "", freetext);
    return draft(c, to, "cpdlc", "N", t, now, utc);
}
int cpd_send(Cpdlc *c, unsigned id, double now)
{
    CpdMsg *m = cpd_find(c, id);
    int clearance;
    if (!m || m->dir != CPD_DOWN || !m->box || (m->status != CPD_DRAFT && m->status != CPD_FAILED)) return 0;
    clearance = !strcmp(m->type, "telex") ? begins(m->text, "REQUEST PREDEP") : begins(m->text, "OCEANIC REQUEST");
    if (!clearance && m->mrn < 0 && strcmp(m->station, c->atc)) { note(c, CPD_NOTE_NO_ATC); return 0; }      /* it was for a unit that has left */
    m->since = now;
    if (!transmit(c, m, m->text)) return 0;
    if (clearance) { snprintf(c->clearance, sizeof c->clearance, "%s", m->station); c->clearance_at = now; }
    return 1;
}

/* ---- time --------------------------------------------------------------------------------------------------- */
void cpd_init(Cpdlc *c) { memset(c, 0, sizeof *c); c->quiet_at = -1; c->logon_min = -1; }
void cpd_update(Cpdlc *c, double now, double utc)
{
    int i, open = 0;
    for (i = 0; i < CPD_RECORD; ++i) {
        CpdMsg *m = &c->msg[i];
        if (!m->id) continue;
        if (m->status == CPD_SENT && now - m->since >= 5) {              /* "SENT" is read for 5 s */
            if (m->dir == CPD_UP && m->answer == CPD_STANDBY) { m->status = CPD_OPEN; m->standby = 1; m->answer = -1; }
            else {
                CpdMsg *q = cpd_find(c, m->reply_to);
                m->status = m->dir == CPD_DOWN && m->ra_text[0] == 'Y' && !m->done ? CPD_WAITING : CPD_CLOSED;
                leave_box(c, m);
                if (q && q->status == CPD_OPEN) { q->status = CPD_CLOSED; q->since = now; leave_box(c, q); }     /* the question is answered */
            }
            c->events |= CPD_EV_CHANGED;
        }
        if (c->atc[0] && m->box && m->kind == CPD_ATC && !strcmp(m->station, c->atc) && (m->dir == CPD_DOWN || m->ra != CPD_RA_NONE)) open = 1;
    }
    if (c->link == CPD_NOTIFIED && now - c->logon_at >= 300) { c->link = CPD_NO_ATC; c->next[0] = 0; note(c, CPD_NOTE_NO_ANSWER); }
    if (c->link == CPD_TRANSFER) {                                       /* answers first (at most 2 min), then 15 s for the last one */
        if (open && now - c->transfer_at < 120) c->quiet_at = -1;
        else if (c->quiet_at < 0) c->quiet_at = now;
        if (c->quiet_at >= 0 && now - c->quiet_at >= 15) {
            char station[CPD_CALL];
            snprintf(station, sizeof station, "%s", c->next);
            if (c->atc[0]) control(c, c->atc, "N", "LOGOFF", now, utc);
            drop_atc(c, now);
            c->next[0] = 0;
            cpd_notify(c, station, now, utc);
        }
    }
}
