/* SPDX-License-Identifier: GPL-3.0-or-later
 * Brake to vacate (BTV) and runway overrun warning / protection (ROW/ROP): XPLM-free core.
 *
 * Port of Project XWB 2.18.0 (Project_XWB.lua), Copyright (c) 2026 Geijapi28 / Jason R. and contributors, MIT licence
 * (full notice in docs/ATTRIBUTION.md): the apt.dat airport block (runways 100, taxi network 1201/1202), runway ends,
 * exit detection along the taxi network, the touchdown point behind the threshold, the runway condition, and the
 * BTV step: ARMED -> ENGAGED (ground spoilers + nose gear, or 5 s) -> brake as late as possible so the selected exit
 * is reached at 10 kt 50 m before it -> RELEASE -> DONE; a new exit when the selected one cannot be reached; ROW
 * (DRY/WET stop lines, RWY TOO SHORT below 200 ft) and ROP (maximum braking when even the hard deceleration does not
 * stop before the runway end; SET / KEEP MAX REVERSE; BRAKE MAX BRAKING when braking by hand).
 * X-Plane side: a380x_xwb_btv_adapter.inc. Tests: test_xwb_btv.c.
 */
#ifndef A380X_XWB_BTV_H
#define A380X_XWB_BTV_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define XWB_KT 0.514444
#define XWB_R_EARTH 6371000.0
#define XWB_D2R 0.017453292519943295
#define XWB_MAX_ENDS 32
#define XWB_MAX_EXITS 48
#define XWB_EXIT_PTS 42

/* ---- constants (Lua P / CFG) ------------------------------------------------------------------------------- */
typedef struct { double plan, max, hard; } XwbDecel;   /* m/s^2: braking starts at plan, limit max, re-plan above hard */
static const XwbDecel XWB_DRY = {1.5, 3.0, 3.8}, XWB_WET = {1.3, 2.0, 2.4}, XWB_CONT = {1.0, 1.5, 1.7};
#define XWB_FLARE_LOSS_KT 5.0      /* VAPP -> touchdown in the flare */
#define XWB_AIR_DIST_M 400.0       /* 50 ft point -> touchdown (ROW below 500 ft) */
#define XWB_BRAKE_DELAY_S 2.0      /* after touchdown before BTV may brake */
#define XWB_LEAD_M 50.0            /* exit speed 50 m before the exit */
#define XWB_KP 0.10
#define XWB_KI 0.20
#define XWB_PEDAL_PER_A 0.08
#define XWB_RATE_UP 0.4
#define XWB_RATE_DOWN 1.5
#define XWB_PILOT_MARGIN 0.25
#define XWB_V_EXIT_KT 10.0         /* exit speed, rapid and 90-degree exits alike */

static inline double xwb_clamp(double x, double a, double b) { return x < a ? a : x > b ? b : x; }

/* ---- geometry ------------------------------------------------------------------------------------------------ */
static inline void xwb_to_xy(double lat, double lon, double lat0, double lon0, double *x, double *y)
{
    *x = (lon - lon0) * XWB_D2R * XWB_R_EARTH * cos(lat0 * XWB_D2R);
    *y = (lat - lat0) * XWB_D2R * XWB_R_EARTH;
}
static inline double xwb_dist_m(double lat1, double lon1, double lat2, double lon2)
{
    double x, y;
    xwb_to_xy(lat2, lon2, lat1, lon1, &x, &y);
    return sqrt(x * x + y * y);
}
static inline double xwb_hdg_diff(double a, double b)
{
    double d = fmod(a - b, 360.0);
    if (d < 0) d += 360.0;
    if (d > 180.0) d -= 360.0;
    return fabs(d);
}

/* ---- airport (apt.dat block) --------------------------------------------------------------------------------- */
typedef struct { int id; double lat, lon; } XwbNode;
typedef struct { int a, b; unsigned char oneway, rwy; char name[16]; } XwbEdge;
typedef struct {
    char id[8], icao[8];
    double lat, lon, disp, width, len, ux, uy, hdg, tdd;
    int mark;
} XwbEnd;   /* one landing direction: threshold position, displaced threshold [m], unit vector along it */
typedef struct {
    char icao[8], name[64];
    double elev_ft;
    struct { char id[8]; double lat, lon, disp; int mark; } rwy[XWB_MAX_ENDS / 2][2];
    double rwy_width[XWB_MAX_ENDS / 2];
    int n_rwys;
    XwbNode *nodes; int n_nodes, cap_nodes, nodes_sorted;
    XwbEdge *edges; int n_edges, cap_edges;
    XwbEnd ends[XWB_MAX_ENDS]; int n_ends;
    int header;     /* the airport's own "1" row was read */
} XwbAirport;

static inline void xwb_apt_free(XwbAirport *a)
{
    free(a->nodes); free(a->edges);
    memset(a, 0, sizeof(*a));
}

static inline void xwb_copy(char *buf, size_t size, const char *line)   /* row prefix; tokens past it are unused */
{
    size_t n = strlen(line);
    if (n >= size) n = size - 1;
    memcpy(buf, line, n);
    buf[n] = 0;
}
static inline int xwb_tokens(char *line, char **t, int max)
{
    int k = 0;
    char *p = line;
    while (*p && k < max) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        t[k++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') ++p;
        if (*p) *p++ = 0;
    }
    return k;
}

/* The airport header row ("1 elev 0 0 ICAO name", also 16 / 17): its ICAO, or "" for any other row. */
static inline int xwb_header_icao(const char *line, char *icao, size_t size)
{
    char buf[256], *t[6];
    int k;
    xwb_copy(buf, sizeof(buf), line);
    k = xwb_tokens(buf, t, 6);
    if (k < 5 || (strcmp(t[0], "1") && strcmp(t[0], "16") && strcmp(t[0], "17"))) return 0;
    snprintf(icao, size, "%s", t[4]);
    return 1;
}

/* Feed one apt.dat row of the airport's block (starting with its header). Returns 1 when the block has ended (the
 * next airport's header or 99); the caller stops reading. Lua parse_airport_block, the BTV rows. */
