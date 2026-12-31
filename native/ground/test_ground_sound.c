/* SPDX-License-Identifier: GPL-3.0-or-later
 * The sounds of the ground plugin against a mock of X-Plane's sound functions and of FMOD's: as strict as XPLMSound.h, and it plays what it is given (pitch, volume with FMOD's
 * glide, distance), so a scene at the stand is measured as it would be heard. What that header leaves open (when the end of a sound is told, how the distance is taken off) is
 * tried in every way. Then every way it can fail, and random episodes. X-Plane's other functions: test_ground_plugin.c.
 * test_ground_sound <folder for its files> [--episodes <n>] [--scene <folder>]: --scene prints the levels second by second and writes five wav files. */
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
/* what can be refused: memory, a thread, FMOD's names */
static int m_no_thread, m_no_fmod;
static atomic_int m_blocks, m_no_memory;                      /* memory in use; no_memory: from the n-th request on there is none */
static void *m_malloc(size_t n) { void *p = atomic_load(&m_no_memory) && atomic_fetch_sub(&m_no_memory, 1) <= 1 ? (atomic_store(&m_no_memory, 1), NULL) : malloc(n); if (p) atomic_fetch_add(&m_blocks, 1); return p; }
static void m_free(void *p) { if (p) atomic_fetch_sub(&m_blocks, 1); free(p); }
static int m_thread(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *r) { return m_no_thread ? EAGAIN : pthread_create(t, a, f, r); }
static void *m_dlsym(void *library, const char *name);
#include <dlfcn.h>
#define malloc m_malloc
#define free m_free
#define pthread_create m_thread
#define dlsym m_dlsym
#define main plugin_main
#include "test_ground_plugin.c"
#undef main
#undef malloc
#undef free
#undef pthread_create
#undef dlsym
#define CHECK_AT(c, ...) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) ", __FILE__, __LINE__, #c); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); if (++failures > 30) exit(1); } } while (0)

/* ---- X-Plane's sound ------------------------------------------------------------------------------------------------------------------------- */
enum { RATE = 24000, CHANNELS = 64, GLIDE = 256 };
typedef struct {
    int active, loop, started, given, ramp, placed, asked, priority, frames, rate, sound;
    int broken, owed, gone;                                              /* X-Plane ends it at the next refresh; it plays no more and its end has to be told; X-Plane forgot it */
    const int16_t *pcm;
    double at;
    float volume, heard, pitch, doppler, nearest, farthest, spread;
    FMOD_VECTOR pos;
    XPLMPCMComplete_f done;
    void *refcon;
} Channel;
static Channel channel[CHANNELS];
static pthread_t m_main;
static int s_plays, s_ends, s_tries, s_stops, s_abrupt;                  /* abrupt: the test expects loops to be stopped as they are */
static int s_refuses, s_refused = -1, s_doppler_no;                      /* 1: nothing plays, 2: and the end is told at once, 3: it begins and ends at the next refresh, 4: no channel, and that is told
                                                                            at the next refresh; one sound that never plays; so often FMOD keeps its Doppler */
