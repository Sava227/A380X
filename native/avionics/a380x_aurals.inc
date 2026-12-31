/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * X-Plane adapter of the cockpit aurals (a380x_aurals.h, docs/COCKPIT_AURALS.md).
 *
 * Samples: plugins/A380XAvionics/sounds/cockpit/<name>.wav (mono 16-bit PCM, prepared from the user's
 * "A380 sounds cockpit" set, see sounds/cockpit/provenance.json), the single chime from a380x_chime.h, three
 * voices of X-Plane itself, and for five alerts the recording of the FlyByWire sound pack when it is installed
 * and on (a380x_fbw_sound.inc): this file decides when, whoever has the recording. A file that is missing or silent (the public
 * aircraft has no voices of its own) is replaced: the chimes by a380x_chime.h, the voices by X-Plane's own alert voices, and what
 * X-Plane does not say by the computer's voice (XPLMSpeakString). They play on X-Plane's interior bus
 * and only while the camera is in the cockpit: never in an outside view, in the cabin, paused or in
 * replay. Loops (CRC, continuous C-chord, stall) stop when the view leaves the cockpit and resume
 * when it returns while still requested; one-shot callouts that fall outside are not replayed.
 *
 * Unity-build include after a380x_fws_adapter.inc (FWS aural requests), a380x_fms_adapter.inc
 * (minimums), the guidance state and a380x_cockpit_lever.inc (view / pause / replay helpers).
 */
#include "a380x_aurals.h"
#include "a380x_chime.h"
#include "a380x_gpws.h"
#include "a380x_sound_hold.h"
#include "XPLMUtilities.h"

/* a380x_fbw_sound.inc: the FlyByWire sound pack is there and switched on; its recording of an alert. */
static int fbs_on(void);
static int fbs_pack_there(void);     /* it is there, on or off */
static int fbs_recording(const char *event, const void **data, uint32_t *bytes, int *channels, int *rate);

typedef struct { short *data; uint32_t bytes; int rate; } AuralSample;

static const struct { const char *file; float volume; } aural_files[AUR_COUNT] = {
    {"callout_2500.wav", 0.9f}, {"callout_2000.wav", 0.9f}, {"callout_1000.wav", 0.9f},
    {"callout_500.wav", 0.9f}, {"callout_400.wav", 0.9f}, {"callout_300.wav", 0.9f},
    {"callout_200.wav", 0.9f}, {"callout_100.wav", 0.9f}, {"callout_90.wav", 0.9f},
    {"callout_80.wav", 0.9f}, {"callout_70.wav", 0.9f}, {"callout_60.wav", 0.9f},
    {"callout_50.wav", 0.9f}, {"callout_40.wav", 0.9f}, {"callout_30.wav", 0.9f},
    {"callout_20.wav", 0.9f}, {"callout_10.wav", 0.9f}, {"callout_5.wav", 0.9f},
    {"hundred_above.wav", 0.9f}, {"minimum.wav", 0.9f}, {"retard.wav", 0.9f}, {"v1.wav", 0.9f},
    {"terrain_ahead.wav", 0.9f},   /* optional, user-supplied: TAWS caution is silent without it */
    {NULL, 0.9f}, {NULL, 0.9f}, {NULL, 0.9f},   /* X-Plane's own voices: aural_alert_files */
    {NULL, 0.9f}, {NULL, 0.9f}, {NULL, 0.9f},   /* TOO LOW GEAR / FLAPS, AUTO BRAKE OFF: aural_pack_events alone */
    {"stall.wav", 1.0f}, {"pull_up_new.wav", 1.0f}, {"crc_master_warning.wav", 0.8f}, {"cchord.wav", 0.45f},
    {"triple_click.wav", 0.6f}, {"seatbelt_chime.wav", 0.5f}, {"cavalry_charge.wav", 0.8f},
    {NULL, 0.9f},   /* the single chime: chime_single() */
};
/* Resources/sounds/alert of the X-Plane that runs. The first three are always X-Plane's, without them these alerts are texts on the
 * PFD only; the others stand in for a file of ours. gain: X-Plane's horn and its PULL UP come as loud as ours, not as loud as they
 * can; pause: s of silence before it says it again. */
