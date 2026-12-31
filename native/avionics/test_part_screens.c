/* SPDX-License-Identifier: GPL-3.0-or-later
 * How often the cockpit screens are drawn: a380x_screen_rate.inc, and with it the ISIS (a380x_isis_adapter.inc) and the
 * RMPs (a380x_rmp_adapter.inc) on the mock SDK of test_mfd_adapter.c. A screen whose picture stays the same is drawn once a
 * second at most; one that moves, at its rate; from far away four times a second.
 */
/* with: a380x_mfd_draw.c a380x_mfd_ui.c a380x_mfd.c a380x_mfd_formats.c a380x_fms_messages.c a380x_fms_speeds.c a380x_fms.c a380x_navdata.c a380x_fms_fpln.c a380x_fmgc_guidance.c a380x_mfd_pages.c a380x_sd.c */
#ifndef XPLM410
#define XPLM410 1
#endif
#define main mfd_fixture_main
#include "test_mfd_adapter.c"
#undef main
#include "test_flypad_settings.h"

/* ---- what the modules need besides ---- */
void XPLMCommandOnce(XPLMCommandRef c) { (void)c; }
void XPLMSetDatai(XPLMDataRef r, int v) { (void)r; (void)v; }
void XPLMSetDataf(XPLMDataRef r, float v) { (void)r; (void)v; }
double XPLMGetDatad(XPLMDataRef r) { return XPLMGetDataf(r); }
int XPLMGetDatab(XPLMDataRef r, void *out, int at, int n) { (void)r; (void)at; if (out && n > 0) memset(out, 0, (size_t)n); return n; }
void XPLMGenerateTextureNumbers(int *ids, int n) { while (n-- > 0) ids[n] = n + 1; }
void XPLMBindTexture2d(int t, int u) { (void)t; (void)u; }
void glTexCoord2f(GLfloat a, GLfloat b) { (void)a; (void)b; }
void glPixelStorei(GLenum a, GLint b) { (void)a; (void)b; }
void glTexParameteri(GLenum a, GLenum b, GLint c) { (void)a; (void)b; (void)c; }
void glDeleteTextures(GLsizei n, const GLuint *t) { (void)n; (void)t; }
void glTexImage2D(GLenum a, GLint b, GLint c, GLsizei d, GLsizei e, GLint f, GLenum g, GLenum h, const GLvoid *p)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)p; }
void a380x_mfd_page_data_register(void) {}
static int a380x_failed(int item) { (void)item; return 0; }
static void gb_scope_begin(void) {}
static void gb_scope_end(void) {}
static struct { struct { int loc_valid, gs_valid; float loc_dots, gs_dots; } side[2]; } refs;
static A380XFms fmsa_fms;
static struct { int sync; } efis_flypad;
/* the part of a380x_cockpit_lever.inc that is used */
enum { CS_LOCAL_X, CS_LOCAL_Y, CS_LOCAL_Z, CS_VIEW_EXTERNAL, CS_VIEW_X, CS_VIEW_Y, CS_VIEW_Z, CS_RAW_COUNT };
static XPLMDataRef cockpit_sound_raw[CS_RAW_COUNT];
static double view[CS_RAW_COUNT];
static double cockpit_sound_value(int r) { return view[r]; }

#include "a380x_screen_rate.inc"
#include "a380x_isis_adapter.inc"
#include "a380x_rmp_adapter.inc"

static float sim[ISIS_RAW_COUNT];
static float sim_getf(void *r) { return *(float *)r; }
static int sim_geti(void *r) { return (int)*(float *)r; }
static int sim_volts(void *r, float *out, int at, int n) { (void)r; if (out) for (int i = 0; i < n; ++i) out[i] = 28.0f; return at + n; }

static MockDevice *screen(const char *id)
{
    for (int i = mock_device_count - 1; i >= 0; --i) if (mock_devices[i].alive && !strcmp(mock_devices[i].id, id)) return &mock_devices[i];
    assert(!"device"); return NULL;
}
static int moving;
/* <seconds> of a simulator at <fps>; how often each screen was asked to draw */
static struct { int isis[2], rmp[3]; } asked;
static void fly(double seconds, double fps)
{
    MockDevice *d[5];
    int before[5], i, frames = (int)(seconds * fps + 0.5);
    for (i = 0; i < 5; ++i) { d[i] = screen(i < 2 ? isis_device_ids[i] : rmp_device_ids[i - 2]); before[i] = d[i]->redraws; }
    for (i = 0; i < frames; ++i) {
        mock_clock += (float)(1.0 / fps);
        if (moving) {   /* ISIS 1 shows attitude and altitude, ISIS 2 the heading */
            sim[ISIS_RAW_PITCH] = 10.0f * sinf(mock_clock); sim[ISIS_RAW_ALT] += 3.0f; sim[ISIS_RAW_HEADING] = fmodf(mock_clock * 3.0f, 360.0f);
        }
        screen_rate_update();
        isis_adapter_update((float)(1.0 / fps));
        rmpa_update();
    }
    for (i = 0; i < 5; ++i) (i < 2 ? asked.isis : asked.rmp - 2)[i] = d[i]->redraws - before[i];
}
static void look(int outside, double metres)
{
    view[CS_VIEW_EXTERNAL] = outside;
    view[CS_LOCAL_X] = 12000; view[CS_LOCAL_Y] = 900; view[CS_LOCAL_Z] = -8000;
    view[CS_VIEW_X] = 12000 + metres * 0.6; view[CS_VIEW_Y] = 900; view[CS_VIEW_Z] = -8000 + metres * 0.8;
}

