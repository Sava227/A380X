/* SPDX-License-Identifier: GPL-3.0-or-later
 * What stands around a stand besides the bridges that move: fixed bridges and buildings are facades in the .dsf tile of the airport's scenery. For the
 * planner in ../ground/upper_bridge.h (docs/JET_BRIDGES.md). Pure C for a worker thread, files are only read. The format is X-Plane's DSF specification. */
#ifndef A380X_JETWAY_SCENERY_H
#define A380X_JETWAY_SCENERY_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ground/upper_bridge.h"

/* ---- A tile -------------------------------------------------------------------------------------------------------------------------------------- */
#define DSF_MOST (64L << 20)     /* bytes */
#define DSF_POOLS 4096
#define DSF_NAMES 65536
#define DSF_CORNERS 256
#define DSF_PLANES 8
/* One facade: its corners, each longitude, latitude and with an odd number of planes the kind of wall that begins there */
typedef void (*DsfFacade)(void *who, const char *name, int height, const double *const *corner, int n, int planes);
typedef struct { const unsigned char *raw, *end; int points, planes; double *v; float scale[DSF_PLANES][2]; } DsfPool;
typedef struct {
    DsfPool *pool;
    const char **name;
    int pools, scales, names;
    const unsigned char *cmd, *cmd_end;
} DsfTile;

