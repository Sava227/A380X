/* SPDX-License-Identifier: GPL-3.0-or-later
 * FlyByWire A380X sound player core (XPLM-free): parses the sound pack written by tools/fbw_sound_pack.py
 * (plugins/A380XAvionics/sounds/fbw/events.txt), reads PCM16 WAV clips, evaluates the Wwise RTPC curves
 * (volume as "linear gain - 1", pitch in cents) and the distance attenuation, and turns the X-Plane state into
 * event starts / stops / one-shots. The X-Plane side (datarefs, FlyByWire L:vars, commands, XPLMPlayPCMOnBus,
 * the FMOD filters) is a380x_fbw_sound.inc; docs/FBW_SOUNDS.md describes the whole player.
 * Pack version 2 adds FlyByWire L:var sources with a fallback, sums, absolute values, the learned-idle spool
 * mapping (X-Plane N2 -> FlyByWire's N3 scale), the one-frame "chg" condition and the Wwise low-pass /
 * high-pass filter curves (values 0..100, summed per layer, turned into a cutoff by fs_wwise_cutoff_hz).
 * The project's own set (sounds/own, tools/build_own_sounds.py, docs/OWN_SOUNDS.md) has the same format, and four things that
 * FlyByWire's pack does not use: sources that lag behind another one, FILL (an event whose controls X-Plane clicks itself where
 * the A330 list is in the aircraft), controls that start to rise or fall, and controls that arrive at 1 (top) or 0 (bottom).
 */
#ifndef A380X_FBW_SOUND_H
#define A380X_FBW_SOUND_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a380x_engine_acoustics.h"

enum {
    FS_MAX_SRC = 160, FS_MAX_CLIP = 480, FS_MAX_EVENT = 160, FS_MAX_LAYER = 560, FS_MAX_CURVE = 2400,
    FS_MAX_COND = 400, FS_MAX_CTRL = 1800, FS_MAX_PTS = 16, FS_MAX_ATT = 16, FS_MAX_IN = 6
};
enum { FS_SRC_DREF, FS_SRC_DERIV, FS_SRC_MAX, FS_SRC_SETTING, FS_SRC_LVAR, FS_SRC_SUM, FS_SRC_ABS, FS_SRC_SPOOL, FS_SRC_LATCH, FS_SRC_LAG };
enum { FS_EV_WHILE, FS_EV_ENTER, FS_EV_CONTROL };
enum { FS_OP_GE, FS_OP_GT, FS_OP_LE, FS_OP_LT, FS_OP_IN, FS_OP_OUT, FS_OP_DET, FS_OP_CHG };
enum { FS_P_VOL, FS_P_PITCH, FS_P_LPF, FS_P_HPF };
enum { FS_CTRL_PRESS, FS_CTRL_RELEASE, FS_CTRL_CHANGE, FS_CTRL_RISE, FS_CTRL_FALL, FS_CTRL_TOP, FS_CTRL_BOTTOM };

typedef struct {
    char name[24], ref[128];
    int kind, index, a, b, nin, in[FS_MAX_IN];
    double scale, tau, value, prev;   /* prev: last input of a derivative / spool */
    double p[4], learn, hold;         /* spool: target idle, X-Plane full, target full, default X-Plane idle; learned idle. setting: p[0] its middle */
    int primed;
} FsSource;
typedef struct { char file[96]; int channels, rate, loop; } FsClipInfo;
typedef struct { int src, param, n; float x[FS_MAX_PTS], y[FS_MAX_PTS]; unsigned char shape[FS_MAX_PTS]; } FsCurve;
typedef struct {
    int clip, ext, inside, outside, group, att_n, first_curve, ncurves, event, has_filter;
    float vol_db, pitch_cents, att_max, att_x[FS_MAX_ATT], att_y[FS_MAX_ATT];
    float bleed;   /* an outside-only layer heard from inside at this gain (0: not heard inside) */
    int engine, way;   /* engine layers: 0..3 and which way they radiate (a380x_engine_acoustics.h); engine -1: another sound */
    int rev_src, n2_src;   /* reverser layers: the deploy source; start layers: the N2 source; else -1 */
    float tas_fade;    /* inside engine layers: share of the cruise fade FlyByWire's own airspeed curves leave to do, 0..1.3 */
    int growl, wind;   /* the deep howl of a start (the pack's _FF events); the air past the fuselage */
    unsigned char att_shape[FS_MAX_ATT];
} FsLayer;
typedef struct { int src, op, n, primed; float v[6]; double last; } FsCond;   /* last: chg */
typedef struct { int edge, is_cmd, index, event; char name[128]; float pos[3]; double last; int primed, way; } FsCtrl;   /* way: it rises (1) or falls (-1); at the end (1) */
typedef struct {
    char name[40];
    int kind, has_emit, first_layer, nlayers, first_cond, nconds, first_ctrl, nctrl;
    int active, primed, was_true, last_det, fill;
    float emit[3];
} FsEvent;
typedef struct {
    int nsrc, nclip, nevent, nlayer, ncurve, ncond, nctrl;
    int src_int_engine, src_ext_master;   /* the two engine volume settings, -1 none */
    int int_engine_curve;                 /* what the first of them does to a layer: a curve number, -1 none */
    FsSource src[FS_MAX_SRC];
    FsClipInfo clip[FS_MAX_CLIP];
    FsEvent event[FS_MAX_EVENT];
    FsLayer layer[FS_MAX_LAYER];
    FsCurve curve[FS_MAX_CURVE];
    FsCond cond[FS_MAX_COND];
    FsCtrl ctrl[FS_MAX_CTRL];
    char error[160];
} FsPack;
/* What fs_step decided this frame: events to start / stop (while), one-shots to fire (enter). */
typedef struct { int nstart, nstop, nfire; int start[FS_MAX_EVENT], stop[FS_MAX_EVENT], fire[FS_MAX_EVENT]; } FsActions;

