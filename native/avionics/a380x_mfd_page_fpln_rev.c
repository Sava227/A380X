/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A380X MFD F-PLN revision pages: DEPARTURE, ARRIVAL, AIRWAYS, DIRECT-TO, HOLD, VERT REV, FIX INFO,
 * DUPLICATE NAMES and FlightPlanFooter (docs/mfd-spec/05-fms-fpln.md sections 7-15). Translation of
 * the pinned FBW MfdFmsFplnDep/Arr/Airways/DirectTo/Hold/VertRev/FixInfo/DuplicateNames.tsx.
 *
 * Geometry: spec 05 anchors re-based on the spec 01 frame (r = 138 + y below the title bar, bottom
 * button rows at 908..948), border-box widgets (InputField 37, Button 18 + 22 x lines).
 */
#include "a380x_mfd_page_fpln_rev.h"
#include "a380x_mfd_page_init.h"   /* CPNY WIND REQUEST button */
#include "a380x_fms.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NBSP "\xC2\xA0"
#define DEG "\xC2\xB0"
#define R(y) (138.0f + (float)(y))
#define FPREV_BOTTOM_Y 908.0f
#define FPREV_REQ_DIR 0x4602u
#define FPREV_REQ_AWY 0x4603u
#define FPREV_REQ_FIX 0x4604u
#define FPREV_MAX_ITEMS 64

#define DEP_ID(n) MFD_ID(MFD_PAGE_ID_FPLN_DEPARTURE, (n))
#define ARR_ID(n) MFD_ID(MFD_PAGE_ID_FPLN_ARRIVAL, (n))
#define AWY_ID(n) MFD_ID(MFD_PAGE_ID_FPLN_AIRWAYS, (n))
#define DIR_ID(n) MFD_ID(MFD_PAGE_ID_FPLN_DIRECT_TO, (n))
#define HOLD_ID(n) MFD_ID(MFD_PAGE_ID_FPLN_HOLD, (n))
#define VREV_ID(n) MFD_ID(MFD_PAGE_ID_FPLN_VERT_REV, (n))
#define FIX_ID(n) MFD_ID(MFD_PAGE_ID_FPLN_FIX_INFO, (n))
#define DUP_ID(n) MFD_ID(MFD_PAGE_ID_FPLN_DUPLICATE, (n))
#define OFS_ID(n) MFD_ID(MFD_PAGE_ID_FPLN_OFFSET, (n))
#define LLX_ID(n) MFD_ID(MFD_PAGE_ID_FPLN_LL_XING, (n))
#define WND_ID(n) MFD_ID(MFD_PAGE_ID_WIND, (n))
#define CLA_ID(n) MFD_ID(MFD_PAGE_ID_CLOSEST, (n))
#define ALT_ID(n) MFD_ID(MFD_PAGE_ID_ALTERNATE, (n))
#define ETP_ID(n) MFD_ID(MFD_PAGE_ID_ETP, (n))
#define PWP_ID(n) MFD_ID(MFD_PAGE_ID_DATA_WPT, (n))
#define PNV_ID(n) MFD_ID(MFD_PAGE_ID_DATA_NAVAID, (n))
#define PRT_ID(n) MFD_ID(MFD_PAGE_ID_DATA_ROUTE, (n))
#define RSL_ID(n) MFD_ID(MFD_PAGE_ID_RTE_SEL, (n))
#define GNS_ID(n) MFD_ID(MFD_PAGE_ID_POSITION_GNSS, (n))
#define REP_ID(n) MFD_ID(MFD_PAGE_ID_POSITION_REPORT, (n))
#define PRN_ID(n) MFD_ID(MFD_PAGE_ID_DATA_PRINTER, (n))
#define AIDR(n) MFD_ID(MFD_PAGE_ID_DATA_AIRPORT, 200 + (n))

/* ======================================================================================== */
/* Common                                                                                   */
/* ======================================================================================== */

typedef struct {
    A380XFlightPlans *fp;
    const A380XFplnPlan *plan;
    const A380XFplnRoute *route;   /* route of the revised element (primary or ALTN) */
    A380XMfdFplnRevised rev;
    int lplan, edit, altn, tmpy, sec;
    MfdColor vcol;                 /* value colour: green / yellow TMPY / white SEC */
} FprevCtx;

static void fprev_ctx(MfdPageContext *ctx, FprevCtx *c)
{
    memset(c, 0, sizeof(*c));
    c->fp = a380x_mfd_fpln_store(ctx);
    c->lplan = a380x_mfd_fpln_lateral_plan(ctx);
    c->plan = c->lplan >= 0 ? a380x_fpln_plan(c->fp, c->lplan) : NULL;
    c->rev = a380x_mfd_fpln_revised(ctx->side);
    c->altn = c->rev.valid ? c->rev.altn : 0;
    c->route = c->plan ? (c->altn ? &c->plan->alt : &c->plan->pri) : NULL;
    c->edit = a380x_mfd_fpln_edit_plan(ctx);
    c->tmpy = c->lplan == A380X_PLAN_TEMPORARY;
    c->sec = ctx->plan >= A380X_PLAN_SEC1;
    c->vcol = c->sec ? MFD_COL_WHITE : (c->tmpy ? MFD_COL_YELLOW : MFD_COL_GREEN);
}

static const A380XFplnLeg *fprev_rev_leg(const FprevCtx *c)
{
    if (!c->route || !c->rev.valid || c->rev.leg < 0 || c->rev.leg >= c->route->count) return NULL;
    return &c->route->el[c->rev.leg];
}

static void fprev_uri(const MfdPageContext *ctx, const char *page, char *buf, size_t n)
{
    snprintf(buf, n, "fms/%.12s/%.40s", ctx->uri->category[0] ? ctx->uri->category : "active", page);
}

static void fprev_text_c(MfdUi *ui, float x, float cy, MfdAnchor a, float fs, MfdColor c, const char *s)
{
    mfd_text(ui, x, cy - fs * 0.5f + MFD_FONT_BASELINE * fs, a, fs, c, s);
}

static void fprev_text_top(MfdUi *ui, float x, float top, MfdAnchor a, float fs, MfdColor c, const char *s)
{
    mfd_text(ui, x, mfd_baseline(top, fs), a, fs, c, s);
}

/* Bottom row: RETURN (left, no TMPY) / TMPY F-PLN (right, yellow, TMPY). Returns 1 = RETURN,
 * 2 = TMPY F-PLN, 0 = nothing. The navigation is done by the caller (fprev_footer_nav). */
static int fprev_footer(MfdPageContext *ctx, MfdId id_ret, MfdId id_tmpy, int tmpy)
{
    MfdButtonDesc bd;
    if (!tmpy && mfd_button(ctx->ui, id_ret, mfd_rect(2.0f, FPREV_BOTTOM_Y, 111.0f, MFD_BUTTON_H), "RETURN", 0))
        return 1;
    if (tmpy) {
        mfd_button_desc_init(&bd, "TMPY F-PLN");
        bd.flags = MFD_BTN_TEXT_YELLOW;
        if (mfd_button_ex(ctx->ui, id_tmpy, mfd_rect(600.0f, FPREV_BOTTOM_Y, 166.0f, MFD_BUTTON_H), &bd) ==
            MFD_BUTTON_CLICKED)
            return 2;
    }
    return 0;
}

static void fprev_footer_nav(MfdPageContext *ctx, int which)
{
    char uri[MFD_URI_LEN];
    if (!which) return;
    a380x_mfd_fpln_reset_revised(ctx->side);
    if (which == 1) {
        mfd_navigate_back(ctx);
    } else {
        fprev_uri(ctx, "f-pln", uri, sizeof(uri));
        mfd_navigate(ctx, uri);
    }
}

/* .mfd-fms-fpln-labeled-box-container: 1 px light-grey frame, title on the top border. */
static void fprev_labelled_box(MfdPageContext *ctx, MfdRect r, const char *title, const char *title2, MfdColor c2)
{
    float w = mfd_text_width(title, 20.0f) + (title2 ? mfd_text_width(title2, 24.0f) : 0.0f) + 4.0f;
    mfd_draw_bevel(ctx->dl, r, 1.0f, MFD_COL_LIGHT_GREY, MFD_BEVEL_SOLID);
    mfd_draw_fill_rect(ctx->dl, mfd_rect(r.x + 11.0f, r.y - 12.0f, w, 24.0f), MFD_COL_BLACK);
    fprev_text_c(ctx->ui, r.x + 13.0f, r.y, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, title);
    if (title2)
        fprev_text_c(ctx->ui, r.x + 13.0f + mfd_text_width(title, 20.0f), r.y, MFD_ANCHOR_LEFT, 24.0f, c2, title2);
}

/* Label (20 px, top) over value (25 px, 10 px below); optional trailing unit (6 px gap). */
static void fprev_label_value(MfdUi *ui, float x, float top, const char *label, const char *value, MfdColor vc,
                              const char *unit)
{
    fprev_text_top(ui, x, top, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, label);
    fprev_text_top(ui, x, top + 30.0f, MFD_ANCHOR_LEFT, 25.0f, vc, value);
    if (unit && unit[0])
        fprev_text_top(ui, x + mfd_text_width(value, 25.0f) + 6.0f, top + 34.0f, MFD_ANCHOR_LEFT, 20.0f,
                       MFD_COL_DARK_BLUE, unit);
}

static void fprev_runway_label(const A380XNavRunway *rw, int metric, int ils, char *buf, size_t n)
{
    char des[16], len[24];
    int i, pad;
    snprintf(des, sizeof(des), "%s", rw->designator);
    if (isfinite(rw->length_ft))
        snprintf(len, sizeof(len), "%.0f", metric ? floor(rw->length_ft * MFD_M_PER_FT + 0.5) : floor(rw->length_ft + 0.5));
    else
        snprintf(len, sizeof(len), "-----");
    buf[0] = '\0';
    snprintf(buf, n, "%s", des);
    for (i = (int)strlen(des); i < 3; ++i) strncat(buf, NBSP, n - strlen(buf) - 1);
    strncat(buf, NBSP, n - strlen(buf) - 1);
    pad = 5 - (int)strlen(len);
    for (i = 0; i < pad; ++i) strncat(buf, NBSP, n - strlen(buf) - 1);
    strncat(buf, len, n - strlen(buf) - 1);
    strncat(buf, metric ? "M" : "FT", n - strlen(buf) - 1);
    if (ils && rw->ls_ident[0]) strncat(buf, " ILS", n - strlen(buf) - 1);
}

static void fprev_runway_values(MfdUi *ui, const A380XNavRunway *rw, int metric, float x_len, float x_crs, float top,
                                MfdColor vc)
{
    char t[32];
    if (rw && isfinite(rw->length_ft))
        snprintf(t, sizeof(t), "%.0f", metric ? floor(rw->length_ft * MFD_M_PER_FT + 0.5) : floor(rw->length_ft + 0.5));
    else
        snprintf(t, sizeof(t), "----");
    fprev_label_value(ui, x_len, top, "LENGTH", t, vc, metric ? "M" : "FT");
    if (rw && isfinite(rw->mag_brg)) snprintf(t, sizeof(t), "%03.0f", fmod(floor(rw->mag_brg + 0.5) + 359.0, 360.0) + 1.0);
    else snprintf(t, sizeof(t), "---");
    fprev_label_value(ui, x_crs, top, "CRS", t, vc, DEG);
}

static void fprev_freq(const A380XNavRunway *rw, char *buf, size_t n)
{
    if (rw && rw->ls_freq_mhz > 0.0f) snprintf(buf, n, "%.2f", (double)rw->ls_freq_mhz);
    else snprintf(buf, n, "---.--");
}

/* ======================================================================================== */
/* DUPLICATE NAMES (spec 05 section 14)                                                     */
/* ======================================================================================== */

typedef struct {
    int open;
    unsigned req;
    int n, from, result;
    A380XNavFix items[A380X_MFD_DUP_MAX];
    A380XNavFix chosen;
} FprevDup;

static FprevDup fprev_dup[MFD_SIDE_COUNT];

void a380x_mfd_fpln_dup_open(MfdSide side, unsigned requester, const A380XNavFix *items, int n)
{
    FprevDup *d;
    if ((int)side < 0 || (int)side >= MFD_SIDE_COUNT || !items || n <= 0) return;
    d = &fprev_dup[side];
    if (n > A380X_MFD_DUP_MAX) n = A380X_MFD_DUP_MAX;
    memcpy(d->items, items, sizeof(items[0]) * (size_t)n);
    d->n = n;
    d->from = 0;
    d->req = requester;
    d->result = 0;
    d->open = 1;
}

int a380x_mfd_fpln_dup_is_open(MfdSide side)
{
    return (int)side >= 0 && (int)side < MFD_SIDE_COUNT && fprev_dup[side].open;
}

static void fprev_dup_coord(double lat, double lon, char *buf, size_t n)
{
    long a = (long)floor(fabs(lat) * 60.0 + 0.5), b = (long)floor(fabs(lon) * 60.0 + 0.5);
    snprintf(buf, n, "%02ld" DEG "%02ld%c/%03ld" DEG "%02ld%c", a / 60, a % 60, lat >= 0 ? 'N' : 'S', b / 60, b % 60,
             lon >= 0 ? 'E' : 'W');
}

static void fprev_dup_draw(MfdPageContext *ctx, FprevDup *d)
{
    MfdUi *ui = ctx->ui;
    MfdDrawList *dl = ctx->dl;
    MfdLayer old = mfd_draw_get_layer(dl);
    static const char *const hdr[4] = {"IDENT", "DIST(NM)", "LAT/LONG", "FREQ/CHAN"};
    static const float col_x[5] = {0.0f, 153.6f, 307.2f, 537.6f, 768.0f};
    int i, part, dist_valid = 0;
    float box_y = 276.0f, row_h = 50.9f;
    mfd_draw_set_layer(dl, MFD_LAYER_OVERLAY);
    mfd_ui_hit(ui, DUP_ID(1), MFD_PART_BLOCKER, mfd_rect(0.0f, MFD_TITLE_Y0, 768.0f, MFD_BODY_Y1 - MFD_TITLE_Y0));
    mfd_draw_fill_rect(dl, mfd_rect(0.0f, MFD_TITLE_Y0, 768.0f, MFD_BODY_Y1 - MFD_TITLE_Y0), MFD_COL_BLACK);
    /* own title bar (ActivePageTitleBar, FMS style) */
    mfd_draw_fill_rect(dl, mfd_rect(0.0f, MFD_TITLE_Y0, 594.0f, 40.0f), MFD_COL_DARK_GREY);
    mfd_draw_fill_rect(dl, mfd_rect(596.0f, MFD_TITLE_Y0, 70.0f, 40.0f), MFD_COL_DARK_GREY);
    mfd_draw_fill_rect(dl, mfd_rect(668.0f, MFD_TITLE_Y0, 100.0f, 40.0f), MFD_COL_DARK_GREY);
    mfd_draw_text(dl, MFD_FONT_SZ, MFD_FS_TITLE, MFD_COL_TITLE_TEXT, MFD_ANCHOR_LEFT, 7.0f, 125.0f, "DUPLICATE NAMES");
    if (ctx->in && ctx->in->engine_out) {
        mfd_draw_fill_rect(dl, mfd_rect(612.0f, 101.0f, mfd_text_width("EO", 30.0f) + 4.0f, 34.0f), MFD_COL_AMBER);
        mfd_draw_text(dl, MFD_FONT_SZ, 30.0f, MFD_COL_TITLE_TEXT, MFD_ANCHOR_LEFT, 614.0f, 127.0f, "EO");
    }
    for (i = 0; i < 4; ++i)
        fprev_text_c(ui, (col_x[i] + col_x[i + 1]) * 0.5f, 257.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, hdr[i]);
    mfd_draw_bevel(dl, mfd_rect(0.0f, box_y, 768.0f, 511.0f), 2.0f, MFD_COL_DARK_GREY, MFD_BEVEL_SOLID);
    for (i = 0; i < d->n; ++i)
        if (d->items[i].dist_nm > 0.0) dist_valid = 1;
    if (mfd_ui_clicked_part(ui, DUP_ID(2), &part) && part >= 0 && d->from + part < d->n) {
        d->chosen = d->items[d->from + part];
        d->result = 1;
        d->open = 0;
    }
    for (i = 0; i < 10 && d->from + i < d->n; ++i) {
        const A380XNavFix *f = &d->items[d->from + i];
        MfdRect row = mfd_rect(2.0f, box_y + 2.0f + row_h * (float)i, 764.0f, row_h);
        float cy = row.y + row.h * 0.5f;
        char t[48];
        mfd_ui_hit(ui, DUP_ID(2), i, row);
        if (mfd_ui_is_hovered_part(ui, DUP_ID(2), i)) mfd_draw_bevel(dl, row, 2.0f, MFD_COL_CYAN, MFD_BEVEL_SOLID);
        fprev_text_c(ui, (col_x[0] + col_x[1]) * 0.5f, cy, MFD_ANCHOR_CENTER, 30.0f, MFD_COL_GREEN, f->ident);
        if (dist_valid) {
            snprintf(t, sizeof(t), "%.0f", floor(f->dist_nm + 0.5));
            fprev_text_c(ui, (col_x[1] + col_x[2]) * 0.5f, cy, MFD_ANCHOR_CENTER, 30.0f, MFD_COL_GREEN, t);
        }
        fprev_dup_coord(f->lat, f->lon, t, sizeof(t));
        fprev_text_c(ui, (col_x[2] + col_x[3]) * 0.5f, cy, MFD_ANCHOR_CENTER, 30.0f, MFD_COL_GREEN, t);
        if (f->freq > 0.0f) {
            if (f->freq > 120.0f) snprintf(t, sizeof(t), "%.0f", (double)f->freq);
            else snprintf(t, sizeof(t), "%.2f", (double)f->freq);
            fprev_text_c(ui, (col_x[3] + col_x[4]) * 0.5f, cy, MFD_ANCHOR_CENTER, 30.0f, MFD_COL_GREEN, t);
        }
    }
    if (mfd_icon_button(ui, DUP_ID(3), mfd_rect(324.0f, 797.0f, 50.0f, 50.0f), MFD_ICON_DOUBLE_DOWN,
                        !(d->n > d->from + 10)))
        d->from++;
    if (mfd_icon_button(ui, DUP_ID(4), mfd_rect(394.0f, 797.0f, 50.0f, 50.0f), MFD_ICON_DOUBLE_UP, d->from <= 0))
        d->from--;
    if (mfd_button(ui, DUP_ID(5), mfd_rect(2.0f, FPREV_BOTTOM_Y, 111.0f, MFD_BUTTON_H), "RETURN", 0)) {
        d->result = -1;
        d->open = 0;
    }
    mfd_draw_set_layer(dl, old);
}

int a380x_mfd_fpln_dup_run(MfdPageContext *ctx, unsigned requester, A380XNavFix *out)
{
    FprevDup *d;
    int r;
    if (!ctx || (int)ctx->side < 0 || (int)ctx->side >= MFD_SIDE_COUNT) return 0;
    d = &fprev_dup[ctx->side];
    if (ctx->entered && (d->open || d->result)) { /* navigation rejects the pending request */
        d->open = 0;
        d->result = 0;
        d->req = 0;
        return 0;
    }
    if (d->open) fprev_dup_draw(ctx, d);
    if (d->result != 0 && d->req == requester) {
        r = d->result;
        if (r == 1 && out) *out = d->chosen;
        d->result = 0;
        d->req = 0;
        return r;
    }
    return 0;
}

/* ======================================================================================== */
/* DEPARTURE (spec 05 section 7)                                                            */
/* ======================================================================================== */

static void dep_page(MfdPageContext *ctx)
{
    MfdUi *ui = ctx->ui;
    FprevCtx c;
    const A380XNavAirport *apt;
    const A380XNavRunway *rw = NULL;
    const A380XNavProcedure *sid = NULL;
    static char rwy_lbl[48][40], sid_lbl[FPREV_MAX_ITEMS][24];
    MfdMenuItem rwy_items[48], sid_items[FPREV_MAX_ITEMS], tr_items[FPREV_MAX_ITEMS];
    const A380XNavRunway *rwy_ptr[48];
    const A380XNavProcedure *sid_ptr[FPREV_MAX_ITEMS];
    const A380XNavProcTrans *tr_ptr[FPREV_MAX_ITEMS];
    int n_rwy = 0, n_sid = 0, n_tr = 0, i, k, metric = ctx->in ? ctx->in->metric_units : 1;
    MfdButtonDesc bd;
    char t[48];
    float top1 = R(36), top2 = R(96);

    fprev_ctx(ctx, &c);
    apt = (c.fp && c.route && c.route->origin_icao[0]) ? a380x_nav_airport(c.fp->nav, c.route->origin_icao) : NULL;
    if (apt && c.route->origin_rwy[0]) rw = a380x_nav_runway(apt, c.route->origin_rwy);
    if (apt && c.route->sid[0]) sid = a380x_nav_procedure(apt, A380X_PROC_SID, c.route->sid);

    /* lists */
    if (apt) {
        for (i = 0; i < apt->runway_count && n_rwy < 48; ++i) {
            rwy_ptr[n_rwy] = &apt->runways[i];
            fprev_runway_label(&apt->runways[i], metric, 1, rwy_lbl[n_rwy], sizeof(rwy_lbl[0]));
            rwy_items[n_rwy].label = rwy_lbl[n_rwy];
            rwy_items[n_rwy].disabled = 0;
            n_rwy++;
        }
        sid_items[0].label = "NONE";
        sid_items[0].disabled = 0;
        sid_ptr[0] = NULL;
        n_sid = 1;
        for (i = 0; i < a380x_nav_procedure_count(apt, A380X_PROC_SID) && n_sid < FPREV_MAX_ITEMS; ++i) {
            const A380XNavProcedure *p = a380x_nav_procedure_at(apt, A380X_PROC_SID, i);
            if (!p || (c.route->origin_rwy[0] && !a380x_nav_sid_serves_runway(apt, p, c.route->origin_rwy))) continue;
            snprintf(sid_lbl[n_sid], sizeof(sid_lbl[0]), "%s%s", p->ident, p->rnp_ar ? " (RNP)" : "");
            sid_items[n_sid].label = sid_lbl[n_sid];
            sid_items[n_sid].disabled = 0;
            sid_ptr[n_sid++] = p;
        }
        tr_items[0].label = "NONE";
        tr_items[0].disabled = 0;
        n_tr = 1;
        if (sid) {
            const A380XNavProcTrans *tl[FPREV_MAX_ITEMS];
            int m = a380x_nav_proc_transitions(apt, sid, A380X_TRANS_ENROUTE, tl, FPREV_MAX_ITEMS - 1);
            if (m > FPREV_MAX_ITEMS - 1) m = FPREV_MAX_ITEMS - 1;
            for (i = 0; i < m; ++i) {
                tr_ptr[n_tr] = tl[i];
                tr_items[n_tr].label = tl[i]->ident;
                tr_items[n_tr].disabled = 0;
                n_tr++;
            }
        }
    }

    fprev_labelled_box(ctx, mfd_rect(0.0f, R(20), 768.0f, 142.0f), "SELECTED DEPARTURE", NULL, MFD_COL_WHITE);
    /* row 1 */
    fprev_text_c(ui, 16.0f, top1 + 25.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "FROM");
    fprev_text_c(ui, 81.0f, top1 + 25.0f, MFD_ANCHOR_LEFT, 25.0f, c.vcol,
                 (c.route && c.route->origin_icao[0]) ? c.route->origin_icao : "----");
    fprev_label_value(ui, 384.0f, top1, "RWY", rw ? rw->designator : "---", c.vcol, NULL);
    fprev_runway_values(ui, rw, metric, 507.0f, 666.0f, top1, c.vcol);
    /* row 2 */
    fprev_label_value(ui, 16.0f, top2, "EOSID", rw ? "NONE" : "------", c.vcol, NULL);
    fprev_freq(rw, t, sizeof(t));
    fprev_label_value(ui, 200.0f, top2, "FREQ/CHAN", t, c.vcol, NULL);
    if (c.route && c.route->sid[0]) snprintf(t, sizeof(t), "%s", c.route->sid);
    else if (c.route && c.route->sid_none) snprintf(t, sizeof(t), "NONE");
    else snprintf(t, sizeof(t), "%s", n_sid > 1 ? "------" : "NONE");
    fprev_label_value(ui, 421.0f, top2, "SID", t, c.vcol, NULL);
    if (c.route && c.route->sid_trans[0]) snprintf(t, sizeof(t), "%s", c.route->sid_trans);
    else if (sid && n_tr <= 1) snprintf(t, sizeof(t), "NONE");
    else snprintf(t, sizeof(t), "------");
    fprev_label_value(ui, 605.0f, top2, "TRANS", t, c.vcol, NULL);

    /* menu buttons */
    mfd_button_desc_init(&bd, "RWY");
    bd.menu = rwy_items;
    bd.menu_count = n_rwy;
    bd.scroll_to = -1;
    bd.flags = n_rwy ? 0u : MFD_BTN_DISABLED;
    k = mfd_button_ex(ui, DEP_ID(1), mfd_rect(50.0f, R(182), 250.0f, MFD_BUTTON_H), &bd);
    if (k >= 0 && k < n_rwy) a380x_mfd_fpln_result(ctx, a380x_fpln_set_origin_runway(c.fp, c.edit, c.altn, rwy_ptr[k]->ident));
    mfd_button_desc_init(&bd, "SID");
    bd.menu = sid_items;
    bd.menu_count = n_sid;
    bd.scroll_to = -1;
    bd.flags = (rw && n_sid > 1) ? 0u : MFD_BTN_DISABLED; /* [PORT] disabled without SIDs */
    k = mfd_button_ex(ui, DEP_ID(2), mfd_rect(400.0f, R(182), 140.0f, MFD_BUTTON_H), &bd);
    if (k >= 0 && k < n_sid)
        a380x_mfd_fpln_result(ctx, a380x_fpln_set_sid(c.fp, c.edit, c.altn, k == 0 ? "NONE" : sid_ptr[k]->ident));
    mfd_button_desc_init(&bd, "TRANS");
    bd.menu = tr_items;
    bd.menu_count = n_tr;
    bd.scroll_to = -1;
    bd.flags = (sid && n_tr > 1) ? 0u : MFD_BTN_DISABLED;
    k = mfd_button_ex(ui, DEP_ID(3), mfd_rect(590.0f, R(182), 130.0f, MFD_BUTTON_H), &bd);
    if (k >= 0 && k < n_tr)
        a380x_mfd_fpln_result(ctx, a380x_fpln_set_sid_trans(c.fp, c.edit, c.altn, k == 0 ? "NONE" : tr_ptr[k]->ident));

    fprev_footer_nav(ctx, fprev_footer(ctx, DEP_ID(10), DEP_ID(11), c.tmpy));
}

/* ======================================================================================== */
/* ARRIVAL (spec 05 section 8)                                                              */
/* ======================================================================================== */

static int arr_appr_listed(const A380XNavProcedure *p)
{
    switch (p->appr_type) {
    case A380X_APPR_TACAN: case A380X_APPR_MLS: case A380X_APPR_MLS_A: case A380X_APPR_MLS_BC:
    case A380X_APPR_LOC_BACKCOURSE:
        return 0;
    default:
        return p->runway[0] != '\0';
    }
}

static int arr_appr_less(const A380XNavProcedure *a, const A380XNavProcedure *b)
{
    int c = strcmp(a->runway, b->runway);
    if (c) return c < 0;
    return a380x_nav_approach_type_order(a->appr_type) < a380x_nav_approach_type_order(b->appr_type);
}

