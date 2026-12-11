/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_json.c / a380x_simbrief.c on testdata/simbrief_ofp.json (a real OFP, trimmed: QTR321 YPAD-LFPG with
 * six step climbs) and small edge-case documents.
 *     test_simbrief testdata/simbrief_ofp.json
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "a380x_json.h"
#include "a380x_simbrief.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    char *b;
    long n;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    rewind(f);
    b = (char *)malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (b) { b[n] = 0; *len = (size_t)n; }
    return b;
}

static int parse(const char *text, A380XOfp *o, char *err)
{
    return a380x_ofp_parse(text, strlen(text), o, err, 128);
}

static void test_json(void)
{
    A380XJson j;
    const char *doc = "{\"a\":{\"b\":[1,\"2.5\",{\"c\":\"caf\\u00e9 \\\"x\\\"\"}]},\"one\":{\"k\":true},\"n\":-1.5e2}";
    CHECK(a380x_json_parse(&j, doc, strlen(doc)));
    CHECK(a380x_json_items(&j, a380x_json_path(&j, 0, "a.b")) == 3);
    CHECK(a380x_json_num(&j, a380x_json_item(&j, a380x_json_path(&j, 0, "a.b"), 1), 0) == 2.5);
    CHECK(!strcmp(a380x_json_str(&j, a380x_json_path(&j, a380x_json_item(&j, a380x_json_path(&j, 0, "a.b"), 2), "c")), "caf\xc3\xa9 \"x\""));
    CHECK(a380x_json_items(&j, a380x_json_get(&j, 0, "one")) == 1 && a380x_json_item(&j, a380x_json_get(&j, 0, "one"), 0) >= 0);
    CHECK(a380x_json_num(&j, a380x_json_get(&j, 0, "n"), 0) == -150.0);
    CHECK(a380x_json_get(&j, 0, "missing") == -1 && a380x_json_str(&j, -1)[0] == 0 && isnan(a380x_json_num(&j, -1, NAN)));
    a380x_json_free(&j);
    CHECK(!a380x_json_parse(&j, "{\"a\":[1,2}", 10));
    a380x_json_free(&j);
    CHECK(!a380x_json_parse(&j, "{\"a\":1} x", 9));
    a380x_json_free(&j);
}

static void test_edges(void)
{
    A380XOfp o;
    char err[128];
    CHECK(!parse("{\"fetch\":{\"status\":\"Error: Unknown UserID\"}}", &o, err) && strstr(err, "Unknown UserID"));
    CHECK(!parse("<OFP><fetch><status>Error</status></fetch></OFP>", &o, err) && strstr(err, "not valid JSON"));
    /* lbs, one alternate and one fix as objects (not arrays), no step climbs */
    CHECK(parse("{\"params\":{\"units\":\"lbs\"},\"general\":{\"initial_altitude\":\"35000\",\"costindex\":\"80\"},"
                "\"origin\":{\"icao_code\":\"EGLL\",\"trans_alt\":\"6000\"},\"destination\":{\"icao_code\":\"KJFK\",\"trans_level\":\"18000\"},"
                "\"alternate\":{\"icao_code\":\"KEWR\"},\"fuel\":{\"plan_ramp\":\"100000\"},"
                "\"navlog\":{\"fix\":{\"ident\":\"DVR\",\"type\":\"vor\",\"stage\":\"CRZ\",\"via_airway\":\"DCT\",\"is_sid_star\":\"0\","
                "\"pos_lat\":\"51.16\",\"pos_long\":\"1.36\",\"altitude_feet\":\"35000\",\"wind_data\":{\"level\":{\"altitude\":\"35000\","
                "\"wind_dir\":\"270\",\"wind_spd\":\"80\",\"oat\":\"-54\"}}}}}", &o, err));
    CHECK(o.lbs && fabsf(o.block - 45359.237f) < 0.5f && !strcmp(o.altn, "KEWR") && o.ci == 80 && o.nsteps == 0);
    CHECK(o.nfix == 1 && o.fix[0].nlev == 1 && o.fix[0].lev[0].spd_kt == 80.0f && o.origin_trans_alt_ft == 6000.0f);
    {
        A380XOfpChunk ch[4];
        CHECK(a380x_ofp_route_chunks(&o, ch, 4) == 1 && ch[0].kind == A380X_OFP_WAYPOINT && !strcmp(ch[0].ident, "DVR"));
    }
    a380x_ofp_free(&o);
}

