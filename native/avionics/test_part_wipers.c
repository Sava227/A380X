/* SPDX-License-Identifier: GPL-3.0-or-later
 * The wipers as the cockpit has them (a380x_cockpit_feedback.inc): the blades and the rain on the glass follow a380x/xp12/wipers/<side>_sweep.
 * Selectors, supply, pause, a plugin that is switched off, another aircraft, and nothing left behind at the end. Mock X-Plane. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"
#include "a380x_ovhd_lamps.h"
#include "a380x_elec_power.h"

/* ---- X-Plane ---- */
typedef struct { char name[96]; XPLMGetDatai_f gi; XPLMSetDatai_f si; XPLMGetDataf_f gf; void *r; int live; } Ref;
typedef struct { char name[96]; struct { XPLMCommandCallback_f call; void *r; } on[4]; int handlers; } Command;
static Ref refs[1200];
static Command commands[1200];
static int ref_count, command_count;
static double clock_s = 20000.0;                                                  /* X-Plane has run for some hours */

static Ref *ref(const char *name) { for (int k = 0; k < ref_count; ++k) if (refs[k].live && !strcmp(refs[k].name, name)) return &refs[k]; return NULL; }
XPLMDataRef XPLMFindDataRef(const char *name) { return ref(name); }
int XPLMGetDatai(XPLMDataRef r) { return ((Ref *)r)->gi(((Ref *)r)->r); }
void XPLMSetDatai(XPLMDataRef r, int v) { ((Ref *)r)->si(((Ref *)r)->r, v); }
int XPLMGetDatavi(XPLMDataRef r, int *v, int at, int n) { (void)r; (void)v; (void)at; (void)n; return 0; }
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf,
    XPLMGetDatad_f rd, XPLMSetDatad_f wd, XPLMGetDatavi_f rvi, XPLMSetDatavi_f wvi, XPLMGetDatavf_f rvf, XPLMSetDatavf_f wvf, XPLMGetDatab_f rb, XPLMSetDatab_f wb, void *r, void *w)
{
    Ref *d = &refs[ref_count++];
    (void)type; (void)writable; (void)wf; (void)rd; (void)wd; (void)rvi; (void)wvi; (void)rvf; (void)wvf; (void)rb; (void)wb; (void)w;
    assert(ref_count < 1200 && !ref(name));
    snprintf(d->name, sizeof d->name, "%s", name);
    d->gi = ri; d->si = wi; d->gf = rf; d->r = r; d->live = 1;
    return d;
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { Ref *d = r; assert(d->live); d->live = 0; }
static Command *command(const char *name) { for (int k = 0; k < command_count; ++k) if (!strcmp(commands[k].name, name)) return &commands[k]; return NULL; }
XPLMCommandRef XPLMFindCommand(const char *name) { return command(name); }
XPLMCommandRef XPLMCreateCommand(const char *name, const char *text) { Command *c = &commands[command_count++]; (void)text; assert(command_count < 1200); snprintf(c->name, sizeof c->name, "%s", name); return c; }
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f call, int before, void *r) { Command *k = c; (void)before; assert(k->handlers < 4); k->on[k->handlers].call = call; k->on[k->handlers++].r = r; }
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f call, int before, void *r)
{
    Command *k = c;
    int i = 0;
    (void)before;
    while (i < k->handlers && (k->on[i].call != call || k->on[i].r != r)) ++i;
    assert(i < k->handlers);
    k->on[i] = k->on[--k->handlers];
}
float XPLMGetElapsedTime(void) { return (float)clock_s; }                         /* a wall clock: it goes on while X-Plane is paused */
void XPLMDebugString(const char *text) { (void)text; }

