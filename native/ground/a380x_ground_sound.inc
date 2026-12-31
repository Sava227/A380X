/* SPDX-License-Identifier: GPL-3.0-or-later
 * The sounds of the ground vehicles and of the upper bridge: the X-Plane side of a380x_ground_synth.h, included by A380XGround.c.
 *
 * show() and up_frame() tell what they draw (gys_vehicle, gys_bridge); gys_frame() lets the loudest of it be heard. What is not drawn is not told, so a replay, a cancelled
 * service or a vehicle that has left fades out without another word. Before the first vehicle or bridge is drawn nothing is computed; then one thread computes all sounds
 * once, and no picture waits for it. Only the main thread calls X-Plane.
 *
 * X-Plane's sound functions are looked up by name. An X-Plane without them still loads this plugin and stays silent. They play on the bus of the aircraft's outside sounds:
 * the pilot's volume for these, and the walls of the cockpit as the aircraft's sound bank has them, act on them too. The direction is X-Plane's own 3D sound; the distance is
 * taken off here, because no document says how X-Plane does it: one of FMOD's ways would leave a truck 40 m away as loud as one beside the listener. */
#include "a380x_ground_synth.h"
#include "XPLMSound.h"
#include <stdatomic.h>
#if !IBM
#include <dlfcn.h>
#include <pthread.h>
#endif

/* ---- X-Plane's functions, and those of its FMOD ------------------------------------------------------------------------------------------------ */
static struct {
    __typeof__(XPLMPlayPCMOnBus) *play;
    __typeof__(XPLMStopAudio) *stop;
    __typeof__(XPLMSetAudioPosition) *place;
    __typeof__(XPLMSetAudioFadeDistance) *reach;
    __typeof__(XPLMSetAudioVolume) *volume;
    __typeof__(XPLMSetAudioPitch) *pitch;
    /* What XPLMPlayPCMOnBus returns is a channel of FMOD. These take one, by the names of FMOD's API reference; each may be missing */
    int (*doppler)(FMOD_CHANNEL *, float), (*ramp)(FMOD_CHANNEL *, int), (*seek)(FMOD_CHANNEL *, unsigned, unsigned), (*rate)(FMOD_CHANNEL *, float), (*rank)(FMOD_CHANNEL *, int),
        (*spread)(FMOD_CHANNEL *, float);
} gyx;
static void *gyx_fmod(const char *name)
{
    void *symbol = NULL;
#if IBM
    static const char *const file[2] = {"fmod.dll", "fmodL.dll"};      /* FMOD's own names: the library, and the one that logs */
    int i;
    for (i = 0; i < 2 && !symbol; ++i) {
        HMODULE library = GetModuleHandleA(file[i]);
        FARPROC proc = library ? GetProcAddress(library, name) : NULL;
        if (proc) memcpy(&symbol, &proc, sizeof(symbol));
    }
#else
    symbol = dlsym(RTLD_DEFAULT, name);
#endif
    return symbol;
}
static int gyx_find(void)
{
    static const struct { const char *name; void *slot; } need[] = {
        {"XPLMPlayPCMOnBus", &gyx.play}, {"XPLMStopAudio", &gyx.stop}, {"XPLMSetAudioPosition", &gyx.place}, {"XPLMSetAudioFadeDistance", &gyx.reach},
        {"XPLMSetAudioVolume", &gyx.volume}, {"XPLMSetAudioPitch", &gyx.pitch}, {"FMOD_Channel_Set3DDopplerLevel", &gyx.doppler},
        {"FMOD_Channel_SetVolumeRamp", &gyx.ramp}, {"FMOD_Channel_SetPosition", &gyx.seek}, {"FMOD_Channel_SetPitch", &gyx.rate}, {"FMOD_Channel_SetPriority", &gyx.rank},
        {"FMOD_Channel_Set3DSpread", &gyx.spread}};
    size_t i;
    for (i = 0; i < sizeof(need) / sizeof(need[0]); ++i) {
        void *symbol = i < 6 ? XPLMFindSymbol(need[i].name) : gyx_fmod(need[i].name);
        memcpy(need[i].slot, &symbol, sizeof(symbol));
        if (!symbol && i < 6) return 0;
    }
    return 1;
}