static inline int xwb_apt_line(XwbAirport *a, const char *line)
{
    char buf[512], *t[32];
    int k;
    xwb_copy(buf, sizeof(buf), line);
    k = xwb_tokens(buf, t, 32);
    if (k == 0) return 0;
    if (!a->header) {
        if (k >= 5 && (!strcmp(t[0], "1") || !strcmp(t[0], "16") || !strcmp(t[0], "17"))) {
            const char *name = strstr(line, t[4]);
            a->header = 1;
            a->elev_ft = atof(t[1]);
            snprintf(a->icao, sizeof(a->icao), "%s", t[4]);
            if (name) {
                name += strlen(t[4]);
                while (*name == ' ' || *name == '\t') ++name;
                snprintf(a->name, sizeof(a->name), "%s", name);
                a->name[strcspn(a->name, "\r\n")] = 0;
            }
        }
        return 0;
    }
    if (!strcmp(t[0], "1") || !strcmp(t[0], "16") || !strcmp(t[0], "17") || !strcmp(t[0], "99")) return 1;
    if (!strcmp(t[0], "100") && k >= 23 && a->n_rwys < XWB_MAX_ENDS / 2) {
        int r = a->n_rwys, e;
        for (e = 0; e < 2; ++e) {
            int o = e ? 17 : 8;   /* end fields: id lat lon displaced blast markings */
            snprintf(a->rwy[r][e].id, sizeof(a->rwy[r][e].id), "%s", t[o]);
            a->rwy[r][e].lat = atof(t[o + 1]); a->rwy[r][e].lon = atof(t[o + 2]);
            a->rwy[r][e].disp = atof(t[o + 3]); a->rwy[r][e].mark = atoi(t[o + 5]);
        }
        a->rwy_width[r] = k > 1 ? atof(t[1]) : 45.0;
        if (!(a->rwy_width[r] > 0)) a->rwy_width[r] = 45.0;
        a->n_rwys++;
    } else if (!strcmp(t[0], "1201") && k >= 5) {
        if (a->n_nodes == a->cap_nodes) {
            int cap = a->cap_nodes ? a->cap_nodes * 2 : 1024;
            XwbNode *n = (XwbNode *)realloc(a->nodes, (size_t)cap * sizeof(*n));
            if (!n) return 0;
            a->nodes = n; a->cap_nodes = cap;
        }
        a->nodes[a->n_nodes].lat = atof(t[1]); a->nodes[a->n_nodes].lon = atof(t[2]);
        a->nodes[a->n_nodes].id = atoi(t[4]);
        a->n_nodes++; a->nodes_sorted = 0;
    } else if (!strcmp(t[0], "1202") && k >= 3) {
        XwbEdge *e;
        if (a->n_edges == a->cap_edges) {
            int cap = a->cap_edges ? a->cap_edges * 2 : 1024;
            XwbEdge *n = (XwbEdge *)realloc(a->edges, (size_t)cap * sizeof(*n));
            if (!n) return 0;
            a->edges = n; a->cap_edges = cap;
        }
        e = &a->edges[a->n_edges++];
        memset(e, 0, sizeof(*e));
        e->a = atoi(t[1]); e->b = atoi(t[2]);
        e->oneway = k >= 4 && !strcmp(t[3], "oneway");
        e->rwy = k >= 5 && !strncmp(t[4], "runway", 6);
        if (k >= 6) {   /* the name is the rest of the row */
            int i; size_t used = 0;
            for (i = 5; i < k && used + 1 < sizeof(e->name); ++i)
                used += (size_t)snprintf(e->name + used, sizeof(e->name) - used, "%s%s", i > 5 ? " " : "", t[i]);
        }
    }
    return 0;
}

static inline int xwb_node_cmp(const void *x, const void *y)
{
    int a = ((const XwbNode *)x)->id, b = ((const XwbNode *)y)->id;
    return a < b ? -1 : a > b;
}
static inline int xwb_node_index(const XwbAirport *a, int id)
{
    int lo = 0, hi = a->n_nodes - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (a->nodes[m].id == id) return m;
        if (a->nodes[m].id < id) lo = m + 1; else hi = m - 1;
    }
    return -1;
}

/* After the block: both landing directions of every runway (Lua prepare_runway_ends). */
static inline void xwb_apt_finish(XwbAirport *a)
{
    int r, k;
    if (a->n_nodes && !a->nodes_sorted) { qsort(a->nodes, (size_t)a->n_nodes, sizeof(*a->nodes), xwb_node_cmp); a->nodes_sorted = 1; }
    a->n_ends = 0;
    for (r = 0; r < a->n_rwys; ++r)
        for (k = 0; k < 2 && a->n_ends < XWB_MAX_ENDS; ++k) {
            double x, y, L;
            XwbEnd *E = &a->ends[a->n_ends];
            xwb_to_xy(a->rwy[r][1 - k].lat, a->rwy[r][1 - k].lon, a->rwy[r][k].lat, a->rwy[r][k].lon, &x, &y);
            L = sqrt(x * x + y * y);
            if (!(L > 100.0)) continue;
            memset(E, 0, sizeof(*E));
            snprintf(E->id, sizeof(E->id), "%s", a->rwy[r][k].id);
            memcpy(E->icao, a->icao, sizeof(E->icao));
            E->lat = a->rwy[r][k].lat; E->lon = a->rwy[r][k].lon; E->disp = a->rwy[r][k].disp;
            E->mark = a->rwy[r][k].mark; E->width = a->rwy_width[r];
            E->len = L; E->ux = x / L; E->uy = y / L;
            E->hdg = fmod(atan2(x, y) / XWB_D2R + 360.0, 360.0);
            a->n_ends++;
        }
}

/* "7L" / "07L" / " 25C" -> "07L" (Lua FMS.norm) */
static inline void xwb_norm_rwy(const char *id, char *out, size_t size)
{
    char buf[8];
    int i = 0, j = 0, num;
    for (; id && id[i] && j < 7; ++i) if (id[i] != ' ') buf[j++] = (char)(id[i] >= 'a' && id[i] <= 'z' ? id[i] - 32 : id[i]);
    buf[j] = 0;
    if (buf[0] >= '0' && buf[0] <= '9') {
        char side = 0;
        num = atoi(buf);
        for (i = 0; buf[i] >= '0' && buf[i] <= '9'; ++i) {}
        if (buf[i] == 'L' || buf[i] == 'C' || buf[i] == 'R') side = buf[i];
        if (side) snprintf(out, size, "%02d%c", num, side); else snprintf(out, size, "%02d", num);
    } else snprintf(out, size, "%s", buf);
}
static const XwbEnd *xwb_find_end(const XwbAirport *a, const char *id)
{
    char want[16], have[16];
    int i;
    xwb_norm_rwy(id, want, sizeof(want));
    for (i = 0; i < a->n_ends; ++i) {
        xwb_norm_rwy(a->ends[i].id, have, sizeof(have));
        if (!strcmp(want, have)) return &a->ends[i];
    }
    return NULL;
}