static const struct { AurSample sample; const char *file; float gain, pause; } aural_alert_files[] = {
    {AUR_SINK_RATE, "sink.wav", 1.0f, 0.0f}, {AUR_GLIDESLOPE, "glideslope.wav", 1.0f, 0.0f}, {AUR_TRAFFIC, "tcas.wav", 1.0f, 0.0f},
    {AUR_RA_1000, "1000ft.wav", 1.0f, 0.0f}, {AUR_RA_500, "500ft.wav", 1.0f, 0.0f}, {AUR_RA_400, "400ft.wav", 1.0f, 0.0f},
    {AUR_RA_300, "300ft.wav", 1.0f, 0.0f}, {AUR_RA_200, "200ft.wav", 1.0f, 0.0f}, {AUR_RA_100, "100ft.wav", 1.0f, 0.0f},
    {AUR_RA_50, "50ft.wav", 1.0f, 0.0f}, {AUR_RA_40, "40ft.wav", 1.0f, 0.0f}, {AUR_RA_30, "30ft.wav", 1.0f, 0.0f},
    {AUR_RA_20, "20ft.wav", 1.0f, 0.0f}, {AUR_RA_10, "10ft.wav", 1.0f, 0.0f}, {AUR_MINIMUM, "mini.wav", 1.0f, 0.0f},
    {AUR_PULL_UP, "pull.wav", 0.5f, 0.3f}, {AUR_STALL, "stall.wav", 0.28f, 0.0f},
};
/* What the computer's voice says where neither we nor X-Plane have a recording, and how long that takes, with the moment it needs to
 * begin. without_pack: with FlyByWire's pack in the aircraft these stay as they were (the pack says the last two itself). */
static const struct { AurSample sample; const char *words; float seconds; int without_pack; } aural_words[] = {
    {AUR_RA_2500, "Two thousand five hundred", 1.8f, 0}, {AUR_RA_2000, "Two thousand", 1.1f, 0}, {AUR_RA_1000, "One thousand", 1.1f, 0},
    {AUR_RA_500, "Five hundred", 1.1f, 0}, {AUR_RA_400, "Four hundred", 1.1f, 0}, {AUR_RA_300, "Three hundred", 1.1f, 0},
    {AUR_RA_200, "Two hundred", 1.1f, 0}, {AUR_RA_100, "One hundred", 1.1f, 0}, {AUR_RA_90, "Ninety", 0.8f, 0}, {AUR_RA_80, "Eighty", 0.8f, 0},
    {AUR_RA_70, "Seventy", 0.8f, 0}, {AUR_RA_60, "Sixty", 0.8f, 0}, {AUR_RA_50, "Fifty", 0.8f, 0}, {AUR_RA_40, "Forty", 0.8f, 0},
    {AUR_RA_30, "Thirty", 0.8f, 0}, {AUR_RA_20, "Twenty", 0.8f, 0}, {AUR_RA_10, "Ten", 0.7f, 0}, {AUR_RA_5, "Five", 0.7f, 0},
    {AUR_HUNDRED_ABOVE, "Hundred above", 1.1f, 0}, {AUR_MINIMUM, "Minimum", 0.9f, 0}, {AUR_RETARD, "Retard", 0.9f, 0}, {AUR_V1, "V one", 0.9f, 0},
    {AUR_TERRAIN_AHEAD, "Terrain ahead", 1.2f, 1}, {AUR_TOO_LOW_GEAR, "Too low, gear", 1.3f, 1}, {AUR_TOO_LOW_FLAPS, "Too low, flaps", 1.3f, 1},
};
/* The chimes this code makes when their file is missing or silent. */
static const struct { AurSample sample; int kind; } aural_chimes[] = {
    {AUR_CRC, CHIME_CRC}, {AUR_CCHORD, CHIME_CCHORD}, {AUR_TRIPLE_CLICK, CHIME_TRIPLE_CLICK}, {AUR_SEATBELT, CHIME_SEATBELT}, {AUR_CAVALRY, CHIME_CAVALRY},
};
/* The pack's recordings, taken before ours. Its weak chime comes as loud as our own, its voices as loud as they can without
 * clipping, and always so: the pack's own volume changes with the engines. */
