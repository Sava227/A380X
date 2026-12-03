/* SPDX-License-Identifier: GPL-3.0-or-later
 * Review snapshot: simulation-only takeoff tail clearance estimate.
 * Landmark values are model coordinates, not Airbus engineering data.
 */
#ifndef A380X_TAIL_GROUND_H
#define A380X_TAIL_GROUND_H
#include <math.h>

typedef struct { double x, y, z; } A380XTailPoint;
enum { A380X_TAIL_POINTS = 5 };
static const A380XTailPoint a380x_tail_points[A380X_TAIL_POINTS] = {
    {-1.34472533, -2.65795164, 17.72718772},
    {0.0, -2.79806402, 17.72718772},
    {0.0, -0.70695808, 27.72703315},
    {0.0, 1.17801331, 35.82132048},
    {1.34472533, -2.65795164, 17.72718772},
};
typedef struct {
    double roll_sin, roll_cos, pitch_sin, pitch_cos, heading_sin, heading_cos;
    A380XTailPoint origin;
} A380XTailPose;

static inline int a380x_tail_pose(A380XTailPose *p, A380XTailPoint origin,
                                  double pitch_deg, double roll_deg, double heading_deg)
{
    const double rad = 0.01745329251994329577;
    if (!isfinite(origin.x) || !isfinite(origin.y) || !isfinite(origin.z) ||
        !isfinite(pitch_deg) || !isfinite(roll_deg) || !isfinite(heading_deg)) return 0;
    p->origin = origin;
    p->roll_sin = sin(roll_deg * rad); p->roll_cos = cos(roll_deg * rad);
    p->pitch_sin = sin(pitch_deg * rad); p->pitch_cos = cos(pitch_deg * rad);
    p->heading_sin = sin(heading_deg * rad); p->heading_cos = cos(heading_deg * rad);
    return 1;
}

static inline A380XTailPoint a380x_tail_world(const A380XTailPose *p, A380XTailPoint v)
{
    const double xr = v.x * p->roll_cos + v.y * p->roll_sin;
    const double yr = v.y * p->roll_cos - v.x * p->roll_sin;
    const double y = yr * p->pitch_cos - v.z * p->pitch_sin;
    const double z = v.z * p->pitch_cos + yr * p->pitch_sin;
    return (A380XTailPoint){p->origin.x + xr * p->heading_cos - z * p->heading_sin,
                            p->origin.y + y,
                            p->origin.z + z * p->heading_cos + xr * p->heading_sin};
}

typedef struct {
    double lookahead_s;
    double onset_m;    /* predicted clearance at initial derate */
    double floor_m;    /* predicted clearance at zero positive pitch-rate target */
    double max_closing_m_s;
} A380XTailResponse;
/* Starting simulator calibration. Test before adopting; not A380 control-law thresholds. */
static const A380XTailResponse a380x_tail_response = {.45, 1.40, .63, 3.0};

/* Nose-down input always bypasses the limiter. Never create a positive order. */
static inline double a380x_tail_rotation_target(double target_deg_s, int supports_rotation,
                                                double clearance_m, double closing_m_s)
{
    const A380XTailResponse *t = &a380x_tail_response;
    double predicted, mix;
    if (!supports_rotation || !(target_deg_s > 0.0) || !isfinite(clearance_m) ||
        !isfinite(closing_m_s)) return target_deg_s;
    predicted = clearance_m - t->lookahead_s * fmin(t->max_closing_m_s, fmax(closing_m_s, 0.0));
    mix = fmax(0.0, fmin(1.0, (predicted - t->floor_m) / (t->onset_m - t->floor_m)));
    return target_deg_s * mix * mix * (3.0 - 2.0 * mix);
}
#endif
