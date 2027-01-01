/* SPDX-License-Identifier: GPL-3.0-or-later
 * ATC datalink boundary: settings file, VHF 3, FMS values, ATC MSG lights, VHF 1 standby, commands, datarefs and the
 * mailbox of the lower centre screen. The rules are in a380x_cpdlc.c, the network in a380x_acars_net.c.
 * Included after a380x_rmp_adapter.inc (uses glare, sda, fmsa_*, rmpa, sys_print, sys_atc_queue, atis_city_pair, atis_network,
 * mfda_to_canvas). */
#include "a380x_acars_net.h"
#include "a380x_efb.h"
#include "a380x_cpdlc_box.h"
#include "a380x_cpdlc_demo.h"
#include "a380x_json.h"
#include "a380x_simbrief_net.h"
#include "a380x_mfd_page_atccom.h"
#include "a380x_mfd_page_cpdlc.h"
#if !defined(_WIN32)
#include <sys/stat.h>
#endif

enum { CPDA_NONE, CPDA_HOPPIE, CPDA_SAI, CPDA_BATC, CPDA_DEMO, CPDA_PROVIDERS };
static const char *const cpda_provider_names[CPDA_PROVIDERS] = {"none", "hoppie", "sai", "batc", "demo"};
static const char *const cpda_datis_names[] = {"xplane", "vatsim", "ivao", "pilotedge", "faa"};
static const struct { const char *name, *what; } cpda_commands[] = {
    {"wilco", "ATC mailbox: WILCO, a second press sends it"}, {"unable", "ATC mailbox: UNABLE, a second press sends it"},      /* CpdAnswer order */
    {"standby", "ATC mailbox: STANDBY, a second press sends it"}, {"roger", "ATC mailbox: ROGER, a second press sends it"},
    {"affirm", "ATC mailbox: AFFIRM, a second press sends it"}, {"negative", "ATC mailbox: NEGATIVE, a second press sends it"},
    {"send", "ATC mailbox: SEND"}, {"cancel", "ATC mailbox: CANCEL"}, {"reply", "ATC mailbox: REPLY with a report"},
    {"close", "ATC mailbox: CLOSE the message"}, {"recall", "ATC mailbox: RECALL the message closed last"},
    {"previous", "ATC mailbox: previous message"}, {"next", "ATC mailbox: next message"},
    {"page", "ATC mailbox: next page of a long message"}, {"print", "ATC mailbox: PRINT the message"}};
#define CPDA_COMMANDS ((int)(sizeof cpda_commands / sizeof cpda_commands[0]))
enum { CPDA_R_LINK, CPDA_R_CONNECTION, CPDA_R_MESSAGES, CPDA_R_UNREAD, CPDA_R_STATION, CPDA_R_MESSAGE, CPDA_REFS };
static const char *const cpda_ref_names[CPDA_REFS] = {"link", "connection", "messages", "unread", "station", "message"};

static struct {
    Cpdlc c;
    CpdBox box;
    CpdDemo demo;
    int initialized, provider, applied, datis, link_ok, net;     /* applied: the service the network works for now (cpda_apply) */
    unsigned demo_seen, note_seen, check_ticket, test_ticket;    /* a ticket of 0: nothing is asked */
    int test_wanted;
    char code[2][80], callsign[CPD_CALL], check[CPD_CALL], test_text[96], last[5][CPD_CALL];   /* last: stations of this session */
    double apply_at, touched_at, tuned_until, printed_until;
    AcnStatus net_status;
    XPLMCommandRef command[CPDA_COMMANDS];
    XPLMDataRef ref[CPDA_REFS];
} cpda;

static double cpda_now(void) { return (double)XPLMGetElapsedTime(); }                 /* runs in pause as well */
static double cpda_utc(void) { return isfinite(fmsa_in.utc_seconds) ? fmsa_in.utc_seconds : 0.0; }

/* ---- settings: <Output/preferences>/A380X-XP12_acars.prf, never the aircraft folder, never the log ---------------- */
static int cpda_path(char *out, size_t n)
{
    char prefs[1024] = "", *cut;
    XPLMGetPrefsPath(prefs);
    cut = strrchr(prefs, '/');
    if (!cut) cut = strrchr(prefs, '\\');
    if (!cut) return 0;
    cut[1] = 0;
    return snprintf(out, n, "%sA380X-XP12_acars.prf", prefs) < (int)n;
}
static int cpda_index(const char *const *names, int count, const char *s)
{
    int i;
    for (i = 0; i < count; ++i) if (!strcmp(names[i], s)) return i;
    return -1;
}
static void cpda_load(void)
{
    char path[1200], line[160], *v;
    FILE *f = cpda_path(path, sizeof path) ? fopen(path, "r") : NULL;
    int i, bad = 0;
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        v = line + strcspn(line, " ");
        if (*v) *v++ = 0;
        if (!strcmp(line, "provider") && (i = cpda_index(cpda_provider_names, CPDA_PROVIDERS, v)) >= 0) cpda.provider = i;
        else if (!strcmp(line, "datis") && (i = cpda_index(cpda_datis_names, 5, v)) >= 0) cpda.datis = i;
        else if (!strcmp(line, "code_hoppie") && acn_code_ok(v)) snprintf(cpda.code[0], sizeof cpda.code[0], "%s", v);
        else if (!strcmp(line, "code_sai") && acn_code_ok(v)) snprintf(cpda.code[1], sizeof cpda.code[1], "%s", v);
        else if (line[0]) bad = 1;
    }
    if (f) fclose(f);
    if (bad) XPLMDebugString("A380X ATC datalink: a part of A380X-XP12_acars.prf is not readable and left out; please set it again on the flyPad, Settings > ATSU / AOC\n");
    memset(line, 0, sizeof line);
}
static const char cpda_unsaved[] = "The datalink settings cannot be saved in X-Plane's preferences folder: they work until X-Plane ends";
static void cpda_save(void)
{
    char path[1200], part[1210];
    FILE *f = cpda_path(path, sizeof path) ? a380x_prefs_begin(path, part, sizeof part) : NULL;
    if (!f) { a380x_efb_tell(A380X_EFB_REFUSAL, cpda_unsaved); return; }
#if !defined(_WIN32)
    (void)fchmod(fileno(f), 0600);                          /* for this user only */
#endif
    fprintf(f, "provider %s\ndatis %s\n", cpda_provider_names[cpda.provider], cpda_datis_names[cpda.datis]);
    if (cpda.code[0][0]) fprintf(f, "code_hoppie %s\n", cpda.code[0]);
    if (cpda.code[1][0]) fprintf(f, "code_sai %s\n", cpda.code[1]);
    if (!a380x_prefs_end(f, path, part)) a380x_efb_tell(A380X_EFB_REFUSAL, cpda_unsaved);
}
static const char *cpda_code(void) { return cpda.provider == CPDA_HOPPIE ? cpda.code[0] : cpda.provider == CPDA_SAI ? cpda.code[1] : ""; }
static void cpda_apply(void)                                /* a new provider, code or callsign */
{
    static const AcnProvider map[CPDA_PROVIDERS] = {ACN_NONE, ACN_HOPPIE, ACN_SAI, ACN_BATC, ACN_NONE};
    cpda.apply_at = 0;
    cpda.applied = cpda.provider;
    if (map[cpda.provider] != ACN_NONE && !cpda.net) cpda.net = acn_init();      /* no thread for a pilot without a service */
    if (cpda.net) acn_configure(map[cpda.provider], cpda_code(), cpda.callsign);
}