static void arr_page(MfdPageContext *ctx)
{
    MfdUi *ui = ctx->ui;
    FprevCtx c;
    const A380XNavAirport *apt;
    const A380XNavRunway *rw = NULL;
    const A380XNavProcedure *appr = NULL, *star = NULL;
    static char rwy_lbl[48][40], appr_lbl[FPREV_MAX_ITEMS][32], via_lbl[FPREV_MAX_ITEMS][24];
    MfdMenuItem rwy_items[48], appr_items[FPREV_MAX_ITEMS], via_items[FPREV_MAX_ITEMS], star_items[FPREV_MAX_ITEMS],
        tr_items[FPREV_MAX_ITEMS];
    const A380XNavRunway *rwy_ptr[48];
    const A380XNavProcedure *appr_ptr[FPREV_MAX_ITEMS], *star_ptr[FPREV_MAX_ITEMS];
    const A380XNavProcTrans *via_ptr[FPREV_MAX_ITEMS], *tr_ptr[FPREV_MAX_ITEMS];
    int n_rwy = 0, n_appr = 0, n_via = 0, n_star = 0, n_tr = 0, n_appr_db = 0, n_star_db = 0, n_via_db = 0;
    int i, j, k, metric = ctx->in ? ctx->in->metric_units : 1, appr_scroll = -1;
    MfdButtonDesc bd;
    char t[48];
    static const float X[5] = {16.0f, 163.0f, 310.0f, 458.0f, 605.0f};
    float top1 = R(36), top2 = R(96);

    fprev_ctx(ctx, &c);
    apt = (c.fp && c.route && c.route->dest_icao[0]) ? a380x_nav_airport(c.fp->nav, c.route->dest_icao) : NULL;
    if (apt && c.route->dest_rwy[0]) rw = a380x_nav_runway(apt, c.route->dest_rwy);
    if (apt && c.route->approach[0]) appr = a380x_nav_procedure(apt, A380X_PROC_APPROACH, c.route->approach);
    if (apt && c.route->star[0]) star = a380x_nav_procedure(apt, A380X_PROC_STAR, c.route->star);

    if (apt) {
        for (i = 0; i < apt->runway_count && n_rwy < 48; ++i) {
            rwy_ptr[n_rwy] = &apt->runways[i];
            fprev_runway_label(&apt->runways[i], metric, 0, rwy_lbl[n_rwy], sizeof(rwy_lbl[0]));
            rwy_items[n_rwy].label = rwy_lbl[n_rwy];
            rwy_items[n_rwy].disabled = 0;
            n_rwy++;
        }
        /* approaches: filtered and sorted by runway then type order */
        appr_items[0].label = "NONE";
        appr_items[0].disabled = 0;
        appr_ptr[0] = NULL;
        n_appr = 1;
        for (i = 0; i < a380x_nav_procedure_count(apt, A380X_PROC_APPROACH) && n_appr < FPREV_MAX_ITEMS; ++i) {
            const A380XNavProcedure *p = a380x_nav_procedure_at(apt, A380X_PROC_APPROACH, i);
            if (!p || !arr_appr_listed(p)) continue;
            for (j = n_appr; j > 1 && arr_appr_less(p, appr_ptr[j - 1]); --j) appr_ptr[j] = appr_ptr[j - 1];
            appr_ptr[j] = p;
            n_appr++;
        }
        n_appr_db = n_appr - 1;
        for (i = 1; i < n_appr; ++i) {
            a380x_nav_approach_name(appr_ptr[i], 1, appr_lbl[i], sizeof(appr_lbl[0]));
            appr_items[i].label = appr_lbl[i];
            appr_items[i].disabled = 0;
            if (appr_scroll < 0 && c.route->dest_rwy[0] && !strcmp(appr_ptr[i]->runway, c.route->dest_rwy))
                appr_scroll = i;
        }
        /* VIAs */
        via_items[0].label = "NONE";
        via_items[0].disabled = 0;
        n_via = 1;
        if (appr) {
            const A380XNavProcTrans *vl[FPREV_MAX_ITEMS], *srt[FPREV_MAX_ITEMS];
            int m = a380x_nav_proc_transitions(apt, appr, A380X_TRANS_APPR_VIA, vl, FPREV_MAX_ITEMS - 1), ns = 0;
            if (m > FPREV_MAX_ITEMS - 1) m = FPREV_MAX_ITEMS - 1;
            n_via_db = m;
            if (star) {
                ns = a380x_nav_proc_transitions(apt, star, A380X_TRANS_RUNWAY, srt, FPREV_MAX_ITEMS);
                if (ns > FPREV_MAX_ITEMS) ns = FPREV_MAX_ITEMS;
            }
            for (i = 0; i < m; ++i) {
                int ok = ns == 0;
                for (j = 0; j < ns && !ok; ++j) {
                    const A380XNavProcTrans *s = srt[j];
                    if (s->leg_count > 0 && vl[i]->leg_count > 0 &&
                        !strcmp(apt->legs[s->first_leg + s->leg_count - 1].fix.ident,
                                apt->legs[vl[i]->first_leg].fix.ident))
                        ok = 1;
                }
                if (!ok) continue;
                snprintf(via_lbl[n_via], sizeof(via_lbl[0]), "%s%s", vl[i]->ident, appr->rnp_ar ? " (RNP)" : "");
                via_items[n_via].label = via_lbl[n_via];
                via_items[n_via].disabled = 0;
                via_ptr[n_via++] = vl[i];
            }
        }
        /* STARs */
        star_items[0].label = "NONE";
        star_items[0].disabled = 0;
        n_star = 1;
        n_star_db = a380x_nav_procedure_count(apt, A380X_PROC_STAR);
        for (i = 0; i < n_star_db && n_star < FPREV_MAX_ITEMS; ++i) {
            const A380XNavProcedure *p = a380x_nav_procedure_at(apt, A380X_PROC_STAR, i);
            if (!p || (appr && !a380x_nav_star_serves_runway(apt, p, appr->runway))) continue;
            star_items[n_star].label = p->ident;
            star_items[n_star].disabled = 0;
            star_ptr[n_star++] = p;
        }
        tr_items[0].label = "NONE";
        tr_items[0].disabled = 0;
        n_tr = 1;
        if (star) {
            const A380XNavProcTrans *tl[FPREV_MAX_ITEMS];
            int m = a380x_nav_proc_transitions(apt, star, A380X_TRANS_ENROUTE, tl, FPREV_MAX_ITEMS - 1);
            if (m > FPREV_MAX_ITEMS - 1) m = FPREV_MAX_ITEMS - 1;
            for (i = 0; i < m; ++i) {
                tr_ptr[n_tr] = tl[i];
                tr_items[n_tr].label = tl[i]->ident;
                tr_items[n_tr].disabled = 0;
                n_tr++;
            }
        }
    }

    fprev_labelled_box(ctx, mfd_rect(0.0f, R(20), 768.0f, 142.0f), "SELECTED ARRIVAL", NULL, MFD_COL_WHITE);
    fprev_text_c(ui, X[0], top1 + 25.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "TO");
    fprev_text_c(ui, X[0] + mfd_text_width("TO", 20.0f) + 12.0f, top1 + 25.0f, MFD_ANCHOR_LEFT, 25.0f, c.vcol,
                 (c.route && c.route->dest_icao[0]) ? c.route->dest_icao : "----");
    fprev_label_value(ui, X[1], top1, "LS", (rw && rw->ls_ident[0]) ? rw->ls_ident : "----", c.vcol, NULL);
    fprev_label_value(ui, X[2], top1, "RWY", rw ? rw->designator : "---", c.vcol, NULL);
    fprev_runway_values(ui, rw, metric, X[3], X[4], top1, c.vcol);
    if (appr) a380x_nav_approach_name(appr, 0, t, sizeof(t));
    else if (c.route && c.route->appr_none) snprintf(t, sizeof(t), "NONE");
    else snprintf(t, sizeof(t), "%s", n_appr_db > 0 ? "------" : "NONE");
    fprev_label_value(ui, X[0], top2, "APPR", t, c.vcol, NULL);
    fprev_freq(appr ? rw : NULL, t, sizeof(t));
    fprev_label_value(ui, X[1], top2, "FREQ/CHAN", t, c.vcol, NULL);
    if (c.route && c.route->appr_via[0]) snprintf(t, sizeof(t), "%s", c.route->appr_via);
    else snprintf(t, sizeof(t), "%s", (!appr || n_via_db > 0) ? "------" : "NONE");
    fprev_label_value(ui, X[2], top2, "VIA", t, c.vcol, NULL);
    if (c.route && c.route->star[0]) snprintf(t, sizeof(t), "%s", c.route->star);
    else if (c.route && c.route->star_none) snprintf(t, sizeof(t), "NONE");
    else snprintf(t, sizeof(t), "%s", n_star_db > 0 ? "------" : "NONE");
    fprev_label_value(ui, X[3], top2, "STAR", t, c.vcol, NULL);
    if (c.route && c.route->star_trans[0]) snprintf(t, sizeof(t), "%s", c.route->star_trans);
    else if (star && n_tr <= 1) snprintf(t, sizeof(t), "NONE");
    else snprintf(t, sizeof(t), "------");
    fprev_label_value(ui, X[4], top2, "TRANS", t, c.vcol, NULL);

    mfd_button_desc_init(&bd, "RWY");
    bd.menu = rwy_items;
    bd.menu_count = n_rwy;
    bd.scroll_to = -1;
    bd.flags = n_rwy ? 0u : MFD_BTN_DISABLED;
    k = mfd_button_ex(ui, ARR_ID(1), mfd_rect(0.0f, R(182), 190.0f, MFD_BUTTON_H), &bd);
    if (k >= 0 && k < n_rwy) a380x_mfd_fpln_result(ctx, a380x_fpln_set_dest_runway(c.fp, c.edit, c.altn, rwy_ptr[k]->ident));
    mfd_button_desc_init(&bd, "APPR");
    bd.menu = appr_items;
    bd.menu_count = n_appr;
    bd.scroll_to = appr_scroll;
    bd.flags = n_appr_db > 0 ? 0u : MFD_BTN_DISABLED;
    k = mfd_button_ex(ui, ARR_ID(2), mfd_rect(201.0f, R(182), 160.0f, MFD_BUTTON_H), &bd);
    if (k >= 0 && k < n_appr)
        a380x_mfd_fpln_result(ctx, a380x_fpln_set_approach(c.fp, c.edit, c.altn, k == 0 ? "NONE" : appr_ptr[k]->ident));
    mfd_button_desc_init(&bd, "VIA");
    bd.menu = via_items;
    bd.menu_count = n_via;
    bd.scroll_to = -1;
    bd.flags = (appr && n_via > 1) ? 0u : MFD_BTN_DISABLED;
    k = mfd_button_ex(ui, ARR_ID(3), mfd_rect(372.0f, R(182), 125.0f, MFD_BUTTON_H), &bd);
    if (k >= 0 && k < n_via)
        a380x_mfd_fpln_result(ctx, a380x_fpln_set_appr_via(c.fp, c.edit, c.altn, k == 0 ? "NONE" : via_ptr[k]->ident));
    mfd_button_desc_init(&bd, "STAR");
    bd.menu = star_items;
    bd.menu_count = n_star;
    bd.scroll_to = -1;
    bd.flags = (n_star_db > 0 && appr) ? 0u : MFD_BTN_DISABLED;
    k = mfd_button_ex(ui, ARR_ID(4), mfd_rect(507.0f, R(182), 125.0f, MFD_BUTTON_H), &bd);
    if (k >= 0 && k < n_star)
        a380x_mfd_fpln_result(ctx, a380x_fpln_set_star(c.fp, c.edit, c.altn, k == 0 ? "NONE" : star_ptr[k]->ident));
    mfd_button_desc_init(&bd, "TRANS");
    bd.menu = tr_items;
    bd.menu_count = n_tr;
    bd.scroll_to = -1;
    bd.flags = (star && n_tr > 1) ? 0u : MFD_BTN_DISABLED;
    k = mfd_button_ex(ui, ARR_ID(5), mfd_rect(643.0f, R(182), 125.0f, MFD_BUTTON_H), &bd);
    if (k >= 0 && k < n_tr)
        a380x_mfd_fpln_result(ctx, a380x_fpln_set_star_trans(c.fp, c.edit, c.altn, k == 0 ? "NONE" : tr_ptr[k]->ident));

    fprev_footer_nav(ctx, fprev_footer(ctx, ARR_ID(10), ARR_ID(11), c.tmpy));
}

/* ======================================================================================== */
/* AIRWAYS (spec 05 section 9)                                                              */
/* ======================================================================================== */

static void awy_finalise(MfdPageContext *ctx, const FprevCtx *c)
{
    if (c->plan && c->plan->awy.active) a380x_mfd_fpln_result(ctx, a380x_fpln_airway_finalise(c->fp, c->edit));
}

static void awy_page(MfdPageContext *ctx)
{
    MfdFplnAwyState *st = MFD_PAGE_STATE(ctx, MfdFplnAwyState);
    MfdUi *ui = ctx->ui;
    FprevCtx c;
    const A380XFplnLeg *L;
    const A380XFplnAirwayEntry *e;
    int i, rows, which;
    A380XNavFix chosen;

    fprev_ctx(ctx, &c);
    L = fprev_rev_leg(&c);
    e = c.plan ? &c.plan->awy : NULL;

    fprev_text_c(ui, 15.0f, R(28.5), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "AIRWAYS FROM");
    if (L) fprev_text_c(ui, 186.0f, R(28.5), MFD_ANCHOR_LEFT, 30.0f, c.tmpy ? MFD_COL_YELLOW : MFD_COL_GREEN, L->ident);
    mfd_draw_box(ctx->dl, mfd_rect(30.0f, R(52), 708.0f, 630.0f), MFD_COL_BLACK, 2.0f, MFD_COL_LIGHT_GREY,
                 MFD_BEVEL_RAISED);

    rows = (e && e->active) ? e->line_count : 0;
    /* [PORT] an extra VIA-only line after an airway line without TO: automatic intersection */
    if (rows > 0 && rows < A380X_FPLN_AWY_LINES) {
        const A380XFplnAwyLine *ll = &e->line[rows - 1];
        if (ll->via_locked && !ll->to_locked && ll->via[0] && strcmp(ll->via, "DCT") != 0) rows++;
    }
    for (i = 0; i < rows && i < A380X_FPLN_AWY_LINES; ++i) {
        int real = i < e->line_count, last = real && i == e->line_count - 1, extra = !real;
        const A380XFplnAwyLine *ln = real ? &e->line[i] : NULL;
        float y = R(84) + 52.0f * (float)i;
        MfdFieldDesc fv_d, ft_d;
        MfdFieldValue fv, ft;
        MfdValue out;
        float wv, wt;
        mfd_field_desc_init(&fv_d, MFD_FMT_TXT_AIRWAY);
        mfd_field_desc_init(&ft_d, MFD_FMT_TXT_WAYPOINT);
        fv_d.flags = MFD_FIELD_YELLOW_WHEN_DISABLED | (c.tmpy ? MFD_FIELD_TMPY : 0u);
        ft_d.flags = fv_d.flags;
        memset(&fv, 0, sizeof(fv));
        memset(&ft, 0, sizeof(ft));
        if (ln && ln->via[0]) {
            fv.has_value = 1;
            fv.text = ln->via;
        }
        if (ln && ln->to_locked) {
            ft.has_value = 1;
            ft.text = ln->to.ident;
        }
        if ((ln && ln->via_locked) || (!last && !extra)) fv_d.flags |= MFD_FIELD_DISABLED;
        if ((ln && ln->to_locked) || extra || (!last && !extra)) ft_d.flags |= MFD_FIELD_DISABLED;
        wv = mfd_field_auto_width(&fv_d, &fv);
        wt = mfd_field_auto_width(&ft_d, &ft);
        fprev_text_c(ui, 47.0f, y + 18.5f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "VIA");
        if (mfd_input_field(ui, AWY_ID(10 + i * 2), 47.0f + mfd_text_width("VIA", 20.0f) + 5.0f, y, &fv_d, &fv, &out) ==
                MFD_FIELD_COMMITTED &&
            out.str[0])
            a380x_mfd_fpln_result(ctx, a380x_fpln_airway_via(c.fp, c.edit, out.str));
        if (!extra) {
            fprev_text_c(ui, 721.0f - wt - 5.0f, y + 18.5f, MFD_ANCHOR_RIGHT, 20.0f, MFD_COL_WHITE, "TO");
            if (mfd_input_field(ui, AWY_ID(11 + i * 2), 721.0f - wt, y, &ft_d, &ft, &out) == MFD_FIELD_COMMITTED &&
                out.str[0] && ln) {
                if (ln->via[0] && strcmp(ln->via, "DCT") != 0) {
                    a380x_mfd_fpln_result(ctx, a380x_fpln_airway_to_ident(c.fp, c.edit, out.str));
                } else {
                    A380XNavFix fx[A380X_MFD_DUP_MAX];
                    int n = a380x_mfd_fpln_resolve_place(ctx, out.str, fx, A380X_MFD_DUP_MAX);
                    if (n == 1) a380x_mfd_fpln_result(ctx, a380x_fpln_airway_to_fix(c.fp, c.edit, &fx[0], 1));
                    else if (n > 1) {
                        a380x_mfd_fpln_dup_open(ctx->side, FPREV_REQ_AWY, fx, n);
                        st->dup_wait = 1;
                    }
                }
            }
        }
        (void)wv;
    }
    mfd_icon_button(ui, AWY_ID(2), mfd_rect(314.0f, R(687), 60.0f, 60.0f), MFD_ICON_DOUBLE_DOWN, 1);
    mfd_icon_button(ui, AWY_ID(3), mfd_rect(394.0f, R(687), 60.0f, 60.0f), MFD_ICON_DOUBLE_UP, 1);

    which = fprev_footer(ctx, AWY_ID(4), AWY_ID(5), c.tmpy);
    if (which == 1 && c.sec) awy_finalise(ctx, &c);
    if (which == 2) awy_finalise(ctx, &c);
    if (which) {
        char uri[MFD_URI_LEN];
        a380x_mfd_fpln_reset_revised(ctx->side);
        fprev_uri(ctx, "f-pln", uri, sizeof(uri));
        mfd_navigate(ctx, uri);
    }
    if (a380x_mfd_fpln_dup_run(ctx, FPREV_REQ_AWY, &chosen) == 1 && st->dup_wait)
        a380x_mfd_fpln_result(ctx, a380x_fpln_airway_to_fix(c.fp, c.edit, &chosen, 1));
    if (!a380x_mfd_fpln_dup_is_open(ctx->side)) st->dup_wait = 0;
}

/* ======================================================================================== */
/* DIRECT-TO (spec 05 section 10)                                                           */
/* ======================================================================================== */

static void dir_do(MfdPageContext *ctx, A380XFlightPlans *fp, int leg, const A380XNavFix *f, int mode)
{
    A380XFplnAircraft ac;
    a380x_mfd_fpln_aircraft(ctx, &ac);
    if (a380x_fpln_has_tmpy(fp)) {
        a380x_mfd_fpln_tmpy_erase(ctx);
        a380x_mfd_fpln_reset_revised(ctx->side);
    }
    if (leg >= 0) {
        a380x_mfd_fpln_set_revised(ctx->side, A380X_PLAN_ACTIVE, 0, leg);
        a380x_mfd_fpln_result(ctx, a380x_fpln_direct_to_leg(fp, A380X_PLAN_ACTIVE, &ac, leg, (A380XDirToMode)mode, NAN));
    } else if (f) {
        a380x_mfd_fpln_result(ctx, a380x_fpln_direct_to_fix(fp, A380X_PLAN_ACTIVE, &ac, f, (A380XDirToMode)mode, NAN));
    }
}

static void dir_page(MfdPageContext *ctx)
{
    MfdFplnDirState *st = MFD_PAGE_STATE(ctx, MfdFplnDirState);
    MfdUi *ui = ctx->ui;
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    const A380XFplnPlan *act = fp ? a380x_fpln_plan(fp, A380X_PLAN_ACTIVE) : NULL;
    const A380XFplnPlan *tmp = fp ? a380x_fpln_plan(fp, A380X_PLAN_TEMPORARY) : NULL;
    A380XMfdFplnRevised rev = a380x_mfd_fpln_revised(ctx->side);
    const char *vals[FPREV_MAX_ITEMS + 1];
    int map[FPREV_MAX_ITEMS + 1], n = 0, i, sel = -1, tmpy = tmp != NULL;
    MfdDropdownDesc dd;
    char typed[32], t[32];
    static const char *const opts[4] = {"DIRECT", "DIRECT WITH ABEAM", "CRS IN", "CRS OUT"};
    MfdColor vc = tmpy ? MFD_COL_YELLOW : MFD_COL_GREEN;
    A380XNavFix chosen;

    if (ctx->entered) {
        st->option = 0;
        st->selected = -1;
        st->typed[0] = '\0';
    }
    if (act) {
        int end = act->pri.first_missed_appr_index;
        for (i = act->active_leg_index < 0 ? 0 : act->active_leg_index; i < end && i < act->pri.count && n < FPREV_MAX_ITEMS;
             ++i) {
            const A380XFplnLeg *l = &act->pri.el[i];
            if (a380x_fpln_is_disco(l) || !a380x_leg_is_xf(l->type)) continue;
            vals[n] = l->ident;
            map[n++] = i;
        }
    }
    /* With TMPY the dropdown preselects the revised waypoint; a typed fix is shown as an extra value. */
    if (tmpy && rev.valid && !rev.altn && !st->typed[0])
        for (i = 0; i < n; ++i)
            if (map[i] == rev.leg) sel = i;
    if (st->typed[0] && tmpy) {
        vals[n] = st->typed;
        map[n] = -1;
        sel = n++;
    }

    fprev_text_c(ui, 0.0f, R(32), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "DIRECT TO");
    memset(&dd, 0, sizeof(dd));
    dd.values = vals;
    dd.count = n;
    dd.selected = sel;
    dd.free_text = 1;
    dd.digits = 7;
    dd.tmpy = tmpy;
    typed[0] = '\0';
    i = -1;
    if (fp && act && mfd_dropdown(ui, DIR_ID(1), mfd_rect(128.0f, R(10), 175.0f, MFD_DROPDOWN_H), &dd, &i, typed,
                                  sizeof(typed))) {
        if (i >= 0 && i < n && map[i] >= 0) {
            st->typed[0] = '\0';
            dir_do(ctx, fp, map[i], NULL, st->option);
        } else if (typed[0]) {
            A380XNavFix fx[A380X_MFD_DUP_MAX];
            int c = a380x_mfd_fpln_resolve_place(ctx, typed, fx, A380X_MFD_DUP_MAX);
            if (c == 1) {
                snprintf(st->typed, sizeof(st->typed), "%s", fx[0].ident);
                dir_do(ctx, fp, -1, &fx[0], st->option);
            } else if (c > 1) {
                a380x_mfd_fpln_dup_open(ctx->side, FPREV_REQ_DIR, fx, c);
                st->dup_wait = 1;
            }
        }
    } else if (!fp || !act) {
        dd.disabled = 1;
        mfd_dropdown(ui, DIR_ID(1), mfd_rect(128.0f, R(10), 175.0f, MFD_DROPDOWN_H), &dd, &i, typed, sizeof(typed));
    }

    /* UTC / DIST */
    fprev_text_c(ui, 150.0f, R(112), MFD_ANCHOR_RIGHT, 20.0f, MFD_COL_WHITE, "UTC");
    fprev_text_c(ui, 254.0f, R(112), MFD_ANCHOR_RIGHT, 30.0f, vc, "--:--");
    fprev_text_c(ui, 150.0f, R(149), MFD_ANCHOR_RIGHT, 20.0f, MFD_COL_WHITE, "DIST");
    snprintf(t, sizeof(t), "---");
    if (tmp && tmp->active_leg_index >= 0 && tmp->active_leg_index < tmp->pri.count) {
        const A380XFplnLeg *l = &tmp->pri.el[tmp->active_leg_index];
        if ((l->flags & A380X_LEGF_CALC_VALID) && isfinite(l->cum_dist_nm)) snprintf(t, sizeof(t), "%.0f", floor(l->cum_dist_nm));
    }
    fprev_text_c(ui, 254.0f, R(149), MFD_ANCHOR_RIGHT, 30.0f, vc, t);
    fprev_text_c(ui, 260.0f, R(149), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_DARK_BLUE, "NM");

    /* OPTIONS box */
    mfd_draw_bevel(ctx->dl, mfd_rect(384.0f, R(10), 384.0f, 258.0f), 2.0f, MFD_COL_CSS_GREY, MFD_BEVEL_SOLID);
    fprev_text_top(ui, 396.0f, R(17), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "OPTIONS");
    i = mfd_radio_group(ui, DIR_ID(2), 411.0f, R(80), 340.0f, opts, 4, st->option, 0xEu,
                        tmpy ? MFD_COL_YELLOW : MFD_COL_CYAN, 0.0f);
    if (i >= 0) st->option = i;

    /* bottom */
    if (!tmpy) {
        if (mfd_button(ui, DIR_ID(3), mfd_rect(2.0f, FPREV_BOTTOM_Y, 111.0f, MFD_BUTTON_H), "RETURN", 0)) {
            a380x_mfd_fpln_reset_revised(ctx->side);
            mfd_navigate(ctx, "fms/active/f-pln");
        }
    } else {
        MfdButtonDesc bd;
        float h = mfd_button_height(2), y = 948.0f - h;
        mfd_button_desc_init(&bd, "ERASE\nDIR TO*");
        bd.color = MFD_COL_AMBER;
        if (mfd_button_ex(ui, DIR_ID(4), mfd_rect(2.0f, y, 0.0f, h), &bd) == MFD_BUTTON_CLICKED) {
            a380x_mfd_fpln_tmpy_erase(ctx);
            a380x_mfd_fpln_reset_revised(ctx->side);
            mfd_navigate(ctx, "fms/active/f-pln");
        }
        mfd_button_desc_init(&bd, "INSERT\nDIR TO*");
        bd.color = MFD_COL_AMBER;
        if (mfd_button_ex(ui, DIR_ID(5), mfd_rect(766.0f - mfd_button_auto_width("INSERT\nDIR TO*"), y, 0.0f, h), &bd) ==
            MFD_BUTTON_CLICKED) {
            a380x_mfd_fpln_tmpy_insert(ctx);
            a380x_mfd_fpln_reset_revised(ctx->side);
            mfd_navigate(ctx, "fms/active/f-pln");
        }
    }
    if (a380x_mfd_fpln_dup_run(ctx, FPREV_REQ_DIR, &chosen) == 1 && st->dup_wait && fp) {
        snprintf(st->typed, sizeof(st->typed), "%s", chosen.ident);
        dir_do(ctx, fp, -1, &chosen, st->option);
    }
    if (!a380x_mfd_fpln_dup_is_open(ctx->side)) st->dup_wait = 0;
}

/* ======================================================================================== */
/* HOLD (spec 05 section 11)                                                                */
/* ======================================================================================== */

