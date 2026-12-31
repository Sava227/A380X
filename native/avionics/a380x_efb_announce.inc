/* SPDX-License-Identifier: GPL-3.0-or-later
 * flyPad ANNOUNCEMENTS, X-Plane side (core: a380x_efb_announce.h): the recordings in
 * plugins/A380XAvionics/sounds/announcements (PCM16 WAV, loaded on first use) played one at a time on X-Plane's
 * interior bus, the actions of the Announcements page ("pa <id>", "pastop", "purser <order>") and its frame object.
 * Unity-build include of a380x_efb.c after a380x_efb_web.inc (set_status, efb_changed, the slide and door logic).
 */
#ifndef A380X_EFB_ANNOUNCE_INC
#define A380X_EFB_ANNOUNCE_INC
#include <stdlib.h>
#include "XPLMPlugin.h"
#include "a380x_efb_announce.h"

enum { EFB_ANN_UNKNOWN, EFB_ANN_THERE, EFB_ANN_ABSENT };   /* absent: no file, or not a recording that can be played */
typedef struct { unsigned char *file; const unsigned char *data; uint32_t bytes; int channels, rate, found; double seconds; } EfbAnnClip;
static struct {
    EfbAnnClip clip[A380X_ANN_CLIPS];
    void *channel;            /* FMOD_CHANNEL (XPLM400) */
    unsigned generation;
    int playing;              /* clip index, -1 none */
    double started, clock;
    A380XPurser purser;
    char said[96];
} efb_ann = { .playing = -1 };

static uint32_t efb_ann_le32(const unsigned char *b) { return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24); }
static unsigned efb_ann_le16(const unsigned char *b) { return (unsigned)b[0] | ((unsigned)b[1] << 8); }

/* PCM16 mono / stereo WAV, 8..96 kHz, at most 10 minutes. */
static int efb_ann_parse(EfbAnnClip *c, size_t n)
{
    size_t at = 12;
    int fmt = 0;
    if (n < 44 || memcmp(c->file, "RIFF", 4) || memcmp(c->file + 8, "WAVE", 4)) return 0;
    while (at + 8 <= n) {
        uint32_t size = efb_ann_le32(c->file + at + 4);
        const unsigned char *chunk = c->file + at + 8;
        if (size > n - at - 8) return 0;
        if (!memcmp(c->file + at, "fmt ", 4)) {
            if (size < 16 || efb_ann_le16(chunk) != 1 || efb_ann_le16(chunk + 14) != 16) return 0;
            c->channels = (int)efb_ann_le16(chunk + 2);
            c->rate = (int)efb_ann_le32(chunk + 4);
            if ((c->channels != 1 && c->channels != 2) || c->rate < 8000 || c->rate > 96000) return 0;
            fmt = 1;
        } else if (!memcmp(c->file + at, "data", 4)) {
            if (!fmt || !size) return 0;
            c->data = chunk;
            c->bytes = size & ~(uint32_t)(2 * c->channels - 1);
            c->seconds = (double)c->bytes / (2.0 * c->channels * c->rate);
            return c->seconds <= 600.0;
        }
        at += 8 + size + (size & 1);
    }
    return 0;
}
static FILE *efb_ann_open(int k)
{
#if !defined(XPLM400)
    (void)k;
    return NULL;   /* nothing can play: nothing is loaded */
#else
    char root[1024] = "", path[1300];
    int i;
    XPLMGetPluginInfo(XPLMGetMyID(), NULL, root, NULL, NULL);
    for (i = 0; i < 2; ++i) { char *cut = strrchr(root, '/'); if (!cut) cut = strrchr(root, '\\'); if (!cut) return NULL; *cut = 0; }
    snprintf(path, sizeof(path), "%s/sounds/announcements/%s", root, a380x_ann_clips[k].file);
    return fopen(path, "rb");
#endif
}
/* Looked up once, without loading the recording: the page shows before the first tap what is not installed. */
static int efb_ann_absent(int k)
{
    EfbAnnClip *c = &efb_ann.clip[k];
    if (c->found == EFB_ANN_UNKNOWN) {
        FILE *f = efb_ann_open(k);
        c->found = f ? EFB_ANN_THERE : EFB_ANN_ABSENT;
        if (f) fclose(f);
    }
    return c->found == EFB_ANN_ABSENT;
}
/* Leaves out the seconds from .. to of a loaded recording */
static void efb_ann_cut(EfbAnnClip *c, double from, double to)
{
    size_t sample = 2u * (size_t)c->channels, a = (size_t)(from * c->rate) * sample, b = (size_t)(to * c->rate) * sample;
    if (b <= a || b >= c->bytes) return;
    memmove(c->file + (c->data - c->file) + a, c->data + b, c->bytes - b);
    c->bytes -= (uint32_t)(b - a);
    c->seconds = (double)c->bytes / ((double)sample * c->rate);
}
static int efb_ann_load(int k)
{
    EfbAnnClip *c = &efb_ann.clip[k];
    FILE *f;
    long length;
    if (c->data) return 1;
    if (efb_ann_absent(k)) return 0;
    c->found = EFB_ANN_ABSENT;
    f = efb_ann_open(k);
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) == 0 && (length = ftell(f)) > 44 && length < 64000000 && fseek(f, 0, SEEK_SET) == 0) {
        c->file = (unsigned char *)malloc((size_t)length);
        if (c->file && fread(c->file, 1, (size_t)length, f) == (size_t)length && efb_ann_parse(c, (size_t)length)) {
            efb_ann_cut(c, a380x_ann_clips[k].cut_from, a380x_ann_clips[k].cut_to);
            c->found = EFB_ANN_THERE;
        } else { free(c->file); c->file = NULL; c->data = NULL; }
    }
    fclose(f);
    return c->data != NULL;
}
/* XPLMSound exists from XPLM400 (X-Plane 12); without it (offline render tests) the page and the purser logic run and
 * nothing plays. */