static inline unsigned dsf_u16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }
static inline unsigned dsf_u32(const unsigned char *p) { return dsf_u16(p) | dsf_u16(p + 2) << 16; }
static inline float dsf_f32(const unsigned char *p) { const unsigned v = dsf_u32(p); float f; memcpy(&f, &v, 4); return f; }
/* The atom at p: its name backwards, its size with these 8 bytes. Returns the end of it, NULL when it does not fit */
static inline const unsigned char *dsf_atom(const unsigned char *p, const unsigned char *end)
{
    return end - p >= 8 && dsf_u32(p + 4) >= 8 && dsf_u32(p + 4) <= (size_t)(end - p) ? p + dsf_u32(p + 4) : NULL;
}
static inline int dsf_is(const unsigned char *p, const char *name) { return p[0] == name[3] && p[1] == name[2] && p[2] == name[1] && p[3] == name[0]; }
/* The points of a pool, plane by plane: as they are, as differences, in runs of equal ones, or both */
static inline int dsf_points(DsfPool *q)
{
    const unsigned char *p = q->raw;
    int k, i;
    if (q->v) return 1;
    if (q->planes < 2 || q->points < 1 || !(q->v = (double *)calloc((size_t)q->points * (size_t)q->planes, sizeof(double)))) return 0;
    for (k = 0; k < q->planes; ++k) {
        const double m = q->scale[k][0] != 0.0f ? q->scale[k][0] / 65535.0 : 1.0, b = q->scale[k][1];
        unsigned last = 0;
        int code;
        if (p >= q->end) return 0;
        code = *p++;
        for (i = 0; i < q->points; ) {
            int same = 0, n = q->points - i;
            if (code > 1) {
                if (p >= q->end) return 0;
                same = *p & 128; n = *p++ & 127;
                if (n > q->points - i) return 0;
            }
            if ((same ? 1 : n) * 2 > q->end - p) return 0;
            for (; n > 0; --n, ++i) {
                unsigned v = dsf_u16(p);
                if (!same) p += 2;
                if (code & 1) v = last = (last + v) & 65535;
                q->v[(size_t)i * (size_t)q->planes + (size_t)k] = v * m + b;
            }
            if (same) p += 2;
        }
    }
    return 1;
}
static inline int dsf_index(DsfTile *t, const unsigned char *b, const unsigned char *end)
{
    const unsigned char *p, *q, *next, *in;
    int i;
    for (p = b; (next = dsf_atom(p, end)) != NULL; p = next) {
        if (dsf_is(p, "CMDS")) { t->cmd = p + 8; t->cmd_end = next; }
        if (dsf_is(p, "DEFN")) for (q = p + 8; (in = dsf_atom(q, next)) != NULL; q = in) if (dsf_is(q, "POLY")) {
            const char *s = (const char *)q + 8, *z = (const char *)in, *n;
            for (; s < z && t->names < DSF_NAMES && (n = (const char *)memchr(s, 0, (size_t)(z - s))) != NULL; s = n + 1) t->name[t->names++] = s;
        }
        if (dsf_is(p, "GEOD")) for (q = p + 8; (in = dsf_atom(q, next)) != NULL; q = in) {
            if (dsf_is(q, "POOL") && t->pools < DSF_POOLS && in - q >= 13) {
                DsfPool *w = t->pool + t->pools++;
                if (dsf_u32(q + 8) > 65536 || q[12] > DSF_PLANES) return 0;
                w->points = (int)dsf_u32(q + 8); w->planes = q[12]; w->raw = q + 13; w->end = in;
            } else if (dsf_is(q, "SCAL") && t->scales < DSF_POOLS) {
                DsfPool *w = t->pool + t->scales++;
                for (i = 0; i < DSF_PLANES && q + 16 + 8 * i <= in; ++i) { w->scale[i][0] = dsf_f32(q + 8 + 8 * i); w->scale[i][1] = dsf_f32(q + 12 + 8 * i); }
            }
        }
    }
    return t->cmd != NULL;
}
/* The points `at` (or first .. last - 1) of a pool as one facade; other polygons and points that are not there are left out */
static inline void dsf_use(DsfTile *t, unsigned pool, unsigned def, int height, const unsigned char *at, unsigned first, unsigned last, DsfFacade use, void *who)
{
    const double *v[DSF_CORNERS];
    DsfPool *q = t->pool + pool;
    size_t length;
    int n = 0;
    if (def >= (unsigned)t->names || pool >= (unsigned)t->pools) return;
    length = strlen(t->name[def]);
    if (length < 4 || strcmp(t->name[def] + length - 4, ".fac") || !dsf_points(q)) return;
    for (; first < last && n < DSF_CORNERS; ++first) {
        const unsigned i = at ? dsf_u16(at + 2 * first) : first;
        if (i < (unsigned)q->points) v[n++] = q->v + (size_t)i * (size_t)q->planes;
    }
    if (n > 1) use(who, t->name[def], height, v, n, q->planes);
}
static inline int dsf_commands(DsfTile *t, DsfFacade use, void *who)
{
    const unsigned char *p = t->cmd, *const end = t->cmd_end;
    unsigned pool = 0, def = 0, n, i, a, b;
    int h;
#define DSF_NEED(k) if ((size_t)(end - p) < (size_t)(k)) return 0
    while (p < end) {
        const int code = *p++;
        switch (code) {
        case 1: DSF_NEED(2); pool = dsf_u16(p); p += 2; break;                                /* choose a pool */
        case 3: DSF_NEED(1); def = *p++; break;                                               /* choose a definition */
        case 4: DSF_NEED(2); def = dsf_u16(p); p += 2; break;
        case 5: DSF_NEED(4); def = dsf_u32(p); p += 4; break;
        case 6: case 17: DSF_NEED(1); ++p; break;                                             /* roads, objects and the ground */
        case 7: DSF_NEED(2); p += 2; break;
        case 2: case 8: case 10: case 25: case 28: case 31: DSF_NEED(4); p += 4; break;
        case 18: DSF_NEED(9); p += 9; break;
        case 16: break;
        case 9: case 23: case 26: case 29: DSF_NEED(1); n = *p++; DSF_NEED(2 * n); p += 2 * n; break;
        case 11: case 24: case 27: case 30: DSF_NEED(1); n = *p++; DSF_NEED(4 * n); p += 4 * n; break;
        case 12: DSF_NEED(3); h = (int)dsf_u16(p); n = p[2]; p += 3; DSF_NEED(2 * n);         /* a polygon: its corners */
            dsf_use(t, pool, def, h, p, 0, n, use, who); p += 2 * n; break;
        case 13: DSF_NEED(6);                                                                 /* .. from, to */
            dsf_use(t, pool, def, (int)dsf_u16(p), NULL, dsf_u16(p + 2), dsf_u16(p + 4), use, who); p += 6; break;
        case 14: DSF_NEED(3); h = (int)dsf_u16(p); b = p[2]; p += 3;                          /* with holes: the first ring is the outline */
            for (i = 0; i < b; ++i) { DSF_NEED(1); n = *p++; DSF_NEED(2 * n); if (!i) dsf_use(t, pool, def, h, p, 0, n, use, who); p += 2 * n; }
            break;
        case 15: DSF_NEED(5); h = (int)dsf_u16(p); b = p[2]; a = dsf_u16(p + 3); p += 5; DSF_NEED(2 * b);
            if (b) dsf_use(t, pool, def, h, NULL, a, dsf_u16(p), use, who);
            p += 2 * b; break;
        case 32: DSF_NEED(1); n = *p++; DSF_NEED(n); p += n; break;                           /* remarks */
        case 33: DSF_NEED(2); n = dsf_u16(p); p += 2; DSF_NEED(n); p += n; break;
        case 34: DSF_NEED(4); n = dsf_u32(p); p += 4; DSF_NEED(n); p += n; break;
        default: return 0;
        }
    }
#undef DSF_NEED
    return 1;
}
/* Gives every facade of a tile to `use`. 1: read to its end; 0: no such file; -1: packed (7z, as many bought sceneries are) or damaged */
static inline int dsf_facades(const char *path, DsfFacade use, void *who)
{
    FILE *f = fopen(path, "rb");
    DsfTile t;
    unsigned char *b = NULL;
    long size;
    int ok = 0, i;
    if (!f) return 0;
    memset(&t, 0, sizeof t);
    size = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    if (size > 28 && size < DSF_MOST && !fseek(f, 0, SEEK_SET) && (b = (unsigned char *)malloc((size_t)size)) != NULL && fread(b, 1, (size_t)size, f) == (size_t)size &&
        !memcmp(b, "XPLNEDSF", 8) && (t.pool = (DsfPool *)calloc(DSF_POOLS, sizeof *t.pool)) != NULL && (t.name = (const char **)calloc(DSF_NAMES, sizeof *t.name)) != NULL)
        ok = dsf_index(&t, b + 12, b + size - 16) && dsf_commands(&t, use, who);      /* the last 16 bytes are its check sum */
    for (i = 0; t.pool && i < t.pools; ++i) free(t.pool[i].v);
    free(t.pool); free((void *)t.name); free(b); fclose(f);
    return ok ? 1 : -1;
}

