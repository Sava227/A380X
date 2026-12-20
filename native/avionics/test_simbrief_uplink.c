/* SPDX-License-Identifier: GPL-3.0-or-later
 * SimBrief company F-PLN uplink (a380x_simbrief_uplink.inc) on the real FMS, flight plan store and X-Plane
 * navigation data: REQUEST -> COMPANY F-PLN RECEIVED -> INSERT* into the empty ACTIVE plan, then the city pair,
 * en-route waypoints / airways, STEP ALTs, INIT data and winds are checked. The fetch is stubbed (the OFP comes
 * from a file).
 *     test_simbrief_uplink <X-Plane root> [ofp.json]       (SKIPPED without the navigation data)
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "a380x_fms.h"
#include "a380x_fms_fpln.h"
#include "a380x_navdata.h"
#include "a380x_simbrief.h"
#include "a380x_simbrief_net.h"
#include "a380x_mfd_page_init.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("CHECK failed (line %d): %s\n", __LINE__, #c); ++failures; } } while (0)

/* ---- plugin environment of the .inc ---------------------------------------------------------------------- */
static void XPLMDebugString(const char *s) { fputs(s, stdout); }
static void XPLMGetPrefsPath(char *out) { out[0] = 0; }
void a380x_mfd_cpny_fpln_set_hooks(const A380XMfdCpnyFplnHooks *h) { (void)h; }
void a380x_mfd_cpny_wind_set_hooks(const A380XMfdCpnyFplnHooks *h) { (void)h; }
static A380XFms fmsa_fms;
static A380XFlightPlans *fmsa_fpln;
static A380XNavdata *fmsa_nav;
static A380XFplnAircraft fac;

/* ---- stubbed fetch: the OFP of the file ------------------------------------------------------------------- */
static A380XOfp g_ofp;
static int g_have, g_status;
void a380x_simbrief_init(const char *p) { (void)p; }
void a380x_simbrief_shutdown(void) {}
int a380x_simbrief_set_pilot_id(const char *id) { (void)id; return 1; }
const char *a380x_simbrief_pilot_id(void) { return "123456"; }
int a380x_simbrief_fetch(void) { g_status = A380X_SB_BUSY; return 1; }
A380XSimbriefStatus a380x_simbrief_poll(void) { if (g_status == A380X_SB_BUSY) g_status = A380X_SB_DONE; return (A380XSimbriefStatus)g_status; }
A380XSimbriefStatus a380x_simbrief_status(void) { return (A380XSimbriefStatus)g_status; }
const A380XOfp *a380x_simbrief_ofp(void) { return g_have ? &g_ofp : NULL; }
unsigned a380x_simbrief_revision(void) { return 1; }
const char *a380x_simbrief_message(void) { return ""; }
void a380x_simbrief_post_uplink(void) {}
int a380x_simbrief_take_uplink(void) { return 0; }
const char *a380x_fms_uplink_refusal(void) { return NULL; }

#include "a380x_simbrief_uplink.inc"