#if defined(XPLM400)
#include "a380x_sound_hold.h"
static void efb_ann_done(void *refcon, FMOD_RESULT status)
{
    (void)status;
    if ((unsigned)(uintptr_t)refcon == efb_ann.generation) { efb_ann.channel = NULL; efb_ann.playing = -1; }
}
static void *efb_ann_audio_play(const EfbAnnClip *c)
{
    FMOD_CHANNEL *ch = a380x_sound_play(c->data, c->bytes, c->rate, c->channels, 0, efb_ann_done, (void *)(uintptr_t)efb_ann.generation);
    if (ch) XPLMSetAudioVolume(ch, 0.9f);
    return ch;
}
static void efb_ann_audio_stop(void *c) { a380x_sound_stop((FMOD_CHANNEL *)c); }
static void efb_ann_free(EfbAnnClip *c) { a380x_sound_free(c->file, c->data); }
#else
static void *efb_ann_audio_play(const EfbAnnClip *c) { (void)c; return NULL; }
static void efb_ann_audio_stop(void *c) { (void)c; }
static void efb_ann_free(EfbAnnClip *c) { free(c->file); }
#endif
static void efb_ann_stop(void)
{
    void *c = efb_ann.channel;
    efb_ann.channel = NULL;
    efb_ann.playing = -1;
    ++efb_ann.generation;
    if (c) efb_ann_audio_stop(c);
}
void a380x_efb_sound_gone(void) { efb_ann_stop(); }
static int efb_ann_play(int k)
{
    const EfbAnnClip *c;
    efb_ann_stop();
    if (k < 0 || k >= A380X_ANN_CLIPS || !efb_ann_load(k)) return 0;
    c = &efb_ann.clip[k];
    efb_ann.channel = efb_ann_audio_play(c);
    if (!efb_ann.channel) return 0;
    efb_ann.playing = k;
    efb_ann.started = efb_ann.clock;
    return 1;
}

