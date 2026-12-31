/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380 cockpit aurals decision core (see a380x_aurals.h, docs/COCKPIT_AURALS.md). XPLM-free.
 */
#include "a380x_aurals.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

const int aur_ra_threshold_ft[AUR_RA_COUNT] = {2500, 2000, 1000, 500, 400, 300, 200, 100, 90, 80,
                                               70, 60, 50, 40, 30, 20, 10, 5};

#define AUR_FAR 1e9          /* invalid altitude: treated as above every threshold (arms them) */
#define AUR_QUEUE_LIMIT 1.0  /* s a waiting callout may wait for the voice before it is dropped */

/* A threshold re-arms only after climbing this far above it (no repeats from noise or bounces). */
static double ra_rearm(int threshold)
{
    return threshold >= 1000 ? 100.0 : threshold >= 100 ? 20.0 : 3.0 + 0.1 * threshold;
}

static int voice_priority(int s)
{
    switch (s) {
    case AUR_STALL: return 7;
    case AUR_TERRAIN_AHEAD: return 6;
    case AUR_MINIMUM: return 5;
    case AUR_HUNDRED_ABOVE: return 4;
    case AUR_RETARD: case AUR_TRAFFIC: case AUR_AUTOBRAKE_OFF: return 3;
    case AUR_V1: case AUR_SINK_RATE: case AUR_GLIDESLOPE: case AUR_TOO_LOW_GEAR: case AUR_TOO_LOW_FLAPS: return 1;
    default: return s >= AUR_RA_2500 && s <= AUR_RA_5 ? 2 : 0;
    }
}

int aurals_is_voice(AurSample s) { return s >= AUR_RA_2500 && s <= AUR_AUTOBRAKE_OFF; }

unsigned aurals_ra_off(const char *pins)
{
    /* FBW AutoCallOuts.ts, A380XRadioAutoCallOutFlags. 2500 has a pin for each of its two wordings (0 and 1); pin 5
     * would make 500 depend on the glideslope and has no switch on the flyPad. */
    static const unsigned pin[AUR_RA_COUNT] = {
        3u << 0, 1u << 2, 1u << 3, 1u << 4, 1u << 6, 1u << 7, 1u << 8, 1u << 9, 1u << 10, 1u << 11,
        1u << 12, 1u << 13, 1u << 14, 1u << 15, 1u << 16, 1u << 17, 1u << 18, 1u << 19};
    unsigned off = 0;
    unsigned long on;
    char *end;
    int i;
    if (*pins < '0' || *pins > '9') return 0;
    on = strtoul(pins, &end, 10);
    if (*end) return 0;
    for (i = 0; i < AUR_RA_COUNT; ++i) if (!(on & pin[i])) off |= 1u << i;
    return off;
}

void aurals_init(Aurals *a)
{
    memset(a, 0, sizeof(*a));
    a->voice = -1;
    a->pending = -1;
    a->prev_seatbelt = -1;
    a->last_ra = a->last_baro = AUR_FAR;
}

void aurals_set_length(Aurals *a, AurSample s, double seconds)
{
    if ((int)s >= 0 && s < AUR_COUNT) a->seconds[s] = isfinite(seconds) && seconds > 0.0 ? seconds : 0.0;
}

void aurals_voice_silenced(Aurals *a)
{
    a->voice = -1;
    a->pending = -1;
}

static int voice_busy(const Aurals *a) { return a->voice >= 0 && a->clock < a->voice_until; }

static void start_voice(Aurals *a, int s, AurOutputs *out)
{
    out->start[s] = 1;
    a->voice = s;
    a->voice_until = a->clock + a->seconds[s] + 0.05;
}

/* Ask for a callout on the single voice channel. */
static void request_voice(Aurals *a, int s, AurOutputs *out)
{
    int p = voice_priority(s);
    if (a->seconds[s] <= 0.0) return;
    if (!voice_busy(a)) { start_voice(a, s, out); return; }
    if (p >= voice_priority(AUR_MINIMUM) && p > voice_priority(a->voice) && !a->spoken[a->voice]) {
        if (out->start[a->voice]) out->start[a->voice] = 0;   /* requested this cycle, never started */
        else out->stop_voice = 1;
        start_voice(a, s, out);
        return;
    }
    if (a->pending < 0 || p >= voice_priority(a->pending)) {
        a->pending = s;
        a->pending_since = a->clock;
    }
}

