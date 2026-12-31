/* SPDX-License-Identifier: GPL-3.0-or-later
 * The upper deck bridge without X-Plane: its pose, real stands with and without walls, every way in small steps, its wheels and its time, the second look when
 * the aircraft stands beside its place, the plan between the plugins. With --plan: the numbers of every stand as text. */
#include "bridge_room.h"
#include "test_upper_walls.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); ++failures; } } while (0)
#define NEAR(a, b, e) (fabs((a) - (b)) <= (e))
static UbWork work;
static UbOpt opt;                /* ub_std, and who moves the airport's bridges */

/* Stands of X-Plane's airports in the frame of a plan: the airport's bridges (tower x, z; parked heading, length, cab heading; style, size, fixed), what has to come out
 * where openSAM moves them and where X-Plane does it alone: reason, tower, tier, size, after, may it move together with the airport's bridges, over, stairs, seconds to
 * the door; go: which of them openSAM sends to M1L and M2L (another program, written from its source), - 1 = none */
typedef struct { int reason, tower, tier, size, after, both, over, stairs; double door; } Outcome;
static const struct { const char *name; Outcome out[2]; int go[2], n; UbTower k[4]; } stands[] = {
    {"BIKF Stand 70", {{UB_OK, 0, 0, 1, 1, 0, 0, 1, 48.0}, {UB_OK, 0, 0, 1, 1, 0, 0, 1, 48.0}}, {0, -1}, 1, {{25.9, 37.28, 151.4, 13.8, 108.7, 3, 1, 0}}},
    {"PANC Gate B9", {{UB_OK, 0, 0, 1, 0, 1, 0, 1, 34.8}, {UB_OK, 0, 0, 1, 0, 1, 0, 1, 34.8}}, {0, -1}, 2, {{16.22, 43.92, 149.1, 17.5, 92.7, 0, 1, 0}, {38.63, 54.89, -128.1, 13.1, 149.2, 0, 0, 0}}},
    {"EDDH 06", {{UB_OK, 1, 2, 1, 0, 1, 0, 1, 27.9}, {UB_OK, 1, 2, 1, 0, 1, 0, 1, 27.9}}, {1, -1}, 3, {{29.49, 31.91, 129.6, 19.8, 96.1, 0, 0, 1}, {21.6, 42.31, 144.5, 15.1, 84.5, 2, 2, 0}, {37.61, 26.68, 179.9, 23.9, 103.5, 0, 0, 2}}},
    {"EDDL C02A", {{UB_OK, 1, 0, 0, 1, 0, 1, 0, 56.1}, {UB_OK, 0, 0, 0, 0, 1, 0, 1, 28.8}}, {1, -1}, 3, {{28.66, 32.38, 101.2, 9.7, 73.5, 0, 0, 0}, {33.07, 25.4, 158.3, 10.9, 106.1, 0, 1, 0}, {40.68, 19.5, -172.6, 15.1, -172.3, 0, 0, 1}}},
    {"CYYC Gate 76", {{UB_OK, 0, 0, 0, 0, 1, 0, 1, 34.8}, {UB_OK, 0, 0, 0, 0, 1, 0, 1, 34.8}}, {0, -1}, 2, {{26.97, 29.91, 80.3, 16.4, 41.3, 0, 1, 0}, {37.01, 24.66, 140, 17, 80.5, 0, 1, 0}}},
    {"ULLI 105", {{UB_OK, 0, 0, 1, 1, 0, 0, 1, 61.1}, {UB_OK, 0, 0, 0, 0, 1, 0, 1, 29.8}}, {1, 0}, 2, {{28.41, 33.29, -165.4, 18, 151, 2, 2, 0}, {18.34, 45.5, 157.5, 17.5, 91, 2, 2, 0}}},
    {"EIDW Stand 404C", {{UB_OK, 0, 0, 0, 1, 0, 0, 1, 45.7}, {UB_OK, 0, 0, 0, 1, 0, 0, 1, 45.7}}, {0, -1}, 2, {{27.4, 30.52, 121.6, 14.4, 59.2, 0, 1, 0}, {42.16, 17.57, 165, 15, 100, 0, 1, 0}}},
    {"EIDW Stand 406C", {{UB_OK, 1, 0, 1, 1, 0, 1, 1, 56.5}, {UB_OK, 0, 0, 1, 0, 1, 0, 1, 33.2}}, {0, 1}, 2, {{26.58, 36.33, 117.8, 18.2, 79.4, 0, 2, 0}, {40.26, 31.22, 177.8, 18.6, 118.7, 0, 2, 0}}},
    {"EGPF Stand 30", {{UB_OK, 2, 2, 1, 1, 0, 1, 0, 62.5}, {UB_OK, 1, 2, 1, 0, 1, 0, 1, 36.9}}, {1, 2}, 3, {{33.11, 29.77, 121.3, 20.9, 103.7, 0, 0, 1}, {34.81, 40.46, 116.3, 22.3, 86.2, 0, 3, 0}, {42.14, 25.37, 173.8, 19.6, 85.4, 0, 3, 0}}},
    {"EGKK 558", {{UB_OK, 2, 1, 1, 0, 0, 0, 0, 36.0}, {UB_OK, 2, 1, 1, 0, 0, 0, 0, 36.0}}, {1, 0}, 3, {{27.57, 37.21, 146.4, 18, 88.4, 0, 12, 0}, {27.44, 42.73, 111.8, 17.3, 89.3, 0, 2, 0}, {37.85, 26.76, 178.5, 16, 90.5, 0, 1, 0}}},
    {"EKCH C39", {{UB_NO_DOCK, 0, 0, 0, 0, 0, 0, 0, 0}, {UB_NO_DOCK, 0, 0, 0, 0, 0, 0, 0, 0}}, {1, 0}, 2, {{19.89, 34.6, 144.9, 13.9, 93.9, 3, 11, 0}, {10.29, 47.44, -173.6, 14.2, 98.7, 3, 1, 0}}},
    {"EGBB Apron 54C", {{UB_OK, 2, 1, 1, 1, 0, 0, 0, 46.7}, {UB_OK, 1, 0, 1, 0, 1, 0, 1, 36.2}}, {0, 1}, 3, {{25.6, 42.53, 139.4, 11.3, 95.6, 0, 2, 0}, {41.92, 32.86, 157.4, 22.1, 84.3, 0, 3, 0}, {45.44, 28.65, 172.4, 17.5, 112.4, 0, 0, 1}}},
    {"EGLL 246", {{UB_OK, 1, 0, 1, 1, 0, 1, 0, 34.7}, {UB_OK, 1, 0, 1, 1, 0, 1, 0, 34.7}}, {2, 0}, 3, {{27.25, 39.78, 130.5, 15.5, 112.5, 0, 12, 0}, {35.55, 27.43, 172.8, 13.8, 127.8, 0, 1, 0}, {27.3, 44.42, 115.4, 17.8, 97, 0, 1, 0}}},
    {"EDDF A58", {{UB_OK, 0, 2, 0, 0, 1, 0, 1, 29.9}, {UB_OK, 0, 2, 0, 0, 1, 0, 1, 29.9}}, {2, 0}, 4, {{30.8, 30.83, 111.7, 19.9, 84.8, 1, 11, 0}, {30.82, 30.83, 146.2, 16.2, 83.7, 0, 0, 1}, {30.12, 38.41, 108.3, 18.2, 87, 1, 1, 0}, {37, 19.27, 146.9, 11.5, 94, 1, 0, 0}}},
    {"LIMC 495", {{UB_NO_PARK, 0, 0, 0, 0, 0, 0, 0, 0}, {UB_NO_PARK, 0, 0, 0, 0, 0, 0, 0, 0}}, {0, 1}, 3, {{28.6, 41.07, 112.4, 8.6, 112.2, 3, 1, 0}, {32.42, 37.22, 132.4, 21.1, 118.3, 3, 12, 0}, {38.48, 26.45, 122.2, 19.9, 116.7, 0, 0, 2}}},
    {"EDDM 106", {{UB_OK, 1, 1, 1, 1, 0, 0, 1, 43.3}, {UB_OK, 1, 1, 1, 1, 0, 0, 1, 43.3}}, {0, 1}, 2, {{17.84, 48.93, 159.1, 19.6, 90.8, 3, 3, 0}, {31.64, 44.04, 167.5, 16.3, -179.4, 3, 12, 0}}},
    {"LFPG Z09", {{UB_OK, 1, 0, 1, 0, 1, 0, 1, 35.1}, {UB_OK, 1, 0, 1, 0, 1, 0, 1, 35.1}}, {2, -1}, 3, {{32.94, 22.7, -167.5, 22.9, -131.1, 0, 1, 0}, {22.64, 46.43, 179.7, 21.1, 128.5, 0, 0, 1}, {20.3, 51.64, 138.2, 15.3, -131.1, 0, 1, 0}}},
    {"LFPG CFW", {{UB_OK, 2, 2, 1, 0, 1, 0, 1, 30.9}, {UB_OK, 2, 2, 1, 0, 1, 0, 1, 30.9}}, {2, -1}, 3, {{34.56, 21.93, 143.3, 12.1, 82.8, 0, 0, 1}, {34.8, 32.06, 128.3, 17.4, 111.4, 0, 0, 1}, {30.77, 39.09, 124.5, 15.9, 82.8, 0, 1, 0}}},
    {"LFLL D22", {{UB_NO_PARK, 0, 0, 0, 0, 0, 0, 0, 0}, {UB_OK, 1, 0, 1, 0, 1, 0, 1, 33.8}}, {0, 1}, 2, {{30.34, 40.56, 117.3, 19.8, 98.6, 3, 3, 0}, {36.53, 35.52, -159.7, 26, 150.7, 3, 3, 0}}},
    {"KBIS 6", {{UB_NO_REACH, 0, 0, 0, 0, 0, 0, 0, 0}, {UB_NO_REACH, 0, 0, 0, 0, 0, 0, 0, 0}}, {0, -1}, 1, {{6.44, 46.53, -159.2, 27.6, 97.7, 2, 2, 0}}},
    {"LFPO B03", {{UB_OK, 0, 1, 1, 1, 0, 0, 1, 56.6}, {UB_OK, 0, 0, 1, 0, 1, 0, 1, 33.6}}, {1, 0}, 2, {{27.59, 35.85, -166.5, 16.9, 150.1, 0, 2, 0}, {24.02, 41.57, 148.4, 17, 120.5, 0, 2, 0}}},
    {"CYVR 68", {{UB_NO_WAY, 0, 0, 0, 0, 0, 0, 0, 0}, {UB_NO_WAY, 0, 0, 0, 0, 0, 0, 0, 0}}, {1, 0}, 2, {{27.23, 20.95, 101.3, 16.2, 85.6, 0, 13, 0}, {27.23, 31.64, 113.1, 16.6, 88.6, 0, 2, 0}}},
    {"LIRF 609", {{UB_OK, 0, 1, 1, 0, 0, 0, 1, 35.1}, {UB_OK, 0, 1, 1, 0, 0, 0, 1, 35.1}}, {2, 0}, 3, {{29.53, 37.45, 134.2, 17.2, 99.8, 1, 12, 0}, {33.82, 29.34, 176.4, 13.4, 175.1, 0, 0, 2}, {26.97, 42.99, 127.2, 17.3, 59.4, 1, 2, 0}}},
    {"LFMN Gate 52B", {{UB_OK, 0, 1, 0, 1, 0, 1, 1, 46.9}, {UB_OK, 0, 1, 0, 1, 0, 1, 1, 46.9}}, {0, -1}, 2, {{22.15, 23.98, 105.4, 11.7, 84.3, 1, 0, 0}, {44.3, 5.4, 160.6, 11.6, 84.2, 1, 0, 0}}},
    {"KEWR Gate B63", {{UB_NO_REACH, 0, 0, 0, 0, 0, 0, 0, 0}, {UB_NO_REACH, 0, 0, 0, 0, 0, 0, 0, 0}}, {0, -1}, 1, {{9.55, 44.65, -172.6, 14.6, 123.1, 2, 0, 0}}},
    {"RJTT 107", {{UB_OK, 0, 0, 0, 1, 0, 0, 0, 35.9}, {UB_OK, 0, 0, 0, 1, 0, 0, 0, 35.9}}, {1, 2}, 3, {{32.88, 25.2, 154.9, 12, 119.5, 0, 0, 1}, {26.43, 43.3, 127.7, 22.6, 106.3, 0, 3, 0}, {30.48, 41.95, 141, 26.3, 124, 1, 12, 0}}},
    {"ZBAD 190", {{UB_OK, 1, 0, 1, 0, 1, 0, 0, 36.2}, {UB_OK, 1, 0, 1, 0, 1, 0, 0, 36.2}}, {2, 0}, 3, {{33.41, 38.65, 123, 20, 100.9, 3, 13, 0}, {38.44, 28.7, 174.4, 25.7, -175.5, 0, 0, 1}, {34.24, 45.58, 101.2, 23.3, 107.7, 3, 3, 0}}},
    {"RKSI 224", {{UB_OK, 0, 1, 0, 0, 1, 0, 1, 33.3}, {UB_OK, 0, 1, 0, 0, 1, 0, 1, 33.3}}, {1, 0}, 3, {{26.52, 29.67, 111.4, 15.7, 108.2, 1, 13, 0}, {24.36, 38.45, 111.1, 16.5, 102.3, 1, 3, 0}, {34.96, 21.64, -161, 11.7, -177.2, 1, 3, 0}}},
    {"VHHH D212", {{UB_OK, 0, 2, 0, 0, 1, 0, 0, 31.9}, {UB_OK, 0, 2, 0, 1, 0, 1, 0, 53.7}}, {0, -1}, 3, {{29.52, 24.03, 83.4, 11.2, 84, 3, 11, 0}, {29.17, 27.67, 69.4, 10.4, 62.3, 3, 0, 0}, {31.38, 18.66, 92.4, 12.5, 74.2, 0, 0, 1}}},
    {"VHHH D216", {{UB_OK, 0, 2, 0, 1, 0, 1, 0, 58.9}, {UB_OK, 0, 2, 0, 1, 0, 1, 0, 58.9}}, {1, 0}, 3, {{27.34, 24.24, 93.9, 12.9, 84, 3, 11, 0}, {25.7, 29.76, 90, 11.6, 61.5, 3, 0, 0}, {29.58, 21.21, 112, 10.8, 83.5, 0, 0, 1}}},
    {"OTHH E1", {{UB_OK, 0, 2, 0, 0, 1, 0, 0, 41.0}, {UB_OK, 0, 2, 0, 0, 1, 0, 0, 41.0}}, {0, -1}, 2, {{30.35, 25.44, 77.2, 15, 93.8, 3, 1, 0}, {34.17, 21.48, 97.7, 16.7, 92.4, 0, 0, 1}}},
    {"VOBL V57", {{UB_OK, 1, 1, 1, 1, 0, 1, 0, 41.0}, {UB_OK, 1, 1, 1, 1, 0, 1, 0, 41.0}}, {0, 1}, 3, {{26.85, 28.38, 110.7, 10.1, 16.5, 3, 2, 0}, {38.29, 24.32, 110.1, 22.5, 22.2, 3, 13, 0}, {47.19, 17.84, 148.8, 21.3, 139, 3, 2, 0}}},
    {"WSSS G18", {{UB_OK, 0, 0, 1, 1, 0, 0, 1, 46.1}, {UB_OK, 0, 0, 1, 0, 1, 0, 1, 33.8}}, {1, 0}, 2, {{30.64, 33.17, 167.4, 13.95, 112.1, 0, 2, 0}, {26.96, 42.86, 136, 19.05, 79.1, 0, 1, 0}}},
    {"WSSS E5", {{UB_OK, 0, 1, 0, 1, 0, 0, 1, 41.5}, {UB_OK, 0, 1, 0, 1, 0, 0, 1, 41.5}}, {2, 0}, 3, {{22.76, 30.95, 140.4, 13.29, 96.7, 0, 11, 0}, {26.96, 20.03, -172.4, 8.4, 172.7, 0, 0, 1}, {20.23, 42.66, 129.4, 12.42, 78.3, 0, 0, 0}}},
    {"OMDB F13", {{UB_OK, 1, 0, 0, 1, 0, 1, 1, 35.5}, {UB_OK, 1, 0, 0, 1, 0, 1, 1, 35.5}}, {2, 1}, 3, {{32.6, 23.36, -172.91, 13.79, 146.2, 0, 0, 1}, {31.86, 28.28, 105.7, 16.59, 67.7, 1, 12, 0}, {32.28, 33.48, 93.5, 17.56, 80.8, 1, 2, 0}}},
    {"OMDB A3", {{UB_OK, 1, 1, 1, 0, 1, 0, 1, 29.8}, {UB_OK, 1, 1, 1, 0, 1, 0, 1, 29.8}}, {2, 1}, 3, {{32.36, 22.63, -176.62, 13.51, 144.57, 0, 0, 2}, {32.51, 27.26, 104.9, 15.89, 66.1, 1, 12, 0}, {33.09, 33.07, 90.9, 18.16, 96.2, 1, 2, 0}}},
    {"WIII 8", {{UB_OK, 0, 1, 1, 0, 0, 0, 1, 36.2}, {UB_OK, 0, 1, 1, 0, 0, 0, 1, 36.2}}, {1, 0}, 3, {{29.75, 36.72, 133.7, 19.07, 98, 0, 12, 0}, {28.63, 43.26, 129, 17.09, 93.1, 0, 2, 0}, {41.41, 19.93, 157.93, 15.45, 97.92, 0, 0, 1}}},
    {"ZBAA 221", {{UB_OK, 0, 0, 1, 1, 0, 1, 1, 63.2}, {UB_OK, 0, 0, 1, 1, 0, 1, 1, 63.2}}, {1, 0}, 2, {{33.38, 30.31, 108.3, 23.88, 95.5, 3, 13, 0}, {32.71, 37.64, 104.1, 22.92, 101.1, 3, 3, 0}}},
    {"EGLL 405", {{UB_OK, 2, 0, 1, 0, 1, 0, 0, 35.9}, {UB_OK, 2, 0, 1, 0, 1, 0, 0, 55.3}}, {0, -1}, 3, {{25.71, 38.83, 118.4, 13.33, 95.3, 0, 11, 0}, {26.03, 43.8, 92.2, 15.69, 97.1, 0, 1, 0}, {36.65, 28.03, 93.77, 16.18, 129.94, 0, 0, 1}}},
    {"UUEE 120A", {{UB_OK, 0, 0, 0, 0, 1, 0, 1, 38.4}, {UB_OK, 0, 0, 0, 0, 1, 0, 1, 38.4}}, {0, -1}, 3, {{24.74, 35.18, 132.3, 19.66, 109.8, 2, 1, 0}, {33.75, 34.7, -172.7, 17.92, 113.8, 2, 1, 0}, {61.8, 67.15, 171.9, 17.31, 141.9, 2, 1, 0}}},
    {"EDDM 318", {{UB_NO_WAY, 0, 0, 0, 0, 0, 0, 0, 0}, {UB_OK, 1, 0, 1, 0, 1, 0, 1, 32.4}}, {0, -1}, 2, {{16.38, 45.78, 169.3, 19.81, 94.6, 1, 2, 0}, {29.22, 37.53, -169.8, 19.06, 113.7, 1, 1, 0}}},
    {"LTFM A3-(F)", {{UB_OK, 0, 0, 1, 1, 0, 0, 1, 51.7}, {UB_OK, 0, 0, 1, 0, 0, 0, 1, 37.7}}, {2, 1}, 3, {{32.63, 35.62, 120.6, 18.4, 91.6, 2, 12, 0}, {32.63, 35.62, 179.6, 16.21, 164.9, 2, 2, 0}, {21.27, 53, 144.2, 19.83, 94, 2, 3, 0}}},
    {"LTFM B9-(F)", {{UB_OK, 0, 1, 1, 1, 0, 0, 1, 53.6}, {UB_OK, 0, 1, 1, 0, 1, 0, 1, 28.1}}, {2, 1}, 3, {{29.37, 34.5, 119.9, 18.14, 109.5, 2, 13, 0}, {29.37, 34.5, -173.4, 21.25, 109.5, 2, 3, 0}, {17.21, 54.2, 160.3, 23.15, 89.2, 2, 3, 0}}}
};
#define STANDS ((int)(sizeof stands / sizeof *stands))