/* ---- The thread that computes ------------------------------------------------------------------------------------------------------------------ */
static struct {
    GySound sound[GY_SOUNDS];
    atomic_int stop, done;                                          /* done: 1 all are there, 2 there was no memory. Until then the thread owns `sound` */
    int runs;
#if IBM
    HANDLE thread;
#else
    pthread_t thread;
#endif
} gyw;
static void gyw_compute(void)
{
    GyBin *bins = (GyBin *)malloc(sizeof(GyBin) * GY_ROOM);
    float *room = (float *)malloc(sizeof(float) * GY_ROOM);
    int i, good = bins && room;
    for (i = 0; good && i < GY_SOUNDS && !atomic_load(&gyw.stop); ++i) good = gy_make(&gyw.sound[i], i, bins, room);
    free(bins); free(room);
    atomic_store_explicit(&gyw.done, good ? 1 : 2, memory_order_release);
}
#if IBM
static DWORD WINAPI gyw_run(LPVOID unused) { (void)unused; gyw_compute(); return 0; }
static int gyw_begin(void) { gyw.thread = CreateThread(NULL, 0, gyw_run, NULL, 0, NULL); return gyw.thread != NULL; }
static void gyw_wait(void) { WaitForSingleObject(gyw.thread, INFINITE); CloseHandle(gyw.thread); }
#else
static void *gyw_run(void *unused) { (void)unused; gyw_compute(); return NULL; }
static int gyw_begin(void) { return pthread_create(&gyw.thread, NULL, gyw_run, NULL) == 0; }
static void gyw_wait(void) { pthread_join(gyw.thread, NULL); }
#endif
static void gyw_end(void) { if (gyw.runs) gyw_wait(); gyw.runs = 0; }
static void gyw_free(void)
{
    int i;
    atomic_store(&gyw.stop, 1);                                     /* it looks after every sound: some hundredths of a second at most */
    gyw_end();
    for (i = 0; i < GY_SOUNDS; ++i) free(gyw.sound[i].pcm);
    memset(gyw.sound, 0, sizeof(gyw.sound));
    atomic_store(&gyw.stop, 0); atomic_store(&gyw.done, 0);
}

