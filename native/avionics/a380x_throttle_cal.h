/* SPDX-License-Identifier: GPL-3.0-or-later
 * The pilot's own throttle levers -> thrust lever angle (XPLM-free; test_part_throttle.c). FlyByWire's ThrottleAxisMapping:
 * six detents per lever, each a band of the axis (-1..+1); between two bands the angle runs straight from one to the other.
 * Edited on the flyPad (Settings > Sim Options > Throttle Detents), saved in Output/preferences/A380X-XP12_throttle.prf. */
#ifndef A380X_THROTTLE_CAL_H
#define A380X_THROTTLE_CAL_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a380x_thrust.h"

enum { TCAL_REV, TCAL_REV_IDLE, TCAL_IDLE, TCAL_CLB, TCAL_FLX, TCAL_TOGA, TCAL_DETENTS };
static const double tcal_angle[TCAL_DETENTS] = {-20.0, -6.0, 0.0, 25.0, 35.0, 45.0};
static const char *const tcal_name[TCAL_DETENTS] = {"REV FULL", "REV IDLE", "IDLE", "CLB", "FLX/MCT", "TO/GA"};
#define TCAL_MIN_BAND 10        /* 0.01 */
#define TCAL_MIN_GAP 20         /* 0.02 between two detents */
#define TCAL_TAKE_BACK 0.02     /* 1 % of the lever's way: the lever leads again after the mouse or a key moved it */
#define TCAL_REV_ON (-3.0)      /* half way from IDLE to REV IDLE; stowed again above -1.5 */
#define TCAL_REV_OFF (-1.5)
#define TCAL_IDLE_LEVER 5.0     /* degrees: a reverse button works with the thrust lever at IDLE */
#define TCAL_KEY_STEP 0.15      /* a key moves X-Plane's handle in small steps; a jump is X-Plane's own axis */

typedef struct {
    int on;                              /* 0: the levers follow X-Plane's own axis settings, as without a calibration */
    int axes;                            /* levers of the pilot's quadrant: 1, 2 (engines 1+2, 3+4) or 4 */
    int reverse, toga;                   /* these detents are on the axis */
    int source[4];                       /* index in sim/joystick/joystick_axis_values, -1 = the axis X-Plane calls Throttle */
    int inverted[4];
    int band[4][TCAL_DETENTS][2];        /* low, high of each detent, 1/1000; only the levers that lead (tcal_leader) count */
} A380XThrottleCal;

/* The lever that moves engine 0..3; levers are numbered like the engine they start with (2 axes: 0 and 2, FlyByWire's 1 and 3) */
static inline int tcal_leader(const A380XThrottleCal *c, int engine) { return c->axes == 1 ? 0 : c->axes == 2 ? (engine & 2) : engine; }
static inline int tcal_leads(const A380XThrottleCal *c, int lever) { return tcal_leader(c, lever) == lever; }
static inline int tcal_number(const A380XThrottleCal *c, int lever) { return c->axes == 2 ? lever / 2 + 1 : lever + 1; }   /* "Axis 1".. on the page */
static inline int tcal_reverses(const A380XThrottleCal *c, int lever) { return c->reverse && (c->axes < 4 || lever == 1 || lever == 2); }
static inline int tcal_first(const A380XThrottleCal *c, int lever) { return tcal_reverses(c, lever) ? TCAL_REV : TCAL_IDLE; }
static inline int tcal_last(const A380XThrottleCal *c) { return c->toga ? TCAL_TOGA : TCAL_FLX; }

/* Reverse on the axis: FlyByWire's own numbers (they fit the Thrustmaster quadrant: its IDLE stop is at -0.49). Without it
 * the whole way is forward thrust and the detents are where they are without a calibration (25/45, 35/45). */
