/* SPDX-License-Identifier: GPL-3.0-or-later
 * The taxi camera on the PFDs (TAXI pushbutton) and on the SD's VIDEO page. X-Plane's camera instrument, EFIS_camera in
 * the ACF's 3-D panel, is the camera; a380x_etacs.h decides where it looks and when its picture is copied. While no
 * display shows it the instrument is hidden and costs nothing; shown, X-Plane draws a second, small view of the world.
 * A PFD keeps its attitude unless there is a live picture, or a short wait for one on the ground: a missing instrument
 * or dataref, a dark panel, an external view, the pilot's switch and the 60 kt rule all leave the normal PFD.
 * Unity-build include of a380x_avionics.c after a380x_mfd_render.inc and before the display adapters that call it. */
#include "a380x_etacs.h"

#ifndef GL_PIXEL_PACK_BUFFER
#define GL_PIXEL_PACK_BUFFER 0x88EB
#endif

enum { ETR_X, ETR_Y, ETR_Z, ETR_PITCH, ETR_HEADING, ETR_ROLL, ETR_FOV, ETR_POSE,
       ETR_PASS = ETR_POSE, ETR_MV, ETR_PR, ETR_VP, ETR_NEEDED, ETR_POWER = ETR_NEEDED, ETR_LIGHT, ETR_STEER, ETR_COUNT };
static const char *const etacs_names[ETR_COUNT] = {
    "sim/cockpit2/camera/camera_offset_X", "sim/cockpit2/camera/camera_offset_Y", "sim/cockpit2/camera/camera_offset_Z",
    "sim/cockpit2/camera/camera_offset_pitch", "sim/cockpit2/camera/camera_offset_heading", "sim/cockpit2/camera/camera_offset_roll",
    "sim/cockpit2/camera/camera_field_of_view",
    "sim/graphics/view/panel_render_type", "sim/graphics/view/modelview_matrix", "sim/graphics/view/projection_matrix", "sim/graphics/view/viewport",
    "sim/cockpit2/switches/camera_power_on", "sim/graphics/misc/outside_light_level_r", "sim/flightmodel2/gear/tire_steer_actual_deg"};
/* The panel draws its instrument while camera_shown is 1: without this plugin, or with it disabled, X-Plane reads 0 and
 * draws no second view. The four in the middle are for the one test in the simulator. */
enum { ETO_SHOWN, ETO_HOLD, ETO_PASS, ETO_OVERLAY, ETO_FOV, ETO_STATE, ETO_COUNT };
static const char *const etacs_out_names[ETO_COUNT] = {
    "a380x/xp12/etacs/camera_shown", "a380x/xp12/etacs/hold_frames", "a380x/xp12/etacs/pass", "a380x/xp12/etacs/overlay",
    "a380x/xp12/etacs/fov", "a380x/xp12/etacs/state"};
enum { ETACS_SD = 2, ETACS_DISPLAYS };        /* displays: PFD 1, PFD 2, SD */
/* X-Plane's picture has the world, but not our own aircraft: it comes from these files of the plugin's folder etacs/, the
 * things in front last. first, last: what the first and the last picture of a file show. */
enum { ETACS_WINGS, ETACS_FUSELAGE, ETACS_NOSE_GEAR, ETACS_LAYERS };
static const struct { const char *file; int view; float first, last; } etacs_layer[ETACS_LAYERS] = {
    {"wings.a3ov", ETACS_FIN, 0, 1},          /* flaps, as a380x/xp12/flaps/flap_anim_ratio moves the wings outside */
    {"fuselage.a3ov", ETACS_FIN, 0, 1},
    {"nose_gear.a3ov", ETACS_BELLY, -70, 70}};      /* the nose wheels, degrees to the right */