/* Position along (s) and across (d, left positive) a runway end */
static inline void xwb_rwy_sd(const XwbEnd *E, double lat, double lon, double *s, double *d)
{
    double x, y;
    xwb_to_xy(lat, lon, E->lat, E->lon, &x, &y);
    *s = x * E->ux + y * E->uy;
    *d = E->ux * y - E->uy * x;
}

/* The runway end the aircraft is lined up with (Lua auto_airport_and_runway): ahead of its end within 30 km, track
 * within 20 degrees, inside a funnel 600 m + 6 % wide; the closest to the centreline. */
static inline const XwbEnd *xwb_aligned_end(const XwbAirport *a, double lat, double lon, double track)
{
    const XwbEnd *best = NULL;
    double bd = 1e9;
    int i;
    for (i = 0; i < a->n_ends; ++i) {
        double s, d;
        xwb_rwy_sd(&a->ends[i], lat, lon, &s, &d);
        if (s > -30000 && s < a->ends[i].len && xwb_hdg_diff(track, a->ends[i].hdg) < 20 && fabs(d) < 600 + 0.06 * fabs(s)
            && fabs(d) < bd) { best = &a->ends[i]; bd = fabs(d); }
    }
    return best;
}

/* Touchdown point behind the landing threshold [m] = end of the aiming point marking (Lua P.tdd):
 * FAA (K/P/C, not ICAO markings): 311 m + 46 m; otherwise by landing distance: <800 m 150+30, <1200 250+45,
 * <2400 300+45, else 400+60; at most 40 % of the landing distance. */
static inline double xwb_tdd(const XwbEnd *E)
{
    double lda, a0, al;
    int faa;
    if (!E) return 450.0;
    lda = E->len - E->disp;
    faa = (E->icao[0] == 'K' || E->icao[0] == 'P' || E->icao[0] == 'C') && E->mark != 4 && E->mark != 5;
    if (faa && lda >= 1300) { a0 = 311; al = 46; }
    else if (lda < 800) { a0 = 150; al = 30; }
    else if (lda < 1200) { a0 = 250; al = 45; }
    else if (lda < 2400) { a0 = 300; al = 45; }
    else { a0 = 400; al = 60; }
    return fmin(a0 + al, lda * 0.4);
}

/* ---- exits (Lua compute_exits_net) --------------------------------------------------------------------------- */
typedef struct { double s, d; } XwbPt;
typedef struct {
    char name[16], side[3];
    double s, ang, dist, t0, plen;   /* s: where the exit leaves the runway centreline area; dist: from the threshold */
    int ret, too_short;               /* rapid exit (< 60 degrees); not reachable even at max deceleration */
    int n_pts; XwbPt pts[XWB_EXIT_PTS];
} XwbExit;

typedef struct { double s, d; int inside, valid; } XwbSd;

static inline int xwb_exit_cmp(const void *x, const void *y)
{
    double a = ((const XwbExit *)x)->s, b = ((const XwbExit *)y)->s;
    return a < b ? -1 : a > b;
}

