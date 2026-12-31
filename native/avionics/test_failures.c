/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_failures.c against a mock X-Plane: every row set, seen and repaired; arming, random failures, fire bottles, reload. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#include "a380x_failures.h"
#include "a380x_failures_table.h"
typedef struct { const char *name; int types, v[8]; } Ref;
static Ref refs[400]; static int n_refs, fixes, hidden, refill[2]; static int checks, bad;
#define CHECK(c) do { ++checks; if (!(c)) { ++bad; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
static Ref *find(const char *n) { int i; for (i = 0; i < n_refs; ++i) if (!strcmp(refs[i].name, n)) return &refs[i]; return NULL; }
XPLMDataRef XPLMFindDataRef(const char *n) { if (hidden && strstr(n, "rel_wxr_radar")) return NULL; return find(n); }
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef r) { return ((Ref *)r)->types; }
int XPLMGetDatai(XPLMDataRef r) { return ((Ref *)r)->v[0]; }
void XPLMSetDatai(XPLMDataRef r, int v) { ((Ref *)r)->v[0] = v; }
int XPLMGetDatavi(XPLMDataRef r, int *o, int at, int n) { memcpy(o, ((Ref *)r)->v + at, (size_t)n * sizeof *o); return n; }
void XPLMSetDatavi(XPLMDataRef r, int *in, int at, int n) { memcpy(((Ref *)r)->v + at, in, (size_t)n * sizeof *in); }
XPLMCommandRef XPLMFindCommand(const char *n) { return !strcmp(n, "sim/operation/fix_all_systems") ? (XPLMCommandRef)(void *)&fixes : NULL; }
void XPLMCommandOnce(XPLMCommandRef c) { int i; (void)c; ++fixes; for (i = 0; i < n_refs; ++i) if (!strncmp(refs[i].name, "sim/", 4)) refs[i].v[0] = 0; }
static int everything;                                    /* the hook's id 0: "Repair all" has ended */
static void hook(int id) { if (id == 29000 || id == 29001) ++refill[id - 29000]; if (!id) ++everything; }
static int st(int id) { return a380x_failure_state(a380x_failure_find(id)); }
static int set(int id, int f) { return a380x_failure_set(a380x_failure_find(id), f); }
int main(void)
{
    int i, ids[256], n; unsigned short fbw[64]; unsigned rev; A380XFailureFlight f = {0.02f, 0, 400, 0};
    for (i = 0; i < A380X_FAILURE_COUNT; ++i) if (a380x_failure_defs[i].ref && !find(a380x_failure_defs[i].ref)) { refs[n_refs].name = a380x_failure_defs[i].ref; refs[n_refs++].types = a380x_failure_defs[i].index >= 0 ? xplmType_IntArray : xplmType_Int; }
    hidden = 1; a380x_failures_on_repair(hook);
    a380x_failures_plane_loaded(); CHECK(a380x_failures_active(ids, 256) == 0); CHECK(st(34518) == A380X_FAIL_UNAVAILABLE && !set(34518, 1)); CHECK(st(999) == A380X_FAIL_UNAVAILABLE && !a380x_failed(999));
    /* every row: set, seen, repaired; nothing else changes */
    for (i = 0; i < A380X_FAILURE_COUNT; ++i) { const A380XFailureDef *d = &a380x_failure_defs[i]; if (d->id == 34518) continue;
        CHECK(a380x_failure_set(i, 1) && a380x_failed(d->id)); n = a380x_failures_active(ids, 256); CHECK(n == 1 && ids[0] == d->id);
        if (d->ref) CHECK(find(d->ref)->v[d->index >= 0 ? d->index : 0] == d->on);
        CHECK(a380x_failure_set(i, 0) && a380x_failures_active(ids, 256) == 0); }
    CHECK(refill[0] == 1 && refill[1] == 1 && everything == 0);
    /* a failure set outside (X-Plane's own window) appears at the next scan, value 2 is "armed" */
    find("sim/operation/failures/rel_engfir1")->v[0] = 6; find("sim/operation/failures/rel_genera2")->v[0] = 2; rev = a380x_failures_revision(); for (i = 0; i < 20; ++i) a380x_failures_update(0.02f, &f);
    CHECK(st(26002) == A380X_FAIL_ACTIVE && st(24022) == A380X_FAIL_ARMED && a380x_failures_revision() != rev);
    /* FlyByWire's ids without repeats */
    set(29500, 1); set(29514, 1); set(24020, 1); n = a380x_failures_fbw(fbw, 64); { int c = 0, k; for (k = 0; k < n; ++k) c += fbw[k] == 29010; CHECK(c == 1 && n == 6); }
    /* repair all */
    set(29001, 1); set(27000, 1); set(31501, 1); refill[1] = 0; a380x_failures_repair_all(); CHECK(fixes == 1 && a380x_failures_active(ids, 256) == 0 && refill[1] == 1 && everything == 1 && a380x_failures_fbw(fbw, 64) == 0); for (i = 0, n = 0; i < n_refs; ++i) { int k; for (k = 0; k < 8; ++k) n += refs[i].v[k]; } CHECK(n == 0);
    /* armed: time (sim time only), speed, altitude crossing */
    CHECK(a380x_failure_arm(a380x_failure_find(72500), A380X_ARM_AFTER_S, 2.0f) && st(72500) == A380X_FAIL_ARMED); f.sim_dt = 0; for (i = 0; i < 500; ++i) a380x_failures_update(0.02f, &f); CHECK(st(72500) == A380X_FAIL_ARMED); f.sim_dt = 0.02f; for (i = 0; i < 99; ++i) a380x_failures_update(0.02f, &f); CHECK(st(72500) == A380X_FAIL_ARMED); for (i = 0; i < 5; ++i) a380x_failures_update(0.02f, &f); CHECK(st(72500) == A380X_FAIL_ACTIVE); set(72500, 0);
    a380x_failure_arm(a380x_failure_find(72501), A380X_ARM_ABOVE_KT, 140); f.ias_kt = 0; a380x_failures_update(0.02f, &f); CHECK(st(72501) == A380X_FAIL_ARMED); f.ias_kt = 141; a380x_failures_update(0.02f, &f); CHECK(st(72501) == A380X_FAIL_ACTIVE); set(72501, 0);
    a380x_failure_arm(a380x_failure_find(27500), A380X_ARM_BELOW_FT, 3000); f.altitude_ft = 400; for (i = 0; i < 50; ++i) a380x_failures_update(0.02f, &f); CHECK(st(27500) == A380X_FAIL_ARMED); f.altitude_ft = 9000; a380x_failures_update(0.02f, &f); CHECK(st(27500) == A380X_FAIL_ARMED); f.altitude_ft = 2990; a380x_failures_update(0.02f, &f); CHECK(st(27500) == A380X_FAIL_ACTIVE);
    CHECK(!a380x_failure_arm(a380x_failure_find(27500), A380X_ARM_AFTER_S, 5)); CHECK(!a380x_failure_arm(a380x_failure_find(72502), 9, 5) && !a380x_failure_arm(a380x_failure_find(72502), 1, -1)); a380x_failures_repair_all();
    CHECK(a380x_failure_arm(a380x_failure_find(72502), A380X_ARM_AFTER_S, 60) && a380x_failure_arm(a380x_failure_find(72502), A380X_ARM_OFF, 0) && st(72502) == A380X_FAIL_NONE);
    /* random: not on the ground, about one per mean time in flight */
    a380x_failures_set_random(1.0f); f.airborne = 0; f.altitude_ft = 400; for (i = 0; i < 400000; ++i) a380x_failures_update(0.02f, &f); CHECK(a380x_failures_active(ids, 256) == 0);
    f.airborne = 1; for (i = 0, n = 0; i < 100 * 3600 * 10; ++i) { f.sim_dt = 0.1f; a380x_failures_update(0.1f, &f); if (a380x_failures_active(ids, 256)) { ++n; a380x_failures_repair_all(); } } printf("random: %d failures in 100 h at 1 per hour\n", n); CHECK(n > 70 && n < 130);
    a380x_failures_seed(0); for (i = 0, n = 0; i < 20 * 3600 * 10; ++i) { a380x_failures_update(0.1f, &f); if (a380x_failures_active(ids, 256)) { ++n; a380x_failures_repair_all(); } } CHECK(n > 5);
    a380x_failures_set_random(0); for (i = 0; i < 100000; ++i) a380x_failures_update(0.1f, &f); CHECK(a380x_failures_active(ids, 256) == 0);
    /* a reload clears our own inputs (eln.fail survives a reload today) */
    set(24108, 1); a380x_failures_plane_loaded(); CHECK(a380x_failures_active(ids, 256) == 0 && find("a380x/xp12/elec/fail/dc_bus1")->v[0] == 0);
    /* fire: the FIRE pushbutton and a bottle; nothing without the pushbutton, nothing while paused */
    set(26002, 1); for (i = 0; i < 2000; ++i) a380x_failures_extinguish(1, 0, 2, 0.02f); CHECK(a380x_failed(26002));
    for (i = 0; i < 2000; ++i) a380x_failures_extinguish(1, 1, 0, 0.02f); CHECK(a380x_failed(26002));
    for (i = 0; i < 2000; ++i) a380x_failures_extinguish(1, 1, 1, 0.0f); CHECK(a380x_failed(26002));
    for (i = 0; i < 490; ++i) a380x_failures_extinguish(1, 1, 1, 0.02f); CHECK(a380x_failed(26002)); for (i = 0; i < 20; ++i) a380x_failures_extinguish(1, 1, 1, 0.02f); CHECK(!a380x_failed(26002));
    set(26005, 1); for (i = 0; i < 260; ++i) a380x_failures_extinguish(4, 1, 2, 0.02f); CHECK(!a380x_failed(26005)); a380x_failures_extinguish(8, 1, 1, 1.0f); CHECK(a380x_failures_active(ids, 256) == 0);
    set(26502, 1); set(26503, 1); for (i = 0; i < 510; ++i) { a380x_failures_extinguish(5, 1, 1, 0.02f); a380x_failures_extinguish(6, 1, 1, 0.02f); a380x_failures_extinguish(7, 1, 0, 0.02f); } CHECK(!a380x_failed(26502) && a380x_failed(26503)); set(26503, 0);
    /* a bottle puts out one fire: its pushbutton stays pressed, the next smoke needs a new discharge (or the other bottle) */
    for (i = 0; i < 5; ++i) a380x_failures_extinguish(5, 1, 1, 0.02f);
    set(26501, 1); for (i = 0; i < 2000; ++i) a380x_failures_extinguish(5, 1, 1, 0.02f); CHECK(a380x_failed(26501) && a380x_failures_chapter(26) && !a380x_failures_chapter(29));
    a380x_failures_extinguish(5, 1, 0, 0.02f); for (i = 0; i < 510; ++i) a380x_failures_extinguish(5, 1, 1, 0.02f); CHECK(!a380x_failed(26501) && !a380x_failures_chapter(26));
    a380x_failures_extinguish(0, 1, 1, 0.02f); set(26001, 1); for (i = 0; i < 2000; ++i) a380x_failures_extinguish(0, 1, 1, 0.02f); CHECK(a380x_failed(26001));
    for (i = 0; i < 510; ++i) a380x_failures_extinguish(0, 1, 2, 0.02f); CHECK(!a380x_failed(26001));
    printf("failure module: %d rows, %d checks, %d failed\n", A380X_FAILURE_COUNT, checks, bad); return bad != 0;
}
