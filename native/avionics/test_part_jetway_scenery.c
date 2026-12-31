/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_jetway_scenery.h: fixed bridges and buildings around a stand, from tiles that are made here in every way the format allows, and from damaged ones. */
#include <sys/stat.h>
#include "a380x_jetway_scenery.h"
#include "test_dsf_make.h"

static int errors, checks;
#define CHECK(expr) do { ++checks; if (!(expr) && ++errors < 40) fprintf(stderr, "line %d: %s\n", __LINE__, #expr); } while (0)
#define LAT 10.3
#define LON 20.7
#define PSI 37.0
static char folder[900];
static unsigned long long seed = 88172645463325252ull;
static unsigned dice(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (unsigned)(seed >> 11); }

/* A place in the aircraft's frame (upper_bridge.h) as latitude and longitude, on the sphere that is near enough over 100 m */
static void place(DsfFac *f, double lat, double lon, double x, double z, int kind)
{
    const double s = sin(PSI * UB_RAD), c = cos(PSI * UB_RAD), n = (z - UB_REF_Z) * c + x * s, e = (z - UB_REF_Z) * s - x * c;
    JetScenery at;
    jet_scenery_at(&at, lat, lon, PSI, NULL, 0);
    f->lat[f->n] = lat + n / at.north; f->lon[f->n] = lon + e / at.east; f->kind[f->n++] = kind;
}
static void path_of(char *path, size_t size, const char *tile) { snprintf(path, size, "%s/%s", folder, tile); }