/* ---- State --------------------------------------------------------------------------------------------------------------------------------------- */
enum { GYS_DRIVE = GS_VEHICLES, GYS_CAB, GYS_SOURCES, GYS_LOOPS = GYS_SOURCES * GY_LAYERS, GYS_ONCE = 2, GYS_VOICES = GYS_LOOPS + GYS_ONCE };
enum { GYS_MOST = 6, GYS_STARTS = 2, GYS_CALM = 20, GYS_PRIORITY = 210 };      /* loops at once; new ones in a frame; tries to end the Doppler; FMOD: 0 most, 128 usual, 256 least important */
#define GYS_WIDE_DEG 120.0f                                         /* a truck beside the listener reaches his other ear too: 7 dB less, X-Plane's own 3 to 6 */
enum { GYS_STOLEN = 3, GYS_NO_CHANNEL = 30 };                       /* FMOD's answers for a channel that is gone */
#define GYS_SWELL_S 0.12f                                           /* a level follows with this lag: no step, no click .. */
#define GYS_VIEW_S 0.03f                                            /* .. but at once for a moment after a change between inside and outside, and in a pause */
#define GYS_DEAF_S 0.5f                                             /* X-Plane refused a sound: nothing is tried for so long .. */
#define GYS_WAIT_S 2.0f                                             /* .. and this one not for so long */
#define GYS_LOOK_S 2.0f                                             /* missing datarefs are looked for again */
#define GYS_BRIDGE_DB 5.0f                                          /* the bridge is what one looks at while it moves: it gives way to a truck only when that is so much louder */
typedef struct { GyLayer what; FMOD_VECTOR at; } GysOnce;           /* a single sound and its place */
typedef struct {
    FMOD_CHANNEL *ch;
    uintptr_t me;                                                   /* the number of the sound it plays */
    int fresh, calm;
    float want, gain, volume, tuned, told, wait, age;               /* what its volume goes to, where it is, what X-Plane was told; pitch X-Plane was told; seconds */
    FMOD_VECTOR at;
    GysOnce once;                                                   /* single sounds only */
} GysVoice;
typedef struct { GyLayer layer[GY_LAYERS]; GyVehicle state; FMOD_VECTOR at; double x, z; unsigned seen; int alive; } GysSource;      /* seen: the frame it was drawn in; alive: its channels */
enum { GYR_X, GYR_Y, GYR_Z, GYR_OUTSIDE, GYR_PAUSED, GYR_ON, GYR_WINDOW_L, GYR_WINDOW_R, GYR_DOORS, GYR_VOLUME, GYR_COUNT };
static const char *const gyr_names[GYR_COUNT] = {
    "sim/graphics/view/view_x", "sim/graphics/view/view_y", "sim/graphics/view/view_z", "sim/graphics/view/view_is_external", "sim/time/paused", "sim/operation/sound/sound_on",
    "a380x/xp12/cockpit/captain_sliding_window", "a380x/xp12/cockpit/first_officer_sliding_window", "sim/flightmodel2/misc/door_open_ratio", "a380x/xp12/sound/exterior_volume"
};
enum { GYS_NOT_ASKED, GYS_COMPUTES, GYS_PLAYS, GYS_OFF };
static struct {
    int phase, drawn, audible, alive, onces;                        /* drawn, audible: something that can sound was drawn in this frame, something that does; alive: channels */
    unsigned frame;
    GysSource source[GYS_SOURCES];
    GysVoice voice[GYS_VOICES];                                     /* each layer of each source has its own, the single sounds come last */
    GyBridge bridge;
    GysOnce once[4];                                                /* asked for in this frame */
    XPLMDataRef refs[GYR_COUNT];
    float look, deaf, since_view, open, lift;                       /* lift: the flyPad's volume for outside, dB */
    double clock, ear[3];
    int outside;
    uint32_t dice;
} gys = {.frame = 2, .dice = 0x380u};
/* X-Plane tells the end of a sound once and does not say when: perhaps after the next one has begun, perhaps after this plugin was stopped. So each sound has a number that never
 * comes again, and as long as one of them is open the samples are X-Plane's too (gys_stop) */
enum { GYS_OPEN = 48 };
static struct { uintptr_t last, starting, open[GYS_OPEN]; int lost; } gyo;      /* starting: it is just being asked for; lost: there were more than the table takes */
static int gyo_count(void) { int i, n = gyo.lost; for (i = 0; i < GYS_OPEN; ++i) n += gyo.open[i] != 0; return n; }