static const struct { AurSample sample; const char *event; float volume; } aural_pack_events[] = {
    {AUR_SINGLE_CHIME, "mastercaution", 3.0f}, {AUR_TRAFFIC, "traffic_traffic", 1.45f},
    {AUR_TOO_LOW_GEAR, "aural_too_low_gear", 1.6f}, {AUR_TOO_LOW_FLAPS, "aural_too_low_flaps", 1.25f},
    {AUR_AUTOBRAKE_OFF, "autobrake_off", 1.0f},
};

/* Channel slots: 0 = the voice, 1 + i = one-shot sample i, 1 + AUR_COUNT + i = loop of sample i. */
#define AUR_SLOTS (1 + 2 * AUR_COUNT)
#define AUR_VOICE_SLOT 0
#define AUR_SHOT_SLOT(i) (1 + (i))
#define AUR_LOOP_SLOT(i) (1 + AUR_COUNT + (i))

static struct {
    Aurals core;
    AuralSample sample[AUR_COUNT];
    AuralSample pull_up_old;     /* EFB choice "old A380" (a380x_efb_gpws_voice); sample[AUR_PULL_UP] is the new */
    int pull_up_playing_old;     /* which recording the running PULL UP loop uses */
    XPLMCommandRef gpws_voice_toggle;
    int loaded;
    FMOD_CHANNEL *channel[AUR_SLOTS];
    unsigned generation[AUR_SLOTS];   /* a completion callback only clears the play it belongs to */
    XPLMDataRef tla[4], stall_raw, tcas_message, ground_speed;
    Gpws gpws;                        /* the amber GPWS alerts */
    int last_tcas_message, glideslope_loud;
    unsigned chimes;                  /* fwsa_fws.single_chimes, as far as heard */
    double settle;                    /* s without a chime after a load: the simulator takes the autothrust off, values jump */
    int pack;                         /* the sample lengths were taken with the FlyByWire pack there and on (aural_pack) */
    int stand_ins;                    /* samples that X-Plane or this code gives in place of a file of ours */
    int audible;
    unsigned settings, ra_off;        /* the flyPad's settings as last read; heights switched off there */
} aur;

static int aural_parse_wav(AuralSample *s, const unsigned char *b, size_t n)
{
    unsigned bytes = 0, i;
    memset(s, 0, sizeof(*s));
    if (!aurals_parse_wav(b, n, &s->data, &bytes, &s->rate)) return 0;
    for (i = 0; i < bytes / 2 && s->data[i] > -1000 && s->data[i] < 1000; ++i) {}
    if (i == bytes / 2) { free(s->data); memset(s, 0, sizeof(*s)); return 0; }   /* silent: the public aircraft's place holder */
    s->bytes = bytes;
    return 1;
}

/* A whole small file; the caller frees it. */
static unsigned char *aural_read(const char *path, size_t *length)
{
    unsigned char *b = NULL;
    FILE *f = fopen(path, "rb");
    long n;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 44 && n <= 2000000 && fseek(f, 0, SEEK_SET) == 0 && (b = (unsigned char *)malloc((size_t)n))) {
        *length = (size_t)n;
        if (fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    }
    fclose(f);
    return b;
}

/* A looped voice of X-Plane as loud as ours, without its direct current (a knock at every start) and with a pause at its end. */
static void aural_shape(AuralSample *s, float gain, float pause)
{
    const unsigned n = s->bytes / 2, more = (unsigned)(pause * (float)s->rate);
    short *data = (short *)realloc(s->data, (n + more) * sizeof(short));
    double mean = 0.0;
    unsigned i;
    if (!data) return;
    for (i = 0; i < n; ++i) mean += data[i];
    mean /= n;
    for (i = 0; i < n; ++i) data[i] = (short)lrint((data[i] - mean) * gain);
    memset(data + n, 0, more * sizeof(short));
    s->data = data; s->bytes = (n + more) * (unsigned)sizeof(short);
}

