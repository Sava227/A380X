/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { N2=1, RUN, MIX, IGN, CLOCK, PAUSE, REPLAY, APU_N1, DUCT, GROUND_AIR, XP_STARTER, ON_GROUND };
typedef void *XPLMCommandRef;
typedef void *XPLMDataRef;
typedef int (*GetInts)(void *, int *, int, int);
enum { xplmType_IntArray = 16 };
static int plugin_enabled = 1;
static struct { struct { int position; } position[1]; } cfb;
static struct { int apu_avail, apu_bleed, pb[4]; } ovhd_in;
static float n2[4], mix[4], wall, sim, apu_n1, duct;
static int ground_air, on_ground = 1, run[4], ign[8], holding[4], starts[4], paused, replay, short_n2, xp_starter[4], published;
static GetInts starting_get;
static char last_line[400];
static int cfb_index(const char *name) { return strcmp(name, "eng_start/selector") ? -1 : 0; }
static int a380x_ovhd_find(const char *name) { return name[9]-'1'; }
static XPLMCommandRef XPLMFindCommand(const char *name) { return (void *)(intptr_t)(name[strlen(name)-1]-'0'); }
static XPLMDataRef XPLMFindDataRef(const char *name)
{
    static const char *const refs[] = { "", "N2_percent", "ENGN_running", "mixture_ratio",
        "igniter_on", "total_flight_time_sec", "paused", "is_in_replay", "APU_N1_percent", "bleed_available_center", "gpu_bleed", "starter_is_running", "onground_any" };
    for (unsigned i=1; i<sizeof(refs)/sizeof(refs[0]); ++i)
        if (strstr(name, refs[i])) return (void *)(intptr_t)i;
    return NULL;
}
static void XPLMCommandBegin(XPLMCommandRef ref) { ++holding[(intptr_t)ref-1]; ++starts[(intptr_t)ref-1]; }
static void XPLMCommandEnd(XPLMCommandRef ref) { --holding[(intptr_t)ref-1]; }
static void XPLMDebugString(const char *s) { snprintf(last_line, sizeof(last_line), "%s", s); }
/* what the pilot reads: on a tablet, or in X-Plane's message line while both are dark */
static char told[400];
static int tells, spoken, tablet_lit = 1;
static void XPLMSpeakString(const char *s) { ++spoken; snprintf(told, sizeof(told), "%s", s); }
#include "a380x_efb.h"
int a380x_efb_shown(void) { return tablet_lit; }
void a380x_efb_tell(A380XEfbTell kind, const char *text) { tells += kind == A380X_EFB_NOTICE; snprintf(told, sizeof(told), "%s", text); }
static XPLMDataRef XPLMRegisterDataAccessor(const char *name, int type, int writable, void *a, void *b, void *c, void *d, void *e,
    void *f, GetInts get, void *g, void *h, void *i, void *j, void *k, void *l, void *m)
{
    (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;(void)j;(void)k;(void)l;(void)m;
    if (strcmp(name, "a380x/xp12/eng_start/starting") || type != xplmType_IntArray || writable) return NULL;
    starting_get = get; ++published;
    return (void *)(intptr_t)99;
}
static void XPLMUnregisterDataAccessor(XPLMDataRef ref) { if ((intptr_t)ref == 99) { --published; starting_get = NULL; } }
float XPLMGetElapsedTime(void) { return wall; }
float XPLMGetDataf(XPLMDataRef ref)
{
    switch ((intptr_t)ref) { case CLOCK: return sim; case APU_N1: return apu_n1; case DUCT: return duct; default: return NAN; }
}
int XPLMGetDatai(XPLMDataRef ref) { return (intptr_t)ref == PAUSE ? paused : (intptr_t)ref == GROUND_AIR ? ground_air : (intptr_t)ref == ON_GROUND ? on_ground : replay; }
static int XPLMGetDatavf(XPLMDataRef ref, float *dst, int offset, int count)
{
    if ((intptr_t)ref == N2 && short_n2) return 0;
    memcpy(dst, ((intptr_t)ref == N2 ? n2 : mix)+offset, (size_t)count*sizeof(*dst)); return count;
}
static int XPLMGetDatavi(XPLMDataRef ref, int *dst, int offset, int count)
{
    memcpy(dst, ((intptr_t)ref == RUN ? run : (intptr_t)ref == XP_STARTER ? xp_starter : ign)+offset, (size_t)count*sizeof(*dst)); return count;
}
static void XPLMSetDatavi(XPLMDataRef ref, int *src, int offset, int count)
{
    if ((intptr_t)ref == IGN) memcpy(ign+offset, src, (size_t)count*sizeof(*src));
}
#ifndef ENG_START_SOURCE
#define ENG_START_SOURCE "a380x_eng_start.inc"
#endif
#include ENG_START_SOURCE

static int errors, checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++errors; fprintf(stderr, "line %d: %s\n", __LINE__, #expr); } } while (0)
static void advance(float dt, float real) { sim += dt; wall += real; engs_update(); }
static int starting(int engine)
{
    int v[4] = {-1, -1, -1, -1};
    return starting_get && starting_get(NULL, v, engine, 1) == 1 ? v[0] : -1;
}
static void reset(void)
{
    engs_shutdown();
    memset(n2,0,sizeof(n2)); memset(run,0,sizeof(run)); memset(mix,0,sizeof(mix));
    memset(ign,0,sizeof(ign)); memset(xp_starter,0,sizeof(xp_starter)); ground_air=0; last_line[0]=0; memset(holding,0,sizeof(holding)); memset(starts,0,sizeof(starts));
    memset(&ovhd_in,0,sizeof(ovhd_in));
    apu_n1=100; duct=.9f; sim=wall=0; paused=replay=short_n2=0; cfb.position[0].position=ENGS_NORM;
    CHECK(engs_init());
}
static void prepare_auto(void)
{
    reset();
    ovhd_in.apu_avail=ovhd_in.apu_bleed=1;
    advance(0,0);
    cfb.position[0].position=ENGS_IGN_START;
    mix[0]=1;
    advance(.1f, .1f);
}
/* X-Plane's engine as measured (start_model fits, engine_behaviour.md): a starter with all of the air gives 2 points
 * of N2 per second, one that shares it gives `share` of that, below 0 the engine runs down; the core lights at 20 %
 * and accelerates by itself from 40 % (`alone` points per second at 50 %), settling at 69.5 %. sustain: a core that
 * runs up by itself only above this speed and falls back below it. */
static float share = .5f, alone = .7f, sustain = 40;
static void plant(float dt)
{
    int on = 0;
    for (int i=0; i<4; ++i) on += holding[i];
    for (int i=0; i<4; ++i) {
        float rate = holding[i] ? (on > 1 ? 2*share : 2) * (n2[i] < 45 ? 1 : fmaxf(0, 1-(n2[i]-45)/25)) : 0;
        if (mix[i] > .5f && n2[i] >= 20 && ign[i]) run[i] = 1;
        if (mix[i] <= .5f) run[i] = 0;
        if (run[i] && n2[i] >= 40 && n2[i] < sustain) rate -= .05f*(sustain-n2[i]);
        else if (run[i] && n2[i] >= 40) rate += alone * fminf(1, (69.5f-n2[i])/4);
        else if (!holding[i]) rate -= .06f*n2[i];
        n2[i] = fmaxf(0, n2[i] + rate*dt);
    }
}
static float run_until_idle(int count, float limit)
{
    float t0 = sim;
    int left = count;
    while (left && sim-t0 < limit) {
        plant(.05f);
        advance(.05f,.05f);
        left = count;
        for (int i=0; i<4; ++i) left -= engs.at_idle[i];
    }
    return sim-t0;
}
static void four_masters(void)
{
    reset();
    ovhd_in.apu_avail=ovhd_in.apu_bleed=1;
    advance(0,0);
    cfb.position[0].position=ENGS_IGN_START;
}
int main(void)
{
    prepare_auto();
    paused=1;
    advance(0, 50); CHECK(!holding[0]);
    paused=0;
    advance(.4f, 10); CHECK(!holding[0]);
    for (int i=0; i<4; ++i) advance(.4f, .8f);
    CHECK(holding[0]==1 && ign[0] && starts[0]==1);
    ign[3]=1;  /* another owner */
    for (int i=0; i<4; ++i) advance(.25f, 40);
    CHECK(holding[0]==1 && !engs_start_fault(0));
    CHECK(starting(0)==1 && starting(1)==0);
    run[0]=1; n2[0]=49.9f; advance(.25f, .25f);
    CHECK(holding[0]==1);
    n2[0]=50.1f; advance(.25f, .25f);
    CHECK(holding[0]==0 && ign[0] && starting(0)==1);       /* the start valve closes, the engine still runs up */
    for (int i=0; i<80; ++i) { n2[0]=fminf(69.5f, n2[0]+.2f); advance(.25f, .25f); CHECK(holding[0]==0 || n2[0]<50); }
    for (int i=0; i<24; ++i) advance(.25f, .25f);
    CHECK(holding[0]==0 && ign[0] && starting(0)==1);       /* idle; continuous ignition in IGN START; AVAIL on the E/WD */
    for (int i=0; i<24; ++i) advance(.25f, .25f);
    CHECK(engs.at_idle[0] && starting(0)==0);               /* ... for ten seconds */
    CHECK(strstr(last_line,"engine 1 at idle") && strstr(last_line,"starter off after"));
    engs_release(); CHECK(!ign[0] && ign[3]);

    /* no APU: the air starter unit turns the engines */
    prepare_auto();
    ovhd_in.apu_avail=ovhd_in.apu_bleed=0; apu_n1=0;
    for (int i=0; i<6; ++i) advance(.4f,.4f);
    CHECK(!holding[0]);
    ground_air=1;
    for (int i=0; i<2; ++i) advance(.4f,.4f);
    CHECK(holding[0]==1 && ign[0]);
    ground_air=0; advance(.2f,.2f); CHECK(!holding[0]);

    prepare_auto();
    mix[1]=1;
    apu_n1=65; duct=.38f;
    for (int i=0; i<6; ++i) advance(.4f,.4f);
    CHECK(!holding[0] && !holding[1]); /* APU annunciation alone is not ready */
    apu_n1=100; duct=0;
    advance(.2f,.2f); CHECK(!holding[0] && !holding[1]);
    duct=1.1f;
    advance(.2f,.2f); CHECK(holding[0]==1 && holding[1]==0 && !ign[1]);
    duct=0;
    advance(.2f,.2f); CHECK(holding[0]==1 && holding[1]==0 && !ign[1]); /* under-load pressure pulse */
    apu_n1=0;
    advance(.2f,.2f); CHECK(!holding[0] && !holding[1] && !ign[0] && !ign[1]);

    prepare_auto();
    mix[1]=1;
    for (int i=0; i<5; ++i) advance(.4f,.4f);
    CHECK(holding[0]==1 && !holding[1] && !ign[1]);
    run[0]=1; n2[0]=45; advance(.25f,.25f);
    CHECK(holding[0]==1 && !holding[1]); /* the first still needs the air */
    n2[0]=50.2f; advance(.25f,.25f);
    n2[0]=50.4f; advance(.25f,.25f);
    CHECK(!holding[0] && holding[1]==1 && ign[1] && !engs_start_fault(1) && starting(0)==1 && starting(1)==1);
    cfb.position[0].position=ENGS_NORM; advance(.1f,.1f);
    CHECK(!holding[0] && !holding[1] && !ign[0] && !ign[1]);

    prepare_auto();
    for (int i=0; i<5; ++i) advance(.4f, .4f);
    CHECK(holding[0]==1);
    replay=1; advance(0, .1f); CHECK(!holding[0] && !ign[0]);
    replay=0; run[0]=1; n2[0]=63; advance(.1f,.1f);
    CHECK(!holding[0] && ign[0]); /* observed already-running engine */
    short_n2=1; advance(.1f,.1f); CHECK(!ign[0]);

    reset();
    advance(0,0);
    cfb.position[0].position=ENGS_IGN_START; mix[0]=1;
    run[0]=1; n2[0]=54;
    advance(.1f,.1f);
    for (int i=0; i<5; ++i) { n2[0]+=.4f; advance(.4f,.4f); }
    CHECK(!holding[0]); /* the recipient is not its own air source */
    n2[0]=30; advance(.1f,.1f);
    CHECK(!holding[0]);
    run[1]=1; n2[1]=69; advance(.1f,.1f); CHECK(holding[0]==1);

    reset();
    ovhd_in.apu_avail=ovhd_in.apu_bleed=1;
    advance(0,0);
    cfb.position[0].position=ENGS_CRANK; ovhd_in.pb[2]=1;
    advance(.1f,.1f); CHECK(holding[2]==1 && !ign[2]);
    for (int i=0; i<243; ++i) advance(.5f,.5f);
    CHECK(!holding[2] && engs_start_fault(2));
    cfb.position[0].position=ENGS_IGN_START; mix[2]=0;
    advance(.1f,.1f); CHECK(holding[2]==1 && !ign[2] && !engs_start_fault(2));
    mix[2]=1; advance(.1f,.1f); CHECK(holding[2]==1 && ign[2]);
    cfb.position[0].position=ENGS_NORM; advance(.1f,.1f);
    CHECK(!holding[2] && !ign[2]);

    /* all four MASTERs at once on the APU: one starter after the other, each leaves at 50 % */
    four_masters();
    for (int i=0; i<4; ++i) mix[i]=1;
    {
        float t = run_until_idle(4, 600);
        printf("four engines, all MASTERs at once: %.0f s\n", t);
        CHECK(t > 90 && t < 190 && !engs.no_pair && !engs.hold_to_idle);
        CHECK(starting(0)==0 && starting(3)==1);
        for (int i=0; i<220; ++i) { plant(.05f); advance(.05f,.05f); }
        for (int i=0; i<4; ++i) CHECK(starts[i]==1 && !holding[i] && run[i] && !starting(i));
    }
    /* as the crew does it: 1 and 2, and 3 and 4 when those run: the second pair turns together on the engines' air */
    four_masters();
    mix[0]=mix[1]=1;
    {
        float t = run_until_idle(2, 300), pair;
        int together = 0;
        mix[2]=mix[3]=1;
        for (int i=0; i<200; ++i) { plant(.05f); advance(.05f,.05f); together += holding[2] && holding[3]; }
        CHECK(together > 150 && !engs.no_pair);
        pair = 10 + run_until_idle(4, 300);
        printf("1 and 2: %.0f s, 3 and 4 together: %.0f s\n", t, pair);
        for (int i=0; i<4; ++i) CHECK(starts[i]==1 && engs.at_idle[i]);
    }
    /* the air of two engines is not enough (none, or a quarter each): the later one goes back to the queue,
     * once for the session, and nothing is lost but a few seconds */
    for (int quarter=0; quarter<2; ++quarter) {
        four_masters();
        share=.25f*(float)quarter;
        mix[0]=mix[1]=1;
        run_until_idle(2, 300);
        mix[2]=mix[3]=1;
        float t = run_until_idle(4, 600);
        printf("3 and 4 without air for two (%.0f %%): %.0f s\n", 100*share, t);
        CHECK(t < 100 && engs.no_pair==1 && !engs.hold_to_idle && starts[2]==1 && starts[3]==2);
        CHECK(!engs_start_fault(2) && !engs_start_fault(3));
        for (int i=0; i<4; ++i) CHECK(engs.at_idle[i] && !holding[i]);
    }
    /* never two starters on the APU alone */
    four_masters();
    share=.5f;
    mix[0]=mix[1]=1;
    for (int i=0; i<400; ++i) { plant(.05f); advance(.05f,.05f); CHECK(holding[0]+holding[1]<=1); }
    /* a core that does not run up from 50 % alone: the starter comes back and stays until idle, also for the next */
    four_masters();
    alone=.02f;
    mix[0]=1;
    {
        float t = run_until_idle(1, 300);
        printf("weak core: %.0f s, starter engaged %d times\n", t, starts[0]);
        CHECK(t < 200 && engs.hold_to_idle==1 && starts[0]==2 && !engs_start_fault(0));
        mix[1]=1;
        for (int i=0; i<4000 && !engs.at_idle[1]; ++i) {
            plant(.05f); advance(.05f,.05f);
            if (run[1] && n2[1]>=50 && !engs.at_idle[1]) CHECK(holding[1]==1);
        }
        CHECK(engs.at_idle[1] && starts[1]==1);
    }
    /* ... and with all MASTERs on, when the next one is already turned as the first begins to fall back: that one has its fuel,
     * so it gets the air at once and the next begins again after it */
    for (int core=0; core<2; ++core) {
        float low = 99, without = 0, t;
        four_masters();
        alone = core ? .7f : .02f; sustain = core ? 56 : 40;
        for (int i=0; i<4; ++i) mix[i]=1;
        for (t=0; t<600 && !(engs.at_idle[0] && engs.at_idle[1] && engs.at_idle[2] && engs.at_idle[3]); t+=.05f) {
            plant(.05f); advance(.05f,.05f);
            CHECK(holding[0]+holding[1]+holding[2]+holding[3] <= 2);
            if (engs.hold_to_idle && !engs.at_idle[0]) { low = fminf(low, n2[0]); without += holding[0] ? 0 : .05f; }
        }
        printf("weak core %d, all MASTERs at once: %.0f s, engine 1 down to %.0f %% N2, %.1f s without its starter\n", core+1, t, low, without);
        CHECK(low > 47 && without < 1 && t < 330 && !engs.no_pair);
        for (int i=0; i<4; ++i) CHECK(engs.at_idle[i] && !engs_start_fault(i) && starts[i] <= 2);
    }
    alone=.7f; sustain=40;
    /* flame-out during the run-up: the starter takes it again */
    four_masters();
    alone=.7f;
    mix[0]=1;
    while (n2[0]<56 && sim<200) { plant(.05f); advance(.05f,.05f); }
    CHECK(!holding[0] && starting(0)==1);
    run[0]=0; n2[0]=30; ign[0]=1; advance(.05f,.05f);
    CHECK(holding[0]==1 && starts[0]==2);
    /* MASTER OFF during the run-up ends the start */
    run[0]=1; n2[0]=52; advance(.05f,.05f); CHECK(!holding[0] && starting(0)==1);
    mix[0]=0; run[0]=0; advance(.05f,.05f); CHECK(!holding[0] && !starting(0) && !ign[0]);
    /* X-Plane's own start command: published as starting until idle, nothing is held by us */
    reset();
    advance(.1f,.1f);
    xp_starter[2]=1; n2[2]=20; advance(.1f,.1f); CHECK(starting(2)==1 && !holding[2]);
    xp_starter[2]=0; run[2]=1; n2[2]=55; advance(.1f,.1f); CHECK(starting(2)==1);
    for (int i=0; i<200; ++i) { n2[2]=fminf(69.5f,n2[2]+.1f); advance(.1f,.1f); }
    CHECK(engs.at_idle[2] && starting(2)==1);
    for (int i=0; i<60; ++i) advance(.1f,.1f);
    CHECK(starting(2)==0);
    /* a replay of a start: what X-Plane recorded, forwards and backwards. Its starter leaves at 50 %, the engine still starts */
    reset();
    advance(.1f,.1f);
    replay=1;
    xp_starter[0]=1; n2[0]=20; advance(0,.1f); CHECK(starting(0)==1 && starting(1)==0 && !holding[0]);
    xp_starter[0]=0; run[0]=1; n2[0]=55; advance(0,.1f); CHECK(starting(0)==1);
    n2[0]=69; advance(0,.1f); CHECK(starting(0)==0);
    n2[0]=45; advance(0,.1f); CHECK(starting(0)==1);
    run[0]=0; n2[0]=30; advance(0,.1f); CHECK(starting(0)==0);
    replay=0; run[0]=0; n2[0]=0; advance(.1f,.1f); CHECK(starting(0)==0 && !holding[0]);
    /* no bleed air: the pilot reads why, once for every try and not for a gap of a second */
    {
        static const struct { int avail, bleed; float speed, duct; const char *says; } no_air[] = {
            {0, 0, 0, 0, "Start the APU"}, {0, 1, 0, 0, "Start the APU"}, {1, 0, 100, 0, "Switch APU BLEED on"}, {1, 1, 65, .4f, "APU"}, {1, 1, 100, 0, "bleed ducts"}};
        for (int k=0; k<10; ++k) {
            prepare_auto();
            tablet_lit=k%2; tells=spoken=0; told[0]=0;
            mix[2]=1;                                       /* two engines, one line */
            ovhd_in.apu_avail=no_air[k/2].avail; ovhd_in.apu_bleed=no_air[k/2].bleed; apu_n1=no_air[k/2].speed; duct=no_air[k/2].duct;
            for (int i=0; i<25; ++i) advance(.1f,.1f);
            CHECK(!tells && !spoken);
            for (int i=0; i<600; ++i) advance(.1f,.1f);
            CHECK(tells==(tablet_lit!=0) && spoken==(tablet_lit==0) && strstr(told,"ENG 1") && strstr(told,no_air[k/2].says) && strlen(told)<125 && !holding[0]);
            mix[0]=mix[2]=0; advance(.1f,.1f); mix[2]=1;
            for (int i=0; i<60; ++i) advance(.1f,.1f);
            CHECK(tells+spoken==2 && strstr(told,"ENG 3"));
            ovhd_in.apu_avail=ovhd_in.apu_bleed=1; apu_n1=100; duct=.9f;
            for (int i=0; i<20; ++i) advance(.1f,.1f);
            CHECK(holding[2]==1 && tells+spoken==2);
            for (int n=0; n<20; ++n) { duct=apu_n1=0; for (int i=0; i<10; ++i) advance(.1f,.1f); duct=.9f; apu_n1=100; for (int i=0; i<10; ++i) advance(.1f,.1f); }
            CHECK(holding[2]==1 && tells+spoken==2);
        }
        for (on_ground=0; on_ground<2; ++on_ground) {         /* the air starter stands on the apron */
            prepare_auto(); ovhd_in.apu_avail=0; told[0]=0;
            for (int i=0; i<60; ++i) advance(.1f,.1f);
            CHECK(strstr(told,"Start the APU and switch APU BLEED on") && !strstr(told,"air starter")==!on_ground);
        }
        on_ground=1;
        prepare_auto(); tells=spoken=0;                        /* the start was given up after 120 s (START FAULT): it waits for the switch, not for air */
        for (int i=0; i<1300; ++i) advance(.1f,.1f);
        CHECK(engs_start_fault(0));
        ovhd_in.apu_bleed=0;
        for (int i=0; i<100; ++i) advance(.1f,.1f);
        CHECK(tells+spoken==0);
        mix[0]=0; advance(.1f,.1f); mix[0]=1;
        for (int i=0; i<60; ++i) advance(.1f,.1f);
        CHECK(tells+spoken==1 && strstr(told,"Switch APU BLEED on"));
        tablet_lit=1;
        four_masters();
        tells=0;
        for (int i=0; i<4; ++i) mix[i]=1;
        run_until_idle(4, 600);
        CHECK(tells==0 && spoken<=10);                      /* a queue is no fault */
    }
    /* the presets wait for the idle, not for the end of the starter */
    four_masters();
    for (int i=0; i<4; ++i) mix[i]=1;
    for (int k=0; k<3200; ++k) {
        plant(.05f); advance(.05f,.05f);
        for (int i=0; i<4; ++i) if (run[i] && n2[i]>50) CHECK(engs_running_up(i) == !engs.at_idle[i]);
    }
    CHECK(engs.at_idle[3] && !engs_running_up(3) && !engs_running_up(-1) && !engs_running_up(4));
    cfb.position[0].position=ENGS_NORM; run[3]=1; n2[3]=57;      /* one that hangs without its starter does not hold a preset for ever */
    for (int k=0; k<1400; ++k) advance(.05f,.05f);
    CHECK(!engs_running_up(3));
    /* 16 times the speed at 10 pictures a second: every frame holds 1.6 s, and the start goes on as ever */
    four_masters();
    for (int i=0; i<4; ++i) mix[i]=1;
    for (int k=0; k<300; ++k) { for (int part=0; part<16; ++part) plant(.1f); advance(1.6f,.1f); }
    CHECK(engs.at_idle[0] && engs.at_idle[1] && engs.at_idle[2] && engs.at_idle[3] && !holding[0] && !holding[1] && !holding[2] && !holding[3]);
    /* dry crank of two engines on the air starter unit: motoring speed is no lack of air */
    reset();
    ground_air=1; advance(0,0);
    cfb.position[0].position=ENGS_CRANK; ovhd_in.pb[0]=ovhd_in.pb[1]=1;
    for (int i=0; i<100; ++i) { n2[0]=n2[1]=28; advance(.25f,.25f); }
    CHECK(holding[0]==1 && holding[1]==1 && !engs.no_pair);
    engs_shutdown();
    CHECK(published==0 && starting_get==NULL);
    printf("eng_start_adapter: %d/%d passed\n", checks-errors, checks);
    return errors ? EXIT_FAILURE : EXIT_SUCCESS;
}
