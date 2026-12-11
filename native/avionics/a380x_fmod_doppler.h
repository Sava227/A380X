/* SPDX-License-Identifier: GPL-3.0-or-later
 * No Doppler shift for the plugin's own positional sounds (engines, APU, cockpit clicks).
 *
 * XPLMSetAudioPosition makes a channel 3D and passes the velocity given to FMOD (set3DAttributes). The sounds sit on
 * the aircraft, so their pitch must not depend on how X-Plane moves the listener with the camera: with a cockpit
 * camera carried at the aircraft's speed and a source given zero velocity, FMOD's Doppler would bend every engine
 * layer by tens of percent on the take-off roll and far more in cruise. The XPLM API has no Doppler switch, but
 * X-Plane's FMOD core library is loaded in the process and exports FMOD_Channel_Set3DDopplerLevel (checked in
 * X-Plane 12.4's libfmod.dylib); the channels XPLMPlayPCMOnBus returns are FMOD channels. Level 0 = no Doppler.
 * When the function is not found (another X-Plane build), nothing happens.
 */
#ifndef A380X_FMOD_DOPPLER_H
#define A380X_FMOD_DOPPLER_H
#include <string.h>
#include "XPLMSound.h"
#if IBM
#include <windows.h>
#else
#include <dlfcn.h>
#endif

typedef int (*A380XFmodDopplerLevelFn)(FMOD_CHANNEL *channel, float level);

/* X-Plane's FMOD_Channel_Set3DDopplerLevel, or NULL (looked up once per translation unit). */
static inline A380XFmodDopplerLevelFn a380x_fmod_doppler_fn(void)
{
    static int looked;
    static A380XFmodDopplerLevelFn fn;
    if (!looked) {
        looked = 1;
#if IBM
        {
            HMODULE module = GetModuleHandleA("fmod.dll");
            FARPROC proc = module ? GetProcAddress(module, "FMOD_Channel_Set3DDopplerLevel") : NULL;
            if (proc) fn = (A380XFmodDopplerLevelFn)(void (*)(void))proc;
        }
#else
        {
            void *symbol = dlsym(RTLD_DEFAULT, "FMOD_Channel_Set3DDopplerLevel");
            if (symbol) memcpy(&fn, &symbol, sizeof(fn));
        }
#endif
    }
    return fn;
}

/* 1 when the channel's Doppler was switched off. */
static inline int a380x_sound_no_doppler(FMOD_CHANNEL *channel)
{
    A380XFmodDopplerLevelFn fn = channel ? a380x_fmod_doppler_fn() : NULL;
    return fn && fn(channel, 0.0f) == 0;
}

#endif
