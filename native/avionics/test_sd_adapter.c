/* SPDX-License-Identifier: GPL-3.0-or-later
 * Reuse the mock SDK/GL fixture, not browser events or a running simulator.
 */
#define main mfd_fixture_main
#include "test_mfd_adapter.c"
#undef main
#include "a380x_ewd_data.h"
static int xpkit_draw_sd(void) {return 0;}
/* The native FWS is absent in this test: the SD keeps its own ECP handling. */
static int fwsa_available(void) { return 0; }
static int fwsa_clr_pending(void) { return 0; }
static int fwsa_fail_page(void) { return -1; }
static int fwsa_status_requested(void) { return 0; }
static int fwsa_status_normal(void) { return 1; }
static int fwsa_auto_page(void) { return -1; }
/* The taxi camera (a380x_etacs.inc) on the VIDEO page. */
static int camera_drawn,camera_new;
#define SDA_CAMERA_OVERLAY() ((void)++camera_drawn)
#define SDA_CAMERA_CHANGED() (camera_new&&camera_new--)
/* The ATC mailbox below the page, as a380x_cpdlc_adapter.inc puts it there; here it takes no touches. */
#include "a380x_cpdlc_box.h"
static Cpdlc box_core;
static CpdBox box_view;
static void box_draw(MfdDrawList *list) { cpd_box_draw(list,&box_core,&box_view); }
#define SDA_MAILBOX_DRAW box_draw
#define SDA_MAILBOX_TOUCH NULL
#define SDA_MAILBOX_CURSOR NULL
#include "a380x_sd_adapter.inc"

static float raw[32];
static int raw_count=4;
static float raw_scalar(void *r) { (void)r;return raw[0]; }
static int raw_int(void *r) { (void)r;return (int)raw[0]; }
static int raw_array(void *r,float *out,int at,int count)
{
    (void)r;
    if(!out) return raw_count;
    if(at<0 || at>=raw_count) return 0;
    if(count>raw_count-at)count=raw_count-at;
    memcpy(out,raw+at,(size_t)count*sizeof(float));return count;
}
static void raw_write(void *r,float *in,int at,int count)
{ (void)r;assert(at==18&&count==1);raw[18]=in[0]; }
static void add_raw(const char *name,XPLMDataTypeID type)
{
    XPLMRegisterDataAccessor(name,type,0,raw_int,NULL,raw_scalar,NULL,NULL,NULL,NULL,NULL,
                            raw_array,raw_write,NULL,NULL,NULL,NULL);
}
static MockDevice *sd_device(void)
{
    for(int i=mock_device_count-1;i>=0;--i)
        if(mock_devices[i].alive&&!strcmp(mock_devices[i].id,SDA_DEVICE))return &mock_devices[i];
    return NULL;
}