/* ---- the pose: worked out by another program from another set of formulas (tower x, z, floor above its ground, its ground; sill, cab off the door) --------------- */
static void pose(void)
{
    static const struct { double x, z, h0, ground, sill, off, h, length, pitch, cab, legs, stairs, fx, fz; } T[] = {
        {31.0, 32.0, 9.4, 0.00, 8.35, 0, 125.942, 30.655, -2.245, -35.942, 8.329, 45.336, 7.961, 15.297},
        {19.5, 25.0, 9.4, 0.00, 8.35, 0, 129.542, 17.288, -4.125, -39.542, 8.405, 47.324, 8.089, 15.580},
        {38.0, 44.0, 9.4, 0.00, 8.35, 0, 133.313, 43.720, -1.553, -43.313, 8.303, 44.605, 7.709, 15.443},
        {23.8, 37.5, 9.8, 0.15, 8.26, 0, 143.146, 29.401, -3.652, -53.146, 8.295, 46.233, 7.624, 15.920},
        {34.0, 20.0, 9.4, -0.10, 8.65, 0, 102.140, 28.446, -1.583, -12.140, 8.604, 46.646, 8.240, 14.459},
        {31.0, 32.0, 9.4, 0.00, 8.35, 6, 133.723, 26.041, -2.664, -43.723, 8.345, 45.779, 13.816, 15.565}};
    unsigned i;
    for (i = 0; i < sizeof T / sizeof *T; ++i) {
        double dx = ub_std.cx + T[i].off - T[i].x, dz = ub_std.cz - T[i].z, fx, fz;
        UbPose q = {T[i].x, T[i].z, atan2(-dx, dz) / UB_RAD, hypot(dx, dz), 90.0, T[i].h0, T[i].sill - UB_SILL_DROP - T[i].ground, 0, UB_DOWN};
        UbObject v;
        ub_object(&q, -T[i].ground, -T[i].ground, 1.0, &v);
        fx = q.x - v.foot * sin(q.h * UB_RAD); fz = q.z + v.foot * cos(q.h * UB_RAD);
        CHECK(NEAR(q.h, T[i].h, 0.006) && NEAR(v.length, T[i].length, 0.0011) && NEAR(v.pitch, T[i].pitch, 0.006) && NEAR(v.cab, T[i].cab, 0.006));
        CHECK(NEAR(v.legs, T[i].legs, 0.0011) && NEAR(v.stairs, T[i].stairs, 0.006) && NEAR(fx, T[i].fx, 0.0011) && NEAR(fz, T[i].fz, 0.0011) && v.floor == T[i].h0);
        ub_object(&q, 0.0, 0.0, 0.0, &v);
        CHECK(v.stairs == 0.0);
    }
}