static inline void tcal_default_bands(A380XThrottleCal *c)
{
    static const int with[TCAL_DETENTS][2] = {{-1000, -950}, {-850, -750}, {-550, -450}, {-50, 50}, {450, 550}, {950, 1000}};
    static const int without[TCAL_DETENTS][2] = {{-1000, -950}, {-850, -750}, {-1000, -960}, {70, 150}, {520, 600}, {960, 1000}};
    int i;
    for (i = 0; i < 4; ++i) memcpy(c->band[i], c->reverse ? with : without, sizeof(with));
}
/* The other direction: detents set from the lever stay where the lever was, untouched ones keep their numbers */
static inline void tcal_invert(A380XThrottleCal *c, int lever, int inverted)
{
    A380XThrottleCal fresh = *c;
    int i, d;
    if (c->inverted[lever] == inverted) return;
    tcal_default_bands(&fresh);
    c->inverted[lever] = inverted;
    for (i = 0; i < 4; ++i) if (tcal_leader(c, i) == lever) for (d = 0; d < TCAL_DETENTS; ++d) {
        int *b = c->band[i][d], low = b[0];
        if (b[0] == fresh.band[i][d][0] && b[1] == fresh.band[i][d][1]) continue;
        b[0] = -b[1]; b[1] = -low;
    }
}
static inline void tcal_defaults(A380XThrottleCal *c, int axes)
{
    int i;
    memset(c, 0, sizeof(*c));
    c->axes = axes == 1 || axes == 2 ? axes : 4;
    c->reverse = c->axes > 1;
    c->toga = 1;
    for (i = 0; i < 4; ++i) c->source[i] = -1;
    tcal_default_bands(c);
}

/* NULL: it can be used; else why not, in words for the pilot */
static inline const char *tcal_error(const A380XThrottleCal *c, char *text, size_t size)
{
    int lever, d, first;
    if (c->axes != 1 && c->axes != 2 && c->axes != 4) { snprintf(text, size, "Choose 1, 2 or 4 axes"); return text; }
    for (lever = 0; lever < 4; ++lever) if (tcal_leads(c, lever)) {
        const int n = tcal_number(c, lever);
        first = tcal_first(c, lever);
        for (d = first; d <= tcal_last(c); ++d) {
            const int *b = c->band[lever][d];
            if (b[0] < -1000 || b[1] > 1000 || b[1] - b[0] < TCAL_MIN_BAND) {
                snprintf(text, size, "Axis %d: the range of %s is not possible", n, tcal_name[d]);
                return text;
            }
            if (d > first && b[1] < c->band[lever][d - 1][0]) {
                snprintf(text, size, "Axis %d: %s is below %s; set it again or invert the axis", n, tcal_name[d], tcal_name[d - 1]);
                return text;
            }
            if (d > first && b[0] - c->band[lever][d - 1][1] < TCAL_MIN_GAP) {
                snprintf(text, size, "Axis %d: %s and %s are too close together", n, tcal_name[d - 1], tcal_name[d]);
                return text;
            }
        }
    }
    return NULL;
}

/* Lever position -1..+1 -> thrust lever angle, before the engine's own limits (engines 1 and 4 have no reverser) */
static inline double tcal_lever_angle(const A380XThrottleCal *c, int lever, double v)
{
    int d, last = tcal_last(c);
    double x = v * 1000.0;
    for (d = tcal_first(c, lever); d < last; ++d) {
        double from = c->band[lever][d][1], to = c->band[lever][d + 1][0];
        if (x <= from) return tcal_angle[d];
        if (x < to) return tcal_angle[d] + (tcal_angle[d + 1] - tcal_angle[d]) * (x - from) / (to - from);
    }
    return tcal_angle[last];
}

/* Which axis each lever is: the chosen one, else X-Plane's throttle axes in the order Throttle 1..4, Throttle (all) that no
 * other lever has. assign: sim/joystick/joystick_axis_assignments; what flies or steers the aircraft (pitch, roll, yaw, the two
 * brake pedals, the nose wheel tiller) is never a throttle lever, also not when another device now has the place of the chosen
 * axis. */
static inline int tcal_is_stick(int assigned) { return (assigned >= 1 && assigned <= 3) || assigned == 6 || assigned == 7 || assigned == 37; }
static inline void tcal_axes_of(const A380XThrottleCal *c, const int *assign, int count, int axis[4])
{
    static const int order[5] = {20, 21, 22, 23, 4};
    int lever, k, i, j, taken;
    for (lever = 0; lever < 4; ++lever) {
        i = tcal_leads(c, lever) ? c->source[lever] : -1;
        axis[lever] = i >= 0 && i < count && !tcal_is_stick(assign[i]) ? i : -1;
    }
    for (k = 0; k < 5; ++k) for (i = 0; i < count; ++i) if (assign[i] == order[c->axes == 1 ? (k + 4) % 5 : k]) {
        for (taken = 0, j = 0; j < 4; ++j) taken |= axis[j] == i;
        if (taken) continue;
        for (lever = 0; lever < 4; ++lever)
            if (tcal_leads(c, lever) && axis[lever] < 0 && c->source[lever] < 0) { axis[lever] = i; break; }
    }
}

/* "Detect" begins with lever `lever` at IDLE, then the pilot pushes it forward; the axis that moved by a third of its way is
 * the lever, and the way it went tells its direction. raw: sim/joystick/joystick_axis_values, 0..1, below 0 = no such device */
