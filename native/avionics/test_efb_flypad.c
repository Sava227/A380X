/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_efb_flypad.h without X-Plane: boarding, ground services, saved settings, shared values, base64, the tug. */
#include "a380x_efb_flypad.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); ++failures; } } while (0)
#define NEAR(a, b, e) (fabs((a) - (b)) <= (e))

static void test_cabin(void)
{
    FpCabin c;
    uint64_t random_seat;
    int i, seats = 0, n, cabins[FP_CABINS], classes[4] = {0};
    fp_cabin_init(&c);
    for (i = 0; i < FP_STATIONS; ++i) { seats += fp_station_seats[i]; classes[fp_station_class[i]] += fp_station_seats[i]; }
    CHECK(seats == 484 && classes[0] == 14 && classes[1] == 76 && classes[2] == 56 && classes[3] == 338);
    CHECK(fp_seat_bit(30) == 1ULL << 30 && fp_seat_bit(31) == 1ULL << 32 && fp_bits(fp_station_mask(3)) == 50);
    CHECK(!fp_want_seats(&c, 0, 1ULL << 28) && !fp_want_seats(&c, 14, 1) && !fp_want_seats(&c, 3, 1ULL << 31));
    for (i = 0; i <= FP_BOARD_DOORS; ++i) {   /* every order has every station once */
        unsigned seen = 0;
        for (n = 0; n < FP_STATIONS; ++n) seen |= 1u << fp_board_order[i][n];
        CHECK(seen == (1u << FP_STATIONS) - 1);
    }
    /* no door open: one passenger per step, upper deck first (station 10), and 60 kg of cargo */
    for (i = 0; i < FP_STATIONS; ++i) CHECK(fp_want_seats(&c, i, fp_station_mask(i)));
    CHECK(fp_want_hold(&c, 0, 150.25) && fp_want_hold(&c, 2, 9999.0) && c.hold_want[2] == 2513 && !fp_want_hold(&c, 1, -1) && !fp_want_hold(&c, 3, 1));
    c.boarding = 1;
    CHECK(!fp_cabin_step(&c, 4.9, 5.0, 0) && fp_pax(c.seat) == 0);
    CHECK(fp_cabin_step(&c, 0.2, 5.0, 0) && fp_pax(c.seat) == 1 && fp_bits(c.seat[10]) == 1 && c.hold[0] == 60);
    random_seat = c.seat[10];
    /* M1L and M2L open: one passenger each; the first fills the upper deck, the second the front of the main deck */
    CHECK(fp_cabin_step(&c, 5.0, 5.0, 1u << 0 | 1u << 1) && fp_pax(c.seat) == 3 && fp_bits(c.seat[1]) == 1 && fp_bits(c.seat[10]) == 2);
    CHECK((c.seat[10] & random_seat) == random_seat && c.hold[0] == 120);
    CHECK(fp_cabin_step(&c, 5.0, 5.0, 31) && fp_pax(c.seat) == 8 && c.hold[0] == 150.25 && fp_bits(c.seat[13]) == 2);
    CHECK(fp_cabin_step(&c, 5.0, 5.0, 31) && c.hold[0] == 150.25 && c.hold[1] == 0 && c.hold[2] == 60);
    n = fp_pax(c.seat);                       /* fast: ten times as quick */
    CHECK(fp_cabin_step(&c, 5.0, 0.5, 1) && fp_pax(c.seat) == n + 10);
    /* who leaves goes before who comes, unless more come than go */
    CHECK(fp_want_seats(&c, 13, fp_seat_bit(0)));
    c.seat[13] = fp_seat_bit(3);
    for (i = 0; i < FP_STATIONS; ++i) if (i != 13) c.want[i] = c.seat[i];
    CHECK(fp_cabin_step(&c, 5.0, 5.0, 0) && c.seat[13] == 0 && fp_cabin_step(&c, 5.0, 5.0, 0) && c.seat[13] == fp_seat_bit(0));
    /* everybody in the end; the weight counts every kilogram once */
    for (i = 0; i < FP_STATIONS; ++i) fp_want_seats(&c, i, fp_station_mask(i));
    for (i = 0; i < 2000 && c.boarding; ++i) fp_cabin_step(&c, 5.0, 5.0, 31);
    CHECK(!c.boarding && fp_cabin_done(&c) && i > 80 && i < 200 && NEAR(fp_payload_kg(&c), 484 * 84 + 150.25 + 2513, 1e-6));
    c.boarding = 1;
    CHECK(!fp_cabin_step(&c, 1.0, 5.0, 0) && !c.boarding);   /* nothing to do: it ends by itself */
    for (i = 0; i < FP_STATIONS; ++i) c.want[i] = 0;
    c.boarding = 1;
    CHECK(fp_cabin_step(&c, 0.0, 0.0, 0) && fp_pax(c.seat) == 0 && !c.boarding);   /* instant, also while paused */
    c.want[0] = 1; c.boarding = 1;
    CHECK(!fp_cabin_step(&c, -1.0, 5.0, 0) && !fp_cabin_step(&c, NAN, 5.0, 0) && c.boarding);
    {   /* classes and freight; the bags share the holds */
        const int pax[4] = {14, 70, 56, 300}, freight[3] = {5000, 3000, 400};
        fp_cabin_from_classes(&c, pax, freight);
        fp_cabin_pax(c.seat, cabins);
        for (n = 0, i = 0; i < FP_CABINS; ++i) n += cabins[i];
        CHECK(n == 440 && fp_pax(c.seat) == 440 && cabins[4] == 14 && cabins[0] == 56);
        CHECK(NEAR(c.hold[0] + c.hold[1] + c.hold[2], 8400 + 440 * 20, 1.0) && c.hold[2] == 400 && c.hold[0] <= 28577 && c.hold[1] <= 20310);
    }
}