/* ---- FMS plan hooks (as a380x_fms_adapter.inc, without XPLM) ------------------------------------------------ */
static int hk_exists(struct A380XFlightPlans *p, int plan) { return a380x_fpln_plan(p, plan) != NULL; }
static unsigned hk_version(struct A380XFlightPlans *p, int plan) { const A380XFplnPlan *pl = a380x_fpln_plan(p, plan); return pl ? pl->version : 0u; }
static int hk_city_pair(struct A380XFlightPlans *p, int plan, char o[8], char d[8], char a[8])
{
    const A380XFplnPlan *pl = a380x_fpln_plan(p, plan);
    o[0] = d[0] = a[0] = 0;
    if (!pl) return 0;
    snprintf(o, 8, "%.7s", pl->pri.origin_icao); snprintf(d, 8, "%.7s", pl->pri.dest_icao); snprintf(a, 8, "%.7s", pl->alt.dest_icao);
    return 1;
}
static int hk_new_city_pair(struct A380XFlightPlans *p, int plan, const char *f, const char *t, const char *a)
{ return a380x_fpln_new_city_pair(p, plan, f, t, a) == A380X_FPLN_OK; }
static int hk_set_alternate(struct A380XFlightPlans *p, int plan, const char *a) { return a380x_fpln_set_alternate(p, plan, a) == A380X_FPLN_OK; }
static int hk_tmpy_insert(struct A380XFlightPlans *p) { return a380x_fpln_tmpy_insert(p, &fac) == A380X_FPLN_OK; }
static int hk_tmpy_erase(struct A380XFlightPlans *p) { return a380x_fpln_tmpy_erase(p) == A380X_FPLN_OK; }
static int hk_airport(void *ctx, const char *icao, A380XFmsAirportInfo *out)
{
    A380XNavAirportInfo info;
    (void)ctx;
    memset(out, 0, sizeof *out);
    memset(&info, 0, sizeof info);
    if (!a380x_nav_airport_info(fmsa_nav, icao, &info)) return 0;
    out->found = 1; snprintf(out->ident, sizeof out->ident, "%s", icao);
    out->elevation_ft = info.elev_ft; out->lat_deg = info.lat; out->lon_deg = info.lon;
    out->trans_alt_ft = isfinite(info.trans_alt_ft) ? info.trans_alt_ft : NAN;
    out->trans_level_fl = isfinite(info.trans_level_ft) ? info.trans_level_ft / 100.0 : NAN;
    return 1;
}

static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    char *b;
    long n;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f);
    b = (char *)malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (b) { b[n] = 0; *len = (size_t)n; }
    return b;
}

static int leg_index(const A380XFplnPlan *p, const char *ident)
{
    int i;
    for (i = 0; i < p->pri.count; ++i) if (!strcmp(p->pri.el[i].ident, ident)) return i;
    return -1;
}