/* ---- parsing -------------------------------------------------------------------------------------- */
static int fs_split(char *line, char **tok, int max)
{
    int n = 0;
    char *p = line;
    while (*p && n < max) {
        while (*p == ' ' || *p == '\t' || *p == '\r') ++p;
        if (!*p) break;
        tok[n++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r') ++p;
        if (*p) *p++ = 0;
    }
    return n;
}
static int fs_find_src(const FsPack *p, const char *name)
{
    int i;
    for (i = 0; i < p->nsrc; ++i) if (!strcmp(p->src[i].name, name)) return i;
    return -1;
}
static int fs_fail(FsPack *p, int line, const char *what)
{
    snprintf(p->error, sizeof(p->error), "events.txt line %d: %s", line, what);
    return 0;
}
static int fs_points(char **tok, int n, int at, int max, float *x, float *y, unsigned char *shape, int *count)
{
    int k, c = atoi(tok[at]);
    if (c < 1 || c > max || at + 1 + 3 * c > n) return 0;
    for (k = 0; k < c; ++k) {
        x[k] = (float)atof(tok[at + 1 + 3 * k]);
        y[k] = (float)atof(tok[at + 2 + 3 * k]);
        shape[k] = (unsigned char)atoi(tok[at + 3 + 3 * k]);
    }
    *count = c;
    return 1;
}
/* Parses events.txt (modified in place). 1 on success, else 0 with p->error. */
static int fs_parse(FsPack *p, char *text)
{
    char *line = text, *next, *tok[64];
    int number = 0, n;
    FsEvent *ev = NULL;
    memset(p, 0, sizeof(*p));
    for (; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        ++number;
        n = fs_split(line, tok, 64);
        if (!n || tok[0][0] == '#') continue;
        if (number == 1) {
            if (n < 2 || strcmp(tok[0], "A380X-FBW-SOUND") || atoi(tok[1]) < 1 || atoi(tok[1]) > 2)
                return fs_fail(p, number, "not a version 1 or 2 sound pack");
            continue;
        }
        if (!strcmp(tok[0], "SRC") && n >= 4) {
            FsSource *s;
            if (p->nsrc >= FS_MAX_SRC) return fs_fail(p, number, "too many sources");
            s = &p->src[p->nsrc];
            snprintf(s->name, sizeof(s->name), "%s", tok[1]);
            if (!strcmp(tok[2], "dref") && n >= 6) {
                s->kind = FS_SRC_DREF; snprintf(s->ref, sizeof(s->ref), "%s", tok[3]);
                s->index = atoi(tok[4]); s->scale = atof(tok[5]);
            } else if (!strcmp(tok[2], "deriv") && n >= 5) {
                s->kind = FS_SRC_DERIV; s->a = fs_find_src(p, tok[3]); s->tau = atof(tok[4]);
                if (s->a < 0) return fs_fail(p, number, "unknown source");
            } else if (!strcmp(tok[2], "max") && n >= 5) {
                s->kind = FS_SRC_MAX; s->a = fs_find_src(p, tok[3]); s->b = fs_find_src(p, tok[4]);
                if (s->a < 0 || s->b < 0) return fs_fail(p, number, "unknown source");
            } else if (!strcmp(tok[2], "setting") && n >= 5) {
                s->kind = FS_SRC_SETTING; snprintf(s->ref, sizeof(s->ref), "%s", tok[3]); s->value = s->p[0] = atof(tok[4]);
            } else if (!strcmp(tok[2], "lvar") && n >= 6) {
                /* FlyByWire L:var (the adapter reads it); while it is missing, the fallback source ('-': 0) */
                s->kind = FS_SRC_LVAR; snprintf(s->ref, sizeof(s->ref), "%s", tok[3]);
                s->a = strcmp(tok[4], "-") ? fs_find_src(p, tok[4]) : -1; s->scale = atof(tok[5]);
                if (strcmp(tok[4], "-") && s->a < 0) return fs_fail(p, number, "unknown source");
            } else if (!strcmp(tok[2], "sum") && n >= 5 && n - 4 <= FS_MAX_IN) {
                int k;
                s->kind = FS_SRC_SUM; s->scale = atof(tok[3]); s->nin = n - 4;
                for (k = 0; k < s->nin; ++k) if ((s->in[k] = fs_find_src(p, tok[4 + k])) < 0) return fs_fail(p, number, "unknown source");
            } else if (!strcmp(tok[2], "abs") && n >= 5) {
                s->kind = FS_SRC_ABS; s->a = fs_find_src(p, tok[3]); s->scale = atof(tok[4]);
                if (s->a < 0) return fs_fail(p, number, "unknown source");
            } else if (!strcmp(tok[2], "lag") && n >= 5) {   /* SRC <n> lag <src> <seconds>: follows src that slowly */
                s->kind = FS_SRC_LAG; s->a = fs_find_src(p, tok[3]); s->tau = atof(tok[4]);
                if (s->a < 0) return fs_fail(p, number, "unknown source");
            } else if (!strcmp(tok[2], "latch") && n >= 5) {
                /* SRC <n> latch <src> <gate>: follows src; holds the value src had the frame before gate rose to 0.5 */
                s->kind = FS_SRC_LATCH; s->a = fs_find_src(p, tok[3]); s->b = fs_find_src(p, tok[4]);
                if (s->a < 0 || s->b < 0) return fs_fail(p, number, "unknown source");
            } else if (!strcmp(tok[2], "spool") && n >= 10) {
                /* SRC <n> spool <N> <running> <throttle> <target idle> <X-Plane full> <target full> <default X-Plane idle> */
                int k;
                s->kind = FS_SRC_SPOOL; s->a = fs_find_src(p, tok[3]); s->b = fs_find_src(p, tok[4]); s->in[0] = fs_find_src(p, tok[5]);
                for (k = 0; k < 4; ++k) s->p[k] = atof(tok[6 + k]);
                if (s->a < 0 || s->b < 0 || s->in[0] < 0) return fs_fail(p, number, "unknown source");
                if (!(s->p[0] > 1.0) || !(s->p[1] > s->p[0]) || !(s->p[2] > s->p[0]) || !(s->p[3] > 1.0) || s->p[3] >= s->p[1])
                    return fs_fail(p, number, "bad spool");
            } else return fs_fail(p, number, "bad SRC");
            ++p->nsrc;
        } else if (!strcmp(tok[0], "CLIP") && n >= 5) {
            FsClipInfo *c;
            if (p->nclip >= FS_MAX_CLIP) return fs_fail(p, number, "too many clips");
            c = &p->clip[p->nclip++];
            if (strstr(tok[1], "..") || tok[1][0] == '/') return fs_fail(p, number, "bad clip path");
            snprintf(c->file, sizeof(c->file), "%s", tok[1]);
            c->channels = atoi(tok[2]); c->rate = atoi(tok[3]); c->loop = atoi(tok[4]) != 0;
        } else if (!strcmp(tok[0], "EVENT") && n >= 3) {
            if (p->nevent >= FS_MAX_EVENT) return fs_fail(p, number, "too many events");
            ev = &p->event[p->nevent++];
            snprintf(ev->name, sizeof(ev->name), "%s", tok[1]);
            ev->kind = !strcmp(tok[2], "while") ? FS_EV_WHILE : !strcmp(tok[2], "enter") ? FS_EV_ENTER : FS_EV_CONTROL;
            ev->first_layer = p->nlayer; ev->first_cond = p->ncond; ev->first_ctrl = p->nctrl;
            ev->last_det = -1;
        } else if (!ev) {
            return fs_fail(p, number, "record outside an EVENT");
        } else if (!strcmp(tok[0], "EMIT") && n >= 4) {
            ev->emit[0] = (float)atof(tok[1]); ev->emit[1] = (float)atof(tok[2]); ev->emit[2] = (float)atof(tok[3]);
            ev->has_emit = 1;
        } else if (!strcmp(tok[0], "COND") && n >= 3) {
            FsCond *c;
            static const char *const ops[] = {"ge", "gt", "le", "lt", "in", "out", "det", "chg"};
            int k;
            if (p->ncond >= FS_MAX_COND) return fs_fail(p, number, "too many conditions");
            c = &p->cond[p->ncond];
            memset(c, 0, sizeof(*c));
            c->src = fs_find_src(p, tok[1]);
            c->op = -1;
            for (k = 0; k < 8; ++k) if (!strcmp(tok[2], ops[k])) c->op = k;
            if (c->src < 0 || c->op < 0) return fs_fail(p, number, "bad COND");
            if (c->op == FS_OP_CHG) {
                c->n = 0;   /* true for one frame when the value moved by 0.5 or more */
            } else if (c->op == FS_OP_DET) {
                c->n = atoi(tok[3]);
                if (c->n < 1 || c->n > 6 || n < 4 + c->n) return fs_fail(p, number, "bad detents");
                for (k = 0; k < c->n; ++k) c->v[k] = (float)atof(tok[4 + k]);
            } else {
                c->n = (c->op == FS_OP_IN || c->op == FS_OP_OUT) ? 2 : 1;
                if (n < 3 + c->n) return fs_fail(p, number, "bad COND values");
                for (k = 0; k < c->n; ++k) c->v[k] = (float)atof(tok[3 + k]);
            }
            ++p->ncond; ++ev->nconds;
        } else if (!strcmp(tok[0], "LAYER") && n >= 9) {
            FsLayer *l;
            if (p->nlayer >= FS_MAX_LAYER) return fs_fail(p, number, "too many layers");
            l = &p->layer[p->nlayer];
            memset(l, 0, sizeof(*l));
            l->clip = atoi(tok[1]);
            if (l->clip < 0 || l->clip >= p->nclip) return fs_fail(p, number, "bad clip index");
            l->vol_db = (float)atof(tok[2]); l->pitch_cents = (float)atof(tok[3]);
            l->ext = atoi(tok[4]) != 0; l->inside = atoi(tok[5]) != 0; l->outside = atoi(tok[6]) != 0;
            l->att_max = (float)atof(tok[7]); l->group = atoi(tok[8]);
            l->first_curve = p->ncurve; l->event = p->nevent - 1;
            ++p->nlayer; ++ev->nlayers;
        } else if (!strcmp(tok[0], "ATT") && n >= 2) {
            FsLayer *l;
            if (ev->nlayers == 0) return fs_fail(p, number, "ATT before LAYER");
            l = &p->layer[p->nlayer - 1];
            if (!fs_points(tok, n, 1, FS_MAX_ATT, l->att_x, l->att_y, l->att_shape, &l->att_n)) return fs_fail(p, number, "bad ATT");
        } else if (!strcmp(tok[0], "CURVE") && n >= 4) {
            FsCurve *c;
            if (ev->nlayers == 0) return fs_fail(p, number, "CURVE before LAYER");
            if (p->ncurve >= FS_MAX_CURVE) return fs_fail(p, number, "too many curves");
            c = &p->curve[p->ncurve];
            memset(c, 0, sizeof(*c));
            c->src = fs_find_src(p, tok[1]);
            c->param = !strcmp(tok[2], "pitch") ? FS_P_PITCH : !strcmp(tok[2], "lpf") ? FS_P_LPF : !strcmp(tok[2], "hpf") ? FS_P_HPF
                     : !strcmp(tok[2], "vol") ? FS_P_VOL : -1;
            if (c->src < 0 || c->param < 0 || !fs_points(tok, n, 3, FS_MAX_PTS, c->x, c->y, c->shape, &c->n)) return fs_fail(p, number, "bad CURVE");
            if (c->param == FS_P_LPF || c->param == FS_P_HPF) p->layer[p->nlayer - 1].has_filter = 1;
            ++p->ncurve; ++p->layer[p->nlayer - 1].ncurves;
        } else if (!strcmp(tok[0], "CTRL") && n >= 7) {
            FsCtrl *c;
            int at;
            if (p->nctrl >= FS_MAX_CTRL) return fs_fail(p, number, "too many controls");
            c = &p->ctrl[p->nctrl];
            memset(c, 0, sizeof(*c));
            c->edge = !strcmp(tok[1], "press") ? FS_CTRL_PRESS : !strcmp(tok[1], "release") ? FS_CTRL_RELEASE : !strcmp(tok[1], "rise") ? FS_CTRL_RISE
                    : !strcmp(tok[1], "fall") ? FS_CTRL_FALL : !strcmp(tok[1], "top") ? FS_CTRL_TOP : !strcmp(tok[1], "bottom") ? FS_CTRL_BOTTOM : FS_CTRL_CHANGE;
            c->is_cmd = !strcmp(tok[2], "cmd");
            snprintf(c->name, sizeof(c->name), "%s", tok[3]);
            at = 4;
            if (!c->is_cmd) { if (n < 8) return fs_fail(p, number, "bad CTRL"); c->index = atoi(tok[at++]); }
            c->pos[0] = (float)atof(tok[at]); c->pos[1] = (float)atof(tok[at + 1]); c->pos[2] = (float)atof(tok[at + 2]);
            c->event = p->nevent - 1;
            ++p->nctrl; ++ev->nctrl;
        } else if (!strcmp(tok[0], "FILL")) {
            ev->fill = 1;
        } else if (!strcmp(tok[0], "END")) {
            ev = NULL;
        } else {
            return fs_fail(p, number, "unknown record");
        }
    }
    if (!p->nevent) return fs_fail(p, number, "no events");
    return 1;
}

/* ---- WAV ------------------------------------------------------------------------------------------- */
static uint32_t fs_le32(const unsigned char *b) { return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24); }
static unsigned fs_le16(const unsigned char *b) { return (unsigned)b[0] | ((unsigned)b[1] << 8); }
/* PCM16 mono / stereo, 8..96 kHz, at most 60 s. Points *data at the samples inside b. */
static int fs_parse_wav(const unsigned char *b, size_t n, const unsigned char **data, uint32_t *bytes, int *channels, int *rate)
{
    size_t at = 12;
    int fmt = 0;
    if (n < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return 0;
    while (at + 8 <= n) {
        uint32_t size = fs_le32(b + at + 4);
        const unsigned char *chunk = b + at + 8;
        if (size > n - at - 8) return 0;
        if (!memcmp(b + at, "fmt ", 4)) {
            if (size < 16 || fs_le16(chunk) != 1 || fs_le16(chunk + 14) != 16) return 0;
            *channels = (int)fs_le16(chunk + 2);
            *rate = (int)fs_le32(chunk + 4);
            if (*channels < 1 || *channels > 2 || *rate < 8000 || *rate > 96000) return 0;
            fmt = 1;
        } else if (!memcmp(b + at, "data", 4)) {
            uint32_t frame = 2u * (uint32_t)*channels;
            if (!fmt || !size || size % frame || size / frame > (uint32_t)*rate * 60u) return 0;
            *data = chunk;
            *bytes = size;
            return 1;
        }
        at += 8 + size + (size & 1);
    }
    return 0;
}

/* ---- curves ---------------------------------------------------------------------------------------- */
static float fs_shape(int shape, float t)
{
    const float pi = 3.14159265f;
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return shape == 9 ? 0.0f : 1.0f;
    switch (shape) {
    case 1: return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);   /* Log3 */
    case 2: return t * t * t;                                       /* Exp3 */
    case 3: return 1.0f - powf(1.0f - t, 1.41f);                    /* Log1 */
    case 4: return powf(t, 1.41f);                                  /* Exp1 */
    case 5: return sinf(pi * t * 0.5f);                             /* Sine */
    case 6: return 1.0f - cosf(pi * t * 0.5f);                      /* SineRecip */
    case 7: return 0.5f - 0.5f * cosf(pi * t);                      /* SCurve */
    case 8: return 0.5f + asinf(2.0f * t - 1.0f) / pi;              /* InvSCurve */
    case 9: return 0.0f;                                            /* Constant: hold the left point */
    default: return t;                                              /* Linear */
    }
}
static float fs_points_eval(int n, const float *x, const float *y, const unsigned char *shape, float v)
{
    int i;
    if (n <= 0) return 0.0f;
    if (!isfinite(v) || v <= x[0]) return y[0];
    if (v >= x[n - 1]) return y[n - 1];
    for (i = 0; i + 1 < n; ++i) {
        if (v <= x[i + 1]) {
            float span = x[i + 1] - x[i], t = span > 0.0f ? (v - x[i]) / span : 1.0f;
            return y[i] + (y[i + 1] - y[i]) * fs_shape(shape[i], t);
        }
    }
    return y[n - 1];
}
static float fs_curve_eval(const FsCurve *c, float v) { return fs_points_eval(c->n, c->x, c->y, c->shape, v); }