/* ---- Voices ------------------------------------------------------------------------------------------------------------------------------------------ */
/* It plays no more, and X-Plane was not asked for that: a single one is over, a loop has no end and was taken away */
static void gys_lost(GysVoice *v)
{
    v->ch = NULL;
    if (v < &gys.voice[GYS_LOOPS]) { v->wait = GYS_WAIT_S; gys.deaf = GYS_DEAF_S; }
}
static void gys_ended(void *refcon, FMOD_RESULT status)
{
    const uintptr_t me = (uintptr_t)refcon;
    int i;
    (void)status;
    if (me == gyo.starting) gyo.starting = 0;                       /* its end is told before it began */
    for (i = 0; i < GYS_OPEN; ++i) if (gyo.open[i] == me) gyo.open[i] = 0;
    for (i = 0; i < GYS_VOICES; ++i) if (gys.voice[i].ch && gys.voice[i].me == me) gys_lost(&gys.voice[i]);
}
static void gys_drop(GysVoice *v)
{
    FMOD_CHANNEL *ch = v->ch;
    v->ch = NULL; v->gain = 0.0f;                                   /* first, because X-Plane may tell the end at once */
    if (ch) gyx.stop(ch);
}
static void gys_silence(void)
{
    int i;
    for (i = 0; i < GYS_VOICES; ++i) gys_drop(&gys.voice[i]);
    gys.alive = gys.onces = 0;
    ++gys.frame;                                                    /* what is drawn next is new: no vehicle brakes for having been out of sight */
}
static int gys_play(GysVoice *v, int sound, int loops)
{
    const GySound *s = &gyw.sound[sound];
    FMOD_CHANNEL *ch;
    int i;
    gys_drop(v);
    v->me = gyo.starting = ++gyo.last;
    ch = gyx.play(s->pcm, (uint32_t)s->frames * 2u, FMOD_SOUND_FORMAT_PCM16, s->rate, 1, loops, xplm_AudioExteriorAircraft, gys_ended, (void *)v->me);
    if (!ch || !gyo.starting) { v->wait = GYS_WAIT_S; gys.deaf = GYS_DEAF_S; gyo.starting = 0; return 0; }
    gyo.starting = 0;
    for (i = 0; i < GYS_OPEN && gyo.open[i]; ++i) {}
    if (i < GYS_OPEN) gyo.open[i] = v->me; else gyo.lost = 1;
    v->ch = ch; v->fresh = 1; v->calm = 0; v->volume = v->tuned = -1.0f; v->told = v->age = v->gain = 0.0f; v->at.x = NAN;
    if (gyx.rank) gyx.rank(v->ch, GYS_PRIORITY);                    /* when FMOD has too many sounds, a warning stays and a truck goes */
    if (loops && gyx.seek) gyx.seek(v->ch, (unsigned)(gy_random(&gys.dice) * (float)(s->frames - 1)), 2);      /* two of a kind do not run in step; 2: counted in samples */
    return 1;
}
/* Only what changed. The first volume of a loop is 0, without FMOD's glide: a new channel begins with 1 */
static void gys_send(GysVoice *v, const FMOD_VECTOR *at, float volume, float pitch, float dt)
{
    FMOD_VECTOR to = *at, still = {0.0f, 0.0f, 0.0f};
    FMOD_CHANNEL *ch = v->ch;
    int answer = 0;
    if (v->fresh && gyx.ramp) gyx.ramp(ch, 0);
    /* once a second in any case: when X-Plane has rebuilt its sound system and nobody told, the answer shows it */
    if (fabsf(volume - v->volume) > 0.004f * volume || (volume == 0.0f && v->volume != 0.0f) || (v->told += dt) > 1.0f) { v->volume = volume; v->told = 0.0f; answer = gyx.volume(ch, volume); }
    if (answer == GYS_STOLEN || answer == GYS_NO_CHANNEL || (v->fresh && answer)) { gys_lost(v); gyx.stop(ch); return; }      /* a new one begins as loud as it can if its volume is not taken */
    if (!(fabsf(to.x - v->at.x) + fabsf(to.y - v->at.y) + fabsf(to.z - v->at.z) < 0.02f)) { v->at = to; gyx.place(ch, &to, &still); }
    if (v->fresh) gyx.reach(ch, GY_REACH_M, 4.0f * GY_REACH_M);  /* nearer than the first of these FMOD takes nothing off */
    if (v->fresh && gyx.spread) gyx.spread(ch, GYS_WIDE_DEG);
    /* FMOD's own Doppler off: it needs a place first, and its answer is looked at. If it never agrees the sound stays: what stands at a stand hardly moves */
    if (v->calm < GYS_CALM) v->calm = !gyx.doppler || !gyx.doppler(ch, 0.0f) ? GYS_CALM : v->calm + 1;
    pitch = gy_limit(pitch, 0.25f, 3.0f);
    if (fabsf(pitch - v->tuned) > 0.001f * pitch) { v->tuned = pitch; if (gyx.rate) gyx.rate(ch, pitch); else gyx.pitch(ch, pitch); }
    if (v->fresh && gyx.ramp) gyx.ramp(ch, 1);
    v->fresh = 0;
}