static int s_late, s_rolloff, s_gone, s_count[GY_SOUNDS];                /* the end of a stopped sound is told 0: at once, 1: at the next refresh, 2: when the test says so; FMOD's inverse, linear, square one */
static volatile int s_mixed;
static int s_stuck;                                                      /* no volume is taken */
static float s_top_pitch;
static struct { float *x; int n, room; } take;                           /* what was heard, left and right in turn */
static double m_look;                                                    /* where the listener looks */
static int s_lookups;
#define MAIN() CHECK(pthread_equal(pthread_self(), m_main))
static Channel *live(FMOD_CHANNEL *p) { Channel *c = (Channel *)p; MAIN(); if (c < channel || c >= channel + CHANNELS || (!c->active && !c->gone)) { fprintf(stderr, "a sound that is over was used\n"); abort(); } return c; }
#define LIVE(p) Channel *c = live(p); if (c->gone) return (FMOD_RESULT)GYS_NO_CHANNEL
static void ended(Channel *c, int status) { c->active = c->owed = 0; ++s_ends; c->done(c->refcon, (FMOD_RESULT)status); }
static void tell(void) { int k; for (k = 0; k < CHANNELS; ++k) if (channel[k].owed) { s_mixed = channel[k].pcm[0] + channel[k].pcm[channel[k].frames - 1]; ended(&channel[k], channel[k].broken); } }      /* until now FMOD may read the samples */
static int owed(void) { int k, n = 0; for (k = 0; k < CHANNELS; ++k) n += channel[k].owed; return n; }
static void vanish(Channel *c) { c->active = 0; c->gone = 1; ++s_gone; }      /* X-Plane has built its sound system anew and told nobody */
static FMOD_CHANNEL *s_play(void *data, uint32_t bytes, FMOD_SOUND_FORMAT format, int rate, int channels, int loop, XPLMAudioBus bus, XPLMPCMComplete_f done, void *refcon)
{
    static int turn;
    int i, k;
    Channel *c;
    MAIN(); CHECK(!m_after); ++s_tries;
    for (i = 0; i < GY_SOUNDS && gyw.sound[i].pcm != data; ++i) {}
    CHECK(i < GY_SOUNDS && (int)bytes == gyw.sound[i].frames * 2 && rate == gyw.sound[i].rate && format == FMOD_SOUND_FORMAT_PCM16 && channels == 1 && bus == xplm_AudioExteriorAircraft && done);
    CHECK((i < GY_LOOPS) == (loop != 0));
    if (s_refuses == 1 || s_refuses == 2 || i == s_refused) { if (s_refuses != 1) done(refcon, (FMOD_RESULT)1); return NULL; }
    for (k = 0; k < CHANNELS && (channel[turn].active || channel[turn].owed); ++k) turn = (turn + 1) % CHANNELS;
    if (k == CHANNELS) { fprintf(stderr, "too many sounds\n"); abort(); }
    c = &channel[turn]; turn = (turn + 1) % CHANNELS;                    /* in turn: a stale pointer finds one that is over */
    memset(c, 0, sizeof(*c));
    c->active = c->ramp = 1; c->loop = loop; c->pcm = (const int16_t *)data; c->frames = (int)bytes / 2; c->rate = rate; c->sound = i; c->done = done; c->refcon = refcon;
    c->volume = c->pitch = c->doppler = 1.0f; c->priority = 128; c->broken = s_refuses >= 3;
    ++s_plays;
    if (s_refuses == 4) { c->active = 0; c->owed = 1; return NULL; }
    ++s_count[i];
    return (FMOD_CHANNEL *)c;
}
static FMOD_RESULT s_stop(FMOD_CHANNEL *p)
{
    LIVE(p);
    if (c->loop && c->started && !s_abrupt) CHECK_AT(c->heard < 0.0005f, "sound %d was cut at %.4f", c->sound, (double)c->heard);
    ++s_stops;
    if (s_late) { c->active = 0; c->owed = 1; } else ended(c, 0);
    return FMOD_OK;
}
static FMOD_RESULT s_place(FMOD_CHANNEL *p, FMOD_VECTOR *at, FMOD_VECTOR *speed) { LIVE(p); CHECK(isfinite(at->x) && isfinite(at->y) && isfinite(at->z) && speed && speed->x == 0.0f); c->pos = *at; c->placed = 1; return FMOD_OK; }
static FMOD_RESULT s_reach(FMOD_CHANNEL *p, float from, float to) { LIVE(p); CHECK(from > 0.0f && to > from && c->placed); c->nearest = from; c->farthest = to; return FMOD_OK; }
static FMOD_RESULT s_volume(FMOD_CHANNEL *p, float v)
{
    LIVE(p);
    CHECK_AT(isfinite(v) && v >= 0.0f && v <= 4.0f, "volume %f", (double)v);
    if (!c->given++) CHECK((m_no_fmod || !c->ramp) && (!c->loop || v == 0.0f));      /* a new one is at 1: gliding down from there would be heard */
    if (s_stuck) return (FMOD_RESULT)40;
    c->volume = v;
    return FMOD_OK;
}
static void pitched(Channel *c, float v) { CHECK_AT(isfinite(v) && v >= 0.25f && v <= 3.0f, "pitch %f", (double)v); c->pitch = v; if (v > s_top_pitch) s_top_pitch = v; }
static FMOD_RESULT s_pitch(FMOD_CHANNEL *p, float v) { LIVE(p); CHECK(m_no_fmod); pitched(c, v); return FMOD_OK; }
static int f_doppler(FMOD_CHANNEL *p, float v) { LIVE(p); CHECK(v == 0.0f); if (!c->placed || c->asked++ < s_doppler_no) return 40; c->doppler = v; return 0; }
static int f_ramp(FMOD_CHANNEL *p, int on) { LIVE(p); c->ramp = on; return 0; }
static int f_seek(FMOD_CHANNEL *p, unsigned at, unsigned unit) { LIVE(p); CHECK(unit == 2 && at < (unsigned)c->frames && !c->started); c->at = at; return 0; }
static int f_rate(FMOD_CHANNEL *p, float v) { LIVE(p); pitched(c, v); return 0; }
static int f_rank(FMOD_CHANNEL *p, int v) { LIVE(p); c->priority = v; return 0; }
static int f_spread(FMOD_CHANNEL *p, float v) { LIVE(p); CHECK(c->placed); c->spread = v; return 0; }
static void *found(const char *name, const char *const *names, void *const *what, int n) { int i; for (i = 0; i < n; ++i) if (!strcmp(name, names[i])) return what[i]; return NULL; }
#define FUNCTION(f) (void *)(intptr_t)(f)
static void *s_symbol(const char *name)
{
    static const char *const names[] = {"XPLMPlayPCMOnBus", "XPLMStopAudio", "XPLMSetAudioPosition", "XPLMSetAudioFadeDistance", "XPLMSetAudioVolume", "XPLMSetAudioPitch"};
    void *const what[] = {FUNCTION(s_play), FUNCTION(s_stop), FUNCTION(s_place), FUNCTION(s_reach), FUNCTION(s_volume), FUNCTION(s_pitch)};
    MAIN(); ++s_lookups;
    return found(name, names, what, 6);
}
static void *s_symbol_old(const char *name) { return strcmp(name, "XPLMSetAudioFadeDistance") ? s_symbol(name) : NULL; }      /* one of them is missing */
static void *m_dlsym(void *library, const char *name)
{
    static const char *const names[] = {"FMOD_Channel_Set3DDopplerLevel", "FMOD_Channel_SetVolumeRamp", "FMOD_Channel_SetPosition", "FMOD_Channel_SetPitch", "FMOD_Channel_SetPriority", "FMOD_Channel_Set3DSpread"};
    void *const what[] = {FUNCTION(f_doppler), FUNCTION(f_ramp), FUNCTION(f_seek), FUNCTION(f_rate), FUNCTION(f_rank), FUNCTION(f_spread)};
    (void)library;
    return m_no_fmod ? NULL : found(name, names, what, 6);
}
static float metres(const Channel *c) { const float x = c->pos.x - m_listen[GYR_X], y = c->pos.y - m_listen[GYR_Y], z = c->pos.z - m_listen[GYR_Z]; return sqrtf(x * x + y * y + z * z); }
static float near_(const Channel *c, float d)      /* what FMOD leaves of a sound that is so far away */
{
    const float part = (c->farthest - fminf(d, c->farthest)) / (c->farthest - c->nearest);
    return d <= c->nearest ? 1.0f : s_rolloff == 0 ? c->nearest / d : s_rolloff == 1 ? part : part * part;
}
/* X-Plane's refresh after every frame: what was asked for starts, `seconds` of it are heard */
static void refresh(double seconds)
{
    const int n = (int)(seconds * RATE + 0.5), sounds = take.x && take.n + n <= take.room;
    int k, i;
    if (sounds) memset(take.x + 2 * take.n, 0, sizeof(float) * 2 * (size_t)n);
    if (s_late < 2) tell();
    for (k = 0; k < CHANNELS; ++k) {
        Channel *c = &channel[k];
        double step;
        float to, right, left, far_;
        if (!c->active) continue;
        if (c->broken) { ended(c, 1); continue; }
        if (!c->started) { c->started = 1; c->heard = c->loop ? 0.0f : c->volume; CHECK(c->given && c->placed && c->nearest > 0.0f && c->ramp && (m_no_fmod || c->priority > 200)); }
        far_ = metres(c); to = isfinite(far_) ? c->volume * near_(c, far_) : 0.0f;
        if (m_listen[GYR_OUTSIDE] == 0.0f) to *= gy_amp(GY_BUS_DB);
        right = isfinite(far_) && far_ > 0.1f ? (float)(((c->pos.x - m_listen[GYR_X]) * cos(m_look * GS_RAD) + (c->pos.z - m_listen[GYR_Z]) * sin(m_look * GS_RAD)) / far_) * 0.7f : 0.0f;
        left = sqrtf(0.5f - 0.5f * right); right = sqrtf(0.5f + 0.5f * right);
        step = (double)c->rate * c->pitch / RATE;
        if (sounds) for (i = 0; i < n && c->active; ++i) {
            const int at = (int)c->at, next = at + 1 < c->frames ? at + 1 : c->loop ? 0 : at;
            const float part = (float)(c->at - at), g = i < GLIDE ? c->heard + (to - c->heard) * (float)i / GLIDE : to;
            const float v = g * ((float)c->pcm[at] + ((float)c->pcm[next] - (float)c->pcm[at]) * part) / 32768.0f;
            take.x[2 * (take.n + i)] += left * v; take.x[2 * (take.n + i) + 1] += right * v;
            c->at += step;
            if (c->at >= c->frames) { if (c->loop) c->at -= c->frames; else break; }
        } else { c->at += step * n; if (c->loop) c->at = fmod(c->at, c->frames); }
        c->heard = to;
        if (!c->loop && c->at >= c->frames) ended(c, 0);
    }
    if (sounds) take.n += n;
}
static int loops(void) { int k, n = 0; for (k = 0; k < CHANNELS; ++k) n += channel[k].active && channel[k].loop; return n; }
static int singles(void) { int k, n = 0; for (k = 0; k < CHANNELS; ++k) n += channel[k].active && !channel[k].loop; return n; }
static Channel *sounding(int sound) { int k; for (k = 0; k < CHANNELS; ++k) if (channel[k].active && channel[k].sound == sound && channel[k].heard > 0.0f) return &channel[k]; return NULL; }
/* Everything together at the listener, dB(A) under full scale */
static double peaks(void) { int k; double sum = 0.0; for (k = 0; k < CHANNELS; ++k) if (channel[k].active && channel[k].started) sum += (double)channel[k].heard * channel[k].heard; return sqrt(sum); }
static double together(void) { int k; double sum = 0.0; for (k = 0; k < CHANNELS; ++k) if (channel[k].active && channel[k].started) sum += pow(10.0, (gy_db(channel[k].heard) + gyw.sound[channel[k].sound].level) * 0.1); return 10.0 * log10(sum + 1e-20); }

