/* SPDX-License-Identifier: GPL-3.0-or-later
 * Room for our ground vehicles (a380x_ground_model.h) beside jet bridges (upper_bridge.h): which places the services take at one stand and when they
 * may drive. Pure C; A380XAvionics asks once for every plan of our bridge, on its planning thread. */
#ifndef BRIDGE_ROOM_H
#define BRIDGE_ROOM_H
#include <stdlib.h>
#include "a380x_ground_model.h"
#include "upper_bridge.h"

typedef struct {             /* all zero = a stand without bridges */
    int place[GS_SERVICES];  /* see gs_seen() */
    int no_stairs;           /* 1: the parked bridges stand where the stairs come or stand */
} GsRoom;

#define GR_BESIDE 0.55       /* m between a vehicle's body and a bridge; mirrors stick out 0.2, and a bridge moves up to 0.6 between two looks */
#define GR_ABOVE 0.30        /* m between its roof and a bridge it passes under */
#define GR_STEP 0.5          /* m between two looks on its way */
#define GR_THEIRS 48         /* places of the airport's bridges on their way, on each of two lines .. */
#define GR_OURS 90           /* .. and of ours */
#define GR_SHAPES (UB_TOWERS * (3 + 2 * GR_THEIRS) * UB_AB_SHAPES + (GR_OURS + 2) * UB_SHAPES)
enum { GR_PARKED = 1, GR_DOCKED = 2, GR_MOVES = 4 };
typedef struct { UbShape s[GR_SHAPES]; int is[GR_SHAPES], n, near_by[GR_SHAPES], m; } GrBridges;

static inline void gr_add(GrBridges *b, const UbShape *a, int n, int is)
{
    int i;
    for (i = 0; i < n && b->n < GR_SHAPES; ++i) { b->s[b->n] = a[i]; b->is[b->n++] = is; }
}
static inline void gr_bridges(GrBridges *b, const UbTower *k, int n, const UbOpt *o, const UbPlan *p)
{
    UbDock d[2];
    UbShape a[UB_SHAPES > UB_AB_SHAPES ? UB_SHAPES : UB_AB_SHAPES];
    int role[UB_TOWERS], i, j, line, v;
    b->n = 0;
    ub_docks(o, d); ub_roles(k, n, d, o->who, role);
    for (i = 0; i < n; ++i) {
        gr_add(b, a, ub_ab_shapes(k + i, k[i].h, ub_ab_length(k + i), k[i].cab, k[i].fixed == 2 ? 2.0 * UB_AB_FLOOR : UB_AB_FLOOR, 0.0, a), GR_PARKED);
        for (j = 0; j < 2; ++j) if (role[i] & (j ? UB_AT_M2L : UB_AT_M1L)) {
            gr_add(b, a, ub_ab_way(k + i, d + j, 1.0, 0, 0.0, a), GR_DOCKED);
            for (line = 0; line < 2; ++line) for (v = 1; v < GR_THEIRS; ++v) gr_add(b, a, ub_ab_way(k + i, d + j, v / (double)GR_THEIRS, line, 0.0, a), GR_MOVES);
        }
    }
    if (!p || p->reason != UB_OK) return;
    for (i = 0; i <= GR_OURS; ++i) {
        UbPose q = ub_way(p, o, 2.0 * i / GR_OURS);
        gr_add(b, a, ub_up_shapes(&q, a), i == 0 ? GR_PARKED : i == GR_OURS ? GR_DOCKED : GR_MOVES);
    }
    if (p->stairs) { UbPose q = ub_way(p, o, 2.0); q.stairs = UB_SWINGING; gr_add(b, a, ub_up_shapes(&q, a), GR_DOCKED); }
}
/* What a vehicle meets at a pose: GR_PARKED | .. */
static inline int gr_meets(const GrBridges *b, const GsType *t, GsPose p, double high)
{
    UbShape v;
    int i, hit = 0;
    ub_box(&v, p.x, p.z, p.a, -t->rear, t->front, -t->left, t->right, 0.0, high, UT_WALL);
    for (i = 0; i < b->m; ++i) {
        const UbShape *s = b->s + b->near_by[i];
        int is = b->is[b->near_by[i]];
        if (!(hit & is) && s->y0 < high + GR_ABOVE && !ub_apart(&v, s, GR_BESIDE) && ub_plan_gap(&v, s, GR_BESIDE) < GR_BESIDE) hit |= is;
    }
    return hit;
}
/* One row of the table: at the aircraft, and on its ways there and back */
static inline void gr_row(GrBridges *b, const GsVehicle *v, int *stands, int *drives)
{
    const GsType *t = &gs_types[v->type];
    const GsPose dock = {v->x + sin(v->a * GS_RAD) * t->reach, v->z - cos(v->a * GS_RAD) * t->reach, v->a};
    double c, r, m, in = gs_length(v->in) + v->trail, out = gs_length(v->out);
    const double high = fmax(t->top, t->high);
    UbShape all;
    int i;
    ub_disc(&all, dock.x, dock.z, fmax(in, out) + hypot(fmax(t->front, t->rear), t->right), 0.0, 0.0, UT_WALL);      /* it gets no farther than this */
    for (b->m = i = 0; i < b->n; ++i) if (b->s[i].y0 < high + GR_ABOVE && !ub_apart(&all, b->s + i, GR_BESIDE)) b->near_by[b->m++] = i;
    *stands |= gr_meets(b, t, dock, high);
    for (m = GR_STEP; m <= in; m += GR_STEP) *drives |= gr_meets(b, t, gs_before(dock, v->in, m, &c, &r), t->high);
    for (m = GR_STEP; m <= out; m += GR_STEP) *drives |= gr_meets(b, t, gs_after(dock, v->out, m, &c, &r), t->high);
}
/* k[0 .. n - 1]: the bridges round the stand, as for ub_choose(); p: the plan for ours, or 0. Returns 0 without memory: then everything has its usual place.
 * All services change their places together: the second places are free of the vehicles at second places, not of those at usual ones. */