/* ---- the frame ------------------------------------------------------------------------------------------------------------------------------- */
static void frame(void)
{
    UbAnchor east = {100.0, -50.0, 90.0};
    double x, z, px, pz;
    int i;
    ub_to_local(&east, 3.0, UB_REF_Z + 10.0, &px, &pz);              /* nose east: ahead = +x, its left = north = -z */
    CHECK(NEAR(px, 110.0, 1e-9) && NEAR(pz, -53.0, 1e-9));
    for (i = 0; i < 12; ++i) {
        UbAnchor a = {i * 7.0, -i * 31.0, i * 33.0};
        ub_to_local(&a, i - 5.0, 3.0 * i, &px, &pz); ub_from_local(&a, px, pz, &x, &z);
        CHECK(NEAR(x, i - 5.0, 1e-9) && NEAR(z, 3.0 * i, 1e-9));
    }
    /* 0.5 degrees between the grid and true north */
    { UbAnchor a = ub_anchor(10.0, 20.0, 10.0 + 111.0 * sin(0.5 * UB_RAD), 20.0 - 111.0 * cos(0.5 * UB_RAD), 90.0); CHECK(a.x == 10.0 && a.z == 20.0 && NEAR(a.psi, 90.5, 1e-9)); }
}

/* ---- shapes ----------------------------------------------------------------------------------------------------------------------------------- */
static void shapes(void)
{
    UbShape a, b, c;
    ub_box(&a, 0.0, 0.0, 0.0, 0.0, 10.0, -1.0, 1.0, 0.0, 2.0, UT_TUNNEL);                    /* along +z; t to the right of the way = to -x */
    ub_box(&b, 5.0, 0.0, 0.0, 0.0, 10.0, -1.0, 1.0, 3.0, 4.0, UT_TUNNEL);
    ub_disc(&c, 0.0, 13.0, 1.0, 0.0, 9.0, UT_TOWER);
    CHECK(NEAR(ub_plan_gap(&a, &b, 1e9), 3.0, 1e-9) && NEAR(ub_plan_gap(&a, &c, 1e9), 2.0, 1e-9) && NEAR(ub_plan_gap(&c, &a, 1e9), 2.0, 1e-9));
    CHECK(NEAR(ub_shape_gap(&a, &b, 1e9), hypot(3.0, 1.0), 1e-9) && NEAR(ub_slack(&a, &b, 0.5, 0.25, 1e9), 2.5, 1e-9));
    ub_box(&b, 0.0, 5.0, 90.0, -4.0, 4.0, -1.0, 1.0, 0.0, 2.0, UT_TUNNEL);                   /* across it */
    CHECK(ub_plan_gap(&a, &b, 1e9) < -1.9 && ub_shape_gap(&a, &b, 1e9) < -1.9);
    ub_box(&b, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 3.0, 0.0, 1.0, UT_STAIRS);
    CHECK(b.x[2] < 0.0);                                                                     /* the stairs are on the right of the tunnel */
}
/* The airport's bridge measured on X-Plane's object: a folding wall fills the gap on the left of its cab when that turns to the right */
static void folding_wall(void)
{
    static const double turned[4][2] = {{-60.0, 1.45}, {3.0, 1.45}, {20.0, 2.385}, {60.0, 3.21}};      /* cab off the tunnel; widest place on its left, 1 m before the pivot */
    UbTower k = {0.0, 0.0, 90.0, 20.0, 0.0, 0, 1, 0};
    UbShape a[UB_AB_SHAPES], point;
    int i, j, n;
    for (i = 0; i < 4; ++i) {
        double h = 90.0 + turned[i][0], s = sin(h * UB_RAD), c = cos(h * UB_RAD), gap = 1e9;
        n = ub_ab_shapes(&k, 90.0, 20.0, h, 4.0, 0.0, a);                                               /* level, as it was measured */
        ub_disc(&point, -20.0 - 1.0 * s + 5.0 * c, 1.0 * c + 5.0 * s, 0.0, 0.0, 9.0, UT_WALL);          /* 5 m to the left of there */
        for (j = 0; j < n; ++j) if (a[j].tag == UT_CAB) gap = fmin(gap, ub_plan_gap(&point, a + j, 1e9));
        CHECK(gap <= 5.0 - turned[i][1] + 1e-9 && gap > 5.0 - turned[i][1] - 0.35);                     /* the front of the cab is 0.23 m wider */
    }
}
/* Points of X-Plane's object that no shape may leave out: the shortest one at door M2L, where its tunnel climbs 6 degrees and all of it leans; and its stairs, which are
 * 7 m long and stand on the ground: the lower the floor, the farther back is their foot */
