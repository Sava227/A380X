/* SPDX-License-Identifier: GPL-3.0-or-later
 * FlyByWire's L:vars on FlyByWire's displays (owns & DISPLAYS, a380x_wasm_owns.inc). A cache of every L:var the
 * WASM modules registered, kept current with A380X_WASM_MSG_LVARS_DELTA (changes since the last poll), and
 * wasm_display_value(): wherever this plugin publishes an L:var to the display helper (the PFD / ND state's
 * numbers and words, the SD frame), FlyByWire's value of that name replaces this plugin's, in every publication
 * (the same size, no value alternating between two sources: the 2026-12-01 first version added FlyByWire's
 * changes as extra entries, which the PFD's own per-update values then overwrote, and the PFD flickered).
 * Names whose source stays this plugin: the FCU (this FCU is the FCU), the FMS and its guidance, the ADIRS /
 * radio altimeter words the display bridge derives from X-Plane, the PRIM FG words (made from FlyByWire's
 * modes by guidance_from_fbw). Unity-build include of a380x_avionics.c after a380x_wasm_owns.inc. */
#define WD_MAX 4096
#if defined(__GNUC__) || defined(__clang__)
#define WD_MAYBE_UNUSED __attribute__((unused))   /* builds without the display helper (Windows without --xpkit-windows) */
#else
#define WD_MAYBE_UNUSED
#endif
#define WD_HASH 8192

typedef struct { char name[80]; double value; double changed_at; } WasmDisplayVar;
static struct {
    WasmDisplayVar var[WD_MAX];
    int count, refresh;
    int hash[WD_HASH];          /* index + 1, 0 = empty */
    uint64_t cursor;
    char *buf;
    uint32_t cap;
    int active;
    unsigned long polls, overflow;
} wd;

static uint32_t wd_hash(const char *s, size_t n)
{
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < n; ++i) h = (h ^ (unsigned char)s[i]) * 16777619u;
    return h;
}

static int wd_find(const char *name, size_t n, int insert)
{
    uint32_t h = wd_hash(name, n) & (WD_HASH - 1);
    int probe;
    if (n == 0 || n >= sizeof(wd.var[0].name)) return -1;
    for (probe = 0; probe < WD_HASH; ++probe, h = (h + 1) & (WD_HASH - 1)) {
        int k = wd.hash[h] - 1;
        if (k < 0) {
            if (!insert || wd.count >= WD_MAX) return -1;
            k = wd.count++;
            memcpy(wd.var[k].name, name, n);
            wd.var[k].name[n] = 0;
            wd.var[k].value = NAN;
            wd.var[k].changed_at = -1.0;
            wd.hash[h] = k + 1;
            return k;
        }
        if (strncmp(wd.var[k].name, name, n) == 0 && wd.var[k].name[n] == 0) return k;
    }
    return -1;
}

/* Every frame: FlyByWire's changed L:vars into the cache (only while it owns the displays). */
static void wasm_display_poll(void)
{
    A380XWasmDelta d;
    double now = XPLMGetElapsedTime();
    int attempt;
    if (!wasm_owned(A380X_WASM_OWNS_DISPLAYS)) {
        if (wd.active) { wd.active = 0; wd.cursor = 0; }   /* a new take-over starts with everything */
        return;
    }
    wd.active = 1;
    for (attempt = 0; attempt < 2; ++attempt) {
        if (!wd.buf) { wd.cap = 256u * 1024u; wd.buf = (char *)malloc(wd.cap); if (!wd.buf) { wd.cap = 0; return; } }
        memset(&d, 0, sizeof(d));
        d.size = sizeof(d); d.cursor = wd.cursor; d.buf = wd.buf; d.cap = wd.cap;
        XPLMSendMessageToPlugin(wasm_owns.plugin, A380X_WASM_MSG_LVARS_DELTA, &d);
        if (!d.more) break;
        free(wd.buf); wd.buf = NULL;
        wd.cap = d.len + 64u * 1024u;
        wd.buf = (char *)malloc(wd.cap);
        if (!wd.buf) { wd.cap = 0; return; }
    }
    if (d.more || d.len == 0) return;
    wd.cursor = d.cursor;
    ++wd.polls;
    {
        char *p = wd.buf, *end = wd.buf + d.len;
        while (p < end) {
            char *nl = memchr(p, '\n', (size_t)(end - p)), *eq;
            if (!nl) nl = end;
            eq = memchr(p, '=', (size_t)(nl - p));
            if (eq) {
                int k = wd_find(p, (size_t)(eq - p), 1);
                if (k >= 0) {
                    char num[64];
                    size_t m = (size_t)(nl - eq - 1);
                    double v;
                    if (m >= sizeof(num)) m = sizeof(num) - 1;
                    memcpy(num, eq + 1, m); num[m] = 0;
                    v = strtod(num, NULL);
                    if (isfinite(v) && v != wd.var[k].value) { wd.var[k].value = v; wd.var[k].changed_at = now; }
                } else ++wd.overflow;
            }
            p = nl + 1;
        }
    }
}