/* ---- What is drawn ----------------------------------------------------------------------------------------------------------------------------------- */
static void gys_ask_once(const GyLayer *what, const FMOD_VECTOR *at)
{
    if (what->sound == GY_NONE || gys.onces >= 4) return;
    gys.once[gys.onces].what = *what; gys.once[gys.onces++].at = *at; gys.audible = 1;
}
static GysSource *gys_told(int i, double x, double y, double z, int *known)
{
    GysSource *s = &gys.source[i];
    int k;
    *known = s->seen + 1u == gys.frame;
    s->seen = gys.frame; gys.drawn = 1;
    s->at.x = (float)x; s->at.y = (float)y; s->at.z = (float)z;
    for (k = 0; k < GY_LAYERS; ++k) s->layer[k].db = GY_SILENT;
    return s;
}
static void gys_heard(const GysSource *s) { int k; for (k = 0; k < GY_LAYERS; ++k) if (s->layer[k].db > GY_SILENT) gys.audible = 1; }
static void gys_vehicle(int i, const GsView *w, double in, double out, double x, double y, double z, double dt)
{
    const GsVehicle *v = &gs_vehicles[i];
    GysSource *s;
    GyLayer once;
    double tow;
    int known;
    if (gys.phase == GYS_OFF || !gy_sounds(v->type) || !isfinite(x + y + z)) return;
    s = gys_told(i, x, y + 1.2, z, &known);
    s->state.known = known;
    tow = known && dt > 0.0 ? hypot(x - s->x, z - s->z) / dt : 0.0;
    gy_vehicle(&s->state, v, w, in, out, tow < 15.0 ? tow : 0.0, dt, s->layer, &once);      /* faster: X-Plane moved its origin */
    s->x = x; s->z = z;
    gys_heard(s); gys_ask_once(&once, &s->at);
}
static void gys_bridge(double way, double left, double right, double legs, double canopy, int lamps, const double drive[3], const double cab[3], double dt)
{
    GysSource *s;
    GyLayer once;
    int known;
    if (gys.phase == GYS_OFF || !isfinite(drive[0] + drive[1] + drive[2] + cab[0] + cab[1] + cab[2])) return;
    s = gys_told(GYS_DRIVE, drive[0], drive[1] + 1.0, drive[2], &known);
    gys.bridge.known = known;
    gy_bridge(&gys.bridge, way, left, right, legs, canopy, lamps, dt, s->layer, &once);
    gys_heard(s);
    s = gys_told(GYS_CAB, cab[0], cab[1] + 1.2, cab[2], &known);
    gy_canopy(&gys.bridge, &s->layer[0]);
    gys_heard(s); gys_ask_once(&once, &s->at);
}