static void whole(void)
{
    static const struct { double len, floor, h, s, t, y; const char *part; } far_out[] = {      /* tunnel; ahead of the cab pivot, to the right, above its floor */
        {11.2, 5.30, 150, -1.44, 0.59, -4.89, "wheels"}, {11.2, 5.30, 150, -3.60, 1.32, 3.24, "legs"}, {11.2, 5.30, 150, -3.60, -1.27, 3.24, "legs"}, {11.2, 5.30, 150, -2.78, 1.50, 3.71, "rail"},
        {11.2, 5.30, 150, -0.36, -3.30, 3.35, "side of the cab"}, {11.2, 5.30, 115, 2.00, 0.44, 3.69, "front of the cab"}, {11.2, 5.30, 75, -7.80, 1.00, -2.93, "air unit"},
        {11.2, 5.30, 75, -0.56, 1.10, -1.54, "under the cab"}, {11.2, 5.30, 75, -1.42, 2.27, -0.48, "landing"},
        {17.0, 4.00, 0, -8.32, 2.25, -3.12, "stairs"}, {33.0, 4.00, 0, -8.32, 2.28, -3.12, "stairs"}, {17.0, 5.30, 0, -7.66, 2.25, -4.58, "stairs"}, {21.0, 5.30, 0, -7.61, 2.26, -4.59, "stairs"},
        {33.0, 5.30, 0, -7.53, 2.25, -4.61, "stairs"}, {21.0, 4.00, 0, -0.95, 1.30, -0.45, "landing"}
    };
    UbShape a[UB_AB_SHAPES], point;
    int i, j, n;
    for (i = 0; i < (int)(sizeof far_out / sizeof *far_out); ++i) {
        UbTower k = {0.0, 0.0, 0.0, far_out[i].len, 0.0, 0, far_out[i].len > 30.0 ? 3 : far_out[i].len > 20.0 ? 1 : 0, 0};
        double h = far_out[i].h, s = k.len + far_out[i].s, t = far_out[i].t, y = far_out[i].floor + far_out[i].y, sh = sin(h * UB_RAD), ch = cos(h * UB_RAD), gap = 1e9;
        n = ub_ab_shapes(&k, h, k.len, 90.0, far_out[i].floor, 0.0, a);
        ub_disc(&point, -s * sh - t * ch, s * ch - t * sh, 0.0, y, y, UT_WALL);
        for (j = 0; j < n; ++j) gap = fmin(gap, ub_shape_gap(&point, a + j, 1e9));
        if (gap > 0.1) { ++failures; fprintf(stderr, "the %s of the airport's bridge (%.0f m, floor %.1f m) stick out %.2f m\n", far_out[i].part, k.len, far_out[i].floor, gap); }
    }
}
/* No shape is much wider than what is there either: at WSSS E5 our tunnel passes the leg heads of the bridge at M2L in 0.31 m, measured on both objects. The plan has to know
 * more than 0.25 m of it, or a pilot there is told that no bridge fits */
static void narrow(void)
{
    static const UbTower k = {22.76, 30.95, 140.4, 13.29, 96.7, 0, 11, 0};
    const UbPose q = {22.76, 30.95, 135.633, 23.682, 90.0, 8.6, 8.2, 0, UB_SWINGING};
    UbShape a[UB_SHAPES], b[UB_AB_SHAPES];
    UbDock d[2];
    double gap = 1e9;
    int i, j, na = ub_up_shapes(&q, a), nb;
    ub_docks(&ub_std, d); nb = ub_ab_way(&k, d + 1, 1.0, 0, 0.25, b);
    for (i = 0; i < na; ++i) for (j = 0; j < nb; ++j) if (a[i].tag == UT_TUNNEL && b[j].tag == UT_LEGS) gap = fmin(gap, ub_shape_gap(a + i, b + j, 1e9));
    CHECK(gap > 0.25 && gap < 0.312);
}