/* ---- the core's way out ------------------------------------------------------------------------------------------- */
static unsigned cpda_send(void *ctx, const char *to, const char *type, const char *packet)
{
    (void)ctx;
    if (!cpda.link_ok || cpda.apply_at > 0.0) return 0;     /* after a change only the LOGOFF, sent before it, still leaves over the old service */
    cpda.demo.airborne = !fmsa_in.on_ground;
    if (cpda.provider == CPDA_DEMO) return cpd_demo_send(&cpda.demo, cpda.callsign, to, type, packet, cpda_now());
    if (!strcmp(type, "telex") || strstr(packet, "/Y/") || strstr(packet, "OCEANIC REQUEST")) acn_expect_answer(180);   /* Hoppie: faster polls only then */
    return acn_send(to, type, packet);
}
static void cpda_footer(MfdMsgId id) { mfd_msg_add(&sys_atc_queue, id, NULL, NULL, NULL, NULL, NULL); }
/* CONNECT page. Hoppie tells who is on line: ask first, a station that is not there would never answer. 1 = on its way. */
static int cpda_notify(const char *station)
{
    int i;
    if (!cpda.link_ok || cpda.apply_at > 0.0) { cpda_footer(MFD_MSG_ATC_COM_DATALINK_NOT_AVAIL); return 0; }      /* apply_at: a few seconds after a change */
    if (!cpda.callsign[0]) { cpda_footer(MFD_MSG_ATC_NOTIF_NOT_AVAIL_CHCK_FLT_NBR); return 0; }
    if (!cpd_station_ok(station)) { cpda_footer(MFD_MSG_ATC_FORMAT_ERROR); return 0; }
    for (i = 0; i < 4 && strcmp(cpda.last[i], station); ++i) {}
    if (i) memmove(cpda.last[1], cpda.last[0], (size_t)i * sizeof cpda.last[0]);
    snprintf(cpda.last[0], sizeof cpda.last[0], "%s", station);
    if (cpda.provider == CPDA_HOPPIE) {
        if (cpda.check_ticket && !strcmp(cpda.check, station)) return 1;        /* is asked already: impatient presses must not fill the queue */
        snprintf(cpda.check, sizeof cpda.check, "%s", station);
        cpda.check_ticket = acn_ping(station);
        if (!cpda.check_ticket) cpda_footer(MFD_MSG_ATC_COM_DATALINK_NOT_AVAIL);
        return cpda.check_ticket != 0;
    }
    return cpd_notify(&cpda.c, station, cpda_now(), cpda_utc());
}