/* The chimes from our own code and X-Plane's own alert voices: nothing of them is in the aircraft's folder. */
static int aural_make_alerts(void)
{
    char root[1024], path[1200];
    AuralSample *s = &aur.sample[AUR_SINGLE_CHIME];
    int made = 0;
    size_t i, n = 0;
    s->data = (short *)malloc(CHIME_SAMPLES * sizeof(short));
    if (s->data) { chime_single(s->data); s->bytes = CHIME_SAMPLES * (unsigned)sizeof(short); s->rate = CHIME_RATE; ++made; }
    root[0] = 0;
    XPLMGetSystemPath(root);
    for (i = 0; root[0] && i < ARRAY_LEN(aural_alert_files); ++i) {
        unsigned char *b;
        unsigned bytes = 0;
        s = &aur.sample[aural_alert_files[i].sample];
        if (s->data) continue;   /* our own */
        if (snprintf(path, sizeof(path), "%sResources/sounds/alert/%s", root, aural_alert_files[i].file) >= (int)sizeof(path)) continue;
        b = aural_read(path, &n);
        if (b && chime_read_voice(b, n, &s->data, &bytes, &s->rate)) {
            s->bytes = bytes; ++made;
            if (aural_alert_files[i].gain != 1.0f) aural_shape(s, aural_alert_files[i].gain, aural_alert_files[i].pause);
            aur.stand_ins += aural_files[aural_alert_files[i].sample].file != NULL;
        }
        free(b);
    }
    for (i = 0; i < ARRAY_LEN(aural_chimes); ++i) {
        s = &aur.sample[aural_chimes[i].sample];
        if (!s->data && (s->data = chime_make(aural_chimes[i].kind, &s->bytes, &s->rate)) != NULL) { ++made; ++aur.stand_ins; }
    }
    return made;
}

static int aural_load(AuralSample *s, const char *file)
{
    char root[1024], path[1200];
    unsigned char *buffer;
    FILE *f;
    long length;
    int i, ok = 0;
    memset(s, 0, sizeof(*s));
    if (!file) return 0;
    root[0] = 0;
    XPLMGetPluginInfo(XPLMGetMyID(), NULL, root, NULL, NULL);
    for (i = 0; i < 2; ++i) { /* .../A380XAvionics/<platform>/A380XAvionics.xpl -> .../A380XAvionics */
        char *cut = strrchr(root, '/');
        if (!cut) cut = strrchr(root, '\\');
        if (!cut) return 0;
        *cut = 0;
    }
    if (snprintf(path, sizeof(path), "%s/sounds/cockpit/%s", root, file) >= (int)sizeof(path)) return 0;
    f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) == 0 && (length = ftell(f)) > 44 && length <= 2000000 && fseek(f, 0, SEEK_SET) == 0) {
        buffer = (unsigned char *)malloc((size_t)length);
        if (buffer && fread(buffer, 1, (size_t)length, f) == (size_t)length) ok = aural_parse_wav(s, buffer, (size_t)length);
        free(buffer);
    }
    fclose(f);
    return ok;
}

static void aural_done(void *refcon, FMOD_RESULT status)
{
    uintptr_t r = (uintptr_t)refcon;
    unsigned slot = (unsigned)(r & 0xffu), generation = (unsigned)(r >> 8);
    (void)status;
    if (slot < AUR_SLOTS && aur.generation[slot] == generation) aur.channel[slot] = NULL;
}

static void aural_stop(int slot)
{
    FMOD_CHANNEL *c = aur.channel[slot];
    aur.channel[slot] = NULL;
    aur.generation[slot] = (aur.generation[slot] + 1u) & 0xffffffu;   /* a late callback is ignored */
    a380x_sound_stop(c);
}

static void aural_stop_all(void)
{
    int slot;
    for (slot = 0; slot < AUR_SLOTS; ++slot) aural_stop(slot);
}

/* The recording of sample s: the pack's for the alerts it has, else ours; for PULL UP the EFB's choice. 0 = none. */
static int aural_source(int s, const void **data, uint32_t *bytes, int *channels, int *rate, float *volume)
{
    const AuralSample *x = &aur.sample[s];
    size_t i;
    for (i = 0; i < ARRAY_LEN(aural_pack_events); ++i)
        if ((int)aural_pack_events[i].sample == s && fbs_recording(aural_pack_events[i].event, data, bytes, channels, rate)) {
            *volume = aural_pack_events[i].volume;
            return 1;
        }
    if (s == AUR_PULL_UP && a380x_efb_gpws_voice() && aur.pull_up_old.data) x = &aur.pull_up_old;
    if (!x->data) return 0;
    *data = x->data; *bytes = x->bytes; *channels = 1; *rate = x->rate; *volume = aural_files[s].volume;
    return 1;
}