/* ---- a way in small steps ---------------------------------------------------------------------------------------------------------------------- */
static UbShape walls[32];        /* of the stand that is looked at */
static int walls_n;
static double least_gap = 0.25;  /* what a plan of the narrow kind promises to other bridges and walls */
/* The least room of one pose: *air to the aircraft, *rest to everything else, both less what the plan promises */
static double round_gap(const UbShape *a, const UbShape *b) { return hypot(a->bx - b->bx, a->bz - b->bz) - a->br - b->br; }
static void room(const UbPlan *p, const UbTower *k, int n, const UbPose *q, double u, double want_air, double *air, double *rest)
{
    UbShape a[UB_SHAPES], ac[UB_AIRCRAFT], b[UB_AB_SHAPES];
    UbDock d[2];
    double gap = p->tier ? least_gap : 0.50, over = p->tier ? fmin(least_gap, 0.15) : 0.25;
    int na = ub_up_shapes(q, a), i, j, t, s, m, own;
    ub_aircraft(ac, UB_STANDS); ub_docks(&ub_std, d);
    for (i = 0; i < na; ++i) for (j = 0; j < UB_AIRCRAFT; ++j)
        if (round_gap(a + i, ac + j) - want_air < *air && !(u > 0.9 && ac[j].tag == UT_FUSELAGE && (a[i].tag == UT_CAB || a[i].tag == UT_CORE || a[i].tag == UT_LANDING))) *air = fmin(*air, ub_shape_gap(a + i, ac + j, 1e9) - want_air);
    for (i = 0; i < na; ++i) for (j = 0; j < walls_n && p->tier != 2; ++j) if (a[i].tag != UT_TOWER) *rest = fmin(*rest, ub_slack(a + i, walls + j, gap, over, 1e9));
    for (t = 0; t < n; ++t) for (own = k[t].fixed != 2 && hypot(k[t].x - k[p->tower].x, k[t].z - k[p->tower].z) < 1.0, s = UB_PARKED; s <= UB_AT_M2L; s *= 2) {
        if (s == UB_PARKED ? p->after && !(p->role[t] & UB_PARKED) : !(p->role[t] & s)) continue;      /* what may still stand at its place is in the way there */
        if (p->tier == 2 && k[t].fixed == 1) continue;
        m = s == UB_PARKED ? ub_ab_shapes(k + t, k[t].h, ub_ab_length(k + t), k[t].cab, k[t].fixed == 2 ? 8.0 : 4.0, 0.0, b) : ub_ab_way(k + t, d + (s == UB_AT_M2L), 1.0, 0, 0.25, b);
        for (i = 0; i < na; ++i) for (j = 0; j < m; ++j)
            if (round_gap(a + i, b + j) - gap < *rest && !(a[i].tag == UT_TOWER && (own || j == 0)) && !(a[i].tag == UT_TUNNEL && b[j].tag == UT_RAIL)) *rest = fmin(*rest, ub_slack(a + i, b + j, gap, over, 1e9));
    }
}
/* While it is parked: never in the way of the aircraft that rolls in, nor of the airport's bridges wherever they are on their way */
static void parked(const UbPlan *p, const UbTower *k, int n)
{
    static const double taxi[3] = {5.0, 2.5, 3.5};
    UbShape a[UB_SHAPES], ac[UB_AIRCRAFT], b[UB_AB_SHAPES];
    UbDock d[2];
    UbPose q = ub_way(p, &ub_std, 0.0);
    double roll = 1e9, rest = 1e9;
    int na = ub_up_shapes(&q, a), i, j, t, s, v, m, own;
    ub_aircraft(ac, UB_ROLLS_IN); ub_docks(&ub_std, d);
    for (i = 0; i < na; ++i) for (j = 0; j < UB_AIRCRAFT; ++j) roll = fmin(roll, ub_plan_gap(a + i, ac + j, 1e9));      /* any height: the wing tip bends */
    CHECK(roll >= taxi[p->tier] - 1e-6 && NEAR(roll, p->s_taxi, 1e-4));
    for (t = 0; t < n; ++t) for (own = hypot(k[t].x - k[p->tower].x, k[t].z - k[p->tower].z) < 1.0, s = 0; s < 2; ++s) if (p->role[t] & (s ? UB_AT_M2L : UB_AT_M1L)) for (v = 0; v <= 500; ++v) {
        m = ub_ab_way(k + t, d + s, (v / 2) / 250.0, v & 1, 0.25, b);
        for (i = 0; i < na; ++i) for (j = 0; j < m; ++j)
            if (round_gap(a + i, b + j) - 0.5 < rest && !(a[i].tag == UT_TOWER && (own || j == 0)) && !(a[i].tag == UT_TUNNEL && b[j].tag == UT_RAIL))
                rest = fmin(rest, ub_slack(a + i, b + j, p->tier ? 0.25 : 0.50, p->tier ? 0.15 : 0.25, 1e9));
    }
    CHECK(rest > -0.02);
}
static void cab_at(const UbPose *q, double *x, double *z) { *x = q->x - q->len * sin(q->h * UB_RAD); *z = q->z + q->len * cos(q->h * UB_RAD); }
static void walk(const char *name, const UbPlan *p, const UbTower *k, int n, double want_air, int steps)
{
    static UbDrive d;
    UbTimes t;
    UbPose q, last;
    double air = 1e9, rest = 1e9, x, z, x0 = 0, z0 = 0, fx, fz, fx0 = 0, fz0 = 0, turn0 = 0, l0 = 0, r0 = 0, u0 = -1, v0 = 0, sec;
    int i, bad = failures;
    /* where it starts and where it ends */
    q = ub_way(p, &ub_std, 0.0);
    CHECK(q.h == p->h0 && q.len == p->l0 && q.x == p->x && q.z == p->z && q.stairs == UB_FOLDED);
    q = ub_way(p, &ub_std, 1.0); cab_at(&q, &x, &z);
    CHECK(NEAR(x, ub_std.cx + ub_std.align, 1e-6) && NEAR(z, ub_std.cz, 1e-6) && NEAR(ub_wrap(q.cab - 90.0), 0.0, 1e-9));
    q = ub_way(p, &ub_std, 2.0); cab_at(&q, &x, &z);
    CHECK(NEAR(x, ub_std.cx, 1e-9) && NEAR(z, ub_std.cz, 1e-9) && NEAR(ub_wrap(q.cab - 90.0), 0.0, 1e-9) && NEAR(q.floor_c, p->floor_c, 1e-9));
    /* room along the way, limits of the joints */
    for (i = 0; i <= steps; ++i) {
        double u = 2.0 * i / steps;
        q = ub_way(p, &ub_std, u);
        if (i == steps && p->stairs) q.stairs = UB_SWINGING;
        room(p, k, n, &q, u, want_air, &air, &rest);
        CHECK(q.len > ub_sizes[p->size].min - 1e-6 && q.len < ub_sizes[p->size].max + 1e-6 && q.cab - q.h < 20.001 && q.cab - q.h > -88.001);
        CHECK(q.floor_c >= p->floor_c - 1e-9 && (q.floor_t - q.floor_c) / (q.len - UB_AXIS) < ub_std.slope + 1e-9);
    }
    CHECK(air > -0.005); CHECK(rest > -0.005);
    if (air <= -0.005 || rest <= -0.005) fprintf(stderr, "    %.3f m less room to the aircraft, %.3f m to the bridges\n", -air, -rest);
    /* in time, at 100 and at 15 pictures a second: nothing jumps, nothing is faster than it may be, the wheels never slip */
    ub_drive(p, &ub_std, &d); ub_schedule(p, &ub_std, &t);
    CHECK(t.off >= 0.0 && t.line > t.off + 1.0 && t.door >= t.line + UB_LAST_S && NEAR(t.all, t.door + UB_CANOPY_S, 1e-9) && t.speed >= 0.5 && t.speed <= 1.0);
    CHECK(ub_progress(&t, -1.0) == 0.0 && ub_progress(&t, t.all + 9.0) == 2.0 && ub_canopy(&t, t.door) == 0.0 && NEAR(ub_canopy(&t, t.all), 1.0, 1e-9));
    for (i = 0; i < 2; ++i) {
        double step = i ? 1.0 / 15.0 : 0.01, slip = i ? 0.004 : 0.0006;
        for (sec = 0.0, u0 = -1.0; sec <= t.all + step; sec += step) {
            double u = ub_progress(&t, sec), turn, l, r, move, spin, along, across, v;
            q = ub_way(p, &ub_std, u); cab_at(&q, &x, &z); ub_foot(&q, &fx, &fz); ub_wheels(&d, u, &turn, &l, &r);
            if (u0 >= 0.0) {
                v = hypot(x - x0, z - z0) / step;
                CHECK(u >= u0 && v <= t.speed + 0.03 && hypot(fx - fx0, fz - fz0) / step <= t.speed + 0.03);
                CHECK(fabs(v - v0) <= 0.07 + 1.2 * UB_ACCEL * step);
                CHECK(fabs(q.cab - last.cab) <= UB_CAB_RATE * step * 1.20 + 1e-6);
                CHECK(fabs(turn - turn0) <= 1.55 * UB_TURN_RATE * step + 1e-6);
                CHECK(fabs(q.floor_c - last.floor_c) <= 0.12 * step + 1e-6);
                if (u > 1.0) CHECK(v < 0.4);
                move = (l + r - l0 - r0) / 2.0; spin = (l - l0 - r + r0) / (2.0 * UB_TRACK) / UB_RAD;
                along = (fz - fz0) * cos((turn + turn0) / 2.0 * UB_RAD) - (fx - fx0) * sin((turn + turn0) / 2.0 * UB_RAD);
                across = -(fz - fz0) * sin((turn + turn0) / 2.0 * UB_RAD) - (fx - fx0) * cos((turn + turn0) / 2.0 * UB_RAD);
                CHECK(NEAR(move, along, slip) && fabs(across) <= slip && NEAR(spin, turn - turn0, 0.06 + (i ? 0.1 : 0.0)));
                v0 = v;
            } else v0 = 0.0;
            u0 = u; last = q; x0 = x; z0 = z; fx0 = fx; fz0 = fz; turn0 = turn; l0 = l; r0 = r;
            if (failures > bad + 5) { fprintf(stderr, "    %s at %.2f s, u %.4f\n", name, sec, u); return; }
        }
        CHECK(u0 == 2.0);
    }
    if (failures > bad) fprintf(stderr, "    %s\n", name);
}