/* The exits of runway end E, sorted along it; returns the count. */
static inline int xwb_compute_exits(const XwbAirport *a, const XwbEnd *E, XwbExit *out, int max)
{
    int n = a->n_nodes, i, count = 0, res = 0;
    double inner = fmax(E->width * 0.5, 18.0), hw = E->width / 2.0;
    XwbSd *sd;
    int *deg, *start, *adj, *names_at;
    XwbExit *raw;
    if (!n || !a->n_edges || !a->nodes_sorted) return 0;
    sd = (XwbSd *)calloc((size_t)n, sizeof(*sd));
    deg = (int *)calloc((size_t)n + 1, sizeof(int));
    start = (int *)calloc((size_t)n + 1, sizeof(int));
    adj = (int *)malloc(sizeof(int) * (size_t)(2 * a->n_edges + 1));
    names_at = (int *)malloc(sizeof(int) * (size_t)n);
    raw = (XwbExit *)calloc(256, sizeof(*raw));
    if (!sd || !deg || !start || !adj || !names_at || !raw) goto done;
    for (i = 0; i < n; ++i) {
        xwb_rwy_sd(E, a->nodes[i].lat, a->nodes[i].lon, &sd[i].s, &sd[i].d);
        sd[i].inside = fabs(sd[i].d) < inner && sd[i].s > -30 && sd[i].s < E->len + 30;
        sd[i].valid = 1;
        names_at[i] = -1;
    }
    /* adjacency of the taxi (not runway) edges, by node index */
    for (i = 0; i < a->n_edges; ++i) {
        int ia, ib;
        if (a->edges[i].rwy) continue;
        ia = xwb_node_index(a, a->edges[i].a); ib = xwb_node_index(a, a->edges[i].b);
        if (ia < 0 || ib < 0) continue;
        deg[ia]++; deg[ib]++;
    }
    for (i = 0; i < n; ++i) start[i + 1] = start[i] + deg[i];
    for (i = 0; i < n; ++i) deg[i] = 0;
    for (i = 0; i < a->n_edges; ++i) {
        int ia, ib;
        if (a->edges[i].rwy) continue;
        ia = xwb_node_index(a, a->edges[i].a); ib = xwb_node_index(a, a->edges[i].b);
        if (ia < 0 || ib < 0) continue;
        adj[start[ia] + deg[ia]++] = i;
        adj[start[ib] + deg[ib]++] = i;
    }
    /* names at the outer node for unnamed edges: the first named taxi edge at that node */
    for (i = 0; i < a->n_edges; ++i) {
        int ia, ib;
        if (!a->edges[i].name[0] || a->edges[i].rwy) continue;
        ia = xwb_node_index(a, a->edges[i].a); ib = xwb_node_index(a, a->edges[i].b);
        if (ia >= 0 && names_at[ia] < 0) names_at[ia] = i;
        if (ib >= 0 && names_at[ib] < 0) names_at[ib] = i;
    }
    for (i = 0; i < a->n_edges && count < 256; ++i) {
        const XwbEdge *e = &a->edges[i];
        int ia, ib, inn, out_i;
        if (e->rwy) continue;
        ia = xwb_node_index(a, e->a); ib = xwb_node_index(a, e->b);
        if (ia < 0 || ib < 0 || sd[ia].inside == sd[ib].inside) continue;
        inn = sd[ia].inside ? ia : ib; out_i = sd[ia].inside ? ib : ia;
        if (e->oneway && sd[ib].inside) continue;   /* one-way edges only away from the runway */
        {
            double ds = sd[out_i].s - sd[inn].s, dd = sd[out_i].d - sd[inn].d;
            double ang = atan2(fabs(dd), ds) / XWB_D2R, L = sqrt(ds * ds + dd * dd), total;
            const char *name;
            XwbExit *x;
            int prev, cur, step;
            if (ang > 115.0) continue;
            name = e->name[0] ? e->name : names_at[out_i] >= 0 ? a->edges[names_at[out_i]].name : "--";
            x = &raw[count++];
            snprintf(x->name, sizeof(x->name), "%s", name);
            x->s = sd[inn].s; x->ang = ang; x->ret = ang < 60.0;
            snprintf(x->side, sizeof(x->side), "%s", dd > 0 ? "L" : "R");
            /* follow the exit's centreline along the same taxiway (at most ~600 m) */
            x->pts[0].s = sd[inn].s; x->pts[0].d = sd[inn].d;
            x->pts[1].s = sd[out_i].s; x->pts[1].d = sd[out_i].d;
            x->n_pts = 2;
            total = L;
            if (L > 0) { ds /= L; dd /= L; }
            prev = inn; cur = out_i;
            for (step = 0; step < 40 && total <= 600.0 && x->n_pts < XWB_EXIT_PTS; ++step) {
                int j, best = -1;
                double bscore = -2.0;
                for (j = start[cur]; j < start[cur + 1]; ++j) {
                    const XwbEdge *f = &a->edges[adj[j]];
                    int nx = xwb_node_index(a, f->a == a->nodes[cur].id ? f->b : f->a);
                    double cs, cd, cl, cosang;
                    int ok;
                    if (nx < 0 || nx == prev || sd[nx].inside) continue;
                    cs = sd[nx].s - sd[cur].s; cd = sd[nx].d - sd[cur].d;
                    cl = sqrt(cs * cs + cd * cd);
                    if (!(cl > 0.5)) continue;
                    cosang = (cs * ds + cd * dd) / cl;
                    if (strcmp(name, "--")) ok = !strcmp(f->name, name) && cosang > 0.2;
                    else ok = cosang > 0.7 && total < 200.0;
                    if (ok && cosang > bscore) { best = nx; bscore = cosang; }
                }
                if (best < 0) break;
                {
                    double cs = sd[best].s - sd[cur].s, cd = sd[best].d - sd[cur].d, cl = sqrt(cs * cs + cd * cd);
                    x->pts[x->n_pts].s = sd[best].s; x->pts[x->n_pts].d = sd[best].d; x->n_pts++;
                    total += cl; ds = cs / cl; dd = cd / cl;
                    prev = cur; cur = best;
                }
            }
        }
    }
    qsort(raw, (size_t)count, sizeof(*raw), xwb_exit_cmp);
    /* duplicates: the same taxiway on both sides within 60 m is one exit ("LR") */
    for (i = 0; i < count; ++i) {
        XwbExit *x = &raw[i], *last = res ? &out[res - 1] : NULL;
        if (last && !strcmp(last->name, x->name) && fabs(x->s - last->s) < 60.0) {
            if (strcmp(x->side, last->side)) snprintf(last->side, sizeof(last->side), "LR");
            if (x->ang < last->ang) { last->ang = x->ang; last->ret = x->ret; }
        } else if (x->s - E->disp >= 400.0 && x->s <= E->len + 10.0 && res < max) {
            out[res++] = *x;
        }
    }
    for (i = 0; i < res; ++i) {   /* distance from the threshold; t0 = where the path leaves the runway half width */
        XwbExit *x = &out[i];
        int p;
        double cum = 0.0;
        x->dist = x->s - E->disp;
        x->t0 = -1.0;
        for (p = 1; p < x->n_pts; ++p) {
            double l = hypot(x->pts[p].s - x->pts[p - 1].s, x->pts[p].d - x->pts[p - 1].d);
            if (x->t0 < 0 && fabs(x->pts[p].d) >= hw) {
                double da = fabs(x->pts[p - 1].d), db = fabs(x->pts[p].d);
                double f = db > da ? xwb_clamp((hw - da) / (db - da), 0, 1) : 0;
                x->t0 = cum + f * l;
            }
            cum += l;
        }
        x->plen = cum;
        if (x->t0 < 0) x->t0 = 0;
    }
done:
    free(sd); free(deg); free(start); free(adj); free(names_at); free(raw);
    return res;
}

/* ---- runway condition (Lua rwy_cond_auto / P.RWYC) ----------------------------------------------------------- */
/* code: 0 AUTO (from X-Plane's runway friction), else the landing performance code 6 DRY .. 1 POOR */
static inline XwbDecel xwb_condition(int code, double xp_friction, const char **name)
{
    static const XwbDecel gm = {1.15, 1.75, 2.05}, mp = {0.85, 1.25, 1.45}, po = {0.7, 1.0, 1.2};
    const char *n;
    XwbDecel c;
    switch (code) {
    case 6: n = "DRY"; c = XWB_DRY; break;
    case 5: n = "GOOD"; c = XWB_WET; break;
    case 4: n = "GOOD/MED"; c = gm; break;
    case 3: n = "MEDIUM"; c = XWB_CONT; break;
    case 2: n = "MED/POOR"; c = mp; break;
    case 1: n = "POOR"; c = po; break;
    default:   /* X-Plane 12 sim/weather/aircraft/runway_friction: 0 dry, 1.. wet, 4.. contaminated */
        if (xp_friction >= 4) { n = "CONTAMINATED"; c = XWB_CONT; }
        else if (xp_friction >= 1) { n = "WET"; c = XWB_WET; }
        else { n = "DRY"; c = XWB_DRY; }
    }
    if (name) *name = n;
    return c;
}