static int aural_pack(void) { return fbs_on() | fbs_pack_there() << 1; }
/* The row of aural_words for a sample without any recording, -1: nobody says it. */
static int aural_say(int s)
{
    int i = (int)ARRAY_LEN(aural_words);
    while (--i >= 0 && ((int)aural_words[i].sample != s || (aural_words[i].without_pack && fbs_pack_there()))) {}
    return i;
}

static void aural_start(int s, int loop, int slot)
{
    const void *data;
    uint32_t bytes;
    int channels, rate;
    float volume;
    aural_stop(slot);
    if (!aural_source(s, &data, &bytes, &channels, &rate, &volume)) {
        const int say = aural_say(s);
        if (say >= 0) XPLMSpeakString(aural_words[say].words);
        return;
    }
    if (s == AUR_PULL_UP) aur.pull_up_playing_old = data == (const void *)aur.pull_up_old.data;
    if (s == AUR_GLIDESLOPE && !aur.glideslope_loud) volume *= 0.5f;
    aur.channel[slot] = a380x_sound_play(data, bytes, rate, channels, loop, aural_done,
                                         (void *)(((uintptr_t)aur.generation[slot] << 8) | (uintptr_t)slot));
    if (aur.channel[slot]) XPLMSetAudioVolume(aur.channel[slot], volume);
}

/* The crew hears the cockpit loudspeakers only with the camera in the cockpit. */
static int aural_cockpit_view(void)
{
    /* Inside view with the camera within 4 m of the pilot's eye point: the flight deck, not the cabin
     * (cockpit_sound_world measures that distance for inside views). */
    static const float eye[3] = {0.0f, 0.0f, 0.0f};
    FMOD_VECTOR at;
    if (!cockpit_sound_allowed() || cockpit_sound_value(CS_VIEW_EXTERNAL) != 0.0) return 0;
    return cockpit_sound_world(eye, &at);
}

/* MASTER WARNING: the FWS CRC, or the cavalry charge of an A/P OFF warning, replaces the
 * glareshield's synthetic tone. */
static int aurals_crc_covers(void)
{
    if (!fwsa_available() || !fwsa_fws.powered) return 0;
    return (aur.sample[AUR_CRC].data && fwsa_fws.aural_crc_active) ||
           (aur.sample[AUR_CAVALRY].data && fwsa_fws.out.aural_cavalry_charge);
}

/* L:A32NX_EGPWS_ALERT_1_DISCRETE_WORD_1: the amber GPWS text of the PFD, at most one bit (a380x_gpws.h). */
static unsigned aurals_gpws_word(void) { return aur.gpws.word; }

/* What can be asked for, and how long it lasts. */
static void aural_lengths(void)
{
    const void *data;
    uint32_t bytes;
    int i, channels, rate;
    float volume;
    for (i = 0; i < AUR_COUNT; ++i) {
        const int there = aural_source(i, &data, &bytes, &channels, &rate, &volume), say = there ? -1 : aural_say(i);
        aurals_set_length(&aur.core, (AurSample)i, there ? (double)bytes / 2.0 / channels / rate : say >= 0 ? aural_words[say].seconds : 0.0);
        aur.core.spoken[i] = say >= 0;
    }
    aur.pack = aural_pack();
}

/* A new aircraft, a new flight or a situation: nothing of before counts any more, and what is on already has been heard. */
static void aurals_reset(void)
{
    Aurals *a = &aur.core;
    aural_stop_all();
    aurals_init(a);
    a->prev_v1 = a->prev_cchord_once = a->prev_reversion = a->prev_downgrade = a->prev_autobrake_off = 1;
    aur.chimes = fwsa_fws.single_chimes;
    aur.settle = 3.0;
    gpws_reset(&aur.gpws);
    aur.last_tcas_message = 0;
    aural_lengths();
}

/* a380x/xp12/aurals/gpws_voice_toggle: switch the GPWS voice between the new and old A380 recordings
 * (same setting as the EFB Settings > Sounds selector). */
static int aurals_gpws_voice_command(XPLMCommandRef cmd, XPLMCommandPhase phase, void *refcon)
{
    (void)cmd; (void)refcon;
    if (phase == xplm_CommandBegin) a380x_efb_set_gpws_voice(!a380x_efb_gpws_voice());
    return 1;
}