int main(int argc, char **argv)
{
    A380XNavdataConfig cfg;
    A380XFmsNavHooks nh;
    A380XFmsPlanHooks ph;
    const A380XFplnPlan *p;
    char err[128], text[32];
    size_t len = 0;
    char *json;
    int i, s, legs = 0, discos = 0, steps = 0, wind_legs = 0;
    if (argc < 2) { printf("usage: test_simbrief_uplink <X-Plane root> [ofp.json]\n"); return 2; }
    memset(&cfg, 0, sizeof cfg);
    cfg.xplane_root = argv[1];
    fmsa_nav = a380x_nav_create(&cfg, NULL);
    if (!fmsa_nav || a380x_nav_load_global(fmsa_nav) != 0 || !a380x_nav_airport(fmsa_nav, "YPAD") || !a380x_nav_airport(fmsa_nav, "LFPG")) {
        printf("SimBrief uplink: SKIPPED (no X-Plane navigation data at %s)\n", argv[1]);
        return 0;
    }
    json = read_file(argc > 2 ? argv[2] : "testdata/simbrief_ofp.json", &len);
    if (!json || !a380x_ofp_parse(json, len, &g_ofp, err, sizeof err)) { printf("FAIL: OFP %s\n", json ? err : "unreadable"); return 1; }
    free(json);
    g_have = 1;
    fmsa_fpln = a380x_fpln_create(fmsa_nav);
    memset(&nh, 0, sizeof nh); nh.airport_lookup = hk_airport;
    memset(&ph, 0, sizeof ph);
    ph.plans = fmsa_fpln; ph.plan_exists = hk_exists; ph.plan_version = hk_version; ph.city_pair = hk_city_pair;
    ph.new_city_pair = hk_new_city_pair; ph.set_alternate = hk_set_alternate; ph.tmpy_insert = hk_tmpy_insert; ph.tmpy_erase = hk_tmpy_erase;
    a380x_fms_init(&fmsa_fms, NULL, &nh, &ph);
    memset(&fac, 0, sizeof fac);
    fac.valid = 1; fac.lat = -34.94; fac.lon = 138.53; fac.on_ground = 1;

    sbu_init();
    /* REQUEST -> received, waiting for insertion */
    sbu_hk_request(NULL, A380X_PLAN_ACTIVE);
    CHECK(sbu_hk_in_progress(NULL) && sbu_hk_requested_for(NULL) == A380X_PLAN_ACTIVE);
    sbu_update();
    CHECK(!sbu_hk_in_progress(NULL) && sbu_hk_available(NULL) && mfd_msg_has_id(&fmsa_fms.msgs, MFD_MSG_COM_FPLN_RECEIVED));
    /* INSERT* */
    sbu_hk_insert(NULL, A380X_PLAN_ACTIVE);
    CHECK(!sbu_hk_available(NULL) && sbu_hk_requested_for(NULL) == -1 && !mfd_msg_has_id(&fmsa_fms.msgs, MFD_MSG_COM_FPLN_RECEIVED));
    p = a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE);
    CHECK(p != NULL && !a380x_fpln_has_tmpy(fmsa_fpln));
    if (!p) return 1;
    CHECK(!strcmp(p->pri.origin_icao, "YPAD") && !strcmp(p->pri.dest_icao, "LFPG") && !strcmp(p->alt.dest_icao, "EBBR"));
    printf("ACTIVE F-PLN from SimBrief (%d elements):\n ", p->pri.count);
    for (i = 0; i < p->pri.count; ++i) {
        const A380XFplnLeg *l = &p->pri.el[i];
        if (a380x_fpln_is_disco(l)) { ++discos; printf(" ---"); continue; }
        ++legs;
        printf(" %s%s", l->ident, l->cruise_step.valid ? "(STEP)" : "");
        if (l->cruise_step.valid) ++steps;
        for (s = 0; s < 4; ++s) if (l->crz_wind[s].entered) { ++wind_legs; break; }
    }
    printf("\n  %d legs, %d discontinuities, %d STEP ALTs, cruise winds on %d legs, active leg %d (%s)\n", legs, discos, steps,
           wind_legs, p->active_leg_index, p->active_leg_index >= 0 ? p->pri.el[p->active_leg_index].ident : "-");
    CHECK(p->active_leg_index == 1);   /* the first leg after the origin: nothing sequenced on the ground */
    CHECK(leg_index(p, "AREPA") > 0 && leg_index(p, "KOZLI") > leg_index(p, "AREPA"));
    CHECK(leg_index(p, "LANOP") > 0 && p->pri.el[leg_index(p, "LANOP")].cruise_step.valid &&
          p->pri.el[leg_index(p, "LANOP")].cruise_step.to_alt_ft == 30000.0f);
    CHECK(leg_index(p, "KOZLI") > 0 && p->pri.el[leg_index(p, "KOZLI")].cruise_step.to_alt_ft == 40000.0f);
    CHECK(steps >= 3);
    CHECK(a380x_fms_get(&fmsa_fms, A380X_PLAN_ACTIVE, A380X_FMS_F_CRZ_FL).v == 280.0);
    CHECK(a380x_fms_get(&fmsa_fms, A380X_PLAN_ACTIVE, A380X_FMS_F_CI).v == 170.0);
    CHECK(a380x_fms_get(&fmsa_fms, A380X_PLAN_ACTIVE, A380X_FMS_F_PAX).v == 279.0);
    CHECK(fabs(a380x_fms_get(&fmsa_fms, A380X_PLAN_ACTIVE, A380X_FMS_F_TAXI).v - 635.0) < 1.0);
    text[0] = 0;
    a380x_fms_get_text(&fmsa_fms, A380X_PLAN_ACTIVE, A380X_FMS_T_FLT_NBR, text, sizeof text);
    CHECK(!strcmp(text, "QTR321"));
    CHECK(p->winds.clb[0].valid && p->winds.des[0].valid && p->winds.crz_level_valid[3] && p->winds.crz_level_ft[0] == 28000.0f);
    CHECK(p->winds.altn_valid && p->winds.sat_level_valid && wind_legs > 3);
    CHECK(p->winds.clb[0].alt_ft < p->winds.clb[1].alt_ft && p->winds.des[0].alt_ft > p->winds.des[1].alt_ft);

    {   /* CPNY WIND REQUEST: the winds only, into the plan that is there */
        A380XFplnPlan *a = &fmsa_fpln->plan[A380X_PLAN_ACTIVE];
        char dest[8];
        int n = 0;
        memset(&a->winds, 0, sizeof a->winds);
        for (i = 0; i < a->pri.count; ++i) memset(a->pri.el[i].crz_wind, 0, sizeof a->pri.el[i].crz_wind);
        sbu_wind_hk_request(NULL, A380X_PLAN_ACTIVE);
        CHECK(sbu_wind_hk_in_progress(NULL) && sbu_wind_hk_requested_for(NULL) == A380X_PLAN_ACTIVE && !sbu_hk_in_progress(NULL));
        sbu_update();
        CHECK(sbu_wind_hk_available(NULL) && !sbu_hk_available(NULL) && mfd_msg_has_id(&fmsa_fms.msgs, MFD_MSG_COM_WIND_RECEIVED));
        CHECK(!a->winds.clb[0].valid);
        sbu_wind_hk_insert(NULL, A380X_PLAN_ACTIVE);
        for (i = 0; i < a->pri.count; ++i) n += a->pri.el[i].crz_wind[0].entered;
        CHECK(n == wind_legs && a->winds.clb[0].valid && a->winds.des[0].valid && a->winds.altn_valid);
        CHECK(!sbu_wind_hk_available(NULL) && sbu_wind_hk_requested_for(NULL) == -1 && !mfd_msg_has_id(&fmsa_fms.msgs, MFD_MSG_COM_WIND_RECEIVED));
        /* SEC 1, then CLEAR* */
        CHECK(a380x_fpln_sec_copy_from_active(fmsa_fpln, 1) == 0);
        sbu_wind_hk_request(NULL, A380X_PLAN_SEC1);
        sbu_update();
        CHECK(mfd_msg_has_id(&fmsa_fms.msgs, MFD_MSG_COM_WIND_RECEIVED_SEC) && sbu_wind_hk_requested_for(NULL) == A380X_PLAN_SEC1);
        sbu_wind_hk_clear(NULL);
        CHECK(!mfd_msg_has_id(&fmsa_fms.msgs, MFD_MSG_COM_WIND_RECEIVED_SEC) && sbu_wind_hk_requested_for(NULL) == -1);
        /* an OFP for another city pair */
        snprintf(dest, sizeof dest, "%s", g_ofp.dest);
        snprintf(g_ofp.dest, sizeof g_ofp.dest, "EGLL");
        sbu_wind_hk_request(NULL, A380X_PLAN_ACTIVE);
        sbu_update();
        CHECK(!sbu_wind_hk_available(NULL) && mfd_msg_has_id(&fmsa_fms.msgs, MFD_MSG_RECEIVED_COM_WIND_NOT_VALID) && a->winds.clb[0].valid);
        snprintf(g_ofp.dest, sizeof g_ofp.dest, "%s", dest);
        /* not with a TMPY; possible once it is gone */
        sbu_wind_hk_request(NULL, A380X_PLAN_ACTIVE);
        sbu_update();
        CHECK(!mfd_msg_has_id(&fmsa_fms.msgs, MFD_MSG_RECEIVED_COM_WIND_NOT_VALID));
        CHECK(a380x_fpln_toggle_overfly(fmsa_fpln, A380X_PLAN_ACTIVE, 0, leg_index(a, "AREPA")) == 0 && a380x_fpln_has_tmpy(fmsa_fpln));
        sbu_wind_hk_insert(NULL, A380X_PLAN_ACTIVE);
        CHECK(sbu_wind_hk_available(NULL) && mfd_msg_has_id(&fmsa_fms.msgs, MFD_MSG_NOT_ALLOWED));
        a380x_fpln_tmpy_erase(fmsa_fpln);
        sbu_wind_hk_insert(NULL, A380X_PLAN_ACTIVE);
        CHECK(!sbu_wind_hk_available(NULL));
    }
    sbu_shutdown();
    a380x_ofp_free(&g_ofp);
    a380x_fpln_destroy(fmsa_fpln);
    a380x_nav_destroy(fmsa_nav);
    if (failures) { printf("%d SimBrief uplink check(s) failed\n", failures); return 1; }
    printf("SimBrief uplink: CPNY F-PLN REQUEST / INSERT* into ACTIVE: city pair + ALTN, route, %d STEP ALTs, INIT data, "
           "CLB / CRZ / DES / ALTN winds; CPNY WIND REQUEST passed\n", steps);
    return 0;
}