/* ---- What A380XAvionics does ------------------------------------------------------------------------------------------------------------------ */
enum { CALL = 1, LEAVE, CANCEL };
static int a_does[GS_SERVICES], a_bridge, a_docks;                       /* a_bridge: the plan is there; docks: 1 it comes, 0 it goes */
static double a_t, a_lamps, a_time, a_since;
static UbPlan a_plan;
static UbDrive a_drive;
static UbTimes a_times;
static void avionics(double dt)
{
    int i;
    for (i = 0; i < GS_SERVICES; ++i) switch (a_does[i]) {
    case CALL: m_in[i] = (float)fmin(1.0, m_in[i] + dt / gs_services[i].in_s); break;
    case LEAVE: m_out[i] += (float)(dt / gs_services[i].out_s); if (m_out[i] >= 1.0f || m_in[i] <= 0.0f) { m_in[i] = m_out[i] = 0.0f; a_does[i] = 0; } break;
    case CANCEL: m_in[i] -= (float)(dt / gs_services[i].in_s); if (m_in[i] <= 0.0f) { m_in[i] = 0.0f; a_does[i] = 0; } break;
    }
    if (!a_bridge) return;
    if ((a_docks ? a_t < a_times.all : a_t > 0.0)) { a_lamps += dt; if (a_lamps > 2.0) a_t = ub_clamp(a_t + (a_docks ? dt : -dt), 0.0, a_times.all); } else a_lamps = 0.0;
    m_lamps = a_lamps > 0.0; m_way = (float)ub_progress(&a_times, a_t); m_canopy = (float)ub_canopy(&a_times, a_t);
}
/* One frame of X-Plane: the systems, our plugin when its time has come, the sound */
static void step(double dt, double rate)
{
    if (m_listen[GYR_PAUSED] == 0.0f && !m_replay) avionics(dt * rate);
    a_time += dt; a_since += dt;
    if (m_loop && (m_next < 0.0f || a_since >= (double)m_next)) { const int tries = s_tries; m_next = m_loop((float)a_since, 0, 0, NULL); a_since = 0.0; CHECK(s_tries - tries <= GYS_STARTS + GYS_ONCE); }
    follows();
    refresh(dt);
    CHECK_AT(loops() <= GYS_MOST && singles() <= GYS_ONCE, "%d loops, %d single ones", loops(), singles());
    CHECK_AT(together() < GY_TOP_DB + 0.6 && peaks() < GY_TOP_PEAK + 0.06, "%.1f dB(A), peaks %.2f", together(), peaks());
}
static void run(double seconds) { double t; for (t = 0.0; t < seconds; t += 0.02) step(0.02, 1.0); }
static void start(void) { char a[256], b[256], c[256]; m_loads = 0; m_log[0] = 0; m_next = 0.2f; a_since = 0.0; CHECK(XPluginStart(a, b, c) && XPluginEnable()); }
static int said(const char *what) { int n = 0; const char *p = m_log; while ((p = strstr(p, what)) != NULL) { ++n; ++p; } return n; }
static void off(void) { s_abrupt = 1; XPluginDisable(); s_abrupt = 0; CHECK(!loops() && !singles()); }
/* As long as the end of a sound is not told FMOD may read the samples: then they stay, and the next life of the plugin gives them back */
static void stop(void)
{
    int open;
    off(); open = owed(); XPluginStop();
    if (open) { CHECK_AT(atomic_load(&m_blocks) == GY_SOUNDS && said("has not told the end") == 1, "%d open, %d blocks", open, atomic_load(&m_blocks)); tell(); start(); XPluginDisable(); XPluginStop(); }
    CHECK_AT(s_plays == s_ends + s_gone && !m_objects && !m_instances && !m_accessors && !atomic_load(&m_blocks), "%d plays, %d ends, %d blocks", s_plays, s_ends, atomic_load(&m_blocks));
}
/* metres ahead of the reference point, to the left of the middle, above the apron */
static void listener(double ahead, double left, double up, int outside)
{
    const double h = m_psi * GS_RAD;
    m_listen[GYR_X] = (float)(m_x - m_shift + ahead * sin(h) - left * cos(h)); m_listen[GYR_Z] = (float)(m_z - ahead * cos(h) - left * sin(h)); m_listen[GYR_Y] = (float)(100.0 + up); m_listen[GYR_OUTSIDE] = (float)outside;
}
/* Nobody has called anything, everything works; the listener is ahead of the nose */
static void clean(void)
{
    memset(m_in, 0, sizeof(m_in)); memset(m_out, 0, sizeof(m_out)); memset(a_does, 0, sizeof(a_does)); memset(m_place, 0, sizeof(m_place)); memset(m_listen, 0, sizeof(m_listen));
    m_replay = m_upper = m_show = m_lamps = a_bridge = a_docks = s_refuses = s_doppler_no = m_no_fmod = m_no_thread = s_late = s_stuck = 0; s_refused = -1; a_t = a_lamps = 0.0; m_way = m_canopy = 0.0f; atomic_store(&m_no_memory, 0);
    m_x = 1000; m_y = 105.44; m_z = -2000; m_psi = 90; m_shift = m_slope = m_turn = m_round = 0; m_lat = 50; m_steer = 0; m_roof_x = 1e9; m_there = m_listens = 1; m_symbol = s_symbol;
    m_listen[GYR_ON] = 1.0f; listener(45, 0, 2, 1);
}
static void bridge_there(void)
{
    m_upper = m_show = a_bridge = 1; a_t = 0.0; anchor_here(); ub_plan_pack(&a_plan, 5, m_plan);
    s_abrupt = 1; frames(150); loads(); frames(2); s_abrupt = 0; CHECK(m_replay || bridge(0));      /* it looks for the plan every two seconds */
}
/* All sounds are computed; the objects are there */
static void computed(void)
{
    int i;
    for (i = 0; i < 20000 && gys.phase == GYS_COMPUTES; ++i) { step(0.02, 0.0); usleep(1000); }
    CHECK(gys.phase == GYS_PLAYS);
}
static void look(void) { int i; for (i = 0; i < 12; ++i) step(0.02, 0.0); loads(); for (i = 0; i < 12; ++i) step(0.02, 0.0); }      /* a plugin that rests looks five times a second */
static void service(int s) { m_in[s] = 1e-4f; a_does[s] = CALL; look(); }
static void connected(int s) { m_in[s] = 1.0f; look(); computed(); }
static void prepared(void) { connected(GS_GPU); m_in[GS_GPU] = 0.0f; run(2.0); CHECK(!loops()); }      /* the sounds are computed, nothing is there */