/* The volume curve k of layer l and its source, NULL when it has another purpose. The pilot has one volume for the engines
 * inside: an outside layer heard there (bled) follows that one, on its scale. */
static const FsCurve *fs_volume_curve(const FsPack *p, const FsLayer *l, int k, int bled, int *src)
{
    const FsCurve *c = &p->curve[l->first_curve + k];
    *src = c->src;
    if (c->param != FS_P_VOL) return NULL;
    if (!bled || c->src != p->src_ext_master || p->src_int_engine < 0) return c;
    *src = p->src_int_engine;
    return p->int_engine_curve >= 0 ? &p->curve[p->int_engine_curve] : c;
}
/* Linear gain of a layer: static volume, RTPC volume curves, distance attenuation (distance < 0: none),
 * the view it is heard from (inside / outside the aircraft). */
static float fs_layer_gain(const FsPack *p, int index, int view_external, double distance)
{
    const FsLayer *l = &p->layer[index];
    const int bled = !view_external && !l->inside && l->bleed > 0.0f;
    float gain;
    int k, src;
    if ((view_external ? !l->outside : !l->inside) && !bled) return 0.0f;
    gain = (bled ? l->bleed : 1.0f) * powf(10.0f, l->vol_db / 20.0f);
    for (k = 0; k < l->ncurves; ++k) {
        const FsCurve *c = fs_volume_curve(p, l, k, bled, &src);
        if (c) {
            float g = 1.0f + fs_curve_eval(c, (float)p->src[src].value);
            gain *= g > 0.0f ? g : 0.0f;
        }
    }
    if (distance >= 0.0 && l->att_n > 0) {
        float g = 1.0f + fs_points_eval(l->att_n, l->att_x, l->att_y, l->att_shape, (float)distance);
        gain *= g > 0.0f ? g : 0.0f;
    }
    return isfinite(gain) ? gain : 0.0f;
}
/* The part of that gain which the pilot's own volumes make: 1 with them in the middle. The make-up gain and the engines' ceiling
 * work without it, or they would take back a third of what the pilot asks for. */
