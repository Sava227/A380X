/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The pictures Windows itself hands over of the display pages (Windows.Graphics.Capture, a380x_xpkit_host_win.cpp): their way into
 * the shared memory, their comparison with an ordinary snapshot of the page, and when they are believed. Plain C without a word of
 * Windows, so that test_part_picture.c plays every case on any computer.
 *
 * "Direct" are Windows' own pictures: one for every change of the page. "Snapshots" are the way before: the browser packs a PNG, about
 * five a second. A display begins with snapshots and takes the direct pictures as soon as they come. Then the page is held still for a
 * moment now and then and both are compared: two seconds after the start, again until a lit page has been seen, and later when no picture
 * has come for a while (nothing to show, or stuck?) or the newest one is black.
 *  - black pictures, or quite different ones, twice: snapshots until the helper ends;
 *  - an old picture: the snapshot is shown. The page went on and still no picture came: snapshots, and another attempt later;
 *  - no picture at all, or a call that failed (monitor off, PC locked, graphics driver started again): the same.
 * Another attempt comes after a second, a minute, then every ten minutes, behind the snapshots until its pictures follow the page.
 */
#ifndef A380X_XPKIT_PICTURE_H
#define A380X_XPKIT_PICTURE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __SSE2__
#include <emmintrin.h>
#endif

/* BGRA rows <pitch> bytes apart (the graphics card's order) -> RGBA without gaps, opaque. One pass, straight to where the plugin fetches it:
 * four PFD and ND pictures are up to 2 GB a second. The shared pictures do not start at a multiple of 16. */
static inline void xpkit_picture_rgba(unsigned char *to, const unsigned char *from, size_t pitch, int width, int height)
{
    for (int y = 0; y < height; ++y, from += pitch) {
        int x = 0;
#ifdef __SSE2__
        const __m128i green = _mm_set1_epi32(0x0000ff00), low = _mm_set1_epi32(0x000000ff), opaque = _mm_set1_epi32((int)0xff000000u);
        for (; x + 4 <= width; x += 4, to += 16) {
            __m128i p = _mm_loadu_si128((const __m128i *)(const void *)(from + (size_t)x * 4));
            __m128i red = _mm_and_si128(_mm_srli_epi32(p, 16), low), blue = _mm_slli_epi32(_mm_and_si128(p, low), 16);
            _mm_storeu_si128((__m128i *)(void *)to, _mm_or_si128(_mm_or_si128(_mm_and_si128(p, green), opaque), _mm_or_si128(red, blue)));
        }
#endif
        for (; x < width; ++x, to += 4) {
            const unsigned char *p = from + (size_t)x * 4;
            to[0] = p[2]; to[1] = p[1]; to[2] = p[0]; to[3] = 255;
        }
    }
}

/* A captured picture beside a snapshot of the same page, in squares of 16 x 16 pixels: how many differ, how many are lit in each. The snapshot
 * may be scaled a little, so single edges say nothing, but the mean brightness of a square does. */
#define XPKIT_SQUARE 16
#define XPKIT_SQUARE_STEP (64 * 3 * 20)      /* 64 pixels of a square are looked at; 20 of 255 brighter or darker */
#define XPKIT_DIFFERENT 8                    /* so many squares: not the same picture */
#define XPKIT_LIT 16                         /* so many lit ones: a black picture would have been noticed */
typedef struct {
    int known;                               /* 0: there was no snapshot to compare with */
    int moved;                               /* a newer picture came meanwhile: the page moves by itself */
    int patched;                             /* the display shows an earlier snapshot, no picture has come since */
    int squares, different, lit, lit_snapshot;
} XpKitCompared;
/* Both as RGBA without gaps */
static inline void xpkit_picture_compare(XpKitCompared *out, const unsigned char *captured, const unsigned char *snapshot, int width, int height)
{
    out->squares = out->different = out->lit = out->lit_snapshot = 0;
    for (int y = 0; y + XPKIT_SQUARE <= height; y += XPKIT_SQUARE)
        for (int x = 0; x + XPKIT_SQUARE <= width; x += XPKIT_SQUARE) {
            int a = 0, b = 0;
            for (int j = 0; j < XPKIT_SQUARE; j += 2) {
                size_t at = ((size_t)(y + j) * (size_t)width + (size_t)x) * 4;
                const unsigned char *p = captured + at, *q = snapshot + at;
                for (int i = 0; i < XPKIT_SQUARE; i += 2, p += 8, q += 8) { a += p[0] + p[1] + p[2]; b += q[0] + q[1] + q[2]; }
            }
            ++out->squares;
            out->different += a - b > XPKIT_SQUARE_STEP || b - a > XPKIT_SQUARE_STEP;
            out->lit += a > XPKIT_SQUARE_STEP; out->lit_snapshot += b > XPKIT_SQUARE_STEP;
        }
}
/* Pixels in a thousand that are not dark. Every 97th is looked at. */
static inline int xpkit_picture_lit(const unsigned char *rgba, size_t bytes)
{
    size_t lit = 0, all = 0;
    for (size_t i = 0; i + 4 <= bytes; i += 4 * 97, ++all) lit += rgba[i] + rgba[i + 1] + rgba[i + 2] > 60;
    return all ? (int)(lit * 1000 / all) : 0;
}

