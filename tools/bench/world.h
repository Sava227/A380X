/* SPDX-License-Identifier: GPL-3.0-or-later
 * The aircraft and its world for the test bench: what the pilot's hands do, where the aircraft is, the weather. */
#ifndef A380X_BENCH_WORLD_H
#define A380X_BENCH_WORLD_H
#include "bench.h"

typedef struct { char airport[8], id[8]; double lat, lon, elev, hdg, len, lat2, lon2; } Runway;   /* threshold, far end */
typedef struct {
    double pitch, roll, yaw, tiller;   /* -1..1: nose up, right wing down, nose right */
    double brake_l, brake_r;           /* 0..1 */
    bool stick;                        /* the hands hold the stick: they move the yoke values each frame */
} Hands;
extern Hands hands;
typedef struct {
    double lat, lon, h, agl;           /* degrees, m above the sea, m of the wheels above the ground */
    double ias, gs, vs_fpm, pitch, bank, hdg, trk, alpha, nz, mach;
    double along, across;              /* m from the threshold of the runway in use, along and right of its course */
    bool ground, paused, replay, crashed, view_outside;
    double n1[4], td_fpm, td_pitch, td_bank, td_across, td_along, roll_across; int touchdowns;   /* at the last touchdown; the farthest from the middle since */
} State;
extern State st;
extern double sim_speed; extern int crashes;

bool world_start(const char *runways, double zulu_hours);      /* the runway list made by bench.py */
bool world_runway(const char *airport, const char *id);        /* the runway in use */
const Runway *world_in_use(void);
void world_stand(double along, double across);                 /* parked on the runway in use */
void engines_run(void);   /* as X-Plane begins a flight when nobody pressed a starter */
void world_place(double nm, double feet, double knots, double across, bool clean);   /* trimmed before the threshold, on its course; clean: flaps and gear in */
void world_step(double dt); void world_after(void);            /* the flight model of one frame; what X-Plane does after the loops */
void world_wind(double from_deg, double knots, double turbulence); void world_air(double qnh_hpa, double celsius);
void world_clock(double zulu_hours, int day);
void world_pause(bool on); void world_replay(double seconds_back); void world_replay_end(void);
void world_view(int type); void world_fail_engine(int i, bool on); void world_traffic(int n);
void world_defaults(void);                                     /* cold and dark, as after loading the aircraft file */
double world_sun(void);
void world_quiet(FILE *f);                                     /* values that plugins read and the world never set */
#endif