/* ---- Around the aircraft --------------------------------------------------------------------------------------------------------------------------- */
#define JET_WALLS 160
typedef struct {
    double lat, lon, north, east, s, c;          /* the aircraft's reference point, metres in a degree there, its true heading */
    UbTower *k;                                  /* UB_TOWERS places, the moving ones first: those on the left */
    int n, moving, walls;
    UbTower *round;                              /* the same for those on both sides, NULL = not asked for */
    int n_round, moving_round;
    UbShape wall[JET_WALLS];
} JetScenery;

static inline void jet_scenery_at(JetScenery *s, double lat, double lon, double psi, UbTower *k, int n)
{
    const double a = 6378137.0, e2 = 0.00669437999014, w = 1.0 - e2 * sin(lat * UB_RAD) * sin(lat * UB_RAD);
    s->lat = lat; s->lon = lon; s->s = sin(psi * UB_RAD); s->c = cos(psi * UB_RAD);
    s->north = a * (1.0 - e2) / (w * sqrt(w)) * UB_RAD; s->east = a / sqrt(w) * cos(lat * UB_RAD) * UB_RAD;
    s->k = k; s->n = s->moving = n; s->walls = s->n_round = s->moving_round = 0; s->round = NULL;
}
static inline void jet_scenery_place(const JetScenery *s, const double *corner, double *x, double *z)      /* the frame of upper_bridge.h */
{
    const double n = (corner[1] - s->lat) * s->north, e = ub_wrap(corner[0] - s->lon) * s->east;
    *x = n * s->s - e * s->c; *z = n * s->c + e * s->s + UB_REF_Z;
}
static inline int jet_has(const char *text, const char *word)      /* word: in small letters */
{
    size_t i;
    for (; *text; ++text) {
        for (i = 0; word[i] && (text[i] >= 'A' && text[i] <= 'Z' ? text[i] + 32 : text[i]) == word[i]; ++i) { }
        if (!word[i]) return 1;
    }
    return 0;
}
static inline void jet_wall(JetScenery *s, double ax, double az, double bx, double bz, double half, double low, double high)
{
    double near_by = 1e9;
    int i;
    for (i = 0; i <= 8; ++i) near_by = ub_min(near_by, ub_dist(ub_lerp(ax, bx, i / 8.0) - 20.0, ub_lerp(az, bz, i / 8.0) - 25.0));
    if (near_by > 52.0 || s->walls == JET_WALLS || ub_dist(bx - ax, bz - az) < 0.05) return;      /* nothing of ours gets there */
    ub_box(s->wall + s->walls++, ax, az, atan2(ax - bx, bz - az) / UB_RAD, 0.0, ub_dist(bx - ax, bz - az), -half, half, low, high, UT_WALL);
}
static inline int jet_only_marks(const UbTower *k, int n, const UbTower *t)      /* some sceneries mark their moving bridges with a fixed one */
{
    int i;
    for (i = 0; i < n && t->fixed == 1; ++i) if (ub_dist(k[i].x - t->x, k[i].z - t->z) < 1.5 && fabs(ub_wrap(k[i].h - t->h)) < 8.0) return 1;
    return 0;
}
static inline void jet_fixed_bridge(JetScenery *s, const UbTower *t)
{
    if (fabs(t->x) > 62.0 || t->z < -15.0 || t->z > 82.0) return;
    if (t->x >= -5.0 && s->n < UB_TOWERS && !jet_only_marks(s->k, s->moving, t)) s->k[s->n++] = *t;
    if (s->round && s->n_round < UB_TOWERS && !jet_only_marks(s->round, s->moving_round, t)) s->round[s->n_round++] = *t;
}
/* X-Plane's fixed bridges are drawn as walls: a walkway, the tunnel (kind 2 or 4 to 8, longer than 8 m), the cab. Those with size_f stand one level up */
static inline void jet_facade(void *who, const char *name, int height, const double *const *corner, int n, int planes)
{
    JetScenery *s = (JetScenery *)who;
    const int bridge = jet_has(name, "jetway"), up = jet_has(name, "size_f");
    double x[64], z[64], near_by = 1e9;
    int i;
    if (!(fabs(corner[0][1] - s->lat) <= 0.02)) return;             /* most of a tile */
    if (n > 64) n = 64;
    for (i = 0; i < n; ++i) {
        jet_scenery_place(s, corner[i], x + i, z + i);
        if (!isfinite(x[i]) || !isfinite(z[i])) return;             /* damaged */
        near_by = ub_min(near_by, ub_dist(x[i] - 20.0, z[i] - 25.0));
    }
    if (near_by > 150.0) return;
    if (bridge) for (i = 0; i + 1 < n; ++i) {
        const int kind = planes & 1 && corner[i][2] >= 0.0 && corner[i][2] < 100.0 ? (int)corner[i][2] : -1;
        const double length = ub_dist(x[i + 1] - x[i], z[i + 1] - z[i]);
        if (i + 2 < n && length > 8.0 && (kind == 2 || (kind >= 4 && kind <= 8))) {
            UbTower t;
            memset(&t, 0, sizeof t);
            t.x = x[i]; t.z = z[i]; t.len = length; t.fixed = up ? 2 : 1;
            t.h = atan2(x[i] - x[i + 1], z[i + 1] - z[i]) / UB_RAD; t.cab = atan2(x[i + 1] - x[i + 2], z[i + 2] - z[i + 1]) / UB_RAD;
            t.style = (jet_has(name, "_2_") ? 2 : 0) + jet_has(name, "glass");
            jet_fixed_bridge(s, &t);
            return;
        }
        if (length > 0.2) jet_wall(s, x[i], z[i], x[i + 1], z[i + 1], 1.1, up ? 7.4 : 3.4, up ? 11.2 : 7.0);
    } else if (!jet_has(name, "fence") && !jet_has(name, "fencing") && !jet_has(name, "roof") && !jet_has(name, "wall_res") && !jet_has(name, "mesh")) {
        const double high = height > 0 ? height : 5.0, low = jet_has(name, "bridge") && !jet_has(name, "joint") && high < 14.0 ? 3.0 : 0.0;
        for (i = 0; i < n; ++i) jet_wall(s, x[i ? i - 1 : n - 1], z[i ? i - 1 : n - 1], x[i], z[i], 0.05, low, high);
    }
}
/* Adds what the scenery of this apt.dat has around the aircraft. 1: read; 0: it has no tile here; -1: nothing is known about its fixed things */
static inline int jet_scenery_read(JetScenery *s, const char *apt)
{
    char path[1100];
    int lat[4], lon[4], i, j, read, said = 0;
    size_t folder = strlen(apt);
    while (folder && apt[folder - 1] != '/' && apt[folder - 1] != '\\') --folder;
    for (i = 0; i < 4; ++i) {                                       /* the aircraft may stand at the edge of a tile */
        lat[i] = (int)floor(s->lat + (i & 1 ? 75.0 : -75.0) / s->north); lon[i] = (int)floor(ub_wrap(s->lon + (i & 2 ? 75.0 : -75.0) / s->east));
        for (j = 0; j < i && (lat[j] != lat[i] || lon[j] != lon[i]); ++j) { }
        if (j < i) continue;
        if (snprintf(path, sizeof path, "%.*s%+03d%+04d/%+03d%+04d.dsf", (int)folder, apt, (int)floor(lat[i] / 10.0) * 10, (int)floor(lon[i] / 10.0) * 10, lat[i], lon[i]) >= (int)sizeof path) return -1;
        read = dsf_facades(path, jet_facade, s);
        if (read) said = said < 0 ? said : read;
    }
    return said;
}
#endif