static float fs_layer_pilot(const FsPack *p, int index, int view_external)
{
    const FsLayer *l = &p->layer[index];
    const int bled = !view_external && !l->inside && l->bleed > 0.0f;
    float pilot = 1.0f;
    int k, src;
    for (k = 0; k < l->ncurves; ++k) {
        const FsCurve *c = fs_volume_curve(p, l, k, bled, &src);
        if (c && p->src[src].kind == FS_SRC_SETTING) {
            float now = 1.0f + fs_curve_eval(c, (float)p->src[src].value), middle = 1.0f + fs_curve_eval(c, (float)p->src[src].p[0]);
            if (now > 0.01f && middle > 0.01f) pilot *= now / middle;
        }
    }
    return pilot;
}
/* What the engine layers are, once after loading: the engine they belong to, the way they radiate, and what they lack.
 *  - FlyByWire hears its engines in the cockpit through dedicated interior layers: low rumble only (nearly all of it
 *    below 400 Hz). Fan, whine and jet live in the exterior layers alone, so those are let through at gain `bleed`
 *    (X-Plane's exterior bus and the player muffle them);
 *  - a clip that plays in two exterior events of one engine at once is only twice as loud: Engine_<n>_FrontExt repeats
 *    the layers of _FF and _Start, the copy stays silent;
 *  - some interior layers fade with airspeed, others do not: tas_fade is what is left to do.
 * Returns the number of exterior layers heard in the cockpit. */