/* ---- reports from the aircraft's own values (FlyByWire: ATC.ts position report) ----------------------------------- */
static void cpda_latlon(char *o, size_t n, double lat, double lon)
{
    int a = (int)lround(fabs(lat) * 600.0), b = (int)lround(fabs(lon) * 600.0);          /* tenths of a minute: 59.96 is the next degree, not 60.0 */
    snprintf(o, n, "%02d%02d.%d%c%03d%02d.%d%c", a / 600, a / 10 % 60, a % 10, lat < 0 ? 'S' : 'N', b / 600, b / 10 % 60, b % 10, lon < 0 ? 'W' : 'E');
}
static void cpda_level(char *o, size_t n, double ft)        /* a flight level once STD is set, feet before */
{
    long f = lround(ft / 100.0) * 100;
    f = f > 99900 ? 99900 : f < -99900 ? -99900 : f;         /* GCC 16 -Wformat-truncation: it cannot see the text fits otherwise */
    if (ft < 5000.0 || fabs(fmsa_in.pressure_alt_ft - fmsa_in.baro_alt_ft) > 60.0) snprintf(o, n, "%ldFT", f);
    else snprintf(o, n, "FL%03d", (int)lround(ft / 100.0));
}
static void cpda_zulu(char *o, size_t n, double seconds)
{
    unsigned m = (unsigned)(seconds > 0.0 && seconds < 1e9 ? seconds / 60.0 : 0.0) % 1440u;
    snprintf(o, n, "%02u%02uZ", m / 60u, m % 60u);
}
/* The n-th waypoint still ahead (0 = TO), its time when the predictions have it. */
static int cpda_waypoint(int nth, char ident[16], char time[8])
{
    const A380XFplnPlan *p = fmsa_plan(fmsa_fpln, A380X_PLAN_ACTIVE);
    int i;
    ident[0] = time[0] = 0;
    if (!p || p->active_leg_index < 0) return 0;
    for (i = p->active_leg_index; i < p->pri.count && i < A380X_FPLN_MAX_ELEMENTS; ++i) {
        if ((p->pri.el[i].flags & A380X_LEGF_DISCONTINUITY) || !p->pri.el[i].ident[0]) continue;
        if (nth--) continue;
        snprintf(ident, 16, "%.8s", p->pri.el[i].ident);
        if (fmsa_pred_current(p) && fmsa_leg_pred[i].valid) cpda_zulu(time, 8, cpda_utc() + fmsa_leg_pred[i].seconds_from_present);
        return 1;
    }
    return 0;
}
static int cpda_report(CpdReport what, char *o, size_t n)   /* 0: the crew has to write it */
{
    char pos[32], lvl[12], utc[8], wpt[16], eta[8], wpt2[16], eta2[8];
    double track;
    /* without navigation or air data nothing is invented */
    if (!fmsa_in.position_valid && (what == CPD_REP_POSITION_REPORT || what == CPD_REP_POSITION || what == CPD_REP_TRACK)) return 0;
    if (!fmsa_in.adr_valid && (what == CPD_REP_POSITION_REPORT || what == CPD_REP_LEVEL || what == CPD_REP_SPEED)) return 0;
    cpda_latlon(pos, sizeof pos, fmsa_in.lat_deg, fmsa_in.lon_deg);
    cpda_level(lvl, sizeof lvl, fmsa_in.baro_alt_ft);
    cpda_zulu(utc, sizeof utc, cpda_utc());
    track = fmod(fmsa_in.true_track_deg - fmsa_in.magnetic_variation_deg + 720.0, 360.0);      /* magnetic, as in a380x_adirs_adapter.inc */
    switch (what) {
    case CPD_REP_POSITION_REPORT:
        cpda_waypoint(0, wpt, eta); cpda_waypoint(1, wpt2, eta2);
        snprintf(o, n, "POSITION REPORT PPOS: %s AT %s/%s", pos, utc, lvl);
        if (wpt[0]) snprintf(o + strlen(o), n - strlen(o), " TO: %s AT %s", wpt, eta[0] ? eta : "----Z");
        if (wpt2[0]) snprintf(o + strlen(o), n - strlen(o), " NEXT: %s", wpt2);
        if (fmsa_in.wind_valid) snprintf(o + strlen(o), n - strlen(o), " WIND: %03d/%03d", (int)lround(fmsa_in.wind_dir_true_deg) % 360, (int)lround(fmsa_in.wind_speed_kt));
        if (fmsa_in.sat_valid) snprintf(o + strlen(o), n - strlen(o), " SAT: %dC", (int)lround(fmsa_in.sat_c));
        snprintf(o + strlen(o), n - strlen(o), " SPD: M.%02d GS: %d TRK: %03d", (int)lround(fmsa_in.mach * 100.0), (int)lround(fmsa_in.ground_speed_kt), (int)lround(fmsa_in.true_track_deg) % 360);
        return 1;
    case CPD_REP_POSITION: snprintf(o, n, "PRESENT POSITION %s", pos); return 1;
    case CPD_REP_LEVEL: snprintf(o, n, "PRESENT LEVEL %s", lvl); return 1;
    case CPD_REP_SPEED: snprintf(o, n, fmsa_in.mach > 0.5 ? "PRESENT SPEED M.%02d" : "PRESENT SPEED %d", (int)lround(fmsa_in.mach > 0.5 ? fmsa_in.mach * 100.0 : fmsa_in.cas_kt)); return 1;
    case CPD_REP_TRACK: snprintf(o, n, "PRESENT GROUND TRACK %03d", (int)lround(track) % 360); return 1;
    case CPD_REP_SQUAWK: snprintf(o, n, "SQUAWKING %04d", rmpa.radios.xpdr_code); return 1;
    case CPD_REP_ASSIGNED_LEVEL: if (!fmsa_in.fcu_alt_valid) return 0; cpda_level(lvl, sizeof lvl, fmsa_in.fcu_selected_alt_ft); snprintf(o, n, "ASSIGNED LEVEL %s", lvl); return 1;
    case CPD_REP_NEXT_WPT: if (!cpda_waypoint(0, wpt, eta)) return 0; snprintf(o, n, "NEXT WAYPOINT %s", wpt); return 1;
    case CPD_REP_NEXT_ETA: if (!cpda_waypoint(0, wpt, eta) || !eta[0]) return 0; snprintf(o, n, "NEXT WAYPOINT ETA %s", eta); return 1;
    case CPD_REP_ENSUING_WPT: if (!cpda_waypoint(1, wpt, eta)) return 0; snprintf(o, n, "ENSUING WAYPOINT %s", wpt); return 1;
    default: return 0;                                      /* heading, fuel and persons, top of descent: the crew writes them */
    }
}

static int cpda_print(const CpdMsg *m)
{
    char name[40], stamp[8], *s;
    cpda_zulu(stamp, sizeof stamp, m->utc);
    snprintf(name, sizeof name, "ATC_%s_%s_%u", stamp, m->station, m->id);        /* the number: another message of the same minute is another file */
    for (s = name; *s; ++s) if (!isalnum((unsigned char)*s)) *s = '_';           /* the station comes from outside, this becomes a file name */
    return sys_print(name, m->text);
}

