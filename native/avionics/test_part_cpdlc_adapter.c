/* with: a380x_mfd_page_cpdlc.c a380x_cpdlc.c a380x_cpdlc_box.c a380x_cpdlc_demo.c a380x_mfd_draw.c a380x_fms_messages.c a380x_mfd_ui.c a380x_mfd.c a380x_mfd_formats.c a380x_mfd_pages.c a380x_mfd_page_data.c a380x_navdata.c a380x_efb_core.c a380x_json.c */
/* the adapter with a stand-in for the simulator: settings file, lights, radio, touches, commands, secrecy of the code */
#define A380X_NET_OFFLINE 1
#include "a380x_acars_net.c"               /* no request can leave this check */
#include "XPLMDisplay.h"
#include "XPLMUtilities.h"
#include "XPLMDataAccess.h"
#include "XPLMProcessing.h"
#include "a380x_mfd.h"
#include "a380x_fms.h"
#include "a380x_fms_fpln.h"
#include "a380x_rmp.h"
#include "a380x_prefs_file.h"
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int a380x_mfd_pilot_rwy_panel(void);
int a380x_mfd_pilot_rwy_panel(void) { return 0; }
static int fails, checks;
#define CHECK(x) do { ++checks; if (!(x)) { ++fails; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static float mock_time = 100;
static char prefs[600], printed_name[80], printed_text[3000], log_[2000];
void XPLMDebugString(const char *s) { snprintf(log_ + strlen(log_), sizeof log_ - strlen(log_), "%s", s); }
float XPLMGetElapsedTime(void) { return mock_time; }
void XPLMGetPrefsPath(char *o) { snprintf(o, 512, "%s/X-Plane.prf", prefs); }
static struct { char name[64], what[80]; XPLMCommandCallback_f fn; void *ref; } cmds[40];
static int ncmds;
XPLMCommandRef XPLMCreateCommand(const char *n, const char *d) { int i; for (i = 0; i < ncmds; ++i) if (!strcmp(cmds[i].name, n)) return (XPLMCommandRef)&cmds[i]; snprintf(cmds[ncmds].name, 64, "%s", n); snprintf(cmds[ncmds].what, 80, "%s", d); return (XPLMCommandRef)&cmds[ncmds++]; }
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int b, void *r) { (void)b; ((__typeof__(cmds[0]) *)c)->fn = f; ((__typeof__(cmds[0]) *)c)->ref = r; }
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int b, void *r) { (void)c; (void)f; (void)b; (void)r; }
static struct { char name[64]; XPLMGetDatai_f gi; XPLMGetDatab_f gb; void *ref; } refs_[20];
static int nrefs;
XPLMDataRef XPLMRegisterDataAccessor(const char *n, XPLMDataTypeID t, int w, XPLMGetDatai_f gi, XPLMSetDatai_f a1, XPLMGetDataf_f a2, XPLMSetDataf_f a3, XPLMGetDatad_f a4, XPLMSetDatad_f a5, XPLMGetDatavi_f a6, XPLMSetDatavi_f a7, XPLMGetDatavf_f a8, XPLMSetDatavf_f a9, XPLMGetDatab_f gb, XPLMSetDatab_f sb, void *r, void *wr)
{ (void)t; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6; (void)a7; (void)a8; (void)a9; (void)wr; CHECK(!w && !sb); CHECK(nrefs < 20); snprintf(refs_[nrefs].name, 64, "%s", n); refs_[nrefs].gi = gi; refs_[nrefs].gb = gb; refs_[nrefs].ref = r; return (XPLMDataRef)&refs_[nrefs++]; }
void XPLMUnregisterDataAccessor(XPLMDataRef r) { (void)r; --nrefs; }
/* what the unity build offers */
static int plugin_enabled = 1, bus_power = 1;
static A380XFmsInputs fmsa_in;
static A380XFms fmsa_fms;
static struct A380XFlightPlans *fmsa_fpln;
static A380XFplnWptPred fmsa_leg_pred[A380X_FPLN_MAX_ELEMENTS];
static A380XMfd mfda_mfd;
static MfdMsgQueue sys_atc_queue;
static struct { int powered, force, checklist, abnormal; } sda = {1, 0, 0, 0};
static struct { A380XRmpRadios radios; } rmpa;
static struct { int atc_pending, atc_urgent, atc_rang; float atc_age; } glare;
static char callsign_[16] = "TEST388";
static const A380XFplnPlan *fmsa_plan(struct A380XFlightPlans *p, int plan) { (void)p; (void)plan; return NULL; }
static int fmsa_pred_current(const A380XFplnPlan *p) { (void)p; return 0; }
static int print_ok = 1;
static int sys_print(const char *n, const char *t) { snprintf(printed_name, sizeof printed_name, "%s", n); snprintf(printed_text, sizeof printed_text, "%s", t); return print_ok; }
static void mfda_to_canvas(int x, int y, float *cx, float *cy) { *cx = (float)x; *cy = 1024.0f - (float)y; }
static int stub_text(char *b, size_t n) { snprintf(b, n, "%s", callsign_); return 1; }
#define a380x_fms_get_text(fms, plan, t, b, n) ((void)(fms), stub_text(b, n))
#define a380x_fms_get(fms, plan, f) ((void)(fms), (A380XFmsValue){350.0, 1, 1, 0, 0})
static int (*atis_network)(const char *icao, int type, uint32_t id);
static char web_path[80]; static const char *web_data, *web_error; static int web_state, web_gets, web_frees;
int a380x_web_get(int slot, const char *path) { CHECK(slot == 2); snprintf(web_path, sizeof web_path, "%s", path); ++web_gets; return web_state != -2; }
int a380x_web_poll(int slot, const char **data, size_t *size, const char **error) { (void)slot; *data = web_data; *size = web_data ? strlen(web_data) : 0; *error = web_error; return web_state; }
void a380x_web_free(int slot) { (void)slot; ++web_frees; }
static void atis_city_pair(void *x, char o[8], char d[8], char a[8]) { (void)x; snprintf(o, 8, "XXDP"); snprintf(d, 8, "XXAR"); a[0] = 0; }
#define a380x_power_any(mask, fallback) (bus_power)
#define A380X_ELN_BIT(b) 0
#include "a380x_mfd_page_atccom.c"      /* the D-ATIS page itself, for its request key */
#include "a380x_efb.h"
static const A380XEfbPart *part_; static char refusal[100];
int a380x_efb_add_part(const A380XEfbPart *p) { part_ = p; return 1; }
void a380x_efb_touch(void) {}
void a380x_efb_tell(A380XEfbTell k, const char *t) { snprintf(refusal, sizeof refusal, "%d %s", (int)k, t); }
#include "a380x_cpdlc_adapter.inc"
static void run(double s) { double e = mock_time + s; for (; mock_time < e; mock_time += 0.1f) cpda_update(); }
static void command(const char *n) { char full[80]; int i; snprintf(full, sizeof full, "a380x/xp12/atc/%s", n); for (i = 0; i < ncmds; ++i) if (!strcmp(cmds[i].name, full)) { cmds[i].fn(NULL, xplm_CommandBegin, cmds[i].ref); return; } CHECK(!"command missing"); }
static int value(const char *n) { char full[80]; int i; snprintf(full, sizeof full, "a380x/xp12/atc/%s", n); for (i = 0; i < nrefs; ++i) if (!strcmp(refs_[i].name, full)) return refs_[i].gi(refs_[i].ref); return -99; }
static int act(const char *text) { A380XEfbAction a; char line[A380X_EFB_ACTION_TEXT]; snprintf(line, sizeof line, "7 acars%s%s", text[0] ? " " : "", text); CHECK(a380x_efb_parse_action(line, &a) && !strcmp(a.verb, part_->key)); refusal[0] = 0; return part_->action(0, &a); }
static const char *frame_(void) { static char out[600]; A380XEfbJson j; a380x_efbj_init(&j, out, sizeof out); a380x_efbj_object(&j, NULL); part_->json(&j, 0); a380x_efbj_end(&j, '}'); CHECK(a380x_efbj_finish(&j) > 0); return out; }
static int net_on(void) { int r; pthread_mutex_lock(&lock); r = enabled && provider != ACN_NONE; pthread_mutex_unlock(&lock); return r; }
static int net_queue(const char *words) { int i, n = 0; pthread_mutex_lock(&lock); for (i = 0; i < queued; ++i) n += strstr(queue[i].packet, words) != NULL; pthread_mutex_unlock(&lock); return n; }
static void press(int x, int y) { cpda_sd_touch(x, 1024 - y, xplm_MouseDown, NULL); cpda_sd_touch(0, 0, xplm_MouseUp, NULL); mock_time += 0.4f; }
/* the D-ATIS page's own code (a380x_mfd_page_atccom.c) asks and shows */
static void host_request(void *x, const char *icao, int type, int again, uint32_t id) { (void)x; (void)again; if (!atis_network(icao, type, id)) web_path[0] = '-'; }
static A380XDatisBlockInfo ask(int block)
{
    A380XDatisBlockInfo b;
    a380x_mfd_atccom_update(mock_time, 52920, &sys_atc_queue);
    atc_request(block); run(.3);
    a380x_mfd_atccom_block(block, &b);
    return b;
}
static void test_network_atis(void)
{
    A380XMfdAtccomHost h = {NULL, host_request, NULL, atis_city_pair}; A380XDatisBlockInfo b;
    a380x_mfd_atccom_set_host(&h);
    ask(0); CHECK(web_path[0] == '-' && !web_gets);                                 /* X-Plane's weather: no request */
    a380x_mfd_atccom_reset(); a380x_mfd_atccom_set_host(&h); CHECK(act("datis faa"));
    web_state = 0; b = ask(0); CHECK(b.requested && !strcmp(web_path, "/atis/XXDP?source=faa") && web_gets == 1);
    web_state = 1; web_data = "{\"icao\":\"XXDP\",\"source\":\"faa\",\"combined\":\"XXD ATIS INFO V 1451Z.\\n27010KT\"}"; run(.3);
    a380x_mfd_atccom_block(0, &b); CHECK(!b.requested && b.letter == 'V' && b.report_count == 1 && web_frees == 1);
    web_state = 0; run(3); ask(1); CHECK(!strcmp(web_path, "/atis/XXAR?source=faa")); web_state = 1;
    web_data = "{\"dep\":\"INFO A\",\"arr\":\"XX INFORMATION BRAVO\"}"; run(.3); a380x_mfd_atccom_block(1, &b); CHECK(b.letter == 'B');
    web_state = 0; run(3); ask(0); web_state = 1; web_data = "<html>"; run(.3); a380x_mfd_atccom_block(0, &b); CHECK(!strcmp(b.status, "NO REPLY"));
    web_state = 0; run(3); ask(0); web_state = -1; web_error = "Not found"; run(.3); a380x_mfd_atccom_block(0, &b); CHECK(!strcmp(b.status, "NO REPLY"));
    web_state = 0; run(3); ask(0); web_state = -1; web_error = "Could not resolve host"; run(.3); a380x_mfd_atccom_block(0, &b); CHECK(!strcmp(b.status, "SEND\nFAILED"));
    run(3); rmpa.radios.active_mode[2] = A380X_RMP_MODE_FREQUENCY; web_gets = 0; b = ask(0); CHECK(!web_gets && !strcmp(b.status, "SEND\nFAILED")); rmpa.radios.active_mode[2] = A380X_RMP_MODE_DATA;
    run(3); web_state = -2; b = ask(0); CHECK(web_gets == 1 && !strcmp(b.status, "SEND\nFAILED") && !cpda_atis_count);
    a380x_mfd_atccom_reset(); CHECK(act("datis xplane"));
    { static char text[A380X_DATIS_TEXT_LEN], rows[ATC_MAX_ROWS][48]; int i; for (i = 0; strlen(text) < sizeof text - 40; ++i) snprintf(text + strlen(text), 12, "WORD%d ", i); strcat(text, "ADVISE YOU HAVE INFO K"); i = atc_rows(text, rows); CHECK(i > 40 && strstr(rows[i - 1], "INFO K")); }      /* the longest text: its end can be read */
}
/* what the service says to a request that waits in the queue */
static void answered(unsigned ticket, int ok, AcnState state, const char *text)
{
    int i;
    pthread_mutex_lock(&lock);
    for (i = 0; i < queued && queue[i].ticket != ticket; ++i) {}
    CHECK(i < queued);
    if (i < queued) drop_job(i);
    set_state(state, ok ? "" : text); give_result(ticket, ok, text);
    pthread_mutex_unlock(&lock);
}
static void write_file(const char *path, const char *text) { FILE *f = fopen(path, "w"); CHECK(f != NULL); if (f) { fputs(text, f); fclose(f); } }
static void connected(const char *station)          /* over the network service that is set */
{
    char text[80];
    cpd_notify(&cpda.c, station, mock_time, 52920);
    snprintf(text, sizeof text, "/DATA2/1/%d/NE/LOGON ACCEPTED", cpda.c.logon_min); cpd_receive(&cpda.c, station, "cpdlc", text, mock_time, 52920);
    CHECK(value("connection") == 2);
}
static void test_reports(void)
{
    static const CpdReport all[] = {CPD_REP_POSITION_REPORT, CPD_REP_POSITION, CPD_REP_TRACK, CPD_REP_LEVEL, CPD_REP_SPEED};
    char o[600]; int i;
    cpda_latlon(o, sizeof o, 50.9995, -0.99999); CHECK(!strcmp(o, "5100.0N00100.0W"));             /* never 60.0 minutes */
    cpda_latlon(o, sizeof o, -9.0083, 179.99); CHECK(!strcmp(o, "0900.5S17959.4E"));
    for (i = 0; i < 5; ++i) CHECK(cpda_report(all[i], o, sizeof o));
    fmsa_in.position_valid = 0; for (i = 0; i < 5; ++i) CHECK(cpda_report(all[i], o, sizeof o) == (i > 2));      /* no navigation: no invented position */
    fmsa_in.position_valid = 1; fmsa_in.adr_valid = 0; for (i = 0; i < 5; ++i) CHECK(cpda_report(all[i], o, sizeof o) == (i == 1 || i == 2));
    fmsa_in.adr_valid = 1;
}
/* a few seconds after another service, code or flight number: nothing goes to the old one but its LOGOFF */
static void test_change(void)
{
    int i;
    CHECK(act("code hoppie Secret.Code-0123456789") && act("code sai Other.Secret-0123456789") && act("provider hoppie")); run(5); CHECK(net_on());
    connected("XXAA"); CHECK(act("provider sai")); run(.3); CHECK(net_queue("LOGOFF") == 1);
    CHECK(!cpda_send(NULL, "XXDP", "telex", "REQUEST PREDEP CLEARANCE") && net_queue("PREDEP") == 0);
    CHECK(act("code sai Other.Secret-0123456780") && net_queue("LOGOFF") == 1);                     /* the code does not cut it short */
    run(5); CHECK(net_queue("LOGOFF") == 0 && provider == ACN_SAI && !strcmp(code, "Other.Secret-0123456780"));
    connected("XXAA"); snprintf(callsign_, sizeof callsign_, "TEST777"); run(.3); CHECK(net_queue("LOGOFF") == 1 && !strcmp(callsign, "TEST999"));      /* still under the old name */
    run(5); CHECK(!strcmp(callsign, "TEST777") && net_queue("") == 0);
    connected("XXAA"); CHECK(act("provider demo")); run(5); CHECK(cpda_notify("XXAA")); run(12); CHECK(value("connection") == 2);
    rmpa.radios.active_mode[2] = A380X_RMP_MODE_FREQUENCY; run(60); CHECK(value("messages") == 0 && !glare.atc_pending);          /* the training station needs VHF 3 as well */
    rmpa.radios.active_mode[2] = A380X_RMP_MODE_DATA; run(.3); CHECK(value("messages") == 1 && glare.atc_pending);
    CHECK(act("provider hoppie")); run(1); for (i = 0; i < CPD_RECORD; ++i) CHECK(cpda.c.msg[i].status != CPD_SENDING || !cpda.c.msg[i].id);      /* the training station's LOGOFF is not left behind */
    run(5);
    /* a clearance still open when its service is left: nobody waits for the answer, CLOSE takes it away */
    while (cpd_box(&cpda.c, 0)) { cpd_box(&cpda.c, 0)->status = CPD_CLOSED; cpd_box(&cpda.c, 0)->ra = CPD_RA_NONE; command("close"); }
    CHECK(cpd_send(&cpda.c, cpd_compose_dcl(&cpda.c, "XXDP", "A388", "XXDP", "XXBB", "", 'A', "", mock_time, 52920), mock_time)); cpd_receive(&cpda.c, "XXDP", "cpdlc", "/DATA2/5//WU/CLD 1201 TEST777 CLRD TO XXBB", mock_time, 52920); run(.2);
    while (cpd_box(&cpda.c, 0) && cpd_box(&cpda.c, 0)->dir == CPD_DOWN) cpd_sent(&cpda.c, cpd_box(&cpda.c, 0)->ticket, 1, mock_time), run(6);
    CHECK(value("messages") == 1); command("close"); CHECK(value("messages") == 1);      /* its unit waits for WILCO or UNABLE */
    CHECK(act("provider none")); run(5); command("close"); CHECK(value("messages") == 0); CHECK(act("provider hoppie")); run(5);
}
/* NOTIFY and the tablet's test, pressed again and again: one question at a time */
static void test_questions(void)
{
    unsigned first; int i;
    for (i = 0; i < 9; ++i) { CHECK(cpda_notify("XXAA")); run(.2); }
    CHECK(net_queue("XXAA") == 1); first = cpda.check_ticket; answered(first, 1, ACN_ONLINE, "XXAA"); run(.2); CHECK(value("connection") == 1 && net_queue("REQUEST LOGON") == 1);
    cpda_l_disconnect(NULL); run(.2);
    /* DISCONNECT ALL while the next unit is being looked for: it is not notified behind the crew's back */
    connected("XXAA"); CHECK(cpda_notify("XXBB")); first = cpda.check_ticket; cpda_l_disconnect(NULL); answered(first, 1, ACN_ONLINE, "XXBB"); run(.2); CHECK(value("connection") == 0);
    pthread_mutex_lock(&lock); flush_queue(""); pthread_mutex_unlock(&lock); run(.2);
    for (i = 0; i < 9; ++i) { CHECK(act("test") && strstr(frame_(), "Checking ...")); run(.2); }
    CHECK(net_queue("") - net_queue("/") == 1);
    answered(cpda.test_ticket, 1, ACN_ONLINE, "XXAA"); run(.2); CHECK(strstr(frame_(), "\"ok\":true,\"text\":\"The service answers and accepts the code\""));
    pthread_mutex_lock(&lock); set_state(ACN_LOST, "No connection to it"); pthread_mutex_unlock(&lock); run(.2);
    CHECK(strstr(frame_(), "\"ok\":false,\"text\":\"No connection to it\""));                          /* an old good news does not hide the bad one */
    CHECK(act("provider sai") && act("test") && strstr(frame_(), "Checking ...")); run(1); CHECK(!cpda.test_ticket);     /* in one moment on two tablets: the new service is asked, not the old one */
    run(5); CHECK(provider == ACN_SAI && cpda.test_ticket && strstr(frame_(), "Checking ...")); answered(cpda.test_ticket, 0, ACN_BAD_CODE, "illegal logon code"); run(.2); CHECK(strstr(frame_(), "\"text\":\"illegal logon code\""));
    CHECK(act("code sai")); run(.2); CHECK(strstr(frame_(), "\"text\":\"No logon code is saved\"") && strstr(frame_(), "\"ok\":false"));      /* not "ready" */
    CHECK(act("test") && strstr(frame_(), "No logon code is saved")); run(.2); CHECK(!cpda.test_ticket && strstr(frame_(), "No logon code is saved"));
    CHECK(act("provider batc")); run(5); CHECK(act("test")); run(.2); CHECK(cpda.test_ticket); answered(cpda.test_ticket, 1, ACN_ONLINE, ""); run(.2);
    CHECK(strstr(frame_(), "\"ok\":true,\"text\":\"The service answers\""));                             /* it has no code */
    CHECK(act("provider hoppie")); run(5); pthread_mutex_lock(&lock); set_state(ACN_ONLINE, ""); pthread_mutex_unlock(&lock); run(.2);
    CHECK(strstr(frame_(), "\"ok\":true,\"text\":\"\"")); rmpa.radios.active_mode[2] = A380X_RMP_MODE_FREQUENCY; run(.2);
    CHECK(strstr(frame_(), "\"ok\":false,\"text\":\"Needs electrical power and VHF 3 in DATA mode\""));       /* not "connected" */
    CHECK(act("test")); run(.2); CHECK(strstr(frame_(), "Needs electrical power and VHF 3 in DATA mode")); rmpa.radios.active_mode[2] = A380X_RMP_MODE_DATA; run(.2);
    CHECK(!strstr(frame_(), "Needs electrical"));                                                    /* gone as soon as it is not true any more */
    CHECK(act("provider demo")); run(5); CHECK(act("test") && strstr(frame_(), "The training station needs no network")); run(.2); CHECK(strstr(frame_(), "needs no network"));
    bus_power = 0; run(.2); CHECK(strstr(frame_(), "\"ok\":false,\"text\":\"Needs electrical power and VHF 3 in DATA mode\"")); bus_power = 1; run(.2);
    CHECK(act("provider hoppie")); run(5);
}
static void test_new_flight(void)
{
    AcnMessage m = {"XXAA", "cpdlc", "/DATA2/5//WU/CLIMB TO FL390"};
    connected("XXAA"); cpd_receive(&cpda.c, "XXAA", "cpdlc", "/DATA2/4//WU/CLIMB TO FL380", mock_time, 52920); run(.2); CHECK(glare.atc_pending);
    CHECK(cpda_notify("XXBB") && cpda.check_ticket);
    cpda_plane_loaded(); CHECK(!glare.atc_pending);                                                  /* no light without a message */
    pthread_mutex_lock(&lock); inbox[(first_in + ninbox++) % ACN_INBOX] = m; pthread_mutex_unlock(&lock);
    run(1); CHECK(value("messages") == 0 && !glare.atc_pending && net_queue("LOGOFF") == 1);         /* late post for the old flight */
    run(5); CHECK(value("messages") == 0 && value("connection") == 0 && !strcmp(callsign, "TEST777"));
}
/* what the pilot sees of it */
static int box_says(const char *words) { static MfdDrawList dl; mfd_draw_reset(&dl); cpda_sd_draw(&dl); dl.text[dl.text_len] = 0; return strstr(dl.text, words) != NULL; }
static void test_cockpit(void)
{
    int i;
    for (i = 0; i < ncmds; ++i) CHECK(strlen(cmds[i].what) > 10 && !strstr(cmds[i].what, "a380x/"));                    /* the list where keys are bound */
    connected("XXAA"); cpd_receive(&cpda.c, "XXAA", "cpdlc", "/DATA2/4//NE/THE OLD ONE", mock_time, 52920); run(.2); command("close"); CHECK(value("messages") == 0);
    command("recall"); CHECK(cpda.box.recall && box_says("THE OLD ONE") && box_says("RECALLED")); run(1); CHECK(cpda.box.recall);
    cpd_receive(&cpda.c, "XXAA", "cpdlc", "/DATA2/5//WU/CLIMB TO FL390", mock_time, 52920); run(.2); CHECK(glare.atc_pending && box_says("CLIMB TO FL390"));      /* light and tone: the new one is on the screen, not the one shown again */
    CHECK(!box_says("PRINTING")); command("print"); CHECK(box_says("PRINTING")); run(6); CHECK(!box_says("PRINTING"));   /* PRINT is answered where it was pressed */
    print_ok = 0; command("print"); CHECK(box_says("PRINTER NOT AVAIL")); run(6); CHECK(!box_says("PRINTER")); print_ok = 1;
    command("wilco"); command("wilco"); for (i = 0; i < CPD_RECORD; ++i) if (cpda.c.msg[i].status == CPD_SENDING) cpd_sent(&cpda.c, cpda.c.msg[i].ticket, 1, mock_time);
    run(6); CHECK(value("messages") == 0); cpda_l_disconnect(NULL); run(.2);
    CHECK(!cpda_l_asked(NULL)[0] && cpda_notify("XXBB") && !strcmp(cpda_l_asked(NULL), "XXBB"));                         /* Hoppie: until the list of the stations is there */
    answered(cpda.check_ticket, 1, ACN_ONLINE, "XXAA"); run(.2); CHECK(!cpda_l_asked(NULL)[0] && value("connection") == 0);
}
/* a sender's name comes from outside: it must stay a part of a file name */
static void test_print_name(void)
{
    size_t i;
    cpd_receive(&cpda.c, "../X:\\Y", "telex", "HELLO", mock_time, 52920); run(.2);
    CHECK(value("messages") == 1); printed_name[0] = 0; command("print"); CHECK(!strncmp(printed_name, "ATC_1442Z_", 10));
    for (i = 0; printed_name[i]; ++i) CHECK(isalnum((unsigned char)printed_name[i]) || printed_name[i] == '_');
    { CpdMsg a = {0}, b = {0}; char first[80]; a.id = 7; b.id = 8; a.utc = b.utc = 52920; snprintf(a.station, sizeof a.station, "XXAA"); snprintf(b.station, sizeof b.station, "XXAA");
      cpda_print(&a); snprintf(first, sizeof first, "%s", printed_name); cpda_print(&b); CHECK(strcmp(first, printed_name)); }      /* two messages of one minute are two files */
    command("close");
}
/* an old, a broken and a file that cannot be written: what is good is taken, one line in the log, never what stands in it */
static void test_files(const char *path)
{
    char line[400], long_code[200];
    cpda_shutdown(); log_[0] = 0;
    write_file(path, "provider hoppie\r\ndatis vatsim\r\ncode_hoppie Secret.Code-0123456789\r\n"); CHECK(cpda_init() && cpda.provider == CPDA_HOPPIE && cpda.datis == 1 && !strcmp(cpda.code[0], "Secret.Code-0123456789") && !log_[0]); cpda_shutdown();
    remove(path); CHECK(cpda_init() && cpda.provider == CPDA_NONE && !log_[0]); cpda_shutdown();     /* no file yet: nothing to say */
    memset(long_code, 'x', sizeof long_code - 1); long_code[sizeof long_code - 1] = 0;
    snprintf(line, sizeof line, "\xEF\xBB\xBFprovider sai\nprovider what\ncode_hoppie Secret Code\ncode_sai %s\n\x01\x02\n\ndatis ivao", long_code);
    write_file(path, line); CHECK(cpda_init() && cpda.provider == CPDA_NONE && cpda.datis == 2 && !cpda.code[0][0] && !cpda.code[1][0]);
    CHECK(log_[0] && strchr(log_, '\n') == log_ + strlen(log_) - 1 && !strstr(log_, "Secret") && !strstr(log_, "xxx"));
    { char keep[600]; snprintf(keep, sizeof keep, "%s", prefs); snprintf(prefs, sizeof prefs, "%.500s/not there", keep); CHECK(act("datis faa") && refusal[0] == '2' && !strstr(refusal, prefs)); CHECK(act("code hoppie Secret.Code-0123456789") && refusal[0] == '2'); snprintf(prefs, sizeof prefs, "%s", keep); }
    CHECK(act("code hoppie Secret.Code-0123456789") && !refusal[0] && !strstr(log_, "Secret"));
}
/* the code stands in the file, in cpda.code and in the worker's own copy: in nothing that a screen, a dataref, a print or the log shows */
static int holds(const void *p, size_t n, const char *w) { size_t i, k = strlen(w); for (i = 0; i + k <= n; ++i) if (!memcmp((const char *)p + i, w, k)) return 1; return 0; }
static void test_secrecy(void)
{
    static const char secret[] = "Secret.Code-0123456789"; static MfdDrawList dl; static char out[4096]; char saved[2][80]; int i, n;
    CHECK(act("provider hoppie")); run(5); CHECK(cpda_code() == cpda.code[0] && !strcmp(cpda.code[0], secret) && !strcmp(code, secret));
    connected("XXAA"); cpd_receive(&cpda.c, "XXAA", "cpdlc", "/DATA2/9//WU/CLIMB TO FL390", mock_time, 52920); CHECK(act("test")); run(1); command("print"); command("wilco"); command("wilco"); run(.2);
    memcpy(saved, cpda.code, sizeof saved); memset(cpda.code, 0, sizeof cpda.code); CHECK(!holds(&cpda, sizeof cpda, secret)); memcpy(cpda.code, saved, sizeof saved);
    pthread_mutex_lock(&lock); CHECK(!holds(&status, sizeof status, secret) && !holds(results, sizeof results, secret) && !holds(inbox, sizeof inbox, secret) && !holds(queue, sizeof queue, secret)); for (i = 0; i < queued; ++i) CHECK(!strstr(queue[i].packet, secret)); pthread_mutex_unlock(&lock);
    mfd_draw_reset(&dl); cpda_sd_draw(&dl); CHECK(dl.cmd_count > 5 && !holds(&dl, sizeof dl, secret) && !holds(&sys_atc_queue, sizeof sys_atc_queue, secret));
    for (i = 0; i < nrefs; ++i) if (refs_[i].gb) { n = refs_[i].gb(refs_[i].ref, out, 0, (int)sizeof out); CHECK(!holds(out, (size_t)n, secret)); }
    CHECK(printed_text[0] && !strstr(printed_text, secret) && !strstr(printed_name, "Secret") && !strstr(log_, secret) && !strstr(refusal, secret) && !strstr(frame_(), "Secret"));
}
int main(int argc, char **argv)
{
    char path[700], file[600] = ""; FILE *f; struct stat st; size_t n;
    snprintf(prefs, sizeof prefs, "%s", argc > 1 ? argv[1] : ".");
    snprintf(path, sizeof path, "%s/A380X-XP12_acars.prf", prefs); remove(path);
    mfd_msg_init(&sys_atc_queue); rmpa.radios.active_mode[2] = A380X_RMP_MODE_DATA; rmpa.radios.xpdr_code = 2471;
    fmsa_in.utc_seconds = 52920; fmsa_in.position_valid = fmsa_in.adr_valid = fmsa_in.fcu_alt_valid = 1; fmsa_in.fcu_selected_alt_ft = 37000; fmsa_in.baro_alt_ft = 35020; fmsa_in.pressure_alt_ft = 35020; fmsa_in.lat_deg = 50.5; fmsa_in.lon_deg = -0.25; fmsa_in.mach = .85;
    CHECK(cpda_init()); run(1);
    CHECK(!strcmp(frame_(), "{\"provider\":\"none\",\"datis\":\"xplane\",\"hoppie\":false,\"sai\":false,\"ok\":false,\"text\":\"\",\"flight\":\"TEST388\"}") && value("link") == 0 && !cpda.net);     /* nobody asked for it: no thread, no traffic */
    CHECK(!strcmp(cpda_l_status(NULL), "SELECT SERVICE ON FLYPAD"));
    test_network_atis();
    { char o[26]; CHECK(cpda_l_value(NULL, ATC_V_FROM, o, 26) && !strcmp(o, "XXDP") && cpda_l_value(NULL, ATC_V_LEVEL, o, 26) && !strcmp(o, "FL350") && cpda_l_value(NULL, ATC_V_MACH, o, 26) && !strcmp(o, "M.85") && !cpda_l_value(NULL, ATC_V_NEXT0, o, 26) && !cpda_l_value(NULL, ATC_V_DATIS, o, 26)); }
    CHECK(!cpda_notify("XXAA") && mfd_msg_has_id(&sys_atc_queue, MFD_MSG_ATC_COM_DATALINK_NOT_AVAIL));
    CHECK(!act("provider nonsense") && !act("") && !act("code") && act("code hoppie bad!") && refusal[0] == '2' && act("code hoppie ab") && refusal[0] == '2' && !cpda.code[0][0]);
    CHECK(act("code hoppie Secret.Code-0123456789 abcdefXYZ") && !refusal[0] && act("datis vatsim"));
    CHECK(strstr(frame_(), "\"datis\":\"vatsim\",\"hoppie\":true,\"sai\":false") && !strstr(frame_(), "Secret"));
    f = fopen(path, "r"); CHECK(f != NULL); n = f ? fread(file, 1, sizeof file - 1, f) : 0; file[n] = 0; if (f) fclose(f);
    CHECK(!strcmp(file, "provider none\ndatis vatsim\ncode_hoppie Secret.Code-0123456789abcdefXYZ\n") && !stat(path, &st) && (st.st_mode & 077) == 0);
    CHECK(act("test") && strstr(frame_(), "No service is selected")); CHECK(act("provider demo")); run(5); CHECK(value("link") == 2 && cpda.box.demo);
    CHECK(!cpda_l_status(NULL)[0] && !cpda_notify("X@"));
    CHECK(cpda_notify("XXAA") && value("connection") == 1); run(12); CHECK(value("connection") == 2 && !glare.atc_pending);
    run(40); CHECK(value("messages") == 1 && value("unread") == 1 && glare.atc_pending && !glare.atc_urgent && sda.force);
    command("send"); CHECK(cpda.c.next_min == 1);                                   /* nothing picked: nothing sent */
    command("wilco"); CHECK(cpda.box.pick == CPD_WILCO && value("unread") == 0); run(.2); CHECK(!glare.atc_pending);
    command("cancel"); CHECK(cpda.box.pick < 0);
    sda.checklist = 1; press(700, 845); CHECK(cpda.box.pick < 0 && cpda_sd_cursor(50, 1024 - 990, NULL) == xplm_CursorDefault); sda.checklist = 0;      /* behind the checklist: no key acts */
    sda.powered = 0; press(700, 845); CHECK(cpda.box.pick < 0); sda.powered = 1;
    press(700, 845); press(700, 845); CHECK(cpda.c.next_min == 2); run(7); CHECK(value("messages") == 0);
    cpd_receive(&cpda.c, "XXAA", "cpdlc", "/DATA2/9//WU/CONTACT XX CONTROL @128.275@", mock_time, 52920); run(.2);
    CHECK(rmpa.radios.standby[0] == 0); command("wilco"); CHECK(rmpa.radios.standby[0] == 0); command("wilco"); CHECK(rmpa.radios.standby[0] == 0x1282750u && cpda.box.tuned_khz == 128275);
    run(12); CHECK(!cpda.box.tuned_khz);
    cpda_mailbox_key(); CHECK(cpda.box.recall && sda.force);                       /* KCCU MAILBOX: the last closed message again */
    { static MfdDrawList dl; mfd_draw_reset(&dl); cpda_sd_draw(&dl); CHECK(dl.cmd_count > 5); }
    CHECK(cpda_sd_cursor(50, 1024 - 990, NULL) == xplm_CursorArrow && cpda_sd_cursor(300, 1024 - 900, NULL) == xplm_CursorDefault && cpda_sd_cursor(50, 1024 - 400, NULL) == xplm_CursorDefault);
    command("close"); CHECK(!cpda.box.recall);
    cpda_disable(); CHECK(value("link") == 1); run(.2); CHECK(value("link") == 2);   /* the plugin off and on again */
    cpd_receive(&cpda.c, "XXAA", "cpdlc", "/DATA2/10//WU/CONTACT XX CONTROL @121.500@", mock_time, 52920); run(.2); command("unable"); command("send"); CHECK(rmpa.radios.standby[0] == 0x1282750u); run(7);
    cpd_receive(&cpda.c, "XXAA", "cpdlc", "/DATA2/11//Y/CONFIRM ASSIGNED LEVEL", mock_time, 52920); run(.2); press(700, 845);
    CHECK(cpd_box(&cpda.c, 0)->dir == CPD_DOWN && !strcmp(cpd_box(&cpda.c, 0)->text, "ASSIGNED LEVEL FL370") && cpd_box(&cpda.c, 0)->mrn == 11); command("send"); run(7); CHECK(value("messages") == 0);
    cpd_receive(&cpda.c, "XXAA", "cpdlc", "/DATA2/12//Y/REQUEST POSITION REPORT", mock_time, 52920); run(.2); command("reply");
    CHECK(!strncmp(cpd_box(&cpda.c, 0)->text, "POSITION REPORT PPOS: 5030.0N00015.0W AT 1442Z/FL350", 52)); command("print"); CHECK(!strncmp(printed_name, "ATC_1442Z_XXAA", 14) && strstr(printed_text, "SPD: M.85")); command("cancel"); CHECK(cpd_box(&cpda.c, 0)->min == 12);
    rmpa.radios.active_mode[2] = A380X_RMP_MODE_FREQUENCY; run(.2); CHECK(value("link") == 1 && !strcmp(cpda_l_status(NULL), "VHF3 NOT IN DATA")); command("standby"); command("standby"); CHECK(cpd_box(&cpda.c, 0)->failed && cpd_box(&cpda.c, 0)->status == CPD_OPEN);     /* VHF 3 taken for voice */
    rmpa.radios.active_mode[2] = A380X_RMP_MODE_DATA; run(.2);
    snprintf(callsign_, sizeof callsign_, "TEST999"); run(6); CHECK(value("connection") == 0 && !strcmp(cpda.c.callsign, "TEST999"));
    CHECK(cpda_notify("XXBB")); cpda_l_disconnect(NULL); CHECK(cpda_notify("XXAA"));      /* the last station is on top of the list */
    { char o[CPD_CALL], q[CPD_CALL]; CHECK(cpda_l_station(NULL, 0, o) && !strcmp(o, "XXAA") && cpda_l_station(NULL, 1, q) && !strcmp(q, "XXBB") && !cpda_l_station(NULL, 2, q)); }
    cpda_plane_loaded(); run(.2); CHECK(value("messages") == 0 && !cpda.c.atc[0]);
    fmsa_in.true_track_deg = 1; fmsa_in.magnetic_variation_deg = 11; { char o[60]; CHECK(cpda_report(CPD_REP_TRACK, o, sizeof o) && !strcmp(o, "PRESENT GROUND TRACK 350")); }   /* magnetic = true - variation, as in a380x_adirs_adapter.inc */
    /* another service is chosen: the LOGOFF still leaves over the old one, then the old one is silent */
    CHECK(act("provider hoppie")); run(5); CHECK(cpda.net && net_on() && !strcmp(cpda_l_status(NULL), ""));
    cpd_notify(&cpda.c, "XXAA", mock_time, 52920); cpd_receive(&cpda.c, "XXAA", "cpdlc", "/DATA2/1/1/NE/LOGON ACCEPTED", mock_time, 52920); CHECK(value("connection") == 2 && net_queue("LOGOFF") == 0);
    CHECK(act("provider none")); run(.3); CHECK(value("connection") == 0 && net_on() && net_queue("LOGOFF") == 1 && !cpda_notify("XXBB"));
    run(5); CHECK(!net_on() && net_queue("") == 0); CHECK(act("provider demo")); run(5);
    CHECK(act("code hoppie") && strstr(frame_(), "\"hoppie\":false"));
    test_reports(); test_change(); test_questions(); test_new_flight(); test_cockpit(); test_print_name(); test_files(path); test_secrecy();
    CHECK(act("provider demo") && act("datis vatsim") && act("code hoppie"));
    cpda_shutdown(); CHECK(cpda_init()); CHECK(strstr(frame_(), "\"provider\":\"demo\",\"datis\":\"vatsim\",\"hoppie\":false"));
    cpda_shutdown(); remove(path);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