static void test_eng_button(const EwdData *engines)
{
    MockRef *press=XPLMFindDataRef(SDA_ENG_PREFIX "press_ratio");
    MockRef *selected=XPLMFindDataRef(SDA_ENG_PREFIX "selected");
    CHECK(press&&selected&&!press->writable&&!selected->writable);
    CHECK(press->types==xplmType_Float&&selected->types==xplmType_Float);
    sda_plane_loaded();sda_update(.01f,1,engines);
    CHECK(XPLMGetDataf(press)==0&&XPLMGetDataf(selected)==1);
    int before=sda.action_count;
    run_command(SDA_PREFIX "engine",xplm_CommandBegin);
    run_command(SDA_PREFIX "engine",xplm_CommandEnd); /* release immediately */
    CHECK(sda.action_count==before+1&&sda.page==SD_ENGINE);
    sda_update(.05f,1,engines);
    CHECK(fabsf(XPLMGetDataf(press)-.5f)<.0001f);
    CHECK(XPLMGetDataf(selected)==1);
    sda_update(.05f,1,engines);CHECK(fabsf(XPLMGetDataf(press)-1)<.0001f);
    sda_update(.075f,1,engines);CHECK(fabsf(XPLMGetDataf(press)-.5f)<.0001f);
    sda_update(.08f,1,engines);CHECK(XPLMGetDataf(press)==0&&XPLMGetDataf(selected)==1);
    /* No command End at all: motion still returns and Continue never acts. */
    before=sda.action_count;run_command(SDA_PREFIX "engine",xplm_CommandBegin);
    for(int i=0;i<30;++i){run_command(SDA_PREFIX "engine",xplm_CommandContinue);sda_update(.01f,1,engines);}
    CHECK(sda.action_count==before+1&&XPLMGetDataf(press)==0);
    run_command(SDA_PREFIX "hyd",xplm_CommandBegin);
    CHECK(sda.page==SD_HYD&&XPLMGetDataf(selected)==0);
    run_command(SDA_PREFIX "engine",xplm_CommandBegin);sda_update(.03f,1,engines);
    CHECK(XPLMGetDataf(press)>0&&XPLMGetDataf(selected)==1);
    float position=XPLMGetDataf(press);
    run_command(SDA_PREFIX "engine",xplm_CommandBegin);
    CHECK(XPLMGetDataf(press)==position);
    sda_update(.30f,1,engines);CHECK(XPLMGetDataf(press)==0);
    run_command(SDA_PREFIX "checklist",xplm_CommandBegin);CHECK(XPLMGetDataf(selected)==0);
    run_command(SDA_PREFIX "checklist",xplm_CommandBegin);CHECK(XPLMGetDataf(selected)==1);
    run_command(SDA_PREFIX "abnormal_procedures",xplm_CommandBegin);CHECK(XPLMGetDataf(selected)==0);
    run_command(SDA_PREFIX "engine",xplm_CommandBegin);sda_update(.05f,1,engines);
    sda_disable();CHECK(XPLMGetDataf(press)==0&&XPLMGetDataf(selected)==0);
    sda_update(.01f,1,engines);run_command(SDA_PREFIX "engine",xplm_CommandBegin);
    sda_update(.05f,1,engines);sda_plane_loaded();CHECK(XPLMGetDataf(press)==0);
    sda_update(.01f,0,engines);CHECK(XPLMGetDataf(selected)==0);
    sda_update(.01f,1,engines);CHECK(XPLMGetDataf(selected)==1);
    /* The same elapsed time yields the same position at multiple FPS. */
    const double steps[]={1.0/15,1.0/20,1.0/30,1.0/60,1.0/144};
    for(int rate=0;rate<5;++rate) {
        EcamButtonMotion m={0};ecam_button_trigger(&m);double elapsed=0;
        while(elapsed+steps[rate]<.175){ecam_button_update(&m,&sda_eng_config,steps[rate]);elapsed+=steps[rate];CHECK(m.ratio>=0&&m.ratio<=1);}
        ecam_button_update(&m,&sda_eng_config,.175-elapsed);
        CHECK(fabsf(m.ratio-.5f)<.0001f);
        ecam_button_update(&m,&sda_eng_config,1);CHECK(m.ratio==0&&!m.phase);
    }
    EcamButtonMotion m={0};ecam_button_trigger(&m);
    ecam_button_update(&m,&sda_eng_config,NAN);CHECK(m.ratio==0&&!m.phase);
    ecam_button_trigger(&m);ecam_button_update(&m,&sda_eng_config,-1);CHECK(m.ratio==0&&m.phase==1);
    ecam_button_update(&m,&sda_eng_config,.3);CHECK(m.ratio==0&&!m.phase);
    sda_plane_loaded();
}

/* FBW automatic pages: APU on APU MASTER SW until 10 s after AVAIL, ENGINE while ENG START is not NORM,
 * the previous page back afterwards unless another one was picked meanwhile. */