/* ---- the plan between the plugins ------------------------------------------------------------------------------------------------------------------ */
static void pack(const UbPlan *p)
{
    float f[UB_PLAN_FLOATS], g[UB_PLAN_FLOATS];
    UbPlan r;
    int i, j;
    ub_plan_pack(p, 41, f);
    CHECK(ub_plan_unpack(f, &r) == 41 && r.size == p->size && r.style == p->style && r.stairs == p->stairs);
    for (i = 0; i <= 50; ++i) {
        UbPose a = ub_way(p, &ub_std, i / 25.0), b = ub_way(&r, &ub_std, i / 25.0);
        double xa, za, xb, zb;
        cab_at(&a, &xa, &za); cab_at(&b, &xb, &zb);
        CHECK(hypot(xa - xb, za - zb) < 0.0005 && hypot(a.x - b.x, a.z - b.z) < 0.0001 && fabs(a.cab - b.cab) < 0.0005 && fabs(a.floor_c - b.floor_c) < 0.0001 && a.floor_t - b.floor_t < 0.0001);
    }
    for (i = 0; i < 21; ++i) for (j = 0; j < 3; ++j) {               /* nothing that is not a plan is drawn */
        memcpy(g, f, sizeof g); g[i] = j == 0 ? NAN : j == 1 ? INFINITY : -1e9f;
        CHECK(ub_plan_unpack(g, &r) == 0);
    }
    memcpy(g, f, sizeof g); g[0] = 0.0f; CHECK(ub_plan_unpack(g, &r) == 0);
    memcpy(g, f, sizeof g); g[1] = 2.0f; CHECK(ub_plan_unpack(g, &r) == 0);
    memcpy(g, f, sizeof g); g[2] = 4.0f; CHECK(ub_plan_unpack(g, &r) == 0);
    memcpy(g, f, sizeof g); g[3] = 3.0f; CHECK(ub_plan_unpack(g, &r) == 0);
    memcpy(g, f, sizeof g); g[11] = 60.0f; CHECK(ub_plan_unpack(g, &r) == 0);
    memcpy(g, f, sizeof g); g[8] = 2.0f; CHECK(ub_plan_unpack(g, &r) == 0);
}

/* ---- the aircraft has stopped beside its place -------------------------------------------------------------------------------------------------------- */
/* Everything as an aircraft sees it that stands at `to` instead of `from` */
static void seen(const UbTower *k, int n, const UbAnchor *from, const UbAnchor *to, UbTower *o)
{
    double px, pz, turned = to->psi - from->psi;
    int i;
    for (i = 0; i < n; ++i) { o[i] = k[i]; ub_to_local(from, k[i].x, k[i].z, &px, &pz); ub_from_local(to, px, pz, &o[i].x, &o[i].z); o[i].h = ub_wrap(k[i].h - turned); o[i].cab = ub_wrap(k[i].cab - turned); }
}
static void beside(const char *name, const UbPlan *p, const UbTower *k, int n, int *tried, int *found)
{
    UbAnchor from = {1200.0, -340.0, 77.0}, to;
    UbTower o[4];
    UbPlan r;
    int i;
    for (i = 0; i < 8; ++i) {
        double a = 45.0 * i * UB_RAD, x, z, px, pz, qx, qz;
        UbPose q0 = ub_way(p, &ub_std, 0.0), q1;
        to.x = from.x + 0.5 * cos(a); to.z = from.z + 0.5 * sin(a); to.psi = from.psi + (i & 1 ? 2.0 : -2.0);
        seen(k, n, &from, &to, o); ++*tried;
        if (ub_replan(o, n, 0, 0, &opt, 1, p, &from, &to, &work, &r) != UB_OK) { CHECK(r.reason >= UB_NO_REACH && r.reason <= UB_NO_WAY); continue; }
        ++*found;
        /* on the ground nothing has moved */
        q1 = ub_way(&r, &ub_std, 0.0);
        cab_at(&q0, &x, &z); ub_to_local(&from, x, z, &px, &pz); cab_at(&q1, &x, &z); ub_to_local(&to, x, z, &qx, &qz);
        CHECK(hypot(px - qx, pz - qz) < 1e-6 && NEAR(ub_wrap(q0.cab + from.psi - q1.cab - to.psi), 0.0, 1e-6) && q0.floor_c == q1.floor_c && r.floor_t == p->floor_t && r.size == p->size && r.tower == p->tower);
        ub_to_local(&from, p->x, p->z, &px, &pz); ub_to_local(&to, r.x, r.z, &qx, &qz);
        CHECK(hypot(px - qx, pz - qz) < 1e-6);
        if (i % 4 == 0) { least_gap = 0.10; walk(name, &r, o, n, r.tier ? 0.30 : 0.50, 200); least_gap = 0.25; }
    }
}

/* ---- walls and fixed bridges of the scenery, more bridges than it can look at ------------------------------------------------------------------------------- */
static void between_walls(int show)      /* moved by openSAM */
{
    UbTower many[3 * UB_TOWERS];
    UbPlan p;
    int i, j, tight = 0;
    opt.who = UB_OPENSAM;
    for (i = 0; i < (int)(sizeof walled / sizeof *walled); ++i) {
        const double *w = walled[i].wall[0];
        for (walls_n = 0; walls_n < walled[i].nw; ++walls_n, w += 7)
            ub_box(walls + walls_n, w[0], w[1], atan2(w[0] - w[2], w[3] - w[1]) / UB_RAD, 0.0, hypot(w[2] - w[0], w[3] - w[1]), -w[4], w[4], w[5], w[6], UT_WALL);
        CHECK(ub_choose(walled[i].k, walled[i].n, walls, walls_n, &opt, 1, &work, &p) == walled[i].reason);
        if (show) printf("%-28s %-42s tower %2d tier %d heading %5.1f length %4.1f floor %.1f parked %5.1f %4.1f\n", walled[i].name, ub_reason(p.reason), p.tower, p.tier, p.h2, p.l2, p.floor_t, p.h0, p.l0);
        if (p.reason != walled[i].reason) fprintf(stderr, "    %s: %s\n", walled[i].name, ub_reason(p.reason));
        if (p.reason || walled[i].reason) continue;
        CHECK(p.tower == walled[i].tower && p.size == walled[i].size && p.tier == walled[i].tier && p.after == walled[i].after && p.over == walled[i].over && p.stairs == walled[i].stairs);
        CHECK(NEAR(p.h2, walled[i].h2, 0.001) && NEAR(p.l2, walled[i].l2, 0.001) && NEAR(p.floor_t, walled[i].floor_t, 0.001) && NEAR(p.h0, walled[i].h0, 0.001) && NEAR(p.l0, walled[i].l0, 0.001));
        CHECK(ub_together(walled[i].k, walled[i].n, &opt, &p) == walled[i].both);
        walk(walled[i].name, &p, walled[i].k, walled[i].n, 0.50, 400); tight += p.tier > 0;
    }
    walls_n = 0; CHECK(tight > 5);
    /* only the first UB_TOWERS count, everywhere */
    for (i = 0; i < 3 * UB_TOWERS; ++i) { many[i] = walled[0].k[0]; many[i].x += 200.0 + 30.0 * i; }
    many[0] = walled[1].k[0]; many[1] = walled[1].k[1];
    CHECK(ub_choose(many, 3 * UB_TOWERS, 0, 0, &opt, 1, &work, &p) == UB_OK && ub_together(many, UB_TOWERS, &opt, &p) == 1);
    for (i = UB_TOWERS; i < 3 * UB_TOWERS; ++i) for (j = 0, many[i] = many[0]; j < 4; ++j) { many[i].z += 1.5 * j; CHECK(ub_together(many, 3 * UB_TOWERS, &opt, &p) == 1); }
}

