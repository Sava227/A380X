/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_eng_wobble.inc behind a380x_wing_flex.inc against a mock of X-Plane: straight while parked, a hard landing nods the engines and
 * they come to rest, a broken value holds them only as long as it lasts, a new flight and a disabled plugin leave them straight. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct { char name[80]; float f; int i; XPLMGetDatavf_f read; } Ref;
static Ref refs[40];
static int ref_count, checks;
#define CHECK(c) do { ++checks; assert(c); } while (0)

static Ref *ref(const char *name)
{
    int k = 0;
    while (k < ref_count && strcmp(refs[k].name, name)) ++k;
    if (k == ref_count) { assert(k < 40); snprintf(refs[ref_count++].name, sizeof refs->name, "%s", name); }
    return &refs[k];
}
XPLMDataRef XPLMFindDataRef(const char *name) { return ref(name); }
float XPLMGetDataf(XPLMDataRef r) { return ((Ref *)r)->f; }
int XPLMGetDatai(XPLMDataRef r) { return ((Ref *)r)->i; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int at, int n) { (void)at; for (int k = 0; k < n; ++k) v[k] = ((Ref *)r)->f; return n; }
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf_,
    XPLMGetDatad_f rd, XPLMSetDatad_f wd, XPLMGetDatavi_f rvi, XPLMSetDatavi_f wvi, XPLMGetDatavf_f rvf, XPLMSetDatavf_f wvf, XPLMGetDatab_f rb, XPLMSetDatab_f wb, void *r, void *w)
{
    (void)type; (void)ri; (void)wi; (void)rf; (void)wf_; (void)rd; (void)wd; (void)rvi; (void)wvi; (void)wvf; (void)rb; (void)wb; (void)r; (void)w;
    assert(!writable);
    ref(name)->read = rvf;
    return ref(name);
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { ((Ref *)r)->read = NULL; }

#include "a380x_wing_flex.inc"
#include "a380x_eng_wobble.inc"

static float most;                                          /* largest nod or sway since the last look, any engine */
static void fly(float seconds, float g, float roll_rate)
{
    ref("sim/flightmodel/forces/g_nrml")->f = g;
    ref("sim/flightmodel/position/P")->f = roll_rate;
    for (int n = (int)(seconds * 30.f); n > 0; --n) {
        float v[8];
        wf_update(1.f / 30.f); ew_update(1.f / 30.f);
        CHECK(ref("a380x/xp12/eng/wobble_pitch_deg")->read(NULL, v, 0, 4) == 4 && ref("a380x/xp12/eng/wobble_yaw_deg")->read(NULL, v + 4, 0, 4) == 4);
        for (int k = 0; k < 8; ++k) { CHECK(isfinite(v[k]) && fabsf(v[k]) <= 1.5f); most = fmaxf(most, fabsf(v[k])); }
    }
}
static float swing(void) { float m = most; most = 0.f; return m; }

int main(void)
{
    wf_init(); ew_init();
    ref("sim/flightmodel/weight/m_total")->f = 400000.f; ref("sim/flightmodel/forces/fnrml_gear")->f = 400000.f * 9.8f;
    ref("sim/flightmodel/weight/m_fuel")->f = 10000.f;
    fly(1.f, -3.f, 40.f); fly(1.f, 4.f, -40.f); fly(20.f, 1.f, 0.f);                     /* X-Plane puts the aircraft on its place */
    CHECK(swing() < 0.02f);
    fly(0.25f, 2.6f, 0.f); fly(6.f, 1.f, 0.f);                                           /* a hard landing */
    CHECK(swing() > 0.3f);
    fly(1.f, 1.f, 0.f); CHECK(swing() < 0.03f);                                          /* and at rest again */
    for (int k = 0; k < 3; ++k) {                                                        /* one broken value each, then another bump */
        ref(k == 0 ? "sim/flightmodel/position/P" : k == 1 ? "sim/flightmodel/forces/g_nrml" : "sim/flightmodel/forces/g_side")->f = NAN;
        ew_update(1.f / 30.f);
        ref("sim/flightmodel/forces/g_side")->f = 0.f;
        fly(4.f, 1.f, 0.f); (void)swing(); fly(0.25f, 2.6f, 0.f); CHECK(swing() > 0.3f);
    }
    ew_new_flight(); fly(0.1f, 1.f, 0.f); CHECK(swing() == 0.f);
    fly(1.f, 6.f, 60.f); fly(20.f, 1.f, 0.f); CHECK(swing() < 0.02f);                    /* the bumps of the new place */
    fly(0.25f, 2.6f, 30.f); fly(0.5f, 1.f, 0.f); CHECK(swing() > 0.3f);
    ew_shutdown(); wf_shutdown();
    for (int k = 0; k < ref_count; ++k) CHECK(!refs[k].read);
    printf("engine wobble adapter: all %d checks passed\n", checks);
    return 0;
}