static int fs_set_engine_layers(FsPack *p, float bleed)
{
    int e, k, i, n = 0;
    p->src_int_engine = fs_find_src(p, "SND_INT_ENGINE");
    p->src_ext_master = fs_find_src(p, "SND_EXT_MASTER");
    for (p->int_engine_curve = -1, i = 0; i < p->ncurve && p->int_engine_curve < 0; ++i)
        if (p->src_int_engine >= 0 && p->curve[i].src == p->src_int_engine && p->curve[i].param == FS_P_VOL) p->int_engine_curve = i;
    for (i = 0; i < p->nlayer; ++i) p->layer[i].engine = p->layer[i].rev_src = p->layer[i].n2_src = -1;
    for (e = 0; e < p->nevent; ++e) {
        const FsEvent *ev = &p->event[e];
        const char *part = strlen(ev->name) > 9 ? ev->name + 9 : "";   /* Engine_<n>_<part> */
        int engine = *part ? ev->name[7] - '1' : -1, front, start, growl, tas = fs_find_src(p, "TAS");
        for (k = 0; k < ev->nlayers; ++k) p->layer[ev->first_layer + k].wind = strstr(ev->name, "wind") && !strstr(ev->name, "window");
        if (strncmp(ev->name, "Engine_", 7) != 0 || engine < 0 || engine > 3) continue;
        front = !strncmp(part, "Front", 5);
        start = !strcmp(part, "Start");
        growl = !strcmp(part, "FF");
        for (k = 0; k < ev->nlayers; ++k) {
            FsLayer *l = &p->layer[ev->first_layer + k];
            float slow = 1.0f, fast = 1.0f;
            l->engine = engine;
            l->growl = growl;
            l->way = front ? EA_FRONT : start || growl ? EA_ROUND : EA_JET;
            if (start) { char name[8]; snprintf(name, sizeof(name), "N2_%d", engine); l->n2_src = fs_find_src(p, name); }
            for (i = 0; i < l->ncurves; ++i) {
                const FsCurve *c = &p->curve[l->first_curve + i];
                if (c->param != FS_P_VOL) continue;
                if (c->src == tas) { slow *= 1.0f + fs_curve_eval(c, 100.0f); fast *= 1.0f + fs_curve_eval(c, 480.0f); }
                if (!strncmp(p->src[c->src].name, "REV_", 4)) { l->rev_src = c->src; l->way = EA_ROUND; }
            }
            slow = slow > 1e-4f && fast > 1e-4f ? 20.0f * log10f(fast / slow) : fast > slow ? 0.0f : -80.0f;
            l->tas_fade = (EA_SPEED_DB + slow) / EA_SPEED_DB;
            l->tas_fade = l->tas_fade < 0.0f ? 0.0f : l->tas_fade > 1.3f ? 1.3f : l->tas_fade;
            if (!l->ext || l->inside || !l->outside) continue;
            for (i = 0; front && i < p->nlayer; ++i)
                if (p->layer[i].clip == l->clip && p->layer[i].ext && p->layer[i].event != e
                    && !strncmp(p->event[p->layer[i].event].name, ev->name, 9)) l->outside = 0;
            if (l->outside) { l->bleed = bleed; ++n; }
        }
    }
    return n;
}
/* RMS (0..1) of a PCM16 clip with its channels averaged: the basis of the pack's own level estimate. hz (may be NULL)
 * gets its RMS frequency (from the first difference): below about 110 Hz a clip is sub-bass and nothing else. */