/* ---- BTV / ROW / ROP ----------------------------------------------------------------------------------------- */
enum { XWB_OFF = 0, XWB_ARMED, XWB_ENGAGED, XWB_RELEASE, XWB_DONE };
enum { XWB_SAY_NONE = 0, XWB_SAY_RWY_TOO_SHORT, XWB_SAY_SET_MAX_REVERSE, XWB_SAY_KEEP_MAX_REVERSE,
       XWB_SAY_BRAKE_MAX_BRAKING, XWB_SAY_AUTO_BRAKE_OFF };

typedef struct {
    double dt, now;                 /* s */
    double gs;                      /* ground speed m/s */
    double lat, lon, ra_ft, elev_m, track_deg, vs_mps;
    int main_gnd, nose_gnd;
    double spoiler_deg;             /* largest ground spoiler deflection, NAN if unknown */
    double crew_pedal;              /* 0..1, the crew's own pedal input */
    int brake_cmd;                  /* X-Plane brake command (key B) this step */
    double thr;                     /* thrust lever forward ratio 0..1 (largest) */
    double rev[2];                  /* reverser deployment 0..1, the two reverser engines */
    int arm_request;                /* AUTO BRK selector at BTV */
    int autobrake_set;              /* LO..HI armed (ROP without BTV) */
    int rwycc;                      /* 0 AUTO, 1..6 */
    double friction;                /* X-Plane runway friction (AUTO) */
    double vapp_kt;                 /* NAN if unknown */
    double mass_kg, oat_c, wind_dir_true, wind_kt;
    double apt_elev_ft;
} XwbBtvIn;

typedef struct {
    int mode;
    /* selection */
    const XwbEnd *rwy;
    XwbExit exits[XWB_MAX_EXITS]; int n_exits;
    int exit_idx;                   /* -1 none */
    double manual_dist;             /* m from the threshold, 0 none */
    int rec_idx;
    /* target during the roll-out */
    int has_target; double t_s, t_ve; char t_name[16];
    /* controller */
    double pedal, integ, a_cmd, a_meas, a_req, v_prev, t_td, air_time, gnd_time;
    int braking, was_air, v_prev_ok, ldg, gs_seen, have_t_gs; double t_gs;
    int ga_low;
    int latched;                    /* disconnected / done: no re-arm until the selector leaves BTV */
    const XwbEnd *snap_rwy; int snap_exit; double snap_dist;
    double v_est;
    /* ROW / ROP */
    int row;                        /* 0 none, 1 wet, 2 dry */
    int row_on, row_rt;
    double row_td, row_v, row_dry_s, row_wet_s;
    int rop, rop_70, kmr, kmr_pending, mrop;   /* mrop: 0, 1 brake, 2 reverse, 3 ok */
    int abrop, abrop_done, abrop_rel, mrop_70;
    /* outputs for the step */
    int say;                        /* one aural per step */
    double say_free_at;
    int disconnected;               /* the crew disconnected BTV this step (AUTO BRK OFF) */
    int write;                      /* 1 = the brakes are ours this step (pedal) */
    char msg[48];
    double msg_t;
} XwbBtv;

static inline void xwb_btv_init(XwbBtv *b)
{
    memset(b, 0, sizeof(*b));
    b->exit_idx = b->rec_idx = -1;
    b->v_est = 72.0;
}

static inline void xwb_msg(XwbBtv *b, const XwbBtvIn *in, const char *m)
{
    snprintf(b->msg, sizeof(b->msg), "%s", m);
    b->msg_t = in->now;
}

static inline double xwb_a_required(double v, double ve, double D)
{
    if (D <= 1.0) return 99.0;
    return fmax(0.0, (v * v - ve * ve) / (2.0 * D));
}

/* Select the landing runway end (Lua select_runway): its exits, nothing selected. */
static inline void xwb_btv_select_runway(XwbBtv *b, const XwbAirport *a, const XwbEnd *E)
{
    b->rwy = E;
    b->n_exits = E ? xwb_compute_exits(a, E, b->exits, XWB_MAX_EXITS) : 0;
    b->exit_idx = -1; b->manual_dist = 0.0; b->rec_idx = -1;
}

/* Rate the exits for the estimated touchdown speed: too short at max deceleration; the first at plan deceleration
 * is recommended (Lua rate_exits). */
static inline void xwb_rate_exits(XwbBtv *b, XwbDecel c)
{
    int i;
    double v = b->v_est, td = xwb_tdd(b->rwy), ve = XWB_V_EXIT_KT * XWB_KT;
    b->rec_idx = -1;
    for (i = 0; i < b->n_exits; ++i) {
        XwbExit *x = &b->exits[i];
        double need_max = td + (v * v - ve * ve) / (2 * c.max), need_nom = td + (v * v - ve * ve) / (2 * c.plan);
        x->too_short = x->dist < need_max;
        if (b->rec_idx < 0 && x->dist >= need_nom) b->rec_idx = i;
    }
}

static inline void xwb_target_from_exit(XwbBtv *b, int i)
{
    b->has_target = 1;
    b->t_s = b->exits[i].s - XWB_LEAD_M;
    b->t_ve = XWB_V_EXIT_KT * XWB_KT;
    snprintf(b->t_name, sizeof(b->t_name), "%s", b->exits[i].name);
}
static inline void xwb_make_target(XwbBtv *b)
{
    b->has_target = 0;
    if (b->manual_dist > 0) {
        b->has_target = 1;
        b->t_s = b->rwy->disp + b->manual_dist;
        b->t_ve = XWB_V_EXIT_KT * XWB_KT;
        snprintf(b->t_name, sizeof(b->t_name), "%.0f M", b->manual_dist);
    } else if (b->exit_idx >= 0) {
        xwb_target_from_exit(b, b->exit_idx);
    }
}
/* The target cannot be reached: the next exit that can, else the runway end (Lua retarget). */
static inline void xwb_retarget(XwbBtv *b, double v, double s, double amax)
{
    int i;
    double from = b->has_target ? b->t_s + XWB_LEAD_M : s;
    for (i = 0; i < b->n_exits; ++i)
        if (b->exits[i].s > from + 1.0) {
            double ts = b->exits[i].s - XWB_LEAD_M;
            if (xwb_a_required(v, XWB_V_EXIT_KT * XWB_KT, ts - s) <= amax) { xwb_target_from_exit(b, i); return; }
        }
    b->has_target = 1;
    b->t_s = b->rwy->len - 150.0; b->t_ve = 1.5;
    snprintf(b->t_name, sizeof(b->t_name), "RWY END");
}