static void test_services(void)
{
    FpServices s;
    memset(&s, 0, sizeof(s));
    CHECK(fp_service_set(&s, GS_WATER, 1) && fp_service_stage(&s, GS_WATER) == FP_SVC_COMING && !fp_service_set(&s, GS_WATER, 1));
    CHECK(fp_services_step(&s, 25.0) == 0 && fp_services_step(&s, 1.5) == 1u << GS_WATER && fp_service_stage(&s, GS_WATER) == FP_SVC_THERE);
    CHECK(fp_service_set(&s, GS_WATER, 0) && fp_service_stage(&s, GS_WATER) == FP_SVC_LEAVING);
    CHECK(fp_services_step(&s, 28.5) == 0 && fp_service_stage(&s, GS_WATER) == FP_SVC_AWAY);
    /* no clock moves the jet bridges: a380x_jetway.inc looks where they are */
    CHECK(fp_service_set(&s, GS_JETWAY, 1) && fp_services_step(&s, 3600.0) == 0 && s.in[GS_JETWAY] == 0.0 && fp_service_stage(&s, GS_JETWAY) == FP_SVC_COMING);
    fp_service_there(&s, GS_JETWAY); fp_service_set(&s, GS_JETWAY, 0);
    CHECK(fp_services_step(&s, 3600.0) == 0 && s.out[GS_JETWAY] == 0.0 && fp_service_stage(&s, GS_JETWAY) == FP_SVC_LEAVING);
    /* cancelled on its way: it goes back the way it came */
    CHECK(fp_service_set(&s, GS_FUEL, 1) && !fp_services_step(&s, 10.0) && fp_service_set(&s, GS_FUEL, 0) && !fp_services_step(&s, 9.0));
    CHECK(s.in[GS_FUEL] > 0.0 && s.out[GS_FUEL] == 0.0 && fp_service_stage(&s, GS_FUEL) == FP_SVC_LEAVING);
    CHECK(!fp_services_step(&s, 1.5) && fp_service_stage(&s, GS_FUEL) == FP_SVC_AWAY);
    /* called back while it leaves: the departure runs backwards, nothing jumps */
    fp_service_there(&s, GS_CATER);
    CHECK(fp_service_set(&s, GS_CATER, 0) && !fp_services_step(&s, 20.0) && fp_service_set(&s, GS_CATER, 1) && !fp_services_step(&s, 19.0));
    CHECK(fp_service_stage(&s, GS_CATER) == FP_SVC_COMING && fp_services_step(&s, 1.5) == 1u << GS_CATER);
    CHECK(!fp_service_set(&s, GS_SERVICES, 1) && !fp_service_set(&s, -1, 1));
}