/* ---- D-ATIS of the network the pilot flies on, or the real one of the FAA: FlyByWire's public service, no code needed.
 * The setting is X-Plane's weather until the pilot chooses another source; the sources are never mixed. ------------- */
#define CPDA_ATIS_SLOT 2                                    /* a380x_simbrief_net.c: WEB_SLOTS 3, 0 and 1 are the tablets' */
static struct { uint32_t id; char icao[5]; int type; } cpda_atis[4];
static int cpda_atis_count, cpda_atis_busy;
static double cpda_atis_next;

static void cpda_atis_answer(int status, char letter, const char *text)        /* to the oldest request */
{
    A380XDatisAnswer a;
    memset(&a, 0, sizeof a);
    a.request_id = cpda_atis[0].id;
    a.status = status;
    a.letter = letter;
    snprintf(a.icao, sizeof a.icao, "%s", cpda_atis[0].icao);
    snprintf(a.text, sizeof a.text, "%s", text);
    --cpda_atis_count;
    memmove(cpda_atis, cpda_atis + 1, (size_t)cpda_atis_count * sizeof cpda_atis[0]);
    a380x_mfd_atccom_deliver(&a);
}
static int cpda_atis_request(const char *icao, int type, uint32_t id)           /* 0: the host makes it from X-Plane's weather */
{
    if (!cpda.initialized || !cpda.datis) return 0;
    if (cpda_atis_count == 4) return 1;                     /* cannot happen: one request per block, three blocks */
    cpda_atis[cpda_atis_count].id = id;
    cpda_atis[cpda_atis_count].type = type;
    snprintf(cpda_atis[cpda_atis_count++].icao, sizeof cpda_atis[0].icao, "%.4s", icao);
    return 1;
}
static void cpda_atis_update(double now, int link)
{
    const char *data = NULL, *error = NULL;
    char text[A380X_DATIS_TEXT_LEN] = "", path[64], letter;
    size_t size = 0;
    int r;
    if (cpda_atis_busy) {
        A380XJson j;
        if (!(r = a380x_web_poll(CPDA_ATIS_SLOT, &data, &size, &error))) return;
        memset(&j, 0, sizeof j);
        letter = 0;
        if (r > 0 && a380x_json_parse(&j, data, size)) {    /* {"icao":..,"combined":".."} or "dep" and "arr" */
            const char *s = a380x_json_str(&j, a380x_json_get(&j, 0, cpda_atis[0].type == A380X_ATIS_ARR ? "arr" : "dep"));
            if (!s[0]) s = a380x_json_str(&j, a380x_json_get(&j, 0, "combined"));
            letter = cpd_atis(s, text, sizeof text);
        }
        a380x_json_free(&j);
        cpda_atis_busy = 0;
        cpda_atis_next = now + 2.0;
        cpda_atis_answer(text[0] ? A380X_DATIS_NEW : r > 0 || (error && !strcmp(error, "Not found")) ? A380X_DATIS_NO_REPLY : A380X_DATIS_COM_FAILED,
                         letter ? letter : '?', text);
        a380x_web_free(CPDA_ATIS_SLOT);
    }
    if (!cpda_atis_count || now < cpda_atis_next) return;
    snprintf(path, sizeof path, "/atis/%s?source=%s", cpda_atis[0].icao, cpda_datis_names[cpda.datis ? cpda.datis : 1]);
    if (link && cpda.datis && a380x_web_get(CPDA_ATIS_SLOT, path)) cpda_atis_busy = 1;
    else cpda_atis_answer(A380X_DATIS_COM_FAILED, 0, "");
}