static void hold_page(MfdPageContext *ctx)
{
    MfdFplnHoldState *st = MFD_PAGE_STATE(ctx, MfdFplnHoldState);
    MfdUi *ui = ctx->ui;
    FprevCtx c;
    const A380XFplnLeg *L;
    const A380XFplnHold *h = NULL;
    A380XFplnHold desired, dflt;
    int edited = 0, k, metric = ctx->in ? ctx->in->metric_units : 1;
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue out;
    MfdButtonDesc bd;
    const char *title = "";
    static const char *const turns[2] = {"LEFT", "RIGHT"};
    static const char *const params[2] = {"TIME", "DIST"};
    MfdColor rc;

    fprev_ctx(ctx, &c);
    L = fprev_rev_leg(&c);
    if (L && !a380x_leg_is_hx(L->type)) L = NULL;
    if (L) {
        h = L->hold_modified.valid ? &L->hold_modified : &L->hold_default;
        if (!h->valid) h = NULL;
    }
    if (h) title = h->type == A380X_HOLD_COMPUTED ? "COMPUTED HOLD AT" NBSP
                   : h->type == A380X_HOLD_PILOT  ? "MODIFIED HOLD AT" NBSP
                                                  : "DATABASE HOLD AT" NBSP; /* [PORT] */
    if (!st->param_init && h) {
        st->param = isfinite(h->dist_nm) && !isfinite(h->time_min) ? 1 : 0;
        st->param_init = 1;
    }
    rc = c.tmpy ? MFD_COL_YELLOW : MFD_COL_CYAN;
    if (h) desired = *h;
    else memset(&desired, 0, sizeof(desired));

    fprev_labelled_box(ctx, mfd_rect(0.0f, R(20), 604.0f, 682.0f), title, L ? L->ident : "",
                       c.sec ? MFD_COL_WHITE : MFD_COL_GREEN);
    fprev_text_top(ui, 16.0f, R(86), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "INBOUND CRS");
    mfd_field_desc_init(&fd, MFD_FMT_INBOUND_COURSE);
    fd.flags = (c.tmpy ? MFD_FIELD_TMPY : 0u) | MFD_FIELD_NOT_CLEARABLE | (h ? 0u : MFD_FIELD_DISABLED);
    memset(&fv, 0, sizeof(fv));
    fv.has_value = h && isfinite(h->inbound_crs_mag);
    fv.num = h ? h->inbound_crs_mag : 0.0;
    if (mfd_input_field(ui, HOLD_ID(1), 91.0f, R(124), &fd, &fv, &out) == MFD_FIELD_COMMITTED && h) {
        desired.inbound_crs_mag = (float)out.num;
        edited = 1;
    }
    fprev_text_top(ui, 16.0f, R(211), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "TURN");
    k = mfd_radio_group(ui, HOLD_ID(2), 91.0f, R(249), 200.0f, turns, 2,
                        h ? (h->turn == A380X_TURN_LEFT ? 0 : 1) : -1, h ? 0u : 3u, rc, 0.0f);
    if (k >= 0 && h) {
        desired.turn = k == 0 ? A380X_TURN_LEFT : A380X_TURN_RIGHT;
        edited = 1;
    }
    fprev_text_top(ui, 16.0f, R(372), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "LEG DEFINING PARAMETER");
    k = mfd_radio_group(ui, HOLD_ID(3), 91.0f, R(410), 130.0f, params, 2, h ? st->param : -1, h ? 0u : 3u, rc, 0.0f);
    if (k >= 0) st->param = k;
    if (st->param == 0) {
        mfd_field_desc_init(&fd, MFD_FMT_HOLD_TIME);
        fd.flags = (c.tmpy ? MFD_FIELD_TMPY : 0u) | MFD_FIELD_NOT_CLEARABLE | (h ? 0u : MFD_FIELD_DISABLED);
        memset(&fv, 0, sizeof(fv));
        fv.has_value = h && isfinite(h->time_min);
        fv.num = fv.has_value ? h->time_min : 0.0;
        if (mfd_input_field(ui, HOLD_ID(4), 235.0f, R(410), &fd, &fv, &out) == MFD_FIELD_COMMITTED && h) {
            desired.time_min = (float)out.num;
            desired.dist_nm = NAN;
            edited = 1;
        }
    } else {
        mfd_field_desc_init(&fd, MFD_FMT_HOLD_DIST);
        fd.flags = (c.tmpy ? MFD_FIELD_TMPY : 0u) | MFD_FIELD_NOT_CLEARABLE | (h ? 0u : MFD_FIELD_DISABLED);
        memset(&fv, 0, sizeof(fv));
        fv.has_value = h && isfinite(h->dist_nm);
        fv.num = fv.has_value ? h->dist_nm : 0.0;
        if (mfd_input_field(ui, HOLD_ID(5), 235.0f, R(447), &fd, &fv, &out) == MFD_FIELD_COMMITTED && h) {
            desired.dist_nm = (float)out.num;
            desired.time_min = NAN;
            edited = 1;
        }
    }
    mfd_hrule(ui, 1.0f, 603.0f, R(533), 1.0f, MFD_COL_LIGHT_GREY);
    fprev_text_top(ui, 16.0f, R(584), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "LAST EXIT (FOR EXTRA FUEL 0 AT ALTN)");
    fprev_text_top(ui, 130.5f, R(632), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "AT");
    fprev_text_top(ui, 273.5f, R(632), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "UTC");
    fprev_text_top(ui, 445.0f, R(632), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "EFOB");
    fprev_text_top(ui, 273.5f, R(660), MFD_ANCHOR_CENTER, 25.0f, c.sec ? MFD_COL_GREEN : MFD_COL_MAGENTA, "--:--");
    fprev_text_top(ui, 445.0f, R(660), MFD_ANCHOR_CENTER, 25.0f, c.sec ? MFD_COL_GREEN : MFD_COL_MAGENTA, "---.-");
    fprev_text_top(ui, 445.0f + mfd_text_width("---.-", 25.0f) * 0.5f + 6.0f, R(664), MFD_ANCHOR_LEFT, 20.0f,
                   MFD_COL_DARK_BLUE, metric ? "T" : "KLB");

    mfd_button_desc_init(&bd, "DATABASE");
    bd.flags = MFD_BTN_DISABLED;
    mfd_button_ex(ui, HOLD_ID(6), mfd_rect(609.0f, R(45), 154.0f, 64.0f), &bd);
    mfd_button_desc_init(&bd, "COMPUTED");
    bd.flags = (L && L->hold_modified.valid) ? 0u : MFD_BTN_DISABLED;
    if (mfd_button_ex(ui, HOLD_ID(7), mfd_rect(609.0f, R(119), 154.0f, 64.0f), &bd) == MFD_BUTTON_CLICKED && L)
        a380x_mfd_fpln_result(ctx, a380x_fpln_revert_hold_to_computed(c.fp, c.edit, c.altn, c.rev.leg));

    if (edited && L) { /* [PORT] modify only on user edits; index/plan 0 accepted */
        int r;
        desired.valid = 1;
        desired.type = A380X_HOLD_PILOT;
        if (L->hold_default.valid) dflt = L->hold_default;
        else {
            memset(&dflt, 0, sizeof(dflt));
            dflt.valid = 1;
            dflt.type = A380X_HOLD_DATABASE;
            dflt.dist_nm = 1.0f;
            dflt.time_min = 1.0f;
            dflt.inbound_crs_mag = 0.0f;
            dflt.turn = A380X_TURN_RIGHT;
        }
        r = a380x_fpln_add_or_edit_hold(c.fp, c.edit, c.altn, c.rev.leg, &desired, &desired, &dflt);
        if (r >= 0) {
            a380x_mfd_fpln_result(ctx, A380X_FPLN_OK);
            a380x_mfd_fpln_set_revised(ctx->side, c.rev.plan, c.altn, r);
        } else {
            a380x_mfd_fpln_result(ctx, r);
        }
    }
    fprev_footer_nav(ctx, fprev_footer(ctx, HOLD_ID(10), HOLD_ID(11), c.tmpy));
}

/* ======================================================================================== */
/* VERT REV (spec 05 section 12)                                                            */
/* ======================================================================================== */

static double fprev_ett_s = NAN;
double a380x_mfd_fpln_ett(void) { return fprev_ett_s; }
void a380x_mfd_fpln_set_ett(double utc_s) { fprev_ett_s = utc_s; }

static int vrev_list(const FprevCtx *c, int altn, const char **vals, int *map, int max)
{
    const A380XFplnRoute *r;
    int i, n = 0, start;
    if (!c->plan) return 0;
    r = altn ? &c->plan->alt : &c->plan->pri;
    start = altn ? 0 : (c->plan->active_leg_index < 0 ? 0 : c->plan->active_leg_index);
    for (i = start; i < r->count && n < max; ++i) {
        const A380XFplnLeg *l = &r->el[i];
        if (a380x_fpln_is_disco(l) || !a380x_leg_is_xf(l->type)) continue;
        vals[n] = l->ident;
        map[n++] = i;
    }
    return n;
}

static int vrev_eligible(const FprevCtx *c, int altn, int idx)
{
    const A380XFplnRoute *r = altn ? &c->plan->alt : &c->plan->pri;
    if (idx < 0 || idx >= r->count) return 0;
    if (!a380x_fpln_constraint_revision_allowed(&r->el[idx])) return 0;
    return altn || idx >= c->plan->active_leg_index;
}