static void store(FpStore *s, const char *key, const char *value, int expected)
{
    int got = fp_store_set(s, key, value);
    if (got != expected) { fprintf(stderr, "store %s=%s: %d, expected %d\n", key, value, got, expected); ++failures; }
}
static void test_store(void)
{
    static FpStore s, r;
    char arg[4][40] = {"EFB_LANGUAGE", "=en", "", ""}, key[FP_STORE_KEY], name[40];
    unsigned rev;
    int i, full = 0;
    FILE *f;
    store(&s, "EFB_UI_THEME", "blue", 1);
    rev = s.rev;
    store(&s, "EFB_UI_THEME", "blue", 1);
    CHECK(s.rev == rev && s.count == 1);
    store(&s, "EFB UI", "x", 0); store(&s, "A", "a b", 0); store(&s, "A", "%4", 0); store(&s, "A", "%4g", 0); store(&s, "A", "", 0);
    store(&s, "A", "%", 1); store(&s, "B", "%22NONE%22", 1);
    CHECK(fp_store_action(&s, 2, (const char (*)[40])arg, key) == 1 && !strcmp(key, "EFB_LANGUAGE") && !strcmp(fp_store_get(&s, "EFB_LANGUAGE"), "en"));
    snprintf(arg[1], 40, "en");
    CHECK(fp_store_action(&s, 2, (const char (*)[40])arg, key) == 0);
    /* a long value in parts; a shorter one drops the parts it no longer needs */
    store(&s, "LIST..0", "aaa", 1); store(&s, "LIST..1", "bbb", 1); store(&s, "LIST..2", "ccc", 1); store(&s, "LIST", "~3", 1);
    store(&s, "LIST..0", "ddd", 1); store(&s, "LIST", "~2", 1);
    CHECK(fp_store_get(&s, "LIST..1") && !fp_store_get(&s, "LIST..2") && !strcmp(fp_store_get(&s, "LIST..0"), "ddd"));
    store(&s, "LISTEN..0", "x", 1); store(&s, "LIST", "short", 1);
    CHECK(!fp_store_get(&s, "LIST..0") && !fp_store_get(&s, "LIST..1") && fp_store_get(&s, "LISTEN..0"));
    store(&s, "LIST..0", "eee", 1); store(&s, "LIST", "~1", 1);
    /* written and read again */
    CHECK((f = tmpfile()) != NULL);
    if (f) {
        fp_store_write(&s, f);
        fputs("BAD KEY 1\nX y z\n#comment\nA again\n", f);
        rewind(f);
        fp_store_read(&r, f);
        fclose(f);
        CHECK(r.count == s.count + 2 && !strcmp(fp_store_get(&r, "LIST..0"), "eee") && !strcmp(fp_store_get(&r, "A"), "%") && !r.dirty);   /* + "BAD", "X" */
    }
    for (i = 0; i < 400 && !full; ++i) {
        snprintf(name, sizeof(name), "KEY_%03d", i);
        full = fp_store_set(&s, name, "0123456789012345678901234567890123456789012345678901234567890123456789") < 0;
    }
    CHECK(full && i > 200 && fp_store_bytes(&s) <= FP_STORE_BYTES && s.count <= FP_STORE_MAX);
    store(&s, "EFB_UI_THEME", "dark", 1);   /* changing an old one still works */
}

