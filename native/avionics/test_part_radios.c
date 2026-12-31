/* SPDX-License-Identifier: GPL-3.0-or-later
 * The radio panels (a380x_rmp_adapter.inc) and X-Plane's audio panel: transmitter, reception and volume follow each other, whoever
 * changed them last, and neither the power nor a new flight counts as somebody's wish.
 */
/* with: a380x_mfd_draw.c */
#define XPLM410 1       /* cockpit devices */
#include "test_xplane.h"
#include <OpenGL/gl.h>
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "a380x_elec_power.h"
#include "a380x_mfd_draw.h"
#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define COM(name) "sim/cockpit2/radios/actuators/" name

/* the parts of a380x_avionics.c that come before the radio panels; no screen is drawn here */
static int plugin_enabled = 1;
static struct { int sync; } efis_flypad;
static struct { int loaded; XPLMAvionicsID (*create)(XPLMCreateAvionics_t *); void (*destroy)(XPLMAvionicsID), (*needs_drawing)(XPLMAvionicsID);
                int (*is_bound)(XPLMAvionicsID); } mfda_av;
static uint64_t __attribute__((unused)) mfda_list_hash(const MfdDrawList *list, int on) { (void)list; return (uint64_t)on; }
static int a380x_failed(int id) { (void)id; return 0; }
static void mfd_gl_draw(const MfdDrawList *list, float x, float y, float scale, int flags) { (void)list; (void)x; (void)y; (void)scale; (void)flags; }
void XPLMSetGraphicsState(int a, int b, int c, int d, int e, int f, int g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; }
GLboolean glIsEnabled(GLenum cap) { (void)cap; return 0; }
void glEnable(GLenum cap) { (void)cap; }
void glDisable(GLenum cap) { (void)cap; }
void glClear(GLbitfield mask) { (void)mask; }
void glClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a) { (void)r; (void)g; (void)b; (void)a; }
void glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { (void)r; (void)g; (void)b; (void)a; }
void glColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { (void)r; (void)g; (void)b; (void)a; }
void glBlendFunc(GLenum s, GLenum d) { (void)s; (void)d; }
#include "a380x_rmp_adapter.inc"

static void run(double seconds)
{
    int n = (int)(seconds / 0.05 + 0.5);
    while (n-- > 0) { xp_frame(0.05); rmpa_update(); }
}
static void power(int on) { a380x_power.available = 1; a380x_power.bus = on ? A380X_ELN_BIT(A380X_ELN_DC_ESS) | A380X_ELN_BIT(A380X_ELN_DC1) : 0; }
static int near(double a, double b) { return fabs(a - b) < 0.002; }
static int writes(void)
{
    static const char *const names[5] = {COM("audio_com_selection"), COM("audio_selection_com1"), COM("audio_selection_com2"),
                                         COM("audio_volume_com1"), COM("audio_volume_com2")};
    int i, n = 0;
    for (i = 0; i < 5; ++i) { n += xp(names[i])->writes; xp(names[i])->writes = 0; }
    return n;
}
/* X-Plane and RMP 1 say the same: transmitter 1 or 2, reception, volumes. */
static int both(int tx, int rx1, int rx2, double vol1, double vol2)
{
    int same = xp_get(COM("audio_com_selection")) == tx + 5 && rmpa.unit[0].tx == tx
        && xp_get(COM("audio_selection_com1")) == rx1 && rmpa.rx[0][0] == rx1 && rmpa.unit[0].rx[0] == rx1
        && xp_get(COM("audio_selection_com2")) == rx2 && rmpa.rx[0][1] == rx2 && rmpa.unit[0].rx[1] == rx2
        && near(xp_get(COM("audio_volume_com1")), vol1) && near(rmpa.volume[0][0], vol1)
        && near(xp_get(COM("audio_volume_com2")), vol2) && near(rmpa.volume[0][1], vol2);
    if (!same) printf("X-Plane tx %g rx %g %g vol %g %g; RMP tx %d rx %d %d vol %g %g\n", xp_get(COM("audio_com_selection")) - 5,
                      xp_get(COM("audio_selection_com1")), xp_get(COM("audio_selection_com2")), xp_get(COM("audio_volume_com1")),
                      xp_get(COM("audio_volume_com2")), rmpa.unit[0].tx, rmpa.rx[0][0], rmpa.rx[0][1], rmpa.volume[0][0], rmpa.volume[0][1]);
    return same;
}
static double rounded(const char *name, double was, double now) { (void)was; return strstr(name, "volume") ? floor(now * 4.0) / 4.0 : now; }

