/* SPDX-License-Identifier: GPL-3.0-or-later
 * How much of this simulator frame the avionics have used (docs/SMOOTH_DISPLAYS_WINDOWS.md).
 *
 * Most frames are light; the heavy ones are those where a step that comes now and then (terrain probes, the SD's values, the weather
 * image) meets another. Such a step asks here first and does less, or waits for the next frame. It is measured against the length of
 * the last frame, so a slow computer does not put everything off in every frame. Never for what the PFD and ND show of this moment.
 */
#ifndef A380X_FRAME_LOAD_H
#define A380X_FRAME_LOAD_H
#define FRAME_LOAD_SHARE 0.055       /* of the frame: what the flight loop may use before it puts work off */
#define FRAME_LOAD_WAITS 2           /* frames in a row that work may wait */

static struct { double start, room; } frame_load;

/* Start of the flight loop: the clock, and the seconds since the last one. */
static inline void frame_load_begin(double now, double last_frame)
{
    frame_load.start = now;
    frame_load.room = FRAME_LOAD_SHARE * (last_frame > 0.1 ? 0.1 : last_frame > 0.008 ? last_frame : 0.008);
}
/* Seconds for a step that would like `most` and needs `least`. */
static inline double frame_load_room(double now, double least, double most)
{
    double left;
    if (frame_load.room <= 0.0) return most;             /* no flight loop yet */
    left = frame_load.room - (now - frame_load.start);
    return left < least ? least : left > most ? most : left;
}
/* Should a step wait? *waited is its own count. */
static inline int frame_load_wait(double now, int *waited)
{
    if (frame_load.room > 0.0 && now - frame_load.start > frame_load.room && *waited < FRAME_LOAD_WAITS) { ++*waited; return 1; }
    *waited = 0;
    return 0;
}
#endif