/* ---- Where the listener is --------------------------------------------------------------------------------------------------------------------------- */
static float gyr(int i, float else_) { const float v = gys.refs[i] ? XPLMGetDataf(gys.refs[i]) : else_; return isfinite(v) ? v : else_; }
/* 0: nobody can hear: a pause, the sound is off, no camera */
static int gys_listen(double dt)
{
    float door[2] = {0.0f, 0.0f}, at[3], open, slider;
    int i, outside;
    if ((gys.look -= (float)dt) <= 0.0f) {
        gys.look = GYS_LOOK_S;
        for (i = 0; i < GYR_COUNT; ++i) if (!gys.refs[i]) gys.refs[i] = XPLMFindDataRef(gyr_names[i]);
    }
    for (i = 0; i < 3; ++i) { at[i] = gys.refs[GYR_X + i] ? XPLMGetDataf(gys.refs[GYR_X + i]) : NAN; if (!isfinite(at[i])) return 0; }
    for (i = 0; i < 3; ++i) gys.ear[i] = (double)at[i];             /* what fades out does it where the camera was last */
    if ((gys.refs[GYR_PAUSED] && XPLMGetDatai(gys.refs[GYR_PAUSED])) || (gys.refs[GYR_ON] && !XPLMGetDatai(gys.refs[GYR_ON]))) return 0;
    outside = gys.refs[GYR_OUTSIDE] && XPLMGetDatai(gys.refs[GYR_OUTSIDE]);
    /* a cockpit or a door that is open lets more in: a door is farther from the pilots than their windows */
    open = fmaxf(gyr(GYR_WINDOW_L, 0.0f), gyr(GYR_WINDOW_R, 0.0f));
    if (gys.refs[GYR_DOORS] && XPLMGetDatavf(gys.refs[GYR_DOORS], door, 0, 2) == 2) open = fmaxf(open, 0.6f * fmaxf(door[0], door[1]));
    gys.open = gy_follow(gys.open, gy_limit(open, 0.0f, 1.0f), (float)dt, 0.3f);
    /* the flyPad's slider for everything outside, -50 to 50, on FlyByWire's own scale */
    slider = gy_limit(gyr(GYR_VOLUME, 0.0f), -50.0f, 50.0f) / 50.0f;
    gys.lift = gy_db(1.0f + (slider < 0.0f ? 0.748811f : 0.369043f) * slider);
    gys.since_view = outside != gys.outside ? 0.0f : gys.since_view + (float)dt;
    gys.outside = outside;
    return 1;
}
/* A free camera may leave the fuselage without X-Plane calling the view an outside one */
static int gys_aboard(void)
{
    const double dx = gys.ear[0] - aircraft.at.x, dy = gys.ear[1] - aircraft.at.y, dz = gys.ear[2] - aircraft.at.z, h = aircraft.at.psi * GS_RAD;
    const double ahead = sin(h) * dx - cos(h) * dz, right = cos(h) * dx + sin(h) * dz;
    return !gys.outside && fabs(right) < 5.0 && ahead > -50.0 && ahead < 45.0 && dy > -7.0 && dy < 10.0;
}

/* ---- One frame ------------------------------------------------------------------------------------------------------------------------------------------- */
static void gys_log(const char *what) { XPLMDebugString("A380X ground equipment: "); XPLMDebugString(what); XPLMDebugString("\n"); }
/* The first vehicle or bridge is there: the functions, then the thread. 1 when the sounds can be played */
static int gys_ready(void)
{
    int done;
    if (gys.phase == GYS_NOT_ASKED) {
        gys.phase = GYS_OFF;
        if (!gyx_find()) gys_log("no sounds: this X-Plane has no functions for them");
        else if (atomic_load(&gyw.done) != 1 && !(gyw.runs = gyw_begin())) gys_log("no sounds: no thread to compute them");      /* 1: gys_stop had to keep them */
        else gys.phase = GYS_COMPUTES;
    }
    if (gys.phase == GYS_COMPUTES && (done = atomic_load_explicit(&gyw.done, memory_order_acquire)) != 0) {
        gyw_end();
        gys.phase = done == 1 ? GYS_PLAYS : GYS_OFF;
        if (done != 1) { gyw_free(); gys_log("no sounds: not enough memory to compute them"); }
    }
    return gys.phase == GYS_PLAYS;
}
static float gys_metres(const FMOD_VECTOR *at) { const double x = at->x - gys.ear[0], y = at->y - gys.ear[1], z = at->z - gys.ear[2]; return (float)sqrt(x * x + y * y + z * z); }
/* Volume of a sound of `db` dB(A) at 7 m, there; the bus takes off what it takes */
static float gys_volume(int sound, float db, float wall) { return gy_limit(gy_amp(db + wall + gys.lift - GY_FULL_DB - gyw.sound[sound].level), 0.0f, 2.0f); }
/* What all that plays is together at the camera, as it is sent: not as it should be, for what fades out is still there */
static struct { double power, peaks; } gysum;
static void gysum_add(int sound, float volume)
{
    const double p = (double)volume * volume * (gys.outside ? 1.0 : pow(10.0, 0.1 * GY_BUS_DB));
    gysum.peaks += p; gysum.power += p * pow(10.0, 0.1 * gyw.sound[sound].level);
}
static float gys_ceiling(void) { return gysum.power > 1e-12 ? fminf(1.0f, fminf(gy_amp(GY_TOP_DB) / (float)sqrt(gysum.power), GY_TOP_PEAK / (float)sqrt(gysum.peaks))) : 1.0f; }

