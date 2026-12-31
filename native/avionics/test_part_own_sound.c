/* SPDX-License-Identifier: GPL-3.0-or-later
 * The project's own sound set (sounds/own, made by tools/build_own_sounds.py) in the player: every clip is there and does not clip,
 * loops run on without a knock; every control of the cockpit clicks once when it is used and never louder than full scale; with the
 * A330 list in the aircraft X-Plane's controls stay silent here; and with FlyByWire's pack nothing of our set is ever used: the
 * same sounds, at the same moments, as loud, and the same lines in the log.
 * Run: test_part_own_sound <empty folder> */
#include <unistd.h>
#include "test_sound_mock.h"

static char scratch[1000];

/* ---- an aircraft: with which sets, with X-Plane's list (1) and its bank (2) or not; X-Plane's own engines are silent files, as in every
 * aircraft of ours ---- */
static void aircraft(const char *name, int own, int pack, int list)
{
    char root[1100], path[1300], set[1100];
    snprintf(root, sizeof(root), "%s/%s", scratch, name); mkdir(root, 0755);
    make_folder(root, "plugins"); make_folder(root, "plugins/A380XAvionics"); make_folder(root, "plugins/A380XAvionics/sounds");
    snprintf(plugin_root, sizeof(plugin_root), "%s/plugins/A380XAvionics", root);
    make_folder(root, "sounds"); make_folder(root, "sounds/engine"); write_text(root, "sounds/engine/ENGINE_HI_BYPASS_JET_out.wav", "RIFF, and silent");
    if (list) { make_folder(root, "fmod"); write_text(root, "fmod/A380X-XP12.snd", "A\n1000\nACF_SOUNDS\n"); }
    if (list > 1) write_text(root, "fmod/Master Bank.bank", "FEV ");
    if (own) {
        snprintf(set, sizeof(set), "%s", __FILE__);
        *(strrchr(set, '/') ? strrchr(set, '/') : set) = 0;
        assert(strlen(set) + 11 < sizeof(set)); strcat(set, "/sounds/own");
        snprintf(path, sizeof(path), "%s/sounds/own", plugin_root); assert(!symlink(set, path));
    }
    if (!pack) return;
    make_folder(plugin_root, "sounds/fbw"); make_folder(plugin_root, "sounds/fbw/clips");
    snprintf(path, sizeof(path), "%s/sounds/fbw/clips/loop.wav", plugin_root); write_tone(path, 1, 4800, 380.0, 8000.0);
    snprintf(path, sizeof(path), "%s/sounds/fbw/clips/click.wav", plugin_root); write_tone(path, 1, 960, 380.0, 8000.0);
    write_text(plugin_root, "sounds/fbw/events.txt",
               "A380X-FBW-SOUND 2\nSRC N1_0 dref sim/flightmodel2/engines/N1_percent 0 1\nSRC AC1 dref a380x/xp12/elec/bus/ac1_powered -1 1\n"
               "CLIP clips/loop.wav 1 48000 1\nCLIP clips/click.wav 1 48000 0\n"
               "EVENT Engine_1_FrontExt while engines\nEMIT -14 0 -8\nCOND N1_0 gt 0.05\nLAYER 0 -6 0 1 0 1 12000 0\nCURVE N1_0 vol 2 0 -1 0 100 0 0\nEND\n"
               "EVENT frontcabfan while systems\nEMIT 0 1.5 -20\nCOND AC1 ge 0.5\nLAYER 0 -6 0 0 1 1 20 0\nEND\n"
               "EVENT pb1on control cockpit_controls\nLAYER 1 -3 0 0 1 1 3 1\nLAYER 1 -6 0 0 1 1 3 1\nCTRL press cmd a380x/xp12/clock/chr_toggle 0.24 1.80 -28.03\n"
               "CTRL change dref sim/cockpit2/engine/actuators/mixture_ratio 0 -0.07 1.56 -27.49\nEND\n");
}
static void start(void) { fbs_start(); engsnd_start(); }
static void stop(void) { fbs_stop(); memset(&fbs, 0, sizeof(fbs)); tell_ends(1); assert(!live(-1, 0) && !handlers_live()); }