/* ---- the keys of the mailbox: screen, commands, KCCU --------------------------------------------------------------- */
static void cpda_after(CpdDo what, const CpdMsg *m, int answered)
{
    char text[600];
    if (what != CPD_DO_NOTHING) sda.force = 1;
    if (!m) return;
    if (what == CPD_DO_PRINT) {                             /* told in the mailbox itself: nobody has to have an ATCCOM page open */
        cpda.box.printed = cpda_print(m) ? 1 : -1;
        cpda.printed_until = cpda_now() + 5.0;
        cpda_footer(cpda.box.printed > 0 ? MFD_MSG_ATC_PRINTING : MFD_MSG_ATC_PRINTER_NOT_AVAIL);
    }
    if (what == CPD_DO_REPLY) {
        if (cpda_report(cpd_report_wanted(m->text), text, sizeof text)) cpd_compose_reply(&cpda.c, m->id, text, cpda_now(), cpda_utc());
        else a380x_mfd_navigate(&mfda_mfd, MFD_CAPT, "atccom/report-modify");      /* the crew writes it there */
    }
    if (answered && m->status == CPD_SENDING && (m->answer == CPD_WILCO || m->answer == CPD_ROGER)) {
        uint32_t bcd = a380x_rmp_khz_to_bcd(cpd_frequency_khz(m->text));
        if (a380x_rmp_valid_frequency(bcd)) {               /* the crew presses the transfer key itself */
            rmpa.radios.standby[0] = bcd;
            rmpa.radios.standby_mode[0] = A380X_RMP_MODE_FREQUENCY;
            cpda.box.tuned_khz = a380x_rmp_bcd_to_khz(bcd);
            cpda.tuned_until = cpda_now() + 10.0;
        }
    }
}
static void cpda_key(CpdKey k)
{
    CpdMsg *m = cpd_box_message(&cpda.c, &cpda.box);
    int sending = m && k == CPD_KEY_1 && cpda.box.pick >= 0;
    cpda_after(cpd_box_key(&cpda.c, &cpda.box, k, cpda_now()), m, sending);
}
static int cpda_command(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    static const CpdKey keys[] = {CPD_KEY_1, CPD_KEY_2, CPD_KEY_1, CPD_KEY_CLOSE, CPD_KEY_RECALL, CPD_KEY_PREVIOUS, CPD_KEY_NEXT, CPD_KEY_PAGE, CPD_KEY_PRINT};
    int i = (int)(intptr_t)refcon;
    CpdMsg *m;
    (void)command;
    if (phase != xplm_CommandBegin || !plugin_enabled) return 1;
    m = cpd_box_message(&cpda.c, &cpda.box);
    if (i < CPD_ANSWERS) { int again = cpda.box.pick == i; cpda_after(cpd_box_pick(&cpda.c, &cpda.box, (CpdAnswer)i, cpda_now()), m, again); return 1; }
    i -= CPD_ANSWERS;
    if (i < 2 && !(cpda.box.pick >= 0 || (m && m->dir == CPD_DOWN))) return 1;   /* SEND and CANCEL only when they are on the keys */
    if (i == 2 && !(m && m->ra == CPD_RA_Y && cpda.box.pick < 0)) return 1;
    cpda_key(keys[i]);
    return 1;
}
static void cpda_mailbox_key(void) { cpda_key(cpd_box(&cpda.c, 0) ? CPD_KEY_NEXT : CPD_KEY_RECALL); }      /* KCCU MAILBOX */
/* The mailbox is on the screen: powered, not dimmed out, no native checklist page in front of it. Hidden keys never act. */
static int cpda_sd_shown(void) { return plugin_enabled && sda.powered && !sda.checklist && !sda.abnormal; }
/* Acts on the press: a release can arrive without a position (mfda_screen_touch). */
static int cpda_sd_touch(int x, int y, XPLMMouseStatus status, void *refcon)
{
    float cx, cy;
    (void)refcon;
    if (!cpda_sd_shown() || status != xplm_MouseDown) return 1;
    mfda_to_canvas(x, y, &cx, &cy);
    if (cy < 768.0f || cpda_now() - cpda.touched_at < 0.3) return 1;
    cpda.touched_at = cpda_now();
    cpda_key(cpd_box_hit(cx, cy));
    return 1;
}
static XPLMCursorStatus cpda_sd_cursor(int x, int y, void *refcon)
{
    float cx, cy;
    (void)refcon;
    mfda_to_canvas(x, y, &cx, &cy);
    return cpda_sd_shown() && cy >= 768.0f && cpd_box_hit(cx, cy) != CPD_KEY_NONE ? xplm_CursorArrow : xplm_CursorDefault;
}
/* called by sda_update for sda.overlay and for sda.list (own pages) after the page is drawn */
static void cpda_sd_draw(MfdDrawList *list) { cpda.box.now = cpda_now(); cpd_box_draw(list, &cpda.c, &cpda.box); }

/* ---- the ATCCOM pages (a380x_mfd_page_cpdlc.c) ----------------------------------------------------------------------- */
static int cpda_l_notify(void *x, const char *s) { (void)x; return cpda_notify(s); }
static void cpda_l_disconnect(void *x) { (void)x; cpda.check_ticket = 0; cpd_disconnect(&cpda.c, cpda_now(), cpda_utc()); sda.force = 1; }      /* all: also the unit that is only looked for */
static int cpda_l_station(void *x, int i, char out[CPD_CALL])
{
    (void)x;
    if (i < 0 || i > 4 || !cpda.last[i][0]) return 0;
    snprintf(out, CPD_CALL, "%s", cpda.last[i]);
    return 1;
}
static int cpda_l_value(void *x, int what, char *o, size_t n)
{
    char from[8] = "", to[8] = "", altn[8] = "", wpt[16], eta[8];
    A380XDatisBlockInfo b;
    A380XFmsValue v;
    int i;
    (void)x;
    atis_city_pair(NULL, from, to, altn);
    switch (what) {
    case ATC_V_FROM: snprintf(o, n, "%s", from); return from[0] != 0;
    case ATC_V_TO: snprintf(o, n, "%s", to); return to[0] != 0;
    case ATC_V_NEXT0: case ATC_V_NEXT1: case ATC_V_NEXT2: case ATC_V_NEXT3:
        if (!cpda_waypoint(what - ATC_V_NEXT0, wpt, eta)) return 0;
        snprintf(o, n, "%s", wpt);
        return 1;
    case ATC_V_DATIS:                                      /* the letter of the departure airport on the D-ATIS page */
        for (i = 0; from[0] && i < 3; ++i) if (a380x_mfd_atccom_block(i, &b) && b.letter && !strcmp(b.icao, from)) { snprintf(o, n, "%c", b.letter); return 1; }
        return 0;
    case ATC_V_LEVEL:
        v = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_CRZ_FL);
        if (!v.has || !(v.v >= 30.0)) return 0;
        snprintf(o, n, "FL%03d", (int)lround(v.v));
        return 1;
    case ATC_V_MACH: if (!(fmsa_in.mach > 0.5)) return 0; snprintf(o, n, "M.%02d", (int)lround(fmsa_in.mach * 100.0)); return 1;
    default: return 0;
    }
}
static int cpda_l_report(void *x, CpdReport r, char *o, size_t n) { (void)x; return cpda_report(r, o, n); }
static int cpda_l_print(void *x, unsigned id) { const CpdMsg *m = cpd_find(&cpda.c, id); (void)x; return m && cpda_print(m); }
static const char *cpda_l_status(void *x)
{
    (void)x;
    if (cpda.provider == CPDA_NONE) return "SELECT SERVICE ON FLYPAD";
    return cpda.box.service[0] ? cpda.box.service : cpda.link_ok ? "" : "COM DATALINK NOT AVAIL";
}
static const char *cpda_l_asked(void *x) { (void)x; return cpda.check_ticket ? cpda.check : ""; }
static double cpda_l_now(void *x) { (void)x; return cpda_now(); }
static double cpda_l_utc(void *x) { (void)x; return cpda_utc(); }

