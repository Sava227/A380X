/* SPDX-License-Identifier: GPL-3.0-or-later
 * The drawing code of the main panel (EWD, FCU, EFIS control panels, clock) in random states on a real off-screen OpenGL
 * context: drawn directly and in one batch (native/avionics/a380x_gl_batch.h), compared pixel by pixel, and the time of a pass
 * both ways. To be run after a change of that code. macOS only; X-Plane is not needed.
 *
 *   clang -std=c11 -O2 -Wall -Wextra -Wno-unused-function -I native/avionics tools/panel_batch_pixels.c -framework OpenGL -lm \
 *         -o panel_batch_pixels
 *   ./panel_batch_pixels [number of states, 150]
 *
 * Exit code: 0 every picture is the same, 1 some are not, 2 no OpenGL here.
 */
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define IBM 0
#define APL 1

/* What X-Plane's calls do to OpenGL */
static void XPLMSetGraphicsState(int fog, int units, int lighting, int alpha_test, int blend, int depth_test, int depth_write)
{
    int u;
    (void)fog; (void)lighting; (void)alpha_test;
    for (u = 1; u >= 0; --u) {
        glActiveTexture(GL_TEXTURE0 + (GLenum)u);
        if (u < units) glEnable(GL_TEXTURE_2D); else glDisable(GL_TEXTURE_2D);
    }
    if (blend) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); } else glDisable(GL_BLEND);
    if (depth_test) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    glDepthMask(depth_write ? GL_TRUE : GL_FALSE);
}
static void XPLMBindTexture2d(int texture, int unit) { glActiveTexture(GL_TEXTURE0 + (GLenum)unit); glBindTexture(GL_TEXTURE_2D, (GLuint)texture); }
static void XPLMGenerateTextureNumbers(int *out, int n)
{
    GLuint name;
    while (n-- > 0) { glGenTextures(1, &name); *out++ = (int)name; }
}
#include "a380x_gl_batch.h"

/* What a380x_avionics.c has before the drawing code */
typedef struct { float r, g, b; } Color;
static const Color BLACK = {.004f, .008f, .012f};
#include "a380x_guidance.h"
#include "a380x_efis.h"
static A380XGuidanceState guidance;
static A380XGuidanceInputs guidance_inputs;
static EfisSide efis[2];
static struct {
    int powered, mode, set_field, date_held, chr_display, et_display, et_selector;
    int hour, minute, second, day, month, year, chr_seconds, et_seconds;
    float flash_time;
} clock_state;
static void rectangle(float l, float b, float r, float t, Color c)
{
    glColor3f(c.r, c.g, c.b);
    glBegin(GL_QUADS); glVertex2f(l, b); glVertex2f(r, b); glVertex2f(r, t); glVertex2f(l, t); glEnd();
}
static void line(float x1, float y1, float x2, float y2, Color c)
{
    glColor3f(c.r, c.g, c.b);
    glBegin(GL_LINES); glVertex2f(x1, y1); glVertex2f(x2, y2); glEnd();
}
static void ewd_font_draw(float x, float y, const char *text, float size, Color c, float tracking, int align);
#include "a380x_ewd_font.inc"
#include "a380x_ewd_render.inc"
#include "a380x_fcu_render.inc"
#include "a380x_fcu_font.inc"
#include "a380x_efis_render.inc"
#include "a380x_clock_render.inc"

#define PANEL 2048
static unsigned char picture[2][PANEL * PANEL * 4];

