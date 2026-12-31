/* SPDX-License-Identifier: GPL-3.0-or-later
 * No Doppler shift from FMOD for the plugin's own sounds with a place (engines, APU, cockpit clicks).
 *
 * XPLMSetAudioPosition gives a sound a place and a speed. The sounds sit on the aircraft: their pitch must not depend on the
 * speed FMOD thinks they pass the listener with, and no document says which speed X-Plane reports for the listener. The XPLM
 * has no switch for it, FMOD has: FMOD_Channel_Set3DDopplerLevel, 0 = none, 1 = as in nature (FMOD's API reference). What
 * XPLMPlayPCMOnBus returns is an FMOD channel (XPLMSound.h: "the resulting FMOD channel is returned"), and FMOD's C functions
 * are found by their public names in the library X-Plane has loaded.
 * A sound without a place does not take the switch: FMOD answers 40, FMOD_ERR_NEEDS3D (measured with a small program that calls
 * the public functions), and XPLMSound.h says that XPLMSetAudioPosition "will set the sound to 3D if it is not already". So the
 * call belongs after the first XPLMSetAudioPosition, and who plays a loop looks at the answer and asks again. Until 2026-12-23
 * it came before, nobody looked, and FMOD's Doppler stayed on.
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

/* A function of X-Plane's FMOD library by the name FMOD's API reference gives it; NULL when it is not there. */
static inline void *a380x_fmod_symbol(const char *name)
{
    void *symbol = NULL;
#if IBM
    static const char *const library[2] = {"fmod.dll", "fmodL.dll"};   /* FMOD's own names: the library, and the one that logs */
    int i;
    for (i = 0; i < 2 && !symbol; ++i) {
        HMODULE module = GetModuleHandleA(library[i]);
        FARPROC proc = module ? GetProcAddress(module, name) : NULL;
        if (proc) memcpy(&symbol, &proc, sizeof(symbol));
    }
#else
    symbol = dlsym(RTLD_DEFAULT, name);
#endif
    return symbol;
}
/* FMOD_Channel_Set3DDopplerLevel, or NULL (looked up once per translation unit). */
static inline A380XFmodDopplerLevelFn a380x_fmod_doppler_fn(void)
{
    static int looked;
    static A380XFmodDopplerLevelFn fn;
    if (!looked) {
        void *symbol = a380x_fmod_symbol("FMOD_Channel_Set3DDopplerLevel");
        if (symbol) memcpy(&fn, &symbol, sizeof(fn));
        looked = 1;
    }
    return fn;
}

/* 1 when the channel's Doppler is off: FMOD took it. */
static inline int a380x_sound_no_doppler(FMOD_CHANNEL *channel)
{
    A380XFmodDopplerLevelFn fn = channel ? a380x_fmod_doppler_fn() : NULL;
    return fn && fn(channel, 0.0f) == 0;
}

#endif