/* silent: thresholds are still consumed, nothing is called (stall, or a minimums callout now). */
static void radio_altitude_callouts(Aurals *a, const AurInputs *in, int ra_ok, double ra, int silent,
                                    AurOutputs *out)
{
    double retard_height = in->ap_engaged ? 10.0 : 20.0;
    int i, fire = -1, descending = ra_ok && ra < a->last_ra - 1e-6;
    for (i = 0; i < AUR_RA_COUNT; ++i) {
        int t = aur_ra_threshold_ft[i];
        if (ra > t + ra_rearm(t)) a->ra_armed[i] = 1;
        else if (ra_ok && a->ra_armed[i] && ra <= t) {
            a->ra_armed[i] = 0;
            /* Several thresholds crossed in one step: only the lowest is called. RETARD replaces the
             * numeric callouts below its height for the rest of the approach. A height switched off on
             * the flyPad is passed silently (FBW LegacyGpws.ts). */
            if (descending && !in->on_ground && !(a->retard_called && t <= retard_height) &&
                !(in->ra_off & 1u << i)) fire = i;
        }
    }
    if (fire >= 0 && !silent) request_voice(a, AUR_RA_2500 + fire, out);
}

/* Returns 1 when HUNDRED ABOVE or MINIMUM was called: it replaces that cycle's altitude callout. */
static int minimums_callouts(Aurals *a, const AurInputs *in, int ra_ok, int silent, AurOutputs *out)
{
    int called = 0;
    int kind = 0, alt_ok = 0;
    double ref = 0.0, alt = AUR_FAR, last = AUR_FAR;
    if (in->dh_valid && isfinite(in->dh_ft) && in->dh_ft > 0.0) { kind = 1; ref = in->dh_ft; }
    else if (in->mda_valid && isfinite(in->mda_ft)) { kind = 2; ref = in->mda_ft; }
    if (kind != a->min_kind || fabs(ref - a->min_ref) > 0.5) {
        a->min_kind = kind; a->min_ref = ref;
        a->hundred_armed = a->minimum_armed = 0;
    }
    if (kind == 1) { alt_ok = ra_ok; alt = in->ra_ft; last = a->last_ra; }
    else if (kind == 2) { alt_ok = in->baro_valid && isfinite(in->baro_ft); alt = in->baro_ft; last = a->last_baro; }
    if (!kind || !alt_ok) return 0;
    if (alt > ref + 150.0) a->hundred_armed = 1;
    if (alt > ref + 50.0) a->minimum_armed = 1;
    if (a->hundred_armed && alt <= ref + 100.0) {
        a->hundred_armed = 0;
        if (alt < last && !in->on_ground && !silent) { request_voice(a, AUR_HUNDRED_ABOVE, out); called = 1; }
    }
    if (a->minimum_armed && alt <= ref) {
        a->minimum_armed = 0;
        if (alt < last && !in->on_ground && !silent) { request_voice(a, AUR_MINIMUM, out); called = 1; }
    }
    return called;
}

/* RETARD at 20 ft (manual landing) or 10 ft (A/P engaged) while a thrust lever is above IDLE,
 * repeated until the levers reach IDLE (at most six calls). */
static void retard_callout(Aurals *a, const AurInputs *in, int ra_ok, double ra, int silent, AurOutputs *out)
{
    double height = in->ap_engaged ? 10.0 : 20.0;
    if (ra > height + 10.0) a->retard_armed = 1;
    if (ra > height + 30.0) a->retard_called = 0;
    if (a->retard_armed && ra_ok && ra <= height && ra < a->last_ra && !in->on_ground) {
        a->retard_armed = 0;
        if (in->thrust_above_idle) {
            a->retard_active = a->retard_called = 1;
            a->retard_count = 0; a->retard_next = a->clock;
        }
    }
    if (!a->retard_active) return;
    if (!in->thrust_above_idle || a->retard_count >= 6 || (ra_ok && ra > height + 30.0)) {
        a->retard_active = 0;
        return;
    }
    if (a->clock >= a->retard_next) {
        if (!silent) request_voice(a, AUR_RETARD, out);
        ++a->retard_count;
        a->retard_next = a->clock + a->seconds[AUR_RETARD] + 0.6;
    }
}