/* ---- the ground vehicles beside the bridges -------------------------------------------------------------------------------------------------------------- */
static UbShape around[80000];
static int around_n;
static void put(const UbTower *k, const UbDock *d, double v, int line) { around_n += ub_ab_way(k, d, v, line, 0.0, around + around_n); }
/* The bridges between the places bridge_room.h looks at; `standing` of them come first */
static int bridges_around(const UbPlan *p, const UbTower *k, int n)
{
    UbDock d[2];
    int role[UB_TOWERS], i, j, v, pass, standing = 0;
    ub_docks(&ub_std, d); ub_roles(k, n, d, opt.who, role);
    around_n = 0;
    for (pass = 0; pass < 2; ++pass) {
        for (i = 0; i < n; ++i) {
            if (!pass) around_n += ub_ab_shapes(k + i, k[i].h, ub_ab_length(k + i), k[i].cab, k[i].fixed == 2 ? 8.0 : 4.0, 0.0, around + around_n);
            for (j = 0; j < 2; ++j) if (role[i] & (j ? UB_AT_M2L : UB_AT_M1L)) {
                if (!pass) put(k + i, d + j, 1.0, 0);
                for (v = 0; pass && v < 2 * GR_THEIRS; ++v) put(k + i, d + j, (v / 2 + 0.5) / GR_THEIRS, v & 1);
            }
        }
        for (v = pass ? 0 : -1; p && v < (pass ? GR_OURS : 1); ++v) {
            UbPose q = ub_way(p, &ub_std, pass ? (2.0 * v + 1.0) / GR_OURS : v < 0 ? 0.0 : 2.0);
            around_n += ub_up_shapes(&q, around + around_n);
        }
        if (!pass) standing = around_n;
    }
    return standing;
}
static double room_of(const GsType *t, GsPose p, double high, int m)
{
    UbShape v;
    double g = 1.0;
    int i;
    ub_box(&v, p.x, p.z, p.a, -t->rear, t->front, -t->left, t->right, 0.0, high, UT_WALL);
    for (i = 0; i < m; ++i) if (around[i].y0 < high + GR_ABOVE && !ub_apart(&v, around + i, g)) g = fmin(g, ub_plan_gap(&v, around + i, g));
    return g;
}
/* What is seen of our vehicles never comes near a bridge; what is not seen would. Counts the vehicles and those that are not seen to do everything */
static void vehicles(const char *name, const UbPlan *p, const UbTower *k, int n, int *all, int *hidden)
{
    int i, row[GS_SERVICES] = {0}, standing = bridges_around(p, k, n), before = failures;
    GsRoom r;
    CHECK(gs_room(k, n, &opt, p, &r) == 1 && around_n < 79000);
    for (i = 0; i < GS_VEHICLES; ++i) {
        const GsVehicle *v = &gs_vehicles[i];
        const GsType *t = &gs_types[v->type];
        const GsPose dock = {v->x + sin(v->a * GS_RAD) * t->reach, v->z - cos(v->a * GS_RAD) * t->reach, v->a};
        int seen = gs_seen(r.place[v->service], row[v->service]++), count = v->service == GS_STAIRS ? standing : around_n;
        double at, way = 1.0, m, c, q;
        if (!gs_in_use(v, r.place[v->service]) || !(t->front > 0.0)) continue;
        at = room_of(t, dock, fmax(t->top, t->high), count);
        for (m = GR_STEP / 2.0; m < gs_length(v->in) + v->trail; m += GR_STEP) way = fmin(way, room_of(t, gs_before(dock, v->in, m, &c, &q), t->high, count));
        for (m = GR_STEP / 2.0; m < gs_length(v->out); m += GR_STEP) way = fmin(way, room_of(t, gs_after(dock, v->out, m, &c, &q), t->high, count));
        if (v->service == GS_STAIRS) { if (!r.no_stairs) CHECK(at > 0.5 && way > 0.3); continue; }
        ++*all; *hidden += seen != GS_DRIVES;
        if (seen == GS_DRIVES) CHECK(at > 0.22 && way > 0.22);
        if (seen == GS_APPEARS) CHECK((at > 0.22 || v->service == GS_TUG) && (fmin(at, way) < 0.85 || v->type == GV_DOLLY || v->type == GV_TRACTOR));
        if (seen == GS_UNSEEN) CHECK(at < 0.85);
        if (failures > before) { fprintf(stderr, "    %s: vehicle %d (%s), seen %d, %.2f m at the aircraft, %.2f m on its way\n", name, i, t->object, seen, at, way); return; }
    }
}
/* A service keeps its places until it is away; without bridges everything is as usual */
static void places(void)
{
    GsRoom r;
    UbTower far_off = {-60.0, 120.0, 10.0, 20.0, 10.0, 0, 1, 0};
    double in[GS_SERVICES] = {0};
    int place[GS_SERVICES] = {0}, i;
    CHECK(gs_room(0, 0, &ub_std, 0, &r) && gs_room(&far_off, 1, &ub_std, 0, &r) && !r.no_stairs);
    for (i = 0; i < GS_SERVICES; ++i) CHECK(r.place[i] == 0);
    for (i = 0; i < GS_SERVICES; ++i) r.place[i] = 1;
    in[GS_ACU] = 0.2; in[GS_CHOCKS] = 1.0; gs_room_places(&r, in, place);
    CHECK(place[GS_ACU] == 0 && place[GS_ASU] == 1 && place[GS_CHOCKS] == 1);
    in[GS_ACU] = 0.0; gs_room_places(&r, in, place); CHECK(place[GS_ACU] == 1);
    /* a fixed bridge that starts beside the left dispenser and leads away behind it: 0.5 m from it only the dispenser is not seen, 0.6 m from it everything is as usual */
    for (i = 0; i < 2; ++i) {
        UbTower beside_it = {19.8 + gs_types[GV_DISPENSER].left + 1.45 + 0.5 + 0.1 * i, 5.0, -120.0, 20.0, -120.0, 0, 1, 1};
        int s;
        CHECK(gs_room(&beside_it, 1, &ub_std, 0, &r));
        for (s = 0; s < GS_SERVICES; ++s) CHECK(r.place[s] == (s == GS_FUEL && !i ? GS_UNSEEN << 1 : 0));
    }
}
/* The neighbour's bridge stands parked on our right: nothing of it matters to our bridge, but the tug, the dolly trains, the loaders and the catering drive there.
 * gs_room() gets a list of its own, with the bridges of both sides; without them its answer sends vehicles through it */
static void right_hand(void)
{
    static const struct { const char *name; int left, n; UbTower k[6]; } two[] = {
        {"UUEE 120A", 3, 4, {{24.74, 35.18, 132.3, 19.7, 109.8, 2, 1, 0}, {33.75, 34.70, -172.7, 17.9, 113.8, 2, 1, 0}, {61.80, 67.15, 171.9, 17.3, 141.9, 2, 1, 0}, {-12.08, 40.56, 108.2, 30.8, 43.8, 2, 2, 0}}},
        {"CYYC Gate 35B", 3, 6, {{12.41, 47.61, -163.3, 21.7, 143.7, 0, 1, 0}, {52.16, 38.64, -158.0, 20.9, 98.6, 0, 1, 0}, {15.85, 77.01, 2.2, 20.7, -18.6, 0, 1, 0},
                                 {-51.12, 47.94, 169.9, 21.6, 81.0, 0, 1, 0}, {-20.42, 47.76, 178.4, 25.9, 170.3, 0, 1, 0}, {-38.85, 78.02, -9.4, 21.5, -68.3, 0, 2, 0}}},
        {"PAFA Gate 6", 1, 2, {{12.29, 47.18, 177.4, 26.4, 102.3, 0, 2, 0}, {-29.22, 42.30, 155.3, 14.8, 77.9, 0, 0, 0}}},
    };
    UbPlan p;
    GsRoom left, both;
    int i, j, s, all = 0, hidden = 0, role[UB_TOWERS], went[UB_TOWERS];
    UbDock d[2];
    for (i = 0; i < 3; ++i) for (s = UB_ANYBODY; s <= UB_XPLANE; ++s) {
        opt = ub_std; opt.who = s; ub_docks(&opt, d);
        ub_roles(two[i].k, two[i].left, d, s, went); ub_roles(two[i].k, two[i].n, d, s, role);
        for (j = 0; j < two[i].n; ++j) CHECK(role[j] == (j < two[i].left ? went[j] : UB_PARKED));                    /* no bridge comes from the other side */
        ub_choose(two[i].k, two[i].left, 0, 0, &opt, 1, &work, &p);
        CHECK(gs_room(two[i].k, two[i].left, &opt, &p, &left) && gs_room(two[i].k, two[i].n, &opt, &p, &both));
        CHECK(memcmp(&left, &both, sizeof left) != 0);
        vehicles(two[i].name, p.reason == UB_OK ? &p : 0, two[i].k, two[i].n, &all, &hidden);
        CHECK(gs_room(two[i].k + two[i].left, two[i].n - two[i].left, &opt, 0, &both) == 1);                              /* a stand that has no bridge itself */
        vehicles(two[i].name, 0, two[i].k + two[i].left, two[i].n - two[i].left, &all, &hidden);
    }
    CHECK(hidden * 50 > all);
}
/* Which bridge goes where. Our plan never counts on a bridge to leave its place that may stay there, and never forgets one that may come */
static void who_moves(const char *name, const UbTower *k, int n, const int *go)
{
    UbDock d[2];
    int pick[2], role[UB_TOWERS], any[UB_TOWERS], i, j;
    ub_docks(&ub_std, d); ub_opensam(k, n, d, 0.0, 0.0, pick);
    CHECK(pick[0] == go[0] && pick[1] == go[1]);
    if (pick[0] != go[0] || pick[1] != go[1]) fprintf(stderr, "    %s: openSAM sends %d and %d, not %d and %d\n", name, go[0], go[1], pick[0], pick[1]);
    ub_roles(k, n, d, UB_ANYBODY, any);
    for (j = UB_OPENSAM; j <= UB_XPLANE; ++j) {
        ub_roles(k, n, d, j, role);
        for (i = 0; i < n; ++i) {
            CHECK(role[i] > 0 && !(role[i] & ~any[i]) && (!k[i].fixed || role[i] == UB_PARKED));
            if (j == UB_OPENSAM) CHECK(role[i] & (i == go[0] ? UB_AT_M1L : i == go[1] ? UB_AT_M2L : UB_PARKED));
            else CHECK(!(role[i] & (k[i].size >= 10 ? UB_AT_M1L : UB_AT_M2L)));            /* X-Plane never sends one to the other door */
        }
    }
}
/* RKSI 267: the bridge for M1L starts 64 m from the middle of the aircraft. openSAM looks 60 m to the four sides of the map, so it depends on where the aircraft points
 * whether it sees that one. There it does not: the other bridge goes to M1L, and this one stays where it is */