#define TCAL_AXES_MAX 500
#define TCAL_FIND_WAY 0.35
#define TCAL_FIND_SECONDS 20.0
typedef struct { int lever; double left; float from[TCAL_AXES_MAX]; } A380XThrottleFind;   /* left > 0: looking */
static inline void tcal_find_start(A380XThrottleFind *f, int lever, const float *raw, int count)
{
    memset(f, 0, sizeof(*f));
    f->lever = lever; f->left = TCAL_FIND_SECONDS;
    memcpy(f->from, raw, sizeof(float) * (size_t)(count < TCAL_AXES_MAX ? count : TCAL_AXES_MAX));
}
static inline int tcal_find_step(A380XThrottleFind *f, A380XThrottleCal *c, const float *raw, const int *assign, int count, double dt)
{
    int i, found = -1, axis[4];                          /* returns 1 found, -1 nothing moved in time, 0 still looking */
    double way = TCAL_FIND_WAY;
    if (f->left <= 0.0) return 0;
    for (i = 0; i < count && i < TCAL_AXES_MAX; ++i) {
        if (!(raw[i] >= 0.0f) || !(f->from[i] >= 0.0f) || tcal_is_stick(assign[i])) continue;
        if (fabs((double)raw[i] - (double)f->from[i]) >= way) { way = fabs((double)raw[i] - (double)f->from[i]); found = i; }
    }
    if (found < 0) return (f->left -= dt) <= 0.0 ? -1 : 0;
    tcal_axes_of(c, assign, count, axis);                /* detents set with this axis stay where the lever was */
    i = raw[found] < f->from[found];
    if (axis[f->lever] == found) tcal_invert(c, f->lever, i); else c->inverted[f->lever] = i;
    for (i = 0; i < 4; ++i) if (c->source[i] == found) c->source[i] = -1;
    c->source[f->lever] = found;
    f->left = 0.0;
    return 1;
}

/* Who moves engine i's lever: the pilot's own one, until the mouse, a key or a command takes it (tcal_let_go) or it is
 * unplugged; it leads again as soon as it moves by 1 %. After loading it leads at once. */
typedef struct {
    int leads[4], seen[4], reversing[4];
    double at[4];
    int busy[4];                         /* X-Plane's own axis writes this engine's handle all the time: that is no key */
    int down[5];                         /* the hold buttons pressed now: of both reversers, of number 1..4 */
    int full[4], out[4];                 /* engines 2 and 3: MAX REV by a held button, out by the toggle */
    int wait[4];                         /* the lever was forward while a button had the reversers out: it gives no thrust
                                          * before it has been back at IDLE, also after a bounce */
} A380XThrottleHands;
static inline void tcal_let_go(A380XThrottleHands *h, int i) { h->leads[i] = 0; h->at[i] = NAN; }
static inline int tcal_follow(A380XThrottleHands *h, int i, double v)
{
    if (!isfinite(v)) { tcal_let_go(h, i); return 0; }
    if (!h->seen[i]) { h->seen[i] = h->leads[i] = 1; }
    else if (!h->leads[i]) {
        if (!isfinite(h->at[i])) h->at[i] = v;
        else if (fabs(v - h->at[i]) > TCAL_TAKE_BACK) h->leads[i] = 1;
    }
    return h->leads[i];
}
/* The angle of engine i (0..3): reverse only on the inner engines, never less than REV IDLE, with a hysteresis */
static inline double tcal_engine_angle(const A380XThrottleCal *c, A380XThrottleHands *h, int i, double v)
{
    double angle = tcal_lever_angle(c, tcal_leader(c, i), v);
    h->reversing[i] = (i == 1 || i == 2) && angle <= (h->reversing[i] ? TCAL_REV_OFF : TCAL_REV_ON);
    return h->reversing[i] ? fmin(angle, tcal_angle[TCAL_REV_IDLE]) : fmax(angle, 0.0);
}

/* sim/engines/thrust_reverse_hold and thrust_reverse_toggle. number 0: both reversers. 1..4: the engine; 1 and 4 have no
 * reverser and stand for the inner engine of their side. Calibrated quadrants with fewer levers have a button on each lever,
 * for what this lever moves: one lever moves both, two are 1 and 2 (or 3 and 4) from the left. */