/* ---- flyPad: frame.acars and post('acars ...') (A380XEfbPart in a380x_efb.h). The code goes in, never out. ----------- */
static const char cpda_no_code[] = "No logon code is saved";
static const char *cpda_missing(void)                       /* what the link still needs, "" = nothing */
{
    if ((cpda.provider == CPDA_HOPPIE || cpda.provider == CPDA_SAI) && !cpda_code()[0]) return cpda_no_code;
    return cpda.provider != CPDA_NONE && !cpda.link_ok ? "Needs electrical power and VHF 3 in DATA mode" : "";
}
static void cpda_test_end(void) { cpda.test_text[0] = 0; cpda.test_ticket = 0; cpda.test_wanted = 0; }      /* what it said is about the old service */
static int cpda_tablet_action(int tablet, const A380XEfbAction *a)
{
    const char *verb = a->argc > 0 ? a->arg[0] : "";
    int i;
    (void)tablet;
    if (a->argc == 2 && !strcmp(verb, "provider") && (i = cpda_index(cpda_provider_names, CPDA_PROVIDERS, a->arg[1])) >= 0) {
        if (i != cpda.provider) {
            cpd_disconnect(&cpda.c, cpda_now(), cpda_utc());                     /* LOGOFF still goes out over the old service */
            cpda.c.clearance[0] = 0;                                              /* the new one does not know that unit: its message can be closed */
            cpda.provider = i;
            cpda_test_end();
            cpda.apply_at = cpda_now() + (cpda.net ? 4.0 : 1e-3);
        }
        cpda_save();
        return 1;
    }
    if (a->argc >= 2 && a->argc <= 4 && !strcmp(verb, "code") && (!strcmp(a->arg[1], "hoppie") || !strcmp(a->arg[1], "sai"))) {
        char code[80];                                                            /* in one or two parts; none = forget it */
        i = a->arg[1][0] == 's';
        snprintf(code, sizeof code, "%s%s", a->argc > 2 ? a->arg[2] : "", a->argc > 3 ? a->arg[3] : "");
        if (code[0] && !acn_code_ok(code)) { a380x_efb_tell(A380X_EFB_REFUSAL, "This is not a logon code: 4 to 78 letters, digits, . _ - ~"); return 1; }
        snprintf(cpda.code[i], sizeof cpda.code[i], "%s", code);
        memset(code, 0, sizeof code);
        cpda_test_end();
        cpda_save();
        if (!(cpda.apply_at > 0.0)) cpda_apply();                                  /* else in a moment: the LOGOFF is still on its way */
        return 1;
    }
    if (a->argc == 2 && !strcmp(verb, "datis") && (i = cpda_index(cpda_datis_names, 5, a->arg[1])) >= 0) { cpda.datis = i; cpda_save(); return 1; }
    if (a->argc == 1 && !strcmp(verb, "test")) {
        const char *why = cpda.provider == CPDA_NONE ? "No service is selected" : cpda.provider == CPDA_DEMO ? "The training station needs no network" :
            cpda.provider != CPDA_BATC && !cpda_code()[0] ? cpda_no_code : NULL;
        if (!cpda.test_ticket) { cpda.test_wanted = !why; snprintf(cpda.test_text, sizeof cpda.test_text, "%s", why ? why : "Checking ..."); }      /* cpda_update asks; one at a time */
        return 1;
    }
    return 0;
}
static void cpda_tablet_json(A380XEfbJson *j, int tablet)
{
    const char *missing = cpda_missing();
    (void)tablet;
    a380x_efbj_string(j, "provider", cpda_provider_names[cpda.provider]);
    a380x_efbj_string(j, "datis", cpda_datis_names[cpda.datis]);
    a380x_efbj_bool(j, "hoppie", cpda.code[0][0] != 0);                          /* a code is saved */
    a380x_efbj_bool(j, "sai", cpda.code[1][0] != 0);
    a380x_efbj_bool(j, "ok", cpda.link_ok && (cpda.provider == CPDA_DEMO || cpda.net_status.state == ACN_ONLINE));
    a380x_efbj_string(j, "text", cpda.test_text[0] ? cpda.test_text : missing[0] ? missing : cpda.net_status.text);
    a380x_efbj_string(j, "flight", cpda.callsign);
}
static const A380XEfbPart cpda_tablet = {"acars", cpda_tablet_json, cpda_tablet_action};

/* ---- values for other plugins and hardware ---------------------------------------------------------------------------- */
static int cpda_get_int(void *refcon)
{
    int i, n = 0;
    switch ((int)(intptr_t)refcon) {
    case CPDA_R_LINK: return cpda.provider == CPDA_NONE ? 0 : cpda.provider == CPDA_DEMO ? (cpda.link_ok ? 2 : 1) : (int)cpda.net_status.state;
    case CPDA_R_CONNECTION: return (int)cpda.c.link;
    case CPDA_R_MESSAGES: for (i = 0; i < CPD_RECORD; ++i) n += cpda.c.msg[i].id && cpda.c.msg[i].box; return n;
    case CPDA_R_UNREAD: for (i = 0; i < CPD_RECORD; ++i) n += cpda.c.msg[i].id && cpda.c.msg[i].box && cpda.c.msg[i].dir == CPD_UP && !cpda.c.msg[i].read; return n;
    }
    return 0;
}
static int cpda_get_bytes(void *refcon, void *out, int offset, int max)
{
    const CpdMsg *m = cpd_find(&cpda.c, cpda.c.show);
    const char *s = (int)(intptr_t)refcon == CPDA_R_STATION ? cpda.c.atc : m ? m->text : "";
    int n = (int)strlen(s);
    if (!out) return n;
    if (offset < 0 || offset >= n || max <= 0) return 0;
    if (max > n - offset) max = n - offset;
    memcpy(out, s + offset, (size_t)max);
    return max;
}