static void out_of_sight(void)
{
    static const UbTower k[3] = {{41.39, 20.95, -171.4, 14.4, 171.6, 0, 0, 2}, {41.89, 42.92, 129.6, 17.3, 116.6, 1, 13, 0}, {43.12, 52.29, 112.5, 18.6, 106.2, 1, 3, 0}};
    UbDock d[2];
    int role[UB_TOWERS];
    ub_docks(&ub_std, d); ub_roles(k, 3, d, UB_OPENSAM, role);
    CHECK(role[0] == UB_PARKED && role[1] == (UB_AT_M1L | UB_AT_M2L) && role[2] == (UB_AT_M1L | UB_PARKED));
}
/* One stand, moved by `who` */
static void stand(int i, int who, int show, int *all, int *hidden, int *tried, int *found)
{
    const Outcome *w = &stands[i].out[who - UB_OPENSAM];
    const UbTower *k = stands[i].k;
    UbPlan p;
    UbTimes t;
    int n = stands[i].n, r, again = who == UB_XPLANE && !memcmp(w, w - 1, sizeof *w);      /* the same bridge as with openSAM */
    opt = ub_std; opt.who = who;
    r = ub_choose(k, n, 0, 0, &opt, 1, &work, &p);
    if (show) printf("%-28s %-8s %-42s tower %2d tier %d heading %5.1f length %4.1f floor %.1f parked %5.1f %4.1f in the way: %s - %s\n", stands[i].name, who == UB_OPENSAM ? "openSAM" : "X-Plane", ub_reason(r), p.tower, p.tier, p.h2, p.l2, p.floor_t, p.h0, p.l0, ub_part(p.why_a), ub_part(p.why_b));
    CHECK(r == w->reason && r == p.reason);
    if (r != w->reason) { fprintf(stderr, "    %s: %s\n", stands[i].name, ub_reason(r)); return; }
    if (!again) vehicles(stands[i].name, r == UB_OK ? &p : 0, k, n, all, hidden);
    if (r != UB_OK) { if (r >= UB_NO_DOCK) CHECK(ub_part(p.why_a)[0] != '-'); return; }
    ub_schedule(&p, &ub_std, &t);
    CHECK(p.tower == w->tower && p.tier == w->tier && p.size == w->size && p.after == w->after && p.over == w->over && p.stairs == w->stairs);
    CHECK(NEAR(t.door, w->door, 0.3) && p.style == k[p.tower].style && ub_together(k, n, &opt, &p) == w->both);
    CHECK(p.s_air >= 0.0 && p.s_dock >= 0.0 && p.s_way >= 0.0 && p.s_park >= 0.0 && p.s_taxi >= 0.0);
    walk(stands[i].name, &p, k, n, 0.50, 400);
    parked(&p, k, n);
    pack(&p);
    if (!again) beside(stands[i].name, &p, k, n, tried, found);
}
int main(int argc, char **argv)
{
    int all = 0, hidden = 0, i, who, seen_reason[UB_NO_WAY + 1] = {0}, served[2] = {0}, both[2] = {0}, tried = 0, found = 0, show = argc > 1 && !strcmp(argv[1], "--plan");
    double most = 0.0;
    clock_t c0;
    UbPlan p;
    pose(); frame(); shapes(); folding_wall(); whole(); narrow(); opt = ub_std; places();
    for (i = 0; i < STANDS; ++i) {
        who_moves(stands[i].name, stands[i].k, stands[i].n, stands[i].go);
        for (who = 0; who < 2; ++who) {
            stand(i, UB_OPENSAM + who, show, &all, &hidden, &tried, &found);
            ++seen_reason[stands[i].out[who].reason]; served[who] += stands[i].out[who].reason == UB_OK; both[who] += stands[i].out[who].both;
        }
    }
    for (i = 0; i < 3 * STANDS; ++i) {                                                         /* how long it thinks, whoever moves them */
        opt = ub_std; opt.who = i / STANDS; c0 = clock();
        ub_choose(stands[i % STANDS].k, stands[i % STANDS].n, 0, 0, &opt, 1, &work, &p);
        most = fmax(most, 1000.0 * (double)(clock() - c0) / CLOCKS_PER_SEC);
    }
    between_walls(show); right_hand(); out_of_sight();
    /* the reasons that no real stand of the list has, and walls */
    {
        UbTower one = {24.0, 30.0, 160.0, 15.0, 130.0, 0, 1, 0};
        UbOpt o;
        UbShape wall, a[UB_SHAPES];
        int j, across = 0, round = 0;
        opt = ub_std; opt.who = UB_OPENSAM; o = opt;
        CHECK(ub_choose(&one, 0, 0, 0, &opt, 1, &work, &p) == UB_NO_BRIDGE); ++seen_reason[UB_NO_BRIDGE];
        o.ftmin = o.ftmax = 10.6;
        CHECK(ub_choose(&one, 1, 0, 0, &o, 1, &work, &p) == UB_STEEP); ++seen_reason[UB_STEEP];
        CHECK(ub_choose(&one, 1, 0, 0, &opt, 0, &work, &p) == UB_OK && p.tier == 0);
        ub_box(&wall, 10.0, 12.0, 0.0, 0.0, 4.0, -0.1, 0.1, 0.0, 20.0, UT_WALL);             /* in front of the door: only without regard to the scenery */
        CHECK(ub_choose(&one, 1, &wall, 1, &opt, 0, &work, &p) == UB_NO_DOCK && p.why_k == -2 && p.why_b == UT_WALL);
        CHECK(ub_choose(&one, 1, &wall, 1, &opt, 1, &work, &p) == UB_OK && p.tier == 2);
        for (i = 0; i < 16; ++i) {                                                         /* across the swing: another parked place, or none */
            ub_box(&wall, one.x, one.z, 140.0 + 5.0 * i, 8.0, 30.0, -0.1, 0.1, 0.0, 20.0, UT_WALL);
            if (ub_choose(&one, 1, &wall, 1, &opt, 0, &work, &p) != UB_OK) { ++across; continue; }
            for (++round, j = 0; j <= 200; ++j) {
                UbPose q = ub_way(&p, &ub_std, j / 100.0);
                int wa, wb;
                o.gap = p.tier ? 0.25 : 0.50; o.over = p.tier ? 0.15 : 0.25;
                CHECK(ub_wall_slack(a, ub_up_shapes(&q, a), &wall, 1, &o, 1e9, &wa, &wb) > -0.02);
            }
        }
        CHECK(across > 0 && round > 0);
    }
    for (i = UB_OK; i <= UB_NO_WAY; ++i) { CHECK(seen_reason[i] > 0); CHECK(strlen(ub_reason(i)) > 4); }
    CHECK(!strcmp(ub_reason(99), "?") && !strcmp(ub_part(0), "-") && !strcmp(ub_part(UT_WALL), "wall") && !strcmp(ub_part(UT_ENGINE1), "outer engine") && !strcmp(ub_part(UT_CAB), "cab"));
    CHECK(served[0] >= 30 && served[1] >= 30 && both[0] > 8 && both[1] > 12 && found * 100 >= tried * 90);
    CHECK(all > 25 * STANDS && hidden > 0 && hidden * 100 < all * 6);
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("ok: upper bridge (%d stands: with openSAM %d served, %d of them all at once, with X-Plane alone %d and %d; again from 0.5 m beside it %d of %d; planning %.0f ms at most; %d of %d vehicles beside them seen all the time)\n",
           STANDS, served[0], both[0], served[1], both[1], found, tried, most, all - hidden, all);
    return 0;
}