static void aurals_start(void)
{
    char line[640], other[160] = "";
    int i;
    cockpit_sound_bind();
    if (!aur.gpws_voice_toggle) {
        aur.gpws_voice_toggle = XPLMCreateCommand("a380x/xp12/aurals/gpws_voice_toggle",
                                                  "A380X GPWS voice: new / old A380 recording");
        if (aur.gpws_voice_toggle) XPLMRegisterCommandHandler(aur.gpws_voice_toggle, aurals_gpws_voice_command, 1, NULL);
    }
    if (!aur.loaded) {
        for (i = 0; i < AUR_COUNT; ++i) aur.loaded += aural_load(&aur.sample[i], aural_files[i].file);
        aur.loaded += aural_make_alerts();
        aural_load(&aur.pull_up_old, "pull_up_old.wav");
        if (aur.stand_ins) snprintf(other, sizeof(other), "; %d of them are X-Plane's own voices or chimes made by this plugin, the computer's voice "
                                    "says what is missing", aur.stand_ins);
        snprintf(line, sizeof(line), "A380X cockpit aurals: %d/%d samples loaded (interior bus, cockpit view only)%s%s%s\n",
                 aur.loaded, AUR_COUNT - 3, other,   /* TOO LOW GEAR / FLAPS, AUTO BRAKE OFF: only the FlyByWire pack has them */
                 aur.sample[AUR_TERRAIN_AHEAD].data ? "" : "; optional terrain_ahead.wav not installed (TAWS caution silent; without FlyByWire's "
                 "sound pack the computer's voice says it)",
                 aur.sample[AUR_SINK_RATE].data && aur.sample[AUR_GLIDESLOPE].data && aur.sample[AUR_TRAFFIC].data ? "" :
                 "; X-Plane's voices SINK RATE, GLIDESLOPE, TRAFFIC not all found (Resources/sounds/alert): without voice");
        XPLMDebugString(line);
    }
    aurals_reset();
}

static void aurals_stop(void)
{
    int i;
    aural_stop_all();
    for (i = 0; i < AUR_COUNT; ++i) { a380x_sound_free(aur.sample[i].data, aur.sample[i].data); memset(&aur.sample[i], 0, sizeof(aur.sample[i])); }
    a380x_sound_free(aur.pull_up_old.data, aur.pull_up_old.data); memset(&aur.pull_up_old, 0, sizeof(aur.pull_up_old));
    if (aur.gpws_voice_toggle) {
        XPLMUnregisterCommandHandler(aur.gpws_voice_toggle, aurals_gpws_voice_command, 1, NULL);
        aur.gpws_voice_toggle = NULL;
    }
    aur.loaded = aur.stand_ins = glare.chime = 0;
}

/* Settings > Aircraft Options / Pin Programs > Automatic Call Outs on the flyPad; nothing saved = every height. */
static void aurals_settings(void)
{
    unsigned revision = a380x_efb_settings_revision();
    if (revision == aur.settings) return;
    aur.settings = revision;
    aur.ra_off = aurals_ra_off(a380x_efb_setting("CONFIG_A380X_FWC_RADIO_AUTO_CALL_OUT_PINS", ""));
}