WD_MAYBE_UNUSED /* Names this plugin keeps publishing itself (see the header). */
static const char *const wd_keep[] = {
    "A32NX_FCU_", "A32NX_FM", "A32NX_FG_", "A32NX_SPEEDS_", "A32NX_PFD_", "A32NX_EFIS_", "A32NX_ADIRS_", "A32NX_RA_",
    "A32NX_ATT_HDG", "A32NX_AIR_DATA", "A32NX_AUTOPILOT_", "A32NX_PRIM_", "A32NX_FCDC_1_FG_", "A32NX_FCDC_2_FG_",
    "XMLVAR_", "A380X_EFIS_", "A32NX_TCAS_", "A32NX_OANS_WORD_1",
    "A32NX_RADIO_RECEIVER_",    /* the LS deviation: the host's scale differs from the page's */
    "A32NX_RAT_", "A32NX_ELEC_EMER_GEN_", "A32NX_ELEC_CONTACTOR_5XE",   /* the RAT is ours (docs/RAT.md) */
    "A32NX_FQMS_GROSS_WEIGHT", "A32NX_FQMS_CENTER_OF_GRAVITY_MAC",   /* its fuel computer waits for the ZFW of FlyByWire's FMS: "--" all flight long */
    "A32NX_FWC_FLIGHT_PHASE",   /* registered by the modules, written by none (0 would win) */
    "A32NX_FWC_1_DISCRETE_WORD_126", "A32NX_FWC_2_DISCRETE_WORD_126",   /* the same */
};

/* What belongs to a system that FlyByWire does not run here (config.json "owns"): its modules still compute these names,
 * but from a law, spoilers or brakes that move nothing. NAME without "L:". */
WD_MAYBE_UNUSED static int wasm_display_ours(const char *name)
{
    static const struct { uint32_t system; const char *prefix; } name_of[] = {
        {A380X_WASM_OWNS_FLIGHT_CONTROLS, "A32NX_FCDC_1_DISCRETE_WORD_1"}, {A380X_WASM_OWNS_FLIGHT_CONTROLS, "A32NX_FCDC_2_DISCRETE_WORD_1"},
        {A380X_WASM_OWNS_SPOILERS, "A32NX_SPOILERS_"}, {A380X_WASM_OWNS_SPOILERS, "A32NX_LEFT_SPOILER_"},
        {A380X_WASM_OWNS_BRAKES, "A32NX_REPORTED_BRAKE_TEMPERATURE_"},
        {A380X_WASM_OWNS_BRAKES, "A32NX_AUTOBRAKES_"}, {A380X_WASM_OWNS_BRAKES, "A32NX_ROW_ROP_"}, {A380X_WASM_OWNS_BRAKES, "A32NX_BTV_"},
        {A380X_WASM_OWNS_BRAKES, "A32NX_OANS_BTV_"},
    };
    size_t i;
    for (i = 0; i < sizeof(name_of) / sizeof(name_of[0]); ++i)
        if (!wasm_owned(name_of[i].system) && strncmp(name, name_of[i].prefix, strlen(name_of[i].prefix)) == 0) return 1;
    return 0;
}

/* FlyByWire's value for a published "L:NAME" (1), or 0: publish this plugin's. */
WD_MAYBE_UNUSED static int wasm_display_value(const char *name, double *out)
{
    size_t i;
    int k;
    if (!wd.active || !name || strncmp(name, "L:", 2) != 0) return 0;
    name += 2;
    for (i = 0; i < sizeof(wd_keep) / sizeof(wd_keep[0]); ++i)
        if (strncmp(name, wd_keep[i], strlen(wd_keep[i])) == 0) return 0;
    if (wasm_display_ours(name)) return 0;
    /* An A380XWasm built before 2026-12-20 does not learn of our failures: the HYD and ELEC pages then show the systems that have them. */
    if ((strncmp(name, "A32NX_HYD_", 10) == 0 && a380x_failures_chapter(29)) || (strncmp(name, "A32NX_ELEC_", 11) == 0 && a380x_failures_chapter(24))) return 0;
    if (strncmp(name, "A32NX_PRESS_", 12) == 0 && a380x_failed(21500)) return 0;   /* X-Plane's slow leak: FlyByWire's cabin has no such failure */
    k = wd_find(name, strlen(name), 0);
    if (k < 0 || !isfinite(wd.var[k].value)) return 0;
    *out = wd.var[k].value;
    return 1;
}

/* FlyByWire's ARINC 429 simvar (float bits | SSM << 32) as the display bridge's [value, valid] word. */
WD_MAYBE_UNUSED static void wasm_display_word(double raw, double *value, int *valid)
{
    uint64_t u = raw > 0.0 && raw < 18446744073709551616.0 ? (uint64_t)raw : 0;
    uint32_t bits = (uint32_t)(u & 0xffffffffu);
    float f;
    memcpy(&f, &bits, sizeof(f));
    *value = isfinite(f) ? (double)f : 0.0;
    *valid = ((u >> 32) & 3u) == 3u;
}

/* FlyByWire's values of `names` (L:vars nothing else publishes to that page), every publication. */
#include "a380x_wasm_pfd_names.h"
WD_MAYBE_UNUSED static void wasm_display_emit_list(char *data, size_t *size, size_t cap, int *failed,
                                                    const char *const *names, size_t count)
{
    size_t i;
    if (!wd.active) return;
    for (i = 0; i < count && !*failed; ++i) {
        int k = wd_find(names[i], strlen(names[i]), 0), n;
        if (wasm_display_ours(names[i])) continue;
        if (k < 0 || !isfinite(wd.var[k].value)) continue;
        n = snprintf(data + *size, cap - *size, "\"L:%s\":%.17g,", names[i], wd.var[k].value);
        if (n < 0 || (size_t)n >= cap - *size) *failed = 1; else *size += (size_t)n;
    }
}