static inline int xwb_armable(const XwbBtv *b) { return b->rwy && (b->exit_idx >= 0 || b->manual_dist > 0); }

/* True / indicated speed ratio at the airport (Lua P.tas_ratio) */
static inline double xwb_tas_ratio(const XwbBtvIn *in)
{
    double h = in->apt_elev_ft * 0.3048, t = xwb_clamp(in->oat_c + 0.0065 * (in->elev_m - h), -50, 55);
    double p = 101325.0 * pow(1.0 - 2.25577e-5 * xwb_clamp(h, -400, 4500), 5.25588), rho = p / (287.05 * (t + 273.15));
    return xwb_clamp(sqrt(1.225 / rho), 0.9, 1.35);
}

/* ROW stop points dry / wet along the runway (Lua S.row_stops) */
static inline void xwb_row_stops(XwbBtv *b, const XwbBtvIn *in, double *dry, double *wet)
{
    const XwbEnd *E = b->rwy;
    double v = b->v_est, td = E->disp + xwb_tdd(E), s, d;
    b->row_rt = 0;
    if (in->main_gnd && b->air_time == 0 && in->gs > 20 * XWB_KT) {
        xwb_rwy_sd(E, in->lat, in->lon, &s, &d);
        if (s > -100 && s < E->len) { v = in->gs; td = s; b->row_rt = 1; }
    } else if (b->air_time > 2 && in->ra_ft < 500) {
        double h = in->ra_ft * 0.3048;
        xwb_rwy_sd(E, in->lat, in->lon, &s, &d);
        v = fmax(in->gs - XWB_FLARE_LOSS_KT * XWB_KT, 30 * XWB_KT);
        td = fmax(td, s + fmax(h - 15, 0) / tan(3 * XWB_D2R) + XWB_AIR_DIST_M);
        b->row_rt = 1;
    }
    b->row_td = td; b->row_v = v;
    *dry = td + v * v / (2 * XWB_DRY.max);
    *wet = td + v * v / (2 * XWB_WET.max);
}

static inline void xwb_say(XwbBtv *b, const XwbBtvIn *in, int what, double gap)
{
    if (b->say || in->now < b->say_free_at + gap) return;
    b->say = what;
    b->say_free_at = in->now + 2.0;   /* a callout lasts about 2 s */
}

static inline void xwb_disconnect(XwbBtv *b, const XwbBtvIn *in, const char *reason)
{
    if (!strstr(reason, "LIFT OFF")) { b->disconnected = 1; b->say = XWB_SAY_NONE; xwb_say(b, in, XWB_SAY_AUTO_BRAKE_OFF, -2.0); }
    b->rop = 0;
    b->pedal = b->integ = 0; b->braking = 0;
    b->mode = XWB_OFF;
    b->has_target = 0;
    b->latched = 1;
    xwb_msg(b, in, reason);
}

