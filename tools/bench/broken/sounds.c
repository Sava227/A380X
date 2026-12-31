/* SPDX-License-Identifier: GPL-3.0-or-later
 * Sounds that never begin, and sounds that X-Plane ends: the plugin must hear of both and forget the channel.
 * FINDS bad argument: XPLMPlayPCMOnBus
 * FINDS unknown value: sim/bench/told_that_it_failed
 * FINDS dead handle: XPLMSetAudioVolume
 * SCRIPT wait 1
 * SCRIPT computer sound_device
 * SCRIPT wait 1
 */
#include "plugin.h"
static short tone[48000]; static FMOD_CHANNEL *channel;
static void failed(void *ref, FMOD_RESULT r) { (void)ref; if (r != FMOD_OK) XPLMFindDataRef("sim/bench/told_that_it_failed"); }
static void begin(void) { }
static void each_frame(int n)
{
    if (n == 3) XPLMPlayPCMOnBus(NULL, 0, FMOD_SOUND_FORMAT_PCM16, 48000, 1, 0, xplm_AudioInterior, failed, NULL);
    if (n == 5) channel = XPLMPlayPCMOnBus(tone, sizeof tone, FMOD_SOUND_FORMAT_PCM16, 48000, 1, 1, xplm_AudioInterior, NULL, NULL);
    if (n > 40 && channel) XPLMSetAudioVolume(channel, 0.5f);   /* the sound device has changed: this channel is gone */
}
static void finish(void) { }
