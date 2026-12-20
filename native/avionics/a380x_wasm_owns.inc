/* SPDX-License-Identifier: GPL-3.0-or-later
 * Which systems FlyByWire's WASM modules (A380XWasm, a380x_wasm_link.h) run: a380x/wasm/owns, read once per
 * frame at the top of the flight loop. A C system whose bit is set stands down: it releases its X-Plane overrides
 * (on the rising edge) and stops writing X-Plane, while its cockpit controls (levers, pushbuttons, knobs and their
 * animation datarefs) keep running, because FlyByWire reads them (A380XWasm's systems.lua). A missing dataref (no
 * A380XWasm, or it stopped) reads 0: every C system runs as before. docs/WASM_TAKEOVER_PLAN.md.
 *
 * The flight controls are this plugin's (docs/FLIGHT_CONTROLS.md): A380XWasm's config.json leaves "flight_controls" out
 * of "owns". A380XWasm built before 2026-12-20 takes them all the same, so its own switch
 * (a380x/wasm/toggle_flight_controls) is pressed once after it has started. The pilot can press it again at any time.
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
    float up_s;             /* how long A380XWasm has been there */
    int controls_asked;     /* its flight-control switch has been pressed */
} wasm_owns = { NULL, XPLM_NO_PLUGIN_ID, 0.0f, 0u, 0u, 0ul, 0.0f, 0 };

static void wasm_take_flight_controls(float dt)
{
    XPLMCommandRef toggle;
    if (!wasm_owns.ref || wasm_owns.plugin < 0 || !XPLMIsPluginEnabled(wasm_owns.plugin)) { wasm_owns.up_s = 0.0f; wasm_owns.controls_asked = 0; return; }
    if (wasm_owns.mask && wasm_owns.up_s < 60.0f) wasm_owns.up_s += fminf(dt, 0.1f);   /* frames of running modules, not loading time */
    if (wasm_owns.controls_asked || wasm_owns.up_s >= 60.0f || !(wasm_owns.mask & A380X_WASM_OWNS_FLIGHT_CONTROLS)) return;
    toggle = XPLMFindCommand("a380x/wasm/toggle_flight_controls");
    if (!toggle) return;
    wasm_owns.controls_asked = 1;
    XPLMDebugString("A380X: the flight controls are taken back from FlyByWire's module; it keeps the hydraulics and its other systems\n");
    XPLMCommandOnce(toggle);
}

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
    wasm_take_flight_controls(dt);
}

static int wasm_owned(uint32_t bit) { return (wasm_owns.mask & bit) != 0; }
/* The bit was set this frame: release X-Plane overrides once. */
static int wasm_took(uint32_t bit) { return (wasm_owns.mask & bit) && !(wasm_owns.prev & bit); }
/* The bit was cleared this frame: FlyByWire gave the system back, or stopped. */
static int wasm_gave(uint32_t bit) { return !(wasm_owns.mask & bit) && (wasm_owns.prev & bit); }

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

static void wasm_send_commbus(const char *name, const char *text)
{
    A380XWasmCommBus c;
    if (!wasm_link_up() || !name || !text) return;
    c.size = sizeof(c); c.len = (uint32_t)strlen(text) + 1; c.name = name; c.data = text;
    XPLMSendMessageToPlugin(wasm_owns.plugin, A380X_WASM_MSG_COMMBUS, &c);
}

/* The failures that FlyByWire's own systems know, as their failures page sends them: the whole list on every change. */
static void wasm_send_failures(float dt)
{
    static unsigned sent_revision;
    static int sent_up;
    static float repeat;
    int up = wasm_link_up();
    if (!up) { sent_up = 0; return; }
    repeat -= dt;
    if (up != sent_up || sent_revision != a380x_failures_revision() || repeat <= 0.0f) {   /* repeat: a module loaded later */
        unsigned short ids[96];
        char text[96 * 6 + 3];
        int i, n = a380x_failures_fbw(ids, 96), at = 0;
        text[at++] = '[';
        for (i = 0; i < n; ++i) at += snprintf(text + at, sizeof(text) - (size_t)at, i ? ",%d" : "%d", ids[i]);
        snprintf(text + at, sizeof(text) - (size_t)at, "]");
        wasm_send_commbus("FBW_FAILURE_UPDATE", text);
        sent_up = up; sent_revision = a380x_failures_revision(); repeat = 5.0f;
    }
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
