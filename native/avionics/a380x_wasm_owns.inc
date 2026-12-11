/* SPDX-License-Identifier: GPL-3.0-or-later
 * Which systems FlyByWire's WASM modules (A380XWasm, a380x_wasm_link.h) run: a380x/wasm/owns, read once per
 * frame at the top of the flight loop. A C system whose bit is set stands down: it releases its X-Plane overrides
 * (on the rising edge) and stops writing X-Plane, while its cockpit controls (levers, pushbuttons, knobs and their
 * animation datarefs) keep running, because FlyByWire reads them (A380XWasm's systems.lua). A missing dataref (no
 * A380XWasm, or it stopped) reads 0: every C system runs as before. docs/WASM_TAKEOVER_PLAN.md.
 *
 * The link's other half (plugin messages to A380XWasm) is wasm_send_lvar / wasm_send_event / wasm_get_lvar. */
#define A380X_WASM_OWNS_INC 1
#include "a380x_wasm_link.h"

static struct {
    XPLMDataRef ref;
    XPLMPluginID plugin;
    float retry_s;
    uint32_t mask, prev;
    unsigned long changes;
} wasm_owns = { NULL, XPLM_NO_PLUGIN_ID, 0.0f, 0u, 0u, 0ul };

static void wasm_owns_update(float dt)
{
    if (!isfinite(dt) || dt < 0.0f) dt = 0.0f;
    if (!wasm_owns.ref || wasm_owns.plugin < 0) {
        wasm_owns.retry_s -= dt;
        if (wasm_owns.retry_s <= 0.0f) {
            wasm_owns.retry_s = 2.0f;
            if (!wasm_owns.ref) wasm_owns.ref = XPLMFindDataRef(A380X_WASM_OWNS_DATAREF);
            wasm_owns.plugin = XPLMFindPluginBySignature(A380X_WASM_SIGNATURE);
        }
    }
    wasm_owns.prev = wasm_owns.mask;
    wasm_owns.mask = wasm_owns.ref && wasm_owns.plugin >= 0 && XPLMIsPluginEnabled(wasm_owns.plugin)
        ? (uint32_t)XPLMGetDatai(wasm_owns.ref) : 0u;
    if (wasm_owns.mask != wasm_owns.prev) {
        char line[160];
        ++wasm_owns.changes;
        snprintf(line, sizeof(line), "A380X: FlyByWire WASM owns 0x%04x (was 0x%04x); the matching A380XAvionics systems %s\n",
                 (unsigned)wasm_owns.mask, (unsigned)wasm_owns.prev, wasm_owns.mask ? "stand down" : "run");
        XPLMDebugString(line);
    }
}

static int wasm_owned(uint32_t bit) { return (wasm_owns.mask & bit) != 0; }
/* The bit was set this frame: release X-Plane overrides once. */
static int wasm_took(uint32_t bit) { return (wasm_owns.mask & bit) && !(wasm_owns.prev & bit); }

/* ---- the link: L:vars and K: events to FlyByWire (no-ops without A380XWasm) ---- */
static int wasm_link_up(void) { return wasm_owns.plugin >= 0 && wasm_owns.ref && wasm_owns.mask; }

static void wasm_send_lvar(const char *name, double value)
{
    A380XWasmSet s;
    if (!wasm_link_up() || !name || !isfinite(value)) return;
    s.size = sizeof(s); s.reserved = 0; s.name = name; s.value = value;
    XPLMSendMessageToPlugin(wasm_owns.plugin, A380X_WASM_MSG_LVAR_SET, &s);
}

static void wasm_send_event(const char *name, uint32_t d0, uint32_t d1)
{
    A380XWasmEvent e;
    if (!wasm_link_up() || !name) return;
    memset(&e, 0, sizeof(e));
    e.size = sizeof(e); e.ex1 = d1 != 0; e.name = name; e.data[0] = d0; e.data[1] = d1;
    XPLMSendMessageToPlugin(wasm_owns.plugin, A380X_WASM_MSG_EVENT, &e);
}

/* FlyByWire's L:var; `fallback` when the link is down or FlyByWire never registered it. */
static double wasm_get_lvar(const char *name, double fallback)
{
    A380XWasmGet g;
    if (!wasm_link_up() || !name) return fallback;
    g.size = sizeof(g); g.found = 0; g.name = name; g.value = fallback;
    XPLMSendMessageToPlugin(wasm_owns.plugin, A380X_WASM_MSG_LVAR_GET, &g);
    return g.found && isfinite(g.value) ? g.value : fallback;
}