static void test_facades(void)
{
    static DsfFac fac[9] = {
        {"lib/airport/Terminal_West.fac", 12, 0, {0}, {0}, {0}}, {"lib/airport/fence_2m.fac", 2, 0, {0}, {0}, {0}}, {"lib/airport/Jetway_1_solid.fac", 5, 0, {0}, {0}, {0}},
        {"lib/airport/JETWAY_2_glass_size_F.fac", 9, 0, {0}, {0}, {0}}, {"lib/ground/concrete.pol", 0, 0, {0}, {0}, {0}}, {"lib/airport/ped_bridge.fac", 8, 0, {0}, {0}, {0}},
        {"lib/airport/Hangar.fac", 20, 0, {0}, {0}, {0}}, {"lib/airport/jetway_1_glass.fac", 5, 0, {0}, {0}, {0}}, {"lib/airport/box.fac", 0, 0, {0}, {0}, {0}},
    };
    static DsfFile file;
    static JetScenery s;
    UbTower k[UB_TOWERS], round[UB_TOWERS];
    char path[1100], apt[1100];
    int code, polygon, noise, i, far_wall = 0;
    double most = 0.0;
    /* the terminal, ahead of the aircraft */
    place(fac, LAT, LON, -20.0, 62.0, 0); place(fac, LAT, LON, 40.0, 62.0, 0); place(fac, LAT, LON, 40.0, 74.0, 0); place(fac, LAT, LON, -20.0, 74.0, 0);
    place(fac + 1, LAT, LON, 20.0, 20.0, 0); place(fac + 1, LAT, LON, 30.0, 20.0, 0);
    /* a fixed bridge: a walkway of 6 m, a tunnel of 14 m, a cab */
    place(fac + 2, LAT, LON, 40.0, 40.0, 1); place(fac + 2, LAT, LON, 34.0, 40.0, 2); place(fac + 2, LAT, LON, 24.0, 30.0, 3); place(fac + 2, LAT, LON, 21.0, 30.0, 0);
    place(fac + 3, LAT, LON, 45.0, 20.0, 5); place(fac + 3, LAT, LON, 25.0, 10.0, 3); place(fac + 3, LAT, LON, 22.0, 10.0, 0);
    place(fac + 4, LAT, LON, 10.0, 10.0, 0); place(fac + 4, LAT, LON, 20.0, 10.0, 0); place(fac + 4, LAT, LON, 20.0, 30.0, 0);
    place(fac + 5, LAT, LON, 50.0, 0.0, 0); place(fac + 5, LAT, LON, 50.0, 30.0, 0);
    place(fac + 6, LAT, LON, 2000.0, 900.0, 0); place(fac + 6, LAT, LON, 2100.0, 900.0, 0); place(fac + 6, LAT, LON, 2100.0, 980.0, 0);
    /* only marks a bridge that moves */
    place(fac + 7, LAT, LON, 28.8, 34.9, 2); place(fac + 7, LAT, LON, 14.0, 28.7, 3); place(fac + 7, LAT, LON, 11.0, 28.7, 0);
    place(fac + 8, LAT, LON, 60.0, 30.0, 0); place(fac + 8, LAT, LON, 60.0, 40.0, 0);
    path_of(path, sizeof path, "+10+020"); mkdir(path, 0755);
    path_of(path, sizeof path, "+10+020/+10+020.dsf"); path_of(apt, sizeof apt, "apt.dat");
    for (code = 0; code < 4; ++code) for (polygon = 12; polygon < 16; ++polygon) for (noise = 0; noise < 2; ++noise) {
        dsf_make(&file, fac, 9, code, polygon, noise); dsf_save(path, file.b, file.n);
        memset(k, 0, sizeof k); k[0].x = 28.5; k[0].z = 34.5; k[0].h = 113.0; k[0].len = 16.0; k[0].size = 11;
        jet_scenery_at(&s, LAT, LON, PSI, k, 1);
        CHECK(jet_scenery_read(&s, apt) == 1);
        CHECK(s.n == 3 && s.walls == 3 + 1 + 2 + 2);                /* terminal without its far side, walkway, footbridge and box: a line there and back */
        if (s.n != 3 || s.walls != 8) continue;
        CHECK(k[0].size == 11 && !k[0].fixed);
        CHECK(k[1].fixed == 1 && k[1].style == 0 && hypot(k[1].x - 34.0, k[1].z - 40.0) < 0.1 && fabs(k[1].len - hypot(10.0, 10.0)) < 0.15 && fabs(ub_wrap(k[1].h - 135.0)) < 0.5 && fabs(ub_wrap(k[1].cab - 90.0)) < 2.0);
        CHECK(k[2].fixed == 2 && k[2].style == 3 && hypot(k[2].x - 45.0, k[2].z - 20.0) < 0.1 && fabs(ub_wrap(k[2].h - atan2(20.0, -10.0) / UB_RAD)) < 0.5);
        for (i = 0; i < 3; ++i) CHECK(s.wall[i].y0 == 0.0 && s.wall[i].y1 == 12.0 && s.wall[i].tag == UT_WALL);
        most = fmax(most, hypot(s.wall[0].bx - 10.0, s.wall[0].bz - 62.0));      /* the wall that looks to the aircraft */
        CHECK(fabs(s.wall[0].br - 30.0) < 0.1);
        CHECK(s.wall[3].y0 == 3.4 && s.wall[3].y1 == 7.0 && hypot(s.wall[3].bx - 37.0, s.wall[3].bz - 40.0) < 0.1);
        CHECK(s.wall[4].y0 == 3.0 && s.wall[4].y1 == 8.0);          /* one may walk below it */
        CHECK(s.wall[6].y0 == 0.0 && s.wall[6].y1 == 5.0);          /* without a height */
    }
    CHECK(most < 0.1);
    /* nothing far away, and never more than there is room for */
    jet_scenery_at(&s, LAT + 0.01, LON, PSI, k, 0); CHECK(jet_scenery_read(&s, apt) == 1 && s.n == 0 && s.walls == 0);
    jet_scenery_at(&s, LAT, LON, PSI, k, 0);
    for (i = 0; i < 40; ++i) if (jet_scenery_read(&s, apt) != 1) ++far_wall;
    CHECK(!far_wall && s.walls == JET_WALLS && s.n == UB_TOWERS);
    jet_scenery_at(&s, LAT, LON, PSI, k, UB_TOWERS); CHECK(jet_scenery_read(&s, apt) == 1 && s.n == UB_TOWERS);
    /* a fixed bridge at the stand on our right is only for the vehicles */
    fac[2].n = 0;
    place(fac + 2, LAT, LON, -40.0, 40.0, 1); place(fac + 2, LAT, LON, -34.0, 40.0, 2); place(fac + 2, LAT, LON, -24.0, 30.0, 3); place(fac + 2, LAT, LON, -21.0, 30.0, 0);
    dsf_make(&file, fac, 9, 0, 12, 0); dsf_save(path, file.b, file.n);
    memset(k, 0, sizeof k); k[0].x = 28.5; k[0].z = 34.5; k[0].h = 113.0; memcpy(round, k, sizeof k);
    jet_scenery_at(&s, LAT, LON, PSI, k, 1); CHECK(s.round == NULL && jet_scenery_read(&s, apt) == 1 && s.n == 2 && k[1].fixed == 2 && !s.n_round);
    jet_scenery_at(&s, LAT, LON, PSI, k, 1); s.round = round; s.n_round = s.moving_round = 1;
    CHECK(jet_scenery_read(&s, apt) == 1 && s.n == 2 && s.n_round == 3 && round[1].fixed == 1 && hypot(round[1].x + 34.0, round[1].z - 40.0) < 0.1 && round[2].fixed == 2);
}

