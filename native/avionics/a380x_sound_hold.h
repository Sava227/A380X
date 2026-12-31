/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_sound_hold.h - which samples X-Plane still has.
 *
 * XPLMPlayPCMOnBus plays from our memory, and a sample may go only when the end of every sound made from it has been told ("if
 * you need to deallocate memory", XPLMSound.h). A click is over in a moment, but not while X-Plane's menu stands open and its
 * sounds wait, which is just when another aircraft is chosen. So the sounds of the cockpit are started here, and
 * a380x_sound_free() leaves in memory what X-Plane has not given back. The sound pack keeps its own account (fbs_let_go in
 * a380x_fbw_sound.inc). One list for each of the two units of the plugin.
 *
 * X-Plane does not say whether the end is told before XPLMStopAudio returns, and a channel must not be used after it. So a sound
 * from here is stopped only by a380x_sound_stop(): then the list knows that its channel is gone, though its samples are not. */
#ifndef A380X_SOUND_HOLD_H
#define A380X_SOUND_HOLD_H
#include <stdint.h>
#include <stdlib.h>
#include "XPLMSound.h"

typedef struct { const void *samples; FMOD_CHANNEL *channel; XPLMPCMComplete_f done; void *refcon; } A380XSoundHold;
enum { A380X_SOUND_HOLDS = 256 };                            /* a cockpit prepared in a pause: two clicks for each button, and all wait */
static A380XSoundHold a380x_sound_hold[A380X_SOUND_HOLDS];   /* samples NULL: free */
static int a380x_sound_lost;                                 /* more at once than the list has places: from then on nothing is freed */

static void a380x_sound_over(void *refcon, FMOD_RESULT status)
{
    A380XSoundHold *h = (A380XSoundHold *)refcon;
    const XPLMPCMComplete_f done = h->done;
    h->samples = NULL; h->channel = NULL;
    if (done) done(h->refcon, status);
}
/* A sound inside the aircraft; NULL: it is over already. done (may be NULL) is told the end, also of a sound that could not be started. */
static inline FMOD_CHANNEL *a380x_sound_play(const void *samples, uint32_t bytes, int rate, int channels, int loop, XPLMPCMComplete_f done, void *refcon)
{
    A380XSoundHold *h = a380x_sound_hold;
    FMOD_CHANNEL *channel;
    while (h->samples && ++h < a380x_sound_hold + A380X_SOUND_HOLDS) { }
    if (h == a380x_sound_hold + A380X_SOUND_HOLDS) {
        a380x_sound_lost = 1;
        return XPLMPlayPCMOnBus((void *)samples, bytes, FMOD_SOUND_FORMAT_PCM16, rate, channels, loop, xplm_AudioInterior, done, refcon);
    }
    h->samples = samples; h->channel = NULL; h->done = done; h->refcon = refcon;
    channel = XPLMPlayPCMOnBus((void *)samples, bytes, FMOD_SOUND_FORMAT_PCM16, rate, channels, loop, xplm_AudioInterior, a380x_sound_over, h);
    if (!h->samples) return NULL;
    return h->channel = channel;
}
/* The last use of a channel. Its end is told now or later. */
static inline void a380x_sound_stop(FMOD_CHANNEL *channel)
{
    int i;
    if (!channel) return;
    for (i = 0; i < A380X_SOUND_HOLDS; ++i) if (a380x_sound_hold[i].channel == channel) a380x_sound_hold[i].channel = NULL;
    XPLMStopAudio(channel);
}
/* The plugin or X-Plane's sound system goes. What nobody stops is told its end after that: by a click we would lose the sound pack's memory,
 * by a tone X-Plane would come back into a plugin that is gone. */
static inline void a380x_sound_stop_all(void)
{
    int i;
    for (i = 0; i < A380X_SOUND_HOLDS; ++i) a380x_sound_stop(a380x_sound_hold[i].channel);
}
/* The samples of a sound go, and with them every sound that is made from them; block: what malloc gave. 0: X-Plane has them still. */
static inline int a380x_sound_free(void *block, const void *samples)
{
    int i, held = a380x_sound_lost;
    if (!block) return 1;
    for (i = 0; i < A380X_SOUND_HOLDS; ++i) if (a380x_sound_hold[i].samples && a380x_sound_hold[i].samples == samples) {
        a380x_sound_stop(a380x_sound_hold[i].channel);
        held |= a380x_sound_hold[i].samples != NULL;         /* its end is told later */
    }
    if (!held) free(block);
    return !held;
}
static inline int a380x_sound_any_held(void)
{
    int i, n = a380x_sound_lost;
    for (i = 0; i < A380X_SOUND_HOLDS; ++i) n += a380x_sound_hold[i].samples != NULL;
    return n;
}
#endif