/* ---- Single sounds ------------------------------------------------------------------------------------------------------------------------------- */
static float gys_once_volume(const GysOnce *o, int aboard)
{
    return gys_volume(o->what.sound, o->what.db, aboard ? gy_wall_db(o->what.sound, gys.open) : 0.0f) * gy_amp(gy_far_db(gys_metres(&o->at)));
}
static void gys_once_begin(int hears, int aboard)
{
    int i, k;
    for (i = 0; i < gys.onces && hears && gys.deaf <= 0.0f; ++i) {
        const GysOnce *o = &gys.once[i];
        for (k = GYS_LOOPS; k < GYS_VOICES && gys.voice[k].ch; ++k) {}
        if (k < GYS_VOICES && gy_db(gys_once_volume(o, aboard)) + gyw.sound[o->what.sound].level + (gys.outside ? 0.0f : GY_BUS_DB) > GY_START_DB && gys_play(&gys.voice[k], o->what.sound, 0)) gys.voice[k].once = *o;
    }
    gys.onces = 0;
    for (k = GYS_LOOPS; k < GYS_VOICES; ++k) if (gys.voice[k].ch) gysum_add(gys.voice[k].once.what.sound, hears ? gys_once_volume(&gys.voice[k].once, aboard) : 0.0f);
}
static void gys_once_send(int hears, int aboard, float ceiling, float dt)
{
    int k;
    for (k = GYS_LOOPS; k < GYS_VOICES; ++k) {
        GysVoice *v = &gys.voice[k];
        if (!v->ch) continue;
        if (((v->age += dt) > 3.0f) || (!hears && v->volume == 0.0f)) { gys_drop(v); continue; }      /* they last less than a second */
        gys_send(v, &v->once.at, hears ? gys_once_volume(&v->once, aboard) * ceiling : 0.0f, v->once.what.pitch, dt);
        ++gys.alive;
    }
}
/* 1 = something sounds: call again in the next frame */
static int gys_frame(double since, int replay)
{
    GysVoice *list[GYS_LOOPS];
    float ear[GYS_LOOPS], rank[GYS_LOOPS], want[GYS_LOOPS], far_[GYS_LOOPS], pitch[GYS_LOOPS], share, ceiling, dt = gy_limit((float)since, 0.0f, 0.25f);
    unsigned char plays[GYS_LOOPS], chosen[GYS_LOOPS];
    const unsigned now = gys.frame++;
    const int drawn = gys.drawn, audible = gys.audible;
    int i, k, n = 0, hears, aboard, starts, loops = 0;
    gys.drawn = gys.audible = 0;
    if (gys.phase == GYS_OFF || (!audible && !gys.alive && (gys.phase == GYS_PLAYS || !drawn))) { gys.onces = 0; return 0; }
    if (!gys_ready()) { gys.onces = 0; return audible; }
    hears = gys_listen(dt) && !replay; aboard = hears && gys_aboard();
    gys.clock += dt;
    if (gys.deaf > 0.0f) gys.deaf -= dt;
    share = dt / (dt + (hears && gys.since_view > 0.3f ? GYS_SWELL_S : GYS_VIEW_S));
    /* what there is to hear, and how loud it is at the camera */
    for (i = 0; i < GYS_SOURCES; ++i) {
        GysSource *s = &gys.source[i];
        const int here = hears && s->seen == now;
        float way, tone, level, wave;
        if (!here && !s->alive) continue;
        way = gy_far_db(gys_metres(&s->at));
        gy_tint(i, &tone, &level);
        wave = 1.0f + 0.004f * (float)sin(gys.clock * (0.71 + 0.017 * (i % 7)) + i) + 0.003f * (float)sin(gys.clock * 0.293 + 2.1 * i);      /* no engine holds its speed exactly */
        for (k = 0; k < GY_LAYERS; ++k) {
            const GyLayer *l = &s->layer[k];
            GysVoice *v = &gys.voice[i * GY_LAYERS + k];
            const int sings = here && l->db > GY_SILENT;
            float wall;
            if (v->wait > 0.0f) v->wait -= dt;
            if (!sings && !v->ch) continue;
            wall = aboard ? gy_wall_db(l->sound, gys.open) : 0.0f;
            list[n] = v; plays[n] = v->ch && v->want > 0.0f;
            ear[n] = sings ? l->db + level + wall + (gys.outside ? 0.0f : GY_BUS_DB) + gys.lift - GY_FULL_DB + way : GY_SILENT;
            rank[n] = ear[n] + (i < GS_VEHICLES ? 0.0f : GYS_BRIDGE_DB);
            want[n] = sings ? gys_volume(l->sound, l->db + level, wall) : 0.0f;
            far_[n] = gy_amp(way);
            pitch[n] = l->pitch * (i < GS_VEHICLES ? tone * (l->sound == GY_REVERSE ? 1.0f : wave) : 1.0f);
            loops += v->ch != NULL;
            ++n;
        }
        s->alive = 0;
    }
    gy_choose(rank, plays, n, GYS_MOST, chosen);
    /* new ones: the loudest first, and never more channels than allowed, those that fade counted */
    for (starts = 0; starts < GYS_STARTS && loops < GYS_MOST && gys.deaf <= 0.0f; ++starts) {
        int best = -1;
        for (i = 0; i < n; ++i) if (chosen[i] && !list[i]->ch && list[i]->wait <= 0.0f && (best < 0 || rank[i] > rank[best])) best = i;
        if (best < 0) break;
        k = (int)(list[best] - gys.voice);
        loops += gys_play(list[best], gys.source[k / GY_LAYERS].layer[k % GY_LAYERS].sound, 1);
    }
    gys.alive = 0; gysum.power = gysum.peaks = 0.0;
    for (i = 0; i < n; ++i) {
        GysVoice *v = list[i];
        if (!v->ch) { v->want = 0.0f; continue; }
        v->want = chosen[i] ? want[i] : 0.0f;
        if (!v->fresh) v->gain += (v->want - v->gain) * share;
        if (!(v->want > 0.0f) && v->gain < 0.0015f) {               /* silent first, stopped a frame later */
            if (v->volume == 0.0f) { gys_drop(v); continue; }
            v->gain = 0.0f;
        }
        k = (int)(v - gys.voice);
        gysum_add(gys.source[k / GY_LAYERS].layer[k % GY_LAYERS].sound, v->gain * far_[i]);
    }
    gys_once_begin(hears, aboard); ceiling = gys_ceiling();
    for (i = 0; i < n; ++i) if (list[i]->ch) {
        GysSource *s = &gys.source[(list[i] - gys.voice) / GY_LAYERS];
        gys_send(list[i], &s->at, list[i]->gain * far_[i] * ceiling, ear[i] > GY_SILENT ? pitch[i] : list[i]->tuned, dt);      /* distance and ceiling act at once: the camera may jump */
        ++s->alive; ++gys.alive;
    }
    gys_once_send(hears, aboard, ceiling, dt);
    return audible || gys.alive;
}

/* ---- Start and end --------------------------------------------------------------------------------------------------------------------------------------- */
/* A new flight or another aircraft: what plays ends at once, the datarefs are looked for again */
static void gys_reset(void) { gys_silence(); memset(gys.refs, 0, sizeof(gys.refs)); gys.look = 0.0f; }
static void gys_message(int message, void *param)
{
    if (message != XPLM_MSG_FMOD_BANK_UNLOADING || (intptr_t)param != xplm_MasterBank) return;
    gys_silence(); gys.deaf = GYS_WAIT_S;                           /* X-Plane takes its sound system down */
}
static void gys_stop(void)
{
    char line[120];
    int open;
    gys_silence();
    if ((open = gyo_count()) == 0) gyw_free();
    else { snprintf(line, sizeof(line), "X-Plane has not told the end of %d sounds, their samples stay in memory", open); gys_log(line); }
    memset(&gys, 0, sizeof(gys)); gys.frame = 2; gys.dice = 0x380u;
}