/* The tiles: their names all round the earth, both at an edge, each once */
static void test_tiles(void)
{
    static const struct { double lat, lon; const char *tile[2]; } at[] = {
        {-33.946, 151.177, {"-40+150/-34+151", ""}}, {51.4700, -0.4543, {"+50-010/+51-001", ""}}, {1.3565, 103.988, {"+00+100/+01+103", ""}}, {-0.13, -78.36, {"-10-080/-01-079", ""}},
        {49.0002, 2.5700, {"+40+000/+49+002", "+40+000/+48+002"}}, {-17.5, 179.9999, {"-20+170/-18+179", "-20-180/-18-180"}}, {12.0, -0.0001, {"+10-010/+12-001", "+10+000/+12+000"}},
    };
    static DsfFile file;
    static JetScenery s;
    UbTower k[UB_TOWERS];
    char path[1100], apt[1100];
    int i, j;
    path_of(apt, sizeof apt, "apt.dat");
    for (i = 0; i < (int)(sizeof at / sizeof at[0]); ++i) {
        DsfFac f = {"lib/wall.fac", 10, 0, {0}, {0}, {0}};
        int tiles = 0;
        place(&f, at[i].lat, at[i].lon, 20.0, 30.0, 0); place(&f, at[i].lat, at[i].lon, 25.0, 30.0, 0);
        dsf_make(&file, &f, 1, 1, 13, 0);
        for (j = 0; j < 2 && at[i].tile[j][0]; ++j) {
            char dir[20];
            snprintf(dir, sizeof dir, "%.7s", at[i].tile[j]); path_of(path, sizeof path, dir); mkdir(path, 0755);
            snprintf(path, sizeof path, "%s/%s.dsf", folder, at[i].tile[j]); dsf_save(path, file.b, file.n);
            ++tiles;
        }
        jet_scenery_at(&s, at[i].lat, at[i].lon, PSI, k, 0);
        CHECK(jet_scenery_read(&s, apt) == 1 && s.walls == 2 * tiles);
        if (s.walls) CHECK(hypot(s.wall[0].bx - 22.5, s.wall[0].bz - 30.0) < 0.1);
        for (j = 0; j < tiles; ++j) { snprintf(path, sizeof path, "%s/%s.dsf", folder, at[i].tile[j]); remove(path); }
        jet_scenery_at(&s, at[i].lat, at[i].lon, PSI, k, 0); CHECK(jet_scenery_read(&s, apt) == 0 && !s.walls && !s.n);
    }
}

static void test_damage(void)
{
    static DsfFile file, bad;
    static JetScenery s;
    UbTower k[UB_TOWERS];
    char path[1100], apt[1100];
    int i, j, read = 0, refused = 0;
    DsfFac f[3] = {{"lib/a_wall.fac", 10, 0, {0}, {0}, {0}}, {"lib/jetway.fac", 4, 0, {0}, {0}, {0}}, {"lib/b_wall.fac", 7, 0, {0}, {0}, {0}}};
    for (i = 0; i < 3; ++i) for (j = 0; j < 5; ++j) place(f + i, LAT, LON, 20.0 + 9.0 * j, 30.0 + 3.0 * i, j);
    path_of(path, sizeof path, "+10+020/+10+020.dsf"); path_of(apt, sizeof apt, "apt.dat");
    dsf_make(&file, f, 3, 2, 12, 1);
    dsf_save(path, "7z\xBC\xAF\x27\x1C and so on, packed as many bought sceneries are", 50); jet_scenery_at(&s, LAT, LON, PSI, k, 0); CHECK(jet_scenery_read(&s, apt) == -1 && !s.walls);
    dsf_save(path, "", 0); CHECK(jet_scenery_read(&s, apt) == -1);
    for (i = 0; i < 6000; ++i) {
        size_t n = file.n, at;
        bad = file;
        if (i < (int)file.n) n = (size_t)i;                          /* cut off everywhere */
        else switch (i % 4) {
        case 0:
            for (j = 1 + (int)(dice() % 12); j > 0; --j) bad.b[dice() % n] = (unsigned char)dice();
            break;
        case 1:
            for (at = dice() % n, j = (int)(dice() % 60); j > 0 && at < n; --j) bad.b[at++] = (unsigned char)dice();
            break;
        case 2:
            for (j = 1 + (int)(dice() % 3); j > 0; --j) { at = 12 + dice() % (n - 16); memset(bad.b + at, dice() & 1 ? 255 : 0, 4); }
            break;
        default:
            n = 20 + dice() % (n - 20); bad.b[dice() % n] ^= (unsigned char)(1u << dice() % 8);
        }
        dsf_save(path, bad.b, n);
        memset(k, 0, sizeof k); jet_scenery_at(&s, LAT, LON, PSI, k, 0);
        if (jet_scenery_read(&s, apt) == 1) ++read; else ++refused;
        CHECK(s.n <= UB_TOWERS && s.walls <= JET_WALLS);
        for (j = 0; j < s.walls; ++j) CHECK(isfinite(s.wall[j].bx) && isfinite(s.wall[j].br));
        for (j = 0; j < s.n; ++j) CHECK(isfinite(k[j].x) && isfinite(k[j].h) && k[j].len > 8.0 && k[j].fixed == 1);
    }
    CHECK(read > 100 && refused > 1000);
}

int main(int argc, char **argv)
{
    snprintf(folder, sizeof folder, "%s", argc > 1 ? argv[1] : ".");
    test_facades();
    test_tiles();
    test_damage();
    if (errors) { fprintf(stderr, "%d of %d checks failed\n", errors, checks); return 1; }
    printf("%d checks passed\n", checks);
    return 0;
}