static int one_in(int n) { return rand() % n == 0; }
static float any(float low, float high) { return low + (high - low) * (float)rand() / (float)RAND_MAX; }
static const char *any_text(void)
{
    static const char *const text[] = {"", "\x1b<3mSEAT BELTS", "\x1b<2m\x1b)mENG 2 FIRE", "\x1b<4mFUEL FEED TK 1 MAIN PMP 1+2 FAULT", "\x1b<5m-LAND ASAP",
        "\x1b<3m\x1b'mAPU AVAIL", "\x1b<6m .IF NECESSARY: ............. DO", "\x1b<7mSPEED BRKS ONLY FOR SPD CTL", "ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789 +-/.:()"};
    return text[rand() % (int)(sizeof(text) / sizeof(*text))];
}
static void any_state(EwdData *e)
{
    int i;
    memset(e, 0, sizeof(*e));
    e->powered = !one_in(12); ewd_brightness = one_in(6) ? 0.0f : any(0, 1);
    e->thrust_limit_valid = !one_in(6); e->thrust_limit = any(0, 110); snprintf(e->thrust_mode, sizeof(e->thrust_mode), "CLB"); snprintf(e->bleed, sizeof(e->bleed), "PACKS");
    e->athr_valid = one_in(2); e->athr_engaged = one_in(2); e->attention_valid = one_in(2);
    e->flex_valid = one_in(3); e->flex_temp = any(20, 70); e->idle = one_in(4); e->a_floor = one_in(5); e->thr_lk = one_in(5);
    for (i = 0; i < 4; ++i) {
        EwdEngine *q = &e->engine[i];
        q->n1 = any(-1, 115); q->egt = any(-20, 1100); q->thrust = any(-10, 110); q->commanded_thrust = any(0, 110); q->throttle = any(0, 110);
        q->idle_n1 = any(15, 30); q->commanded_n1 = any(0, 110); q->throttle_n1 = any(0, 110); q->n1_limit = any(90, 110); q->egt_limit = any(700, 1000);
        q->n1_valid = !one_in(5); q->egt_valid = !one_in(5); q->thrust_valid = !one_in(5); q->commanded_valid = !one_in(4); q->throttle_valid = !one_in(4);
        q->idle_n1_valid = one_in(2); q->commanded_n1_valid = one_in(2); q->throttle_n1_valid = one_in(2); q->n1_limit_valid = one_in(2); q->egt_limit_valid = one_in(2);
        q->active = !one_in(5); q->active_valid = !one_in(6); q->running = !one_in(4); q->running_valid = !one_in(5); q->n1_degraded = one_in(4);
        q->available_thrust = any(50, 105); q->available_valid = !one_in(5); q->avail = one_in(3); q->avail_valid = one_in(2);
        q->reverse = one_in(4); q->reverse_deployed = one_in(2); q->reverse_valid = one_in(2); q->starting = one_in(4); q->starting_valid = one_in(2);
        q->fire = one_in(5); q->fire_valid = one_in(2); q->anti_ice = one_in(3); q->anti_ice_valid = one_in(2);
        e->attention_normal[i] = one_in(3); e->attention_abnormal[i] = one_in(3);
    }
    e->wd.valid = !one_in(6); e->wd.mode = one_in(2) ? EWD_WD_MEMOS : EWD_WD_PROCEDURES;
    e->wd.memo_left_count = rand() % 11; e->wd.memo_right_count = rand() % 11; e->wd.limit_all_count = rand() % 11; e->wd.limit_appr_ldg_count = rand() % 11;
    for (i = 0; i < 10; ++i) { e->wd.memo_left[i] = any_text(); e->wd.memo_right[i] = any_text(); e->wd.limit_all[i] = any_text(); e->wd.limit_appr_ldg[i] = any_text(); }
    for (i = 0; i < FWS_WD_NUM_LINES; ++i) {
        FwsWdLine *l = &e->wd.line[i];
        snprintf(l->text, sizeof(l->text), "%s", any_text());
        l->style = (unsigned char)(rand() % FWS_STYLE_COUNT); l->special = (signed char)(rand() % 6 - 1); l->procedure_id = one_in(3) ? 0 : 1000u + (unsigned)i;
        l->has_item_index = one_in(2); l->item_index = rand() % 9 - 2; l->active_procedure = one_in(2); l->sensed = one_in(2); l->checked = one_in(2);
        l->first_line = one_in(4); l->last_line = one_in(4); l->abnormal_procedure = one_in(2); l->inactive = one_in(4);
    }
    e->wd.selected_line = one_in(4) ? -1 : rand() % FWS_WD_NUM_LINES; e->wd.overflow_up = one_in(3); e->wd.overflow_down = one_in(3);
    e->wd.sts_area_visible = one_in(2); e->wd.failure_pending = one_in(3); e->wd.sts = one_in(3); e->wd.adv = one_in(3); e->wd.sts_deferred = one_in(3);

    guidance_inputs.powered = !one_in(8); fcu_lcd_level = one_in(6) ? 0.0f : any(0, 1);
    guidance.selected_speed_knots = any(100, 399); guidance.selected_mach = any(.3f, .96f); guidance.selected_heading_deg = any(0, 359);
    guidance.selected_altitude_ft = 100 * (rand() % 430); guidance.selected_vs_fpm = 100 * (rand() % 120 - 60);
    for (i = 0; i < 2; ++i) { efis[i].powered = !one_in(6); efis[i].qnh_hpa = efis[i].baro_preset_hpa = any(950, 1050); efis[i].mode = rand() % 5; }
    clock_state.powered = !one_in(6); clock_state.mode = rand() % 3; clock_state.set_field = rand() % 6; clock_state.date_held = one_in(3);
    clock_state.chr_display = one_in(2); clock_state.et_display = one_in(2); clock_state.et_selector = rand() % 3;
    clock_state.hour = rand() % 24; clock_state.minute = rand() % 60; clock_state.second = rand() % 60; clock_state.day = 1 + rand() % 28; clock_state.month = 1 + rand() % 12;
    clock_state.year = 2026; clock_state.chr_seconds = rand() % 6000; clock_state.et_seconds = rand() % 40000; clock_state.flash_time = any(0, 3);
}
static void draw(const EwdData *e, int batched)   /* as draw_panel() in a380x_avionics.c */
{
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    if (batched) gb_scope_begin();
    draw_ewd(e, 1024.0f, 0.0f);
    draw_fcu(); draw_efis_cp(); draw_clock();
    if (batched) gb_scope_end();
}
static int off_screen(void)
{
    const CGLPixelFormatAttribute want[] = {kCGLPFAAllowOfflineRenderers, kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_Legacy, 0};
    CGLPixelFormatObj format = NULL;
    CGLContextObj context = NULL;
    GLint n = 0;
    GLuint frame, texture;
    if (CGLChoosePixelFormat(want, &format, &n) || !format || CGLCreateContext(format, NULL, &context) || CGLSetCurrentContext(context)) return 0;
    glGenFramebuffersEXT(1, &frame); glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, frame);
    glGenTextures(1, &texture); glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, PANEL, PANEL, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, texture, 0);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, PANEL, 0, PANEL, -1, 1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    return glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) == GL_FRAMEBUFFER_COMPLETE_EXT;
}
static double milliseconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
    const int states = argc > 1 ? atoi(argv[1]) : 150;
    double spent[2] = {0, 0};
    int n, k, wrong = 0;
    if (!off_screen()) { puts("no off-screen OpenGL context"); return 2; }
    srand(7);
    for (n = 0; n < states; ++n) {
        const int size = PANEL >> n % 3;   /* the panel texture at X-Plane's higher and lower texture settings */
        long i, different = 0;
        EwdData e;
        any_state(&e);
        glViewport(0, 0, size, size);
        for (k = 1; k >= 0; --k) {         /* batched first: the first picture of all makes the fonts inside the batch */
            double start;
            glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT); glColor4f(1, 1, 1, 1); glLineWidth(1);
            draw(&e, k); glFinish();
            glReadPixels(0, 0, size, size, GL_RGBA, GL_UNSIGNED_BYTE, picture[k]);
            start = milliseconds();
            draw(&e, k); glFlush();
            spent[k] += milliseconds() - start;
            glFinish();
        }
        for (i = 0; i < (long)size * size * 4; i += 4) different += memcmp(picture[0] + i, picture[1] + i, 4) != 0;
        if (different || glGetError() != GL_NO_ERROR) { ++wrong; printf("state %d at %d x %d: %ld different pixels\n", n, size, size, different); }
    }
    printf("%s: %d of %d states differ; one pass %.2f ms directly, %.2f ms in one batch\n", (const char *)glGetString(GL_RENDERER), wrong, states,
           spent[0] / states, spent[1] / states);
    return wrong != 0;
}