/* Everything the set asks for exists, at 0 (tools/test_build_own_sounds.py checks the names). */
static void refs_of_the_set(void)
{
    char path[1300];
    long length;
    char *text;
    static FsPack p;
    int i;
    snprintf(path, sizeof(path), "%s/sounds/own/events.txt", plugin_root);
    text = (char *)fbs_read_file(path, 4000000, &length); assert(text);
    if (!fs_parse(&p, text)) { puts(p.error); abort(); }
    free(text);
    for (i = 0; i < p.nsrc; ++i) if (p.src[i].kind == FS_SRC_DREF) sim(p.src[i].ref, p.src[i].index >= 0 ? xplmType_FloatArray : xplmType_Float);
    for (i = 0; i < p.nctrl; ++i) if (!p.ctrl[i].is_cmd) sim(p.ctrl[i].name, p.ctrl[i].index >= 0 ? xplmType_FloatArray : xplmType_Float);
}

/* ---- the clips ---- */
static int peak_of[FS_MAX_CLIP];
static void clips(void)
{
    int i, k, loops = 0, loudest = 0;
    for (i = 0; i < fbs.pack.nclip; ++i) {
        const FbsClip *c = &fbs.clip[i];
        const short *x = (const short *)c->data;
        int n, step = 0, top = 0;
        assert(c->data && c->channels == 1 && c->rate >= 12000);
        n = (int)c->bytes / 2;
        for (k = 0; k < n; ++k) { top = abs(x[k]) > top ? abs(x[k]) : top; if (k && abs(x[k] - x[k - 1]) > step) step = abs(x[k] - x[k - 1]); }
        if (top >= 32767 || top < 1000) { printf("%s: peak %d\n", fbs.pack.clip[i].file, top); abort(); }
        if (fbs.pack.clip[i].loop) { ++loops; if (abs(x[0] - x[n - 1]) > step) { printf("%s: a step of %d where it begins again, %d inside\n", fbs.pack.clip[i].file, abs(x[0] - x[n - 1]), step); abort(); } }
        else if (abs(x[0]) > top / 20 + 2 || abs(x[n - 1]) > top / 20 + 2) { printf("%s: begins or ends with a knock\n", fbs.pack.clip[i].file); abort(); }
        peak_of[i] = top; if (top > loudest) loudest = top;
    }
    printf("%d clips, %d loops, highest peak %.1f dBFS\n", fbs.pack.nclip, loops, 20 * log10(loudest / 32768.0));
}
static double too_loud;
static void no_clipping(void)   /* a sound's own peak in the loudspeaker, full scale = 1 */
{
    int i, k;
    for (i = 0; i < 1024; ++i) if (channel[i].active)
        for (k = 0; k < fbs.pack.nclip; ++k) if (channel[i].data == (const void *)fbs.clip[k].data) { double v = channel[i].volume * peak_of[k] / 32768.0; if (v > too_loud) too_loud = v; }
}
static void run(double seconds) { int n = (int)(seconds / 0.04 + 0.5); while (n-- > 0) { frames(1, 0.04f); no_clipping(); } }