/* One step (Lua btv_step without the airport loading). b->write / b->pedal: the brake demand when ours. */
static inline void xwb_btv_step(XwbBtv *b, const XwbBtvIn *in)
{
    double v = in->gs, dt = in->dt, air0 = b->air_time, s = 0, d = 0;
    int mg = in->main_gnd, airborne;
    const char *cname;
    XwbDecel c = xwb_condition(in->rwycc, in->friction, &cname);
    b->say = XWB_SAY_NONE; b->disconnected = 0; b->write = 0;
    if (!(dt > 0) || dt > 0.5) { b->v_prev = v; b->v_prev_ok = 1; return; }
    if (b->v_prev_ok) b->a_meas += ((b->v_prev - v) / dt - b->a_meas) * xwb_clamp(dt / (0.3 + dt), 0, 1);
    b->v_prev = v; b->v_prev_ok = 1;
    if (mg) { b->gnd_time += dt; b->air_time = 0; } else { b->air_time += dt; b->gnd_time = 0; }
    airborne = b->air_time > 2;
    if (mg && air0 > 10) { b->ldg = 1; b->t_td = in->now; }
    if (b->ldg && (v < 20 * XWB_KT || b->air_time > 5 || (in->thr > 0.7 && in->rev[0] < 0.1))) b->ldg = 0;
    /* touchdown speed estimate: VAPP - flare loss as true speed - head wind; else from the ground speed */
    if (!isnan(in->vapp_kt) && in->vapp_kt > 0) {
        double hw = 0;
        if (b->rwy && airborne && in->ra_ft < 5000)
            hw = in->wind_kt * cos((in->wind_dir_true - b->rwy->hdg) * XWB_D2R);
        b->v_est = xwb_clamp(((in->vapp_kt - XWB_FLARE_LOSS_KT) * xwb_tas_ratio(in) - hw) * XWB_KT, 35, 100);
    } else if (airborne && in->ra_ft < 3000) b->v_est = xwb_clamp(v, 55, 85);
    else if (in->mass_kg > 60000 && airborne) b->v_est = xwb_clamp(140 * sqrt(in->mass_kg / 380000.0), 115, 155) * XWB_KT;
    if (b->rwy) xwb_rate_exits(b, c);

    if (b->mode == XWB_OFF || b->mode == XWB_DONE) {
        if (b->mode == XWB_DONE && in->now - b->msg_t > 5) b->mode = XWB_OFF;
        if (!in->arm_request) b->latched = 0;
        if (b->mode == XWB_OFF && in->arm_request && !b->latched && xwb_armable(b)) {
            b->mode = XWB_ARMED;
            b->was_air = airborne;
            b->snap_rwy = b->rwy; b->snap_exit = b->exit_idx; b->snap_dist = b->manual_dist;
            b->have_t_gs = 0; b->gs_seen = 0; b->ga_low = 0;
        }
    } else if (b->mode == XWB_ARMED) {
        int arm = in->arm_request && xwb_armable(b);
        if (arm && (b->snap_rwy != b->rwy || b->snap_exit != b->exit_idx || b->snap_dist != b->manual_dist)) {
            arm = 0; xwb_msg(b, in, "BTV DISARMED");
        }
        /* go-around below 600 ft: disarmed once above 600 ft again */
        if (arm && airborne) {
            double h = fmin(in->ra_ft, in->elev_m / 0.3048 - in->apt_elev_ft);
            if (h < 600) b->ga_low = 1;
            else if (b->ga_low) { arm = 0; b->ga_low = 0; xwb_msg(b, in, "BTV DISARMED - GO AROUND"); }
        }
        if (!arm) b->mode = XWB_OFF;
        else {
            if (airborne) { b->was_air = 1; b->have_t_gs = 0; b->gs_seen = 0; }
            /* ground spoilers out (> 20 degrees); without spoiler data 1.5 s (3 s) after the main gear */
            if (b->was_air && mg && !b->have_t_gs) {
                double sp = in->spoiler_deg;
                if (!isnan(sp) && sp > 20) { b->have_t_gs = 1; b->t_gs = in->now; b->gs_seen = 1; }
                else if (b->gnd_time > ((!isnan(sp) && sp > 2) ? 3.0 : 1.5)) { b->have_t_gs = 1; b->t_gs = in->now; }
            }
            /* BTV active with the ground spoilers once the nose gear is down, else 5 s later */
            if (b->was_air && mg && b->have_t_gs && (in->nose_gnd || in->now - b->t_gs >= 5) && v > 40 * XWB_KT) {
                xwb_rwy_sd(b->rwy, in->lat, in->lon, &s, &d);
                if (fabs(d) < b->rwy->width * 0.5 + 25 && s > -50 && s < b->rwy->len) {
                    double a;
                    b->mode = XWB_ENGAGED; b->t_td = in->now; b->was_air = 0;
                    xwb_make_target(b);
                    b->braking = 0; b->integ = b->pedal = b->a_cmd = 0;
                    a = xwb_a_required(v, b->t_ve, b->t_s - s);
                    if (a > c.hard + 0.1) { xwb_retarget(b, v, s, c.hard); xwb_msg(b, in, "BTV: EXIT NOT REACHABLE"); }
                    else xwb_msg(b, in, "BTV ACTIVE");
                } else {
                    b->was_air = 0;
                    xwb_msg(b, in, "BTV: NOT LANDED ON RWY");
                }
            }
        }
    } else if (b->mode == XWB_ENGAGED) {
        double D, a_req;
        int rop;
        if (b->gs_seen && mg && v > 15 * XWB_KT && !isnan(in->spoiler_deg) && in->spoiler_deg < 5) { xwb_disconnect(b, in, "BTV DISCONNECT - SPOILERS"); return; }
        if (in->crew_pedal > b->pedal + XWB_PILOT_MARGIN && in->crew_pedal > 0.3) { xwb_disconnect(b, in, "BTV DISCONNECT - PEDALS"); return; }
        if (in->brake_cmd) { xwb_disconnect(b, in, "BTV DISCONNECT - BRAKES"); return; }
        if (!in->arm_request) { xwb_disconnect(b, in, "BTV DISCONNECT"); return; }
        if (in->thr > 0.7 && in->rev[0] < 0.1) { xwb_disconnect(b, in, "BTV DISCONNECT - THRUST"); return; }
        if (b->air_time > 4 && in->ra_ft > 50) { xwb_disconnect(b, in, "BTV DISCONNECT - LIFT OFF"); return; }
        xwb_rwy_sd(b->rwy, in->lat, in->lon, &s, &d);
        D = b->t_s - s;
        a_req = xwb_a_required(v, b->t_ve, D);
        b->a_req = a_req;
        /* ROP: not even the hard deceleration stops before the runway end -> maximum braking */
        rop = mg && v > 5 * XWB_KT && s + v * v / (2 * c.hard) > b->rwy->len;
        if (rop && !b->rop) { b->rop_70 = v > 70 * XWB_KT; b->kmr = 0; xwb_msg(b, in, "ROP: MAX BRAKING"); }
        else if (!rop && b->rop) { b->integ = b->pedal; xwb_msg(b, in, "ROP: BTV BRAKING"); }
        b->rop = rop;
        if (rop) {
            int rv = in->rev[0] >= 0.9 && in->rev[1] >= 0.9;
            if (b->rop_70 && v <= 70 * XWB_KT) { b->rop_70 = 0; b->kmr_pending = b->kmr = 1; }
            if (!rv && !b->kmr_pending) xwb_say(b, in, XWB_SAY_SET_MAX_REVERSE, 0.3);
        }
        if ((v <= b->t_ve + 0.3 || D < -40) && !rop) {
            b->mode = XWB_RELEASE;
            xwb_msg(b, in, v <= b->t_ve + 0.5 ? "BTV: EXIT SPEED REACHED" : "BTV: EXIT PASSED");
        } else {
            double t_since = in->now - b->t_td;
            if (mg && a_req > c.hard + 0.1 && b->manual_dist <= 0 && D > 150 && v > b->t_ve + 10 * XWB_KT) {
                char before[16];
                snprintf(before, sizeof(before), "%s", b->t_name);
                xwb_retarget(b, v, s, c.hard);
                if (strcmp(before, b->t_name)) {
                    xwb_msg(b, in, "BTV: NEW EXIT");
                    D = b->t_s - s; a_req = xwb_a_required(v, b->t_ve, D);
                }
            }
            if (mg && !b->braking && ((t_since >= XWB_BRAKE_DELAY_S && a_req >= c.plan) || (t_since >= 0.8 && a_req >= c.max * 0.85))) {
                b->braking = 1;
                b->integ = xwb_clamp((a_req - b->a_meas) * XWB_PEDAL_PER_A, 0, 1);
            }
            if (b->braking && !mg) b->pedal = fmax(0, b->pedal - XWB_RATE_DOWN * dt);   /* bounce: release */
            else if (b->braking) {
                double err, want;
                if (D > 40 || b->a_cmd == 0) b->a_cmd = xwb_clamp(a_req, 0, c.hard);
                err = b->a_cmd - b->a_meas;
                if (b->a_meas > c.hard + 0.3) err = fmin(err, -2);
                b->integ = xwb_clamp(b->integ + XWB_KI * err * dt, 0, 1);
                want = xwb_clamp(b->integ + XWB_KP * err, 0, 1);
                if (want > b->pedal) b->pedal = fmin(want, b->pedal + XWB_RATE_UP * dt);
                else b->pedal = fmax(want, b->pedal - XWB_RATE_DOWN * dt);
            }
            if (b->rop && mg) { b->braking = 1; b->pedal = fmin(1, b->pedal + 2.0 * dt); }
            b->write = 1;
        }
    }

    /* ROW (with and without BTV): below 500 ft on final to the selected runway, and after touchdown */
    b->row = 0; b->row_on = 0;
    if (b->rwy) xwb_row_stops(b, in, &b->row_dry_s, &b->row_wet_s);   /* also for the ND without ROW */
    if (b->rwy && b->mode != XWB_ENGAGED && b->mode != XWB_RELEASE) {
        const XwbEnd *E = b->rwy;
        int on = 0;
        if (airborne && in->ra_ft <= 500 && b->air_time > 5) {
            double dh = xwb_hdg_diff(in->track_deg, E->hdg);
            xwb_rwy_sd(E, in->lat, in->lon, &s, &d);
            on = s < E->len * 0.5 && fabs(d) < 600 && dh < 30 && !(in->vs_mps > 1.5);
        } else if (mg && b->ldg) on = 1;
        if (on) {
            b->row_on = 1;
            if (!strcmp(cname, "DRY")) {
                if (b->row_dry_s > E->len) b->row = 2; else if (b->row_wet_s > E->len) b->row = 1;
            } else if (b->row_td + b->row_v * b->row_v / (2 * c.max) > E->len) b->row = 2;
            if (b->row == 2 && airborne && in->ra_ft < 200) xwb_say(b, in, XWB_SAY_RWY_TOO_SHORT, 0.15);
        }
    }

    /* ROP with LO..HI autobrake: maximum braking, SET MAX REVERSE; ends at 10 kt or crew pedals */
    if (b->abrop) {
        int crew = in->crew_pedal >= 0.5;
        if (crew || v < 10 * XWB_KT || b->mode == XWB_ENGAGED || b->air_time > 2) {
            b->abrop = 0; b->abrop_done = 1;
            if (b->mode != XWB_ENGAGED) { if (crew) b->pedal = 0; else b->abrop_rel = 1; }
            xwb_msg(b, in, crew ? "ROP: CREW BRAKING" : "ROP: END");
        }
    }
    if (b->abrop_rel) {
        b->pedal = fmax(0, b->pedal - 0.5 * dt);
        if (b->pedal <= 0 || in->crew_pedal >= 0.5) b->abrop_rel = 0; else b->write = 1;
    }
    if (!mg || b->air_time > 2) b->abrop_done = 0;
    if (b->ldg && b->mode != XWB_ENGAGED && b->rwy && mg && v > 30 * XWB_KT && in->autobrake_set && !b->abrop
        && !b->abrop_done && in->crew_pedal < 0.5) {
        xwb_rwy_sd(b->rwy, in->lat, in->lon, &s, &d);
        if (fabs(d) < b->rwy->width * 0.5 + 25 && s > -50 && s < b->rwy->len && s + v * v / (2 * c.hard) > b->rwy->len) {
            b->abrop = 1; b->abrop_rel = 0;
            b->mrop_70 = v > 70 * XWB_KT; b->kmr = 0;
            b->pedal = fmax(b->pedal, 0.3);
            xwb_msg(b, in, "ROP: MAX BRAKING (AUTO BRK)");
        }
    }
    if (b->abrop) {
        int rv = in->rev[0] >= 0.9 && in->rev[1] >= 0.9;
        b->pedal = fmin(1, b->pedal + 2.0 * dt);
        b->write = 1;
        if (b->mrop_70 && v <= 70 * XWB_KT) { b->mrop_70 = 0; b->kmr_pending = b->kmr = 1; }
        if (!rv && !b->kmr_pending) xwb_say(b, in, XWB_SAY_SET_MAX_REVERSE, 0.3);
    }
    /* ROP when braking by hand: BRAKE MAX BRAKING, then SET MAX REVERSE; KEEP MAX REVERSE at 70 kt */
    b->mrop = 0;
    if (b->ldg && b->mode != XWB_ENGAGED && b->mode != XWB_ARMED && b->rwy && mg && v > 30 * XWB_KT && !b->abrop) {   /* armed: BTV takes the brakes */
        xwb_rwy_sd(b->rwy, in->lat, in->lon, &s, &d);
        if (fabs(d) < b->rwy->width * 0.5 + 25 && s > -50 && s < b->rwy->len && s + v * v / (2 * c.hard) > b->rwy->len) {
            int ped = in->crew_pedal >= 0.8, rv = in->rev[0] >= 0.9 && in->rev[1] >= 0.9;
            b->mrop = !ped ? 1 : !rv ? 2 : 3;
            if (b->mrop_70 == 0 && b->kmr == 0 && v > 70 * XWB_KT) b->mrop_70 = 1;
            if (b->mrop_70 && v <= 70 * XWB_KT) { b->mrop_70 = 0; b->kmr_pending = b->kmr = 1; }
        }
    }
    if (!(b->rop || b->mrop || b->abrop)) b->kmr = 0;
    if (b->kmr_pending) {
        if (!(b->rop || b->mrop || b->abrop)) b->kmr_pending = 0;
        else { int before = b->say; xwb_say(b, in, XWB_SAY_KEEP_MAX_REVERSE, 0.1); if (b->say != before) b->kmr_pending = 0; }
    } else if (b->mrop == 1) xwb_say(b, in, XWB_SAY_BRAKE_MAX_BRAKING, 0.25);
    else if (b->mrop == 2) xwb_say(b, in, XWB_SAY_SET_MAX_REVERSE, 0.3);

    if (b->mode != XWB_ENGAGED) b->rop = 0;
    if (b->mode == XWB_RELEASE) {
        b->pedal = fmax(0, b->pedal - XWB_RATE_DOWN * dt);
        if (in->brake_cmd) b->pedal = 0;
        if (b->pedal <= 0) {
            b->pedal = b->integ = 0; b->braking = 0;
            b->mode = XWB_DONE; b->has_target = 0; b->msg_t = in->now; b->latched = 1;
        } else b->write = 1;
    }
}

#endif