/* PFD and ND pictures a second in 60 s of a simulator at <fps>; *gap = the longest time between two of them, in frames.
 * shaky 1: its frame times are off by up to a tenth, 2: the frames are, but come from a screen of exactly <fps> */
static double pictures(double fps, int shaky, double *gap)
{
    static double start = 1000.0;
    double last = start - 1.0, now = start;
    int i, n = 0, frames = (int)(60 * fps);
    *gap = 0;
    for (i = 0; i < frames; ++i) {
        double off = .1 * (2.0 * rand() / RAND_MAX - 1.0);
        now = shaky == 1 ? now + (1.0 + off) / fps : start + (i + 1 + (shaky ? off : 0.0)) / fps;
        if (!screen_due(now, last, 1.0 / 75)) continue;
        if (n++) *gap = fmax(*gap, (now - last) * fps);
        last = now;
    }
    start = now + 5.0;
    return n / 60.0;
}

int main(void)
{
    int i;
    start();
    for (i = 0; i < CS_RAW_COUNT; ++i) cockpit_sound_raw[i] = (XPLMDataRef)&view[i];
    for (i = 0; i < ISIS_RAW_COUNT; ++i)
        XPLMRegisterDataAccessor(isis_raw_names[i], i == ISIS_RAW_BUS || i == ISIS_RAW_BATTERY ? xplmType_FloatArray : xplmType_Float | xplmType_Int,
                                 1, sim_geti, NULL, sim_getf, NULL, NULL, NULL, NULL, NULL, sim_volts, NULL, NULL, NULL, &sim[i], NULL);
    sim[ISIS_RAW_IAS] = 250; sim[ISIS_RAW_ALT] = 12000; sim[ISIS_RAW_BARO] = 29.92f; sim[ISIS_RAW_MACH] = .5f;
    memset(&fmsa_fms, 0, sizeof(fmsa_fms));
    isis_adapter_init();
    CHECK(isis.initialized && rmpa_init());
    for (i = 0; i < 3; ++i) CHECK(screen(rmp_device_ids[i])->p.drawOnDemand == 1);
    look(0, 27);
    isis_adapter_plane_loaded();
    fly(120, 50);                                       /* power-up, self-test */
    CHECK(rmpa.unit[0].state == A380X_RMP_ON);

    /* --- nothing changes: one safety redraw a second for the RMPs, none for the ISIS */
    fly(10, 60);
    CHECK(asked.isis[0] == 0 && asked.isis[1] == 0);
    for (i = 0; i < 3; ++i) CHECK(asked.rmp[i] >= 9 && asked.rmp[i] <= 11);

    /* --- a key press shows in the next frame, on its own panel; the common standby frequency on all three */
    fly(.02, 50);
    run_command("a380x/xp12/rmp/2/sqwk", xplm_CommandBegin); run_command("a380x/xp12/rmp/2/sqwk", xplm_CommandEnd);
    rmpa.shown_at[0] = rmpa.shown_at[1] = rmpa.shown_at[2] = mock_clock;
    fly(.02, 50);
    CHECK(asked.rmp[0] == 0 && asked.rmp[1] == 1 && asked.rmp[2] == 0);
    rmpa.radios.standby[0] = a380x_rmp_khz_to_bcd(121500);
    fly(.02, 50);
    CHECK(asked.rmp[0] == 1 && asked.rmp[1] == 0 && asked.rmp[2] == 1);   /* RMP 2 shows the SQWK page */
    /* --- what is asked for is what is drawn */
    CHECK(rmpa_build(0) == 1 && rmpa.shown[0] == mfda_list_hash(&rmpa_list, 1));
    screen(rmp_device_ids[0])->p.drawCallback(screen(rmp_device_ids[0])->p.refcon);
    CHECK(rmpa.shown[0] == mfda_list_hash(&rmpa_list, 1));
    /* --- power off: dark at once, and drawn once a second */
    memset(&a380x_power, 0, sizeof(a380x_power)); a380x_power.available = 1;
    fly(.02, 50);
    CHECK(rmpa.unit[0].state != A380X_RMP_ON && asked.rmp[0] == 1);
    CHECK(rmpa_build(0) == 0);
    a380x_power.available = 0;
    fly(120, 50);

    /* --- moving: the ISIS at up to 30 a second in the cockpit and near the aircraft, 4 from far away */
    moving = 1;
    fly(10, 60); CHECK(asked.isis[0] >= 280 && asked.isis[0] <= 301 && asked.isis[1] >= 280);
    fly(10, 25); CHECK(asked.isis[0] >= 245);
    look(1, 60); fly(10, 60); CHECK(asked.isis[0] >= 280);
    look(1, 90); fly(10, 60); CHECK(asked.isis[0] >= 38 && asked.isis[0] <= 41 && asked.isis[1] >= 38 && asked.isis[1] <= 41);
    screen(isis_device_ids[1])->popup = 1;
    fly(10, 60); CHECK(asked.isis[0] <= 41 && asked.isis[1] >= 280);
    screen(isis_device_ids[1])->popup = 0; screen(isis_device_ids[1])->popped_out = 1;
    fly(10, 60); CHECK(asked.isis[1] >= 280);
    screen(isis_device_ids[1])->popped_out = 0;
    look(1, 90); fly(.13, 60); look(0, 27); fly(1.0 / 60, 60);
    CHECK(asked.isis[0] == 1);                          /* back in the cockpit: in the first frame */
    /* --- a simulator without one of the view values: never "far away" */
    look(1, 900); screen_rate_update(); CHECK(screen_away(NULL));
    cockpit_sound_raw[CS_VIEW_Y] = NULL; screen_rate_update(); CHECK(!screen_away(NULL));
    cockpit_sound_raw[CS_VIEW_Y] = (XPLMDataRef)&view[CS_VIEW_Y];

    /* --- the flyPad's setting */
    CHECK(screen_rate.period == 0.0);
    flypad_save("CONFIG_A380X_DISPLAY_RATE", "30"); screen_rate_update(); CHECK(fabs(screen_rate.period - 1.0 / 30) < 1e-12);
    flypad_save("CONFIG_A380X_DISPLAY_RATE", "15"); screen_rate_update(); CHECK(fabs(screen_rate.period - 1.0 / 15) < 1e-12);
    static const char *const other[] = {"MAX", "0", "-3", "1", "500", "%22x%22"};
    for (i = 0; i < ARRAY_LEN(other); ++i) { flypad_save("CONFIG_A380X_DISPLAY_RATE", other[i]); screen_rate_update(); CHECK(screen_rate.period == 0.0); }
    /* --- the frame rate test borrows it, for one frame */
    flypad_save("CONFIG_A380X_DISPLAY_RATE", "30"); screen_rate_update();
    screen_rate_trial(20); screen_rate_update(); CHECK(fabs(screen_rate.period - 1.0 / 20) < 1e-12);
    screen_rate_trial(0); screen_rate_update(); CHECK(screen_rate.period == 0.0);
    screen_rate_update(); CHECK(fabs(screen_rate.period - 1.0 / 30) < 1e-12);
    /* --- the chosen number of pictures at every frame rate, and one for each frame when the simulator is slower */
    static const double fps[] = {14, 20, 25, 29, 30, 31, 35, 45, 59, 60, 61, 90, 144};
    static const int rates[] = {30, 20, 15};
    double gap, n;
    for (int r = 0; r < ARRAY_LEN(rates); ++r) {
        char text[8];
        snprintf(text, sizeof(text), "%d", rates[r]);
        flypad_save("CONFIG_A380X_DISPLAY_RATE", text); screen_rate_update();
        for (i = 0; i < ARRAY_LEN(fps); ++i) for (int shaky = 0; shaky < 3; ++shaky) {
            n = pictures(fps[i], shaky, &gap);
            if (fabs(n - fmin(fps[i], rates[r])) > .02 * rates[r]) printf("%d at %.0f fps: %.1f pictures a second\n", rates[r], fps[i], n);
            CHECK(fabs(n - fmin(fps[i], rates[r])) <= .02 * rates[r]);
            CHECK(gap < fmax(1.0, fps[i] / rates[r]) + 1.3);        /* in the frame nearest to the beat, never a period left out */
        }
    }
    flypad_save("CONFIG_A380X_DISPLAY_RATE", "30"); screen_rate_update();
    (void)pictures(60, 2, &gap); CHECK(gap < 2.3);                  /* a screen at 60 Hz: every second frame, always */
    flypad_save("CONFIG_A380X_DISPLAY_RATE", "MAX"); screen_rate_update();
    CHECK(fabs(pictures(20, 1, &gap) - 20) < .1 && fabs(pictures(60, 1, &gap) - 60) < .1 && gap < 1.2);
    CHECK(fabs(pictures(144, 0, &gap) - 72) < .1);                  /* full rate as ever: at most 75 */
    /* a second of nothing (a loading simulator): the beat starts again, no burst */
    flypad_save("CONFIG_A380X_DISPLAY_RATE", "15"); screen_rate_update();
    CHECK(screen_due(90000.0, 89999.0, 1.0 / 75) && !screen_due(90000.02, 90000.0, 1.0 / 75) && !screen_due(90000.04, 90000.0, 1.0 / 75) && screen_due(90000.06, 90000.0, 1.0 / 75));

    isis_adapter_disable(); rmpa_shutdown(); isis_adapter_shutdown();
    if (g_fail) return 1;
    printf("screens: %d checks passed\n", g_checks);
    return 0;
}