/* ---- one display's way ---- all times in seconds of one clock */
#define XPKIT_FIRST_PICTURE 4.0              /* Windows sends the first picture of a window at once; the start of nine browsers keeps a PC busy */
#define XPKIT_SETTLED 0.4                    /* the page is held, and no picture for so long: what is shown is what was captured */
#define XPKIT_HELD 2.0                       /* a page that still moves then moves by itself */
enum { XPKIT_KEEP, XPKIT_START, XPKIT_COMPARE, XPKIT_SHOW, XPKIT_STOP };
typedef struct {
    int running;                             /* Windows is asked for pictures ... */
    int direct;                              /* ... and they are the display; 0: snapshots */
    int final;                               /* snapshots until the helper ends */
    int proven;                              /* this attempt has shown a lit page as it is */
    int gross, slight;                       /* comparisons in a row with a black or quite different picture; with a somewhat different one */
    int lost;                                /* attempts that ended badly since the last good ten minutes */
    double since, again, due;                /* start of this attempt; no other before; no comparison before */
    const char *why;                         /* why there are snapshots, for display-host.log */
} XpKitWatch;

/* Snapshots from now on: until the helper ends, or until the next attempt works. */
static inline int xpkit_watch_lost(XpKitWatch *w, double now, const char *why, int final)
{
    w->running = w->direct = 0; w->why = why; w->final |= final; ++w->lost;
    w->again = now + (w->lost == 1 ? 1.0 : w->lost == 2 ? 60.0 : 600.0);
    return XPKIT_STOP;
}
/* The first attempt is shown from its first picture. A later one from its third: a window gives one picture at once even while Windows sends
 * no others. pictures: of this attempt, before the one that comes now. */
static inline int xpkit_watch_shown(const XpKitWatch *w, int pictures) { return w->running && (w->direct || pictures + 1 >= (w->lost ? 3 : 1)); }

/* Every round of the helper once the page has its first values. pictures: of this attempt, last: when the newest came, doubt: Windows may have
 * thrown a later one away, dark: the newest is black, calm: a display that changes seldom (MFD, SD, tablets). */
static inline int xpkit_watch_step(XpKitWatch *w, double now, int pictures, double last, int doubt, int dark, int calm)
{
    if (!w->running) {
        if (w->final || now < w->again) return XPKIT_KEEP;
        w->running = 1; w->direct = w->proven = w->gross = w->slight = 0; w->since = now; w->due = now + 2.0;
        return XPKIT_START;
    }
    if (!pictures) return now - w->since > XPKIT_FIRST_PICTURE ? xpkit_watch_lost(w, now, "no pictures", 0) : XPKIT_KEEP;
    if (!w->direct && !(w->direct = xpkit_watch_shown(w, pictures - 1))) {
        if (now - w->since < 600.0) return XPKIT_KEEP;
        xpkit_watch_lost(w, now, w->why, 0); w->again = now;             /* a page at rest, or Windows has forgotten it: asked afresh */
        return XPKIT_STOP;
    }
    if (w->proven && now - w->since > 600.0) w->lost = 0;
    if (doubt && now - last > .4) return XPKIT_COMPARE;
    if (now < w->due && !(dark && w->gross)) return XPKIT_KEEP;       /* the second black one in a row: now */
    return !w->proven || dark || now - last > (calm ? 5.0 : 2.0) ? XPKIT_COMPARE : XPKIT_KEEP;
}
/* The answer of a comparison. XPKIT_SHOW: the snapshot is the right picture for now. XPKIT_STOP: and stays the way. */
static inline int xpkit_watch_compared(XpKitWatch *w, double now, const XpKitCompared *c, int calm)
{
    int black = c->lit < XPKIT_LIT && c->lit_snapshot >= XPKIT_LIT, gross = black || c->different * 2 > c->squares;
    int differs = gross || (!c->moved && c->different >= XPKIT_DIFFERENT);
    /* No snapshot, or a dark one of a lit display before any has been right: it says nothing. */
    if (!c->known || (differs && !w->proven && c->lit_snapshot < XPKIT_LIT)) { w->due = now + 10.0; return XPKIT_KEEP; }
    if (!differs) {
        if (!c->patched) {
            w->gross = w->slight = 0;
            if (c->lit >= XPKIT_LIT) w->proven = 1;
        }
        w->due = now + (!w->proven ? 20.0 : calm ? 60.0 : 10.0);      /* two dark ones prove nothing: the screens are off */
        return XPKIT_KEEP;
    }
    if (c->patched) return xpkit_watch_lost(w, now, "pictures stopped", 0);
    if (!gross) {                            /* they follow the page: another shade (HDR), or each time the last one was lost. No reason to hold it for ever */
        w->gross = 0;
        if (++w->slight >= 3) w->proven = 1;
    } else if (++w->gross >= 2) return xpkit_watch_lost(w, now, black ? "black pictures" : "wrong pictures", 1);
    w->due = now + 1.0;
    return XPKIT_SHOW;
}
#endif