static float fs_clip_rms(const unsigned char *data, uint32_t bytes, int channels, int rate, float *hz)
{
    uint32_t frames, i;
    double sum = 0.0, step = 0.0, last = 0.0;
    int k;
    if (hz) *hz = 0.0f;
    if (!data || channels < 1) return 0.0f;
    frames = bytes / (2u * (uint32_t)channels);
    if (!frames) return 0.0f;
    for (i = 0; i < frames; ++i) {
        double v = 0.0;
        for (k = 0; k < channels; ++k) {
            const unsigned char *b = data + 2u * (i * (uint32_t)channels + (uint32_t)k);
            v += (double)(int16_t)(uint16_t)(b[0] | b[1] << 8) / 32768.0;
        }
        v /= channels;
        sum += v * v;
        if (i) step += (v - last) * (v - last);
        last = v;
    }
    if (hz && sum > 0.0) *hz = (float)(rate * sqrt(step / sum) / 6.283185307179586);
    return (float)sqrt(sum / frames);
}
/* 29 of the pack's 160 loops, 21 of them engines, tick once per turn: the wave jumps from the last sample to the first (measured,
 * by up to 14 % of full scale). Where the seam is more than twice as sharp as anything in the recording, the last 20 ms are faded
 * into the first and dropped; bytes: the new length. 1 when repaired. */