/* Type line "CLB/DES" + label + waypoint dropdown, centred at x 384. Returns 1 if the waypoint changed. */
static int vrev_wpt_row(MfdPageContext *ctx, MfdFplnVrevState *st, const FprevCtx *c, float tt, const char *label,
                        A380XFplnCstrType type, MfdId id)
{
    const char *vals[FPREV_MAX_ITEMS];
    int map[FPREV_MAX_ITEMS], n = vrev_list(c, st->wpt_altn, vals, map, FPREV_MAX_ITEMS), sel = -1, i, k = -1;
    const char *ts = type == A380X_CSTR_CLB ? "CLB" : type == A380X_CSTR_DES ? "DES" : "";
    float w = mfd_text_width(ts, 28.0f) + (ts[0] ? 10.0f : 0.0f) + mfd_text_width(label, 24.0f) + 175.0f;
    float x = 384.0f - w * 0.5f, cy = tt + 87.0f;
    MfdDropdownDesc dd;
    char typed[8];
    for (i = 0; i < n; ++i)
        if (map[i] == st->wpt) sel = i;
    if (ts[0]) {
        fprev_text_c(ctx->ui, x, cy, MFD_ANCHOR_LEFT, 28.0f, MFD_COL_GREEN, ts);
        x += mfd_text_width(ts, 28.0f) + 10.0f;
    }
    fprev_text_c(ctx->ui, x, cy, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_WHITE, label);
    x += mfd_text_width(label, 24.0f);
    memset(&dd, 0, sizeof(dd));
    dd.values = vals;
    dd.count = n;
    dd.selected = sel;
    dd.digits = 7;
    dd.tmpy = c->tmpy;
    if (mfd_dropdown(ctx->ui, id, mfd_rect(x, tt + 65.0f, 175.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof(typed)) && k >= 0 &&
        k < n) {
        st->wpt = map[k];
        return 1;
    }
    return 0;
}

static void vrev_delete_button(MfdPageContext *ctx, MfdId id, float x, float y, const char *l2, int enabled, int *clicked)
{
    *clicked = a380x_mfd_fpln_star_button(ctx->ui, id, mfd_rect(x, y, 170.0f, 0.0f), "DELETE", l2, MFD_COL_AMBER,
                                          !enabled);
}

static void vrev_spd_tab(MfdPageContext *ctx, MfdFplnVrevState *st, const FprevCtx *c, float tt)
{
    MfdUi *ui = ctx->ui;
    const A380XFplnRoute *r = st->wpt_altn ? &c->plan->alt : &c->plan->pri;
    const A380XFplnLeg *L = (st->wpt >= 0 && st->wpt < r->count) ? &r->el[st->wpt] : NULL;
    int ok = L && vrev_eligible(c, st->wpt_altn, st->wpt), k, del;
    A380XFplnCstrType type = L ? a380x_fpln_cstr_type_for(L) : A380X_CSTR_UNKNOWN;
    A380XFplnSpdCstr sc = L ? a380x_fpln_eff_spd(L) : (A380XFplnSpdCstr){0, NAN};
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue out;
    static const char *const cd[2] = {"CLB CSTR", "DES CSTR"};
    char msg[48];
    int is_des, des_lim;
    A380XFmsValue lim, lim_alt;
    if (L && !ok) {
        snprintf(msg, sizeof(msg), "SPD CSTR NOT ALLOWED AT %s", L->ident);
        fprev_text_top(ui, 384.0f, tt + 15.0f, MFD_ANCHOR_CENTER, 28.0f, MFD_COL_AMBER, msg);
    }
    if (vrev_wpt_row(ctx, st, c, tt, "SPD CSTR AT" NBSP, type, VREV_ID(20))) st->cstr_type_sel = 0;
    /* constraint line */
    mfd_field_desc_init(&fd, MFD_FMT_SPEED_KT);
    fd.fmt.min = 90.0;
    fd.fmt.max = 340.0;
    fd.flags = (c->tmpy ? MFD_FIELD_TMPY : 0u) | (ok ? 0u : MFD_FIELD_DISABLED);
    memset(&fv, 0, sizeof(fv));
    fv.has_value = ok && sc.desc != 0 && isfinite(sc.speed) && sc.speed > 2.0f;
    fv.num = fv.has_value ? sc.speed : 0.0;
    is_des = type == A380X_CSTR_DES || (type == A380X_CSTR_UNKNOWN && st->cstr_type_sel == 2);
    switch (mfd_input_field(ui, VREV_ID(21), 24.0f, tt + 159.0f, &fd, &fv, &out)) {
    case MFD_FIELD_COMMITTED:
        if (ok && (type != A380X_CSTR_UNKNOWN || st->cstr_type_sel))
            a380x_mfd_fpln_result(ctx, a380x_fpln_set_spd_cstr(c->fp, c->edit, st->wpt_altn, st->wpt, is_des, (float)out.num));
        break;
    case MFD_FIELD_CLEARED:
        if (ok) a380x_mfd_fpln_result(ctx, a380x_fpln_set_spd_cstr(c->fp, c->edit, st->wpt_altn, st->wpt, is_des, 0.0f));
        break;
    default:
        break;
    }
    if (ok && type == A380X_CSTR_UNKNOWN) {
        k = mfd_radio_group(ui, VREV_ID(22), 260.0f, tt + 159.0f, 220.0f, cd, 2, st->cstr_type_sel - 1, 0u,
                            MFD_COL_AMBER, 0.0f);
        if (k >= 0) st->cstr_type_sel = k + 1;
    }
    vrev_delete_button(ctx, VREV_ID(23), 570.0f, tt + 159.0f, "SPD CSTR", ok && sc.desc != 0, &del);
    if (del) a380x_mfd_fpln_result(ctx, a380x_fpln_set_spd_cstr(c->fp, c->edit, st->wpt_altn, st->wpt, is_des, 0.0f));
    mfd_draw_fill_rect(ctx->dl, mfd_rect(14.0f, tt + 302.0f, 740.0f, 2.0f), MFD_COL_LIGHT_GREY);
    /* speed limit (display only: the FMS has no speed-limit entry yet) */
    des_lim = type == A380X_CSTR_DES ||
              (c->lplan <= A380X_PLAN_TEMPORARY && a380x_mfd_fpln_phase(ctx) > A380X_FMS_PHASE_CRUISE &&
               a380x_mfd_fpln_phase(ctx) < A380X_FMS_PHASE_GOAROUND);
    fprev_text_top(ui, 24.0f, tt + 324.0f, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_WHITE, des_lim ? "DES SPD LIMIT" : "CLB SPD LIMIT");
    memset(&lim, 0, sizeof(lim));
    memset(&lim_alt, 0, sizeof(lim_alt));
    if (ctx->fms && c->lplan >= 0 && a380x_fms_plan_exists(ctx->fms, c->lplan)) {
        lim = a380x_fms_get(ctx->fms, c->lplan, des_lim ? A380X_FMS_F_DES_SPD_LIM : A380X_FMS_F_CLB_SPD_LIM);
        lim_alt = a380x_fms_get(ctx->fms, c->lplan, des_lim ? A380X_FMS_F_DES_SPD_LIM_ALT : A380X_FMS_F_CLB_SPD_LIM_ALT);
    }
    mfd_field_desc_init(&fd, MFD_FMT_SPEED_KT);
    fd.flags = MFD_FIELD_DISABLED | (c->tmpy ? MFD_FIELD_TMPY : 0u);
    memset(&fv, 0, sizeof(fv));
    fv.has_value = lim.has;
    fv.is_computed = !lim.entered;
    fv.num = lim.v;
    mfd_input_field(ui, VREV_ID(24), 24.0f, tt + 375.0f, &fd, &fv, &out);
    fprev_text_c(ui, 300.0f, tt + 393.5f, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_WHITE, "AT OR BELOW");
    mfd_field_desc_init(&fd, MFD_FMT_ALT_OR_FL);
    fd.flags = MFD_FIELD_DISABLED | (c->tmpy ? MFD_FIELD_TMPY : 0u);
    memset(&fv, 0, sizeof(fv));
    fv.has_value = lim_alt.has;
    fv.is_computed = !lim_alt.entered;
    fv.num = lim_alt.v;
    mfd_input_field(ui, VREV_ID(25), 400.0f, tt + 375.0f, &fd, &fv, &out);
    vrev_delete_button(ctx, VREV_ID(26), 570.0f, tt + 368.0f, "SPD LIMIT", 0, &del);
}

static void vrev_alt_tab(MfdPageContext *ctx, MfdFplnVrevState *st, const FprevCtx *c, float tt)
{
    MfdUi *ui = ctx->ui;
    const A380XFplnRoute *r = st->wpt_altn ? &c->plan->alt : &c->plan->pri;
    const A380XFplnLeg *L = (st->wpt >= 0 && st->wpt < r->count) ? &r->el[st->wpt] : NULL;
    int ok = L && vrev_eligible(c, st->wpt_altn, st->wpt), k, del, opt, is_des;
    A380XFplnCstrType type = L ? a380x_fpln_cstr_type_for(L) : A380X_CSTR_UNKNOWN;
    A380XFplnAltCstr ac;
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue out;
    static const char *const opts[3] = {"AT", "AT OR ABOVE", "AT OR BELOW"};
    static const char *const cd[2] = {"CLB CSTR", "DES CSTR"};
    char msg[48];
    double ta, tl;
    float lx = 24.0f, cx = 330.0f;
    if (L) ac = a380x_fpln_eff_alt(L);
    else {
        ac.desc = 0;
        ac.alt1_ft = ac.alt2_ft = NAN;
    }
    a380x_mfd_fpln_trans(ctx, c->lplan, &ta, &tl);
    msg[0] = '\0';
    if (L && !ok) snprintf(msg, sizeof(msg), "ALT CSTR NOT ALLOWED AT %s", L->ident);
    else if (L && ((L->flags & A380X_LEGF_TOO_STEEP_AFTER) ||
                   (st->wpt > 0 && (r->el[st->wpt - 1].flags & A380X_LEGF_TOO_STEEP_AFTER))))
        snprintf(msg, sizeof(msg), "TOO STEEP PATH AHEAD");
    if (msg[0]) fprev_text_top(ui, 384.0f, tt + 15.0f, MFD_ANCHOR_CENTER, 28.0f, MFD_COL_AMBER, msg);
    if (vrev_wpt_row(ctx, st, c, tt, "ALT CSTR AT" NBSP, type, VREV_ID(30))) {
        st->cstr_type_sel = 0;
        st->alt_option = -1;
    }
    /* preselection from the effective descriptor */
    opt = st->alt_option;
    if (opt < 0) {
        switch (ac.desc) {
        case '@': case 'I': case 'X': opt = 0; break;
        case '+': case 'J': case 'V': opt = 1; break;
        case '-': case 'Y': opt = 2; break;
        default: opt = -1; break;
        }
    }
    k = mfd_radio_group(ui, VREV_ID(31), lx, tt + 159.0f, 250.0f, opts, 3, ok ? opt : -1, ok ? 0u : 7u,
                        c->tmpy ? MFD_COL_YELLOW : MFD_COL_CYAN, 0.0f);
    if (k >= 0) st->alt_option = opt = k;
    mfd_draw_fill_rect(ctx->dl, mfd_rect(lx + 275.0f, tt + 159.0f, 2.0f, 140.0f), MFD_COL_LIGHT_GREY);
    if (ac.desc == 'B') fprev_text_top(ui, lx, tt + 159.0f + 117.0f + 20.0f, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_WHITE, "WINDOW");
    is_des = type == A380X_CSTR_DES || (type == A380X_CSTR_UNKNOWN && st->cstr_type_sel == 2);
    if (ok && opt >= 0) {
        mfd_field_desc_init(&fd, MFD_FMT_ALT_OR_FL);
        fd.fmt.min = 0.0;
        fd.fmt.max = 43000.0;
        fd.fmt.has_trans = is_des ? isfinite(tl) : isfinite(ta);
        fd.fmt.trans = is_des ? tl / 100.0 : ta;
        fd.fmt.trans_is_fl = is_des;
        fd.flags = c->tmpy ? MFD_FIELD_TMPY : 0u;
        memset(&fv, 0, sizeof(fv));
        fv.has_value = ac.desc != 0 && isfinite(ac.alt1_ft);
        fv.num = fv.has_value ? ac.alt1_ft : 0.0;
        switch (mfd_input_field(ui, VREV_ID(32), cx, tt + 200.0f, &fd, &fv, &out)) {
        case MFD_FIELD_COMMITTED:
            if (type != A380X_CSTR_UNKNOWN || st->cstr_type_sel) {
                A380XFplnAltCstr nc;
                nc.desc = opt == 0 ? '@' : opt == 1 ? '+' : '-';
                nc.alt1_ft = (float)out.num;
                nc.alt2_ft = NAN;
                a380x_mfd_fpln_result(ctx, a380x_fpln_set_alt_cstr(c->fp, c->edit, st->wpt_altn, st->wpt, is_des, &nc));
                st->alt_option = -1;
            }
            break;
        case MFD_FIELD_CLEARED:
            a380x_mfd_fpln_result(ctx, a380x_fpln_set_alt_cstr(c->fp, c->edit, st->wpt_altn, st->wpt, is_des, NULL));
            st->alt_option = -1;
            break;
        default:
            break;
        }
    }
    if (ac.desc == 'B' && isfinite(ac.alt1_ft) && isfinite(ac.alt2_ft)) {
        /* window: alt2 (lower) - alt1, FL when above the transition */
        double tr = is_des ? tl : ta;
        int fl1 = isfinite(tr) && (is_des ? ac.alt1_ft >= tr : ac.alt1_ft > tr);
        int fl2 = isfinite(tr) && (is_des ? ac.alt2_ft >= tr : ac.alt2_ft > tr);
        char w[40];
        float x = cx;
        snprintf(w, sizeof(w), fl2 ? "%03.0f-" : "%.0f-", fl2 ? floor(ac.alt2_ft / 100.0 + 0.5) : (double)ac.alt2_ft);
        snprintf(w + strlen(w), sizeof(w) - strlen(w), fl1 ? "%03.0f" : "%.0f",
                 fl1 ? floor(ac.alt1_ft / 100.0 + 0.5) : (double)ac.alt1_ft);
        if (fl1 && !fl2) {
            fprev_text_top(ui, x, tt + 262.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_DARK_BLUE, "FT");
            x += mfd_text_width("FT", 20.0f) + 6.0f;
        }
        fprev_text_top(ui, x, tt + 258.0f, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, w);
        fprev_text_top(ui, x + mfd_text_width(w, 24.0f) + 6.0f, tt + 262.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_DARK_BLUE,
                       fl1 ? "FL" : "FT");
    }
    vrev_delete_button(ctx, VREV_ID(33), 570.0f, tt + 159.0f, "ALT CSTR", ok && ac.desc != 0, &del);
    if (del) {
        a380x_mfd_fpln_result(ctx, a380x_fpln_set_alt_cstr(c->fp, c->edit, st->wpt_altn, st->wpt, is_des, NULL));
        st->alt_option = -1;
    }
    if (ok && type == A380X_CSTR_UNKNOWN) {
        k = mfd_radio_group(ui, VREV_ID(34), 560.0f, tt + 241.0f, 190.0f, cd, 2, st->cstr_type_sel - 1, 0u,
                            MFD_COL_AMBER, 0.0f);
        if (k >= 0) st->cstr_type_sel = k + 1;
    }
    mfd_draw_fill_rect(ctx->dl, mfd_rect(14.0f, tt + 320.0f, 740.0f, 2.0f), MFD_COL_LIGHT_GREY);
}

static void vrev_rta_tab(MfdPageContext *ctx, MfdFplnVrevState *st, const FprevCtx *c, float tt)
{
    /* RTA panel (FCOM DSC-22-FMS-20-30 VERT REV RTA; not in FBW) */
    MfdUi *ui = ctx->ui;
    const A380XFplnPlan *p = c->plan;
    const A380XFplnPredFeed *feed = a380x_mfd_fpln_feed();
    const char *vals[FPREV_MAX_ITEMS];
    int map[FPREV_MAX_ITEMS], n = 0, i, sel = -1, k, cur = a380x_fpln_rta_leg(p), wl;
    static const char *const types[3] = {"AT", "AT OR BEFORE", "AT OR AFTER"};
    double now = a380x_mfd_fpln_utc(ctx), eta = NAN;
    int preflight = a380x_mfd_fpln_phase(ctx) == A380X_FMS_PHASE_PREFLIGHT;
    MfdDropdownDesc dd;
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue out;
    char typed[8], t[48];
    float x;
    for (i = 0; i < p->pri.count && n < FPREV_MAX_ITEMS; ++i)
        if (a380x_fpln_rta_leg_ok(p, i)) { vals[n] = p->pri.el[i].ident; map[n++] = i; }
    if (st->wpt < 0 || st->tab_init != 1) {
        st->tab_init = 1;
        st->wpt = cur >= 0 ? cur : (c->rev.valid && !c->rev.altn && a380x_fpln_rta_leg_ok(p, c->rev.leg) ? c->rev.leg : -1);
        if (c->rev.valid && !c->rev.altn && c->rev.leg >= 0 && !a380x_fpln_rta_leg_ok(p, c->rev.leg) && c->route) {
            snprintf(t, sizeof t, "RTA NOT ALLOWED AT %s", c->route->el[c->rev.leg].ident);
            fprev_text_c(ui, 384.0f, tt + 25.0f, MFD_ANCHOR_CENTER, 22.0f, MFD_COL_AMBER, t);
        }
    }
    for (i = 0; i < n; ++i) if (map[i] == st->wpt) sel = i;
    wl = sel >= 0 ? map[sel] : -1;
    if (cur >= 0 && wl >= 0 && wl != cur) {
        snprintf(t, sizeof t, "EXISTING RTA AT %s", p->pri.el[cur].ident);
        fprev_text_c(ui, 384.0f, tt + 25.0f, MFD_ANCHOR_CENTER, 22.0f, MFD_COL_AMBER, t);
    }
    fprev_text_c(ui, 60.0f, tt + 80.0f, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_WHITE, "RTA AT");
    memset(&dd, 0, sizeof dd);
    dd.values = vals; dd.count = n; dd.selected = sel; dd.digits = 7; dd.tmpy = c->tmpy;
    k = -1;
    if (mfd_dropdown(ui, VREV_ID(90), mfd_rect(160.0f, tt + 60.0f, 190.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof typed) && k >= 0 && k < n)
        st->wpt = map[k];
    if (wl >= 0 && feed && feed->leg_pred && wl < feed->leg_pred_count && feed->leg_pred[wl].valid) {
        snprintf(t, sizeof t, "%.0f", feed->leg_pred[wl].dist_from_aircraft_nm);
        fprev_label_value(ui, 420.0f, tt + 50.0f, "DIST", t, c->vcol, "NM");
        if (isfinite(now)) eta = fmod(now + feed->leg_pred[wl].seconds_from_present, 86400.0);
    }
    /* UTC (in flight) or the ETT entry (preflight) */
    if (preflight) {
        fprev_text_c(ui, 60.0f, tt + 160.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "ETT");
        mfd_field_desc_init(&fd, MFD_FMT_TIME_HHMMSS);
        memset(&fv, 0, sizeof fv);
        fv.has_value = isfinite(fprev_ett_s); fv.num = fv.has_value ? fprev_ett_s : 0.0;
        switch (mfd_input_field(ui, VREV_ID(40), 130.0f, tt + 140.0f, &fd, &fv, &out)) {
        case MFD_FIELD_COMMITTED: fprev_ett_s = out.num; break;
        case MFD_FIELD_CLEARED: fprev_ett_s = NAN; break;
        default: break;
        }
    } else if (isfinite(now)) {
        snprintf(t, sizeof t, "%02d:%02d:%02d", (int)(now / 3600) % 24, (int)(now / 60) % 60, (int)now % 60);
        fprev_label_value(ui, 60.0f, tt + 130.0f, "UTC", t, c->vcol, NULL);
    }
    if (isfinite(eta)) {
        snprintf(t, sizeof t, "%02d:%02d:%02d", (int)(eta / 3600) % 24, (int)(eta / 60) % 60, (int)eta % 60);
        fprev_label_value(ui, 420.0f, tt + 130.0f, "ETA", t, c->vcol, NULL);
    }
    /* RTA type + time */
    k = mfd_radio_group(ui, VREV_ID(91), 60.0f, tt + 230.0f, 260.0f, types, 3, cur >= 0 && wl == cur ? p->rta.type : st->alt_option,
                        wl < 0 ? 7u : 0u, c->tmpy ? MFD_COL_YELLOW : MFD_COL_CYAN, 0.0f);
    if (k >= 0) {
        st->alt_option = k;
        if (cur >= 0 && wl == cur) {
            A380XFplnRta r = p->rta; r.type = k;
            a380x_mfd_fpln_result(ctx, a380x_fpln_set_rta(c->fp, c->edit, &r));
        }
    }
    mfd_field_desc_init(&fd, MFD_FMT_TIME_HHMMSS);
    fd.flags = (c->tmpy ? MFD_FIELD_TMPY : 0u) | (wl < 0 ? MFD_FIELD_DISABLED : 0u);
    memset(&fv, 0, sizeof fv);
    fv.has_value = (cur >= 0 && wl == cur) || isfinite(eta);
    fv.num = cur >= 0 && wl == cur ? p->rta.utc_s : (isfinite(eta) ? eta : 0.0);
    fv.is_computed = !(cur >= 0 && wl == cur);
    if (mfd_input_field(ui, VREV_ID(92), 400.0f, tt + 270.0f, &fd, &fv, &out) == MFD_FIELD_COMMITTED && wl >= 0) {
        A380XFplnRta r;
        memset(&r, 0, sizeof r);
        r.valid = 1; r.utc_s = out.num;
        r.type = cur >= 0 && wl == cur ? p->rta.type : (st->alt_option >= 0 && st->alt_option <= 2 ? st->alt_option : 0);
        snprintf(r.ident, sizeof r.ident, "%s", p->pri.el[wl].ident);
        a380x_mfd_fpln_result(ctx, a380x_fpln_set_rta(c->fp, c->edit, &r));
    }
    /* RTA SPD and TIME ERROR (the active RTA) */
    if (cur >= 0 && wl == cur && ctx->in && isfinite(ctx->in->rta_mach)) {
        double e = ctx->in->rta_error_s, ae = fabs(e);
        snprintf(t, sizeof t, ".%02.0f", ctx->in->rta_mach * 100.0);
        fprev_label_value(ui, 60.0f, tt + 380.0f, "RTA SPD", t, c->vcol, NULL);
        if (isfinite(e) && ae >= 7.0) {
            x = 420.0f;
            snprintf(t, sizeof t, "%02d:%02d %s", (int)(ae / 60), (int)ae % 60, e > 0 ? "LATE" : "EARLY");
            fprev_label_value(ui, x, tt + 380.0f, "TIME ERROR", t, ctx->in->rta_missed ? MFD_COL_AMBER : c->vcol, NULL);
        }
    }
    vrev_delete_button(ctx, VREV_ID(93), 299.0f, tt + 470.0f, "RTA", cur >= 0, &k);
    if (k && cur >= 0) a380x_mfd_fpln_result(ctx, a380x_fpln_set_rta(c->fp, c->edit, NULL));
}

/* CMS panel (FCOM DSC-22-FMS-20-30 VERT REV CMS; not in FBW) ------------------------------------ */

static int cms_start_list(const A380XFplnPlan *p, const char **vals, int *map, int max)
{
    const A380XFplnRoute *r = &p->pri;
    int i, n = 0;
    for (i = p->active_leg_index < 0 ? 0 : p->active_leg_index; i < r->count && n < max; ++i)
        if (a380x_fpln_cms_leg_ok(r, i) && a380x_fpln_cms_leg_ok(r, i + 1)) { vals[n] = r->el[i].ident; map[n++] = i; }
    return n;
}

static int cms_end_list(const A380XFplnPlan *p, int start, const char **vals, int *map, int max)
{
    const A380XFplnRoute *r = &p->pri;
    int i, n = 0;
    for (i = start + 1; start >= 0 && i < r->count && n < max; ++i) {
        if (!a380x_fpln_cms_leg_ok(r, i)) break;
        vals[n] = r->el[i].ident; map[n++] = i;
    }
    return n;
}

static void vrev_cms_tab(MfdPageContext *ctx, MfdFplnVrevState *st, const FprevCtx *c, float tt)
{
    MfdUi *ui = ctx->ui;
    const A380XFplnPlan *p = c->plan;
    const char *sv[FPREV_MAX_ITEMS], *ev[FPREV_MAX_ITEMS];
    int sm[FPREV_MAX_ITEMS], em[FPREV_MAX_ITEMS], sn, en, i, k, sel, s0 = -1, e0 = -1, del = 0;
    MfdDropdownDesc dd;
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue out;
    char typed[8], msg[48];
    A380XFplnCms want;
    int has = a380x_fpln_cms_range(p, &s0, &e0);
    /* CMS NOT ALLOWED ... (message area) */
    msg[0] = 0;
    if (ctx->in && ctx->in->engine_out) snprintf(msg, sizeof msg, "CMS NOT ALLOWED IN EO");
    else if (c->altn) snprintf(msg, sizeof msg, "CMS NOT ALLOWED IN ALTN F-PLN");
    if (msg[0]) { fprev_text_c(ui, 384.0f, tt + 40.0f, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_AMBER, msg); return; }
    sn = cms_start_list(p, sv, sm, FPREV_MAX_ITEMS);
    if (st->cms_start == -2) {
        st->cms_start = has ? s0 : -1;
        if (!has && c->rev.valid && !c->rev.altn) {
            for (i = 0; i < sn; ++i) if (sm[i] == c->rev.leg) st->cms_start = sm[i];
            if (st->cms_start < 0 && c->route && c->rev.leg >= 0 && c->rev.leg < c->route->count) {
                snprintf(msg, sizeof msg, "CMS NOT ALLOWED AT %s", c->route->el[c->rev.leg].ident);
                fprev_text_c(ui, 384.0f, tt + 40.0f, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_AMBER, msg);
            }
        }
        if (st->cms_start < 0 && sn) st->cms_start = sm[0];
        en = cms_end_list(p, st->cms_start, ev, em, FPREV_MAX_ITEMS);
        st->cms_end = has ? e0 : (en ? em[en - 1] : -1);
    }
    en = cms_end_list(p, st->cms_start, ev, em, FPREV_MAX_ITEMS);
    fprev_text_top(ui, 150.0f, tt + 80.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "START WPT");
    fprev_text_top(ui, 384.0f, tt + 80.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "MACH");
    fprev_text_top(ui, 618.0f, tt + 80.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "END WPT");
    memset(&want, 0, sizeof want);
    want.valid = has;
    if (has) want = p->cms;
    /* START */
    memset(&dd, 0, sizeof dd);
    for (sel = -1, i = 0; i < sn; ++i) if (sm[i] == st->cms_start) sel = i;
    dd.values = sv; dd.count = sn; dd.selected = sel; dd.digits = 7; dd.tmpy = c->tmpy;
    k = -1;
    if (mfd_dropdown(ui, VREV_ID(80), mfd_rect(62.5f, tt + 115.0f, 175.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof typed) &&
        k >= 0 && k < sn && sm[k] != st->cms_start) {
        st->cms_start = sm[k];
        en = cms_end_list(p, st->cms_start, ev, em, FPREV_MAX_ITEMS);
        for (sel = -1, i = 0; i < en; ++i) if (em[i] == st->cms_end) sel = i;
        if (sel < 0) st->cms_end = en ? em[en - 1] : -1;
        if (has) want.valid = 2;   /* re-insert with the new waypoints */
    }
    /* END */
    memset(&dd, 0, sizeof dd);
    for (sel = -1, i = 0; i < en; ++i) if (em[i] == st->cms_end) sel = i;
    dd.values = ev; dd.count = en; dd.selected = sel; dd.digits = 7; dd.tmpy = c->tmpy;
    k = -1;
    if (mfd_dropdown(ui, VREV_ID(81), mfd_rect(530.5f, tt + 115.0f, 175.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof typed) &&
        k >= 0 && k < en && em[k] != st->cms_end) {
        st->cms_end = em[k];
        if (has) want.valid = 2;
    }
    /* MACH (0.30 .. MMO - dMMO) */
    mfd_field_desc_init(&fd, MFD_FMT_SPEED_MACH);
    fd.fmt.min = 0.30;
    fd.fmt.max = 0.86;
    fd.flags = c->tmpy ? MFD_FIELD_TMPY : 0u;
    memset(&fv, 0, sizeof fv);
    fv.has_value = has;
    fv.num = has ? p->cms.mach : 0.0;
    switch (mfd_input_field(ui, VREV_ID(82), 330.0f, tt + 115.0f, &fd, &fv, &out)) {
    case MFD_FIELD_COMMITTED: want.mach = (float)out.num; want.valid = 2; break;
    case MFD_FIELD_CLEARED: del = 1; break;
    default: break;
    }
    if (want.valid == 2 && st->cms_start >= 0 && st->cms_end >= 0) {
        want.valid = 1;
        snprintf(want.start_ident, sizeof want.start_ident, "%s", p->pri.el[st->cms_start].ident);
        snprintf(want.end_ident, sizeof want.end_ident, "%s", p->pri.el[st->cms_end].ident);
        a380x_mfd_fpln_result(ctx, a380x_fpln_set_cms(c->fp, c->edit, &want));
    }
    /* DELETE CMS* */
    vrev_delete_button(ctx, VREV_ID(83), 299.0f, tt + 220.0f, "CMS", has, &k);
    if ((k || del) && has) a380x_mfd_fpln_result(ctx, a380x_fpln_set_cms(c->fp, c->edit, NULL));
}

/* STEP ALTs ---------------------------------------------------------------------------------- */

typedef struct { int leg; float alt; int ignored; float dist; } VrevStep;

static int vrev_steps(const A380XFplnPlan *p, VrevStep *out, int max)
{
    int i, n = 0;
    for (i = 0; i < p->pri.count && n < max; ++i) {
        const A380XFplnLeg *l = &p->pri.el[i];
        if (a380x_fpln_is_disco(l) || !l->cruise_step.valid) continue;
        out[n].leg = i;
        out[n].alt = l->cruise_step.to_alt_ft;
        out[n].ignored = l->cruise_step.ignored;
        out[n].dist = l->pred.valid ? l->pred.dist_from_aircraft_nm : NAN;
        n++;
    }
    return n;
}

/* checkStepInsertionRules over the whole chain with (leg, alt) inserted (replacing `skip_leg`). */
static int vrev_step_ok(const VrevStep *s, int n, int skip_leg, int leg, float alt, double crz_ft)
{
    double prev = crz_ft;
    int i, descended = 0, done = 0;
    for (i = 0; i <= n; ++i) {
        double a;
        if (i < n && s[i].leg == skip_leg) continue;
        if (!done && (i == n || s[i].leg > leg)) {
            a = alt;
            done = 1;
            --i; /* re-visit s[i] after the inserted step */
        } else if (i < n) {
            a = s[i].alt;
        } else {
            break;
        }
        if (fabs(a - prev) < 1000.0) return 0;
        if (a > prev && descended) return 0;
        if (a < prev) descended = 1;
        prev = a;
    }
    return 1;
}

static void vrev_step_add(MfdPageContext *ctx, MfdFplnVrevState *st, const FprevCtx *c, const VrevStep *s, int n,
                          int old_leg, int leg, float alt, double crz_ft, double rec_max_fl)
{
    if (!vrev_step_ok(s, n, old_leg, leg, alt, crz_ft)) {
        st->step_reject_leg = leg;
        return;
    }
    st->step_reject_leg = -1;
    if (old_leg >= 0) a380x_fpln_remove_cruise_step(c->fp, c->edit, old_leg);
    if (a380x_mfd_fpln_result(ctx, a380x_fpln_add_cruise_step(c->fp, c->edit, leg, alt)) && isfinite(rec_max_fl) &&
        alt > rec_max_fl * 100.0 && ctx->msgs)
        mfd_msg_add(ctx->msgs, MFD_MSG_STEP_ABOVE_MAX_FL, NULL, NULL, NULL, NULL, NULL);
}

static void vrev_step_tab(MfdPageContext *ctx, MfdFplnVrevState *st, const FprevCtx *c, MfdRect content, float tt)
{
    MfdUi *ui = ctx->ui;
    const char *msg = NULL;
    int phase = a380x_mfd_fpln_phase(ctx), aoc = c->lplan <= A380X_PLAN_TEMPORARY, i, nsteps, row;
    A380XFmsValue crz;
    double crz_ft, rec_max = NAN, ta, tl;
    VrevStep steps[24];
    const char *vals[FPREV_MAX_ITEMS];
    int map[FPREV_MAX_ITEMS], nv;
    static const float CX[5] = {30.0f, 278.0f, 455.0f, 597.0f, 739.0f};
    char t[48];
    memset(&crz, 0, sizeof(crz));
    if (ctx->fms && c->lplan >= 0 && a380x_fms_plan_exists(ctx->fms, c->lplan)) {
        A380XFmsValue rm = a380x_fms_get(ctx->fms, c->lplan, A380X_FMS_F_REC_MAX_FL);
        crz = a380x_fms_get(ctx->fms, c->lplan, A380X_FMS_F_CRZ_FL);
        if (rm.has) rec_max = rm.v;
    }
    if (ctx->fms && a380x_fms_engine_out(ctx->fms)) msg = "STEP ALTs NOT ALLOWED IN EO";
    else if (aoc && phase == A380X_FMS_PHASE_DESCENT) msg = "STEP ALTs NOT ALLOWED IN DES";
    else if (aoc && phase == A380X_FMS_PHASE_APPROACH) msg = "STEP ALTs NOT ALLOWED IN APPR";
    else if (aoc && phase == A380X_FMS_PHASE_GOAROUND) msg = "STEP ALTs NOT ALLOWED IN GA";
    else if (aoc && phase == A380X_FMS_PHASE_DONE) msg = "STEP ALTs NOT ALLOWED IN DONE";
    else if (!crz.has) msg = "STEP ALTs NOT ALLOWED: NO CRZ FL";
    if (msg) {
        fprev_text_c(ui, 384.0f, content.y + content.h * 0.5f, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_AMBER, msg);
        return;
    }
    crz_ft = crz.v * 100.0;
    a380x_mfd_fpln_trans(ctx, c->lplan, &ta, &tl);
    nsteps = vrev_steps(c->plan, steps, 24);
    nv = vrev_list(c, 0, vals, map, FPREV_MAX_ITEMS);

    /* labelled box with the cruise FL */
    {
        float x = 40.0f;
        mfd_draw_bevel(ctx->dl, mfd_rect(14.0f, tt + 20.0f, 740.0f, 400.0f), 1.0f, MFD_COL_LIGHT_GREY, MFD_BEVEL_SOLID);
        snprintf(t, sizeof(t), "%03.0f", crz.v);
        mfd_draw_fill_rect(ctx->dl, mfd_rect(36.0f, tt + 8.0f, 360.0f, 24.0f), MFD_COL_BLACK);
        fprev_text_c(ui, x, tt + 20.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "STEP ALTs FROM CRZ");
        x += mfd_text_width("STEP ALTs FROM CRZ", 20.0f) + 15.0f;
        fprev_text_c(ui, x, tt + 20.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_DARK_BLUE, "FL");
        x += mfd_text_width("FL", 20.0f) + 4.0f;
        fprev_text_c(ui, x, tt + 20.0f, MFD_ANCHOR_LEFT, 25.0f, c->vcol, t);
    }
    /* header */
    fprev_text_c(ui, CX[0] + 60.0f, tt + 76.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "WPT");
    fprev_text_c(ui, CX[1] + 25.0f, tt + 76.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "ALT");
    fprev_text_c(ui, (CX[2] + CX[3]) * 0.5f, tt + 76.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "DIST");
    fprev_text_c(ui, (CX[3] + CX[4]) * 0.5f, tt + 76.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE,
                 phase == A380X_FMS_PHASE_PREFLIGHT ? "TIME" : "UTC");
    mfd_draw_fill_rect(ctx->dl, mfd_rect(CX[0], tt + 96.0f, CX[4] - CX[0], 1.0f), MFD_COL_GREY);
    mfd_draw_fill_rect(ctx->dl, mfd_rect(CX[2], tt + 36.0f, 1.0f, 360.0f), MFD_COL_GREY);
    if (st->step_start > nsteps) st->step_start = nsteps;
    for (row = 0; row < 5; ++row) {
        int si = st->step_start + row, is_new = si == nsteps, sel = -1, k = -1;
        float y = tt + 96.0f + 60.0f * (float)row;
        MfdDropdownDesc dd;
        MfdFieldDesc fd;
        MfdFieldValue fv;
        MfdValue out;
        char typed[8];
        int wpt_leg;
        if (si > nsteps) break;
        wpt_leg = is_new ? st->step_new_wpt : steps[si].leg;
        for (i = 0; i < nv; ++i)
            if (map[i] == wpt_leg) sel = i;
        memset(&dd, 0, sizeof(dd));
        dd.values = vals;
        dd.count = nv;
        dd.selected = sel;
        dd.digits = 7;
        dd.tmpy = c->tmpy;
        if (mfd_dropdown(ui, VREV_ID(60 + row * 2), mfd_rect(66.5f, y + 8.0f, 175.0f, MFD_DROPDOWN_H), &dd, &k, typed,
                         sizeof(typed)) && k >= 0 && k < nv) {
            if (is_new) st->step_new_wpt = map[k];
            else vrev_step_add(ctx, st, c, steps, nsteps, steps[si].leg, map[k], steps[si].alt, crz_ft, rec_max);
        }
        mfd_field_desc_init(&fd, MFD_FMT_ALT_OR_FL);
        fd.width = 150.0f;
        fd.fmt.min = 0.0;
        fd.fmt.max = 43000.0;
        fd.fmt.has_trans = isfinite(ta);
        fd.fmt.trans = ta;
        fd.flags = c->tmpy ? MFD_FIELD_TMPY : 0u;
        memset(&fv, 0, sizeof(fv));
        fv.has_value = !is_new;
        fv.num = is_new ? 0.0 : steps[si].alt;
        switch (mfd_input_field(ui, VREV_ID(61 + row * 2), 291.5f, y + 11.5f, &fd, &fv, &out)) {
        case MFD_FIELD_COMMITTED:
            if (is_new && st->step_new_wpt >= 0) {
                vrev_step_add(ctx, st, c, steps, nsteps, -1, st->step_new_wpt, (float)out.num, crz_ft, rec_max);
                st->step_new_wpt = -1;
            } else if (!is_new) {
                vrev_step_add(ctx, st, c, steps, nsteps, steps[si].leg, steps[si].leg, (float)out.num, crz_ft, rec_max);
            }
            break;
        case MFD_FIELD_CLEARED:
            if (!is_new) a380x_mfd_fpln_result(ctx, a380x_fpln_remove_cruise_step(c->fp, c->edit, steps[si].leg));
            break;
        default:
            break;
        }
        if (!is_new) {
            const char *m = steps[si].ignored ? "IGNORED"
                            : (isfinite(rec_max) && steps[si].alt > rec_max * 100.0) ? "ABOVE MAX FL" : NULL;
            if (m) {
                fprev_text_c(ui, (CX[2] + CX[4]) * 0.5f, y + 30.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, m);
            } else {
                if (isfinite(steps[si].dist)) snprintf(t, sizeof(t), "%.0f", floor(steps[si].dist + 0.5));
                else snprintf(t, sizeof(t), "---");
                fprev_text_c(ui, CX[3] - 34.0f, y + 30.0f, MFD_ANCHOR_RIGHT, 25.0f, c->vcol, t);
                fprev_text_c(ui, CX[3] - 30.0f, y + 30.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_DARK_BLUE, "NM");
                fprev_text_c(ui, (CX[3] + CX[4]) * 0.5f, y + 30.0f, MFD_ANCHOR_CENTER, 25.0f, c->vcol, "--:--");
            }
        }
    }
    if (st->step_reject_leg >= 0 && st->step_reject_leg < c->plan->pri.count) {
        snprintf(t, sizeof(t), "STEP NOT ALLOWED AT %s", c->plan->pri.el[st->step_reject_leg].ident);
        fprev_text_c(ui, 384.0f, tt + 440.0f, MFD_ANCHOR_CENTER, 28.0f, MFD_COL_AMBER, t);
    }
    if (mfd_icon_button(ui, VREV_ID(50), mfd_rect(324.0f, tt + 465.0f, 50.0f, 50.0f), MFD_ICON_DOUBLE_DOWN,
                        nsteps - st->step_start <= 4))
        st->step_start++;
    if (mfd_icon_button(ui, VREV_ID(51), mfd_rect(394.0f, tt + 465.0f, 50.0f, 50.0f), MFD_ICON_DOUBLE_UP,
                        st->step_start == 0))
        st->step_start--;
    /* OPTIMUM STEP POINT (FCOM DSC-22-FMS-20-30 STEP ALTs panel; not in FBW): for the next step climb, or for
     * the altitude entered here when the plan has no step */
    mfd_draw_bevel(ctx->dl, mfd_rect(14.0f, tt + 545.0f, 740.0f, 90.0f), 1.0f, MFD_COL_LIGHT_GREY, MFD_BEVEL_SOLID);
    mfd_draw_fill_rect(ctx->dl, mfd_rect(36.0f, tt + 533.0f, mfd_text_width("OPTIMUM STEP POINT", 20.0f) + 8.0f, 24.0f),
                       MFD_COL_BLACK);
    fprev_text_c(ui, 40.0f, tt + 545.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "OPTIMUM STEP POINT");
    fprev_text_c(ui, 40.0f, tt + 580.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "TO" NBSP);
    {
        const A380XFmgcInputs *in = a380x_mfd_fpln_fmgc_in();
        const A380XFplnPredFeed *feed = a380x_mfd_fpln_feed();
        double step_alt = 0.0, saving;
        int opt_leg, i2, found = 0;
        for (i2 = 0; i2 < nsteps; ++i2)
            if (!steps[i2].ignored && in && steps[i2].alt > in->cruise_alt_ft + 50.0) { step_alt = steps[i2].alt; break; }
        if (nsteps == 0) {
            MfdFieldDesc fd2;
            MfdFieldValue fv2;
            MfdValue out2;
            mfd_field_desc_init(&fd2, MFD_FMT_FLIGHT_LEVEL);
            memset(&fv2, 0, sizeof fv2);
            fv2.has_value = st->opt_alt_ft > 0.0f; fv2.num = st->opt_alt_ft / 100.0;
            if (mfd_input_field(ui, VREV_ID(52), 40.0f + mfd_text_width("TO" NBSP, 20.0f), tt + 560.0f, &fd2, &fv2, &out2) ==
                MFD_FIELD_COMMITTED) { st->opt_alt_ft = (float)out2.num * 100.0f; st->opt_selected = 0; }
            step_alt = st->opt_alt_ft;
        } else {
            snprintf(t, sizeof(t), "FL%03.0f", step_alt / 100.0);
            fprev_text_c(ui, 40.0f + mfd_text_width("TO" NBSP, 20.0f), tt + 580.0f, MFD_ANCHOR_LEFT, 25.0f, c->vcol,
                         step_alt > 0.0 ? t : "---");
        }
        if (in && feed && feed->leg_pred && step_alt > 0.0 && !c->sec)
            found = a380x_fmgc_optimum_step(c->fp, in, feed->leg_pred, step_alt, &opt_leg, &saving);
        if (st->opt_selected) fprev_text_c(ui, 384.0f, tt + 612.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "OPTIMUM SELECTED");
        else if (!found) fprev_text_c(ui, 384.0f, tt + 612.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "NO OPTIMUM STEP FOUND");
        else {
            const A380XFplnWptPred *lp = &feed->leg_pred[opt_leg];
            double now = a380x_mfd_fpln_utc(ctx), eta = isfinite(now) ? fmod(now + lp->seconds_from_present, 86400.0) : NAN;
            int metric = ctx->in ? ctx->in->metric_units : 1;
            snprintf(t, sizeof(t), "%s %.0f NM", c->plan->pri.el[opt_leg].ident, lp->dist_from_aircraft_nm);
            fprev_text_c(ui, 270.0f, tt + 580.0f, MFD_ANCHOR_LEFT, 22.0f, c->vcol, t);
            if (isfinite(eta)) { snprintf(t, sizeof(t), "%02d:%02d", (int)(eta / 3600), (int)fmod(eta / 60, 60)); fprev_text_c(ui, 500.0f, tt + 580.0f, MFD_ANCHOR_LEFT, 22.0f, c->vcol, t); }
            snprintf(t, sizeof(t), "FUEL %+.1f %s", -(metric ? saving / 1000.0 : saving / MFD_KG_PER_LB / 1000.0), metric ? "T" : "KLB");
            fprev_text_c(ui, 40.0f, tt + 612.0f, MFD_ANCHOR_LEFT, 22.0f, c->vcol, t);
            if (a380x_mfd_fpln_star_button(ui, VREV_ID(53), mfd_rect(590.0f, tt + 590.0f, 150.0f, 0.0f), "SELECT", NULL,
                                           MFD_COL_AMBER, 0) &&
                a380x_mfd_fpln_result(ctx, a380x_fpln_add_cruise_step(c->fp, c->edit, opt_leg, (float)step_alt)))
                st->opt_selected = 1;
        }
    }
}

static void vrev_page(MfdPageContext *ctx)
{
    MfdFplnVrevState *st = MFD_PAGE_STATE(ctx, MfdFplnVrevState);
    static const char *const titles[5] = {"RTA", "SPD", "CMS", "ALT", "STEP ALTs"};
    MfdTabsDesc td;
    MfdRect content, clip;
    FprevCtx c;
    int k;
    float tt;

    fprev_ctx(ctx, &c);
    if (ctx->entered) {
        const char *x = ctx->uri->extra;
        st->tab = !strcmp(x, "rta") ? 0 : !strcmp(x, "spd") ? 1 : !strcmp(x, "cms") ? 2 : !strcmp(x, "step-alts") ? 4 : 3;
        st->wpt_altn = (st->tab == 1 || st->tab == 3) && c.rev.valid ? c.rev.altn : 0;
        st->wpt = (st->tab == 1 || st->tab == 3) && c.rev.valid ? c.rev.leg : -1;
        st->alt_option = -1;
        st->step_new_wpt = -1;
        st->step_reject_leg = -1;
        st->cms_start = st->cms_end = -2;   /* defaults taken by the CMS panel */
        st->tab_init = 0;
    }
    if (c.plan) {
        /* selection no longer available -> first entry, reset the unsaved states */
        const char *vals[FPREV_MAX_ITEMS];
        int map[FPREV_MAX_ITEMS], n = vrev_list(&c, st->wpt_altn, vals, map, FPREV_MAX_ITEMS), i, found = 0;
        for (i = 0; i < n; ++i)
            if (map[i] == st->wpt) found = 1;
        if (!found) {
            st->wpt = n > 0 ? map[0] : -1;
            st->cstr_type_sel = 0;
            st->alt_option = -1;
        }
    }
    mfd_tabs_desc_init(&td);
    td.content_h = FPREV_BOTTOM_Y - 8.0f - (R(15) + 2.0f + 36.0f);
    k = mfd_top_tabs(ctx->ui, VREV_ID(1), mfd_rect(0.0f, R(15), 768.0f, FPREV_BOTTOM_Y - 4.0f - R(15)), titles, 5,
                     st->tab, &td, &content, &clip);
    if (k >= 0 && k != st->tab) {
        st->tab = k;
        st->alt_option = -1;
        st->cstr_type_sel = 0;
    }
    tt = content.y;
    mfd_draw_clip_push(ctx->dl, clip);
    if (!c.plan) {
        /* nothing to revise */
    } else if (st->tab == 0) {
        vrev_rta_tab(ctx, st, &c, tt);
    } else if (st->tab == 1) {
        vrev_spd_tab(ctx, st, &c, tt);
    } else if (st->tab == 2) {
        vrev_cms_tab(ctx, st, &c, tt);
    } else if (st->tab == 3) {
        vrev_alt_tab(ctx, st, &c, tt);
    } else {
        vrev_step_tab(ctx, st, &c, content, tt);
    }
    mfd_draw_clip_pop(ctx->dl);
    fprev_footer_nav(ctx, fprev_footer(ctx, VREV_ID(10), VREV_ID(11), c.tmpy));
}

/* ======================================================================================== */
/* FIX INFO (spec 05 section 13)                                                            */
/* ======================================================================================== */

static void fix_set(MfdPageContext *ctx, A380XFlightPlans *fp, int tab, const A380XNavFix *f)
{
    A380XFplnFixInfo fi;
    memset(&fi, 0, sizeof(fi));
    fi.valid = 1;
    fi.fix = *f;
    a380x_mfd_fpln_result(ctx, a380x_fpln_set_fix_info(fp, tab + 1, &fi));
}

static void fix_page(MfdPageContext *ctx)
{
    MfdFplnFixState *st = MFD_PAGE_STATE(ctx, MfdFplnFixState);
    MfdUi *ui = ctx->ui;
    static const char *const titles[4] = {"FIX 1", "FIX 2", "FIX 3", "FIX 4"};
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    const A380XFplnPlan *act = fp ? a380x_fpln_plan(fp, A380X_PLAN_ACTIVE) : NULL;
    const A380XFplnFixInfo *fi;
    int tmpy = fp && a380x_fpln_has_tmpy(fp), k, i;
    MfdColor vc = tmpy ? MFD_COL_YELLOW : MFD_COL_GREEN;
    MfdTabsDesc td;
    MfdRect content, clip;
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue out;
    MfdFieldResult fr;
    A380XNavFix chosen;
    float x, y0 = R(167);
    static const float RH[4] = {88.0f, 184.0f, 112.0f, 184.0f};

    mfd_tabs_desc_init(&td);
    td.content_h = FPREV_BOTTOM_Y - 6.0f - (R(14) + 2.0f + 36.0f); /* 720 in FBW; re-based on the 812 px body */
    k = mfd_top_tabs(ui, FIX_ID(1), mfd_rect(0.0f, R(14), 768.0f, FPREV_BOTTOM_Y - 4.0f - R(14)), titles, 4, st->tab, &td,
                     &content, &clip);
    if (k >= 0) st->tab = k;
    fi = act ? &act->fix_info[st->tab] : NULL;
    if (fi && !fi->valid) fi = NULL;
    mfd_draw_clip_push(ctx->dl, clip);

    fprev_text_top(ui, 52.0f, R(86), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "REF IDENT");
    x = 52.0f + mfd_text_width("REF IDENT", 20.0f) + 19.0f;
    mfd_field_desc_init(&fd, MFD_FMT_TXT_FIX);
    fd.flags = (tmpy ? MFD_FIELD_TMPY : 0u) | (act ? 0u : MFD_FIELD_DISABLED);
    memset(&fv, 0, sizeof(fv));
    fv.has_value = fi != NULL;
    fv.text = fi ? fi->fix.ident : NULL;
    fr = mfd_input_field(ui, FIX_ID(2), x, R(78), &fd, &fv, &out);
    if (fr == MFD_FIELD_CLEARED && act) {
        a380x_fpln_set_fix_info(fp, st->tab + 1, NULL);
    } else if (fr == MFD_FIELD_COMMITTED && act && out.str[0]) {
        A380XNavFix fx[A380X_MFD_DUP_MAX];
        int n = a380x_mfd_fpln_resolve_place(ctx, out.str, fx, A380X_MFD_DUP_MAX);
        if (n == 1) fix_set(ctx, fp, st->tab, &fx[0]);
        else if (n > 1) {
            a380x_mfd_fpln_dup_open(ctx->side, FPREV_REQ_FIX, fx, n);
            st->dup_wait = 1;
        }
    }

    /* table */
    {
        float y = y0;
        for (i = 0; i < 4; ++i) {
            if (i > 0) mfd_draw_fill_rect(ctx->dl, mfd_rect(14.0f, y - 1.0f, 725.0f, 2.0f), MFD_COL_DARK_GREY);
            y += RH[i];
        }
        mfd_draw_fill_rect(ctx->dl, mfd_rect(172.0f, y0, 2.0f, y - y0), MFD_COL_DARK_GREY);
    }
    fprev_text_c(ui, 456.5f, y0 + 26.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "F-PLN INTERCEPT");
    fprev_text_c(ui, 254.0f, y0 + 62.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "UTC");
    fprev_text_c(ui, 384.0f, y0 + 62.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "DIST");
    fprev_text_c(ui, 505.0f, y0 + 62.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "ALT");
    /* radials */
    {
        float ry = y0 + RH[0];
        fprev_text_top(ui, 37.0f, ry + 14.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "RADIAL");
        for (i = 0; i < 2; ++i) {
            float fy = ry + 50.0f + 70.0f * (float)i;
            int dis = !fi || (i == 1 && fi->radial_count < 1);
            mfd_field_desc_init(&fd, MFD_FMT_RADIAL);
            fd.width = 106.0f;
            fd.flags = (tmpy ? MFD_FIELD_TMPY : 0u) | (dis ? MFD_FIELD_DISABLED : 0u);
            memset(&fv, 0, sizeof(fv));
            fv.has_value = fi && fi->radial_count > i;
            fv.num = fv.has_value ? fi->radial_mag[i] : 0.0;
            fr = mfd_input_field(ui, FIX_ID(10 + i), 37.0f, fy, &fd, &fv, &out);
            if (fi && fr != MFD_FIELD_NONE) {
                A380XFplnFixInfo n = *fi;
                if (fr == MFD_FIELD_COMMITTED) {
                    int slot = i < n.radial_count ? i : n.radial_count;
                    double var = a380x_nav_magvar(fp->nav, fi->fix.lat, fi->fix.lon);
                    n.radial_mag[slot] = (float)out.num;
                    n.radial_true[slot] = (float)fmod(out.num + var + 360.0, 360.0);
                    if (slot >= n.radial_count) n.radial_count = slot + 1;
                } else if (i < n.radial_count) {
                    if (i == 0 && n.radial_count == 2) {
                        n.radial_mag[0] = n.radial_mag[1];
                        n.radial_true[0] = n.radial_true[1];
                    }
                    n.radial_count--;
                }
                a380x_mfd_fpln_result(ctx, a380x_fpln_set_fix_info(fp, st->tab + 1, &n));
            }
            /* prediction line (never computed [FBW-NA]) */
            fprev_text_c(ui, 254.0f, fy + 18.5f, MFD_ANCHOR_CENTER, 30.0f, vc, "--:--");
            fprev_text_c(ui, 384.0f, fy + 18.5f, MFD_ANCHOR_CENTER, 30.0f, vc, "----");
            fprev_text_c(ui, 505.0f, fy + 18.5f, MFD_ANCHOR_CENTER, 30.0f, vc, "---");
        }
    }
    /* radius */
    {
        float ry = y0 + RH[0] + RH[1];
        fprev_text_top(ui, 37.0f, ry + 14.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "RADIUS");
        mfd_field_desc_init(&fd, MFD_FMT_RADIUS);
        fd.flags = (tmpy ? MFD_FIELD_TMPY : 0u) | (fi ? 0u : MFD_FIELD_DISABLED);
        memset(&fv, 0, sizeof(fv));
        fv.has_value = fi && fi->radius_valid;
        fv.num = fv.has_value ? fi->radius_nm : 0.0;
        fr = mfd_input_field(ui, FIX_ID(12), 37.0f, ry + 50.0f, &fd, &fv, &out);
        if (fi && fr != MFD_FIELD_NONE) {
            A380XFplnFixInfo n = *fi;
            n.radius_valid = fr == MFD_FIELD_COMMITTED;
            n.radius_nm = (float)out.num;
            a380x_mfd_fpln_result(ctx, a380x_fpln_set_fix_info(fp, st->tab + 1, &n));
        }
    }
    mfd_button(ui, FIX_ID(13), mfd_rect(37.0f, y0 + RH[0] + RH[1] + RH[2] + 20.0f, 123.0f, MFD_BUTTON_H), "ABEAM",
               MFD_BTN_DISABLED);
    mfd_draw_clip_pop(ctx->dl);

    /* FlightPlanFooter */
    fprev_footer_nav(ctx, fprev_footer(ctx, FIX_ID(20), FIX_ID(21), tmpy));
    if (a380x_mfd_fpln_dup_run(ctx, FPREV_REQ_FIX, &chosen) == 1 && st->dup_wait && act) fix_set(ctx, fp, st->tab, &chosen);
    if (!a380x_mfd_fpln_dup_is_open(ctx->side)) st->dup_wait = 0;
}

/* ======================================================================================== */
/* OFFSET (FCOM DSC-22-FMS-20-30 OFFSET page, FMS-10-40-50 OFFSET revision; not in FBW)      */
/* ======================================================================================== */

/* "15", "L15", "15L" (0..50 nm). Returns 1 and the distance / side (-1 none, 0 L, 1 R). */
static int ofs_parse_dist(const char *in, float *dist, int *side)
{
    char b[8];
    size_t n = strlen(in), i;
    int sd = -1;
    if (n == 0 || n >= sizeof b) return 0;
    memcpy(b, in, n + 1);
    if (b[0] == 'L' || b[0] == 'R') { sd = b[0] == 'R'; memmove(b, b + 1, n--); }
    else if (b[n - 1] == 'L' || b[n - 1] == 'R') { sd = b[n - 1] == 'R'; b[--n] = 0; }
    if (n == 0 || n > 2) return 0;
    for (i = 0; i < n; ++i) if (b[i] < '0' || b[i] > '9') return 0;
    *dist = (float)atoi(b);
    *side = sd;
    return 1;
}

/* Start list: P.POS then the waypoints from the TO waypoint up to the destination that can start
 * an offset (the next leg must be a valid offset leg). End list: the waypoints after the start up
 * to the first one that cannot be part of an offset. */
static int ofs_start_list(const A380XFplnPlan *p, const char **vals, int *map, int max)
{
    const A380XFplnRoute *r = &p->pri;
    int i, n = 0, a = p->active_leg_index < 0 ? 0 : p->active_leg_index;
    vals[n] = "P.POS"; map[n++] = -1;
    for (i = a; i < r->count && n < max; ++i)
        if (a380x_fpln_offset_leg_ok(r, i) && a380x_fpln_offset_leg_ok(r, i + 1)) { vals[n] = r->el[i].ident; map[n++] = i; }
    return n;
}

static int ofs_end_list(const A380XFplnPlan *p, int start, const char **vals, int *map, int max)
{
    const A380XFplnRoute *r = &p->pri;
    int i, n = 0;
    for (i = start + 1; i < r->count && n < max; ++i) {
        if (!a380x_fpln_offset_leg_ok(r, i)) break;
        vals[n] = r->el[i].ident; map[n++] = i;
    }
    return n;
}

static void offset_page(MfdPageContext *ctx)
{
    MfdFplnOffsetState *st = MFD_PAGE_STATE(ctx, MfdFplnOffsetState);
    MfdUi *ui = ctx->ui;
    FprevCtx c;
    const A380XFplnPlan *p;
    const A380XFplnOffset *cur;
    const char *svals[FPREV_MAX_ITEMS], *evals[FPREV_MAX_ITEMS];
    int smap[FPREV_MAX_ITEMS], emap[FPREV_MAX_ITEMS], sn, en, i, k, sel, from, flying = 0, s0 = -1, e0 = -1;
    int changed = 0;
    float dist = 0.0f;
    MfdDropdownDesc dd;
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue out;
    char typed[8], dtxt[8];
    static const char *const sides[2] = {"LEFT", "RIGHT"};
    MfdColor rc;

    fprev_ctx(ctx, &c);
    p = c.plan;
    rc = c.tmpy ? MFD_COL_YELLOW : MFD_COL_CYAN;
    if (!p) { fprev_footer_nav(ctx, fprev_footer(ctx, OFS_ID(20), OFS_ID(21), c.tmpy)); return; }
    cur = &p->offset;
    from = a380x_fpln_from_leg_index(p);
    if (cur->valid && a380x_fpln_offset_range(p, &s0, &e0)) {
        dist = cur->dist_nm;
        flying = p->active_leg_index > s0 && s0 == from;
    }
    if (ctx->entered || !st->init) {
        /* defaults: the offset in the plan, else the revised waypoint (P.POS for the FROM waypoint,
         * the next valid waypoint for a hold fix) and the last valid waypoint before the destination */
        memset(st, 0, sizeof *st);
        st->init = 1;
        st->angle_deg = A380X_FPLN_OFFSET_DEFAULT_ANGLE;
        st->start_leg = -1;
        if (s0 >= 0) {
            st->start_leg = flying ? -1 : s0;
            st->end_leg = e0;
            st->right = cur->right;
            st->angle_deg = cur->intercept_deg;
        } else {
            int rv = c.rev.valid && !c.altn ? c.rev.leg : from;
            if (rv > from) {
                for (i = rv; i < p->pri.count && !(a380x_fpln_offset_leg_ok(&p->pri, i) && a380x_fpln_offset_leg_ok(&p->pri, i + 1)); ++i) {}
                if (i < p->pri.count) st->start_leg = i;
            }
            en = ofs_end_list(p, st->start_leg < 0 ? from : st->start_leg, evals, emap, FPREV_MAX_ITEMS);
            st->end_leg = en ? emap[en - 1] : -1;
        }
    }
    sn = ofs_start_list(p, svals, smap, FPREV_MAX_ITEMS);
    en = ofs_end_list(p, st->start_leg < 0 ? from : st->start_leg, evals, emap, FPREV_MAX_ITEMS);

    fprev_labelled_box(ctx, mfd_rect(0.0f, R(20), 766.0f, 520.0f), "OFFSET", NULL, MFD_COL_WHITE);
    /* START WPT */
    fprev_text_top(ui, 40.0f, R(60), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "START WPT");
    memset(&dd, 0, sizeof dd);
    for (sel = -1, i = 0; i < sn; ++i) if (smap[i] == st->start_leg) sel = i;
    dd.values = svals; dd.count = sn; dd.selected = sel; dd.digits = 7; dd.tmpy = c.tmpy;
    dd.disabled = flying;   /* flying the offset: the start is P.POS */
    k = -1;
    if (mfd_dropdown(ui, OFS_ID(1), mfd_rect(40.0f, R(95), 190.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof typed) &&
        k >= 0 && k < sn && smap[k] != st->start_leg) {
        st->start_leg = smap[k];
        en = ofs_end_list(p, st->start_leg < 0 ? from : st->start_leg, evals, emap, FPREV_MAX_ITEMS);
        for (sel = -1, i = 0; i < en; ++i) if (emap[i] == st->end_leg) sel = i;
        if (sel < 0) st->end_leg = en ? emap[en - 1] : -1;
        changed = 1;
    }
    /* END WPT */
    fprev_text_top(ui, 420.0f, R(60), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "END WPT");
    memset(&dd, 0, sizeof dd);
    for (sel = -1, i = 0; i < en; ++i) if (emap[i] == st->end_leg) sel = i;
    dd.values = evals; dd.count = en; dd.selected = sel; dd.digits = 7; dd.tmpy = c.tmpy;
    k = -1;
    if (mfd_dropdown(ui, OFS_ID(2), mfd_rect(420.0f, R(95), 190.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof typed) &&
        k >= 0 && k < en && emap[k] != st->end_leg) {
        st->end_leg = emap[k];
        changed = 1;
    }
    mfd_hrule(ui, 1.0f, 765.0f, R(200), 1.0f, MFD_COL_LIGHT_GREY);
    /* OFFSET DIST + side */
    fprev_text_top(ui, 40.0f, R(240), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "OFFSET DIST");
    mfd_field_desc_init(&fd, MFD_FMT_TXT_DROPDOWN);
    fd.fmt.max_digits = 3;
    fd.fmt.placeholder = "--";
    fd.width = 110.0f;
    fd.flags = c.tmpy ? MFD_FIELD_TMPY : 0u;
    memset(&fv, 0, sizeof fv);
    snprintf(dtxt, sizeof dtxt, "%.0f", dist);
    fv.has_value = dist > 0.0f;
    fv.text = fv.has_value ? dtxt : NULL;
    switch (mfd_input_field(ui, OFS_ID(3), 40.0f, R(275), &fd, &fv, &out)) {
    case MFD_FIELD_COMMITTED: {
        float d; int sd;
        if (!ofs_parse_dist(out.str, &d, &sd)) {
            MfdFmsError e; mfd_err_set_format(&e, "NN OR ANN OR NNA", "NM"); mfd_ui_error(ui, &e, 1);
        } else if (d > A380X_FPLN_OFFSET_MAX_NM) {
            MfdFmsError e; mfd_err_set_range(&e, "0", "50", "NM"); mfd_ui_error(ui, &e, 1);
        } else {
            dist = d;
            if (sd >= 0) st->right = sd;
            changed = 1;
        }
        break;
    }
    case MFD_FIELD_CLEARED: dist = 0.0f; changed = 1; break;
    default: break;
    }
    fprev_text_top(ui, 158.0f, R(283), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_DARK_BLUE, "NM");
    k = mfd_radio_group(ui, OFS_ID(4), 40.0f, R(345), 160.0f, sides, 2, st->right ? 1 : 0, 0u, rc, 0.0f);
    if (k >= 0 && k != st->right) { st->right = k; changed = 1; }
    /* INTERCEPT ANGLE (10..50 deg) */
    fprev_text_top(ui, 420.0f, R(240), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "INTERCEPT ANGLE");
    mfd_field_desc_init(&fd, MFD_FMT_INBOUND_COURSE);
    fd.fmt.min = 10.0;
    fd.fmt.max = 50.0;
    fd.flags = (c.tmpy ? MFD_FIELD_TMPY : 0u) | MFD_FIELD_NOT_CLEARABLE;
    memset(&fv, 0, sizeof fv);
    fv.has_value = 1;
    fv.num = st->angle_deg;
    if (mfd_input_field(ui, OFS_ID(5), 420.0f, R(275), &fd, &fv, &out) == MFD_FIELD_COMMITTED) {
        st->angle_deg = (float)out.num;
        changed = 1;
    }

    /* an entry inserts / changes the offset in the TMPY (0 or a cleared distance deletes it) */
    if (changed && (dist > 0.0f || cur->valid)) {
        A380XFplnOffset o;
        memset(&o, 0, sizeof o);
        o.valid = dist > 0.0f && st->end_leg >= 0;
        if (st->start_leg >= 0) snprintf(o.start_ident, sizeof o.start_ident, "%s", p->pri.el[st->start_leg].ident);
        if (st->end_leg >= 0) snprintf(o.end_ident, sizeof o.end_ident, "%s", p->pri.el[st->end_leg].ident);
        o.dist_nm = dist;
        o.right = st->right;
        o.intercept_deg = st->angle_deg;
        a380x_mfd_fpln_result(ctx, a380x_fpln_set_offset(c.fp, c.edit, o.valid ? &o : NULL));
    }
    /* CANCEL OFFSET* (deletes the offset in the TMPY, back to the F-PLN) */
    if (a380x_mfd_fpln_star_button(ui, OFS_ID(6), mfd_rect(284.0f, 832.0f, 200.0f, 0.0f), "CANCEL",
                                   "OFFSET", MFD_COL_AMBER, !cur->valid)) {
        if (a380x_mfd_fpln_result(ctx, a380x_fpln_set_offset(c.fp, c.edit, NULL))) {
            char uri[MFD_URI_LEN];
            fprev_uri(ctx, "f-pln", uri, sizeof uri);
            mfd_navigate(ctx, uri);
            return;
        }
    }
    fprev_footer_nav(ctx, fprev_footer(ctx, OFS_ID(20), OFS_ID(21), c.tmpy));
}

/* ======================================================================================== */
/* LL XING - TIME MKR (FCOM DSC-22-FMS-20-30; not in FBW)                                     */
/* ======================================================================================== */

/* "45N", "N45", "010W", "W010" (lat 0..90 / long 0..180); the letter selects LAT / LONG. */
static int llx_parse_coord(const char *in, int *lon, double *deg)
{
    char b[8], h = 0;
    size_t n = strlen(in), i;
    if (n < 2 || n >= sizeof b) return 0;
    memcpy(b, in, n + 1);
    if (strchr("NSEW", b[0])) { h = b[0]; memmove(b, b + 1, n--); }
    else if (strchr("NSEW", b[n - 1])) { h = b[n - 1]; b[--n] = 0; }
    if (!h || n == 0 || n > 3) return 0;
    for (i = 0; i < n; ++i) if (b[i] < '0' || b[i] > '9') return 0;
    *lon = h == 'E' || h == 'W';
    *deg = atof(b) * (h == 'S' || h == 'W' ? -1.0 : 1.0);
    return *lon ? fabs(*deg) <= 180.0 : fabs(*deg) <= 90.0;
}

static void llx_ident(int lon, double v, char *out, size_t n)
{
    long d = lround(fabs(v));
    if (lon) snprintf(out, n, "%c%03ld", v < 0 ? 'W' : 'E', d % 1000);
    else snprintf(out, n, "%c%02ld", v < 0 ? 'S' : 'N', d % 100);
}

/* start list: from the FROM waypoint up to the last en-route waypoint (excluded) */
static int llx_start_list(const A380XFplnPlan *p, const char **vals, int *map, int max, int *last_out)
{
    const A380XFplnRoute *r = &p->pri;
    int i, n = 0, last = -1, from = a380x_fpln_from_leg_index(p);
    for (i = 0; i < r->count; ++i)
        if (!a380x_fpln_is_disco(&r->el[i]) && a380x_fpln_segment_class(r->el[i].segment) == A380X_SEGCLASS_ENROUTE &&
            (r->destination_leg_index < 0 || i < r->destination_leg_index))
            last = i;
    for (i = from < 0 ? 0 : from; i < last && n < max; ++i)
        if (!a380x_fpln_is_disco(&r->el[i]) && isfinite(r->el[i].term_lat)) { vals[n] = r->el[i].ident; map[n++] = i; }
    if (last_out) *last_out = last;
    return n;
}

static void llx_check(MfdPageContext *ctx, MfdId id, float x, float y, int on)
{
    MfdRect r = mfd_rect(x, y, 32.0f, 32.0f);
    mfd_draw_bevel(ctx->dl, r, 2.0f, MFD_COL_LIGHT_GREY, MFD_BEVEL_SOLID);
    if (on) {
        mfd_draw_line(ctx->dl, x + 7.0f, y + 16.0f, x + 14.0f, y + 24.0f, 3.0f, MFD_COL_CYAN);
        mfd_draw_line(ctx->dl, x + 14.0f, y + 24.0f, x + 26.0f, y + 8.0f, 3.0f, MFD_COL_CYAN);
    }
    mfd_ui_hit(ctx->ui, id, MFD_PART_MAIN, r);
    if (mfd_ui_is_hovered(ctx->ui, id)) mfd_draw_bevel(ctx->dl, r, 2.0f, MFD_COL_CYAN, MFD_BEVEL_SOLID);
}

static void llx_page(MfdPageContext *ctx)
{
    MfdFplnLlState *st = MFD_PAGE_STATE(ctx, MfdFplnLlState);
    MfdUi *ui = ctx->ui;
    FprevCtx c;
    const A380XFplnPlan *p;
    const char *sv[FPREV_MAX_ITEMS];
    int sm[FPREV_MAX_ITEMS], sn, i, k, sel, last = -1;
    MfdDropdownDesc dd;
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue out;
    char typed[8], otxt[8];
    static const char *const kinds[2] = {"LAT", "LONG"};
    MfdColor rc;
    double now = a380x_mfd_fpln_utc(ctx);

    fprev_ctx(ctx, &c);
    p = c.plan;
    rc = c.tmpy ? MFD_COL_YELLOW : MFD_COL_CYAN;
    if (!p) { fprev_footer_nav(ctx, fprev_footer(ctx, LLX_ID(40), LLX_ID(41), c.tmpy)); return; }
    sn = llx_start_list(p, sv, sm, FPREV_MAX_ITEMS, &last);
    if (ctx->entered || !st->init || (st->start_leg >= 0 && st->start_leg >= p->pri.count)) {
        /* defaults: first waypoint of the list, LAT, origin = rounded latitude of the next waypoint, 1 deg, 1 */
        memset(st, 0, sizeof *st);
        st->init = 1;
        st->start_leg = sn ? sm[0] : -1;
        st->inc_deg = 1.0;
        st->number = 1;
        if (st->start_leg >= 0) {
            const A380XFplnLeg *nx = st->start_leg + 1 < p->pri.count ? &p->pri.el[st->start_leg + 1] : NULL;
            const A380XFplnLeg *ref = nx && isfinite(nx->term_lat) ? nx : &p->pri.el[st->start_leg];
            st->origin_deg = round(ref->term_lat);
        }
    }
    fprev_labelled_box(ctx, mfd_rect(0.0f, R(20), 766.0f, 340.0f), "LAT/LONG XING", NULL, MFD_COL_WHITE);
    fprev_text_top(ui, 30.0f, R(55), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "START WPT");
    memset(&dd, 0, sizeof dd);
    for (sel = -1, i = 0; i < sn; ++i) if (sm[i] == st->start_leg) sel = i;
    dd.values = sv; dd.count = sn; dd.selected = sel; dd.digits = 7; dd.tmpy = c.tmpy;
    k = -1;
    if (mfd_dropdown(ui, LLX_ID(1), mfd_rect(30.0f, R(85), 190.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof typed) &&
        k >= 0 && k < sn)
        st->start_leg = sm[k];
    k = mfd_radio_group(ui, LLX_ID(2), 270.0f, R(55), 130.0f, kinds, 2, st->lon, 0u, rc, 0.0f);
    if (k >= 0 && k != st->lon) {
        st->lon = k;
        if (st->start_leg >= 0) st->origin_deg = round(k ? p->pri.el[st->start_leg].term_lon : p->pri.el[st->start_leg].term_lat);
    }
    /* origin latitude / longitude */
    mfd_field_desc_init(&fd, MFD_FMT_TXT_DROPDOWN);
    fd.fmt.max_digits = 4;
    fd.fmt.placeholder = "----";
    fd.width = 120.0f;
    fd.flags = MFD_FIELD_NOT_CLEARABLE | (c.tmpy ? MFD_FIELD_TMPY : 0u);
    llx_ident(st->lon, st->origin_deg, otxt, sizeof otxt);
    memset(&fv, 0, sizeof fv);
    fv.has_value = 1;
    fv.text = otxt;
    if (mfd_input_field(ui, LLX_ID(3), 430.0f, R(60), &fd, &fv, &out) == MFD_FIELD_COMMITTED) {
        int lon; double deg;
        if (!llx_parse_coord(out.str, &lon, &deg)) {
            MfdFmsError e; mfd_err_set_format(&e, "NNA OR ANN", ""); mfd_ui_error(ui, &e, 1);
        } else { st->lon = lon; st->origin_deg = deg; }
    }
    fprev_text_top(ui, 30.0f, R(170), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "INCREMENT");
    mfd_field_desc_init(&fd, MFD_FMT_INBOUND_COURSE);
    fd.fmt.min = 1.0; fd.fmt.max = 20.0;
    fd.flags = MFD_FIELD_NOT_CLEARABLE | (c.tmpy ? MFD_FIELD_TMPY : 0u);
    memset(&fv, 0, sizeof fv);
    fv.has_value = 1; fv.num = st->inc_deg;
    if (mfd_input_field(ui, LLX_ID(4), 30.0f, R(200), &fd, &fv, &out) == MFD_FIELD_COMMITTED) st->inc_deg = out.num;
    fprev_text_top(ui, 270.0f, R(170), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "NUMBER");
    mfd_field_desc_init(&fd, MFD_FMT_PAX_NBR);
    fd.flags = MFD_FIELD_NOT_CLEARABLE | (c.tmpy ? MFD_FIELD_TMPY : 0u);
    memset(&fv, 0, sizeof fv);
    fv.has_value = 1; fv.num = st->number;
    if (mfd_input_field(ui, LLX_ID(5), 270.0f, R(200), &fd, &fv, &out) == MFD_FIELD_COMMITTED) {
        if (out.num < 1 || out.num > 99) { MfdFmsError e; mfd_err_set_range(&e, "1", "99", ""); mfd_ui_error(ui, &e, 1); }
        else st->number = (int)out.num;
    }
    /* INSERT AS WPT*: the crossings go into the TMPY, on the path (last first: indices stay valid) */
    if (a380x_mfd_fpln_star_button(ui, LLX_ID(6), mfd_rect(520.0f, R(270), 230.0f, 0.0f), "INSERT", "AS WPT", MFD_COL_AMBER,
                                   st->start_leg < 0)) {
        int leg[99], n;
        double la[99], lo[99];
        n = a380x_fpln_ll_crossings(p, st->start_leg, st->lon, st->origin_deg, st->inc_deg, st->number, leg, la, lo, 99);
        if (n <= 0) a380x_mfd_fpln_result(ctx, A380X_FPLN_E_NO_INTERSECTION);
        for (i = n - 1; i >= 0; --i) {
            A380XNavFix f;
            char id[A380X_NAV_IDENT_LEN];
            int j = i;
            /* points on the same leg go in together, in flight order */
            while (j > 0 && leg[j - 1] == leg[i]) --j;
            {
                A380XNavFix pts[99];
                int q;
                for (q = j; q <= i; ++q) {
                    llx_ident(st->lon, st->lon ? lo[q] : la[q], id, sizeof id);
                    a380x_nav_make_latlon(la[q], lo[q], id, &f);
                    pts[q - j] = f;
                }
                if (!a380x_mfd_fpln_result(ctx, a380x_fpln_insert_on_path(c.fp, c.edit, leg[i], pts, i - j + 1))) break;
            }
            i = j;
        }
    }
    /* TIME MKR (active plan only): UTC / remaining time / aural */
    if (!c.sec) {
        A380XFlightPlans *fp = c.fp;
        fprev_labelled_box(ctx, mfd_rect(0.0f, R(395), 766.0f, 330.0f), "TIME MKR", NULL, MFD_COL_WHITE);
        fprev_text_top(ui, 130.0f, R(425), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "UTC");
        fprev_text_top(ui, 384.0f, R(425), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "REMAINING TIME");
        fprev_text_top(ui, 640.0f, R(425), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "AURAL ALERT");
        for (i = 0; i < 4; ++i) {
            float y = R(460) + 62.0f * (float)i;
            double t = fp->time_marker_utc[i];
            int has = isfinite(t);
            MfdFieldResult fr;
            mfd_field_desc_init(&fd, MFD_FMT_TIME_HHMMSS);
            memset(&fv, 0, sizeof fv);
            fv.has_value = has; fv.num = has ? t : 0.0;
            fr = mfd_input_field(ui, LLX_ID(10 + i * 3), 45.0f, y, &fd, &fv, &out);
            if (fr == MFD_FIELD_COMMITTED) fp->time_marker_utc[i] = out.num;
            else if (fr == MFD_FIELD_CLEARED) fp->time_marker_utc[i] = NAN;
            mfd_field_desc_init(&fd, MFD_FMT_TIME_HHMMSS);
            memset(&fv, 0, sizeof fv);
            fv.has_value = has && isfinite(now);
            fv.num = fv.has_value ? fmax(0.0, fmod(t - now + 86400.0, 86400.0)) : 0.0;
            fv.is_computed = 1;
            fr = mfd_input_field(ui, LLX_ID(11 + i * 3), 299.0f, y, &fd, &fv, &out);
            if (fr == MFD_FIELD_COMMITTED && isfinite(now)) fp->time_marker_utc[i] = fmod(now + out.num, 86400.0);
            else if (fr == MFD_FIELD_CLEARED) fp->time_marker_utc[i] = NAN;
            llx_check(ctx, LLX_ID(12 + i * 3), 624.0f, y + 2.0f, fp->time_marker_aural[i]);
            if (mfd_ui_was_clicked(ui, LLX_ID(12 + i * 3))) fp->time_marker_aural[i] = !fp->time_marker_aural[i];
        }
    }
    fprev_footer_nav(ctx, fprev_footer(ctx, LLX_ID(40), LLX_ID(41), c.tmpy));
}

/* ======================================================================================== */
/* WIND (FCOM DSC-22-FMS-20-30 WIND page, FMS-10-40-60 wind revision). FBW has the data model  */
/* (fmgc flightplanning wind entries) and the links to the page, but no page: layout is ours.   */
/* ======================================================================================== */

enum { WND_HISTORY, WND_CLB, WND_CRZ, WND_DES };
enum { WND_ALT = 1, WND_DIR = 2, WND_SPD = 4 };   /* changed parts of a row; a deleted part is NAN */
#define WND_MAX_ALT_FT 43000.0f                   /* as the FMS CRZ FL field */

typedef struct {
    float ground_ft;         /* up to 400 ft above it an entry is GND (stored as 0) */
    float trans_ft;          /* shown as FL from here on */
    int   fl_only;           /* cruise levels: no GND */
    int   alt_on, wind_on;   /* open for entry */
    int   need;              /* amber boxes for a missing direction / speed */
    int   propagated;        /* entered at another waypoint: small characters, not deleted here (FCOM) */
} WndRow;

/* "GND"; 1..3 digits / FLnnn = flight level; else feet. 1 = ok, 0 = format error, -1 = out of range. */
static int wnd_parse_alt(const char *in, const WndRow *o, float *ft)
{
    size_t n, i;
    int fl = in[0] == 'F' && in[1] == 'L';
    if (!strcmp(in, "GND")) { *ft = 0.0f; return !o->fl_only; }
    if (fl) in += 2;
    n = strlen(in);
    if (n == 0 || n > (fl ? 3u : 5u)) return 0;
    for (i = 0; i < n; ++i) if (in[i] < '0' || in[i] > '9') return 0;
    *ft = (float)atof(in) * (fl || n <= 3 ? 100.0f : 1.0f);
    if (*ft > WND_MAX_ALT_FT || (o->fl_only && *ft < 1000.0f)) return -1;
    if (!o->fl_only && *ft <= o->ground_ft + A380X_FPLN_WIND_GND_FT) *ft = 0.0f;
    return 1;
}

static void wnd_fmt_alt(float ft, const WndRow *o, char *out, size_t n)
{
    if (!o->fl_only && ft <= o->ground_ft + A380X_FPLN_WIND_GND_FT) snprintf(out, n, "GND");
    else if (o->fl_only || ft >= o->trans_ft) snprintf(out, n, "FL%03.0f", ft / 100.0f);
    else snprintf(out, n, "%.0f", ft);
}

/* One [ALT][DIR][SPD] row, ids id .. id + 2: returns the parts the crew changed (e updated). A field that is
 * left as it was (clicked and left, ENT on the old value) changes nothing. */
static int wnd_row(MfdPageContext *ctx, MfdId id, float y, const WndRow *o, A380XFplnWindEntry *e)
{
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue out;
    MfdFieldResult fr;
    char at[12];
    int changed = 0, k, has = e->valid;
    float ft;
    mfd_field_desc_init(&fd, MFD_FMT_TXT_DROPDOWN);
    fd.fmt.max_digits = 5;
    fd.fmt.placeholder = "-----";
    fd.width = 130.0f;
    fd.flags = o->alt_on ? 0u : MFD_FIELD_DISABLED;
    memset(&fv, 0, sizeof fv);
    fv.has_value = has;
    if (has) { wnd_fmt_alt(e->alt_ft, o, at, sizeof at); fv.text = at; }
    fr = mfd_input_field(ctx->ui, id, 120.0f, y, &fd, &fv, &out);
    if (fr == MFD_FIELD_COMMITTED) {
        k = wnd_parse_alt(out.str, o, &ft);
        if (k > 0) {
            if (!has || fabsf(e->alt_ft - ft) >= 50.0f) {
                if (!has) e->dir_true = e->spd_kt = NAN;
                e->valid = 1; e->alt_ft = ft; changed |= WND_ALT;
            }
        } else {
            MfdFmsError er;
            if (k < 0) mfd_err_set_range(&er, o->fl_only ? "FL010" : "GND", "FL430", "");
            else mfd_err_set_format(&er, o->fl_only ? "XXX OR FLXXX" : "XXXXX OR FLXXX OR GND", "");
            mfd_ui_error(ctx->ui, &er, 1);
        }
    } else if (fr == MFD_FIELD_CLEARED && has) {
        memset(e, 0, sizeof *e);
        e->dir_true = e->spd_kt = NAN;
        changed |= WND_ALT;
    }
    for (k = 0; k < 2; ++k) {   /* direction (true), speed */
        float *v = k ? &e->spd_kt : &e->dir_true;
        mfd_field_desc_init(&fd, k ? MFD_FMT_WIND_SPEED : MFD_FMT_WIND_DIR);
        fd.flags = (o->wind_on && has ? 0u : MFD_FIELD_DISABLED) | (o->need ? MFD_FIELD_MANDATORY : 0u) |
                   (o->propagated ? MFD_FIELD_NOT_CLEARABLE : 0u);
        memset(&fv, 0, sizeof fv);
        fv.has_value = has && isfinite(*v);
        fv.num = fv.has_value ? (k ? round(*v) : fmod(round(*v), 360.0)) : 0.0;
        fv.is_computed = o->propagated;
        fr = mfd_input_field(ctx->ui, id + 1u + (MfdId)k, k ? 470.0f : 320.0f, y, &fd, &fv, &out);
        if ((fr == MFD_FIELD_COMMITTED && (!fv.has_value || out.num != fv.num)) || (fr == MFD_FIELD_CLEARED && fv.has_value)) {
            *v = fr == MFD_FIELD_COMMITTED ? (float)out.num : NAN;
            changed |= k ? WND_SPD : WND_DIR;
        }
    }
    return changed;
}

/* An entry is still being validated (0.5 s after ENT or a click outside the field): a tab / waypoint change and
 * INSERT WIND wait for it, or the entry would be lost or land in another row. */
static int wnd_entry_pending(const MfdUi *ui)
{
    int i;
    for (i = 0; i < MFD_UI_VALIDATING; ++i) if (ui->val[i].id) return 1;
    return ui->blur_pending && ui->focus_id;
}

/* fms/<plan>/wind[/clb | /crz | /des | /history]: from a revision the tab and the waypoint, else the tab of the
 * flight phase. */
static void wnd_enter(const MfdPageContext *ctx, MfdWindState *st, const A380XFlightPlans *fp, int plan)
{
    const char *x = ctx->uri->extra;
    A380XMfdFplnRevised rev = a380x_mfd_fpln_revised(ctx->side);
    int phase = a380x_mfd_fpln_phase(ctx);
    memset(st, 0, sizeof *st);
    st->crz_leg = !strcmp(x, "crz") && rev.valid && !rev.altn && rev.plan == plan ? rev.leg : -1;
    if (st->crz_leg >= 0 && plan == A380X_PLAN_ACTIVE && fp && a380x_fpln_has_tmpy(fp)) {   /* a waypoint of the TMPY: the same one in ACTIVE */
        const A380XFplnRoute *t = &fp->plan[A380X_PLAN_TEMPORARY].pri, *a = &fp->plan[A380X_PLAN_ACTIVE].pri;
        const char *id = st->crz_leg < t->count ? t->el[st->crz_leg].ident : "";
        for (st->crz_leg = a->count - 1; st->crz_leg >= 0 && strcmp(a->el[st->crz_leg].ident, id); --st->crz_leg) {}
    }
    st->tab = !strcmp(x, "history") ? WND_HISTORY : !strcmp(x, "clb") ? WND_CLB : !strcmp(x, "crz") ? WND_CRZ
            : !strcmp(x, "des") ? WND_DES : plan != A380X_PLAN_ACTIVE || phase < A380X_FMS_PHASE_CLIMB ? WND_CLB
            : phase < A380X_FMS_PHASE_DESCENT ? WND_CRZ : WND_DES;
}

static void wnd_header(MfdUi *ui, float y, const char *alt)
{
    fprev_text_top(ui, 185.0f, y, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, alt);
    fprev_text_top(ui, 445.0f, y, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "T.WIND");
}

/* HISTORY: the descent winds of the previous flight; INSERT HISTORY WIND -> climb winds. */
static void wnd_history(MfdPageContext *ctx, MfdWindState *st, A380XFlightPlans *fp, float tt, int en)
{
    MfdUi *ui = ctx->ui;
    WndRow o;
    int i, any = 0;
    double ta, tl;
    memset(&o, 0, sizeof o);
    a380x_mfd_fpln_trans(ctx, A380X_PLAN_ACTIVE, &ta, &tl);
    o.trans_ft = isfinite(ta) && ta > 0.0 ? (float)ta : 18000.0f;
    o.ground_ft = -A380X_FPLN_WIND_GND_FT;
    fprev_text_top(ui, 150.0f, tt + 60.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "ALT");
    fprev_text_top(ui, 420.0f, tt + 60.0f, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "T.WIND");
    for (i = 0; i < 4; ++i) {
        const A380XFplnWindEntry *h = fp ? &fp->history_wind[i] : NULL;
        static const char *const at[4] = {"CRZ FL", "FL250", "FL150", "FL050"};
        char a[12], v[24];
        float y = tt + 110.0f + 55.0f * (float)i;
        if (h && h->valid) {
            any = 1;
            wnd_fmt_alt(h->alt_ft, &o, a, sizeof a);
            snprintf(v, sizeof v, "%03.0f\xC2\xB0/%03.0f KT", fmod(round(h->dir_true), 360.0), h->spd_kt);
        } else {
            snprintf(a, sizeof a, "%s", at[i]);
            snprintf(v, sizeof v, "---\xC2\xB0/--- KT");
        }
        fprev_text_c(ui, 150.0f, y, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, a);
        fprev_text_c(ui, 420.0f, y, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, v);
    }
    if (a380x_mfd_fpln_star_button(ui, WND_ID(5), mfd_rect(470.0f, tt + 360.0f, 280.0f, 0.0f), "INSERT", "HISTORY WIND",
                                   MFD_COL_AMBER, !en || !any)) {
        a380x_fpln_insert_history_wind(fp);
        st->tab = WND_CLB;
    }
}

/* CLB / DES: 5 altitudes; DES also the alternate's trip wind at its cruise FL (FL220 below 200 NM, else FL310). */
static void wnd_profile_tab(MfdPageContext *ctx, A380XFlightPlans *fp, const A380XFplnPlan *p, const A380XFplnWinds *w,
                            int plan, int clb, float tt, int en)
{
    int phase = a380x_mfd_fpln_phase(ctx), i, k, c;
    double ta, tl, tr;
    WndRow o;
    memset(&o, 0, sizeof o);
    a380x_mfd_fpln_trans(ctx, plan, &ta, &tl);
    tr = clb ? ta : tl;
    o.trans_ft = isfinite(tr) && tr > 0.0 ? (float)tr : 18000.0f;
    o.ground_ft = a380x_fpln_wind_ground_ft(p, !clb);
    /* the climb winds until the take-off, the descent winds until the descent; a SEC F-PLN is not flown */
    o.alt_on = o.wind_on = en && (plan != A380X_PLAN_ACTIVE || (clb ? phase == A380X_FMS_PHASE_PREFLIGHT : phase < A380X_FMS_PHASE_DESCENT));
    wnd_header(ctx->ui, tt + 60.0f, clb ? "CLB WIND" : "DES WIND");
    for (i = 0; i < A380X_FPLN_WIND_LEVELS; ++i) {
        const A380XFplnWindEntry *rows = clb ? w->clb : w->des;
        A380XFplnWindEntry e = rows[i];
        o.need = e.valid;
        c = wnd_row(ctx, WND_ID((clb ? 10 : 25) + i * 3), tt + 100.0f + 55.0f * (float)i, &o, &e);
        if (!c) continue;
        if ((c & WND_ALT) && e.valid) {   /* one wind per altitude */
            for (k = 0; k < A380X_FPLN_WIND_LEVELS && (k == i || !rows[k].valid || fabsf(rows[k].alt_ft - e.alt_ft) >= 50.0f); ++k) {}
            if (k < A380X_FPLN_WIND_LEVELS) { a380x_mfd_fpln_result(ctx, A380X_FPLN_E_NOT_ALLOWED); continue; }
        }
        a380x_fpln_wind_draft_begin(fp, plan);
        if (clb) fp->wind_draft.w.clb[i] = e;
        else fp->wind_draft.w.des[i] = e;
    }
    if (!clb) {
        A380XFplnWindEntry a;
        int n = p ? p->alt.count : 0;
        memset(&a, 0, sizeof a);
        a.valid = p && p->alt.dest_icao[0];
        a.alt_ft = n > 1 && isfinite(p->alt.el[n - 1].cum_dist_nm) && p->alt.el[n - 1].cum_dist_nm >= 200.0f ? 31000.0f : 22000.0f;
        a.dir_true = w->altn_valid ? w->altn_dir_true : NAN;
        a.spd_kt = w->altn_valid ? w->altn_spd_kt : NAN;
        o.alt_on = 0;
        o.wind_on = en;
        o.need = w->altn_valid;   /* not mandatory: boxes only for the missing half */
        fprev_text_top(ctx->ui, 30.0f, tt + 400.0f, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "ALTN");
        if (wnd_row(ctx, WND_ID(40), tt + 430.0f, &o, &a)) {
            a380x_fpln_wind_draft_begin(fp, plan);
            fp->wind_draft.w.altn_valid = isfinite(a.dir_true) || isfinite(a.spd_kt);
            fp->wind_draft.w.altn_dir_true = a.dir_true;
            fp->wind_draft.w.altn_spd_kt = a.spd_kt;
        }
    }
}

/* CRZ: the cruise waypoints from the active leg on; 4 levels + SAT, each shown propagated along the route. */
static void wnd_crz_tab(MfdPageContext *ctx, MfdWindState *st, A380XFlightPlans *fp, const A380XFplnPlan *p,
                        const A380XFplnWinds *w, int plan, int draft, float tt, int en)
{
    MfdUi *ui = ctx->ui;
    const char *vals[A380X_FPLN_MAX_ELEMENTS];
    int map[A380X_FPLN_MAX_ELEMENTS], n = 0, sel = -1, leg, i, k = -1;
    MfdDropdownDesc dd;
    char typed[8];
    WndRow o;
    for (i = p && p->active_leg_index > 0 ? p->active_leg_index : 0; p && i < p->pri.count; ++i)
        if (a380x_fpln_cms_leg_ok(&p->pri, i)) { vals[n] = p->pri.el[i].ident; map[n++] = i; }
    for (i = 0; i < n; ++i) if (map[i] == st->crz_leg) sel = i;
    if (sel < 0 && n) { sel = 0; st->crz_leg = map[0]; }
    leg = sel >= 0 ? map[sel] : -1;
    fprev_text_c(ui, 120.0f, tt + 100.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "CRZ WIND AT");
    memset(&dd, 0, sizeof dd);
    dd.values = vals; dd.count = n; dd.selected = sel; dd.digits = 7; dd.disabled = n == 0;
    if (mfd_dropdown(ui, WND_ID(50), mfd_rect(290.0f, tt + 80.0f, 190.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof typed) && k >= 0 && k < n)
        st->want_leg = map[k] + 1;
    if (mfd_icon_button(ui, WND_ID(51), mfd_rect(500.0f, tt + 75.0f, 50.0f, 50.0f), MFD_ICON_SINGLE_DOWN, sel < 0 || sel + 1 >= n))
        st->want_leg = map[sel + 1] + 1;
    if (mfd_icon_button(ui, WND_ID(52), mfd_rect(560.0f, tt + 75.0f, 50.0f, 50.0f), MFD_ICON_SINGLE_UP, sel <= 0))
        st->want_leg = map[sel - 1] + 1;
    if (leg < 0) {
        fprev_text_c(ui, 384.0f, tt + 200.0f, MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, "NO CRUISE WAYPOINT");
        return;
    }
    wnd_header(ui, tt + 133.0f, "CRZ FL");
    memset(&o, 0, sizeof o);
    o.fl_only = 1;
    o.wind_on = en;
    for (i = 0; i < A380X_FPLN_WIND_CRZ_LEVELS; ++i) {
        A380XFplnWindEntry e;
        float d = NAN, s = NAN;
        int here = 0, has, c, j;
        memset(&e, 0, sizeof e);
        has = draft ? a380x_fpln_draft_crz_wind(fp, leg, i, &d, &s, &here) : a380x_fpln_crz_wind(p, leg, i, &d, &s, &here);
        e.valid = w->crz_level_valid[i]; e.alt_ft = w->crz_level_ft[i]; e.dir_true = d; e.spd_kt = s;
        /* the level is changed at the waypoint it was entered at, or at the first one left */
        o.alt_on = en && (!e.valid || sel == 0 || !strcmp(w->crz_level_owner[i], p->pri.el[leg].ident));
        o.need = e.valid;
        o.propagated = has && !here;
        c = wnd_row(ctx, WND_ID(60 + i * 3), tt + 160.0f + 55.0f * (float)i, &o, &e);
        if (!c) continue;
        if ((c & WND_ALT) && e.valid) {
            for (j = 0; j < A380X_FPLN_WIND_CRZ_LEVELS && (j == i || !w->crz_level_valid[j] || fabsf(w->crz_level_ft[j] - e.alt_ft) >= 50.0f); ++j) {}
            if (j < A380X_FPLN_WIND_CRZ_LEVELS) { a380x_mfd_fpln_result(ctx, A380X_FPLN_E_NOT_ALLOWED); continue; }
        }
        a380x_fpln_wind_draft_begin(fp, plan);
        if (c & WND_ALT) a380x_fpln_draft_set_crz_level(fp, leg, i, e.valid ? e.alt_ft : NAN);
        else if (((c & WND_DIR) && !isfinite(e.dir_true)) || ((c & WND_SPD) && !isfinite(e.spd_kt)))
            a380x_fpln_draft_set_crz_wind(fp, leg, i, NAN, NAN);   /* deleted here: the propagated wind is back */
        else a380x_fpln_draft_set_crz_wind(fp, leg, i, e.dir_true, e.spd_kt);
    }
    {   /* SAT at one level */
        MfdFieldDesc fd;
        MfdFieldValue fv;
        MfdValue out;
        MfdFieldResult fr;
        int here = 0;
        float sat = draft ? a380x_fpln_draft_crz_sat(fp, leg, &here) : a380x_fpln_crz_sat(p, leg, &here);
        fprev_text_c(ui, 30.0f, tt + 420.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "SAT");
        mfd_field_desc_init(&fd, MFD_FMT_FLIGHT_LEVEL);
        fd.flags = en ? 0u : MFD_FIELD_DISABLED;
        memset(&fv, 0, sizeof fv);
        fv.has_value = w->sat_level_valid; fv.num = round(w->sat_level_ft / 100.0);
        fr = mfd_input_field(ui, WND_ID(80), 120.0f, tt + 400.0f, &fd, &fv, &out);
        if ((fr == MFD_FIELD_COMMITTED && (!fv.has_value || out.num != fv.num)) || (fr == MFD_FIELD_CLEARED && fv.has_value)) {
            a380x_fpln_wind_draft_begin(fp, plan);
            a380x_fpln_draft_set_sat_level(fp, fr == MFD_FIELD_COMMITTED ? (float)out.num * 100.0f : NAN);
        }
        mfd_field_desc_init(&fd, MFD_FMT_CRZ_TEMP);
        fd.flags = (en && w->sat_level_valid ? 0u : MFD_FIELD_DISABLED) | (w->sat_level_valid ? MFD_FIELD_MANDATORY : 0u) |
                   (isfinite(sat) && !here ? MFD_FIELD_NOT_CLEARABLE : 0u);
        memset(&fv, 0, sizeof fv);
        fv.has_value = isfinite(sat); fv.num = isfinite(sat) ? round(sat) : 0.0; fv.is_computed = isfinite(sat) && !here;
        fr = mfd_input_field(ui, WND_ID(81), 320.0f, tt + 400.0f, &fd, &fv, &out);
        if ((fr == MFD_FIELD_COMMITTED && (!fv.has_value || out.num != fv.num)) || (fr == MFD_FIELD_CLEARED && fv.has_value)) {
            a380x_fpln_wind_draft_begin(fp, plan);
            a380x_fpln_draft_set_crz_sat(fp, leg, fr == MFD_FIELD_COMMITTED ? (float)out.num : NAN);
        }
    }
}

static void wind_page(MfdPageContext *ctx)
{
    static const char *const titles[4] = {"HISTORY", "CLB", "CRZ", "DES"};
    static const A380XFplnWinds none;
    MfdWindState *st = MFD_PAGE_STATE(ctx, MfdWindState);
    MfdUi *ui = ctx->ui;
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    int plan = ctx->plan >= A380X_PLAN_SEC1 ? ctx->plan : A380X_PLAN_ACTIVE, k, draft, other, tmpy, en;
    const A380XFplnPlan *p = fp ? a380x_fpln_plan(fp, plan) : NULL;
    const A380XFplnWinds *w;
    MfdTabsDesc td;
    MfdRect content, clip;
    float tt;

    if (ctx->entered) wnd_enter(ctx, st, fp, plan);
    if (!wnd_entry_pending(ui)) {
        if (st->want_tab) st->tab = st->want_tab - 1;
        if (st->want_leg) st->crz_leg = st->want_leg - 1;
        st->want_tab = st->want_leg = 0;
    }
    if (p) a380x_fpln_wind_draft_sync(fp);
    tmpy = plan == A380X_PLAN_ACTIVE && fp && a380x_fpln_has_tmpy(fp);
    draft = p && fp->wind_draft.active && fp->wind_draft.plan == plan;
    other = p && fp->wind_draft.active && !draft;   /* one draft: INSERT or CANCEL it on the page of its plan first */
    en = p && !tmpy && !other;
    w = draft ? &fp->wind_draft.w : p ? &p->winds : &none;

    mfd_tabs_desc_init(&td);
    td.content_h = 620.0f;
    k = mfd_top_tabs(ui, WND_ID(1), mfd_rect(0.0f, R(15), 768.0f, 660.0f), titles, 4, st->tab, &td, &content, &clip);
    if (k >= 0) st->want_tab = k + 1;
    tt = content.y;
    mfd_draw_clip_push(ctx->dl, clip);
    if (tmpy || other) {
        char t[64];
        if (tmpy) snprintf(t, sizeof t, "WIND ENTRY NOT ALLOWED: TMPY F-PLN EXISTING");
        else if (fp->wind_draft.plan == A380X_PLAN_ACTIVE) snprintf(t, sizeof t, "WIND ENTRY NOT ALLOWED: DRAFT WIND IN ACTIVE");
        else snprintf(t, sizeof t, "WIND ENTRY NOT ALLOWED: DRAFT WIND IN SEC %d", fp->wind_draft.plan - A380X_PLAN_SEC1 + 1);
        fprev_text_c(ui, 384.0f, tt + 30.0f, MFD_ANCHOR_CENTER, 22.0f, MFD_COL_AMBER, t);
    }
    if (draft) fprev_text_c(ui, 680.0f, tt + 30.0f, MFD_ANCHOR_CENTER, 22.0f, MFD_COL_CYAN, "DRAFT WIND");
    if (st->tab == WND_HISTORY)
        wnd_history(ctx, st, fp, tt, en && !draft && plan == A380X_PLAN_ACTIVE && a380x_mfd_fpln_phase(ctx) == A380X_FMS_PHASE_PREFLIGHT);
    else if (st->tab == WND_CRZ) wnd_crz_tab(ctx, st, fp, p, w, plan, draft, tt, en);
    else wnd_profile_tab(ctx, fp, p, w, plan, st->tab == WND_CLB, tt, en);
    mfd_draw_clip_pop(ctx->dl);

    /* CANCEL WIND / INSERT WIND (a draft exists), CPNY WIND REQUEST */
    if (draft) {
        if (a380x_mfd_fpln_star_button(ui, WND_ID(92), mfd_rect(20.0f, R(690), 220.0f, 0.0f), "CANCEL", "WIND", MFD_COL_AMBER, 0))
            st->want_end = 1;
        if (a380x_mfd_fpln_star_button(ui, WND_ID(93), mfd_rect(528.0f, R(690), 220.0f, 0.0f), "INSERT", "WIND", MFD_COL_AMBER, 0))
            st->want_end = 2;
    } else st->want_end = 0;
    if (st->want_end && !wnd_entry_pending(ui)) {
        int leg = -1, m = st->want_end == 1 ? 0 : a380x_fpln_draft_missing(fp, &leg);
        if (st->want_end == 1) a380x_fpln_wind_draft_cancel(fp);
        else if (!m) a380x_fpln_wind_draft_insert(fp);
        else {   /* not complete: show the tab / waypoint with the amber boxes */
            st->tab = m == 1 ? WND_CLB : m == 2 ? WND_CRZ : WND_DES;
            if (leg >= 0) st->crz_leg = leg;
        }
        st->want_end = 0;
    }
    a380x_mfd_cpny_wind_button(ctx, WND_ID(94), mfd_rect(274.0f, R(690), 220.0f, 62.0f), plan);
    fprev_footer_nav(ctx, fprev_footer(ctx, WND_ID(90), WND_ID(91), tmpy));
}

/* ======================================================================================== */
/* CLOSEST AIRPORTS / ALTERNATE / EQUI-TIME POINT (FCOM DSC-22-FMS-10-40-80, FMS-20-30)        */
/* ======================================================================================== */

/* Airports an A380 can use near a position (longest runway >= 8000 ft), nearest first. */
static int div_airports(A380XNavdata *nav, double lat, double lon, double radius, A380XNavFix *out, int max)
{
    A380XNavFix all[60];
    int n = a380x_nav_nearby(nav, lat, lon, radius, A380X_NAVMASK(A380X_NAV_AIRPORT), all, 60), i, k = 0;
    if (n > 60) n = 60;
    for (i = 0; i < n && k < max; ++i) {
        A380XNavAirportInfo ai;
        if (a380x_nav_airport_info(nav, all[i].ident, &ai) && isfinite(ai.longest_rwy_ft) && ai.longest_rwy_ft >= 8000.0f)
            out[k++] = all[i];
    }
    return k;
}

static void div_hhmm(double utc, char *out, size_t n)
{
    if (!isfinite(utc)) { snprintf(out, n, "--:--"); return; }
    utc = fmod(utc + 86400.0, 86400.0);
    snprintf(out, n, "%02d:%02d", (int)(utc / 3600.0), (int)fmod(utc / 60.0, 60.0));
}

static void div_weight(const MfdPageContext *ctx, double kg, char *out, size_t n)
{
    int metric = ctx->in ? ctx->in->metric_units : 1;
    if (!isfinite(kg)) snprintf(out, n, "---.-");
    else snprintf(out, n, "%.1f", metric ? kg / 1000.0 : kg / MFD_KG_PER_LB / 1000.0);
}

/* one airport row: ident, DIST, BRG (MAG), UTC, EFOB, EFF WIND (computed or entered) */
static void cla_row(MfdPageContext *ctx, MfdClosestState *st, int slot, float y, const char *icao, A380XNavdata *nav,
                    const A380XFmgcInputs *in, int cruise, double now)
{
    MfdUi *ui = ctx->ui;
    A380XNavAirportInfo ai;
    char t[24];
    double dist, brg, tail, secs, fuel;
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue out;
    MfdFieldResult fr;
    int metric = ctx->in ? ctx->in->metric_units : 1;
    if (!icao[0] || !a380x_nav_airport_info(nav, icao, &ai) || !isfinite(ai.lat) || !in || !in->position_valid) return;
    dist = a380x_geo_distance_nm(in->lat_deg, in->lon_deg, ai.lat, ai.lon);
    brg = a380x_geo_bearing_deg(in->lat_deg, in->lon_deg, ai.lat, ai.lon);
    tail = isfinite(st->eff_wind[slot]) ? st->eff_wind[slot]
         : (in->wind_valid ? -in->wind_kt * cos((in->wind_dir_true_deg - brg) * 0.017453292519943295) : 0.0);
    a380x_fmgc_direct_prediction(in, in->cruise_alt_ft > 0 ? in->cruise_alt_ft : in->alt_ft, dist, tail,
                                 isfinite(ai.elev_ft) ? ai.elev_ft : 0.0, &secs, &fuel);
    fprev_text_c(ui, 20.0f, y, MFD_ANCHOR_LEFT, 26.0f, MFD_COL_GREEN, icao);
    snprintf(t, sizeof t, "%.0f", dist);
    fprev_text_c(ui, 215.0f, y, MFD_ANCHOR_RIGHT, 24.0f, MFD_COL_GREEN, t);
    snprintf(t, sizeof t, "%03.0f\xC2\xB0", a380x_geo_norm360(brg - in->magvar_deg));
    fprev_text_c(ui, 300.0f, y, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, t);
    /* UTC / EFOB are computed in the cruise phase only */
    div_hhmm(cruise && isfinite(now) ? now + secs : NAN, t, sizeof t);
    fprev_text_c(ui, 400.0f, y, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, t);
    div_weight(ctx, cruise && in->pred_fob_kg > 0 ? in->pred_fob_kg - fuel : NAN, t, sizeof t);
    fprev_text_c(ui, 530.0f, y, MFD_ANCHOR_RIGHT, 24.0f, MFD_COL_GREEN, t);
    fprev_text_c(ui, 535.0f, y + 3.0f, MFD_ANCHOR_LEFT, 18.0f, MFD_COL_DARK_BLUE, metric ? "T" : "KLB");
    mfd_field_desc_init(&fd, MFD_FMT_TRIP_WIND);
    memset(&fv, 0, sizeof fv);
    fv.has_value = 1; fv.num = round(tail); fv.is_computed = !isfinite(st->eff_wind[slot]);
    fr = mfd_input_field(ui, CLA_ID(20 + slot), 610.0f, y - 20.0f, &fd, &fv, &out);
    if (fr == MFD_FIELD_COMMITTED) st->eff_wind[slot] = (float)out.num;
    else if (fr == MFD_FIELD_CLEARED) st->eff_wind[slot] = NAN;
}

static void closest_page(MfdPageContext *ctx)
{
    MfdClosestState *st = MFD_PAGE_STATE(ctx, MfdClosestState);
    MfdUi *ui = ctx->ui;
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    const A380XFmgcInputs *in = a380x_mfd_fpln_fmgc_in();
    static A380XNavFix near[4];
    static int near_n;
    static double near_lat = NAN, near_lon = NAN;
    int i, cruise = a380x_mfd_fpln_phase(ctx) == A380X_FMS_PHASE_CRUISE;
    double now = a380x_mfd_fpln_utc(ctx);
    if (ctx->entered) { memset(st, 0, sizeof *st); for (i = 0; i < 7; ++i) st->eff_wind[i] = NAN; near_lat = NAN; }
    fprev_text_top(ui, 384.0f, R(10), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, "DATA FROM P.POS TO ARPTs");
    fprev_text_top(ui, 190.0f, R(50), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "DIST");
    fprev_text_top(ui, 300.0f, R(50), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "BRG");
    fprev_text_top(ui, 400.0f, R(50), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "UTC");
    fprev_text_top(ui, 500.0f, R(50), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "EFOB");
    fprev_text_top(ui, 670.0f, R(50), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "EFF WIND");
    if (fp && in && in->position_valid) {
        /* the four closest airports, recomputed when the aircraft has moved 5 NM */
        if (!isfinite(near_lat) || a380x_geo_distance_nm(near_lat, near_lon, in->lat_deg, in->lon_deg) > 5.0) {
            near_n = div_airports(fp->nav, in->lat_deg, in->lon_deg, 600.0, near, 4);
            near_lat = in->lat_deg; near_lon = in->lon_deg;
        }
        fprev_labelled_box(ctx, mfd_rect(0.0f, R(90), 766.0f, 300.0f), "CLOSEST ARPTs", NULL, MFD_COL_WHITE);
        for (i = 0; i < near_n; ++i) cla_row(ctx, st, i, R(140) + 65.0f * (float)i, near[i].ident, fp->nav, in, cruise, now);
    }
    fprev_labelled_box(ctx, mfd_rect(0.0f, R(420), 766.0f, 230.0f), "OTHER ARPT", NULL, MFD_COL_WHITE);
    for (i = 0; i < 3; ++i) {
        float y = R(470) + 65.0f * (float)i;
        if (!st->other[i][0]) {
            MfdFieldDesc fd;
            MfdFieldValue fv;
            MfdValue out;
            mfd_field_desc_init(&fd, MFD_FMT_TXT_AIRPORT);
            memset(&fv, 0, sizeof fv);
            if (mfd_input_field(ui, CLA_ID(40 + i), 20.0f, y - 20.0f, &fd, &fv, &out) == MFD_FIELD_COMMITTED) {
                A380XNavAirportInfo ai;
                if (fp && a380x_nav_airport_info(fp->nav, out.str, &ai)) snprintf(st->other[i], sizeof st->other[i], "%.7s", out.str);
                else a380x_mfd_fpln_result(ctx, A380X_FPLN_E_NOT_IN_DB);
            }
        } else {
            if (mfd_button(ui, CLA_ID(50 + i), mfd_rect(0.0f, y - 22.0f, 118.0f, 44.0f), "", 0)) st->other[i][0] = 0;   /* delete */
            if (fp && in) cla_row(ctx, st, 4 + i, y, st->other[i], fp->nav, in, cruise, now);
        }
    }
    fprev_footer_nav(ctx, fprev_footer(ctx, CLA_ID(90), CLA_ID(91), 0));
}

/* ALTERNATE page: the selected alternate, NO ALTN and alternates near the destination; EXTRA = EFOB at the
 * destination - fuel to the alternate - FINAL. Selecting one makes it the alternate (INIT ALTN). */
static void alternate_page(MfdPageContext *ctx)
{
    MfdUi *ui = ctx->ui;
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    const A380XFplnPlan *p = fp ? a380x_fpln_plan(fp, A380X_PLAN_ACTIVE) : NULL;
    const A380XFmgcInputs *in = a380x_mfd_fpln_fmgc_in();
    const A380XFplnPredFeed *feed = a380x_mfd_fpln_feed();
    A380XNavAirportInfo dest;
    static A380XNavFix cand[5];
    static int cand_n;
    static char cand_for[8];
    double efob = feed ? feed->dest_efob_kg : NAN, final_kg = NAN;
    char t[48];
    int i;
    if (ctx->fms) { A380XFmsValue f = a380x_fms_get(ctx->fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_FINAL_FUEL); if (f.has) final_kg = f.v; }
    if (!p || !p->pri.dest_icao[0] || !a380x_nav_airport_info(fp->nav, p->pri.dest_icao, &dest) || !isfinite(dest.lat)) {
        fprev_text_c(ui, 384.0f, R(200), MFD_ANCHOR_CENTER, 24.0f, MFD_COL_WHITE, "NO DESTINATION");
        fprev_footer_nav(ctx, fprev_footer(ctx, ALT_ID(90), ALT_ID(91), 0));
        return;
    }
    snprintf(t, sizeof t, "DATA FROM %s TO ALTN", p->pri.dest_icao);
    fprev_text_top(ui, 384.0f, R(10), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, t);
    fprev_text_top(ui, 260.0f, R(50), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "CO RTE");
    fprev_text_top(ui, 400.0f, R(50), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "DIR TRK");
    fprev_text_top(ui, 520.0f, R(50), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "DIST");
    fprev_text_top(ui, 660.0f, R(50), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "EXTRA");
    if (strcmp(cand_for, p->pri.dest_icao) != 0) {
        A380XNavFix all[6];
        int n = div_airports(fp->nav, dest.lat, dest.lon, 400.0, all, 6), k;
        cand_n = 0;
        for (k = 0; k < n && cand_n < 5; ++k) if (strcmp(all[k].ident, p->pri.dest_icao) != 0) cand[cand_n++] = all[k];
        snprintf(cand_for, sizeof cand_for, "%s", p->pri.dest_icao);
    }
    for (i = -2; i < cand_n; ++i) {   /* -2 SELECTED, -1 NO ALTN, then the database alternates */
        float y = i == -2 ? R(120) : i == -1 ? R(230) : R(330) + 62.0f * (float)i;
        const char *icao = i == -2 ? p->alt.dest_icao : i >= 0 ? cand[i].ident : "";
        A380XNavAirportInfo ai;
        double dist = 0.0, extra = NAN, secs, fuel = 0.0;
        if (i == -2 && !icao[0]) continue;
        if (i == -2) fprev_labelled_box(ctx, mfd_rect(0.0f, y - 40.0f, 766.0f, 80.0f), "SELECTED", NULL, MFD_COL_WHITE);
        if (i == 0) fprev_labelled_box(ctx, mfd_rect(0.0f, y - 40.0f, 766.0f, 62.0f * (float)cand_n + 20.0f), "DATABASE", NULL, MFD_COL_WHITE);
        if (icao[0] && a380x_nav_airport_info(fp->nav, icao, &ai) && isfinite(ai.lat)) {
            A380XFmgcInputs lw;
            dist = a380x_geo_distance_nm(dest.lat, dest.lon, ai.lat, ai.lon);
            snprintf(t, sizeof t, "%03.0f\xC2\xB0", a380x_geo_norm360(a380x_geo_bearing_deg(dest.lat, dest.lon, ai.lat, ai.lon) -
                                                                      (in ? in->magvar_deg : 0.0)));
            fprev_text_c(ui, 400.0f, y, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, t);
            snprintf(t, sizeof t, "%.0f", dist);
            fprev_text_c(ui, 520.0f, y, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, t);
            if (in) {   /* at the landing weight, alternate FL220 (< 200 NM) / FL310 */
                lw = *in;
                if (isfinite(efob) && lw.pred_gw_kg > 0) lw.pred_gw_kg -= lw.pred_fob_kg - efob;
                a380x_fmgc_direct_prediction(&lw, dist < 200.0 ? 22000.0 : 31000.0, dist, 0.0, isfinite(ai.elev_ft) ? ai.elev_ft : 0.0,
                                             &secs, &fuel);
            }
        }
        if (isfinite(efob)) extra = efob - (isfinite(fuel) ? fuel : 0.0) - (isfinite(final_kg) ? final_kg : 0.0);
        div_weight(ctx, extra, t, sizeof t);
        fprev_text_c(ui, 680.0f, y, MFD_ANCHOR_RIGHT, 24.0f, isfinite(extra) && extra < 0 ? MFD_COL_AMBER : MFD_COL_GREEN, t);
        fprev_text_c(ui, 260.0f, y, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, i == -1 ? "" : "NONE");
        if (i == -2) { fprev_text_c(ui, 30.0f, y, MFD_ANCHOR_LEFT, 26.0f, MFD_COL_GREEN, icao); continue; }
        if (mfd_button(ui, ALT_ID(10 + i + 2), mfd_rect(14.0f, y - 22.0f, 150.0f, 44.0f), i == -1 ? "NO ALTN" : icao, 0) && ctx->fms) {
            MfdFmsError e;
            a380x_fms_enter_text(ctx->fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_ALTN, i == -1 ? "NONE" : icao, &e);
        }
    }
    fprev_footer_nav(ctx, fprev_footer(ctx, ALT_ID(90), ALT_ID(91), 0));
}

/* EQUI-TIME POINT page: REF1 / REF2 (default origin / destination) with their CRZ FL winds; from P.POS to each
 * reference BRG / DIST / UTC (direct), to the ETP DIST / UTC (along the plan) and its place/distance. */
static void etp_page(MfdPageContext *ctx)
{
    MfdUi *ui = ctx->ui;
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    const A380XFplnPlan *p = fp ? a380x_fpln_plan(fp, A380X_PLAN_ACTIVE) : NULL;
    const A380XFmgcInputs *in = a380x_mfd_fpln_fmgc_in();
    double now = a380x_mfd_fpln_utc(ctx), rl[2] = {NAN, NAN}, ro[2] = {NAN, NAN};
    char t[48], ref[2][8];
    int r, ok = 0;
    if (!p) { fprev_footer_nav(ctx, fprev_footer(ctx, ETP_ID(90), ETP_ID(91), 0)); return; }
    for (r = 0; r < 2; ++r) {
        MfdFieldDesc fd;
        MfdFieldValue fv;
        MfdValue out;
        A380XNavAirportInfo ai;
        float x = r ? 400.0f : 20.0f;
        snprintf(ref[r], sizeof ref[r], "%s", fp->etp.ref[r][0] ? fp->etp.ref[r] : (r ? p->pri.dest_icao : p->pri.origin_icao));
        fprev_text_top(ui, x, R(30), MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, r ? "REF2" : "REF1");
        mfd_field_desc_init(&fd, MFD_FMT_TXT_AIRPORT);
        memset(&fv, 0, sizeof fv);
        fv.has_value = ref[r][0] != 0; fv.text = ref[r]; fv.is_computed = !fp->etp.ref[r][0];
        switch (mfd_input_field(ui, ETP_ID(1 + r * 5), x + 80.0f, R(20), &fd, &fv, &out)) {
        case MFD_FIELD_COMMITTED:
            if (a380x_nav_airport_info(fp->nav, out.str, &ai)) snprintf(fp->etp.ref[r], sizeof fp->etp.ref[r], "%.7s", out.str);
            else a380x_mfd_fpln_result(ctx, A380X_FPLN_E_NOT_IN_DB);
            break;
        case MFD_FIELD_CLEARED: fp->etp.ref[r][0] = 0; break;
        default: break;
        }
        fprev_text_top(ui, x, R(90), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "CRZ FL WIND");
        mfd_field_desc_init(&fd, MFD_FMT_WIND_DIR);
        memset(&fv, 0, sizeof fv);
        fv.has_value = isfinite(fp->etp.wdir[r]); fv.num = fv.has_value ? fp->etp.wdir[r] : 0.0;
        if (mfd_input_field(ui, ETP_ID(2 + r * 5), x, R(120), &fd, &fv, &out) == MFD_FIELD_COMMITTED) fp->etp.wdir[r] = (float)out.num;
        mfd_field_desc_init(&fd, MFD_FMT_WIND_SPEED);
        memset(&fv, 0, sizeof fv);
        fv.has_value = isfinite(fp->etp.wspd[r]); fv.num = fv.has_value ? fp->etp.wspd[r] : 0.0;
        if (mfd_input_field(ui, ETP_ID(3 + r * 5), x + 150.0f, R(120), &fd, &fv, &out) == MFD_FIELD_COMMITTED) fp->etp.wspd[r] = (float)out.num;
        if (ref[r][0] && a380x_nav_airport_info(fp->nav, ref[r], &ai) && isfinite(ai.lat)) { rl[r] = ai.lat; ro[r] = ai.lon; }
        if (in && in->position_valid && isfinite(rl[r])) {
            double d = a380x_geo_distance_nm(in->lat_deg, in->lon_deg, rl[r], ro[r]), secs, fuel;
            double b = a380x_geo_bearing_deg(in->lat_deg, in->lon_deg, rl[r], ro[r]);
            double tail = isfinite(fp->etp.wspd[r]) ? -fp->etp.wspd[r] * cos((fp->etp.wdir[r] - b) * 0.017453292519943295) : 0.0;
            a380x_fmgc_direct_prediction(in, in->cruise_alt_ft > 0 ? in->cruise_alt_ft : in->alt_ft, d, tail, 0.0, &secs, &fuel);
            snprintf(t, sizeof t, "BRG %03.0f\xC2\xB0  DIST %.0f NM", a380x_geo_norm360(b - in->magvar_deg), d);
            fprev_text_top(ui, x, R(200), MFD_ANCHOR_LEFT, 22.0f, MFD_COL_GREEN, t);
            div_hhmm(isfinite(now) ? now + secs : NAN, t, sizeof t);
            fprev_text_top(ui, x, R(235), MFD_ANCHOR_LEFT, 22.0f, MFD_COL_GREEN, t);
        }
    }
    fprev_labelled_box(ctx, mfd_rect(0.0f, R(300), 766.0f, 220.0f), "ETP", NULL, MFD_COL_WHITE);
    if (in && isfinite(rl[0]) && isfinite(rl[1])) {
        double lat, lon, along, before;
        int leg;
        ok = a380x_fmgc_etp(fp, in, rl[0], ro[0], isfinite(fp->etp.wdir[0]) ? fp->etp.wdir[0] : 0.0,
                            isfinite(fp->etp.wspd[0]) ? fp->etp.wspd[0] : 0.0, rl[1], ro[1],
                            isfinite(fp->etp.wdir[1]) ? fp->etp.wdir[1] : 0.0, isfinite(fp->etp.wspd[1]) ? fp->etp.wspd[1] : 0.0,
                            &lat, &lon, &along, &leg, &before);
        if (ok) {
            double secs = NAN, fuel;
            a380x_fmgc_direct_prediction(in, in->cruise_alt_ft > 0 ? in->cruise_alt_ft : in->alt_ft, along, 0.0, in->cruise_alt_ft, &secs, &fuel);
            snprintf(t, sizeof t, "%s/-%.1fNM", p->pri.el[leg].ident, before);
            fprev_text_top(ui, 384.0f, R(340), MFD_ANCHOR_CENTER, 26.0f, MFD_COL_GREEN, t);
            snprintf(t, sizeof t, "DIST %.0f NM", along);
            fprev_text_top(ui, 200.0f, R(400), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_GREEN, t);
            div_hhmm(isfinite(now) ? now + secs : NAN, t, sizeof t);
            fprev_text_top(ui, 560.0f, R(400), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_GREEN, t);
            for (r = 0; r < 2; ++r) {
                snprintf(t, sizeof t, "TRK %03.0f\xC2\xB0 %.0f NM", a380x_geo_norm360(a380x_geo_bearing_deg(lat, lon, rl[r], ro[r]) - in->magvar_deg),
                         a380x_geo_distance_nm(lat, lon, rl[r], ro[r]));
                fprev_text_top(ui, r ? 400.0f : 20.0f, R(460), MFD_ANCHOR_LEFT, 22.0f, MFD_COL_GREEN, t);
            }
        }
    }
    if (!ok) fprev_text_top(ui, 384.0f, R(380), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, "NO ETP");
    fprev_footer_nav(ctx, fprev_footer(ctx, ETP_ID(90), ETP_ID(91), 0));
}

/* ======================================================================================== */
/* DATA WAYPOINT / NAVAID / ROUTE, pilot runways, ROUTE SELECTION (FCOM DSC-22-FMS-20-30)      */
/* ======================================================================================== */

static void pil_latlon(double lat, double lon, char *out, size_t n)
{
    a380x_mfd_fpln_format_latlon(lat, lon, out, n);
}

/* text field helper: returns 1 with the entered text */
static int pil_text(MfdPageContext *ctx, MfdId id, float x, float y, MfdFmtKind kind, int digits, const char *val, char *out, size_t n)
{
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue v;
    mfd_field_desc_init(&fd, kind);
    if (digits) fd.fmt.max_digits = digits;
    memset(&fv, 0, sizeof fv);
    fv.has_value = val && val[0];
    fv.text = val;
    if (mfd_input_field(ctx->ui, id, x, y, &fd, &fv, &v) == MFD_FIELD_COMMITTED) { snprintf(out, n, "%s", v.str); return 1; }
    return 0;
}

/* LAT/LONG entry through the F-PLN place resolver (LL format) */
static int pil_latlon_entry(MfdPageContext *ctx, MfdId id, float x, float y, MfdPilotState *st)
{
    char txt[32], shown[48] = "";
    A380XNavFix f;
    if (isfinite(st->lat)) pil_latlon(st->lat, st->lon, shown, sizeof shown);
    if (pil_text(ctx, id, x, y, MFD_FMT_TXT_LONG_ALNUM, 20, shown, txt, sizeof txt) && a380x_mfd_fpln_resolve_place(ctx, txt, &f, 1) == 1) {
        st->lat = f.lat; st->lon = f.lon;
        return 1;
    }
    return 0;
}

static void pil_reset(MfdPilotState *st) { memset(st, 0, sizeof *st); st->lat = st->lon = NAN; st->elev = st->freq = st->len = st->crs = NAN; }

/* WAYPOINT (kind 0) and NAVAID (kind 1) pages: DATABASE lookup tab and PILOT STORED tab */
static void pil_point_page(MfdPageContext *ctx, int navaid)
{
    MfdPilotState *st = MFD_PAGE_STATE(ctx, MfdPilotState);
    MfdUi *ui = ctx->ui;
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    static const char *const wt[2] = {"DATABASE WPTs", "PILOT STORED WPTs"}, *const nt[2] = {"DATABASE NAVAIDs", "PILOT STORED NAVAIDs"};
    static const char *const cls[4] = {"VOR", "VOR/DME", "DME", "NDB"};
    MfdTabsDesc td;
    MfdRect content, clip;
    MfdId (*ID)(int);
    int k, n, i;
    char t[64];
    const char *vals[A380X_PILOT_NAVAIDS];
    MfdDropdownDesc dd;
    char typed[8];
    unsigned base = navaid ? MFD_PAGE_ID_DATA_NAVAID : MFD_PAGE_ID_DATA_WPT;
    (void)ID;
#define PID_(n) MFD_ID(base, (n))
    if (ctx->entered) pil_reset(st);
    if (!fp) return;
    mfd_tabs_desc_init(&td);
    td.content_h = 700.0f;
    k = mfd_top_tabs(ui, PID_(1), mfd_rect(0.0f, R(15), 768.0f, 740.0f), navaid ? nt : wt, 2, st->tab, &td, &content, &clip);
    if (k >= 0 && k != st->tab) { int tb = k; pil_reset(st); st->tab = tb; }
    mfd_draw_clip_push(ctx->dl, clip);
    if (st->tab == 0) {
        A380XNavFix f[1];
        fprev_text_c(ui, 60.0f, content.y + 60.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, navaid ? "NAVAID IDENT" : "WPT IDENT");
        if (pil_text(ctx, PID_(2), 260.0f, content.y + 40.0f, MFD_FMT_TXT_FIX, 7, st->ident, st->ident, sizeof st->ident)) {
            st->found[0] = 0;
            if (a380x_nav_find(fp->nav, st->ident, navaid ? A380X_NAVMASK_NAVAIDS : A380X_NAVMASK_PLACE, f, 1) > 0)
                pil_latlon(f[0].lat, f[0].lon, st->found, sizeof st->found);
            else a380x_mfd_fpln_result(ctx, A380X_FPLN_E_NOT_IN_DB);
        }
        if (st->found[0]) fprev_text_c(ui, 260.0f, content.y + 130.0f, MFD_ANCHOR_LEFT, 26.0f, MFD_COL_GREEN, st->found);
    } else if (!st->newform) {
        int cnt = navaid ? fp->pilot.n_navaid : fp->pilot.n_wpt;
        if (!cnt) fprev_text_c(ui, 384.0f, content.y + 80.0f, MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, navaid ? "NO PILOT STORED NAVAID" : "NO PILOT STORED WPT");
        else {
            if (st->sel >= cnt) st->sel = cnt - 1;
            for (n = 0; n < cnt; ++n) vals[n] = navaid ? fp->pilot.navaid[n].ident : fp->pilot.wpt[n].ident;
            memset(&dd, 0, sizeof dd);
            dd.values = vals; dd.count = cnt; dd.selected = st->sel; dd.digits = 7;
            k = -1;
            if (mfd_dropdown(ui, PID_(3), mfd_rect(60.0f, content.y + 40.0f, 200.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof typed) && k >= 0)
                st->sel = k;
            if (navaid) {
                const A380XPilotNavaid *v = &fp->pilot.navaid[st->sel];
                snprintf(t, sizeof t, "CLASS %s", cls[v->cls & 3]);
                fprev_text_c(ui, 60.0f, content.y + 130.0f, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, t);
                pil_latlon(v->lat, v->lon, t, sizeof t);
                fprev_text_c(ui, 60.0f, content.y + 175.0f, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, t);
                snprintf(t, sizeof t, "FREQ %.2f  ELEV %.0f FT", v->freq, v->elev_ft);
                fprev_text_c(ui, 60.0f, content.y + 220.0f, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, t);
            } else {
                pil_latlon(fp->pilot.wpt[st->sel].lat, fp->pilot.wpt[st->sel].lon, t, sizeof t);
                fprev_text_c(ui, 60.0f, content.y + 130.0f, MFD_ANCHOR_LEFT, 26.0f, MFD_COL_GREEN, t);
            }
            if (a380x_mfd_fpln_star_button(ui, PID_(4), mfd_rect(40.0f, content.y + 560.0f, 200.0f, 0.0f), "DELETE", NULL, MFD_COL_AMBER, 0)) {
                if (navaid) { memmove(&fp->pilot.navaid[st->sel], &fp->pilot.navaid[st->sel + 1], sizeof fp->pilot.navaid[0] * (size_t)(cnt - st->sel - 1)); fp->pilot.n_navaid--; }
                else { memmove(&fp->pilot.wpt[st->sel], &fp->pilot.wpt[st->sel + 1], sizeof fp->pilot.wpt[0] * (size_t)(cnt - st->sel - 1)); fp->pilot.n_wpt--; }
                st->sel = 0;
            }
        }
        if (mfd_button(ui, PID_(5), mfd_rect(560.0f, content.y + 560.0f, 190.0f, 50.0f), navaid ? "NEW NAVAID" : "NEW WPT",
                       (navaid ? fp->pilot.n_navaid >= A380X_PILOT_NAVAIDS : fp->pilot.n_wpt >= A380X_PILOT_WPTS) ? MFD_BTN_DISABLED : 0u))
            { pil_reset(st); st->tab = 1; st->newform = 1; }
    } else {
        /* NEW WPT / NEW NAVAID */
        fprev_text_c(ui, 60.0f, content.y + 60.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, navaid ? "NAVAID IDENT" : "WPT IDENT");
        pil_text(ctx, PID_(10), 300.0f, content.y + 40.0f, MFD_FMT_TXT_FIX, 7, st->ident, st->ident, sizeof st->ident);
        fprev_text_c(ui, 60.0f, content.y + 130.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "LAT/LONG");
        pil_latlon_entry(ctx, PID_(11), 300.0f, content.y + 110.0f, st);
        if (navaid) {
            MfdFieldDesc fd;
            MfdFieldValue fv;
            MfdValue v;
            fprev_text_c(ui, 60.0f, content.y + 200.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "CLASS");
            k = mfd_radio_group(ui, PID_(12), 300.0f, content.y + 180.0f, 220.0f, cls, 4, st->cls, 0u, MFD_COL_CYAN, 0.0f);
            if (k >= 0) st->cls = k;
            fprev_text_c(ui, 60.0f, content.y + 380.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "FREQ");
            mfd_field_desc_init(&fd, st->cls == 3 ? MFD_FMT_FREQ_ADF : MFD_FMT_FREQ_VOR);
            memset(&fv, 0, sizeof fv); fv.has_value = isfinite(st->freq); fv.num = fv.has_value ? st->freq : 0.0;
            if (mfd_input_field(ui, PID_(13), 300.0f, content.y + 360.0f, &fd, &fv, &v) == MFD_FIELD_COMMITTED) st->freq = (float)v.num;
            fprev_text_c(ui, 60.0f, content.y + 450.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "ELEVATION");
            mfd_field_desc_init(&fd, MFD_FMT_ALTITUDE);
            fd.fmt.min = -2000; fd.fmt.max = 20000;
            memset(&fv, 0, sizeof fv); fv.has_value = isfinite(st->elev); fv.num = fv.has_value ? st->elev : 0.0;
            if (mfd_input_field(ui, PID_(14), 300.0f, content.y + 430.0f, &fd, &fv, &v) == MFD_FIELD_COMMITTED) st->elev = (float)v.num;
        }
        if (mfd_button(ui, PID_(15), mfd_rect(40.0f, content.y + 560.0f, 150.0f, 50.0f), "CANCEL", 0)) { pil_reset(st); st->tab = 1; }
        if (a380x_mfd_fpln_star_button(ui, PID_(16), mfd_rect(560.0f, content.y + 560.0f, 190.0f, 0.0f), "STORE", NULL, MFD_COL_AMBER,
                                       !st->ident[0] || !isfinite(st->lat) || (navaid && !isfinite(st->freq)))) {
            if (navaid) {
                A380XPilotNavaid *v = &fp->pilot.navaid[fp->pilot.n_navaid++];
                memset(v, 0, sizeof *v);
                snprintf(v->ident, sizeof v->ident, "%.7s", st->ident);
                v->cls = st->cls; v->lat = st->lat; v->lon = st->lon; v->freq = st->freq; v->elev_ft = isfinite(st->elev) ? st->elev : 0.0f;
            } else {
                A380XPilotWpt *w = &fp->pilot.wpt[fp->pilot.n_wpt++];
                snprintf(w->ident, sizeof w->ident, "%.7s", st->ident);
                w->lat = st->lat; w->lon = st->lon;
            }
            pil_reset(st); st->tab = 1;
        }
    }
    mfd_draw_clip_pop(ctx->dl);
    if (mfd_button(ui, PID_(90), mfd_rect(2.0f, FPREV_BOTTOM_Y, 111.0f, MFD_BUTTON_H), "RETURN", 0)) mfd_navigate_back(ctx);
    (void)i;
#undef PID_
}
static void data_wpt_page(MfdPageContext *ctx) { pil_point_page(ctx, 0); }
static void data_navaid_page(MfdPageContext *ctx) { pil_point_page(ctx, 1); }

void a380x_mfd_pilot_rwy_panel(MfdPageContext *ctx, float top)
{
    static MfdPilotState sts;
    MfdPilotState *st = &sts;
    MfdUi *ui = ctx->ui;
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    MfdFieldDesc fd;
    MfdFieldValue fv;
    MfdValue v;
    int i;
    char t[64];
    if (!fp) return;
    if (ctx->entered) pil_reset(st);
    if (!st->newform) {
        if (!fp->pilot.n_rwy) fprev_text_c(ui, 384.0f, top + 60.0f, MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, "NO PILOT STORED RWY");
        for (i = 0; i < fp->pilot.n_rwy; ++i) {
            const A380XPilotRwy *r = &fp->pilot.rwy[i];
            float y = top + 60.0f + 60.0f * (float)i;
            snprintf(t, sizeof t, "%s%s  %.0f FT  CRS %03.0f", r->apt, r->rwy, r->length_ft, r->crs_mag);
            fprev_text_c(ui, 60.0f, y, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, t);
            if (mfd_button(ui, AIDR(40 + i), mfd_rect(600.0f, y - 22.0f, 140.0f, 44.0f), "DELETE*", 0)) {
                memmove(&fp->pilot.rwy[i], &fp->pilot.rwy[i + 1], sizeof fp->pilot.rwy[0] * (size_t)(fp->pilot.n_rwy - i - 1));
                fp->pilot.n_rwy--;
                break;
            }
        }
        if (mfd_button(ui, AIDR(3), mfd_rect(584.0f, 798.0f, 170.0f, 60.0f), "NEW RWY", fp->pilot.n_rwy >= A380X_PILOT_RWYS ? MFD_BTN_DISABLED : 0u)) {
            pil_reset(st); st->newform = 1;
        }
        return;
    }
    fprev_text_c(ui, 40.0f, top + 50.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "ARPT IDENT");
    pil_text(ctx, AIDR(10), 260.0f, top + 30.0f, MFD_FMT_TXT_AIRPORT, 0, st->apt, st->apt, sizeof st->apt);
    fprev_text_c(ui, 420.0f, top + 50.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "RWY");
    pil_text(ctx, AIDR(11), 500.0f, top + 30.0f, MFD_FMT_TXT_DROPDOWN, 3, st->rwy, st->rwy, sizeof st->rwy);
    fprev_text_c(ui, 40.0f, top + 120.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "LAT/LONG");
    pil_latlon_entry(ctx, AIDR(12), 260.0f, top + 100.0f, st);
    fprev_text_c(ui, 40.0f, top + 190.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "ELEVATION");
    mfd_field_desc_init(&fd, MFD_FMT_ALTITUDE); fd.fmt.min = -2000; fd.fmt.max = 20000;
    memset(&fv, 0, sizeof fv); fv.has_value = isfinite(st->elev); fv.num = fv.has_value ? st->elev : 0.0;
    if (mfd_input_field(ui, AIDR(13), 260.0f, top + 170.0f, &fd, &fv, &v) == MFD_FIELD_COMMITTED) st->elev = (float)v.num;
    fprev_text_c(ui, 40.0f, top + 260.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "LENGTH");
    mfd_field_desc_init(&fd, MFD_FMT_ALTITUDE); fd.fmt.min = 3000; fd.fmt.max = 20000;
    memset(&fv, 0, sizeof fv); fv.has_value = isfinite(st->len); fv.num = fv.has_value ? st->len : 0.0;
    if (mfd_input_field(ui, AIDR(14), 260.0f, top + 240.0f, &fd, &fv, &v) == MFD_FIELD_COMMITTED) st->len = (float)v.num;
    fprev_text_c(ui, 40.0f, top + 330.0f, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_WHITE, "CRS");
    mfd_field_desc_init(&fd, MFD_FMT_INBOUND_COURSE);
    memset(&fv, 0, sizeof fv); fv.has_value = isfinite(st->crs); fv.num = fv.has_value ? st->crs : 0.0;
    if (mfd_input_field(ui, AIDR(15), 260.0f, top + 310.0f, &fd, &fv, &v) == MFD_FIELD_COMMITTED) st->crs = (float)v.num;
    if (mfd_button(ui, AIDR(16), mfd_rect(14.0f, 798.0f, 150.0f, 60.0f), "CANCEL", 0)) pil_reset(st);
    if (a380x_mfd_fpln_star_button(ui, AIDR(17), mfd_rect(584.0f, 798.0f, 170.0f, 0.0f), "STORE", NULL, MFD_COL_AMBER,
                                   !st->apt[0] || !st->rwy[0] || !isfinite(st->lat) || !isfinite(st->len) || !isfinite(st->crs))) {
        A380XPilotRwy *r = &fp->pilot.rwy[fp->pilot.n_rwy++];
        memset(r, 0, sizeof *r);
        snprintf(r->apt, sizeof r->apt, "%.7s", st->apt); snprintf(r->rwy, sizeof r->rwy, "%.7s", st->rwy);
        r->lat = st->lat; r->lon = st->lon; r->elev_ft = isfinite(st->elev) ? st->elev : 0.0f; r->length_ft = st->len; r->crs_mag = st->crs;
        pil_reset(st);
    }
}

static void pil_route_summary(MfdUi *ui, const A380XPilotRte *r, float y)
{
    char line[64];
    int i, row = 0;
    size_t len = 0;
    line[0] = 0;
    snprintf(line, sizeof line, "%s / %s", r->from, r->to);
    fprev_text_c(ui, 384.0f, y, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, line);
    line[0] = 0;
    for (i = 0; i <= r->n; ++i) {
        if (i == r->n || len + strlen(r->wpt[i]) + 1 > 40) {
            fprev_text_c(ui, 40.0f, y + 45.0f + 35.0f * (float)row++, MFD_ANCHOR_LEFT, 22.0f, MFD_COL_GREEN, line);
            line[0] = 0; len = 0;
            if (i == r->n || row >= 10) break;
        }
        len += (size_t)snprintf(line + len, sizeof line - len, "%s ", r->wpt[i]);
    }
}

/* DATA/ROUTE: pilot stored routes (summary, DELETE) and NEW RTE (stores the active plan's en-route waypoints) */
static void data_route_page(MfdPageContext *ctx)
{
    MfdPilotState *st = MFD_PAGE_STATE(ctx, MfdPilotState);
    MfdUi *ui = ctx->ui;
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    const char *vals[A380X_PILOT_RTES];
    MfdDropdownDesc dd;
    char typed[12];
    int k, n;
    if (ctx->entered) pil_reset(st);
    if (!fp) return;
    fprev_text_top(ui, 384.0f, R(15), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, "PILOT STORED RTEs");
    n = fp->pilot.n_rte;
    if (!n) fprev_text_c(ui, 384.0f, R(120), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, "NO PILOT STORED RTEs");
    else {
        if (st->sel >= n) st->sel = n - 1;
        for (k = 0; k < n; ++k) vals[k] = fp->pilot.rte[k].ident;
        memset(&dd, 0, sizeof dd);
        dd.values = vals; dd.count = n; dd.selected = st->sel; dd.digits = 10;
        k = -1;
        if (mfd_dropdown(ui, PRT_ID(1), mfd_rect(250.0f, R(60), 260.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof typed) && k >= 0) st->sel = k;
        pil_route_summary(ui, &fp->pilot.rte[st->sel], R(150));
        if (a380x_mfd_fpln_star_button(ui, PRT_ID(2), mfd_rect(14.0f, 830.0f, 200.0f, 0.0f), "DELETE", NULL, MFD_COL_AMBER, 0)) {
            memmove(&fp->pilot.rte[st->sel], &fp->pilot.rte[st->sel + 1], sizeof fp->pilot.rte[0] * (size_t)(n - st->sel - 1));
            fp->pilot.n_rte--;
            st->sel = 0;
        }
    }
    /* NEW RTE: ident of the active plan's route */
    fprev_text_c(ui, 300.0f, 790.0f, MFD_ANCHOR_RIGHT, 22.0f, MFD_COL_WHITE, "NEW RTE IDENT");
    pil_text(ctx, PRT_ID(3), 320.0f, 770.0f, MFD_FMT_TXT_LONG_ALNUM, 10, st->ident, st->ident, sizeof st->ident);
    if (a380x_mfd_fpln_star_button(ui, PRT_ID(4), mfd_rect(560.0f, 830.0f, 190.0f, 0.0f), "STORE", "ACTIVE RTE", MFD_COL_AMBER,
                                   !st->ident[0] || n >= A380X_PILOT_RTES) &&
        a380x_pilot_store_active_route(fp, st->ident)) { st->ident[0] = 0; st->sel = fp->pilot.n_rte - 1; }
    if (mfd_button(ui, PRT_ID(90), mfd_rect(2.0f, FPREV_BOTTOM_Y, 111.0f, MFD_BUTTON_H), "RETURN", 0)) mfd_navigate_back(ctx);
}

/* INIT RTE SEL: the pilot routes (FCOM ROUTE SELECTION page); INSERT* builds the active plan from one */
static void rte_sel_page(MfdPageContext *ctx)
{
    MfdPilotState *st = MFD_PAGE_STATE(ctx, MfdPilotState);
    MfdUi *ui = ctx->ui;
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    const char *vals[A380X_PILOT_RTES];
    MfdDropdownDesc dd;
    char typed[12];
    int k, n;
    if (ctx->entered) pil_reset(st);
    if (!fp) return;
    n = fp->pilot.n_rte;
    fprev_text_top(ui, 384.0f, R(15), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, "ROUTE SELECTION");
    if (!n) { fprev_text_c(ui, 384.0f, R(120), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, "NO PILOT STORED RTEs"); }
    else {
        if (st->sel >= n) st->sel = 0;
        for (k = 0; k < n; ++k) vals[k] = fp->pilot.rte[k].ident;
        memset(&dd, 0, sizeof dd);
        dd.values = vals; dd.count = n; dd.selected = st->sel; dd.digits = 10;
        k = -1;
        if (mfd_dropdown(ui, RSL_ID(1), mfd_rect(250.0f, R(60), 260.0f, MFD_DROPDOWN_H), &dd, &k, typed, sizeof typed) && k >= 0) st->sel = k;
        pil_route_summary(ui, &fp->pilot.rte[st->sel], R(150));
        if (a380x_mfd_fpln_star_button(ui, RSL_ID(2), mfd_rect(560.0f, 830.0f, 190.0f, 0.0f), "INSERT", NULL, MFD_COL_AMBER, 0)) {
            int rc = a380x_pilot_load_route(fp, A380X_PLAN_ACTIVE, st->sel);
            if (rc == 0 && a380x_fpln_has_tmpy(fp)) {
                A380XFplnAircraft ac;
                a380x_mfd_fpln_aircraft(ctx, &ac);
                rc = a380x_fpln_tmpy_insert(fp, &ac);
            }
            if (a380x_mfd_fpln_result(ctx, rc)) mfd_navigate(ctx, "fms/active/init");
        }
    }
    if (mfd_button(ui, RSL_ID(90), mfd_rect(2.0f, FPREV_BOTTOM_Y, 111.0f, MFD_BUTTON_H), "RETURN", 0)) mfd_navigate_back(ctx);
}

/* ======================================================================================== */
/* POSITION/GNSS and POSITION/REPORT (FCOM DSC-22-FMS-20-30; not in FBW)                       */
/* ======================================================================================== */

/* GPS 1 / GPS 2: position, MODE, NBR OF SAT, ACCURACY, TRK, UTC, ALT, GND SPD. The simulator gives one
 * perfect position: both receivers show it. shortcut: fixed 10 satellites / 30 ft accuracy. */
static void pos_gnss_page(MfdPageContext *ctx)
{
    MfdUi *ui = ctx->ui;
    const A380XFmgcInputs *in = a380x_mfd_fpln_fmgc_in();
    double now = a380x_mfd_fpln_utc(ctx);
    static const char *const rows[7] = {"MODE", "NBR OF SAT", "ACCURACY", "TRK", "UTC", "ALT", "GND SPD"};
    char t[48];
    int g, r;
    for (g = 0; g < 2; ++g) fprev_text_top(ui, g ? 600.0f : 168.0f, R(20), MFD_ANCHOR_CENTER, 24.0f, MFD_COL_WHITE, g ? "GPS 2" : "GPS 1");
    for (g = 0; g < 2; ++g) {
        float x = g ? 600.0f : 168.0f;
        if (!in || !in->position_valid) { fprev_text_top(ui, x, R(70), MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, "--------"); continue; }
        a380x_mfd_fpln_format_latlon(in->lat_deg, in->lon_deg, t, sizeof t);
        fprev_text_top(ui, x, R(70), MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, t);
        for (r = 0; r < 7; ++r) {
            float y = R(140) + 60.0f * (float)r;
            switch (r) {
            case 0: snprintf(t, sizeof t, "NAV"); break;
            case 1: snprintf(t, sizeof t, "10"); break;
            case 2: snprintf(t, sizeof t, "30 FT"); break;
            case 3: snprintf(t, sizeof t, "%.1f\xC2\xB0T", in->true_track_deg); break;
            case 4:
                if (isfinite(now)) snprintf(t, sizeof t, "%02d:%02d:%02d", (int)(now / 3600) % 24, (int)(now / 60) % 60, (int)now % 60);
                else snprintf(t, sizeof t, "--:--:--");
                break;
            case 5: snprintf(t, sizeof t, "%.0f FT", in->alt_ft); break;
            default: snprintf(t, sizeof t, "%.0f KT", in->gs_kt); break;
            }
            fprev_text_top(ui, x, y, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, t);
        }
    }
    for (r = 0; r < 7; ++r) fprev_text_top(ui, 384.0f, R(140) + 60.0f * (float)r, MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, rows[r]);
    if (mfd_button(ui, GNS_ID(90), mfd_rect(2.0f, FPREV_BOTTOM_Y, 111.0f, MFD_BUTTON_H), "RETURN", 0)) mfd_navigate_back(ctx);
}

/* POSITION REPORT: last sequenced / TO / NEXT waypoints (UTC, ALT), SAT / T.WIND / FOB, next cruise profile
 * change, destination UTC / DIST / EFOB. SEND REPORT TO CPNY needs the company link (not in the port). */
static void pos_report_page(MfdPageContext *ctx)
{
    MfdUi *ui = ctx->ui;
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    const A380XFplnPlan *p = fp ? a380x_fpln_plan(fp, A380X_PLAN_ACTIVE) : NULL;
    const A380XFmgcInputs *in = a380x_mfd_fpln_fmgc_in();
    const A380XFplnPredFeed *feed = a380x_mfd_fpln_feed();
    double now = a380x_mfd_fpln_utc(ctx);
    static const char *const lbl[3] = {"LAST SEQD WPT", "TO WPT", "NEXT WPT"};
    char t[64], u[16];
    int r, k, metric = ctx->in ? ctx->in->metric_units : 1;
    fprev_text_top(ui, 420.0f, R(15), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "UTC");
    fprev_text_top(ui, 600.0f, R(15), MFD_ANCHOR_CENTER, 20.0f, MFD_COL_WHITE, "ALT");
    for (r = 0; r < 3 && p; ++r) {
        float y = R(55) + 50.0f * (float)r;
        int leg = r == 0 ? a380x_fpln_from_leg_index(p) : p->active_leg_index + (r - 1);
        fprev_text_top(ui, 20.0f, y, MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, lbl[r]);
        if (leg < 0 || leg >= p->pri.count || a380x_fpln_is_disco(&p->pri.el[leg])) continue;
        fprev_text_top(ui, 210.0f, y - 3.0f, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, p->pri.el[leg].ident);
        if (r > 0 && feed && feed->leg_pred && leg < feed->leg_pred_count && feed->leg_pred[leg].valid) {
            div_hhmm(isfinite(now) ? now + feed->leg_pred[leg].seconds_from_present : NAN, u, sizeof u);
            fprev_text_top(ui, 420.0f, y - 3.0f, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, u);
            snprintf(t, sizeof t, "FL%03.0f", feed->leg_pred[leg].altitude_ft / 100.0);
            fprev_text_top(ui, 600.0f, y - 3.0f, MFD_ANCHOR_CENTER, 24.0f, MFD_COL_GREEN, t);
        }
    }
    if (in) {
        snprintf(t, sizeof t, "T.WIND %03.0f\xC2\xB0/%03.0f KT", in->wind_valid ? in->wind_dir_true_deg : 0.0, in->wind_valid ? in->wind_kt : 0.0);
        fprev_text_top(ui, 20.0f, R(220), MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, t);
        if (in->pred_fob_kg > 0) {
            div_weight(ctx, in->pred_fob_kg, u, sizeof u);
            snprintf(t, sizeof t, "FOB %s %s", u, metric ? "T" : "KLB");
            fprev_text_top(ui, 420.0f, R(220), MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, t);
        }
    }
    /* next cruise profile change: the next step (S/C or S/D) */
    fprev_text_top(ui, 20.0f, R(290), MFD_ANCHOR_LEFT, 20.0f, MFD_COL_WHITE, "NEXT CRZ PROFILE CHANGE");
    for (k = p ? (p->active_leg_index < 0 ? 0 : p->active_leg_index) : 0; p && k < p->pri.count; ++k)
        if (p->pri.el[k].cruise_step.valid && !p->pri.el[k].cruise_step.ignored) {
            snprintf(t, sizeof t, "STEP AT %s TO FL%03.0f", p->pri.el[k].ident, p->pri.el[k].cruise_step.to_alt_ft / 100.0f);
            fprev_text_top(ui, 20.0f, R(325), MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, t);
            break;
        }
    /* destination */
    if (p && p->pri.dest_icao[0] && feed && isfinite(feed->dest_seconds)) {
        div_hhmm(isfinite(now) ? now + feed->dest_seconds : NAN, u, sizeof u);
        snprintf(t, sizeof t, "DEST %s  UTC %s  DIST %.0f NM", p->pri.dest_icao, u, feed->dest_dist_nm);
        fprev_text_top(ui, 20.0f, R(400), MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, t);
        div_weight(ctx, feed->dest_efob_kg, u, sizeof u);
        snprintf(t, sizeof t, "EFOB %s %s", u, metric ? "T" : "KLB");
        fprev_text_top(ui, 20.0f, R(440), MFD_ANCHOR_LEFT, 24.0f, MFD_COL_GREEN, t);
    }
    mfd_button(ui, REP_ID(5), mfd_rect(500.0f, 840.0f, 250.0f, 62.0f), "SEND REPORT\nTO CPNY*", MFD_BTN_DISABLED);
    if (mfd_button(ui, REP_ID(90), mfd_rect(2.0f, FPREV_BOTTOM_Y, 111.0f, MFD_BUTTON_H), "RETURN", 0)) mfd_navigate_back(ctx);
}

/* ======================================================================================== */
/* DATA/PRINTER (FCOM DSC-22-FMS-10-70): the reports go to text files (the simulator has no printer)   */
/* ======================================================================================== */

static size_t prn_cat(char *buf, size_t cap, size_t len, const char *fmt, ...)
{
    va_list ap;
    int n;
    if (len >= cap) return len;
    va_start(ap, fmt);
    n = vsnprintf(buf + len, cap - len, fmt, ap);
    va_end(ap);
    return n > 0 ? (len + (size_t)n < cap ? len + (size_t)n : cap - 1) : len;
}

/* FM ACTIVE PREFLIGHT / INFLIGHT REPORT: flight plan with the predictions */
static void prn_fpln_report(MfdPageContext *ctx, const char *title, char *buf, size_t cap)
{
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    const A380XFplnPlan *p = fp ? a380x_fpln_plan(fp, A380X_PLAN_ACTIVE) : NULL;
    const A380XFplnPredFeed *feed = a380x_mfd_fpln_feed();
    double now = a380x_mfd_fpln_utc(ctx);
    size_t len = 0;
    int i;
    char u[16];
    len = prn_cat(buf, cap, len, "%s\nA/C TYPE A380-800   ENG TRENT 972\n", title);
    if (!p) { prn_cat(buf, cap, len, "NO ACTIVE F-PLN\n"); return; }
    len = prn_cat(buf, cap, len, "FROM %s  TO %s  ALTN %s\n\nWPT       UTC     ALT     SPD    EFOB(T)\n", p->pri.origin_icao,
                  p->pri.dest_icao, p->alt.dest_icao[0] ? p->alt.dest_icao : "NONE");
    for (i = 0; i < p->pri.count; ++i) {
        const A380XFplnLeg *l = &p->pri.el[i];
        const A380XFplnWptPred *w = feed && feed->leg_pred && i < feed->leg_pred_count ? &feed->leg_pred[i] : NULL;
        if (a380x_fpln_is_disco(l)) { len = prn_cat(buf, cap, len, "- - DISCONTINUITY - -\n"); continue; }
        div_hhmm(w && w->valid && isfinite(now) ? now + w->seconds_from_present : NAN, u, sizeof u);
        len = prn_cat(buf, cap, len, "%-9s %-7s %-7.0f %-6.0f %.1f\n", l->ident, u, w && w->valid ? w->altitude_ft : NAN,
                      w && w->valid ? (w->speed < 2.0f ? w->speed * 100.0f : w->speed) : NAN,
                      w && w->valid && isfinite(w->efob_kg) ? w->efob_kg / 1000.0f : NAN);
    }
    if (feed && isfinite(feed->dest_seconds))
        prn_cat(buf, cap, len, "\nDEST %s  DIST %.0f NM  EFOB %.1f T\n", p->pri.dest_icao, feed->dest_dist_nm,
                isfinite(feed->dest_efob_kg) ? feed->dest_efob_kg / 1000.0 : NAN);
}

static void prn_wind_report(MfdPageContext *ctx, char *buf, size_t cap)
{
    A380XFlightPlans *fp = a380x_mfd_fpln_store(ctx);
    const A380XFplnPlan *p = fp ? a380x_fpln_plan(fp, A380X_PLAN_ACTIVE) : NULL;
    size_t len = prn_cat(buf, cap, 0, "FM ACTIVE WIND DATA\n");
    int i, j;
    if (!p) return;
    len = prn_cat(buf, cap, len, "CLIMB WINDS\n");
    for (i = 0; i < A380X_FPLN_WIND_LEVELS; ++i) if (p->winds.clb[i].valid)
        len = prn_cat(buf, cap, len, "  %6.0f FT  %03.0f/%03.0f\n", p->winds.clb[i].alt_ft, p->winds.clb[i].dir_true, p->winds.clb[i].spd_kt);
    len = prn_cat(buf, cap, len, "CRUISE WINDS\n");
    for (i = 0; i < p->pri.count; ++i) {
        if (!a380x_fpln_cms_leg_ok(&p->pri, i)) continue;
        len = prn_cat(buf, cap, len, "  %-8s", p->pri.el[i].ident);
        for (j = 0; j < 4; ++j) {
            float d, sp;
            int here;
            if (a380x_fpln_crz_wind(p, i, j, &d, &sp, &here))
                len = prn_cat(buf, cap, len, " FL%03.0f %03.0f/%03.0f", p->winds.crz_level_ft[j] / 100.0f, d, sp);
        }
        len = prn_cat(buf, cap, len, "\n");
    }
    len = prn_cat(buf, cap, len, "DESCENT WINDS\n");
    for (i = 0; i < A380X_FPLN_WIND_LEVELS; ++i) if (p->winds.des[i].valid)
        len = prn_cat(buf, cap, len, "  %6.0f FT  %03.0f/%03.0f\n", p->winds.des[i].alt_ft, p->winds.des[i].dir_true, p->winds.des[i].spd_kt);
    if (p->winds.altn_valid) prn_cat(buf, cap, len, "ALTERNATE WIND %03.0f/%03.0f\n", p->winds.altn_dir_true, p->winds.altn_spd_kt);
}

static void prn_to_report(MfdPageContext *ctx, char *buf, size_t cap)
{
    static const struct { A380XFmsField f; const char *n; double scale; } F[] = {
        {A380X_FMS_F_V1, "V1", 1}, {A380X_FMS_F_VR, "VR", 1}, {A380X_FMS_F_V2, "V2", 1}, {A380X_FMS_F_THR_RED, "THR RED ALT", 1},
        {A380X_FMS_F_ACC, "ACC ALT", 1}, {A380X_FMS_F_EO_ACC, "EO ACC ALT", 1}, {A380X_FMS_F_FLEX_TEMP, "FLEX TEMP", 1},
        {A380X_FMS_F_NOISE_END, "NOISE END ALT", 1}, {A380X_FMS_F_NOISE_SPD, "NOISE SPD", 1}, {A380X_FMS_F_NOISE_N1, "NOISE THR N1", 1}};
    size_t len = prn_cat(buf, cap, 0, "FM ACTIVE TAKE-OFF DATA\n");
    unsigned i;
    for (i = 0; i < sizeof F / sizeof F[0] && ctx->fms; ++i) {
        A380XFmsValue v = a380x_fms_get(ctx->fms, A380X_FMS_PLAN_ACTIVE, F[i].f);
        if (v.has && isfinite(v.v)) len = prn_cat(buf, cap, len, "%-14s %.0f\n", F[i].n, v.v * F[i].scale);
        else len = prn_cat(buf, cap, len, "%-14s ---\n", F[i].n);
    }
}

static void data_printer_page(MfdPageContext *ctx)
{
    static const char *const names[4] = {"PREFLIGHT REPORT", "INFLIGHT REPORT", "T.O DATA", "WIND DATA"};
    static const char *const files[4] = {"preflight_report", "inflight_report", "takeoff_data", "wind_data"};
    static char buf[16384];
    static char last[64];
    MfdUi *ui = ctx->ui;
    int i;
    fprev_text_top(ui, 384.0f, R(15), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_WHITE, "FM ACTIVE PRINT");
    for (i = 0; i < 4; ++i) {
        float y = R(80) + 90.0f * (float)i;
        fprev_text_c(ui, 60.0f, y + 25.0f, MFD_ANCHOR_LEFT, 24.0f, MFD_COL_WHITE, names[i]);
        if (a380x_mfd_fpln_star_button(ui, PRN_ID(1 + i), mfd_rect(540.0f, y, 200.0f, 0.0f), "PRINT", NULL, MFD_COL_AMBER, 0)) {
            buf[0] = 0;
            if (i == 0) prn_fpln_report(ctx, "FM ACTIVE PREFLIGHT REPORT", buf, sizeof buf);
            else if (i == 1) prn_fpln_report(ctx, "FM ACTIVE INFLIGHT REPORT", buf, sizeof buf);
            else if (i == 2) prn_to_report(ctx, buf, sizeof buf);
            else prn_wind_report(ctx, buf, sizeof buf);
            if (a380x_mfd_fpln_print(files[i], buf)) snprintf(last, sizeof last, "%s PRINTED", names[i]);
            else snprintf(last, sizeof last, "PRINTER NOT AVAIL");
        }
    }
    if (last[0]) fprev_text_top(ui, 384.0f, R(470), MFD_ANCHOR_CENTER, 22.0f, MFD_COL_GREEN, last);
    fprev_text_top(ui, 384.0f, R(520), MFD_ANCHOR_CENTER, 18.0f, MFD_COL_WHITE, "OUTPUT FOLDER: A380X-XP12_FMS_<REPORT>.TXT");
    if (mfd_button(ui, PRN_ID(90), mfd_rect(2.0f, FPREV_BOTTOM_Y, 111.0f, MFD_BUTTON_H), "RETURN", 0)) mfd_navigate_back(ctx);
}

/* ======================================================================================== */
/* Registration                                                                             */
/* ======================================================================================== */

void a380x_mfd_page_fpln_rev_register(void)
{
    const uint32_t f = MFD_PAGE_FMS | MFD_PAGE_TITLE_CATEGORY | MFD_PAGE_TMPY;
    mfd_register_page("fms/*/f-pln-departure", MFD_PAGE_ID_FPLN_DEPARTURE, "F-PLN/DEPARTURE", dep_page, f);
    mfd_register_page("fms/*/f-pln-arrival", MFD_PAGE_ID_FPLN_ARRIVAL, "F-PLN/ARRIVAL", arr_page, f);
    mfd_register_page("fms/*/f-pln-airways", MFD_PAGE_ID_FPLN_AIRWAYS, "F-PLN/AIRWAYS", awy_page, f);
    mfd_register_page("fms/*/f-pln-hold", MFD_PAGE_ID_FPLN_HOLD, "F-PLN/HOLD", hold_page, f);
    mfd_register_page("fms/*/f-pln-offset", MFD_PAGE_ID_FPLN_OFFSET, "F-PLN/OFFSET", offset_page, f);
    mfd_register_page("fms/*/f-pln-ll-xing", MFD_PAGE_ID_FPLN_LL_XING, "F-PLN/LL XING-TIME MKR", llx_page, f);
    mfd_register_page("fms/*/wind", MFD_PAGE_ID_WIND, "WIND", wind_page, f);   /* extra: clb, crz, des, history */
    mfd_register_page("fms/active/f-pln-closest-airports", MFD_PAGE_ID_CLOSEST, "F-PLN/CLOSEST AIRPORTS", closest_page, f);
    mfd_register_page("fms/active/f-pln-alternate", MFD_PAGE_ID_ALTERNATE, "F-PLN/ALTERNATE", alternate_page, f);
    mfd_register_page("fms/active/f-pln-equi-time-point", MFD_PAGE_ID_ETP, "F-PLN/EQUI-TIME POINT", etp_page, f);
    mfd_register_page("fms/data/waypoint", MFD_PAGE_ID_DATA_WPT, "WAYPOINT", data_wpt_page, MFD_PAGE_FMS | MFD_PAGE_TITLE_CATEGORY);
    mfd_register_page("fms/data/navaid", MFD_PAGE_ID_DATA_NAVAID, "NAVAID", data_navaid_page, MFD_PAGE_FMS | MFD_PAGE_TITLE_CATEGORY);
    mfd_register_page("fms/data/route", MFD_PAGE_ID_DATA_ROUTE, "ROUTE", data_route_page, MFD_PAGE_FMS | MFD_PAGE_TITLE_CATEGORY);
    mfd_register_page("fms/active/route-selection", MFD_PAGE_ID_RTE_SEL, "ROUTE SELECTION", rte_sel_page, MFD_PAGE_FMS | MFD_PAGE_TITLE_CATEGORY);
    mfd_register_page("fms/position/gnss", MFD_PAGE_ID_POSITION_GNSS, "GNSS", pos_gnss_page, MFD_PAGE_FMS | MFD_PAGE_TITLE_CATEGORY);
    mfd_register_page("fms/position/report", MFD_PAGE_ID_POSITION_REPORT, "REPORT", pos_report_page, MFD_PAGE_FMS | MFD_PAGE_TITLE_CATEGORY);
    mfd_register_page("fms/data/printer", MFD_PAGE_ID_DATA_PRINTER, "PRINTER", data_printer_page, MFD_PAGE_FMS | MFD_PAGE_TITLE_CATEGORY);
    mfd_register_page("fms/*/f-pln-vert-rev", MFD_PAGE_ID_FPLN_VERT_REV, "F-PLN/VERT REV", vrev_page, f);
    mfd_register_page("fms/active/f-pln-direct-to", MFD_PAGE_ID_FPLN_DIRECT_TO, "F-PLN/DIRECT-TO", dir_page, f);
    mfd_register_page("fms/active/f-pln-fix-info", MFD_PAGE_ID_FPLN_FIX_INFO, "F-PLN/FIX INFO", fix_page, f);
}