/* ---- what the cockpit feedback takes from the other modules: nothing of it moves a wiper ---- */
#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
typedef struct { const char *name; size_t offset; int floating; } EfisField;
static const EfisField efis_fields[] = {{"none", 0, 0}};
static struct { int none; } efis[2];
static struct { int initialized, page, checklist, abnormal; uint32_t powered; struct { int warning_count, warning[16]; } warnings; } sda;
static struct { int locked; } cockpit_door;
static struct { int ready, ann_lt; } ovhd;
static A380XOvhdInputs ovhd_in;
enum { SD_STS = 12 };
static int plugin_enabled = 1, paused;
enum { ENR_PAUSED };
static int eln_rawi(int i) { (void)i; return paused; }
static int sda_hidden_warning(const int *w) { return !*w; }
static int fwsa_available(void) { return 0; }
static int fwsa_clr_pending(void) { return 0; }
static void adirs_set_source(int side, int inertial, int other) { (void)side; (void)inertial; (void)other; }
#include "a380x_cockpit_feedback.inc"
static int engs_start_fault(int engine) { (void)engine; return 0; }

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("%d: %s\n", __LINE__, #c); ++failures; } } while (0)
static const char *const side_name[2] = {"captain", "first_officer"};
static float blade(int side) { char n[64]; Ref *r; snprintf(n, sizeof n, "a380x/xp12/wipers/%s_sweep", side_name[side]); r = ref(n); assert(r); return r->gf(r->r); }
static void select_wiper(int side, int position) { char n[64]; snprintf(n, sizeof n, "a380x/xp12/wipers/%s_selector", side_name[side]); XPLMSetDatai(ref(n), position); }
static void press(const char *name) { Command *c = command(name); assert(c && c->handlers); for (int i = 0; i < c->handlers; ++i) c->on[i].call(c, xplm_CommandBegin, c->on[i].r); }
/* frames at 25 pictures a second; how often a blade turned back */
static int run(float seconds, int side)
{
    int turns = 0, up = 1;
    float before = blade(side);
    for (int k = 0; k < (int)(seconds * 25.f + .5f); ++k) {
        float s;
        clock_s += .04; cfb_update(); s = blade(side);
        CHECK(s >= 0.f && s <= 1.f && fabsf(s - before) < .2f);
        if (s != before && (s > before) != up) { up = !up; ++turns; }
        before = s;
    }
    return turns;
}
static void supply(unsigned buses) { a380x_power.available = 1; a380x_power.bus = buses; }

int main(void)
{
    const unsigned left = A380X_ELN_BIT(A380X_ELN_AC1), emergency = A380X_ELN_BIT(A380X_ELN_AC_ESS), right = A380X_ELN_BIT(A380X_ELN_AC2);
    (void)ovhd_in; (void)eln_rawi;                                                /* read for the lamps, and to know of a pause */
    supply(left | emergency | right);
    if (!cfb_init()) { puts("cockpit feedback did not start"); return 1; }
    run(3.f, 0); CHECK(blade(0) == 0.f && blade(1) == 0.f);
    /* the selector's two speeds, one side at a time; the other blade stays down */
    press("a380x/xp12/wipers/captain_selector_right"); CHECK(abs(run(60.f, 0) - 112) <= 2 && blade(1) == 0.f);
    press("a380x/xp12/wipers/captain_selector_right"); CHECK(abs(run(60.f, 0) - 158) <= 2);
    select_wiper(1, 1); CHECK(abs(run(60.f, 1) - 112) <= 2);
    /* OFF: down after one turn at the latest, and it stays there */
    select_wiper(0, 0); select_wiper(1, 0); run(1.2f, 0); CHECK(blade(0) == 0.f && blade(1) == 0.f); CHECK(run(5.f, 0) == 0);
    /* on the ram air turbine only the captain's; a blade that loses its supply goes down */
    select_wiper(0, 1); select_wiper(1, 1); run(.6f, 1); CHECK(blade(1) > 0.f);
    supply(emergency); run(1.2f, 1); CHECK(blade(1) == 0.f && run(3.f, 1) == 0); CHECK(run(3.f, 0) > 3);
    supply(right); run(1.2f, 0); CHECK(blade(0) == 0.f && run(3.f, 0) == 0 && run(3.f, 1) > 3);
    supply(left | emergency | right); run(.3f, 0);
    /* X-Plane paused: the blades stand still, as their sound does, and go on from there */
    while (blade(0) < .3f || blade(0) > .7f) run(.04f, 0);
    {
        float at[2] = {blade(0), blade(1)};
        paused = 1; run(5.f, 0); CHECK(blade(0) == at[0] && blade(1) == at[1]);
        paused = 0; run(.08f, 0); CHECK(blade(0) != at[0]);
        at[0] = blade(0); clock_s += 30.; cfb_update(); CHECK(blade(0) == at[0]); /* a long stop between two frames is no jump */
    }
    plugin_enabled = 0; run(1.2f, 0); CHECK(blade(0) == 0.f && blade(1) == 0.f); plugin_enabled = 1;
    run(.4f, 0); CHECK(blade(0) > 0.f); cfb_reset(); CHECK(blade(0) == 0.f); run(2.f, 0); CHECK(blade(0) == 0.f);        /* another aircraft: OFF */
    cfb_shutdown();
    for (int k = 0; k < ref_count; ++k) CHECK(!refs[k].live);
    for (int k = 0; k < command_count; ++k) CHECK(!commands[k].handlers);
    if (failures) { printf("wipers: %d of %d checks failed\n", failures, checks); return 1; }
    printf("wipers: selectors, speeds, supply, pause, end: %d checks\n", checks);
    return 0;
}