static struct {
    A380XEtacs core;
    XPLMDataRef ref[ETR_COUNT], out[ETO_COUNT];
    int installed;                            /* the instrument and its datarefs are there; -1: not looked yet */
    int enabled, settings_read;               /* the pilot's switch on the flyPad */
    unsigned settings;
    int hold, pass, over;                     /* a380x/xp12/etacs/hold_frames, pass, overlay, fov */
    float fov;
    int drawn;                                /* passes of the 3-D panel since the last frame, as bits: 1 day, 2 lit */
    int live_pass, looked, area[2];           /* the pass with the picture (0 none), passes looked at, size of the picture */
    float look_in, shown_for;
    A380XEtacsLook look[3];
    int reported;                             /* log lines of this aircraft: 1 the first picture, 2 none */
    int wanted[ETACS_DISPLAYS], gs[ETACS_DISPLAYS], on_ground;
    int shown[ETACS_DISPLAYS][5];
    int picture[ETACS_VIEWS], size[ETACS_VIEWS][2], flip[ETACS_VIEWS];
    int overlay[ETACS_LAYERS], overlays_read; /* textures of our own aircraft */
    A380XEtacsOverlay part[ETACS_LAYERS];
    MfdDrawList list;
} etacs;

static int etacs_state(void) { return a380x_etacs_state(&etacs.core, etacs.installed && etacs.enabled); }

static float etacs_get(void *which)
{
    switch ((int)(intptr_t)which) {
    case ETO_SHOWN: return plugin_enabled && etacs.core.visible;
    case ETO_HOLD: return (float)etacs.hold;
    case ETO_PASS: return (float)etacs.pass;
    case ETO_OVERLAY: return (float)etacs.over;
    case ETO_FOV: return etacs.fov;
    default: return (float)etacs_state();
    }
}
static void etacs_set(void *which, float value)
{
    int whole = isfinite(value) ? (int)lroundf(fmaxf(-1.0f, fminf(value, 1000.0f))) : -1;
    switch ((int)(intptr_t)which) {
    case ETO_HOLD: if (whole >= 1 && whole <= 6) etacs.hold = whole; break;
    case ETO_PASS: if (whole >= 0 && whole <= 2) etacs.pass = whole; break;
    case ETO_OVERLAY: if (whole >= 0) etacs.over = whole != 0; break;
    case ETO_FOV: if (whole >= 20 && whole <= 150) etacs.fov = value; break;
    default: break;
    }
}
static int etacs_get_int(void *which) { return (int)lroundf(etacs_get(which)); }
static void etacs_set_int(void *which, int value) { etacs_set(which, (float)value); }

/* XPluginStart: before the aircraft's panel looks for camera_shown. */
static void etacs_init(void)
{
    int i;
    memset(&etacs, 0, sizeof(etacs));
    etacs.installed = -1; etacs.enabled = 1;
    etacs.hold = 3; etacs.over = 1; etacs.fov = (float)ETACS_FOV;
    for (i = 0; i < ETR_COUNT; ++i) etacs.ref[i] = XPLMFindDataRef(etacs_names[i]);
    for (i = 0; i < ETO_COUNT; ++i) {
        int writable = i >= ETO_HOLD && i <= ETO_FOV;
        etacs.out[i] = XPLMRegisterDataAccessor(etacs_out_names[i], xplmType_Int | xplmType_Float, writable,
            etacs_get_int, writable ? etacs_set_int : NULL, etacs_get, writable ? etacs_set : NULL,
            NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, (void *)(intptr_t)i, (void *)(intptr_t)i);
    }
}

/* X-Plane's paths are UTF-8, the C library of Windows wants the system's code page. */
static FILE *etacs_open(const char *path)
{
#if IBM
    wchar_t wide[1200];
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, ARRAY_LEN(wide)) > 0) return _wfopen(wide, L"rb");
#endif
    return fopen(path, "rb");
}

/* Once per aircraft, when a pilot asks for the cameras: can they work here? A reason goes to the log. A file that cannot
 * be read is no reason: the pictures will tell. */
static int etacs_find(void)
{
    char name[256] = "", path[1024] = "", line[240];
    FILE *f;
    int i, there = 1;
    for (i = 0; i < ETR_NEEDED; ++i)
        if (!etacs.ref[i] || (i < ETR_POSE && !XPLMCanWriteDataRef(etacs.ref[i]))) {
            snprintf(line, sizeof(line), "A380X ETACS: X-Plane does not offer %s; the taxi cameras are not available\n", etacs_names[i]);
            XPLMDebugString(line);
            return 0;
        }
    XPLMGetNthAircraftModel(0, name, path);
    f = path[0] ? etacs_open(path) : NULL;
    if (f) { there = a380x_etacs_in_acf(f); fclose(f); }
    if (!there) XPLMDebugString("A380X ETACS: this aircraft file has no camera instrument; the taxi cameras are not available. Please update the aircraft\n");
    return there;
}

