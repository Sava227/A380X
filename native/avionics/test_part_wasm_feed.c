/* SPDX-License-Identifier: GPL-3.0-or-later
 * What FlyByWire's modules hear from our flight management (a380x_wasm_feed.inc): the words of the flight plan, above all the
 * height of the destination airport, which their cabin pressure needs for the descent. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "a380x_pfd_data.h"

/* ---- what stands around the file in a380x_avionics.c ---- */
typedef struct { double landing_elevation_ft; int landing_elevation_valid; } A380XFmsOutputs;   /* the two fields it reads */
enum { A380X_FMS_F_THR_RED, A380X_FMS_F_ACC, A380X_FMS_F_GA_THR_RED, A380X_FMS_F_GA_ACC, A380X_FMS_F_VAPP, A380X_FMS_F_FLEX_TEMP, FIELDS };
static double perf[FIELDS];
static A380XFmsFeed fms_feed;
static A380XFmsOutputs outputs;
static int fmsa_fms, fmsa_initialized, link_up;
static const A380XFmsOutputs *a380x_fms_outputs(const int *f) { (void)f; return &outputs; }
static double fmsa_perf(int field) { return perf[field]; }
static int wasm_link_up(void) { return link_up; }
static struct { char name[64]; double value; } sent[64];
static int count;
static void wasm_send_lvar(const char *name, double value)
{
    int i;
    for (i = 0; i < count && strcmp(sent[i].name, name); ++i) {}
    if (i == count) snprintf(sent[count++].name, sizeof sent[0].name, "%s", name);
    sent[i].value = value;
}
#include "a380x_wasm_feed.inc"

static int checks, failed;
#define CHECK(c) do { ++checks; if (!(c)) { ++failed; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
/* the word as FlyByWire reads it: the number, and 3 for "normal operation" */
static int word(const char *name, float *value)
{
    for (int i = 0; i < count; ++i) if (!strcmp(sent[i].name, name)) {
        const uint64_t w = (uint64_t)sent[i].value;
        const uint32_t bits = (uint32_t)w;
        memcpy(value, &bits, sizeof bits);
        return (int)(w >> 32);
    }
    *value = NAN;
    return -1;
}

int main(void)
{
    float v;
    /* no link to the modules: nothing is sent */
    wasm_fms_feed();
    CHECK(count == 0);

    /* linked, but the flight management has not started: no word that could be taken for a height */
    link_up = 1;
    wasm_fms_feed();
    CHECK(word("A32NX_FM1_LANDING_ELEVATION", &v) == -1);

    /* started, no destination: the word is there and says "no value" */
    fmsa_initialized = 1; fms_feed.valid = 1;
    outputs.landing_elevation_ft = 5558;
    wasm_fms_feed();
    CHECK(word("A32NX_FM1_LANDING_ELEVATION", &v) == 0 && v == 0.0f);

    /* a high airport, one below the sea, one at sea level: the height itself, valid */
    outputs.landing_elevation_valid = 1;
    for (int k = 0; k < 3; ++k) {
        const double height[] = {5558, -11, 0};
        outputs.landing_elevation_ft = height[k];
        wasm_fms_feed();
        CHECK(word("A32NX_FM1_LANDING_ELEVATION", &v) == 3 && fabsf(v - (float)height[k]) < 0.01f);
    }

    /* no number, or the flight management failed: "no value" again */
    outputs.landing_elevation_ft = NAN;
    wasm_fms_feed();
    CHECK(word("A32NX_FM1_LANDING_ELEVATION", &v) == 0 && v == 0.0f);
    outputs.landing_elevation_ft = 5558; fms_feed.valid = 0;
    wasm_fms_feed();
    CHECK(word("A32NX_FM1_LANDING_ELEVATION", &v) == 0 && v == 0.0f);

    /* the words beside it: valid only with a value */
    fms_feed.valid = 1; perf[A380X_FMS_F_THR_RED] = 2980; perf[A380X_FMS_F_GA_ACC] = 3400;
    wasm_fms_feed();
    CHECK(word("A32NX_FM1_THR_RED_ALT", &v) == 3 && v == 2980.0f);
    CHECK(word("A32NX_FM1_ACC_ALT", &v) == 0);
    CHECK(word("A32NX_FM1_MISSED_ACC_ALT", &v) == 3 && v == 3400.0f);
    CHECK(count < 64);

    printf("test_part_wasm_feed: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