static void test_small(void)
{
    static FpSharedTable t;
    char out[32], name[16];
    int i;
    CHECK(fp_base64((const unsigned char *)"Man", 3, out) == 4 && !strcmp(out, "TWFu"));
    CHECK(fp_base64((const unsigned char *)"Ma", 2, out) == 4 && !strcmp(out, "TWE=") && fp_base64((const unsigned char *)"M", 1, out) == 4 && !strcmp(out, "TQ=="));
    CHECK(fp_base64((const unsigned char *)"", 0, out) == 0 && fp_base64((const unsigned char *)"\xff\xfe\xfd\xfc", 4, out) == 8 && !strcmp(out, "//79/A=="));
    CHECK(fp_shared_set(&t, "XP_CL_1", 3) && fp_shared_set(&t, "XP_CL_1", 5) && t.count == 1 && t.v[0].value == 5);
    CHECK(!fp_shared_set(&t, "OTHER", 1) && !fp_shared_set(&t, "XP_A B", 1) && !fp_shared_set(&t, "XP_N", NAN));
    CHECK(fp_shared_bits(&t, "XP_CL_1", 8, 1) && t.v[0].value == 12);                                             /* 5 */
    CHECK(fp_shared_bits(&t, "XP_CL_2", 1, 2) && t.count == 2 && t.v[1].value == 1);                              /* new */
    CHECK(!fp_shared_bits(&t, "XP_CL_1", -1, 0) && !fp_shared_bits(&t, "XP_CL_1", 0, 1e10) && t.v[0].value == 12);
    fp_shared_set(&t, "XP_OTHER", 7);
    fp_shared_clear(&t, "XP_CL_");
    CHECK(t.count == 3 && t.v[0].value == 0 && t.v[1].value == 0 && t.v[2].value == 7);
    for (i = 0; i < 40; ++i) { snprintf(name, sizeof(name), "XP_%d", i); fp_shared_set(&t, name, i); }
    CHECK(t.count == FP_SHARED_MAX);
}

static void test_fuel_book(void)
{
    static FpFuelBook b, again;
    float kg[FP_FUEL_TANKS] = {1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 0};
    long tank[FP_FUEL_TANKS] = {0};
    char name[16];
    FILE *f;
    int i;
    CHECK(!fp_fuel_begin(&b, "", 150000, tank) && b.count == 1);        /* the first flight: nothing known */
    CHECK(fp_fuel_keep(&b, "", kg) && !fp_fuel_keep(&b, "", kg));
    kg[0] = 1010; CHECK(!fp_fuel_keep(&b, "", kg));                     /* the APU's sips are not worth a file */
    kg[0] = 1030; CHECK(fp_fuel_keep(&b, "", kg));
    CHECK(fp_fuel_begin(&b, "", 150020.4, tank) && tank[0] == 1030 && tank[7] == 8000 && tank[8] == 0);
    CHECK(!fp_fuel_begin(&b, "", 90000, tank));                         /* X-Plane was told to load another amount */
    CHECK(!fp_fuel_begin(&b, "", 90000, tank));                         /* and that flight left nothing yet */
    memset(kg, 0, sizeof(kg)); kg[0] = 900;
    CHECK(!fp_fuel_keep(&b, "", kg));                                   /* nearly empty: not kept */
    kg[0] = NAN; CHECK(!fp_fuel_keep(&b, "", kg));
    kg[0] = 2000.6f;
    b.row[0].given = 90000;                                             /* what X-Plane loaded for this flight */
    CHECK(fp_fuel_keep(&b, "Emirates A6-EUI", kg) && b.count == 2 && !strcmp(b.row[0].livery, "Emirates A6-EUI"));
    CHECK(b.row[0].given == 90000);                                     /* painted on the ramp: still this flight */
    f = tmpfile();
    CHECK(f != NULL);
    if (!f) return;
    fp_fuel_write(&b, f);
    fputs("12 bad line\n1 2 3 4 5 6 7 8 9 -1 negative\n1 2 3 4 5 6 7 8 9 10\n", f);
    rewind(f);
    fp_fuel_read(&again, f);
    fclose(f);
    CHECK(again.count == 2 && !strcmp(again.row[0].livery, "Emirates A6-EUI") && again.row[0].tank[0] == 2001 && !again.row[1].livery[0] && again.row[1].given == 90000);
    for (i = 0; i < FP_FUEL_ROWS; ++i) { snprintf(name, sizeof(name), "L%d", i); fp_fuel_begin(&b, name, 1, tank); }
    CHECK(b.count == FP_FUEL_ROWS && !strcmp(b.row[0].livery, "L39") && !strcmp(b.row[FP_FUEL_ROWS - 1].livery, "L0"));   /* the oldest went */
    fp_fuel_open(&b, "L0");
    CHECK(b.count == FP_FUEL_ROWS && !strcmp(b.row[0].livery, "L0") && !strcmp(b.row[1].livery, "L39"));
}