/* The amber GPWS alerts and TRAFFIC: which voice starts now. */
static void aurals_alerts(AurInputs *in)
{
    GpwsIn g;
    int message;
    memset(&g, 0, sizeof(g));
    g.dt = in->dt;
    g.powered = in->powered && cockpit_sound_value(CS_REPLAY) == 0.0;   /* after a replay it starts anew */
    g.on_ground = in->on_ground;
    g.ra_valid = in->ra_valid; g.ra_ft = in->ra_ft; g.vs_fpm = in->vs_fpm;
    g.cas_valid = in->cas_valid; g.cas_kt = in->cas_kt;
    g.go_around = a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_GOAROUND;
    g.approach = a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_APPROACH;
    g.landing_flaps = in->landing_flaps; g.gear_down = in->gear_down;
    g.gs_valid = refs.side[0].gs_valid; g.loc_valid = refs.side[0].loc_valid;
    g.gs_low_dots = -0.8 * refs.side[0].gs_dots;   /* 0.7 degrees are 2.5 dots of X-Plane's needle, 2 of the alert's */
    g.loc_dots = refs.side[0].loc_dots;
    g.off_course_deg = guidance_inputs.track_deg - guidance_inputs.ils[0].course_deg;
    g.sys_off = in->gpws_inhibit; g.gs_off = survh_state[SURV_GS_OFF] != 0; g.flap_off = survh_state[SURV_FLAP_OFF] != 0;
    g.red = in->stall || aur.core.port_stall || aur.core.gpws_mode_pull_up || in->taws_warning || in->taws_caution;
    gpws_update(&aur.gpws, &g);
    in->sink_rate = aur.gpws.voice == GPWS_SAY_SINK_RATE;
    in->glideslope = aur.gpws.voice == GPWS_SAY_GLIDESLOPE;
    in->too_low_gear = aur.gpws.voice == GPWS_SAY_LOW_GEAR;
    in->too_low_flaps = aur.gpws.voice == GPWS_SAY_LOW_FLAPS;
    if (in->glideslope) aur.glideslope_loud = aur.gpws.loud;
    /* X-Plane's TCAS says "traffic" (14); its own voice is silent in this aircraft (sounds/alert). Below 500 ft, where
     * others wait on the ground, there is no voice (FBW LegacyTcasComputer.ts). */
    if (!aur.tcas_message) aur.tcas_message = XPLMFindDataRef("sim/cockpit2/tcas/indicators/tcas_message");
    message = aur.tcas_message ? XPLMGetDatai(aur.tcas_message) : 0;
    in->traffic = message == 14 && aur.last_tcas_message != 14 && in->powered && !in->on_ground &&
                  !(in->ra_valid && in->ra_ft < 500.0) && survh_state[SURV_XPDR_AUTO] && survh_state[SURV_TCAS_LEVEL] > 0;
    aur.last_tcas_message = message;
}