static int auto_selector=1,auto_apu_switch;
static float auto_apu_n1;
static int auto_geti(void *r) { return *(int *)r; }
static float auto_getf(void *r) { return *(float *)r; }
static void test_automatic_pages(const EwdData *engines)
{
    XPLMRegisterDataAccessor("a380x/xp12/eng_start/selector",xplmType_Int,0,auto_geti,NULL,NULL,NULL,NULL,NULL,
                             NULL,NULL,NULL,NULL,NULL,NULL,&auto_selector,NULL);
    XPLMRegisterDataAccessor("sim/cockpit2/electrical/APU_starter_switch",xplmType_Int,0,auto_geti,NULL,NULL,NULL,
                             NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,&auto_apu_switch,NULL);
    XPLMRegisterDataAccessor("a380x/xp12/apu/n_percent",xplmType_Float,0,NULL,NULL,auto_getf,NULL,
                             NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,&auto_apu_n1,NULL);
    run_command(SDA_PREFIX "bleed",xplm_CommandBegin);sda_update(.01f,1,engines);CHECK(sda.page==SD_BLEED);
    auto_apu_switch=1;sda_update(.01f,1,engines);CHECK(sda.page==SD_APU);
    auto_apu_n1=100;for(int i=0;i<9;++i)sda_update(1,1,engines);CHECK(sda.page==SD_APU);
    sda_update(2,1,engines);CHECK(sda.page==SD_BLEED);
    auto_selector=2;sda_update(.01f,1,engines);CHECK(sda.page==SD_ENGINE);          /* IGN START */
    auto_selector=1;sda_update(.01f,1,engines);CHECK(sda.page==SD_BLEED);
    auto_selector=0;sda_update(.01f,1,engines);CHECK(sda.page==SD_ENGINE);          /* CRANK */
    run_command(SDA_PREFIX "fuel",xplm_CommandBegin);sda_update(.01f,1,engines);
    auto_selector=1;sda_update(.01f,1,engines);CHECK(sda.page==SD_FUEL);
}

/* The camera lies over the VIDEO page only, not over a checklist, the abnormal list, another page or a dark screen;
 * every new picture redraws the screen, also between two reads of the data. */
