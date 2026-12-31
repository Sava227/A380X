/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_xpkit_picture.h: which way the cockpit displays take on Windows. A page that changes, Windows' pictures of it with every fault that
 * can befall them, and the snapshots of the browser; the round below is the one of a380x_xpkit_host_win.cpp. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a380x_xpkit_picture.h"

static int failed, checks;
#define CHECK(c) do { ++checks; if (!(c)) { failed = 1; printf("line %d: %s\n", __LINE__, #c); } } while (0)

#define W 320
#define H 160
#define BYTES (W * H * 4)
static unsigned char shown[BYTES], page[BYTES], gpu[H * (W * 4 + 64)];
enum { GOOD, BLACK, FROZEN, SILENT, GARBAGE, LAST_DROPPED, SHADED, SNAPSHOTS_BLACK, SNAPSHOTS_FAIL };

static XpKitWatch w;
static double now, last, held, next_change;
static int fault, pictures, patched, doubt, dark, content, lit_page, still, starts, stops, compared, direct_shown, snapshots, seen, sent;

static void paint(unsigned char *to, int value, int lit)      /* bars and a line that move with the value */
{
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x, to += 4) {
        int on = lit && ((x / 16 + value) % 20 < 5 || y / 16 == value / 20 % 10);
        to[0] = on ? 200 : 0; to[1] = on ? 150 : 0; to[2] = on ? 40 : 0; to[3] = 255;
    }
}
static void picture(void)                                     /* Windows hands one over */
{
    int here = xpkit_watch_shown(&w, pictures);
    ++pictures; last = now; ++sent;
    if (!here) return;
    paint(page, content, lit_page && fault != BLACK);
    if (fault == GARBAGE) for (int i = 0; i < BYTES; ++i) page[i] = (unsigned char)(255 - page[i]);
    if (fault == SHADED) for (int i = 0; i < BYTES; ++i) if (page[i] && page[i] < 201) page[i] = (unsigned char)(page[i] + 50);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const unsigned char *p = page + (y * W + x) * 4; unsigned char *q = gpu + y * (W * 4 + 64) + x * 4;
        q[0] = p[2]; q[1] = p[1]; q[2] = p[0]; q[3] = 7;
    }
    xpkit_picture_rgba(shown, gpu, W * 4 + 64, W, H);
    patched = 0; ++direct_shown; doubt = fault == LAST_DROPPED; dark = !xpkit_picture_lit(shown, BYTES);
}
static void snapshot(void) { paint(shown, content, lit_page && fault != SNAPSHOTS_BLACK); ++snapshots; }
static void lost(void) { ++stops; pictures = patched = doubt = dark = 0; held = 0; }
static void play(double seconds, int calm)
{
    for (double end = now + seconds; now < end; now += .01) {
        if (w.running && fault == FROZEN && !pictures) picture();
        if (!held && now >= next_change) {
            next_change = now + (still ? 1e9 : calm ? .2 : .1); ++content;
            if (w.running && fault != FROZEN && fault != SILENT) {
                picture();
                if (fault == LAST_DROPPED) ++content;         /* the page went on, and that picture was thrown away */
            }
            if (!w.direct) snapshot();
        }
        if (held > 0) {
            if (now - (held > last ? held : last) <= XPKIT_SETTLED && now - held <= XPKIT_HELD) continue;
            XpKitCompared c = {fault != SNAPSHOTS_FAIL, pictures != seen, patched, 0, 0, 0, 0};
            paint(page, content, lit_page && fault != SNAPSHOTS_BLACK);
            if (c.known) xpkit_picture_compare(&c, shown, page, W, H);
            held = 0; doubt = 0; ++compared;
            switch (xpkit_watch_compared(&w, now, &c, calm)) {
            case XPKIT_SHOW: memcpy(shown, page, BYTES); patched = 1; dark = 0; break;
            case XPKIT_STOP: memcpy(shown, page, BYTES); lost(); break;
            }
            continue;
        }
        switch (xpkit_watch_step(&w, now, pictures, last, doubt, dark, calm)) {
        case XPKIT_START: ++starts; pictures = 0; if (fault != SILENT) picture(); break;
        case XPKIT_COMPARE: held = now; seen = pictures; break;
        case XPKIT_STOP: lost(); break;
        }
    }
}
static void begin(int f)
{
    memset(&w, 0, sizeof(w)); memset(shown, 0, sizeof(shown));
    now = 100; last = held = next_change = 0; fault = f; lit_page = 1;
    pictures = patched = doubt = dark = content = still = starts = stops = compared = direct_shown = snapshots = seen = sent = 0;
}
static int right(void) { paint(page, content, lit_page); return !memcmp(page, shown, BYTES); }