static inline int tcal_button_engine(const A380XThrottleCal *c, int number, int i)
{
    if (!number || (c->on && c->axes == 1)) return 1;
    return (c->on && c->axes == 2 ? 2 - number % 2 : (number + 1) / 2) == i;
}
static inline int tcal_held(const A380XThrottleCal *c, const A380XThrottleHands *h, int i)
{
    int n, held = 0;
    for (n = 0; n < 5; ++n) held |= h->down[n] && tcal_button_engine(c, n, i);
    return held;
}
/* A flag, no count: after a release that was lost the next one ends the reverse */
static inline void tcal_press_hold(A380XThrottleHands *h, int number, int down) { h->down[number] = down; }
static inline void tcal_press_toggle(const A380XThrottleCal *c, A380XThrottleHands *h, A380XThrust *t, int number)
{
    int i, out = 0;
    for (i = 1; i <= 2; ++i) if (tcal_button_engine(c, number, i)) out |= t->reverse[i].value > 0.0;
    for (i = 1; i <= 2; ++i) if (tcal_button_engine(c, number, i)) {
        if (out ? t->reverse[i].value <= 0.0 : t->reverse_inhibited || t->lever[i].value > TCAL_IDLE_LEVER) continue;
        h->out[i] = !out;
        if (!out && h->leads[i]) h->seen[i] = 0;          /* the lever goes on leading: after a bounce it may still be forward */
        a380x_thrust_axis(t, i, out ? 0.0 : tcal_angle[TCAL_REV_IDLE]);
        t->dirty[i] = 1;
    }
}
static inline int tcal_connected(const A380XThrottleCal *c, const double lever[4])
{
    int i;
    for (i = 0; i < 4; ++i) if (tcal_leads(c, i) && isfinite(lever[i])) return 1;
    return 0;
}
/* The angle the pilot's own lever gives engine i now; NAN: it does not move it. inner: the engine with the reverser on its side */
static inline double tcal_hand(const A380XThrottleCal *c, A380XThrottleHands *h, int i, int inner, double v)
{
    double angle;
    int button;
    if (!tcal_follow(h, i, v)) return NAN;
    angle = tcal_engine_angle(c, h, i, v);
    button = (h->out[inner] || h->full[inner]) && tcal_leader(c, i) == tcal_leader(c, inner);
    if (angle <= TCAL_IDLE_LEVER) h->wait[i] = 0; else if (button) h->wait[i] = 1;
    /* Out by the toggle: the way forward sets how much, or the lever's own reverse range */
    if (h->out[i]) return fmin(angle, tcal_angle[TCAL_REV_IDLE] - 14.0 * fmax(angle, 0.0) / tcal_angle[tcal_last(c)]);
    return button || h->wait[i] ? fmin(angle, 0.0) : angle;
}
/* One frame of the levers after X-Plane's handles were read (c off, or none of its levers connected: X-Plane's own axis
 * settings, as before). lever: each lever's position -1..+1, NAN = not connected; keys: a throttle key command is held or
 * was just released. Every lever is set once per frame: twice would be two detents, with their clicks. */