/* GPWS modes 1 and 2, active 10..2450 ft RA airborne. Port of FBW A380 LegacyGpws.ts
 * (fbw-a380x/src/systems/systems-host/Misc/LegacyGpws.ts, GPL-3.0): mode 1 PULL UP when
 * RA <= 1.3 SR - 1940 (SR < 1700 fpm) or 0.4 SR - 410, SR = sink rate > 1000 fpm, low-pass 1 s and for 0.3 s (gusts);
 * mode 2 when the terrain closure rate (RA rate, low-pass 0.5 s) stays in its envelope for 2.5 s. FBW keeps mode 2
 * off because of an MSFS terrain-height artefact; X-Plane's radio altitude is the real terrain under the
 * aircraft, so it is enabled here, but as the last line behind the terrain look-ahead (a380x_taws.h) and calm
 * enough for a normal approach over hills or an embankment before the runway: never with the gear down, below 1250 ft
 * (the limit of computers that also look ahead), below 775 ft with landing flaps or while an ILS is followed.
 * Returns 1 while PULL UP applies. */
static int gpws_update(Aurals *a, const AurInputs *in, int ra_ok, double ra)
{
    double dt = isfinite(in->dt) && in->dt > 0.0 && in->dt < 1.0 ? in->dt : 0.0;
    double sink = isfinite(in->vs_fpm) ? -in->vs_fpm : 0.0, closure, upper_rate;
    int mode1 = 0, boundary = 0;
    sink = a->gpws_sink += (sink - a->gpws_sink) * (a->gpws_last_ra_valid ? dt : 1.0);
    if (ra_ok && a->gpws_last_ra_valid && dt > 0.0) {
        double rate = (ra - a->gpws_last_ra) / (dt * fmax(1.0, in->time_rate)) * 60.0;
        if (fabs(ra - a->gpws_last_ra) > 500.0) a->gpws_ra_rate = 0.0;   /* put somewhere else */
        else a->gpws_ra_rate += (rate - a->gpws_ra_rate) * fmin(1.0, dt / 0.5);
    } else if (!ra_ok) a->gpws_ra_rate = 0.0;
    a->gpws_last_ra_valid = ra_ok; a->gpws_last_ra = ra;
    if (!ra_ok || in->on_ground || in->gpws_inhibit || ra < 10.0 || ra > 2450.0) { a->gpws_mode1_time = a->gpws_mode2_time = 0.0; return 0; }
    if (sink > 1000.0) {
        double pull_up_alt = sink < 1700.0 ? 1.3 * sink - 1940.0 : 0.4 * sink - 410.0;
        mode1 = ra <= pull_up_alt;
    }
    closure = -a->gpws_ra_rate;
    upper_rate = closure < 3500.0 ? 0.7937 * closure - 1557.5 : 0.19166 * closure + 610.0;
    if (closure > 2000.0 && !in->gear_down) {
        if (!in->landing_flaps && !in->on_ils) boundary = ra < 1250.0 && ra < upper_rate;
        else boundary = ra < 775.0 && ra < upper_rate && closure < 10000.0;
    }
    a->gpws_mode1_time = mode1 ? a->gpws_mode1_time + dt : 0.0;
    a->gpws_mode2_time = boundary ? a->gpws_mode2_time + dt : 0.0;
    return a->gpws_mode1_time > 0.3 || a->gpws_mode2_time > 2.5;
}

