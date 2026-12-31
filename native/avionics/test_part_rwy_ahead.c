/* SPDX-License-Identifier: GPL-3.0-or-later
 * RWY AHEAD (a380x_rwy_ahead.h). */
#include "a380x_rwy_ahead.h"
#include <assert.h>

int main(void)
{
    /* 09 - 27: from (0, 0) to (3000, 0), 45 m wide; a second one 1500 m north, given the other way round */
    const RwyaStrip r[2] = {{{0, 0}, {3000, 0}, 45.0, "09R", "27L"}, {{3000, 1500}, {0, 1500}, 60.0, "27R", "09L"}};
    /* an east-west one that begins where the north-south one ends its width */
    const RwyaStrip meet[2] = {{{150, 40}, {3150, 40}, 45.0, "09", "27"}, {{130, 1500}, {130, -1500}, 45.0, "36", "18"}};
    RwyAhead s;
    RwyaPoint at = {1000, 200};
    double t = 100.0, angle, kt;
    int i, first = 0, second;
    memset(&s, 0, sizeof(s));
    /* southbound, 7 s before the nose is over the edge (22.5 m from the centreline), at any speed. The nose is where the aircraft
     * file has it: 99.1 ft ahead of its centre of gravity (acf/_cgZ), the point whose place X-Plane gives */
    for (kt = 1.0; kt <= 40.0; kt += 13.0) {
        at.y = 22.5 + 99.108 * 0.3048 + 7.0 * kt * RWYA_KNOT;
        at.y += 0.1; memset(&s, 0, sizeof(s)); assert(!rwya_update(&s, t, 1, 1, at, 180.0, kt, r, 2));
        at.y -= 0.2; assert(rwya_update(&s, t, 1, 1, at, 180.0, kt, r, 2));
    }
    memset(&s, 0, sizeof(s)); at.y = 200.0;
    /* at 15 kt 7 s are 54 m: from 106.7 m on */
    for (i = 0; i < 400 && !first; ++i, t += 0.2) {
        at.y -= 15.0 * RWYA_KNOT * 0.2;
        if (rwya_update(&s, t, 1, 1, at, 180.0, 15.0, r, 2)) first = 1;
    }
    assert(first && at.y > 105.0 && at.y < 106.8 && !strcmp(s.text, "09R - 27L"));
    /* holding short, the nose 2 m from the edge: standing still it goes out, and it comes back with the next move */
    at.y = 54.7; assert(rwya_update(&s, t, 1, 1, at, 180.0, 5.0, r, 2));
    assert(!rwya_update(&s, t, 1, 1, at, 180.0, 0.9, r, 2) && !s.text[0]);
    at.y = 70.0; assert(rwya_update(&s, t, 1, 1, at, 180.0, 5.0, r, 2));
    /* never longer than 30 s, and not again until the way ahead was clear */
    assert(rwya_update(&s, t + 29.0, 1, 1, at, 180.0, 5.0, r, 2));
    assert(!rwya_update(&s, t + 31.0, 1, 1, at, 180.0, 5.0, r, 2));
    assert(!rwya_update(&s, t + 90.0, 1, 1, at, 180.0, 5.0, r, 2));
    at.y = 300.0; assert(!rwya_update(&s, t + 91.0, 1, 1, at, 180.0, 5.0, r, 2));
    at.y = 70.0; assert(rwya_update(&s, t + 92.0, 1, 1, at, 180.0, 5.0, r, 2));
    /* on the runway: nothing for this one, also not while lining up */
    at.y = 10.0; assert(!rwya_update(&s, t + 93.0, 1, 1, at, 180.0, 10.0, r, 2));
    assert(!rwya_update(&s, t + 94.0, 1, 1, at, 90.0, 30.0, r, 2));
    /* parallel to it on the taxiway 90 m away: nothing */
    at.y = 90.0; assert(!rwya_update(&s, t + 95.0, 1, 1, at, 90.0, 20.0, r, 2));
    /* faster than 40 kt, in the air or without a position: nothing */
    at.y = 100.0; assert(rwya_update(&s, t + 96.0, 1, 1, at, 180.0, 20.0, r, 2));
    assert(!rwya_update(&s, t + 97.0, 1, 1, at, 180.0, 41.0, r, 2));
    assert(!rwya_update(&s, t + 98.0, 1, 0, at, 180.0, 20.0, r, 2));
    assert(!rwya_update(&s, t + 99.0, 0, 1, at, 180.0, 20.0, r, 2));
    /* the other runway, named with the lower number first; it ends at x = 0 */
    at.x = 500; at.y = 1400.0; assert(rwya_update(&s, t + 100.0, 1, 1, at, 0.0, 20.0, r, 2) && !strcmp(s.text, "09L - 27R"));
    at.x = -80.0; assert(!rwya_update(&s, t + 101.0, 1, 1, at, 0.0, 20.0, r, 2));
    /* leaving the runway: nothing for the one just left, whatever the exit's angle and the speed; turning back to it does count */
    for (angle = 20.0; angle <= 100.0; angle += 10.0) {
        for (kt = 10.0; kt < 40.0; kt += 14.5) {
            double v = kt * RWYA_KNOT * 0.2, h = 0.0;
            memset(&s, 0, sizeof(s)); at.x = 1000.0; at.y = 0.0;
            for (i = 0; i < 900 && at.y > -400.0; ++i) {
                at.x += cos(h) * v; at.y -= sin(h) * v;
                if (h < angle * 0.0174533) h += v / (angle < 45.0 ? 550.0 : 60.0);
                assert(!rwya_update(&s, 0.2 * i, 1, 1, at, 90.0 + h * 57.29578, kt, r, 1));
            }
        }
    }
    at.x = 1000.0; at.y = -80.0; assert(!rwya_update(&s, 500.0, 1, 1, at, 120.0, 20.0, r, 1));
    assert(rwya_update(&s, 501.0, 1, 1, at, 60.0, 20.0, r, 1) && !strcmp(s.text, "09R - 27L"));
    /* on its line beyond the end: nothing on the way out, RWY AHEAD on the way in */
    at.x = 3040.0; at.y = 5.0; assert(!rwya_update(&s, 502.0, 1, 1, at, 90.0, 20.0, r, 1));
    assert(rwya_update(&s, 503.0, 1, 1, at, 270.0, 20.0, r, 1) && !strcmp(s.text, "09R - 27L"));
    /* two runways that meet: the one that comes first is named, not the first of the list, and each has its own 30 s */
    memset(&s, 0, sizeof(s)); at.x = at.y = 0.0;
    assert(rwya_update(&s, 1.0, 1, 1, at, 90.0, 39.0, meet, 2) && !strcmp(s.text, "18 - 36"));
    for (i = 0, first = second = 0; i < 700; ++i) {
        at.x += 2.0 * RWYA_KNOT * 0.2;
        if (!rwya_update(&s, 2.0 + 0.2 * i, 1, 1, at, 90.0, 2.0, meet, 2)) continue;
        if (!strcmp(s.text, "18 - 36")) ++first; else ++second;
    }
    assert(first >= 149 && first <= 151 && second >= 149 && second <= 151);
    puts("RWY AHEAD: 7 s, 30 s, names and limits passed");
    return 0;
}