/* ---- Measuring -------------------------------------------------------------------------------------------------------------------------------------- */
static GyBin bins[65536];
/* Level of what was heard from sample `from` on, dB(A) under full scale */
static double level(int from, int n)
{
    static int16_t part[65536];
    double sum = 0.0;
    int side, i;
    if (from < 0) { n += from; from = 0; }
    if (from + n > take.n) n = take.n - from;
    if (n > 65536) n = 65536;
    if (n < 100) return -200.0;
    for (side = 0; side < 2; ++side) {
        for (i = 0; i < n; ++i) part[i] = (int16_t)lrintf(fmaxf(-1.0f, fminf(1.0f, take.x[2 * (from + i) + side])) * 32767.0f);
        sum += pow(10.0, gy_ear(part, n, RATE, n, bins, 65536) * 0.1);
    }
    return 10.0 * log10(sum + 1e-20);
}
static void record(double seconds) { take.n = 0; take.room = (int)(seconds * RATE) + RATE; take.x = (float *)realloc(take.x, sizeof(float) * 2 * (size_t)take.room); CHECK(take.x != NULL); }
static void wav(const char *folder, const char *name, double from, double seconds, float gain_db)
{
    char path[1300];
    const uint32_t n = (uint32_t)(seconds * RATE), bytes = n * 4u;
    uint32_t head[11] = {0x46464952u, 36u + bytes, 0x45564157u, 0x20746d66u, 16u, 0x00020001u, RATE, RATE * 4u, 0x00100004u, 0x61746164u, bytes}, i;
    int side, top = 0;
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", folder, name); f = fopen(path, "wb"); CHECK(f != NULL);
    if (!f) return;
    fwrite(head, 4, 11, f);
    for (i = 0; i < n; ++i) for (side = 0; side < 2; ++side) {
        const uint32_t at = (uint32_t)(from * RATE) + i, edge = i < n - 1 - i ? i : n - 1 - i;
        const float v = (int)at < take.n ? take.x[2 * at + (uint32_t)side] * gy_amp(gain_db) * fminf(1.0f, (float)edge / 1200.0f) : 0.0f;
        const int16_t s = (int16_t)lrintf(fmaxf(-1.0f, fminf(1.0f, v)) * 32767.0f);
        if (abs(s) > top) top = abs(s);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
    CHECK_AT(top < 32700, "%s is cut", name);
    printf("%s: %.0f s, %.0f dB louder than in the simulator, peak %.2f\n", name, seconds, (double)gain_db, top / 32768.0);
}
/* Shares of the octaves in what was heard, dB against all of it */
static void octaves(const char *what)
{
    static const double middle[9] = {31.5, 63, 125, 250, 500, 1000, 2000, 4000, 8000};
    double sum[9] = {0}, all = 0.0;
    int i, k, from, blocks = 0;
    for (from = 0; from + 32768 <= take.n; from += 32768, ++blocks) {
        for (i = 0; i < 32768; ++i) { bins[i].re = take.x[2 * (from + i)]; bins[i].im = take.x[2 * (from + i) + 1]; }
        gy_fft(bins, 32768);
        for (i = 1; i < 32768; ++i) { const double hz = (double)(i < 16384 ? i : 32768 - i) * RATE / 32768.0, p = (double)bins[i].re * bins[i].re + (double)bins[i].im * bins[i].im; all += p; for (k = 0; k < 9; ++k) if (hz >= middle[k] / 1.41421356 && hz < middle[k] * 1.41421356) sum[k] += p; }
    }
    printf("%-34s", what); for (k = 0; k < 9; ++k) printf("%6.1f", 10.0 * log10(sum[k] / (all + 1e-20) + 1e-12)); putchar('\n');
}

/* ---- One sound by itself against the public figures --------------------------------------------------------------------------------------------- */
/* From the plugin through the mock to the ear: 7 m from it the level is the one the table asks for */
static double alone(int s, int type, double away, double seconds, int rolloff)
{
    const MockInstance *v;
    double x, z, d;
    s_rolloff = rolloff; clean(); start(); connected(s); run(8.0);
    v = one(type, 0); CHECK(v != NULL); if (!v) return 0.0;
    x = v->at.x - (m_x - m_shift); z = v->at.z - m_z; d = hypot(x, z);      /* away from the aircraft, on the line through the vehicle */
    m_listen[GYR_X] = (float)(v->at.x + x / d * away); m_listen[GYR_Z] = (float)(v->at.z + z / d * away); m_listen[GYR_Y] = v->at.y + 1.2f;
    run(1.0); record(seconds); run(seconds);
    return level(0, take.n);
}
static void figures(int table)
{
    static const struct { int service, type; double metres, low, high; const char *what; } known[] = {
        {GS_GPU, GV_GPU, 7.0, 72.0, 80.0, "ground power unit at 7 m, the second one behind it; data sheets 72 to 75 dB(A), measured beside aircraft 77 to 83"},
        {GS_ACU, GV_ACU, 7.0, 75.0, 82.0, "air conditioning unit at 7 m; IATA AHM 910: no more than 85 dB(A) at 4.6 m, 81 at 7 m"},
        {GS_ASU, GV_ASU, 7.0, 80.0, 86.0, "air start unit at 7 m; portable diesel compressors 70 to 80 dB(A), four times their size"},
        {GS_BAGS, GV_LOADER, 7.0, 64.0, 72.0, "loader idling at 7 m, with what stands beside it"},
        {GS_TUG, GV_TUG, 7.0, 67.0, 72.0, "tug idling at 7 m"}};
    size_t i;
    for (i = 0; i < sizeof(known) / sizeof(known[0]); ++i) {
        const double got = alone(known[i].service, known[i].type, known[i].metres, 3.0, (int)i % 3) + GY_FULL_DB;
        CHECK_AT(got > known[i].low && got < known[i].high, "%.1f dB(A): %s", got, known[i].what);
        if (table) printf("%5.1f dB(A)  %s\n", got, known[i].what);
        stop();
    }
    /* half as loud at twice the distance, whichever way FMOD takes it off */
    for (i = 0; i < 3; ++i) {
        double got[2];
        int k;
        for (k = 0; k < 2; ++k) { got[k] = alone(GS_ACU, GV_ACU, 20.0 + 20.0 * k, 4.0, (int)i); stop(); }
        CHECK_AT(NEAR(got[0] - got[1], 6.0, 0.8) && NEAR(got[0] + GY_FULL_DB, 79.0 - 9.1, 1.6), "rolloff %d: %.1f dB(A) at 20 m, %.1f at 40 m", (int)i, got[0], got[1]);
    }
}

/* ---- The scene ----------------------------------------------------------------------------------------------------------------------------------------- */
/* 0 s: a ground power unit runs, the loaders are called; 3 s: the bridge begins to flash, 5 s: it moves; 41 s: it stands at the door. From four places */
static void scenes(const char *folder)
{
    static const struct { const char *what; double ahead, left, up; int outside; float window; double low, high; } place[] = {      /* the loudest second has to be between low and high */
        {"on the apron, 12 m left of the nose", 22, 15, 1.7, 1, 0, -36, -24}, {"terrace, 40 m ahead of the nose", 72, 14, 9, 1, 0, -50, -38},
        {"captain, windows shut", 29, 0.5, 7.9, 0, 0, -72, -54}, {"captain, side window open", 29, 0.5, 7.9, 0, 1, -60, -44}};
    double second[4][44], loudest[4];
    int k, t;
    for (k = 0; k < 4; ++k) {
        double top = -200.0;
        s_rolloff = k % 3; clean(); start(); bridge_there(); connected(GS_GPU); run(6.0);
        m_look = k < 2 ? 200 + 60 * k : 90; m_listen[GYR_WINDOW_L] = place[k].window; listener(place[k].ahead, place[k].left, place[k].up, place[k].outside); run(1.5);
        service(GS_BAGS); record(44.0);
        for (t = 0; t < 2200; ++t) { a_docks = t >= 150; step(0.02, 1.0); if (together() > top) top = together(); }
        for (loudest[k] = -200.0, t = 0; t < 44; ++t) { second[k][t] = level(t * RATE, RATE); if (second[k][t] > loudest[k]) loudest[k] = second[k][t]; }
        CHECK_AT(loudest[k] > place[k].low && loudest[k] < place[k].high && top < GY_TOP_DB + 0.1, "%s: loudest second %.1f dB(A)", place[k].what, loudest[k]);
        if (folder) { if (!k) puts("octaves of 31.5 Hz to 8 kHz, dB against the whole"); octaves(place[k].what); if (k == 1) wav(folder, "4 terrace - bridge, loaders, power unit.wav", 28, 9, 12); if (k == 3) wav(folder, "5 cockpit, side window open - power unit, bridge.wav", 30, 8, 24); }
        stop();
    }
    CHECK_AT(loudest[3] > loudest[2] + 6 && loudest[3] < loudest[2] + 14 && loudest[0] > loudest[1] + 6 && loudest[1] > loudest[3] - 1, "%.1f %.1f %.1f %.1f", loudest[0], loudest[1], loudest[2], loudest[3]);
    if (folder) { puts("dB(A) under full scale, second by second: apron, terrace, cockpit shut, window open"); for (t = 0; t < 44; ++t) printf("%3d s %7.1f %7.1f %7.1f %7.1f\n", t, second[0][t], second[1][t], second[2][t], second[3][t]); }
}

/* ---- Rules of the player ------------------------------------------------------------------------------------------------------------------------------- */
static void nothing_before_the_first(void)
{
    clean(); start(); run(5.0); CHECK(!s_tries && !s_lookups && gys.phase == GYS_NOT_ASKED && !atomic_load(&m_blocks) && m_next > 0.1f);
    m_in[GS_CHOCKS] = 1; look(); run(2.0); CHECK(m_instances > 0 && gys.phase == GYS_NOT_ASKED);      /* chocks and cones make no sound */
    m_in[GS_CHOCKS] = 0; connected(GS_GPU); run(6.0);
    CHECK(sounding(GY_GENERATOR) && said("A380X ground equipment:") == 1);                                              /* "ready", nothing else */
    CHECK(sounding(GY_GENERATOR)->doppler == 0.0f && sounding(GY_GENERATOR)->priority == GYS_PRIORITY && sounding(GY_GENERATOR)->spread == GYS_WIDE_DEG);
}
static void pauses(void)
{
    int n;
    m_listen[GYR_PAUSED] = 1; run(0.4); CHECK(!loops()); n = s_tries; run(3.0); CHECK(s_tries == n);
    m_listen[GYR_PAUSED] = 0; run(0.6); CHECK(sounding(GY_GENERATOR));
    m_listen[GYR_ON] = 0; run(0.4); CHECK(!loops()); m_listen[GYR_ON] = 1; run(0.6); CHECK(sounding(GY_GENERATOR));
    m_replay = 1; run(0.4); CHECK(!loops() && !m_instances); m_replay = 0; run(0.6); CHECK(sounding(GY_GENERATOR));
    /* the listener goes away and comes back; no camera at all */
    listener(3000, 0, 2, 1); run(1.0); CHECK(!loops()); listener(45, 0, 2, 1); run(0.6); CHECK(sounding(GY_GENERATOR));
    m_listen[GYR_X] = NAN; run(0.4); CHECK(!loops()); listener(45, 0, 2, 1); run(0.6); CHECK(sounding(GY_GENERATOR));
    m_listens = 0; s_abrupt = 1; XPluginReceiveMessage(0, XPLM_MSG_AIRPORT_LOADED, NULL); CHECK(!loops()); s_abrupt = 0; run(1.0); CHECK(!loops() && m_instances); m_listens = 1; run(2.6); CHECK(sounding(GY_GENERATOR));
}
static void jumps(void)
{
    /* another airport, the aircraft again, the plugin off and on: silent at once, nothing left behind, and it sounds again */
    s_abrupt = 1;
    XPluginReceiveMessage(0, XPLM_MSG_AIRPORT_LOADED, NULL); CHECK(!loops() && s_plays == s_ends); run(0.8); CHECK(sounding(GY_GENERATOR));
    XPluginReceiveMessage(0, XPLM_MSG_PLANE_LOADED, NULL); CHECK(!loops()); run(0.8); CHECK(sounding(GY_GENERATOR));
    off(); s_abrupt = 1; refresh(0.5); CHECK(XPluginEnable()); run(0.8); CHECK(sounding(GY_GENERATOR));
    XPluginReceiveMessage(0, XPLM_MSG_FMOD_BANK_UNLOADING, (void *)(intptr_t)1); CHECK(loops());                       /* only the bank of the radio */
    XPluginReceiveMessage(0, XPLM_MSG_FMOD_BANK_UNLOADING, (void *)(intptr_t)0); CHECK(!loops()); { const int n = s_tries; run(1.8); CHECK(s_tries == n); } run(1.0); CHECK(sounding(GY_GENERATOR));
    s_abrupt = 0;
    /* X-Plane takes one away: silence for a while, then it is there again */
    { Channel *c = sounding(GY_GENERATOR); const int n = s_plays; if (c) ended(c, 0); run(1.8); CHECK(s_plays == n); run(1.0); CHECK(s_plays == n + 1 && sounding(GY_GENERATOR)); }
    stop();
}
/* X-Plane's header promises that the end of a sound is told, not when */
static void late_ends(void)
{
    int n;
    /* off and on again before the old ends are told: they take no new sound away */
    clean(); start(); s_late = 1; connected(GS_GPU); connected(GS_ASU); run(6.0); off(); CHECK(owed() && XPluginEnable());
    n = s_plays; run(4.0); CHECK_AT(!owed() && sounding(GY_GENERATOR) && sounding(GY_STARTER) && s_plays - n == loops(), "%d of %d", loops(), s_plays - n);
    m_in[GS_GPU] = m_in[GS_ASU] = 0.0f; run(2.0); CHECK(!loops()); stop();
    /* stopped for good: the samples stay, the next life plays them, and an end of the life before takes none of its sounds away */
    clean(); start(); s_late = 2; connected(GS_GPU); run(6.0); off(); n = owed(); XPluginStop(); CHECK(n && atomic_load(&m_blocks) == GY_SOUNDS && said("has not told the end of") == 1);
    start(); connected(GS_GPU); CHECK(!gyw.runs); run(6.0); tell(); run(1.0); CHECK(loops() == n && sounding(GY_GENERATOR)); m_in[GS_GPU] = 0.0f; run(2.0); CHECK(!loops()); stop();
    /* more of them than the table takes */
    clean(); start(); s_late = 2; connected(GS_GPU); while (owed() <= GYS_OPEN) { run(0.3); off(); CHECK(XPluginEnable()); }
    tell(); off(); XPluginStop(); CHECK(atomic_load(&m_blocks) == GY_SOUNDS); gyo.lost = 0; start(); stop();
    /* X-Plane forgets one without a word: missed within a second, and begun again */
    clean(); start(); connected(GS_ASU); run(6.0);
    { Channel *c = sounding(GY_STARTER); const Channel was = c ? *c : channel[0]; CHECK(c != NULL); if (c) vanish(c); n = s_plays; run(3.5); CHECK(s_plays == n + 1 && sounding(GY_STARTER)); was.done(was.refcon, FMOD_OK); run(1.0); CHECK(s_plays == n + 1 && sounding(GY_STARTER)); }
    stop();
}
/* What was out of sight is new when it is seen again: it does not brake or bump for what it did meanwhile. And what has no place has no sound */
static void out_of_sight(void)
{
    int n;
    clean(); start(); prepared(); service(GS_CATER); run(4.0); n = s_count[GY_BRAKE] + s_count[GY_BUMP]; off();
    m_in[GS_CATER] = 1.0f; a_does[GS_CATER] = 0; CHECK(XPluginEnable()); look(); run(1.0); CHECK(m_instances && s_count[GY_BRAKE] + s_count[GY_BUMP] == n);
    m_in[GS_CATER] = 0.0f; run(3.0); CHECK(!loops());
    m_x = NAN; m_in[GS_GPU] = 1.0f; run(2.0); CHECK(!loops()); m_in[GS_GPU] = 0.0f; run(0.5); m_x = 1000; connected(GS_GPU); run(1.0); CHECK(sounding(GY_GENERATOR));
    stop();
}
static void refusals(void)
{
    int mode, n;
    for (mode = 1; mode <= 4; ++mode) {
        clean(); start(); s_refuses = mode; connected(GS_GPU); connected(GS_ASU); connected(GS_ACU);
        n = s_tries; run(10.0); CHECK_AT(s_tries - n >= 4 && s_tries - n <= 21 && !sounding(GY_GENERATOR), "%d tries in 10 s", s_tries - n);
        s_refuses = 0; run(3.0); CHECK(sounding(GY_GENERATOR) && sounding(GY_STARTER) && sounding(GY_COOLER));
        stop();
    }
    /* one that never plays does not keep the others from it */
    clean(); start(); s_refused = GY_STARTER; connected(GS_ASU); connected(GS_GPU); n = s_tries; run(12.0); CHECK_AT(sounding(GY_GENERATOR) && s_tries - n < 10, "%d", s_tries - n); stop();
    /* its volume is not taken: a new one would be as loud as it can, so it is stopped before it is heard; one that plays keeps the volume it has */
    clean(); start(); s_stuck = 1; connected(GS_GPU); n = s_tries; for (mode = 0; mode < 500; ++mode) { step(0.02, 1.0); CHECK(!loops()); } CHECK_AT(s_tries - n >= 4 && s_tries - n <= 21, "%d tries in 10 s", s_tries - n);
    s_stuck = 0; run(5.0); CHECK(sounding(GY_GENERATOR)); s_stuck = 1; n = s_tries; run(3.0); CHECK(sounding(GY_GENERATOR) && s_tries == n); s_stuck = 0; run(1.0); stop();
    /* FMOD keeps its Doppler: asked for some frames, the sound stays */
    clean(); start(); s_doppler_no = 5; connected(GS_GPU); run(6.0); CHECK(sounding(GY_GENERATOR) && sounding(GY_GENERATOR)->doppler == 0.0f && sounding(GY_GENERATOR)->asked == 6); stop();
    clean(); start(); s_doppler_no = 9999; connected(GS_GPU); run(6.0); CHECK(sounding(GY_GENERATOR) && sounding(GY_GENERATOR)->asked == GYS_CALM); stop();
    /* FMOD's own functions are not found: X-Plane's are enough */
    clean(); m_no_fmod = 1; start(); connected(GS_GPU); run(6.0); CHECK(sounding(GY_GENERATOR)); stop();
    /* an old X-Plane, one without all of the functions, no thread, no memory (at once, or in the middle): one line, no sound, and everything else works */
    for (mode = 0; mode < 5; ++mode) {
        int i;
        clean(); start(); n = s_tries;
        if (mode < 2) m_symbol = mode ? s_symbol_old : NULL; else if (mode == 2) m_no_thread = 1; else atomic_store(&m_no_memory, mode == 3 ? 1 : 7);
        m_in[GS_GPU] = 1; look(); for (i = 0; i < 3000 && gys.phase != GYS_OFF; ++i) { step(0.02, 0); usleep(1000); }
        run(3.0); CHECK_AT(gys.phase == GYS_OFF && s_tries == n && said("no sounds") == 1 && m_instances == 2 && !atomic_load(&m_blocks), "%d: %s", mode, m_log);
        atomic_store(&m_no_memory, 0); m_symbol = s_symbol; stop();
    }
    /* stopped while it computes, at different moments; and started again */
    for (mode = 0; mode < 6; ++mode) { clean(); start(); m_in[GS_GPU] = 1; for (n = 0; n < 12; ++n) step(0.02, 0); loads(); step(0.02, 0); CHECK(gys.phase == GYS_COMPUTES); usleep((useconds_t)(mode * 9000)); stop(); }
}
static void fast(void)
{
    static const double rates[3] = {1, 4, 16};
    int k, i;
    double t;
    for (k = 0; k < 3; ++k) {
        clean(); start(); prepared(); bridge_there(); for (i = 0; i < GS_SERVICES; ++i) if (i != GS_TUG && i != GS_CHOCKS) service(i);
        listener(20, 22, 2, 1); s_top_pitch = 0; a_docks = 1;
        for (t = 0; t < 45; t += 0.02) step(0.02, rates[k]);
        for (i = 0; i < GS_SERVICES; ++i) if (a_does[i]) a_does[i] = LEAVE;
        a_docks = 0;
        for (t = 0; t < 45; t += 0.02) step(0.02, rates[k]);
        CHECK_AT(s_top_pitch > 1.2f && s_top_pitch < 1.85f, "%.2f", (double)s_top_pitch);
        run(3.0); CHECK_AT(!loops() && !singles() && m_next > 0.1f, "%d loops", loops());                                /* all have left: silent, and the plugin rests */
        stop();
    }
}
/* Everything stands and works, the listener too: once they have begun nothing starts or stops any more */
static void steady(int table)
{
    int i, n, picture;
    clean(); start(); bridge_there(); for (i = 0; i < GS_SERVICES; ++i) if (i != GS_TUG && i != GS_CHOCKS) connected(i);
    listener(10, 26, 2, 1); a_docks = 1; run(60.0); CHECK(loops() == GYS_MOST && a_t >= a_times.all);
    /* an hour: nothing begins or ends, nothing grows, no engine jumps to another speed */
    n = s_tries;
    { const Channel *c = sounding(GY_GENERATOR); const int blocks = atomic_load(&m_blocks); float was = c ? c->pitch : 0.0f, most = 0.0f;
      for (i = 0; i < 36300; ++i) { step(0.1, 1.0); if (c) { most = fmaxf(most, fabsf(c->pitch / was - 1.0f)); was = c->pitch; } }
      CHECK_AT(c && s_tries == n && loops() == GYS_MOST && atomic_load(&m_blocks) == blocks && most > 0.0f && most < 0.0015f, "%d changes, pitch %.4f", s_tries - n, (double)most); }
    /* the bridge alone: silent at the door, and looked at five times a second */
    for (i = 0; i < GS_SERVICES; ++i) m_in[i] = 0.0f;
    memset(a_does, 0, sizeof(a_does)); run(2.0); CHECK(!loops() && m_next > 0.1f && m_instances == 1);
    /* what it costs, in time of the processor: with everything there, and what of it the sounds are */
    for (i = 0; i < GS_SERVICES; ++i) if (i != GS_TUG && i != GS_CHOCKS) m_in[i] = 1.0f;
    run(10.0);
    { double cost[2]; const int phase = gys.phase;
      for (picture = 0; picture < 2; ++picture) { clock_t from; gys.phase = picture ? GYS_OFF : phase; from = clock(); for (i = 0; i < 40000; ++i) m_loop(0.016f, 0, 0, NULL); cost[picture] = 1e6 * (double)(clock() - from) / CLOCKS_PER_SEC / 40000; }
      gys.phase = phase;
      if (table) printf("a frame with all vehicles standing: %.2f us, without the sounds %.2f us\n", cost[0], cost[1]); }
    stop();
}

/* ---- Random episodes ------------------------------------------------------------------------------------------------------------------------------------ */
static float any(void) { static uint32_t s = 20261224u; return gy_random(&s); }
static int chance(double seconds, double dt) { return (double)any() * seconds < dt; }      /* once in so many seconds */
static void episodes(int count)
{
    int e, plays = s_plays;
    clean(); start();
    for (e = 0; e < count; ++e) {
        const double length = 20.0 + 60.0 * any(), rate = (double)(1 << (int)(4.99f * any())), picture = any() < 0.2f ? 0.1 : 0.01 + 0.04 * any();
        double t, moves[3] = {0, 0, 0};
        int i;
        if (any() < 0.12f) { stop(); clean(); m_no_fmod = any() < 0.3f; s_late = any() < 0.5f; s_rolloff = (int)(any() * 2.99f); start(); }
        if (any() < 0.6f && !a_bridge) bridge_there();
        for (t = 0; t < length; ) {
            const double dt = picture * (0.5 + any());
            t += dt;
            if (chance(3, dt)) { i = (int)(any() * GS_SERVICES * 0.999f); if (m_in[i] <= 0.0f) { m_in[i] = 1e-4f; a_does[i] = CALL; } else a_does[i] = m_out[i] > 0.0f ? LEAVE : m_in[i] >= 1.0f ? LEAVE : CANCEL; }
            if (chance(15, dt)) a_docks ^= 1;
            if (chance(5, dt)) { listener(-60 + 140 * any(), -60 + 120 * any(), 1 + 20 * any() * any(), any() < 0.7f); for (i = 0; i < 3; ++i) moves[i] = any() < 0.5f ? 0 : 20 * any() - 10; }
            m_listen[GYR_X] += (float)(moves[0] * dt); m_listen[GYR_Y] += (float)(moves[1] * dt * 0.2); m_listen[GYR_Z] += (float)(moves[2] * dt);
            if (chance(8, dt)) m_listen[GYR_OUTSIDE] = m_listen[GYR_OUTSIDE] == 0.0f;
            if (chance(10, dt)) m_listen[GYR_WINDOW_L] = any();
            if (chance(20, dt)) m_listen[GYR_DOORS] = any();
            if (chance(20, dt)) m_listen[GYR_VOLUME] = 120 * any() - 60;
            if (chance(30, dt)) m_listen[GYR_WINDOW_R] = any() < 0.3f ? NAN : any();
            if (chance(m_listen[GYR_PAUSED] != 0.0f ? 2 : 25, dt)) m_listen[GYR_PAUSED] = m_listen[GYR_PAUSED] == 0.0f;
            if (chance(m_listen[GYR_ON] == 0.0f ? 2 : 40, dt)) m_listen[GYR_ON] = m_listen[GYR_ON] == 0.0f;
            if (chance(m_replay ? 2 : 40, dt)) m_replay ^= 1;
            if (chance(s_refuses ? 3 : 30, dt)) s_refuses = s_refuses ? 0 : 1 + (int)(any() * 3.99f);
            if (chance(30, dt)) s_refused = any() < 0.5f ? -1 : (int)(any() * GY_SOUNDS);
            if (chance(30, dt)) s_doppler_no = (int)(any() * 30);
            if (chance(30, dt)) { const double by = 4000 * any() - 2000; m_shift += by; m_lat = 50 + any(); m_listen[GYR_X] -= (float)by; }                                  /* X-Plane moves its origin */
            if (chance(30, dt)) { for (i = 0; i < CHANNELS && !channel[i].active; ++i) {} if (i < CHANNELS && channel[i].started) ended(&channel[i], 0); }                     /* X-Plane ends a sound */
            s_abrupt = 1;
            if (chance(50, dt)) XPluginReceiveMessage(0, any() < 0.5f ? XPLM_MSG_AIRPORT_LOADED : XPLM_MSG_PLANE_LOADED, NULL);
            if (chance(60, dt)) XPluginReceiveMessage(0, XPLM_MSG_FMOD_BANK_UNLOADING, (void *)(intptr_t)(any() < 0.3f));
            if (chance(60, dt)) { off(); if (any() < 0.5f) refresh(0.3); CHECK(XPluginEnable()); }
            s_abrupt = 0;
            loads(); step(dt, rate); if (gys.phase == GYS_COMPUTES) usleep(300);      /* the frames of this test are faster than the thread */
            CHECK_AT(s_plays - s_ends - s_gone == loops() + singles() + owed(), "episode %d", e);
        }
        if (failures) { fprintf(stderr, "in episode %d\n", e); return; }
    }
    CHECK_AT(s_plays - plays > 10 * count, "%d sounds", s_plays - plays);
    stop();
}

/* ---- Files for the ear ------------------------------------------------------------------------------------------------------------------------------------ */
static void listen_to(const char *folder)
{
    double x, z;
    /* the last metres of the bridge from the apron: drive, wheels, beeper, the soft contact, the canopy */
    clean(); start(); prepared(); bridge_there();
    listener(26, 16, 1.7, 1); m_look = 200; a_docks = 1; run(1.0); record(45); run(41); wav(folder, "1 bridge - last metres, contact, canopy.wav", 25.5, 12, 8); octaves("bridge, last 15 s"); stop();
    /* a loader: drives up, brakes, lifts */
    clean(); start(); prepared(); connected(GS_BAGS); { const MockInstance *v = one(GV_LOADER, 0); x = v->at.x; z = v->at.z; }
    m_in[GS_BAGS] = 0.0f; run(2.0); service(GS_BAGS);
    m_listen[GYR_X] = (float)(x + 7); m_listen[GYR_Z] = (float)(z + 9); m_listen[GYR_Y] = 101.7f; m_look = 320; record(45); run(38); wav(folder, "2 loader - drives up and lifts.wav", 22, 12, 2); octaves("loader, whole arrival"); stop();
    /* past the units that stand and work: power, air conditioning, air start */
    clean(); start(); connected(GS_GPU); connected(GS_ACU); connected(GS_ASU); run(6.0); m_look = 180; record(12);
    { int i; for (i = 0; i < 500; ++i) { listener(34 - 26.0 * i / 500, -20, 1.7, 1); step(0.02, 1.0); } }
    wav(folder, "3 walk past power, air start and air conditioning.wav", 0, 10, 10); octaves("the three units"); stop();
}
int main(int argc, char **argv)
{
    static UbWork work;
    static const UbTower tower = {24.0, 30.0, 160.0, 15.0, 130.0, 0, 1, 0};
    UbOpt opt = ub_std;
    const char *folder = NULL;
    int i, count = 0;
    for (i = 2; i + 1 < argc; i += 2) { if (!strcmp(argv[i], "--episodes")) count = atoi(argv[i + 1]); else if (!strcmp(argv[i], "--scene")) folder = argv[i + 1]; }
    snprintf(m_root, sizeof(m_root), "%s/X-Plane 12/", argc > 1 ? argv[1] : "/tmp/a380x_ground_sound");
    m_main = pthread_self(); opt.who = UB_XPLANE; clean();
    CHECK(ub_choose(&tower, 1, 0, 0, &opt, 0, &work, &a_plan) == UB_OK); ub_drive(&a_plan, &ub_std, &a_drive); ub_schedule(&a_plan, &ub_std, &a_times);
    files_make();
    if (count) episodes(count);
    else {
        nothing_before_the_first(); pauses(); jumps(); late_ends(); out_of_sight(); refusals(); fast(); steady(1); figures(folder != NULL); scenes(folder);
        if (folder) listen_to(folder);
    }
    files_remove(); free(take.x);
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf(count ? "ground sounds, plugin side: %d random episodes passed, %d sounds played\n" : "ground sounds, plugin side: all checks passed\n", count, s_plays);
    return 0;
}