void aurals_update(Aurals *a, const AurInputs *in, AurOutputs *out)
{
    int ra_ok = in->ra_valid && isfinite(in->ra_ft);
    double ra = ra_ok ? in->ra_ft : AUR_FAR;
    int stall, seatbelt, minimums, autobrake_off = in->autobrake_off && !a->prev_autobrake_off;
    memset(out, 0, sizeof(*out));
    if (isfinite(in->dt) && in->dt > 0.0 && in->dt < 1.0) a->clock += in->dt;
    if (!in->powered) {
        /* Unpowered FWS: no aurals; edges are consumed so nothing fires at power-up. */
        a->was_powered = 0; a->powered_for = 0.0;
        if (voice_busy(a)) out->stop_voice = 1;
        a->voice = a->pending = -1;
        a->retard_active = 0;
        a->port_stall = 0;
        a->gpws_pull_up = 0; a->gpws_mode1_time = a->gpws_mode2_time = 0.0; a->gpws_last_ra_valid = 0; a->gpws_ra_rate = 0.0;
        a->gpws_mode_pull_up = 0; a->taws_caution_active = 0;
        a->prev_v1 = (unsigned char)(in->v1 != 0);
        a->prev_cchord_once = (unsigned char)(in->cchord_once != 0);
        a->prev_reversion = (unsigned char)(in->mode_reversion != 0);
        a->prev_downgrade = (unsigned char)(in->capability_downgrade != 0);
        a->prev_single_chime = (unsigned char)(in->single_chime != 0);
        a->prev_autobrake_off = (unsigned char)(in->autobrake_off != 0);
        a->prev_seatbelt = -1;
        a->last_ra = ra;
        a->last_baro = in->baro_valid && isfinite(in->baro_ft) ? in->baro_ft : AUR_FAR;
        return;
    }
    if (!a->was_powered) { a->was_powered = 1; a->powered_for = 0.0; }
    else if (isfinite(in->dt) && in->dt > 0.0 && in->dt < 1.0) a->powered_for += in->dt;

    /* Port stall warning: below VSW (re-arms 3 kt above it) or at the flight model's stall AoA,
     * airborne above 60 kt. */
    if (in->on_ground || !in->cas_valid || !isfinite(in->cas_kt) || in->cas_kt <= 60.0) a->port_stall = 0;
    else {
        int slow = isfinite(in->vsw_kt) && in->vsw_kt > 60.0 &&
                   in->cas_kt < in->vsw_kt + (a->port_stall ? 3.0 : 0.0);
        a->port_stall = slow || in->aoa_stall_warning;
    }
    /* Stall, then GPWS PULL UP: looped, silence the synthetic voice while they last. */
    stall = (in->stall || a->port_stall) && a->seconds[AUR_STALL] > 0.0;
    a->gpws_mode_pull_up = gpws_update(a, in, ra_ok, ra);
    /* GPWS modes 1/2 or the TAWS look-ahead warning ("TERRAIN AHEAD, PULL UP"): the PULL UP loop. */
    a->gpws_pull_up = (a->gpws_mode_pull_up || in->taws_warning) && a->seconds[AUR_PULL_UP] > 0.0;
    if (stall || a->gpws_pull_up) {
        if (voice_busy(a)) out->stop_voice = 1;
        a->voice = a->pending = -1;
        if (stall) out->loop[AUR_STALL] = 1;
        else out->loop[AUR_PULL_UP] = 1;
        stall = 1;   /* below: callouts consumed silently */
    }

    /* TAWS caution ("TERRAIN AHEAD"): at its start, then every 7 s while it lasts (Honeywell), below
     * the warning and the stall; only when that recording is installed (request_voice). */
    if (in->taws_caution && !stall) {
        if (!a->taws_caution_active || a->clock >= a->taws_caution_next) {
            request_voice(a, AUR_TERRAIN_AHEAD, out);
            a->taws_caution_next = a->clock + 7.0;
        }
        a->taws_caution_active = 1;
    } else a->taws_caution_active = 0;

    minimums = minimums_callouts(a, in, ra_ok, stall, out);
    radio_altitude_callouts(a, in, ra_ok, ra, stall || minimums, out);
    retard_callout(a, in, ra_ok, ra, stall, out);
    if (in->v1 && !a->prev_v1 && !stall) request_voice(a, AUR_V1, out);
    if (in->traffic && !stall) request_voice(a, AUR_TRAFFIC, out);
    if (autobrake_off && !stall) request_voice(a, AUR_AUTOBRAKE_OFF, out);
    if (in->too_low_gear && !stall) request_voice(a, AUR_TOO_LOW_GEAR, out);
    if (in->too_low_flaps && !stall) request_voice(a, AUR_TOO_LOW_FLAPS, out);
    if (in->sink_rate && !stall) request_voice(a, AUR_SINK_RATE, out);
    if (in->glideslope && !stall) request_voice(a, AUR_GLIDESLOPE, out);

    /* A waiting callout starts when the voice is free, unless it has become stale. */
    if (a->pending >= 0 && !voice_busy(a)) {
        int s = a->pending;
        a->pending = -1;
        if (!stall && a->clock - a->pending_since <= AUR_QUEUE_LIMIT) start_voice(a, s, out);
    }

    /* Attention getters (independent channels). */
    if (in->crc && a->seconds[AUR_CRC] > 0.0) out->loop[AUR_CRC] = 1;
    if (in->cavalry && a->seconds[AUR_CAVALRY] > 0.0) out->loop[AUR_CAVALRY] = 1;
    if (in->cchord_cont && a->seconds[AUR_CCHORD] > 0.0) out->loop[AUR_CCHORD] = 1;
    else if (in->cchord_once && !a->prev_cchord_once && a->seconds[AUR_CCHORD] > 0.0) out->start[AUR_CCHORD] = 1;
    /* Triple click: FMA mode reversion, or a landing capability downgrade (rising edges; both in
     * one frame give one click). */
    if (((in->mode_reversion && !a->prev_reversion) || (in->capability_downgrade && !a->prev_downgrade)) &&
        a->seconds[AUR_TRIPLE_CLICK] > 0.0)
        out->start[AUR_TRIPLE_CLICK] = 1;
    /* The single chime: an amber caution of the ECAM, and the FMS TIME MARKER with the aural option (FCOM
     * DSC-22-FMS-20-30). AUTO BRK OFF has a voice in its place; without that recording it is the chime again, so that
     * MASTER CAUT never comes without a sound. */
    if (((in->single_chime && !a->prev_single_chime) || in->time_marker ||
         (autobrake_off && a->seconds[AUR_AUTOBRAKE_OFF] <= 0.0)) && a->seconds[AUR_SINGLE_CHIME] > 0.0)
        out->start[AUR_SINGLE_CHIME] = 1;
    if (in->seatbelt_valid) {
        seatbelt = in->seatbelt_sign > 0;
        if (a->prev_seatbelt >= 0 && seatbelt != a->prev_seatbelt && a->powered_for >= 5.0 &&
            a->seconds[AUR_SEATBELT] > 0.0)
            out->start[AUR_SEATBELT] = 1;
        a->prev_seatbelt = seatbelt;
    }

    a->prev_v1 = (unsigned char)(in->v1 != 0);
    a->prev_cchord_once = (unsigned char)(in->cchord_once != 0);
    a->prev_reversion = (unsigned char)(in->mode_reversion != 0);
    a->prev_downgrade = (unsigned char)(in->capability_downgrade != 0);
    a->prev_single_chime = (unsigned char)(in->single_chime != 0);
    a->prev_autobrake_off = (unsigned char)(in->autobrake_off != 0);
    a->last_ra = ra;
    a->last_baro = in->baro_valid && isfinite(in->baro_ft) ? in->baro_ft : AUR_FAR;
}