static int fs_close_loop(unsigned char *data, uint32_t *bytes, int channels, int rate)
{
    int16_t *x = (int16_t *)(void *)data;   /* both systems are little-endian; fs_parse_wav gives an even address */
    uint32_t n, k, i;
    int c, seam = 0, inside = 0;
    if (!data || channels < 1 || rate < 1) return 0;
    n = *bytes / (2u * (uint32_t)channels);
    k = (uint32_t)rate / 50u;
    if (n < 8u * k) return 0;
    for (c = 0; c < channels; ++c) {
        #define FS_AT(j) ((int)x[(j) % n * (uint32_t)channels + (uint32_t)c])
        for (i = 0; i < n; ++i) {
            int bend = FS_AT(i) - 2 * FS_AT(i + 1u) + FS_AT(i + 2u);
            bend = bend < 0 ? -bend : bend;
            if (i + 2u < n) { if (bend > inside) inside = bend; } else if (bend > seam) seam = bend;
        }
        #undef FS_AT
    }
    if (seam <= 2 * inside) return 0;
    for (i = 0; i < k; ++i)
        for (c = 0; c < channels; ++c) {
            uint32_t to = i * (uint32_t)channels + (uint32_t)c, from = (n - k + i) * (uint32_t)channels + (uint32_t)c;
            float w = 1.5707963f * ((float)i + 0.5f) / (float)k, v = (float)x[to] * sinf(w) + (float)x[from] * cosf(w);
            x[to] = (int16_t)(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
        }
    *bytes = (n - k) * 2u * (uint32_t)channels;
    return 1;
}
/* Make-up gain. FlyByWire's Wwise mix is made for MSFS's output chain; played as is through X-Plane it sits
 * about -33 dBFS at idle (engines about -36) and about -10 dBFS on the takeoff roll. An upward compressor on the
 * pack's own estimated level lifts it by (knee - level) * (1 - 1 / ratio), at most FS_MAKEUP_MAX_DB, and leaves it
 * alone above the knee: idle comes up to about -19 dBFS (engines -22), takeoff is unchanged, the order of loudness
 * is kept. For everything but the engines, whose own gains (ea_makeup_db) leave more between idle and take-off. */
#define FS_MAKEUP_KNEE_DB (-10.0f)
#define FS_MAKEUP_RATIO 2.5f
#define FS_MAKEUP_MAX_DB 14.0f
static float fs_makeup_db(float level_db)
{
    float m;
    if (!(level_db < FS_MAKEUP_KNEE_DB)) return isnan(level_db) ? FS_MAKEUP_MAX_DB : 0.0f;
    m = (FS_MAKEUP_KNEE_DB - level_db) * (1.0f - 1.0f / FS_MAKEUP_RATIO);
    return m > FS_MAKEUP_MAX_DB ? FS_MAKEUP_MAX_DB : m;
}
/* Smoothing: down fast when the pack gets louder (no overshoot as the engines spool up), back up slowly. */
static float fs_makeup_step(float now_db, float target_db, double dt)
{
    double tau;
    if (!isfinite(now_db)) return target_db;
    if (!(dt > 0.0)) return now_db;
    tau = target_db < now_db ? 0.15 : 1.5;
    return now_db + (target_db - now_db) * (float)(1.0 - exp(-dt / tau));
}
static float fs_layer_cents(const FsPack *p, int index)
{
    const FsLayer *l = &p->layer[index];
    float cents = l->pitch_cents;
    int k;
    for (k = 0; k < l->ncurves; ++k) {
        const FsCurve *c = &p->curve[l->first_curve + k];
        if (c->param == FS_P_PITCH) cents += fs_curve_eval(c, (float)p->src[c->src].value);
    }
    return cents < -4800.0f ? -4800.0f : cents > 4800.0f ? 4800.0f : cents;
}
/* Wwise low-pass / high-pass filter values of a layer: its LPF and HPF curves summed (Wwise's default "Sum All
 * Values" filter behaviour; the pack's layers carry no static filter), each clamped to 0..100. */
static void fs_layer_filter(const FsPack *p, int index, float *lpf, float *hpf)
{
    const FsLayer *l = &p->layer[index];
    float lo = 0.0f, hi = 0.0f;
    int k;
    for (k = 0; k < l->ncurves; ++k) {
        const FsCurve *c = &p->curve[l->first_curve + k];
        if (c->param == FS_P_LPF) lo += fs_curve_eval(c, (float)p->src[c->src].value);
        else if (c->param == FS_P_HPF) hi += fs_curve_eval(c, (float)p->src[c->src].value);
    }
    *lpf = !(lo > 0.0f) ? 0.0f : lo > 100.0f ? 100.0f : lo;
    *hpf = !(hi > 0.0f) ? 0.0f : hi > 100.0f ? 100.0f : hi;
}
/* Cutoff (Hz) of a Wwise LPF value 0..100, after Audiokinetic's table "Associating low-pass and high-pass filter
 * values with their corresponding cutoff frequencies" (Wwise Help 2026.1): 20 kHz at 0, linear to 7 kHz at 30,
 * then a constant ratio per step down to 17 Hz at 100 (within 0.5 % of every row). An HPF value h has the
 * cutoff of LPF 100 - h (HPF 0: 17 Hz, HPF 100: 20 kHz). */
static float fs_wwise_cutoff_hz(float v)
{
    if (!(v > 0.0f)) return 20000.0f;
    if (v >= 100.0f) return 17.0f;
    if (v <= 30.0f) return 20000.0f - v * (13000.0f / 30.0f);
    return 7000.0f * powf(0.917588f, v - 30.0f);
}

/* ---- state ------------------------------------------------------------------------------------------ */
/* raw[i]: value of source i's dataref (NAN when missing); settings keep their value. */
static void fs_sources_update(FsPack *p, const double *raw, double dt)
{
    int i;
    for (i = 0; i < p->nsrc; ++i) {
        FsSource *s = &p->src[i];
        double v;
        switch (s->kind) {
        case FS_SRC_DREF:
            v = raw ? raw[i] : NAN;
            s->value = isfinite(v) ? v * s->scale : 0.0;
            break;
        case FS_SRC_DERIV: {
            /* sources are listed after the ones they derive from, so a has this frame's value */
            double now = p->src[s->a].value, rate;
            if (!s->primed) { s->prev = now; s->value = 0.0; s->primed = 1; break; }
            if (dt <= 0.0) break;
            rate = (now - s->prev) / dt;
            s->prev = now;
            s->value += (rate - s->value) * (1.0 - exp(-dt / (s->tau > 0.01 ? s->tau : 0.01)));
            break;
        }
        case FS_SRC_MAX:
            s->value = p->src[s->a].value > p->src[s->b].value ? p->src[s->a].value : p->src[s->b].value;
            break;
        case FS_SRC_LVAR:
            v = raw ? raw[i] : NAN;
            s->value = isfinite(v) ? v * s->scale : s->a >= 0 ? p->src[s->a].value : 0.0;
            break;
        case FS_SRC_SUM: {
            int k;
            for (v = 0.0, k = 0; k < s->nin; ++k) v += p->src[s->in[k]].value;
            s->value = v * s->scale;
            break;
        }
        case FS_SRC_ABS:
            s->value = fabs(p->src[s->a].value) * s->scale;
            break;
        case FS_SRC_LATCH: {
            /* the value from the frame before the gate rose (a touchdown frame's own vertical speed may already
             * be stopped by the gear); loaded with the gate up: the current value */
            int gate = p->src[s->b].value >= 0.5;
            double in = p->src[s->a].value;
            if (!gate || !s->primed) s->value = in;
            else if (!(s->hold >= 0.5)) s->value = s->prev;
            s->prev = in;
            s->hold = gate;
            s->primed = 1;
            break;
        }
        case FS_SRC_LAG:
            if (!s->primed) { s->primed = 1; s->value = p->src[s->a].value; }
            else if (dt > 0.0) s->value += (p->src[s->a].value - s->value) * (1.0 - exp(-dt / (s->tau > 0.01 ? s->tau : 0.01)));
            break;
        case FS_SRC_SPOOL: {
            /* X-Plane's spool speed on FlyByWire's scale: X-Plane's own idle (learned while the engine runs
             * steadily with the throttle at idle) maps to the target idle, 0 stays 0, X-Plane full to target full. */
            double n = p->src[s->a].value, run = p->src[s->b].value, thr = p->src[s->in[0]].value, idle, rate;
            if (!(s->learn > 1.0)) s->learn = s->p[3];
            if (!s->primed) { s->prev = n; s->hold = 0.0; s->primed = 1; }
            rate = dt > 0.0 ? (n - s->prev) / dt : 0.0;
            s->prev = n;
            if (run >= 0.5 && thr <= 0.02 && fabs(rate) < 0.15 && n > 20.0 && n < s->p[1] - 0.5) s->hold += dt;
            else s->hold = 0.0;
            if (s->hold >= 3.0 && dt > 0.0) s->learn += (n - s->learn) * (1.0 - exp(-dt / 2.0));
            idle = s->learn;
            if (n <= idle) v = n * s->p[0] / idle;
            else v = s->p[0] + (n - idle) * (s->p[2] - s->p[0]) / (s->p[1] - idle > 1.0 ? s->p[1] - idle : 1.0);
            s->value = v > 0.0 ? v : 0.0;
            break;
        }
        default: break;
        }
    }
}
static int fs_cond_true(FsPack *p, FsCond *c)
{
    double v = p->src[c->src].value;
    switch (c->op) {
    case FS_OP_CHG: {
        int changed;
        if (!c->primed) { c->primed = 1; c->last = v; return 0; }
        changed = fabs(v - c->last) >= 0.5;
        if (changed) c->last = v;
        return changed;
    }
    case FS_OP_GE: return v >= c->v[0];
    case FS_OP_GT: return v > c->v[0];
    case FS_OP_LE: return v <= c->v[0];
    case FS_OP_LT: return v < c->v[0];
    case FS_OP_IN: return v >= c->v[0] && v <= c->v[1];
    case FS_OP_OUT: return v <= c->v[0] || v >= c->v[1];
    default: return 0;
    }
}
/* Index of the detent the value sits on (within 0.01), else -1. */
static int fs_detent(const FsPack *p, const FsCond *c)
{
    double v = p->src[c->src].value;
    int k;
    for (k = 0; k < c->n; ++k) if (fabs(v - c->v[k]) <= 0.01) return k;
    return -1;
}
/* One frame of the trigger logic. The first evaluation only learns the state (nothing fires at load). */
static void fs_step(FsPack *p, FsActions *out)
{
    int i, k;
    memset(out, 0, sizeof(*out));
    for (i = 0; i < p->nevent; ++i) {
        FsEvent *ev = &p->event[i];
        int now = 1, changes = 0;
        if (ev->kind == FS_EV_CONTROL) continue;
        if (ev->nconds == 1 && p->cond[ev->first_cond].op == FS_OP_DET) {
            const FsCond *c = &p->cond[ev->first_cond];
            int d = fs_detent(p, c);
            if (d >= 0 && d != ev->last_det && ev->primed) out->fire[out->nfire++] = i;
            if (d >= 0) ev->last_det = d;
            else if (ev->last_det >= 0 && fabs(p->src[c->src].value - c->v[ev->last_det]) > 0.02) ev->last_det = -1;
            ev->primed = 1;
            continue;
        }
        for (k = 0; k < ev->nconds; ++k) {   /* every one (no short cut): chg keeps its state */
            now &= fs_cond_true(p, &p->cond[ev->first_cond + k]);
            changes |= p->cond[ev->first_cond + k].op == FS_OP_CHG;
        }
        if (ev->kind == FS_EV_WHILE) {
            if (now && !ev->active) { ev->active = 1; out->start[out->nstart++] = i; }
            else if (!now && ev->active) { ev->active = 0; out->stop[out->nstop++] = i; }
        } else {
            /* a chg event fires on every change (two on successive frames are two clicks), others on the rising edge */
            if (now && (changes || !ev->was_true) && ev->primed) out->fire[out->nfire++] = i;
            ev->was_true = now;
            ev->primed = 1;
        }
    }
}
/* A dataref control changed enough to be a click (switch thrown), or a part that takes its time (0..1) sets off or arrives. It sets
 * off once in each direction, however often it stops on its way. Learns the first value silently. */
static int fs_ctrl_changed(FsCtrl *c, double v)
{
    int changed;
    if (!isfinite(v)) return 0;
    if (c->edge == FS_CTRL_TOP || c->edge == FS_CTRL_BOTTOM) {
        const double left = c->edge == FS_CTRL_TOP ? 1.0 - v : v;
        const int was = c->way;
        if (left <= 0.01) c->way = 1;
        else if (left > 0.1 || !c->primed) c->way = 0;
        changed = c->primed && !was && c->way;
        c->primed = 1;
        return changed;
    }
    if (!c->primed) { c->primed = 1; c->last = v; c->way = 0; return 0; }
    if (c->edge == FS_CTRL_RISE || c->edge == FS_CTRL_FALL) {   /* last: the furthest it came in this direction */
        const int way = v > c->last + 0.02 ? 1 : v < c->last - 0.02 ? -1 : 0;
        changed = way && way != c->way && way == (c->edge == FS_CTRL_RISE ? 1 : -1);
        if (way) c->way = way;
        if (way || (v - c->last) * c->way > 0.0) c->last = v;
        return changed;
    }
    changed = fabs(v - c->last) >= 0.5;
    if (changed) c->last = v;
    return changed;
}

#endif