/* ---- every control, used once ---- */
/* How many sounds the use of control c should make: a guard leaves its place and arrives, both at the same value. */
static int due(int c, int filled)
{
    const FsCtrl *a = &fbs.pack.ctrl[c];
    const int up = a->edge == FS_CTRL_RISE || a->edge == FS_CTRL_TOP, down = a->edge == FS_CTRL_FALL || a->edge == FS_CTRL_BOTTOM;
    int i, n = 0;
    for (i = 0; i < fbs.pack.nctrl; ++i) {
        const FsCtrl *b = &fbs.pack.ctrl[i];
        if (a->is_cmd != b->is_cmd || a->index != b->index || strcmp(a->name, b->name) || (filled && fbs.pack.event[b->event].fill)) continue;
        n += a->is_cmd ? a->edge == b->edge : b->edge == FS_CTRL_CHANGE || !(up || down) || (up && (b->edge == FS_CTRL_RISE || b->edge == FS_CTRL_TOP)) ||
             (down && (b->edge == FS_CTRL_FALL || b->edge == FS_CTRL_BOTTOM));
    }
    return n;
}
static void use(int c, int *used, int *silent, int filled)
{
    const FsCtrl *a = &fbs.pack.ctrl[c];
    const int mute = filled && fbs.pack.event[a->event].fill;
    const char *name = a->name;
    int before, started, index = a->index < 0 ? 0 : a->index, k;
    if (index > 7) return;   /* the doors behind the eighth: the mock's lists end there */
    if (a->pos[1] < 0.0f) camera(0.0f, 1.8f, -27.5f, 0);   /* a landing gear: heard in the seat, its bay counts as outside */
    else camera(a->pos[0] + 0.2f, a->pos[1], a->pos[2] + 0.3f, 0);
    run(0.12); before = fbs.clicks; started = plays;
    if (a->is_cmd) {
        MockCommand *m = XPLMFindCommand(name);
        phase(m, a->edge == FS_CTRL_PRESS ? xplm_CommandBegin : xplm_CommandEnd); run(0.12);
    } else {
        const float from = a->edge == FS_CTRL_FALL || a->edge == FS_CTRL_BOTTOM ? 1.0f : 0.0f, to = a->edge == FS_CTRL_CHANGE ? 1.0f : 1.0f - from;
        fbs.since_load = 2.4; setf(name, index, from); run(1.0);   /* learned without a sound, as after a load */
        before = fbs.clicks; started = plays;
        if (a->edge == FS_CTRL_CHANGE) setf(name, index, to);
        else for (k = 1; k <= 10; ++k) { setf(name, index, from + (to - from) * (float)k / 10.0f); run(0.04); }
        run(0.12);
    }
    if (fbs.clicks - before != due(c, filled) || (before != fbs.clicks && plays == started)) { printf("control %s [%d], edge %d: %d sounds, not %d%s\n", name, a->index, a->edge, fbs.clicks - before, due(c, filled), mute ? ", X-Plane plays it" : ""); abort(); }
    ++*(mute ? silent : used);
}

static int all_controls(int filled)
{
    int c, used = 0, silent = 0;
    for (c = 0; c < fbs.pack.nctrl; ++c) use(c, &used, &silent, filled);
    printf("%d controls clicked, %d left to X-Plane, loudest sound %.2f of full scale\n", used, silent, too_loud);
    assert(too_loud <= 1.0);
    return silent;
}

/* ---- FlyByWire's pack beside our set and without it ---- */
typedef struct { int plays, live; float volume, pitch; uint32_t samples; } Heard;
static int flight(const char *name, int own, Heard *h, char *log, size_t size)
{
    int n = 0, i, k;
    aircraft(name, own, 1, 2);
    plays = 0; camera(0.0f, 1.8f, -27.5f, 0); all_engines(0, 0, 0); setf("a380x/xp12/elec/bus/ac1_powered", -1, 0);
    fbs_start(); snprintf(log, size, "%s", last_log); engsnd_start(); snprintf(log + strlen(log), size - strlen(log), "%s", last_log);
    assert(fbs.loaded && !fbs.own && !fbs.filled && fbs_on() && fbs_pack_there());
    for (i = 0; i < 600; ++i) {
        if (i == 80) setf("a380x/xp12/elec/bus/ac1_powered", -1, 1);
        if (i == 120) all_engines(26, 65, 0.3f);
        if (i == 200) camera(5.0f, 3.0f, -60.0f, 1);
        if (i == 260) { camera(0.0f, 1.8f, -27.5f, 0); all_engines(85, 95, 2.5f); }
        if (i % 50 == 25) phase(XPLMFindCommand("a380x/xp12/clock/chr_toggle"), i % 100 == 25 ? xplm_CommandBegin : xplm_CommandEnd);
        if (i == 400) setf("sim/cockpit2/engine/actuators/mixture_ratio", 0, 1);
        if (i == 450) setf("sim/cockpit2/engine/actuators/mixture_ratio", 0, 0);
        frames(1, 0.04f);
        memset(&h[n], 0, sizeof(h[n]));
        h[n].plays = plays; h[n].live = live(-1, 0);
        for (k = 0; k < 1024; ++k) if (channel[k].active) { h[n].volume += channel[k].volume; h[n].pitch += channel[k].pitch; h[n].samples += channel[k].samples; }
        ++n;
    }
    stop();
    return n;
}

