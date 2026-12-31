/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS link (native/afs, plugin signature "a380x.afs"): the custom AP / FD / A-THR that flies the aircraft
 * through the virtual sidestick, the pedals and the engine throttles. While its state wire (a380x/afs/wire/state)
 * is fresh, this plugin's own AP / FD / A-THR stand down (no C guidance, no control or throttle leases), the FCU
 * pushbuttons and knobs only animate (A380XAFS reads the same a380x/xp12/fcu/... commands) and every publisher of
 * the FCU windows, the FMA, the FD bars and the FWS inputs reads the AFS state (guidance_from_afs in
 * a380x_fcu_adapter.inc). The C thrust path keeps the FADEC ceiling (engine_command_N, read by A380XAFS as the
 * A/THR limit) but stops writing the engine throttles while the AFS A/THR drives them.
 * The flight-plan half (a380x/afs/wire/fpln and sequence_to) is a380x_afs_fpln.inc.
 * Unity-build include of a380x_avionics.c right after a380x_wasm_owns.inc. */
#define A380X_AFS_LINK_INC 1
#include "../afs/a380x_afs_wire.h"

#define AFSL_STALE_S 1.0   /* heartbeat unchanged longer than this (wall time): A380XAFS gone */

static struct {
    XPLMDataRef state_ref;
    XPLMPluginID plugin;
    float retry_s;
    A380XAfsStateWire w;        /* last fresh state (zero when absent) */
    uint32_t last_heartbeat;
    double heartbeat_at;
    int present, prev, refused_logged;
} afsl = { NULL, XPLM_NO_PLUGIN_ID, 0.0f, { 0 }, 0u, -100.0, 0, 0, 0 };

/* Its sentences for the pilot (why an AP or the A/THR does not engage or drops out) and the FCU windows by value, looked up
 * when it takes over. All NULL with an A380XAFS that has none: nothing is shown or set then. */
static struct { XPLMDataRef note, note_serial, set[A380X_AFS_SET_COUNT]; int serial; } afsl_fcu;

static void afsl_find_fcu(void)
{
    int i;
    afsl_fcu.note = XPLMFindDataRef(A380X_AFS_NOTICE_DATAREF);
    afsl_fcu.note_serial = XPLMFindDataRef(A380X_AFS_NOTICE_SERIAL_DATAREF);
    for (i = 0; i < A380X_AFS_SET_COUNT; ++i) afsl_fcu.set[i] = XPLMFindDataRef(a380x_afs_set_name(i));
    afsl_fcu.serial = afsl_fcu.note_serial ? XPLMGetDatai(afsl_fcu.note_serial) : 0;   /* older sentences are not news */
}

static void afsl_update(float dt)
{
    A380XAfsStateWire t;
    double now = XPLMGetElapsedTime();
    int ok = 0;
    if (!isfinite(dt) || dt < 0.0f) dt = 0.0f;
    if (!afsl.state_ref || afsl.plugin < 0) {
        afsl.retry_s -= dt;
        if (afsl.retry_s <= 0.0f) {
            afsl.retry_s = 2.0f;
            if (!afsl.state_ref) afsl.state_ref = XPLMFindDataRef(A380X_AFS_STATE_DATAREF);
            afsl.plugin = XPLMFindPluginBySignature(A380X_AFS_PLUGIN_SIGNATURE);
        }
    }
    if (afsl.state_ref && afsl.plugin >= 0 && XPLMIsPluginEnabled(afsl.plugin)) {
        memset(&t, 0, sizeof(t));
        if (XPLMGetDatab(afsl.state_ref, &t, 0, (int)sizeof(t)) == (int)sizeof(t)) {
            if (t.magic == A380X_AFS_STATE_MAGIC && t.wire_version == A380X_AFS_WIRE_VERSION
                && t.state_size == sizeof(A380XAfsStateWire)) {
                ok = t.initialized != 0;
            } else if (!afsl.refused_logged && (t.magic || t.wire_version || t.state_size)) {
                /* all zeros: A380XAFS has not published its first frame yet (not a mismatch) */
                char line[200];
                afsl.refused_logged = 1;
                snprintf(line, sizeof(line), "A380X: A380XAFS state wire refused (magic 0x%08x version %u size %u, "
                         "expected version %u size %u): rebuild both plugins from the same source\n",
                         (unsigned)t.magic, (unsigned)t.wire_version, (unsigned)t.state_size,
                         (unsigned)A380X_AFS_WIRE_VERSION, (unsigned)sizeof(A380XAfsStateWire));
                XPLMDebugString(line);
            }
        }
    }
    if (ok && t.heartbeat != afsl.last_heartbeat) { afsl.last_heartbeat = t.heartbeat; afsl.heartbeat_at = now; }
    afsl.prev = afsl.present;
    afsl.present = ok && now - afsl.heartbeat_at < AFSL_STALE_S;
    if (afsl.present) afsl.w = t;
    else memset(&afsl.w, 0, sizeof(afsl.w));
    if (afsl.present && !afsl.prev) afsl_find_fcu();
    if (afsl.present != afsl.prev)
        XPLMDebugString(afsl.present ? "A380X: A380XAFS flies (AP/FD/A-THR, FCU, FMA); the C AP/FD/A-THR stand down\n"
                                     : "A380X: A380XAFS gone; the C AP/FD/A-THR run again (AP and A/THR off)\n");
}

static int afsl_active(void) { return afsl.present; }
static int afsl_took(void) { return afsl.present && !afsl.prev; }
static int afsl_released(void) { return !afsl.present && afsl.prev; }
/* The AFS A/THR writes the engine throttles this frame (its override_throttles lease). */
static int afsl_athr_driving(void) { return afsl.present && afsl.w.athr_driving; }
static const A380XAfsStateWire *afsl_state(void) { return &afsl.w; }

/* A new sentence for the pilot: 1 and the text, once for each. */
static int afsl_note(char *out, int size)
{
    int serial, n;
    if (!afsl.present || !afsl_fcu.note || !afsl_fcu.note_serial) return 0;
    serial = XPLMGetDatai(afsl_fcu.note_serial);
    if (serial == afsl_fcu.serial) return 0;
    afsl_fcu.serial = serial;
    n = XPLMGetDatab(afsl_fcu.note, out, 0, size - 1);
    out[n > 0 ? n : 0] = 0;
    return out[0] != 0;
}

/* An FCU window (A380X_AFS_SET_*) to a value, as if the knob were turned there. */
static void afsl_set(int which, double value)
{
    if (afsl.present && afsl_fcu.set[which]) XPLMSetDataf(afsl_fcu.set[which], (float)value);
}
