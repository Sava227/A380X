/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_frame_load.h: work is put off only in a busy frame, never for more than two in a row, and in relation to the frame rate. */
#include <math.h>
#include <stdio.h>
#include "a380x_frame_load.h"
static int failures;
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
int main(void)
{
    int waited = 0, done = 0, i, gap = 0, longest = 0;
    CHECK(frame_load_room(5.0, 1e-4, 4e-4) == 4e-4 && !frame_load_wait(5.0, &waited));          /* before the first frame */
    frame_load_begin(10.0, 0.020);                                                              /* 1.1 ms */
    CHECK(frame_load_room(10.0002, 1e-4, 4e-4) == 4e-4);
    CHECK(fabs(frame_load_room(10.0009, 1e-4, 4e-4) - 2e-4) < 1e-9);
    CHECK(frame_load_room(10.0030, 1e-4, 4e-4) == 1e-4);
    CHECK(!frame_load_wait(10.0010, &waited) && waited == 0);
    CHECK(frame_load_wait(10.0012, &waited) && waited == 1);
    frame_load_begin(20.0, 0.050);                                                              /* a slow computer: 2.75 ms */
    CHECK(!frame_load_wait(20.0025, &waited) && waited == 0);
    frame_load_begin(30.0, 3.0); CHECK(frame_load_wait(30.0060, &waited));                      /* a pause does not count as room */
    frame_load_begin(30.0, 0.0); waited = 0; CHECK(!frame_load_wait(30.0004, &waited) && frame_load_wait(30.0005, &waited));
    for (i = 0, waited = 0; i < 300; ++i) {                                                     /* always busy: still every third frame */
        frame_load_begin(40.0 + i * .02, .02);
        if (frame_load_wait(40.0 + i * .02 + .005, &waited)) { if (++gap > longest) longest = gap; } else { ++done; gap = 0; }
    }
    CHECK(done == 100 && longest == 2);
    if (!failures) printf("FRAME LOAD OK\n");
    return failures != 0;
}