static void test_camera(const EwdData *engines)
{
    camera_drawn=0;run_command(SDA_PREFIX "engine",xplm_CommandBegin);sda_update(.01f,1,engines);
    sd_device()->p.drawCallback(NULL);CHECK(!sda_shows_video()&&!camera_drawn);
    run_command(SDA_PREFIX "video",xplm_CommandBegin);sda_update(.01f,1,engines);
    sd_device()->p.drawCallback(NULL);CHECK(sda_shows_video()&&camera_drawn==1);
    int redraws=sd_device()->redraws;
    for(int i=0;i<10;++i)sda_update(.01f,1,engines);
    CHECK(sd_device()->redraws==redraws);
    camera_new=3;for(int i=0;i<10;++i)sda_update(.01f,1,engines);
    CHECK(sd_device()->redraws==redraws+3);
    run_command(SDA_PREFIX "checklist",xplm_CommandBegin);sd_device()->p.drawCallback(NULL);CHECK(!sda_shows_video()&&camera_drawn==1);
    run_command(SDA_PREFIX "checklist",xplm_CommandBegin);CHECK(sda_shows_video());
    sda.abnormal=1;sd_device()->p.drawCallback(NULL);CHECK(!sda_shows_video()&&camera_drawn==1);sda.abnormal=0;
    for(int i=0;i<40;++i)run_command(SDA_PREFIX "brightness_down",xplm_CommandBegin);
    sda_update(.01f,1,engines);
    sd_device()->p.drawCallback(NULL);CHECK(!sda_shows_video()&&camera_drawn==1);
    run_command(SDA_PREFIX "brightness_up",xplm_CommandBegin);sda_update(.01f,1,engines);CHECK(sda_shows_video());
    run_command(SDA_PREFIX "engine",xplm_CommandBegin);sda_update(.01f,1,engines);CHECK(!sda_shows_video());
}
/* place of a text in a list, -1 when it is not there or a later black face hides it */
static int text_seen(const MfdDrawList *l,const char *words)
{
    int at=-1;
    for(uint32_t i=0;i<l->cmd_count;++i) {
        const MfdCmd *c=&l->cmds[i];
        if(c->kind==MFD_CMD_TEXT && c->count==strlen(words) && !memcmp(l->text+c->first,words,c->count))at=(int)i;
        else if(at>=0 && c->kind==MFD_CMD_FILL_RECT && l->cmds[at].a[0]>=c->a[0] && l->cmds[at].a[0]<c->a[0]+c->a[2] && l->cmds[at].a[1]>c->a[1] && l->cmds[at].a[1]<c->a[1]+c->a[3])at=-1;
    }
    return at;
}
/* The mailbox lies below every page and over the live one; a native checklist page has the screen for itself. */
static void test_mailbox(const EwdData *engines)
{
    cpd_init(&box_core);cpd_box_init(&box_view);
    run_command(SDA_PREFIX "engine",xplm_CommandBegin);sda.feedback[0]=0;sda.force=1;sda_update(.01f,1,engines);
    CHECK(text_seen(&sda.list,"ENGINE")>=0&&text_seen(&sda.list,"NO ACTIVE ATC")>=0);
    CHECK(text_seen(&sda.overlay,"NO ACTIVE ATC")>=0&&text_seen(&sda.overlay,"ENGINE")<0);
    int redraws=sd_device()->redraws;
    for(int i=0;i<100;++i)sda_update(.05f,1,engines);
    CHECK(sd_device()->redraws==redraws);                 /* an empty mailbox costs no picture */
    run_command(SDA_PREFIX "checklist",xplm_CommandBegin);sda.force=1;sda_update(.01f,1,engines);
    CHECK(sda.checklist&&text_seen(&sda.list,"NO ACTIVE ATC")<0&&text_seen(&sda.list,"MANUAL ACKNOWLEDGEMENT - UP / DOWN / CHECK")>=0&&text_seen(&sda.overlay,"NO ACTIVE ATC")<0);
    run_command(SDA_PREFIX "checklist",xplm_CommandBegin);
    snprintf(sda.feedback,sizeof sda.feedback,"%s","T.O CONFIG: FULL FWS NOT AVAILABLE");sda.force=1;sda_update(.01f,1,engines);
    CHECK(text_seen(&sda.list,sda.feedback)>=0&&text_seen(&sda.overlay,sda.feedback)>=0);      /* not behind the mailbox */
    sda.feedback[0]=0;sda.force=1;sda_update(.01f,1,engines);
}