static inline void tcal_frame(const A380XThrottleCal *c, A380XThrottleHands *h, A380XThrust *t, const double lever[4],
                              const A380XXpLever read[4], int keys)
{
    static const int order[4] = {1, 2, 0, 3};             /* a reverser before the outer engine of its side */
    const int own = c->on && tcal_connected(c, lever);
    int k, i;
    for (i = 1; i <= 2; ++i) if (t->reverse[i].value <= 0.0) h->out[i] = h->full[i] = 0;   /* stowed by the mouse, a command or in flight */
    if (!own) {
        A380XXpLever x[4];
        memcpy(x, read, sizeof(x));
        for (i = 1; i <= 2; ++i) if (h->full[i] && tcal_held(c, h, i)) x[i] = t->written[i];   /* the button counts, not X-Plane's axis */
        a380x_thrust_sync_external(t, x);
        for (i = 0; i < 4; ++i) tcal_let_go(h, i);        /* plugged in again: it leads when it moves */
    }
    for (k = 0; k < 4; ++k) {
        const int inner = (i = order[k]) < 2 ? 1 : 2, moved = t->written_valid && a380x_thrust_xp_differs(read[i], t->written[i]);
        double angle = NAN;                               /* NAN: the lever stays where it is */
        int keyed = 0;
        if (own) {
            if (!keys) h->busy[i] = moved;
            if (t->dirty[i]) tcal_let_go(h, i);           /* the mouse or a command moved it since the last frame */
            else if (keys && moved && !h->busy[i] && !read[i].reverse && !t->written[i].reverse
                     && fabs(read[i].ratio - t->written[i].ratio) <= TCAL_KEY_STEP) {
                a380x_detent_lever_set(&t->lever[i], a380x_thrust_ratio_to_tla(&t->cal, read[i].ratio));
                t->written[i] = read[i];
                tcal_let_go(h, i);
            }
            /* A go-around by key, mouse or command: from now on the lever counts again where it is */
            if (!h->leads[i] && t->lever[i].value >= A380X_TLA_CL) h->wait[i] = 0;
            angle = tcal_hand(c, h, i, inner, lever[tcal_leader(c, i)]);
            keyed = keys && !h->leads[i] && !a380x_thrust_xp_differs(read[i], t->written[i]);
        }
        if (i == inner) {
            if (!t->reverse_inhibited && tcal_held(c, h, i) && (h->full[i] || (isfinite(angle) ? angle : t->lever[i].value) <= TCAL_IDLE_LEVER)) {
                h->full[i] = 1;
                angle = tcal_angle[TCAL_REV];
            } else if (h->full[i]) {                      /* released, or airborne again */
                h->full[i] = 0;
                if (!isfinite(angle)) angle = 0.0;
            }
        }
        if (isfinite(angle)) a380x_thrust_axis(t, i, angle);
        /* A key's steps are smaller than a detent is wide: they add up in X-Plane's handle until the key is let go */
        if (isfinite(angle) || (own && !keyed)) a380x_thrust_keep(t, i, read[i]);
    }
    if (own) {
        t->written_valid = 1;
        if (!t->synced) {                                 /* the levers found at load are not detent entries */
            for (i = 0; i < 4; ++i) { a380x_detent_lever_rearm(&t->lever[i]); a380x_detent_lever_rearm(&t->reverse[i]); }
            t->synced = 1;
        }
    }
}

/* ---- The file ("Detect" and the page work on a copy; this is what is saved) ---- */
static inline int tcal_write(const A380XThrottleCal *c, FILE *f)
{
    int i, d;
    fprintf(f, "A380X_THROTTLE 1\non %d\naxes %d\nreverse %d\ntoga %d\n", c->on != 0, c->axes, c->reverse != 0, c->toga != 0);
    for (i = 0; i < 4; ++i) {
        fprintf(f, "lever %d source %d inverted %d bands", i + 1, c->source[i], c->inverted[i] != 0);
        for (d = 0; d < TCAL_DETENTS; ++d) fprintf(f, " %d %d", c->band[i][d][0], c->band[i][d][1]);
        fputc('\n', f);
    }
    fputs("end\n", f);
    return !ferror(f);
}
/* Strict: every line once and in this order, whole numbers in range, nothing else; 0 = not used, *c unchanged */
static inline int tcal_read(FILE *f, A380XThrottleCal *c)
{
    A380XThrottleCal r;
    char line[256], text[96], tail[2];
    int i, d, n, used, *b;
    memset(&r, 0, sizeof(r));
#define TCAL_LINE(format, value) (!fgets(line, sizeof(line), f) || sscanf(line, format " %1s", value, tail) != 1)
    if (!fgets(line, sizeof(line), f) || (strcmp(line, "A380X_THROTTLE 1\n") && strcmp(line, "A380X_THROTTLE 1\r\n"))) return 0;
    if (TCAL_LINE("on %d", &r.on) || TCAL_LINE("axes %d", &r.axes) || TCAL_LINE("reverse %d", &r.reverse) || TCAL_LINE("toga %d", &r.toga)) return 0;
#undef TCAL_LINE
    for (i = 0; i < 4; ++i) {
        const char *p = line;
        used = 0;
        if (!fgets(line, sizeof(line), f) || sscanf(p, "lever %d source %d inverted %d bands%n", &n, &r.source[i], &r.inverted[i], &used) != 3 || !used || n != i + 1) return 0;
        for (p += used, d = 0, b = r.band[i][0]; d < 2 * TCAL_DETENTS; ++d, p += used)
            if (sscanf(p, " %d%n", &b[d], &used) != 1 || b[d] < -1000 || b[d] > 1000) return 0;
        if (sscanf(p, " %1s", tail) == 1 || r.source[i] < -1 || r.source[i] >= 500 || (r.inverted[i] & ~1)) return 0;
    }
    if (!fgets(line, sizeof(line), f) || strncmp(line, "end", 3) || line[3 + strspn(line + 3, "\r\n")] || fgets(line, sizeof(line), f)) return 0;
    if (((r.on | r.reverse | r.toga) & ~1) || tcal_error(&r, text, sizeof(text))) return 0;
    *c = r;
    return 1;
}
#endif