static float etacs_light(void)                /* the daylight outside, 0..1 */
{
    float light = etacs.ref[ETR_LIGHT] ? XPLMGetDataf(etacs.ref[ETR_LIGHT]) : 1.0f;
    return isfinite(light) ? fmaxf(0.0f, fminf(1.0f, light)) : 1.0f;
}

/* The frame after a look at the panel. By day an area that is dark and even is no picture: no power for the instrument,
 * or another X-Plane. By night it may well be one, once the cameras have shown that they work. */
static void etacs_judge(void)
{
    int pass = a380x_etacs_pass(etacs.live_pass, etacs.look[1], etacs.look[2]);
    if (pass || etacs_light() > 0.25f) etacs.live_pass = pass;
    etacs.look_in = pass ? 5.0f : 1.0f;       /* reading pixels back makes the graphics card wait: seldom */
    etacs.looked = 0;
}

/* One line each: the first picture of an aircraft (which pass, for the settings above), or why there is none. */
static void etacs_report(void)
{
    char line[320];
    int state = etacs_state();
    if (state == ETACS_PICTURE && !(etacs.reported & 1)) {
        etacs.reported |= 1;
        snprintf(line, sizeof(line), "A380X ETACS: pictures after %.1f s (panel pass %d, %d x %d pixels, own aircraft %s)\n", etacs.shown_for,
                 etacs.pass ? etacs.pass : etacs.live_pass, etacs.area[0], etacs.area[1],
                 etacs.overlay[ETACS_WINGS] && etacs.overlay[ETACS_FUSELAGE] && etacs.overlay[ETACS_NOSE_GEAR] ? "drawn" : "not found");
        XPLMDebugString(line);
    } else if (state == ETACS_FAILED && etacs.core.waited > 20.0 && !(etacs.reported & 2)) {
        etacs.reported |= 2;
        snprintf(line, sizeof(line), "A380X ETACS: no picture for 20 s, the PFDs stay normal (area %d x %d, day pass %.0f / %.0f, lit pass %.0f / %.0f, "
                 "daylight %.2f)\n", etacs.area[0], etacs.area[1], etacs.look[1].mean, etacs.look[1].var, etacs.look[2].mean, etacs.look[2].var, etacs_light());
        XPLMDebugString(line);
    }
}

/* Every frame from flight_loop, after the displays and the EFIS panels. video: the SD shows its VIDEO page. */
static void etacs_update(float dt, int video)
{
    unsigned settings = a380x_efb_settings_revision();
    int s, i, any = video;
    if (!etacs.settings_read || settings != etacs.settings) {
        etacs.enabled = strcmp(a380x_efb_setting("CONFIG_TAXI_CAMERA", "1"), "0") != 0;
        etacs.settings = settings; etacs.settings_read = 1;
    }
    etacs.on_ground = XPLMGetDatai(refs.on_ground) != 0;
    for (s = 0; s < 2; ++s) {
        efis[s].taxi_requested = a380x_etacs_pfd_selected(efis[s].taxi_requested, etacs.on_ground, ground_speed_knots);
        etacs.wanted[s] = efis[s].taxi_requested && refs.side[s].display_valid && du_channels[s * DU_CHANNELS_PER_SIDE + DU_PFD].level > 0.0f;
        etacs.gs[s] = refs.side[s].navigation_valid && isfinite(ground_speed_knots) ? (int)lroundf(ground_speed_knots) : -1;
        any |= etacs.wanted[s];
    }
    etacs.wanted[ETACS_SD] = video;
    etacs.gs[ETACS_SD] = etacs.gs[0] >= 0 ? etacs.gs[0] : etacs.gs[1];
    if (any && etacs.installed < 0) etacs.installed = etacs_find();
    if (etacs.looked) etacs_judge();
    if (!etacs.core.visible) etacs.shown_for = etacs.look_in = 0.0f;         /* a start looks at the pixels at once */
    a380x_etacs_frame(&etacs.core, any && etacs.installed > 0 && etacs.enabled, etacs.drawn, dt);
    etacs.drawn = 0;
    if (!etacs.core.visible) return;
    {
        const A380XEtacsPose *p = &etacs_pose[etacs.core.view];
        const float pose[ETR_POSE] = {(float)p->x, (float)p->y, (float)p->z, (float)p->pitch, 0.0f, 0.0f, etacs.fov};
        for (i = 0; i < ETR_POSE; ++i) XPLMSetDataf(etacs.ref[i], pose[i]);
        if (etacs.ref[ETR_POWER]) XPLMSetDatai(etacs.ref[ETR_POWER], 1);
    }
    etacs.look_in -= dt; etacs.shown_for += dt;
    etacs_report();
}