int main(int argc,char **argv)
{
    EwdData engines={0};
    CHECK(mfda_av_load());
    CHECK(sda_init());
    if(argc>1&&!strcmp(argv[1],"--contracts")) {
        for(int i=0;i<mock_command_count;++i)if(mock_commands[i].active)printf("C %s\n",mock_commands[i].name);
        for(int i=0;i<mock_ref_count;++i)if(mock_refs[i].active)printf("D %s\n",mock_refs[i].name);
        printf("V %s\n",SDA_DEVICE);
        for(int i=0;i<SDA_INPUTS;++i)if(!strncmp(sda_inputs[i].name,"sim/",4))printf("R %s\n",sda_inputs[i].name);
        sda_shutdown();return 0;
    }
    CHECK(sda.initialized&&sd_device()&&sd_device()->p.drawOnDemand);
    CHECK(sd_device()->p.screenWidth==A380X_MFD_PX(768)&&sd_device()->p.screenHeight==A380X_MFD_PX(1024));
    CHECK(sd_device()->p.bezelDrawCallback!=NULL); /* opaque black bezel: never a see-through screen */
    CHECK(!sd_device()->p.screenTouchCallback); /* SD is selected by ECP, not the MFD mouse path. */
    sda_update(.25f,1,&engines);
    CHECK(sda.bound&&sda.powered&&sda.page==SD_ENGINE);
    test_eng_button(&engines);
    test_mailbox(&engines);
    sda.select_count=0;sda.force=1;sda_update(.01f,1,&engines);
    CHECK(!sda.data.engine[0].n2.valid); /* Missing data cannot become a live zero. */
    int redraws=sd_device()->redraws;
    for(int i=0;i<100;++i)sda_update(.05f,1,&engines);
    CHECK(sd_device()->redraws==redraws); /* Static pages do not redraw on flight-loop ticks. */
    run_command(SDA_PREFIX "apu",xplm_CommandBegin);
    sda_update(.01f,1,&engines);
    CHECK(sda.page==SD_APU&&sda.select_count==1);
    CHECK(sd_device()->redraws==redraws+1);
    run_command(SDA_PREFIX "next_page",xplm_CommandBegin);
    sda_update(.01f,1,&engines);
    CHECK(sda.page==SD_BLEED);
    for(int i=0;i<SD_PAGES;++i){sda_command(NULL,xplm_CommandBegin,(void*)(intptr_t)i);sda_update(.01f,1,&engines);CHECK(sda.page==i);}
    run_command(SDA_PREFIX "all",xplm_CommandBegin);int all_page=sda.page;
    sda_update(1.01f,1,&engines);CHECK(sda.all&&sda.page==(all_page+1)%SD_PAGES);
    run_command(SDA_PREFIX "all",xplm_CommandEnd);all_page=sda.page;sda_update(2,1,&engines);CHECK(!sda.all&&sda.page==all_page);
    run_command(SDA_PREFIX "checklist",xplm_CommandBegin);CHECK(sda.checklist);
    run_command(SDA_PREFIX "down",xplm_CommandBegin);run_command(SDA_PREFIX "check_left",xplm_CommandBegin);CHECK(sda.cursor==1&&sda.checklist_bits[0]==2);
    run_command(SDA_PREFIX "check_right",xplm_CommandBegin);CHECK(sda.checklist_bits[0]==0);
    run_command(SDA_PREFIX "up",xplm_CommandBegin);run_command(SDA_PREFIX "up",xplm_CommandBegin);CHECK(sda.checklist_group==9&&sda.cursor==3);
    engines.warning_count=1;strcpy(engines.warning[0].text,"ACTUAL NATIVE WARNING");sda_update(.3f,1,&engines);
    run_command(SDA_PREFIX "clear_right",xplm_CommandBegin);EwdData filtered;sda_filter_ewd(&filtered,&engines);CHECK(filtered.warning_count==0);
    run_command(SDA_PREFIX "recall_last",xplm_CommandBegin);sda_filter_ewd(&filtered,&engines);CHECK(filtered.warning_count==1);
    run_command(SDA_PREFIX "emergency_cancel",xplm_CommandBegin);sda_filter_ewd(&filtered,&engines);CHECK(filtered.warning_count==0);
    run_command(SDA_PREFIX "recall",xplm_CommandBegin);sda_filter_ewd(&filtered,&engines);CHECK(filtered.warning_count==1);
    run_command(SDA_PREFIX "clear_left",xplm_CommandBegin);sda_filter_ewd(&filtered,&engines);CHECK(filtered.warning_count==0);
    run_command(SDA_PREFIX "engine",xplm_CommandBegin);sda_update(.01f,1,&engines);CHECK(!sda.checklist&&!sda.abnormal);
    for(int i=0;i<SDA_COMMANDS;++i){int previous=sda.action_count;int passed=sda_command(NULL,xplm_CommandBegin,(void*)(intptr_t)i);CHECK(sda.action_count==previous+1);passed&=sda_command(NULL,xplm_CommandContinue,(void*)(intptr_t)i);passed&=sda_command(NULL,xplm_CommandEnd,(void*)(intptr_t)i);
        CHECK(passed);}   /* X-Plane stops at a handler that returns 0: the FWS behind this one would never see CLR, RCL, C/L ... */
    mfda_av.set_popup_visible(sda.device,0);
    for(int i=0;i<20;++i)run_command(SDA_PREFIX "ewd_brightness_down",xplm_CommandBegin);
    CHECK(sda.ewd_brightness==0);
    run_command(SDA_PREFIX "ewd_brightness_up",xplm_CommandBegin);CHECK(fabsf(sda.ewd_brightness-.05f)<.001f);
    run_command(SDA_PREFIX "engine",xplm_CommandBegin);sda.brightness=1;
    add_raw(sda_inputs[SDA_N2].name,xplmType_FloatArray);
    add_raw(sda_inputs[SDA_FF].name,xplmType_FloatArray);
    add_raw(sda_inputs[SDA_OIL_TEMP].name,xplmType_FloatArray);
    add_raw(sda_inputs[SDA_OIL_C].name,xplmType_Int);
    add_raw(sda_inputs[SDA_RHEO].name,xplmType_FloatArray);
    sda_find_inputs();
    raw[0]=0;raw[1]=212;raw[2]=NAN;raw[3]=40;
    sda.force=1;sda_update(.25f,1,&engines);
    CHECK(sda.data.engine[0].n2.valid&&sda.data.engine[0].n2.value==0);
    CHECK(!sda.data.engine[1].n2.valid&&!sda.data.engine[2].n2.valid);
    CHECK(fabsf(sda.data.engine[1].oil_temperature_c.value-100)<.001f); /* Fahrenheit flag honored. */
    CHECK(fabsf(sda.data.engine[3].fuel_flow_kg_h.value-144000)<.01f); /* kg/s -> kg/h */
    raw_count=2;sda.force=1;sda_update(.25f,1,&engines);
    CHECK(!sda.data.engine[3].n2.valid); /* Short arrays do not fabricate missing engines. */
    for(int i=0;i<20;++i)run_command(SDA_PREFIX "brightness_down",xplm_CommandBegin);
    sda_update(.01f,1,&engines);
    CHECK(sda.brightness==0&&!sda.powered&&sda.list.cmd_count==1&&raw[18]==0);
    run_command(SDA_PREFIX "brightness_up",xplm_CommandBegin);sda_update(.01f,1,&engines);
    CHECK(sda.powered&&fabsf(sda.brightness-.05f)<.0001f);
    int placed=mock_set_geometry;       /* it opens as large as the other screens, not over the whole simulator */
    run_command(SDA_PREFIX "popup",xplm_CommandBegin);CHECK(sd_device()->popup&&mock_set_geometry==placed+1);
    sda_disable();CHECK(!sda.powered&&!sd_device()->popup);
    int disabled_page=sda.page;plugin_enabled=0;run_command(SDA_PREFIX "apu",xplm_CommandBegin);CHECK(sda.page==disabled_page);
    plugin_enabled=1;
    test_automatic_pages(&engines);
    MockRef *ref=XPLMFindDataRef(SDA_PREFIX "active_page");
    CHECK(ref&&!ref->writable&&!ref->seti);
    sda_shutdown();CHECK(!sd_device()&&active_commands()==0&&mock_menus==0);
    CHECK(sda_init());sda_update(.25f,1,&engines);CHECK(sda.page==SD_ENGINE);
    sd_device()->p.drawCallback(NULL);CHECK(sda.draw_count==1);
    test_camera(&engines);
    sda_shutdown();
    if(g_fail){printf("test_sd_adapter: %d of %d checks FAILED\n",g_fail,g_checks);return 1;}
    printf("test_sd_adapter: %d checks OK\n",g_checks);return 0;
}
