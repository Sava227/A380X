/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_sound_hold.h: a sample is freed only when X-Plane has told the end of every sound made from it. The stand-in for X-Plane
 * reads every sample it still has, so with -fsanitize=address a sample freed too early
 * stops the test at once. */
#include <stdio.h>
#include <string.h>
#include "a380x_sound_hold.h"

static int failed, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failed; printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

typedef struct { const short *data; uint32_t n; XPLMPCMComplete_f done; void *refcon; int late; } Channel;
static Channel channel[512];
static int late, refuse;                 /* the end is told some pictures after the stop; nothing can be started: 1 told at once, 2 later, 3 at once and with a channel */
static long sum;

FMOD_CHANNEL *XPLMPlayPCMOnBus(void *data, uint32_t bytes, FMOD_SOUND_FORMAT format, int rate, int channels, int loop, XPLMAudioBus bus,
                               XPLMPCMComplete_f done, void *refcon)
{
    int i;
    CHECK(data && bytes && format == FMOD_SOUND_FORMAT_PCM16 && rate > 0 && channels > 0 && !loop && bus == xplm_AudioInterior);
    if (refuse & 1) { if (done) done(refcon, (FMOD_RESULT)1); return refuse == 3 ? (FMOD_CHANNEL *)&channel[511] : NULL; }
    for (i = 0; channel[i].data; ++i) { }
    channel[i] = (Channel){(const short *)data, bytes / 2, done, refcon, refuse == 2 ? 2 : 0};
    return refuse ? NULL : (FMOD_CHANNEL *)&channel[i];
}
static void end(Channel *c, FMOD_RESULT status) { const XPLMPCMComplete_f done = c->done; void *r = c->refcon; c->data = NULL; if (done) done(r, status); }
FMOD_RESULT XPLMStopAudio(FMOD_CHANNEL *c)
{
    Channel *x = (Channel *)c;
    CHECK(x->data != NULL && !x->late);  /* never a channel that is gone, and never twice */
    if (late) x->late = 3; else end(x, FMOD_OK);
    return FMOD_OK;
}
static void picture(void)                /* X-Plane mixes: it reads what it has */
{
    int i;
    for (i = 0; i < 512; ++i) if (channel[i].data) {
        sum += channel[i].data[0] + channel[i].data[channel[i].n - 1];
        if (channel[i].late && !--channel[i].late) end(&channel[i], refuse ? (FMOD_RESULT)1 : FMOD_OK);
    }
}
static short *sample(int n) { short *s = (short *)malloc((size_t)n * sizeof(short)); int i; for (i = 0; s && i < n; ++i) s[i] = (short)i; return s; }
static int told; static void *told_refcon; static FMOD_RESULT told_status;
static void done(void *refcon, FMOD_RESULT status) { ++told; told_refcon = refcon; told_status = status; }

int main(void)
{
    short *a = sample(1000), *b = sample(500), *many[A380X_SOUND_HOLDS + 16];
    FMOD_CHANNEL *c;
    int i, x;
    /* over by itself: told once with its own word, then free */
    CHECK(a380x_sound_play(a, 2000, 44100, 1, 0, done, &x) != NULL && a380x_sound_any_held() == 1);
    end(&channel[0], FMOD_OK);
    CHECK(told == 1 && told_refcon == &x && told_status == FMOD_OK && !a380x_sound_any_held());
    CHECK(a380x_sound_free(a, a));
    /* the click still waits in X-Plane's stopped sound system: it is ended first, then its sample goes */
    a = sample(1000);
    a380x_sound_play(a, 2000, 44100, 1, 0, NULL, NULL); a380x_sound_play(a, 2000, 44100, 1, 0, done, &i); a380x_sound_play(b, 1000, 44100, 1, 0, NULL, NULL);
    picture();
    CHECK(a380x_sound_any_held() == 3);
    CHECK(a380x_sound_free(a, a) && told == 2 && told_refcon == &i && a380x_sound_any_held() == 1);
    picture();                           /* the other one plays on */
    CHECK(channel[2].data == b);
    /* X-Plane tells the end a few pictures later: the sample stays */
    late = 1;
    CHECK(!a380x_sound_free(b, b));
    for (i = 0; i < 5; ++i) picture();
    CHECK(!a380x_sound_any_held());
    /* the owner stopped it a moment before: its channel is not used again, and its sample stays until the end is told */
    x = told; c = a380x_sound_play(b, 1000, 44100, 1, 0, done, &x);
    a380x_sound_stop(c); a380x_sound_stop(NULL);
    CHECK(!a380x_sound_free(b, b)); a380x_sound_stop_all();
    CHECK(a380x_sound_any_held() == 1 && told == x);
    for (i = 0; i < 5; ++i) picture();
    CHECK(!a380x_sound_any_held() && told == x + 1);
    late = 0;
    /* the plugin goes: what still plays or waits is stopped, and then nothing is held */
    for (i = 0; i < 20; ++i) a380x_sound_play(b, 1000, 44100, 1, 0, i & 1 ? done : NULL, &x);
    a380x_sound_stop_all();
    CHECK(!a380x_sound_any_held() && told == x + 11);
    CHECK(a380x_sound_free(b, b));
    /* a sound that cannot be started, its callback at once or later: nothing is held for ever, and nobody else's end is told */
    a = sample(100);
    for (refuse = 1; refuse < 4; ++refuse) {
        const int before = told;
        CHECK(a380x_sound_play(a, 200, 22050, 2, 0, done, &x) == NULL);
        for (i = 0; i < 4; ++i) picture();
        CHECK(told == before + 1 && told_status != FMOD_OK && !a380x_sound_any_held());
    }
    refuse = 0;
    CHECK(a380x_sound_free(a, a) && a380x_sound_free(NULL, NULL));
    /* part of a file is played, the file is freed */
    a = sample(300);
    a380x_sound_play(a + 22, 500, 44100, 1, 0, NULL, NULL);
    CHECK(a380x_sound_free(a, a + 22) && !channel[0].data);
    /* more sounds at once than the list has places: they play, and from then on nothing is freed */
    for (i = 0; i < A380X_SOUND_HOLDS + 16; ++i) { many[i] = sample(50); CHECK(a380x_sound_play(many[i], 100, 44100, 1, 0, NULL, NULL) != NULL); }
    CHECK(!a380x_sound_free(many[0], many[0]) && !a380x_sound_free(many[i - 1], many[i - 1]));
    picture();
    if (failed || !sum) { printf("%d of %d checks failed\n", failed, checks); return 1; }
    printf("sounds: samples stay until X-Plane has given them back, all %d checks passed\n", checks);
    return 0;
}