static void test_ofp(const char *path)
{
    size_t len = 0;
    char *text = read_file(path, &len), err[128];
    A380XOfp o;
    A380XOfpChunk ch[200];
    A380XOfpWind w[5], x;
    float lv[4];
    int n, i, airways = 0, terms = 0;
    CHECK(text != NULL);
    if (!text) return;
    CHECK(a380x_ofp_parse(text, len, &o, err, sizeof err));
    free(text);
    CHECK(!strcmp(o.origin, "YPAD") && !strcmp(o.dest, "LFPG") && !strcmp(o.altn, "EBBR") && !strcmp(o.dest_rwy, "26L"));
    CHECK(!strcmp(o.callsign, "QTR321") && o.ci == 170 && o.crz_ft == 28000.0f && o.pax == 279 && !o.lbs);
    CHECK(o.origin_trans_alt_ft == 10000.0f && o.dest_trans_level_ft == 6000.0f);
    CHECK(o.block == 161912.0f && o.trip == 146952.0f && o.taxi == 635.0f && o.final_fuel == 2718.0f && o.freight == 0.0f);
    /* "YPAD/0280/LANOP/0300/IPKON/0320/LALAT/0340/BUTOP/0360/MARAL/0380/KOZLI/0400": origin pair skipped */
    CHECK(o.nsteps == 6 && !strcmp(o.step[0].ident, "LANOP") && o.step[0].alt_ft == 30000.0f &&
          !strcmp(o.step[5].ident, "KOZLI") && o.step[5].alt_ft == 40000.0f);
    n = a380x_ofp_route_chunks(&o, ch, 200);
    CHECK(n > 6 && ch[0].kind == A380X_OFP_PROCEDURE && !strcmp(ch[0].ident, "AREPA1"));
    CHECK(ch[1].kind == A380X_OFP_SID_TRANS && !strcmp(ch[1].ident, "AREPA"));
    CHECK(ch[2].kind == A380X_OFP_AIRWAY && !strcmp(ch[2].ident, "A585"));
    CHECK(ch[n - 1].kind == A380X_OFP_PROCEDURE && !strcmp(ch[n - 1].ident, "VEDU9J"));
    for (i = 0; i < n; ++i) {
        CHECK(strcmp(ch[i].ident, "TOC") && strcmp(ch[i].ident, "TOD") && strcmp(ch[i].ident, "LFPG"));
        if (ch[i].kind == A380X_OFP_AIRWAY) ++airways;
        if (ch[i].kind == A380X_OFP_AWY_TERM) { ++terms; CHECK(i > 0 && ch[i - 1].kind == A380X_OFP_AIRWAY); }
        if (!strcmp(ch[i].ident, "KOZLI")) CHECK(ch[i].kind == A380X_OFP_WAYPOINT);   /* "PADKA DCT KOZLI" */
    }
    CHECK(airways == terms && airways > 3);
    n = a380x_ofp_climb_winds(&o, w, 5);
    CHECK(n == 5);
    for (i = 1; i < n; ++i) CHECK(w[i].alt_ft < w[i - 1].alt_ft);
    n = a380x_ofp_descent_winds(&o, w, 5);
    CHECK(n >= 3);
    for (i = 1; i < n; ++i) CHECK(w[i].alt_ft < w[i - 1].alt_ft);
    n = a380x_ofp_cruise_levels(&o, lv, 4);
    CHECK(n == 4 && lv[0] == 28000.0f && lv[3] == 40000.0f && lv[1] > lv[0] && lv[2] > lv[1]);
    for (i = 0; i < o.nfix && strcmp(o.fix[i].ident, "LANOP"); ++i) {}
    CHECK(i < o.nfix && o.fix[i].nlev >= 2);
    if (i < o.nfix) {
        const A380XOfpFix *f = &o.fix[i];
        CHECK(a380x_ofp_wind_at(f, f->lev[1].alt_ft, &x) && fabsf(x.spd_kt - f->lev[1].spd_kt) < 0.01f &&
              fabsf(x.oat_c - f->lev[1].oat_c) < 0.01f);
        CHECK(a380x_ofp_wind_at(f, 99000.0f, &x) && x.spd_kt == f->lev[f->nlev - 1].spd_kt);
        CHECK(a380x_ofp_wind_at(f, (f->lev[1].alt_ft + f->lev[2].alt_ft) / 2, &x) &&
              x.spd_kt <= fmaxf(f->lev[1].spd_kt, f->lev[2].spd_kt) + 0.01f && x.dir_true >= 0.0f && x.dir_true < 360.0f);
    }
    a380x_ofp_free(&o);
}

int main(int argc, char **argv)
{
    test_json();
    test_edges();
    test_ofp(argc > 1 ? argv[1] : "testdata/simbrief_ofp.json");
    if (failures) { fprintf(stderr, "%d SimBrief check(s) failed\n", failures); return 1; }
    puts("SimBrief: JSON reader, OFP fields (kg / lbs), six step climbs, FBW route chunks, CLB / DES / CRZ winds passed");
    return 0;
}