static void etacs_texture(int *id, int w, int h, const unsigned char *pixels)
{
    if (!*id) XPLMGenerateTextureNumbers(id, 1);
    XPLMBindTexture2d(*id, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

/* Once, with the first picture (a GL context is current there). A missing file only leaves that part of us out. */
static void etacs_read_overlays(void)
{
    char root[1024] = "", path[1100];
    int i;
    etacs.overlays_read = 1;
    XPLMGetPluginInfo(XPLMGetMyID(), NULL, root, NULL, NULL);
    for (i = 0; i < 2; ++i) {                 /* .../A380XAvionics/<platform>/A380XAvionics.xpl -> .../A380XAvionics */
        char *cut = strrchr(root, '/');
        if (!cut) cut = strrchr(root, '\\');
        if (!cut) return;
        *cut = 0;
    }
    for (i = 0; i < ETACS_LAYERS; ++i) {
        A380XEtacsOverlay *o = &etacs.part[i];
        FILE *f;
        unsigned char *pixels;
        snprintf(path, sizeof(path), "%s/etacs/%s", root, etacs_layer[i].file);
        f = etacs_open(path);
        pixels = f ? a380x_etacs_overlay_read(f, o) : NULL;
        if (f) fclose(f);
        if (pixels) etacs_texture(&etacs.overlay[i], o->w, o->h * o->count, pixels);
        free(pixels);
    }
}

/* A few rows of the picture in this pass, back from the graphics card: is anything drawn there? */
static void etacs_look_at(int pass, const int area[4])
{
    static unsigned char pixels[3 * 4 * ETACS_PX];
    int i, n = area[2] < ETACS_PX ? area[2] : ETACS_PX;
    if (!gb.ready) gb.ready = gb_probe() ? 1 : -1;
    if (gb.ready > 0) gb_bind_buffer(GL_PIXEL_PACK_BUFFER, 0);     /* one that somebody left bound would take the pixels */
    memset(pixels, 0, sizeof(pixels));
    for (i = 0; i < 3; ++i)
        glReadPixels(area[0], area[1] + area[3] * (2 * i + 1) / 6, n, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels + 4 * n * i);
    if (!etacs.looked) memset(etacs.look, 0, sizeof(etacs.look));
    etacs.look[pass] = a380x_etacs_look(pixels, n, 3);
    etacs.looked |= pass;
}

/* First thing in draw_panel(): xplm_Phase_Gauges, after X-Plane's instruments and before our own panel drawing. */
static void etacs_capture(void)
{
    int view = etacs.core.view, rows = etacs_pose[view].rows, cut = (ETACS_PX - rows) / 2, pass, flip, viewport[4], area[4];
    float mv[16], pr[16];
    if (!etacs.core.visible) return;
    pass = XPLMGetDatai(etacs.ref[ETR_PASS]);
    if (pass != 1 && pass != 2) return;                            /* a 2-D panel */
    etacs.drawn |= pass;
    if (!a380x_etacs_ready(&etacs.core, etacs.hold)) return;
    if (XPLMGetDatavf(etacs.ref[ETR_MV], mv, 0, 16) != 16 || XPLMGetDatavf(etacs.ref[ETR_PR], pr, 0, 16) != 16 ||
        XPLMGetDatavi(etacs.ref[ETR_VP], viewport, 0, 4) != 4 ||
        !a380x_etacs_window(mv, pr, viewport, ETACS_LEFT, ETACS_BOTTOM + cut, ETACS_LEFT + ETACS_PX, ETACS_BOTTOM + cut + rows, area, &flip)) return;
    etacs.area[0] = area[2]; etacs.area[1] = area[3];
    if (etacs.look_in <= 0.0f) { etacs_look_at(pass, area); return; }
    if (etacs.looked || pass != (etacs.pass ? etacs.pass : etacs.live_pass)) return;
    if (!etacs.overlays_read) etacs_read_overlays();
    if (etacs.size[view][0] != area[2] || etacs.size[view][1] != area[3]) {
        etacs_texture(&etacs.picture[view], area[2], area[3], NULL);
        etacs.size[view][0] = area[2]; etacs.size[view][1] = area[3];
    }
    XPLMBindTexture2d(etacs.picture[view], 0);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, area[0], area[1], area[2], area[3]);
    etacs.flip[view] = flip;
    a380x_etacs_taken(&etacs.core);
}

/* ---- Drawing, in the 768 x 1024 units of a display (the lists: y down) ----------------------------------------------- */

static void etacs_flush(void)
{
    mfd_gl_draw(&etacs.list, 0, 0, 1, 0);
    mfd_draw_reset(&etacs.list);
}
static void etacs_text(float size, MfdColor c, MfdAnchor anchor, float x, float y, const char *text)
{
    mfd_draw_text(&etacs.list, MFD_FONT_ECAM, size, c, anchor, x, y, text);
}

/* A texture over a rectangle, x and y of its upper left corner; v0, v1: the texture at its upper and lower edge. The
 * camera's picture is opaque, whatever alpha the panel has; our own aircraft lies over it, its colours multiplied by
 * alpha, as bright as the day. */
static void etacs_quad(int texture, float x, float y, float w, float h, float v0, float v1, int over, float light)
{
    XPLMSetGraphicsState(0, 1, 0, 0, over, 0, 0);
    if (over) glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    XPLMBindTexture2d(texture, 0);
    glColor4f(light, light, light, 1.0f);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, v1); glVertex2f(x, 1024.0f - y - h);
    glTexCoord2f(1.0f, v1); glVertex2f(x + w, 1024.0f - y - h);
    glTexCoord2f(1.0f, v0); glVertex2f(x + w, 1024.0f - y);
    glTexCoord2f(0.0f, v0); glVertex2f(x, 1024.0f - y);
    glEnd();
    if (over) glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

/* Our own aircraft over both panes: the flaps where they are, the nose wheels as they are turned on the ground. */
static void etacs_own_aircraft(const A380XEtacsPane pane[ETACS_VIEWS])
{
    float value[ETACS_LAYERS] = {(float)flp_value(FLP_R_FLAP_ANIM), 0.0f, 0.0f}, light = fmaxf(0.03f, etacs_light());
    int i;
    if (etacs.on_ground && etacs.ref[ETR_STEER]) XPLMGetDatavf(etacs.ref[ETR_STEER], &value[ETACS_NOSE_GEAR], 0, 1);
    for (i = 0; i < ETACS_LAYERS; ++i) {
        const A380XEtacsOverlay *o = &etacs.part[i];
        const A380XEtacsPane *p = &pane[etacs_layer[i].view];
        float flat = (float)(p->height / etacs_pfd_pane[etacs_layer[i].view].height), rows = (float)(o->h * o->count), k;
        if (!etacs.overlay[i] || (i == ETACS_NOSE_GEAR && !(gear_values[0] >= 0.99f))) continue;      /* it is up */
        k = (float)(o->h * a380x_etacs_nearest(value[i], etacs_layer[i].first, etacs_layer[i].last, o->count));
        /* From the middle of its first row to the middle of its last one: the filter would mix in the next picture. */
        etacs_quad(etacs.overlay[i], (float)o->x, (float)p->top + (float)o->y * flat, (float)o->w, (float)o->h * flat,
                   (k + 0.5f) / rows, (k + (float)o->h - 0.5f) / rows, 1, light);
    }
}

static int etacs_point(int view, const A380XEtacsPane *pane, double x, double z, MfdPoint *out)
{
    const double p[3] = {x, etacs_ground_y, z};
    double across, down;
    if (!a380x_etacs_project(view, p, &across, &down)) return 0;
    out->x = (float)across; out->y = (float)(pane->top + down * pane->height);
    return 1;
}
static void etacs_marks(const A380XEtacsPane pane[ETACS_VIEWS])
{
    int s, i;
    MfdPoint p[3];
    for (s = -1; s <= 1; s += 2) {
        if (etacs_point(ETACS_BELLY, &pane[ETACS_BELLY], s * etacs_square[0], etacs_square[1], p)) {
            mfd_draw_fill_rect(&etacs.list, mfd_rect(p->x - 9.5f, p->y - 9.5f, 19, 19), MFD_COL_BLACK);
            mfd_draw_fill_rect(&etacs.list, mfd_rect(p->x - 7, p->y - 7, 14, 14), MFD_COL_MAGENTA);
        }
        for (i = 0; i < 3 && etacs_point(ETACS_FIN, &pane[ETACS_FIN], s * etacs_bracket[i][0], etacs_bracket[i][1], &p[i]); ++i) {}
        if (i < 3) continue;
        mfd_draw_polyline(&etacs.list, p, 3, 3.5f, 0, MFD_COL_MAGENTA);
        mfd_draw_disc(&etacs.list, p[1].x, p[1].y, 1.75f, MFD_COL_MAGENTA);      /* the polyline has no joint */
    }
}

/* The two panes with the marks and the ground speed, or a black area with the reason. */
static void etacs_panes(int display, const A380XEtacsPane pane[ETACS_VIEWS], float gs_top)
{
    int v, state = etacs_state(), gs = etacs.gs[display];
    float top = (float)pane[0].top, end = (float)(pane[1].top + pane[1].height);
    char text[16];
    mfd_draw_fill_rect(&etacs.list, mfd_rect(0, top, 768, end - top), state == ETACS_PICTURE ? MFD_COL_DARKER_GREY : MFD_COL_BLACK);
    if (state == ETACS_PICTURE) {
        etacs_flush();
        for (v = 0; v < ETACS_VIEWS; ++v)
            etacs_quad(etacs.picture[v], 0, (float)pane[v].top, 768, (float)pane[v].height, etacs.flip[v] ? 0.0f : 1.0f, etacs.flip[v] ? 1.0f : 0.0f, 0, 1.0f);
        if (etacs.over) etacs_own_aircraft(pane);
        if (etacs.on_ground) etacs_marks(pane);                    /* they lie on the ground under the wheels */
    } else etacs_text(32, MFD_COL_WHITE, MFD_ANCHOR_CENTER, 384, (top + end) / 2, etacs.core.dry > 2.0 ? "COCKPIT VIEW ONLY" : "PLEASE WAIT");
    mfd_draw_fill_rect(&etacs.list, mfd_rect(0, gs_top, 113, 43), MFD_COL_BLACK);
    etacs_text(32, MFD_COL_WHITE, MFD_ANCHOR_LEFT, 6, gs_top + 34, "GS");
    if (gs >= 0) snprintf(text, sizeof(text), "%d", gs < 999 ? gs : 999);
    else snprintf(text, sizeof(text), "XX");
    etacs_text(32, gs >= 0 ? MFD_COL_GREEN : MFD_COL_AMBER, MFD_ANCHOR_RIGHT, 107, gs_top + 34, text);
}

static void etacs_begin(float x, float y, float w, float h)
{
    mfd_draw_reset(&etacs.list);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);              /* the screen stays opaque */
    glPushMatrix();
    glTranslatef(x, y, 0.0f);
    glScalef(w / 768.0f, h / 1024.0f, 1.0f);
}
static void etacs_end(void)
{
    etacs_flush();
    glPopMatrix();
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

/* Last on a PFD, over its upper part. The attitude is covered by a live picture or a short wait only (a380x_etacs_state). */
static void etacs_draw_pfd(int side, float x, float y, float w, float h)
{
    int state = etacs_state();
    if (!etacs.wanted[side] || (state != ETACS_PICTURE && state != ETACS_WAIT && state != ETACS_FAILED)) return;
    etacs_begin(x, y, w, h);
    if (state == ETACS_FAILED) etacs_text(20, MFD_COL_AMBER, MFD_ANCHOR_LEFT, 338, 798, "ETACS NOT AVAILABLE");
    else etacs_panes(side, etacs_pfd_pane, 0);
    etacs_end();
}

/* Last on the SD's VIDEO page: everything above the permanent data. The real page has three cameras; CKPT and CABIN are
 * not simulated. */
static void etacs_draw_sd(void)
{
    static const char *const tabs[3] = {"CKPT", "TAXI", "CABIN"};
    int i;
    etacs_begin(0, 0, 768, 1024);
    mfd_draw_fill_rect(&etacs.list, mfd_rect(0, 0, 768, 664), MFD_COL_BLACK);
    etacs_text(32, MFD_COL_WHITE, MFD_ANCHOR_LEFT, 6, 29, "VIDEO");
    mfd_draw_line(&etacs.list, 6, 35, 6 + mfd_text_width("VIDEO", 32), 35, 2, MFD_COL_WHITE);
    if (etacs_state() == ETACS_FAILED) etacs_text(26, MFD_COL_AMBER, MFD_ANCHOR_CENTER, 384, 343, "NOT AVAIL");
    else {
        for (i = 0; i < 3; ++i) {
            if (i == 1) mfd_draw_fill_rect(&etacs.list, mfd_rect(266, 55, 236, 37), MFD_COL_SURV_STATUS_BG);
            etacs_text(26, i == 1 ? MFD_COL_GREEN : MFD_COL_DARK_GREY, MFD_ANCHOR_CENTER, 128.0f + 256.0f * (float)i, 83, tabs[i]);
        }
        etacs_panes(ETACS_SD, etacs_sd_pane, 98);
    }
    etacs_end();
}

/* Has a display something else to show than at its last redraw? They are drawn on demand. */
static int etacs_changed(int display)
{
    const int now[5] = {etacs.wanted[display], etacs_state() | (etacs.core.dry > 2.0) << 4, (int)etacs.core.pictures, etacs.gs[display],
                        etacs.over | etacs.on_ground << 1};
    if (!now[0] && !etacs.shown[display][0]) return 0;
    if (!memcmp(etacs.shown[display], now, sizeof(now))) return 0;
    memcpy(etacs.shown[display], now, sizeof(now));
    return 1;
}

/* Another aircraft file, or the plugin was off (XPluginEnable): no picture from before counts, and the question whether the
 * cameras can work is asked again. */
static void etacs_plane_loaded(void)
{
    memset(&etacs.core, 0, sizeof(etacs.core));
    etacs.installed = -1;
    etacs.live_pass = etacs.looked = etacs.reported = 0;
}

/* XPluginStop, X-Plane's GL context is current. */
static void etacs_shutdown(void)
{
    int i;
    for (i = 0; i < ETO_COUNT; ++i) if (etacs.out[i]) XPLMUnregisterDataAccessor(etacs.out[i]);
    for (i = 0; i < ETACS_VIEWS + ETACS_LAYERS; ++i) {
        const GLuint texture = (GLuint)(i < ETACS_VIEWS ? etacs.picture[i] : etacs.overlay[i - ETACS_VIEWS]);
        if (texture) glDeleteTextures(1, &texture);
    }
    memset(&etacs, 0, sizeof(etacs));
}

/* What the PFD devices and the SD call (a380x_xpkit_pfd.inc, a380x_native_displays.inc, a380x_sd_adapter.inc). */
#define PFD_CAMERA_OVERLAY(side) etacs_draw_pfd(side, 0, 0, 768, 1024)
#define PFD_CAMERA_CHANGED(side) etacs_changed(side)
#define SDA_CAMERA_OVERLAY() etacs_draw_sd()
#define SDA_CAMERA_CHANGED() etacs_changed(ETACS_SD)