/* The doors with armed slides open, the others stay as they are. */
static void efb_ann_evacuate(void)
{
    int i, opened = 0;
    if (!on_ground()) { set_refusal("EVACUATION ordered in flight: the doors stay closed until the aircraft is on the ground"); return; }
    for (i = 0; i < A380X_EFB_SLIDES; ++i) if (efb_slide_holds(i)) opened += efb_door_go(i, 1);
    if (opened == 1) set_notice("EVACUATION: 1 door with an armed slide opens and its slide deploys");
    else if (opened) set_notice("EVACUATION: %d doors with armed slides open and their slides deploy", opened);
    else set_refusal("EVACUATION: no door opens, because no slide is armed");
}
static int fp_boarding_open(void);   /* a380x_efb_flypad.inc */
static void efb_ann_purser(int order)
{
    A380XPurserReply r;
    if (!efb_ann.purser.rng) efb_ann.purser.rng = (unsigned)(efb_ann.clock * 1000.0) * 2654435761u + 1u;
    r = a380x_purser_order(&efb_ann.purser, order, emergency_ops, efb_ann.clock);
    if (order == A380X_PURSER_BOARDING && r.reply >= 0 && fp_boarding_open()) { r.reply = -1; r.status = "Boarding is not complete yet"; }
    if (r.reply >= 0 && !efb_ann_play(r.reply))   /* the page shows the words */
        set_status("Purser: \"%s\" (recording %s not installed)", a380x_ann_clips[r.reply].label, a380x_ann_clips[r.reply].file);
    else if (r.status) set_status("Purser: %s", r.status);
    snprintf(efb_ann.said, sizeof(efb_ann.said), "%s", r.reply >= 0 ? a380x_ann_clips[r.reply].label : (r.status ? r.status : ""));
    switch (r.action) {
    case A380X_PURSER_ACT_ARM: efb_slides_set_all(1); break;
    case A380X_PURSER_ACT_DISARM: efb_slides_set_all(0); break;
    case A380X_PURSER_ACT_EVACUATE: efb_ann_evacuate(); break;
    default: break;
    }
}

/* Page actions; 0 = not an announcements verb, -1 = rejected, 1 = done. */
static int efb_ann_action(const A380XEfbAction *a)
{
    if (!strcmp(a->verb, "pa")) {
        int k = a->argc > 0 ? a380x_ann_find(a->arg[0]) : -1;
        if (k < 0 || a380x_ann_clips[k].group == A380X_ANN_REPLY) return -1;
        if (efb_ann.playing == k) { efb_ann_stop(); set_status("Announcement stopped"); }
        else if (efb_ann_play(k)) set_status("PA: %s", a380x_ann_clips[k].label);
        else set_refusal("PA: recording %s not installed", a380x_ann_clips[k].file);
        return 1;
    }
    if (!strcmp(a->verb, "pastop")) { efb_ann_stop(); set_status("Announcement stopped"); return 1; }
    if (!strcmp(a->verb, "purser")) {
        int order = a->argc > 0 ? a380x_purser_order_find(a->arg[0]) : -1;
        if (order < 0) return -1;
        efb_ann_purser(order);
        return 1;
    }
    return 0;
}

static void efb_ann_update(float dt)
{
    int was_line = efb_ann.purser.on_line, was_playing = efb_ann.playing;
    if (isfinite(dt) && dt > 0.0f && dt < 5.0f) efb_ann.clock += dt;
    if (efb_ann.purser.on_line && !a380x_purser_listening(&efb_ann.purser, efb_ann.clock)) a380x_purser_hang_up(&efb_ann.purser);
    if (was_line != efb_ann.purser.on_line || was_playing != efb_ann.playing) efb_changed();
}

static void efb_ann_json(A380XEfbJson *j)
{
    int k, missing = 0, line = a380x_purser_listening(&efb_ann.purser, efb_ann.clock);
    double remain = 0.0;
    if (efb_ann.playing >= 0) remain = efb_ann.clip[efb_ann.playing].seconds - (efb_ann.clock - efb_ann.started);
    a380x_efbj_object(j, "announce");
    a380x_efbj_string(j, "playing", efb_ann.playing >= 0 ? a380x_ann_clips[efb_ann.playing].id : "");
    a380x_efbj_number(j, "remain", remain > 0.0 ? ceil(remain) : 0.0, 0);
    a380x_efbj_bool(j, "line", line);
    a380x_efbj_number(j, "lineLeft", line ? ceil(efb_ann.purser.line_until - efb_ann.clock) : 0.0, 0);
    a380x_efbj_bool(j, "asked", efb_ann.purser.asked_slides);
    a380x_efbj_string(j, "said", efb_ann.said);
    a380x_efbj_bool(j, "emerOps", emergency_ops);
    a380x_efbj_array(j, "absent");
    for (k = 0; k < A380X_ANN_CLIPS; ++k) if (efb_ann_absent(k)) { a380x_efbj_string(j, NULL, a380x_ann_clips[k].id); ++missing; }
    a380x_efbj_end(j, ']');
    a380x_efbj_int(j, "missing", missing);
    a380x_efbj_end(j, '}');
}

static void efb_ann_shutdown(void)
{
    int k;
    efb_ann_stop();
    for (k = 0; k < A380X_ANN_CLIPS; ++k) { efb_ann_free(&efb_ann.clip[k]); memset(&efb_ann.clip[k], 0, sizeof(efb_ann.clip[k])); }
}
#endif