static void aurals_update_frame(float dt)
{
    static const char *const tla_names[4] = {"a380x/xp12/thrust/tla_1", "a380x/xp12/thrust/tla_2",
                                             "a380x/xp12/thrust/tla_3", "a380x/xp12/thrust/tla_4"};
    AurInputs in;
    AurOutputs out;
    int i, audible;
    if (!aur.loaded) return;
    if (cockpit_sound_value(CS_PAUSED) != 0.0) {   /* no time goes by: a frozen gust does not grow into an alert, the texts stay */
        if (aur.audible) aural_stop_all();
        aurals_voice_silenced(&aur.core);
        aur.audible = 0;
        return;
    }
    if (aur.pack != aural_pack()) aural_lengths();
    aurals_settings();
    memset(&in, 0, sizeof(in));
    in.ra_off = aur.ra_off;
    for (i = 0; i < 4; ++i) {
        if (!aur.tla[i]) aur.tla[i] = XPLMFindDataRef(tla_names[i]);
        if (aur.tla[i] && XPLMGetDataf(aur.tla[i]) > 2.0f) in.thrust_above_idle = 1;
    }
    in.dt = dt;
    if (!aur.ground_speed) aur.ground_speed = XPLMFindDataRef("sim/time/ground_speed");
    in.time_rate = fmax(1.0, adirs_raw[AR_SPEED] ? XPLMGetDataf(adirs_raw[AR_SPEED]) : 1.0) *
                   fmax(1.0, aur.ground_speed ? XPLMGetDatai(aur.ground_speed) : 1.0);
    in.powered = fwsa_available() && fwsa_fws.powered;
    glare.chime = in.powered && aur.core.seconds[AUR_SINGLE_CHIME] > 0.0;   /* else the glareshield's two beeps, as before */
    in.ra_valid = refs.side[0].radio_altitude_valid; in.ra_ft = refs.side[0].radio_altitude_value;
    in.on_ground = refs.on_ground && XPLMGetDatai(refs.on_ground) != 0;
    in.baro_valid = refs.side[0].altitude_valid; in.baro_ft = refs.side[0].altitude_value;
    in.dh_valid = fmsa_fms.out.dh_valid; in.dh_ft = fmsa_fms.out.dh_ft;
    in.mda_valid = fmsa_fms.out.mda_valid; in.mda_ft = fmsa_fms.out.mda_ft;
    in.ap_engaged = guidance.ap1 || guidance.ap2;
    in.crc = fwsa_fws.aural_crc_active;
    in.cchord_once = fwsa_fws.out.aural_cchord_once; in.cchord_cont = fwsa_fws.out.aural_cchord_cont;
    in.v1 = fwsa_fws.out.aural_v1; in.stall = fwsa_fws.out.stall_warning;
    in.cavalry = fwsa_fws.out.aural_cavalry_charge;
    if (!aur.stall_raw) aur.stall_raw = XPLMFindDataRef("sim/cockpit2/annunciators/stall_warning");
    in.aoa_stall_warning = aur.stall_raw && XPLMGetDatai(aur.stall_raw) != 0;
    in.cas_valid = guidance_inputs.airdata_valid; in.cas_kt = guidance_inputs.ias_knots;
    in.vsw_kt = pfd_guidance.stall_warning_knots;
    in.vs_fpm = guidance_inputs.vertical_speed_fpm;
    in.landing_flaps = pfd_guidance.flap_handle_index >= 3; in.gear_down = pfd_guidance.gear_down;
    in.on_ils = refs.side[0].loc_valid && refs.side[0].gs_valid && fabs(refs.side[0].loc_dots) < 2.0 && fabs(refs.side[0].gs_dots) < 2.0;
    in.mode_reversion = guidance.mode_reversion;
    in.capability_downgrade = guidance.land.capability_downgrade;
    in.seatbelt_valid = 1; in.seatbelt_sign = fwsa.in.seat_belts_on;   /* the sign: AUTO switches it as well */
    in.time_marker = fmsa_time_marker_pulse;   /* FMS TIME MARKER reached with the aural option */
    fmsa_time_marker_pulse = 0;
    /* TAWS look-ahead (a380x_terrain_adapter.inc, previous frame): warning = PULL UP loop, caution =
     * optional TERRAIN AHEAD; GPWS OFF, its system OFF, or a replay (at any speed, also backwards) inhibits the
     * GPWS modes and the amber alerts. */
    in.taws_warning = nd_data.taws_warning;
    in.taws_caution = nd_data.taws_caution && !nd_data.taws_warning;
    in.gpws_inhibit = survh_state[SURV_GPWS_OFF] != 0 || survh_state[SURV_WXR_TAWS_SYS] == 0 || cockpit_sound_value(CS_REPLAY) != 0.0;
    /* One chime for each time the 2 s after a new caution began, also when they began in a pause, unless MASTER CAUT was
     * pressed in it. Not aural_single_chime: that one falls and rises again when MASTER CAUT is pressed in the 2 s, which
     * would be a second chime for the same caution. */
    aur.settle = fmax(0.0, aur.settle - fmin(dt, 0.1));   /* the first frame after a load is a long one */
    in.single_chime = fwsa_fws.single_chimes != aur.chimes && aur.settle <= 0.0 &&
                      (fwsa_fws.single_chime_timer > 0.0 || fwsa_fws.master_caution);
    aur.chimes = fwsa_fws.single_chimes;
    in.autobrake_off = fwsa_fws.sig.autobrake_off_memo;
    aurals_alerts(&in);
    aurals_update(&aur.core, &in, &out);
    nd_data.gpws_pull_up = aur.core.gpws_mode_pull_up;

    audible = aural_cockpit_view();
    if (!audible) {
        /* Outside the cockpit, paused or in replay: silence; nothing is replayed later. */
        if (aur.audible) aural_stop_all();
        aurals_voice_silenced(&aur.core);
        aur.audible = 0;
        return;
    }
    aur.audible = 1;
    if (out.stop_voice) aural_stop(AUR_VOICE_SLOT);
    for (i = 0; i < AUR_COUNT; ++i) {
        if (out.start[i]) aural_start(i, 0, aurals_is_voice((AurSample)i) ? AUR_VOICE_SLOT : AUR_SHOT_SLOT(i));
        if (i == AUR_PULL_UP && out.loop[i] && aur.channel[AUR_LOOP_SLOT(i)] &&
            aur.pull_up_playing_old != (a380x_efb_gpws_voice() && aur.pull_up_old.data != NULL))
            aural_stop(AUR_LOOP_SLOT(i));   /* the EFB switched the recording: restart with the new choice */
        if (out.loop[i] && !aur.channel[AUR_LOOP_SLOT(i)]) aural_start(i, 1, AUR_LOOP_SLOT(i));
        else if (!out.loop[i] && aur.channel[AUR_LOOP_SLOT(i)]) aural_stop(AUR_LOOP_SLOT(i));
    }
}