int main(void)
{
    /* loading: the pilot's volumes and COM 2 stay, the start position transmits and listens on VHF 1 */
    xp_set(COM("audio_com_selection"), 7);
    xp_set(COM("audio_selection_com1"), 0); xp_set(COM("audio_selection_com2"), 1);
    xp_set(COM("audio_volume_com1"), 0.85); xp_set(COM("audio_volume_com2"), 0.4);
    xp_set(COM("com1_frequency_hz_833"), 118100); xp_set(COM("com2_frequency_hz_833"), 121500);
    power(1);
    assert(rmpa_init());
    run(0.1); assert(both(1, 1, 1, 0.85, 0.4));
    xp_set(COM("audio_com_selection"), 7); xp_set(COM("audio_volume_com1"), 1.0);        /* X-Plane sets its panel up */
    run(1.0); assert(both(1, 1, 1, 0.85, 0.4));
    run(5.0); writes(); run(5.0); assert(both(1, 1, 1, 0.85, 0.4) && !writes());

    /* a pilot client or a panel */
    xp_set(COM("audio_com_selection"), 7);
    run(0.1); assert(both(2, 1, 1, 0.85, 0.4) && XPLMGetDatai(XPLMFindDataRef("a380x/xp12/rmp/1/lamp/vhf2_call")) == 1);
    xp_set(COM("audio_selection_com1"), 0);
    run(0.1); assert(rmpa.rx[0][0] == 1);                                                /* perhaps the power is going */
    run(0.4); assert(both(2, 0, 1, 0.85, 0.4));
    xp_set(COM("audio_selection_com1"), 1); xp_set(COM("audio_volume_com2"), 0.55);
    run(0.1); assert(both(2, 1, 1, 0.85, 0.55));
    xp_set(COM("audio_volume_com1"), 0);
    run(0.5); assert(both(2, 1, 1, 0.0, 0.55));
    xp_set(COM("audio_volume_com1"), 0.7);
    run(0.1); assert(both(2, 1, 1, 0.7, 0.55) && !writes());                             /* nothing was answered */
    assert(rmpa.unit[1].tx == 1);

    /* the cockpit's own keys and knobs, written once */
    xp_press("a380x/xp12/rmp/1/vhf1_call"); run(0.5); assert(both(1, 1, 1, 0.7, 0.55) && writes() == 1);
    xp_press("a380x/xp12/rmp/1/vhf2_knob_push"); run(0.5); assert(both(1, 1, 0, 0.7, 0.55) && writes() == 1);
    xp_press("a380x/xp12/rmp/1/vhf1_knob_down"); run(0.5); assert(both(1, 1, 0, 0.6, 0.55) && writes() == 1);
    XPLMSetDataf(XPLMFindDataRef("a380x/xp12/rmp/1/vhf2_volume"), 0.9f);
    run(0.5); assert(both(1, 1, 0, 0.6, 0.9) && writes() == 1);

    /* VHF 3 and "no transmitter" do not exist in X-Plane: its own selection stays, and a new one counts */
    xp_press("a380x/xp12/rmp/1/vhf3_call"); run(0.5);
    assert(rmpa.unit[0].tx == 3 && xp_get(COM("audio_com_selection")) == 6 && !writes());
    xp_set(COM("audio_com_selection"), 7); run(0.1); assert(both(2, 1, 0, 0.6, 0.9));
    xp_press("a380x/xp12/rmp/1/vhf2_call"); run(0.5);
    assert(rmpa.unit[0].tx == 0 && xp_get(COM("audio_com_selection")) == 7 && !writes());
    xp_press("a380x/xp12/rmp/1/vhf1_call"); run(0.5); assert(both(1, 1, 0, 0.6, 0.9) && writes() == 1);
    xp_set(COM("audio_com_selection"), 9); run(0.5); assert(rmpa.unit[0].tx == 1);       /* some other radio of X-Plane */
    xp_set(COM("audio_com_selection"), 6); run(0.5); assert(both(1, 1, 0, 0.6, 0.9) && !writes());

    /* panels that go together (flyPad setting) */
    efis_flypad.sync = 1;
    xp_set(COM("audio_com_selection"), 7); run(0.1);
    assert(both(2, 1, 0, 0.6, 0.9) && rmpa.unit[1].tx == 2 && rmpa.unit[2].tx == 2);
    efis_flypad.sync = 0;

    /* the power goes, X-Plane's panel a little earlier than ours; it comes back: everything as it was */
    xp_set(COM("audio_selection_com1"), 0); xp_set(COM("audio_volume_com1"), 0);
    run(0.1); power(0);
    xp_set(COM("audio_com_selection"), 6); xp_set(COM("audio_volume_com2"), 0);
    run(0.5); assert(rmpa.unit[0].tx == 2 && rmpa.rx[0][0] == 1 && near(rmpa.volume[0][0], 0.6) && near(rmpa.volume[0][1], 0.9) && !writes());
    run(20.0); assert(rmpa.unit[0].tx == 2 && rmpa.rx[0][0] == 1 && near(rmpa.volume[0][0], 0.6) && !writes());
    power(1);
    run(0.1); assert(both(2, 1, 0, 0.6, 0.9) && writes() == 4);
    run(5.0); assert(both(2, 1, 0, 0.6, 0.9) && !writes());
    /* a knob is turned in the dark as well; the transmitter key is not */
    power(0); run(2.0);
    xp_set(COM("audio_volume_com1"), 0.3); xp_set(COM("audio_selection_com2"), 1); xp_set(COM("audio_com_selection"), 6);
    run(1.0); assert(near(rmpa.volume[0][0], 0.3) && rmpa.rx[0][1] == 1 && rmpa.unit[0].tx == 2 && !writes());
    xp_press("a380x/xp12/rmp/1/vhf1_knob_up"); run(1.0); assert(near(xp_get(COM("audio_volume_com1")), 0.3) && !writes());
    power(1); run(1.0); assert(both(2, 1, 1, 0.4, 0.9) && writes() == 2);
    /* the panel's own switch OFF: the same */
    rmpa.unit[0].brightness = 0; run(0.1); xp_set(COM("audio_com_selection"), 6); run(3.0);
    assert(rmpa.unit[0].tx == 2 && !writes());
    rmpa.unit[0].brightness = 1; run(0.1); assert(both(2, 1, 1, 0.4, 0.9) && writes() == 1);

    /* a new flight puts X-Plane's panel to its own start position: the cockpit keeps its own */
    run(5.0); rmpa_new_flight();
    run(0.5); xp_set(COM("audio_com_selection"), 6); xp_set(COM("audio_volume_com1"), 1.0); xp_set(COM("audio_selection_com2"), 0);
    run(0.1); assert(both(2, 1, 1, 0.4, 0.9) && writes() == 3);
    run(5.0); xp_set(COM("audio_com_selection"), 6); run(0.1); assert(both(1, 1, 1, 0.4, 0.9) && !writes());
    /* a new aircraft with X-Plane's volume at nothing: not a silent radio */
    xp_set(COM("audio_volume_com1"), 0); rmpa_reset(); run(0.1); assert(near(rmpa.volume[0][0], 0.6) && near(rmpa.volume[0][1], 0.9));

    /* an X-Plane that stores something else than it is told: written once for each turn, and the knob still turns */
    run(5.0); xp_stores = rounded; writes();
    xp_press("a380x/xp12/rmp/1/vhf1_knob_up"); run(2.0);
    assert(near(rmpa.volume[0][0], 0.7) && near(xp_get(COM("audio_volume_com1")), 0.5) && writes() == 1);
    xp_press("a380x/xp12/rmp/1/vhf1_knob_up"); run(2.0);
    assert(near(rmpa.volume[0][0], 0.8) && near(xp_get(COM("audio_volume_com1")), 0.75) && writes() == 1);
    xp_stores = NULL;
    /* not a number, or more than everything */
    xp_set(COM("audio_volume_com1"), NAN); run(1.0); assert(near(rmpa.volume[0][0], 0.8));
    xp_set(COM("audio_volume_com1"), 7); run(1.0); assert(near(rmpa.volume[0][0], 1.0) && !writes());

    rmpa_shutdown();
    assert(!xp_handlers() && !xp_registered());
    /* an X-Plane without these datarefs: the panels work on their own */
    xp_restart(); xp_missing = COM("audio_com_selection");
    assert(rmpa_init()); run(2.0);
    xp_press("a380x/xp12/rmp/1/vhf2_call"); run(1.0); assert(rmpa.unit[0].tx == 2);
    rmpa_shutdown();
    puts("Radio panels: transmitter, reception and volume follow X-Plane's audio panel both ways, through power, new flights and odd answers passed");
    return 0;
}