/* Strict RIFF/WAVE: PCM 16-bit mono, 8-48 kHz, at most 12 s; the samples are copied (malloc). */
int aurals_parse_wav(const unsigned char *b, size_t n, short **data, unsigned *bytes, int *rate)
{
    size_t at = 12;
    int have_format = 0;
    *data = NULL; *bytes = 0; *rate = 0;
    if (n < 44 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return 0;
    while (at + 8 <= n) {
        uint32_t size = (uint32_t)b[at + 4] | (uint32_t)b[at + 5] << 8 | (uint32_t)b[at + 6] << 16 | (uint32_t)b[at + 7] << 24;
        const unsigned char *body = b + at + 8;
        if (size > n - at - 8) return 0;
        if (!memcmp(b + at, "fmt ", 4) && size >= 16) {
            int format = body[0] | body[1] << 8, channels = body[2] | body[3] << 8, bits = body[14] | body[15] << 8;
            *rate = (int)((uint32_t)body[4] | (uint32_t)body[5] << 8 | (uint32_t)body[6] << 16 | (uint32_t)body[7] << 24);
            if (format != 1 || channels != 1 || bits != 16 || *rate < 8000 || *rate > 48000) return 0;
            have_format = 1;
        } else if (!memcmp(b + at, "data", 4) && have_format) {
            if (size < 2 || size > (uint32_t)*rate * 2u * 12u) return 0;
            *data = (short *)malloc(size);
            if (!*data) return 0;
            memcpy(*data, body, size);
            *bytes = size & ~1u;
            return 1;
        }
        at += 8 + size + (size & 1u);
    }
    return 0;
}
