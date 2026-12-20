/* SPDX-License-Identifier: GPL-3.0-or-later
 * The turnaround plan: ways, timing, doors. With --dump: the poses as text for the layout check. */
#include "a380x_ground_model.h"
#include <stdio.h>
#include <string.h>
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); ++failures; } } while (0)
#define NEAR(a, b, e) (fabs((a) - (b)) <= (e))
static double lift_of(const GsVehicle *v) { return v->sill[0] != 0.0 ? v->sill[1] - v->below + 4.591 - 0.01342 * (v->sill[2] - 4.877) : 0.0; }
int main(int argc, char **argv)
{
    int i, k;
    if (argc > 1 && !strcmp(argv[1], "--dump")) {
        for (i = 0; i < GS_VEHICLES; ++i) for (k = 0; k <= 400; ++k) {
            const GsVehicle *v = &gs_vehicles[i]; GsView w;
            double p = k <= 200 ? k / 200.0 : 1.0, q = k <= 200 ? 0.0 : (k - 200) / 200.0;
            int there = gs_view(v, p, q, &w);
            if (there) printf("%d %d %.4f %.4f %.4f %.4f %.3f %.3f %.4f %.3f %d\n", i, v->type, p, q, w.pose.x, w.pose.z, w.pose.a, w.raise, w.curve, w.rolled, w.driving);
        }
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--times")) {
        double need[GS_SERVICES][2] = {{0}};
        for (i = 0; i < GS_VEHICLES; ++i) {
            const GsVehicle *v = &gs_vehicles[i];
            need[v->service][0] = fmax(need[v->service][0], v->in_at + gs_drive_s(gs_length(v->in)) + v->raise_s);
            need[v->service][1] = fmax(need[v->service][1], gs_services[v->service].hold_s + v->raise_s + v->out_at + gs_drive_s(gs_length(v->out)));
        }
        for (i = 0; i < GS_SERVICES; ++i) printf("service %2d: needs %.1f / %.1f s, has %.1f / %.1f\n", i, need[i][0], need[i][1], gs_services[i].in_s, gs_services[i].out_s);
        return 0;
    }
    for (i = 0; i < GS_VEHICLES; ++i) {
        const GsVehicle *v = &gs_vehicles[i];
        const GsService *s = &gs_services[v->service];
        double lift = lift_of(v), step = 0.02, t, way = gs_length(v->in), back = gs_length(v->out);
        GsView a, b;
        int had = 0;
        memset(&a, 0, sizeof(a));
        CHECK(!gs_view(v, 0.0, 0.0, &b));
        /* its work is done in the service's time, with the platform up at the end */
        CHECK(way <= 0.0 || v->in_at + gs_drive_s(way) + v->raise_s <= s->in_s + 0.01);
        CHECK(back <= 0.0 || s->hold_s + v->raise_s + v->out_at + gs_drive_s(back) <= s->out_s + 0.01);
        CHECK(lift <= gs_types[v->type].top && (lift == 0.0 || lift >= gs_types[v->type].rest));
        /* arrival and departure are one continuous movement: nothing jumps, nothing is faster than allowed */
        for (t = 0.0; t <= s->in_s + s->out_s; t += step) {
            double in = gs_limit(t / s->in_s, 0.0, 1.0), out = gs_limit((t - s->in_s) / s->out_s, 0.0, 1.0);
            int there = gs_view(v, in, out, &b);
            if (there && had) {
                CHECK(hypot(b.pose.x - a.pose.x, b.pose.z - a.pose.z) <= GS_SPEED * step + 1e-6);
                CHECK(fabs(b.pose.a - a.pose.a) <= GS_SPEED * step / 3.9 / GS_RAD + 1e-6 && fabs(b.raise - a.raise) <= step / fmax(v->raise_s, step) + 1e-6);
                CHECK(!(b.raise > 1e-9 && b.raise < 1 - 1e-9 && b.driving));                 /* never drives with the platform on its way */
                if (failures) { fprintf(stderr, "vehicle %d at %.2f s\n", i, t); return 1; }
            }
            had = there; a = b;
        }
        gs_view(v, 1.0, 0.0, &b);
        CHECK(NEAR(b.rolled, v->trail > 0.0 ? -v->trail : 0.0, 1e-9) && b.raise == 1.0 && !b.driving);
    }
    /* the doors: pax doors only while everything stands; cargo doors before and after the loaders */
    {
        const GsService *c = &gs_services[GS_CATER], *g = &gs_services[GS_BAGS];
        CHECK(!gs_doors_open(c, 1, 0.99, 0.0) && gs_doors_open(c, 1, 1.0, 0.0) && !gs_doors_open(c, 0, 1.0, 0.0) && !gs_doors_open(c, 0, 0.5, 0.0));
        CHECK(!gs_doors_open(c, 1, 1.0, 0.5) && gs_doors_open(c, 1, 1.0, 0.1) && gs_doors_open(g, 1, 1.0, 0.9));      /* called back while it leaves */
        CHECK(!gs_doors_open(g, 0, 0.0, 0.0) && gs_doors_open(g, 1, 0.01, 0.0) && gs_doors_open(g, 0, 1.0, 0.5) && !gs_doors_open(g, 0, 1.0, 0.6));
        for (i = 0; i < GS_VEHICLES; ++i) if (gs_vehicles[i].type == GV_LOADER) {
            GsView w;
            const GsVehicle *v = &gs_vehicles[i];
            /* the door's edge swings 4 m out: the loader is farther away while the door moves (20 s) */
            CHECK(gs_view(v, 20.0 / g->in_s, 0.0, &w) && fabs(w.pose.x) - 8.2 > 6.0);
            CHECK(gs_view(v, 1.0, g->close_s / g->out_s, &w) && fabs(w.pose.x) - 8.2 > 6.0);
        }
    }
    /* the tug waits until ground power and the air starter have driven off */
    {
        double in[GS_SERVICES] = {0}, out[GS_SERVICES] = {0};
        GsView w;
        CHECK(gs_tug_free(in, out));
        in[GS_GPU] = 1.0; CHECK(!gs_tug_free(in, out)); out[GS_GPU] = GS_GPU_CLEAR; CHECK(gs_tug_free(in, out));
        in[GS_ASU] = 0.5; CHECK(!gs_tug_free(in, out)); in[GS_ASU] = 1.0; out[GS_ASU] = GS_ASU_CLEAR; CHECK(gs_tug_free(in, out));
        for (i = 0; i < GS_VEHICLES; ++i) {      /* 9 m = the tug's front corner from the nose gear, 2 m beside the unit's axle */
            if (gs_vehicles[i].type == GV_GPU) CHECK(gs_view(&gs_vehicles[i], 1.0, GS_GPU_CLEAR, &w) && hypot(w.pose.x, w.pose.z - 30.24) > 11.0);
            if (gs_vehicles[i].type == GV_ASU) CHECK(gs_view(&gs_vehicles[i], 1.0, GS_ASU_CLEAR, &w) && w.driving && w.pose.x > 8.5);
        }
    }
    if (failures) return 1;
    printf("ground model: %d vehicles, ways without jumps, times and doors passed\n", GS_VEHICLES);
    return 0;
}