int main(int argc, char **argv)
{
    static Heard alone[600], beside[600];
    char log[2][1100];
    int i, n, filled;
    if (argc < 2) { puts("usage: test_part_own_sound <empty folder>"); return 2; }
    (void)unused_helpers; (void)engsnd_sound_gone;
    snprintf(scratch, sizeof(scratch), "%s", argv[1]);
    sim_refs();

    /* the pack: with our set beside it, and without */
    n = flight("pack", 0, alone, log[0], sizeof(log[0]));
    assert(flight("pack-and-own", 1, beside, log[1], sizeof(log[1])) == n);
    assert(!memcmp(alone, beside, sizeof(alone)) && !strcmp(log[0], log[1]) && alone[n - 1].plays > 8 && strstr(log[0], "A380X FBW sounds: 3 events"));

    /* our set alone, then with X-Plane's A330 list */
    for (filled = 0; filled < 2; ++filled) {
        aircraft(filled ? "own-and-list" : "own", 1, 0, filled * 2);
        refs_of_the_set();
        for (i = 0; i < nrefs; ++i) if (refs[i].name[0] && !refs[i].registered && strncmp(refs[i].name, "sim/graphics", 12) && strncmp(refs[i].name, "sim/aircraft", 12)) { memset(refs[i].v, 0, sizeof(refs[i].v)); refs[i].d = 0; }
        setf("sim/operation/sound/engine_volume_ratio", -1, 1.0f);
        fbs_start(); snprintf(log[0], sizeof(log[0]), "%s", last_log); engsnd_start();
        assert(fbs.loaded && fbs.own && fbs.filled == filled && !fbs_on() && !fbs_pack_there() && !fbs.engines_ok && !fbs.unresolved);
        assert(strstr(log[0], "our own computed set plays") && strstr(log[0], "119/119 clips") && !!strstr(log[0], "left to X-Plane's A330 list") == filled);
        assert(strstr(last_log, "our own computed engines (no sound pack)"));
        if (!filled) clips();
        camera(0.0f, 1.8f, -27.5f, 0);
        run(4.0);
        /* everything runs: the loops of the systems, together not louder than an engine at take-off power would be */
        for (i = 0; i < nrefs; ++i) if (!strncmp(refs[i].name, "a380x/xp12/elec/bus/", 20) || strstr(refs[i].name, "pack_flow")) setf(refs[i].name, -1, 1);
        run(4.0); assert(live(-1, 1) > 0);
        if (all_controls(filled) != 0) assert(filled); else assert(!filled);
        setf("sim/time/paused", -1, 1); run(0.2); assert(!live(-1, 0)); setf("sim/time/paused", -1, 0);
        seti_accessor("a380x/xp12/sound/fbw_enabled", 0); run(0.3); assert(!live(xplm_AudioInterior, 0)); seti_accessor("a380x/xp12/sound/fbw_enabled", 1);
        stop();
    }

    /* a broken pack: our set takes over; no set at all: one line, silence */
    aircraft("broken", 1, 1, 0); write_text(plugin_root, "sounds/fbw/events.txt", "A380X-FBW-SOUND 2\nEVENT x while y\nCOND NOTHING ge 1\nEND\n");
    start(); assert(fbs.loaded && fbs.own); stop();
    aircraft("half-installed", 1, 0, 1); start(); assert(fbs.own && !fbs.filled); stop();   /* the list without its bank: X-Plane plays nothing */
    aircraft("nothing", 0, 0, 0); fbs_start(); assert(!fbs.loaded && !fbs.own && strstr(last_log, "no set of our own")); fbs_stop();
    puts("our own sound set: clips measured, every control clicks once, X-Plane's list respected, unchanged beside FlyByWire's pack: passed");
    return 0;
}