static void test_tug(void)
{
    FpPush p = {0, 0};
    double vx, vz, yaw, x = 0, psi = 0, dt = 1.0 / 60, t, minx = 1e9, maxx = -1e9, radius, gear_x;
    int i;
    for (t = 0; t < 60; t += dt) fp_push_step(&p, -1.0, 0.0, 0, dt);
    CHECK(NEAR(p.speed, -4.572, 1e-6) && p.steer_deg == 0);         /* FlyByWire: 15 ft/s */
    fp_push_motion(&p, 0.0, &vx, &vz, &yaw);                          /* nose north, pushed south */
    CHECK(NEAR(vx, 0, 1e-9) && NEAR(vz, 4.572, 1e-6) && yaw == 0);
    fp_push_motion(&p, 90.0, &vx, &vz, &yaw);
    CHECK(NEAR(vx, -4.572, 1e-6) && NEAR(vz, 0, 1e-9));
    for (t = 0; t < 8.0; t += dt) fp_push_step(&p, 0.0, 0.0, 0, dt);
    CHECK(p.speed == 0);
    p.speed = 1.0;
    for (t = 0; t < 0.55; t += dt) fp_push_step(&p, 1.0, 0.0, 1, dt);
    CHECK(p.speed == 0);                                              /* parking brake */
    CHECK(NEAR(fp_push_steer(0.5), atan(1 / 1.35) / FP_RAD, 1e-9) && NEAR(fp_push_steer(-0.5), -fp_push_steer(0.5), 1e-12) && fp_push_steer(1.0) == 70.0);
    /* forward with the nose wheels to the right: the nose goes right; backward: to the left (as FlyByWire's) */
    p.speed = 1; p.steer_deg = 30;
    fp_push_motion(&p, 0.0, &vx, &vz, &yaw);
    CHECK(yaw > 0 && vz < 0 && vx > 0);
    p.speed = -1;
    fp_push_motion(&p, 0.0, &vx, &vz, &yaw);
    CHECK(yaw < 0 && vz > 0);
    /* a full circle: the middle of the main gear runs on the radius of the line the page draws */
    memset(&p, 0, sizeof(p));
    for (i = 0; i < 60 * 400; ++i) {
        fp_push_step(&p, 0.5, 0.4, 0, dt);
        fp_push_motion(&p, psi / FP_RAD, &vx, &vz, &yaw);
        x += vx * dt; psi += yaw * dt;
        if (i < 60 * 60) continue;                                    /* steady */
        gear_x = x - sin(psi) * FP_PUSH_CG_M;
        if (gear_x < minx) minx = gear_x;
        if (gear_x > maxx) maxx = gear_x;
    }
    radius = FP_WHEELBASE_M / tan(90 * 0.4 * FP_RAD) * 1.35;
    CHECK(psi > 2 * 3.14159265 && NEAR((maxx - minx) / 2, radius, 0.5));
}

int main(void)
{
    test_cabin(); test_services(); test_store(); test_small(); test_fuel_book(); test_tug();
    if (failures) { fprintf(stderr, "%d flyPad check(s) failed\n", failures); return 1; }
    puts("flyPad core: boarding by doors, cargo, ground services, saved settings, shared values, base64, kept fuel and the tug passed");
    return 0;
}