int main(void)
{
    XpKitCompared c = {0};

    /* the picture itself: red and blue change places, the gaps between the rows go, everything is opaque; an odd width too */
    for (int i = 0; i < (int)sizeof(gpu); ++i) gpu[i] = (unsigned char)(i * 7);
    memset(shown, 0, sizeof(shown));
    xpkit_picture_rgba(shown + 1, gpu, W * 4 + 64, 7, 3);
    for (int y = 0; y < 3; ++y) for (int x = 0; x < 7; ++x) {
        const unsigned char *p = gpu + y * (W * 4 + 64) + x * 4, *q = shown + 1 + (y * 7 + x) * 4;
        CHECK(q[0] == p[2] && q[1] == p[1] && q[2] == p[0] && q[3] == 255);
    }
    CHECK(!shown[0] && !shown[1 + 7 * 3 * 4]);

    paint(shown, 0, 1); paint(page, 0, 1); xpkit_picture_compare(&c, shown, page, W, H);
    CHECK(c.squares == 200 && !c.different && c.lit == 65 && c.lit_snapshot == 65);
    for (int i = 0; i < BYTES; ++i) page[i] = (unsigned char)(page[i] > 245 ? 255 : page[i] + 10);
    xpkit_picture_compare(&c, shown, page, W, H); CHECK(!c.different);      /* a little brighter: scaling, not another picture */
    paint(page, 1, 1); xpkit_picture_compare(&c, shown, page, W, H); CHECK(c.different == 18);
    paint(shown, 0, 0); xpkit_picture_compare(&c, shown, page, W, H); CHECK(c.different == 65 && !c.lit && c.lit_snapshot == 65);
    CHECK(!xpkit_picture_lit(shown, BYTES) && xpkit_picture_lit(page, BYTES) > 200);

    /* it works: direct from the first picture, one comparison in a flight that never rests, and none ends it */
    begin(GOOD); play(400, 0);
    CHECK(starts == 1 && !stops && w.direct && w.proven && compared == 1 && direct_shown > 3500 && snapshots == 1);
    /* the page rests: compared every ten seconds, a minute for a display that changes seldom, and that is all */
    still = 1; play(100, 0); CHECK(w.direct && !stops && compared >= 9 && compared <= 12 && right());
    begin(GOOD); play(5, 1); still = 1; play(300, 1); CHECK(w.direct && !stops && compared >= 5 && compared <= 7);

    /* black pictures of a moving page: snapshots within four seconds, for good */
    begin(BLACK); play(4.5, 0); CHECK(!w.direct && w.final && !strcmp(w.why, "black pictures") && stops == 1 && right());
    play(700, 0); CHECK(starts == 1 && right());
    /* the same for a page at rest: the snapshot is shown at once; with its next pictures it is over */
    begin(BLACK); still = 1; play(4, 1); CHECK(right() && w.direct && !w.proven);
    still = 0; next_change = now; play(4, 1); CHECK(w.final && right());
    /* black later on */
    begin(GOOD); play(60, 0); fault = BLACK; play(15, 0); CHECK(w.final && right());
    begin(GARBAGE); play(4.5, 0); CHECK(w.final && !strcmp(w.why, "wrong pictures") && right());

    /* the screens are off: two dark pictures prove nothing and harm nothing, and with the light they are believed */
    begin(GOOD); lit_page = 0; play(100, 0); CHECK(w.direct && !w.proven && !stops && compared >= 4 && compared <= 7);
    lit_page = 1; play(25, 0); CHECK(w.direct && w.proven && !stops);
    lit_page = 0; play(60, 0); CHECK(w.direct && !stops);
    /* switched on while the pictures are black: found when the light comes */
    begin(BLACK); lit_page = 0; play(100, 0); CHECK(w.direct && !stops); lit_page = 1; play(25, 0); CHECK(w.final);

    /* no picture at all: snapshots from the first moment, attempts after a second, a minute, then every ten minutes */
    begin(SILENT); play(3, 0); CHECK(snapshots > 25 && right() && !stops);
    play(3600, 0); CHECK(!w.direct && !w.final && starts >= 8 && starts <= 9 && !strcmp(w.why, "no pictures") && right());
    /* a call failed (driver started again): one attempt a second later, behind the snapshots, shown when its pictures follow */
    begin(GOOD); play(20, 0); xpkit_watch_lost(&w, now, "failed", 0); lost(); snapshots = 0;
    play(.9, 0); CHECK(!w.direct && snapshots > 7 && right()); play(5, 0); CHECK(w.direct && w.proven && starts == 2 && w.lost == 1);
    play(700, 0); CHECK(!w.lost);

    /* Windows sends one picture and no more (monitor off): the display follows within seconds, and never freezes again for an attempt */
    begin(GOOD); play(30, 0); fault = FROZEN; play(8, 0); CHECK(!w.direct && stops == 1 && !strcmp(w.why, "pictures stopped") && right());
    play(3000, 0); CHECK(!w.direct && !w.final && right() && starts >= 6 && starts <= 8);
    fault = GOOD; play(700, 0); CHECK(w.direct && w.proven);
    /* the last of a burst was thrown away: the display is right half a second later, and stays direct */
    begin(LAST_DROPPED); play(10, 1); still = 1; play(2, 1); CHECK(w.direct && !w.final && right());
    still = 0; next_change = now; play(60, 1); CHECK(w.direct && !stops);

    /* another shade than in the snapshots: held three times, then believed */
    begin(SHADED); play(100, 0); CHECK(w.direct && w.proven && !stops && compared == 3);
    still = 1; play(100, 0); CHECK(w.direct && !stops && compared < 16);

    /* the snapshots are the broken ones: the pictures go on */
    begin(SNAPSHOTS_BLACK); play(200, 0); CHECK(w.direct && !stops);
    begin(SNAPSHOTS_FAIL); play(200, 0); CHECK(w.direct && !stops && compared > 10);

    if (failed) return 1;
    printf("Pictures of the Windows displays: %d checks of colours, comparison, black, wrong, frozen, missing, dropped and shaded pictures, dark screens and new attempts passed\n", checks);
    return 0;
}
