/* SPDX-License-Identifier: GPL-3.0-or-later
 * Automatic take-off pitch trim (a380x_to_trim.inc): which CG it accepts and when it moves the THS. Mocked X-Plane. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "a380x_wb.h"
typedef void *XPLMDataRef;
enum { FCTLR_TRIM, FCTLR_TRIM_UP, FCTLR_TRIM_DN, FCTLR_PAUSED, FCTLR_REPLAY, FCTLR_ON_GROUND, FCTLR_COUNT };
static float value[FCTLR_COUNT];
static struct { int ready; XPLMDataRef raw[FCTLR_COUNT]; } fctl;
static float fctl_rawf(int r) { return value[r]; }
static int fctl_rawi(int r) { return (int)value[r]; }
static void XPLMSetDataf(XPLMDataRef r, float v) { *(float *)r = v; }
static double a380x_fctl_clamp(double x, double lo, double hi) { return x < lo ? lo : x > hi ? hi : x; }
typedef struct { int valid; double to_ths_for_pct; } A380XFmsOutputs;
static struct { A380XFmsOutputs out; } fmsa_fms;
#define A380X_WASM_OWNS_PITCH_TRIM 1
static int wasm_pitch, loaded_valid, logs;
static double loaded_cg;
static char last_log[300];
static int wasm_owned(int bit) { return bit && wasm_pitch; }
static int perf_gw_cg(double *pct) { if (!loaded_valid) return 0; *pct = loaded_cg; return 1; }
static void afs_log(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(last_log, sizeof(last_log), f, a); va_end(a); ++logs; }
#include "a380x_to_trim.inc"

static int failures, checks;
#define CHECK(c, ...) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static double ths(void) { double d = NAN; fctl_ths_deg(&d); return d; }
static void run(double seconds, double gs, int power) { int i, n = (int)(seconds / 0.05); for (i = 0; i < n; ++i) fctl_takeoff_trim(0.05, 4, power, gs); }
static void reset(double ths_for, double loaded, int valid)
{
    int i;
    memset(&tot, 0, sizeof(tot)); memset(value, 0, sizeof(value)); logs = 0; last_log[0] = 0;
    for (i = 0; i < FCTLR_COUNT; ++i) fctl.raw[i] = &value[i];
    fctl.ready = 1; value[FCTLR_TRIM_UP] = value[FCTLR_TRIM_DN] = 10; value[FCTLR_ON_GROUND] = 1;
    fmsa_fms.out.valid = 1; fmsa_fms.out.to_ths_for_pct = ths_for; loaded_cg = loaded; loaded_valid = valid; wasm_pitch = 0;
}

int main(void)
{
    /* the logged case: 74.0 typed, aircraft loaded to 33.2 % */
    reset(74.0, 33.2, 1); run(30, 0, 0);
    CHECK(fabs(ths() - a380x_wb_ths_deg(33.2)) < 0.06, "74 %% ignored: THS %.2f", ths());
    CHECK(strstr(last_log, "THS 4.9 UP for the T.O CG 33.2 %") != NULL && logs == 2, "one line for the rejected value, one for the setting (%d): %s", logs, last_log);
    /* plausible entries are used */
    reset(34.5, 33.2, 1); run(30, 0, 0); CHECK(fabs(ths() - a380x_wb_ths_deg(34.5)) < 0.06 && logs == 1, "THS FOR within 3 %%: %.2f", ths());
    reset(28.5, 31.0, 1); run(30, 0, 0); CHECK(fabs(ths() - 5.8) < 0.06, "28.5 / 31.0 accepted: %.2f", ths());
    reset(40.0, 33.2, 1); run(30, 0, 0); CHECK(fabs(ths() - a380x_wb_ths_deg(33.2)) < 0.06, "40 %% on a 33 %% aircraft: loaded CG");
    reset(38.0, 0, 0); run(30, 0, 0); CHECK(fabs(ths() - a380x_wb_ths_deg(38.0)) < 0.06, "no W&B: plausible THS FOR");
    reset(74.0, 0, 0); run(30, 0, 0); CHECK(ths() == 0.0, "nothing plausible: THS untouched (%.2f)", ths());
    CHECK(logs == 1 && strstr(last_log, "not known") && !strstr(last_log, "nan"), "one readable line: %s", last_log);
    reset(74.0, NAN, 1); run(30, 0, 0); CHECK(ths() == 0.0, "W&B NAN: THS untouched");
    reset(0.0, 33.2, 1); run(30, 0, 0); CHECK(fabs(ths() - a380x_wb_ths_deg(33.2)) < 0.06 && logs == 1, "no entry: loaded CG, no complaint");
    /* never while rolling: landing at 139 kt (logged 2026-12-19), take-off roll with the levers in CL */
    reset(0.0, 32.6, 1); run(10, 139, 0); CHECK(ths() == 0.0, "landing roll-out: THS untouched (%.2f)", ths());
    run(30, 20, 0); CHECK(fabs(ths() - a380x_wb_ths_deg(32.6)) < 0.06, "taxi speed: set (%.2f)", ths());
    reset(0.0, 33.0, 1); run(30, 0, 0); loaded_cg = 36.0; { double before = ths(); run(10, 80, 0); CHECK(ths() == before, "CG change on the roll"); }
    reset(0.0, 33.0, 1); run(10, 0, 1); CHECK(ths() == 0.0, "take-off thrust: frozen");
    /* the crew keeps the THS after a trim input until the CG changes */
    reset(0.0, 33.0, 1); run(30, 0, 0); value[FCTLR_TRIM] = 0.2f; run(10, 0, 0); CHECK(fabs(ths() - 2.0) < 1e-5, "crew setting kept: %.2f", ths());
    loaded_cg = 36.0; run(30, 0, 0); CHECK(fabs(ths() - a380x_wb_ths_deg(36.0)) < 0.06, "new CG: automatic again");
    /* FlyByWire's modules own the trim (A380XWasm) */
    reset(0.0, 33.0, 1); wasm_pitch = 1; run(10, 0, 0); CHECK(ths() == 0.0, "Wasm owns pitch_trim");
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("Take-off pitch trim: %d checks passed (CG validity, W&B fallback, speed gate, crew takeover, Wasm ownership)\n", checks);
    return 0;
}
