/* SPDX-License-Identifier: GPL-3.0-or-later
 * The frame rate test's other end for the tablet's session (test_efb_adapter.c): the real a380x_fps_test.inc in a simulator whose frames take
 * longer with the cabin and with every picture of the screens. "set mock/fps/scene -1 <n>": one of the scenes below; "set mock/fps/times -1 <n>":
 * so many times faster than the clock (else 8); "set mock/fps/dark -1 1": the PFD and ND are off. */
static const struct { double rest, cabin, picture, card, unrest; int monitor; } fps_scene[] = {      /* ms of a frame; the graphics card's share */
    {27.5, 6.5, 1.5, 0.94, 0.0, 0},         /* 0: the graphics card is the limit */
    {16.0, 0.1, 2.5, 0.45, 0.0, 0},         /* 1: the processor is, and fewer pictures help */
    {9.0, 2.0, 0.5, 0.40, 0.0, 60},         /* 2: the monitor holds it */
    {27.5, 6.5, 1.5, 0.78, 0.3, 0}};        /* 3: the scene changes all the time */
static double fps_now;
static int fps_rate;                                          /* pictures a second of the screens; 0: one in each frame */
static void screen_rate_trial(int rate) { fps_rate = rate; }
#define FPST_NOW() fps_now
#include "a380x_fps_test.inc"

static void fps_session(double dt)
{
    const double times = data_named("mock/fps/times")->value;
    static double until, flown;
    until += dt * (times > 0.0 ? times : 8.0);
    if (data_named("sim/time/total_flight_time_sec")->value < flown) fpst_new_flight();
    flown = data_named("sim/time/total_flight_time_sec")->value;
    while (fps_now < until) {
        const int k = (int)data_named("mock/fps/scene")->value & 3;
        double ms = fps_scene[k].rest * (1.0 + fps_scene[k].unrest * (sin(fps_now * 0.9) + 1.0));
        ++mock_cycle;
        fps_rate = 0;
        fpst_update(0, data_named("mock/fps/dark")->value == 0.0);
        hide_update(); hid.out.hide[HIDE_CABIN] = hid.in.mode != HIDE_NEVER;        /* where the head is, is a matter of test_part_hide_plugin.c */
        ms += (hid.out.hide[HIDE_CABIN] ? 0.0 : fps_scene[k].cabin) + fps_scene[k].picture * (fps_rate ? fps_rate * 0.030 : 1.0);
        if (fps_scene[k].monitor) ms = ceil(ms * fps_scene[k].monitor / 1000.0) * 1000.0 / fps_scene[k].monitor;
        data_named(fpst_names[FPSR_GPU])->value = fps_scene[k].card * ms / 1000.0;
        fps_now += ms / 1000.0;
    }
}
static void fps_session_begins(void)
{
    data_named(fpst_names[FPSR_VIEW])->value = FPST_COCKPIT;
    data_named(fpst_names[FPSR_ON_GROUND])->value = 1;
    fpst_init();
}