/* ---- life cycle --------------------------------------------------------------------------------------------------------- */
static int cpda_init(void)
{
    char name[96];
    int i;
    memset(&cpda, 0, sizeof cpda);
    cpd_init(&cpda.c);
    cpd_box_init(&cpda.box);
    cpda.c.send = cpda_send;
    cpda.demo.clearance = -1;
    cpda_load();
    cpda.apply_at = 1e-3;
    a380x_mfd_cpdlc_set_link(&(A380XMfdAtcLink){NULL, &cpda.c, cpda_l_notify, cpda_l_disconnect, cpda_l_station, cpda_l_value, cpda_l_report,
        cpda_l_print, cpda_l_status, cpda_l_asked, cpda_l_now, cpda_l_utc});
    for (i = 0; i < CPDA_COMMANDS; ++i) {
        snprintf(name, sizeof name, "a380x/xp12/atc/%s", cpda_commands[i].name);
        if ((cpda.command[i] = XPLMCreateCommand(name, cpda_commands[i].what))) XPLMRegisterCommandHandler(cpda.command[i], cpda_command, 1, (void *)(intptr_t)i);
    }
    for (i = 0; i < CPDA_REFS; ++i) {
        snprintf(name, sizeof name, "a380x/xp12/atc/%s", cpda_ref_names[i]);
        cpda.ref[i] = i < CPDA_R_STATION
            ? XPLMRegisterDataAccessor(name, xplmType_Int, 0, cpda_get_int, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, (void *)(intptr_t)i, NULL)
            : XPLMRegisterDataAccessor(name, xplmType_Data, 0, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, cpda_get_bytes, NULL, (void *)(intptr_t)i, NULL);
    }
    a380x_efb_add_part(&cpda_tablet);                       /* a380x_efb_init was before */
    cpda_atis_count = cpda_atis_busy = 0;
    cpda_atis_next = 0;
    atis_network = cpda_atis_request;
    cpda.initialized = 1;
    return 1;
}
static void cpda_shutdown(void)
{
    int i;
    if (!cpda.initialized) return;
    if (cpda.net) acn_shutdown();                           /* no LOGOFF: X-Plane must not wait for a network */
    for (i = 0; i < CPDA_COMMANDS; ++i) if (cpda.command[i]) XPLMUnregisterCommandHandler(cpda.command[i], cpda_command, 1, (void *)(intptr_t)i);
    for (i = 0; i < CPDA_REFS; ++i) if (cpda.ref[i]) XPLMUnregisterDataAccessor(cpda.ref[i]);
    a380x_mfd_cpdlc_set_link(NULL);
    atis_network = NULL;                                    /* the request itself ends in a380x_simbrief_shutdown */
    memset(&cpda, 0, sizeof cpda);
}
static void cpda_disable(void) { cpda.link_ok = 0; if (cpda.net) acn_enable(0); }
static void cpda_plane_loaded(void)                         /* a new flight: nothing of the old one stays */
{
    double now = cpda_now();
    if (!cpda.initialized) return;
    if (cpda.c.link != CPD_NO_ATC) cpd_disconnect(&cpda.c, now, cpda_utc());
    cpd_init(&cpda.c);
    cpd_box_init(&cpda.box);
    cpda.c.send = cpda_send;
    memset(&cpda.demo, 0, sizeof cpda.demo);
    cpda.demo.clearance = -1;
    cpda.demo_seen = cpda.note_seen = cpda.check_ticket = 0;
    cpda_test_end();
    glare.atc_pending = 0;
    a380x_mfd_cpdlc_reset();
    cpda.callsign[0] = 0;
    cpda.apply_at = now + 4.0;
}
static void cpda_update(void)
{
    static const MfdMsgId notes[] = {[CPD_NOTE_NONE] = MFD_MSG_ATC_NO_SYS_DATA, [CPD_NOTE_NO_LINK] = MFD_MSG_ATC_COM_DATALINK_NOT_AVAIL,
        [CPD_NOTE_FLT_NBR] = MFD_MSG_ATC_NOTIF_NOT_AVAIL_CHCK_FLT_NBR, [CPD_NOTE_STATION] = MFD_MSG_ATC_NOTIF_NOT_AVAIL_WITH_THIS_ATC_CTR,
        [CPD_NOTE_NO_ANSWER] = MFD_MSG_ATC_NOTIF_NOT_AVAIL_WITH_THIS_ATC_CTR, [CPD_NOTE_REJECTED] = MFD_MSG_ATC_NOTIF_NOT_AVAIL_WITH_THIS_ATC_CTR,
        [CPD_NOTE_ABORTED] = MFD_MSG_ATC_MSG_ABORTED_ACTIVE_ATC_DISCONNECTED, [CPD_NOTE_BOX_FULL] = MFD_MSG_ATC_MAILBOX_FULL,
        [CPD_NOTE_NO_ATC] = MFD_MSG_ATC_MSG_ABORTED_ACTIVE_ATC_DISCONNECTED};
    static char text[CPD_TEXT];
    char raw[32] = "", cs[CPD_CALL], from[CPD_CALL];
    const char *service = "";
    double now = cpda_now(), utc = cpda_utc();
    unsigned events;
    int i, n = 0, power, data;
    if (!cpda.initialized) return;
    /* VHF 3 carries the datalink: powered and in DATA mode (the crew can take it for voice on the RMP) */
    power = plugin_enabled && a380x_power_any(A380X_ELN_BIT(A380X_ELN_DC_ESS) | A380X_ELN_BIT(A380X_ELN_DC1), 1);
    data = rmpa.radios.active_mode[2] == A380X_RMP_MODE_DATA;
    cpda.link_ok = power && data && cpda.provider != CPDA_NONE;
    cpda_atis_update(now, power && data);
    if (cpda.net) acn_enable(power && data && cpda.applied != CPDA_NONE && cpda.applied != CPDA_DEMO);     /* the old service until apply_at: its LOGOFF */
    if (cpda.test_wanted && !(cpda.apply_at > 0.0)) {       /* the service and the code of now are in use */
        cpda.test_wanted = 0;
        if (cpda.link_ok && !(cpda.test_ticket = acn_ping(""))) snprintf(cpda.test_text, sizeof cpda.test_text, "The link is busy: please try again in a moment");
        a380x_efb_touch();
    }
    if (!cpda.test_wanted && !cpda.test_ticket && cpda_missing()[0]) cpda.test_text[0] = 0;       /* the row says what is missing, as long as it is */
    /* the ATC flight number of the FMS */
    a380x_fms_get_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_CALLSIGN, raw, sizeof raw);
    for (i = 0; raw[i] && n < 8; ++i) if (isalnum((unsigned char)raw[i])) cs[n++] = (char)toupper((unsigned char)raw[i]);
    cs[n >= 2 ? n : 0] = 0;
    if (strcmp(cs, cpda.callsign)) {                        /* LOGOFF still goes out under the old name */
        double at = now + (cpda.c.link != CPD_NO_ATC ? 4.0 : 1e-3);
        cpd_callsign(&cpda.c, cs, now, utc);
        if (cpda.apply_at < at) cpda.apply_at = at;
        snprintf(cpda.callsign, sizeof cpda.callsign, "%s", cs);
    }
    if (cpda.apply_at > 0.0 && now >= cpda.apply_at) cpda_apply();
    if (cpda.net) {
        AcnResult r;
        static AcnMessage m;
        unsigned revision = cpda.net_status.revision;
        int tested = 0;
        while (acn_result(&r)) {
            if (r.ticket == cpda.check_ticket) {
                cpda.check_ticket = 0;
                if (r.ok && strstr(r.text, cpda.check)) cpd_notify(&cpda.c, cpda.check, now, utc);
                else cpda_footer(r.ok ? MFD_MSG_ATC_NOTIF_NOT_AVAIL_WITH_THIS_ATC_CTR : MFD_MSG_ATC_COM_DATALINK_NOT_AVAIL);
                cpda.check[0] = 0;
            } else if (r.ticket == cpda.test_ticket) {
                cpda.test_ticket = 0;
                tested = 1;
                snprintf(cpda.test_text, sizeof cpda.test_text, "%s", !r.ok ? r.text : cpda_code()[0] ? "The service answers and accepts the code" : "The service answers");
                a380x_efb_touch();
            } else cpd_sent(&cpda.c, r.ticket, r.ok, now);
        }
        while (acn_receive(&m)) if (!(cpda.apply_at > 0.0)) cpd_receive(&cpda.c, m.from, m.type, m.text, now, utc);      /* else late post for what was before */
        acn_status(&cpda.net_status);
        if (!tested && !cpda.test_ticket && !cpda.test_wanted && cpda.net_status.revision != revision) cpda.test_text[0] = 0;       /* the link has changed since the test */
    }
    while (cpda.demo_seen != cpda.demo.ticket) cpd_sent(&cpda.c, ++cpda.demo_seen, 1, now);      /* also the LOGOFF after another service was chosen */
    if (cpda.provider == CPDA_DEMO && cpda.link_ok) {       /* VHF 3 is the way in as well */
        while (cpd_demo_poll(&cpda.demo, now, from, text, sizeof text)) cpd_receive(&cpda.c, from, "cpdlc", text, now, utc);
    }
    cpd_update(&cpda.c, now, utc);
    if (cpda.box.tuned_khz && now >= cpda.tuned_until) { cpda.box.tuned_khz = 0; sda.force = 1; }
    if (cpda.box.printed && now >= cpda.printed_until) { cpda.box.printed = 0; sda.force = 1; }
    cpda.box.demo = cpda.provider == CPDA_DEMO;
    if (cpda.provider != CPDA_NONE && power && !data) service = "VHF3 NOT IN DATA";
    else if (cpda.provider != CPDA_NONE && cpda.provider != CPDA_DEMO) {
        if (cpda.net_status.state == ACN_LOST) service = "LINK LOST";
        else if (cpda.net_status.state == ACN_BAD_CODE) service = "CODE REFUSED";
        else if (cpda.net_status.state == ACN_CALLSIGN) service = "FLT NBR IN USE";
        else if (cpda.provider != CPDA_BATC && !cpda_code()[0]) service = "NO LOGON CODE";
    }
    if (strcmp(service, cpda.box.service)) { snprintf(cpda.box.service, sizeof cpda.box.service, "%s", service); sda.force = 1; }
    if (cpda.c.note_serial != cpda.note_seen) { cpda.note_seen = cpda.c.note_serial; cpda_footer(notes[cpda.c.note]); }
    events = cpda.c.events;
    cpda.c.events = 0;
    if (events) sda.force = 1;
    if (events & (CPD_EV_RING | CPD_EV_RING_URGENT)) {      /* ATC MSG lights and tone: a380x_glareshield.inc */
        glare.atc_urgent = (events & CPD_EV_RING_URGENT) != 0 || (glare.atc_pending && glare.atc_urgent);
        glare.atc_pending = 1;
        glare.atc_age = 0;
        glare.atc_rang = 0;
        cpda.box.recall = 0;                                /* the new message, not one shown again */
    } else if (events & CPD_EV_READ) glare.atc_pending = 0;
}