static inline int gs_room(const UbTower *k, int n, const UbOpt *o, const UbPlan *p, GsRoom *r)
{
    GrBridges *b;
    int seen[GS_VEHICLES], rows[GS_SERVICES] = {0}, i, beside = 0;
    memset(r, 0, sizeof *r);
    if (n > UB_TOWERS) n = UB_TOWERS;
    if (n <= 0) return 1;
    if (!(b = malloc(sizeof *b))) return 0;
    gr_bridges(b, k, n, o, p);
    for (i = 0; i < GS_VEHICLES; ++i) {
        const GsVehicle *v = &gs_vehicles[i];
        int at = 0, way = 0;
        gr_row(b, v, &at, &way);
        if (v->service == GS_STAIRS) { if ((at | way) & GR_PARKED) r->no_stairs = 1; at = way = 0; }      /* they never meet a bridge that moves or stands at a door */
        if (v->type != GV_CONE && gs_length(v->in) <= 0.0) at = 0;                                         /* chocks lie under the aircraft */
        if (v->place == GS_USUAL && at | way) beside = 1;
        seen[i] = at ? (v->service == GS_TUG ? GS_APPEARS : GS_UNSEEN) : way ? GS_APPEARS : GS_DRIVES;       /* the tug takes the aircraft away from there */
        if (v->trail > 0.0 && seen[i] < seen[i - 1]) seen[i] = seen[i - 1];                                 /* a trailer is seen as what draws it .. */
    }
    free(b);
    for (i = GS_VEHICLES - 1; i > 0; --i) if (gs_vehicles[i].trail > 0.0) seen[i - 1] = seen[i];             /* .. and the other way round */
    for (i = 0; i < GS_VEHICLES; ++i) {
        const int s = gs_vehicles[i].service, bits = 1 + 2 * rows[s]++;
        r->place[s] |= beside | (gs_in_use(&gs_vehicles[i], beside) ? seen[i] << bits : 0);
    }
    return 1;
}
/* The numbers to publish, at every moment: a service keeps its places until it is away again; chocks and cones do not drive */
static inline void gs_room_places(const GsRoom *r, const double *in, int *place)
{
    int s;
    for (s = 0; s < GS_SERVICES; ++s) if (!(in[s] > 0.0) || s == GS_CHOCKS) place[s] = r->place[s];
}
#endif
