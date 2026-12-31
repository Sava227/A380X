/* SPDX-License-Identifier: GPL-3.0-or-later
 * flyPad services behind FlyByWire's tablet page, XPLM-free (docs/EFB_DEVELOPMENT.md):
 *   - the cabin: FlyByWire's 14 seat stations (one bit per seat) and 3 holds, planned and loaded, boarded the way
 *     FlyByWire's payload system does it (fbw-common payload/mod.rs, fbw-a380x payload/mod.rs): at every step one
 *     passenger per open boarding door and 60 kg of cargo, a step every 5 s (real) or 0.5 s (fast);
 *   - the ground services of the Services page: called, there, released;
 *   - the page's saved settings ("store KEY value", value percent-encoded by the page);
 *   - a small table of values both tablets share ("lv NAME number");
 *   - base64 for text handed to the page in pieces;
 *   - the fuel kept between flights, per livery;
 *   - the pushback tug.
 * Header-only, included by a380x_efb_flypad.inc and test_efb_flypad.c.
 */
#ifndef A380X_EFB_FLYPAD_H
#define A380X_EFB_FLYPAD_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FP_RAD 0.017453292519943295

/* ---- Cabin ---------------------------------------------------------------------------------------- */
#define FP_STATIONS 14
#define FP_HOLDS 3
#define FP_CABINS 7   /* a380x_wb.h: MAIN_FWD, MAIN_MID_1, MAIN_MID_2, MAIN_AFT, UPPER_FWD, UPPER_MID, UPPER_AFT */
static const int fp_station_seats[FP_STATIONS] = {28, 28, 39, 50, 43, 48, 40, 36, 42, 40, 14, 30, 28, 18};   /* = 484 */
static const int fp_station_cabin[FP_STATIONS] = {0, 0, 1, 1, 1, 2, 2, 2, 3, 3, 4, 5, 5, 6};
/* the cabin classes of a380x_efb_core.h (F, J, W, Y) */
static const int fp_station_class[FP_STATIONS] = {2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 0, 1, 1, 1};
static const int fp_hold_max_kg[FP_HOLDS] = {28577, 20310, 2513};
#define FP_PAX_KG 84
#define FP_BAG_KG 20
#define FP_CARGO_STEP_KG 60.0
#define FP_CARGO_SAME_KG 0.005   /* the page sends and shows hundredths of a kilogram */

/* Boarding doors (door_open_ratio index) and the order in which the passengers of each fill the stations; the last
 * one is for everybody when no door is open. */
#define FP_BOARD_DOORS 5
static const int fp_board_door[FP_BOARD_DOORS] = {0, 2, 6, 8, 10};   /* M1L, M2L, M4L, M5L, U1L */
static const unsigned char fp_board_order[FP_BOARD_DOORS + 1][FP_STATIONS] = {
    {10, 13, 12, 11, 1, 0, 9, 8, 7, 6, 5, 4, 3, 2},
    {1, 0, 9, 8, 7, 6, 5, 2, 3, 4, 10, 11, 12, 13},
    {13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0},
    {13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0},
    {10, 13, 12, 11, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0},
    {10, 13, 12, 11, 1, 0, 9, 8, 7, 6, 5, 4, 3, 2}
};

typedef struct {
    uint64_t seat[FP_STATIONS], want[FP_STATIONS];
    double hold[FP_HOLDS], hold_want[FP_HOLDS];   /* kg, baggage included */
    double pax_kg, bag_kg;
    int boarding;
    double wait;
    unsigned random;
} FpCabin;

static void fp_cabin_init(FpCabin *c)
{
    memset(c, 0, sizeof(*c));
    c->pax_kg = FP_PAX_KG;
    c->bag_kg = FP_BAG_KG;
    c->random = 2463534242u;
}
/* FlyByWire's seat flags (fbw-common shared/src/bitFlags.ts) keep 31 seats per 32-bit half of the number:
 * seat 0..30 in bits 0..30, seat 31..61 in bits 32..62. Bit 31 is never used; a station of 50 seats reaches
 * bit 50, still exact in the double the value travels in. */
static uint64_t fp_seat_bit(int seat) { return 1ULL << (seat < 31 ? seat : seat + 1); }
static uint64_t fp_first_seats(int count)
{
    uint64_t mask = 0;
    int seat;
    for (seat = 0; seat < count && seat < 62; ++seat) mask |= fp_seat_bit(seat);
    return mask;
}
static uint64_t fp_station_mask(int station) { return fp_first_seats(fp_station_seats[station]); }
static int fp_bits(uint64_t v) { int n = 0; for (; v; v &= v - 1) ++n; return n; }
static int fp_pax(const uint64_t *seats) { int i, n = 0; for (i = 0; i < FP_STATIONS; ++i) n += fp_bits(seats[i]); return n; }
static int fp_want_seats(FpCabin *c, int station, uint64_t seats)
{
    if (station < 0 || station >= FP_STATIONS || (seats & ~fp_station_mask(station))) return 0;
    c->want[station] = seats;
    return 1;
}
static int fp_want_hold(FpCabin *c, int hold, double kg)
{
    if (hold < 0 || hold >= FP_HOLDS || !(kg >= 0.0)) return 0;
    c->hold_want[hold] = kg > fp_hold_max_kg[hold] ? fp_hold_max_kg[hold] : kg;
    return 1;
}
static int fp_hold_done(const FpCabin *c, int i) { return fabs(c->hold[i] - c->hold_want[i]) < FP_CARGO_SAME_KG; }
static int fp_seats_done(const FpCabin *c) { return !memcmp(c->seat, c->want, sizeof(c->seat)); }
static int fp_cabin_done(const FpCabin *c)
{
    return fp_seats_done(c) && fp_hold_done(c, 0) && fp_hold_done(c, 1) && fp_hold_done(c, 2);
}
/* Payload as X-Plane counts it: passengers in their seats, everything else in the holds. */
static double fp_load_kg(const FpCabin *c, const uint64_t *seats, const double *hold)
{
    return fp_pax(seats) * c->pax_kg + hold[0] + hold[1] + hold[2];
}
static double fp_payload_kg(const FpCabin *c) { return fp_load_kg(c, c->seat, c->hold); }
static void fp_cabin_finish(FpCabin *c)
{
    memcpy(c->seat, c->want, sizeof(c->seat));
    memcpy(c->hold, c->hold_want, sizeof(c->hold));
    c->boarding = 0;
    c->wait = 0.0;
}
/* One passenger of one station sits down or leaves, at a random seat. Who leaves goes first, unless more come. */
static void fp_move_pax(FpCabin *c, int station)
{
    uint64_t enter = c->want[station] & ~c->seat[station], leave = c->seat[station] & ~c->want[station];
    uint64_t from = fp_bits(c->want[station]) > fp_bits(c->seat[station]) ? enter : leave ? leave : enter;
    int skip, n = fp_bits(from);
    if (!n) return;
    c->random ^= c->random << 13; c->random ^= c->random >> 17; c->random ^= c->random << 5;
    for (skip = (int)(c->random % (unsigned)n); skip > 0; --skip) from &= from - 1;
    c->seat[station] ^= from & (~from + 1);
}
static void fp_board_one(FpCabin *c, const unsigned char *order)
{
    int i;
    for (i = 0; i < FP_STATIONS; ++i)
        if (c->seat[order[i]] != c->want[order[i]]) { fp_move_pax(c, order[i]); return; }
}
static void fp_move_cargo(FpCabin *c)
{
    int i;
    for (i = 0; i < FP_HOLDS; ++i) {
        double d = c->hold_want[i] - c->hold[i];
        if (fp_hold_done(c, i)) continue;
        c->hold[i] = fabs(d) <= FP_CARGO_STEP_KG ? c->hold_want[i] : c->hold[i] + (d > 0 ? FP_CARGO_STEP_KG : -FP_CARGO_STEP_KG);
        return;
    }
}
/* step_s: 0 instant, 0.5 fast, 5 real; doors: bit n = boarding door n is open, and who has to wait. 1 = the load changed. */
#define FP_NO_PAX (1u << 8)
#define FP_NO_CARGO (1u << 9)
static int fp_cabin_step(FpCabin *c, double dt, double step_s, unsigned doors)
{
    const int pax = !(doors & FP_NO_PAX), cargo = !(doors & FP_NO_CARGO);
    int guard, i, changed = 0;
    if (!c->boarding) return 0;
    if (fp_cabin_done(c)) { c->boarding = 0; c->wait = 0.0; return 0; }
    if (step_s <= 0.0) {
        if (pax && cargo) { fp_cabin_finish(c); return 1; }
        if (pax) { changed = !fp_seats_done(c); memcpy(c->seat, c->want, sizeof(c->seat)); }
        if (cargo) { changed = memcmp(c->hold, c->hold_want, sizeof(c->hold)) != 0; memcpy(c->hold, c->hold_want, sizeof(c->hold)); }
        return changed;
    }
    if (!(dt > 0.0)) return 0;
    c->wait += dt;
    for (guard = 0; c->wait >= step_s && guard < 64; ++guard) {
        c->wait -= step_s;
        if (pax && !fp_seats_done(c)) {
            if (!(doors & ((1u << FP_BOARD_DOORS) - 1u))) fp_board_one(c, fp_board_order[FP_BOARD_DOORS]);
            else for (i = 0; i < FP_BOARD_DOORS; ++i) if (doors & 1u << i) fp_board_one(c, fp_board_order[i]);
        }
        if (cargo) fp_move_cargo(c);
        changed = 1;
    }
    if (c->wait > step_s) c->wait = 0.0;
    if (fp_cabin_done(c)) fp_cabin_finish(c);
    return changed;
}
/* Passengers per class and freight (bags added here) -> stations and holds, loaded at once: SimBrief's "load payload",
 * the native flyPad, and a payload set outside the flyPad. */
static void fp_cabin_from_classes(FpCabin *c, const int pax[4], const int freight_kg[FP_HOLDS])
{
    int left[4], i, total = 0;
    double room[2], bags, b;
    for (i = 0; i < 4; ++i) left[i] = pax[i] > 0 ? pax[i] : 0;
    for (i = 0; i < FP_STATIONS; ++i) {
        int k = fp_station_class[i], seats = fp_station_seats[i], class_seats = 0, j, take;
        for (j = i; j < FP_STATIONS; ++j) if (fp_station_class[j] == k) class_seats += fp_station_seats[j];
        take = class_seats > 0 ? (int)ceil((double)left[k] * seats / class_seats) : 0;   /* spread over the class */
        if (take > seats) take = seats;
        if (take > left[k]) take = left[k];
        left[k] -= take;
        total += take;
        c->want[i] = fp_first_seats(take);
    }
    for (i = 0; i < FP_HOLDS; ++i) fp_want_hold(c, i, freight_kg[i] > 0 ? freight_kg[i] : 0);
    bags = total * c->bag_kg;
    for (i = 0; i < 2; ++i) room[i] = fp_hold_max_kg[i] - c->hold_want[i];
    b = room[0] + room[1] > 0 ? floor(bags * room[0] / (room[0] + room[1])) : 0;
    if (b > room[0]) b = room[0];
    c->hold_want[0] += b;
    fp_want_hold(c, 1, c->hold_want[1] + bags - b);
    fp_cabin_finish(c);
}
static void fp_cabin_pax(const uint64_t *seats, int out[FP_CABINS])
{
    int i;
    memset(out, 0, sizeof(int) * FP_CABINS);
    for (i = 0; i < FP_STATIONS; ++i) out[fp_station_cabin[i]] += fp_bits(seats[i]);
}

/* ---- Ground services --------------------------------------------------------------------------------- */
/* What FlyByWire's Services page calls, ground power, air, water and the tug. The vehicles are our own: this says how far
 * each service has come (in) or gone (out), A380XGround (native/ground) draws them there. */
#include "../ground/a380x_ground_model.h"
enum { FP_SVC_AWAY, FP_SVC_COMING, FP_SVC_THERE, FP_SVC_LEAVING };
typedef struct { int on[GS_SERVICES]; double in[GS_SERVICES], out[GS_SERVICES]; } FpServices;

static int fp_service_stage(const FpServices *s, int i)
{
    if (s->on[i]) return s->in[i] >= 1.0 && s->out[i] <= 0.0 ? FP_SVC_THERE : FP_SVC_COMING;
    return s->in[i] > 0.0 ? FP_SVC_LEAVING : FP_SVC_AWAY;
}
/* on = call, off = send away. 1 = accepted. On its way a service turns round where it is. */
static int fp_service_set(FpServices *s, int i, int on)
{
    if (i < 0 || i >= GS_SERVICES || s->on[i] == (on != 0)) return 0;
    s->on[i] = on != 0;
    return 1;
}
static void fp_service_there(FpServices *s, int i) { s->on[i] = 1; s->in[i] = 1.0; s->out[i] = 0.0; }
/* The services that arrived in this step, one bit each. */
static unsigned fp_services_step(FpServices *s, double dt)
{
    unsigned arrived = 0;
    int i;
    for (i = 0; i < GS_SERVICES; ++i) {
        const GsService *g = &gs_services[i];
        if (i == GS_JETWAY || (s->on[i] && s->in[i] >= 1.0 && s->out[i] <= 0.0)) continue;      /* the jet bridges take the time they need: a380x_jetway.inc */
        if (s->on[i]) {
            if (s->out[i] > 0.0) s->out[i] = fmax(0.0, s->out[i] - dt / g->out_s);
            else s->in[i] = fmin(1.0, s->in[i] + dt / g->in_s);
            if (s->in[i] >= 1.0 && s->out[i] <= 0.0) arrived |= 1u << i;
        } else if (s->in[i] < 1.0) s->in[i] = fmax(0.0, s->in[i] - dt / g->in_s);
        else if ((s->out[i] += dt / g->out_s) >= 1.0) s->in[i] = s->out[i] = 0.0;
    }
    return arrived;
}

/* ---- Saved settings --------------------------------------------------------------------------------- */
/* Long values arrive in parts: KEY..0, KEY..1, ... and last KEY = "~<number of parts>" (xp-kit-flypad/src/store.ts). */
#define FP_STORE_MAX 320
#define FP_STORE_BYTES 24000   /* keys and values together: they travel in one tablet frame */
#define FP_STORE_KEY 72
#define FP_STORE_VALUE 81
typedef struct { char key[FP_STORE_KEY], value[FP_STORE_VALUE]; } FpEntry;
typedef struct { FpEntry e[FP_STORE_MAX]; int count; unsigned rev; int dirty; } FpStore;

static int fp_store_key_ok(const char *s)
{
    size_t n = strlen(s), i;
    if (!n || n >= FP_STORE_KEY) return 0;
    for (i = 0; i < n; ++i)
        if (!((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || strchr("_.-", s[i]))) return 0;
    return 1;
}
/* what encodeURIComponent leaves, and %XX; "%" alone is the empty text */
static int fp_store_value_ok(const char *s)
{
    size_t n = strlen(s), i;
    if (!n || n >= FP_STORE_VALUE) return 0;
    if (!strcmp(s, "%")) return 1;
    for (i = 0; i < n; ++i) {
        if (s[i] == '%') {
            int k;
            for (k = 1; k <= 2; ++k) if (!((s[i + k] >= '0' && s[i + k] <= '9') || (s[i + k] >= 'A' && s[i + k] <= 'F'))) return 0;
            i += 2;
        } else if (!((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || strchr("_.-~", s[i]))) return 0;
    }
    return 1;
}
static int fp_store_find(const FpStore *s, const char *key)
{
    int i;
    for (i = 0; i < s->count; ++i) if (!strcmp(s->e[i].key, key)) return i;
    return -1;
}
static const char *fp_store_get(const FpStore *s, const char *key)
{
    int i = fp_store_find(s, key);
    return i >= 0 ? s->e[i].value : NULL;
}
static size_t fp_store_bytes(const FpStore *s)
{
    size_t n = 0;
    int i;
    for (i = 0; i < s->count; ++i) n += strlen(s->e[i].key) + strlen(s->e[i].value) + 6;
    return n;
}
static void fp_store_drop(FpStore *s, int i)
{
    s->e[i] = s->e[--s->count];
    ++s->rev;
    s->dirty = 1;
}
/* Parts a shorter value no longer uses */
static void fp_store_trim(FpStore *s, const char *key, const char *value)
{
    size_t n = strlen(key);
    int i, parts = value[0] == '~' ? atoi(value + 1) : 0;
    for (i = s->count - 1; i >= 0; --i) {
        const char *k = s->e[i].key;
        if (!strncmp(k, key, n) && !strncmp(k + n, "..", 2) && k[n + 2] >= '0' && k[n + 2] <= '9' && atoi(k + n + 2) >= parts) fp_store_drop(s, i);
    }
}
/* 1 = saved (or already so), 0 = not a setting, -1 = no room */
static int fp_store_set(FpStore *s, const char *key, const char *value)
{
    int i;
    if (!fp_store_key_ok(key) || !fp_store_value_ok(value)) return 0;
    i = fp_store_find(s, key);
    if (i < 0 || strcmp(s->e[i].value, value)) {
        size_t size = fp_store_bytes(s) + strlen(key) + strlen(value) + 6;
        if (i >= 0) size -= strlen(key) + strlen(s->e[i].value) + 6;
        if (size > FP_STORE_BYTES || (i < 0 && s->count >= FP_STORE_MAX)) return -1;
        if (i < 0) snprintf(s->e[i = s->count++].key, FP_STORE_KEY, "%s", key);
        snprintf(s->e[i].value, FP_STORE_VALUE, "%s", value);
        ++s->rev;
        s->dirty = 1;
    }
    if (!strstr(key, "..")) fp_store_trim(s, key, value);
    return 1;
}
/* The action "store <text in up to 4 pieces>": KEY=value. The key goes to `key` (FP_STORE_KEY). */
static int fp_store_action(FpStore *s, int argc, const char (*arg)[40], char *key)
{
    char text[FP_STORE_KEY + FP_STORE_VALUE + 2] = "", *cut;
    int i;
    for (i = 0; i < argc; ++i) {
        size_t used = strlen(text);
        if (used + strlen(arg[i]) + 1 > sizeof(text)) return 0;
        snprintf(text + used, sizeof(text) - used, "%s", arg[i]);
    }
    if (!(cut = strchr(text, '=')) || cut - text >= FP_STORE_KEY) return 0;
    *cut = 0;
    snprintf(key, FP_STORE_KEY, "%s", text);
    return fp_store_set(s, text, cut + 1);
}
static void fp_store_read(FpStore *s, FILE *f)
{
    char line[200], key[FP_STORE_KEY], value[FP_STORE_VALUE];
    while (fgets(line, sizeof(line), f))
        if (line[0] != '#' && sscanf(line, "%71s %80s", key, value) == 2 && fp_store_key_ok(key) && fp_store_value_ok(value) &&
            s->count < FP_STORE_MAX && fp_store_find(s, key) < 0) {   /* as written: the parts of a value may follow it */
            snprintf(s->e[s->count].key, FP_STORE_KEY, "%s", key);
            snprintf(s->e[s->count++].value, FP_STORE_VALUE, "%s", value);
            if (fp_store_bytes(s) > FP_STORE_BYTES) { --s->count; break; }
        }
    s->dirty = 0;
}
static void fp_store_write(const FpStore *s, FILE *f)
{
    int i;
    fputs("# A380X-XP12 flyPad settings\n", f);
    for (i = 0; i < s->count; ++i) fprintf(f, "%s %s\n", s->e[i].key, s->e[i].value);
}

/* ---- Values shared by both tablets -------------------------------------------------------------------- */
#define FP_SHARED_MAX 24
typedef struct { char name[40]; double value; } FpShared;
typedef struct { FpShared v[FP_SHARED_MAX]; int count; } FpSharedTable;
static int fp_shared_set(FpSharedTable *t, const char *name, double value)
{
    int i;
    if (!fp_store_key_ok(name) || strncmp(name, "XP_", 3) || strlen(name) >= sizeof(t->v[0].name) || !isfinite(value)) return 0;
    for (i = 0; i < t->count; ++i) if (!strcmp(t->v[i].name, name)) { t->v[i].value = value; return 1; }
    if (t->count >= FP_SHARED_MAX) return 0;
    snprintf(t->v[t->count].name, sizeof(t->v[0].name), "%s", name);
    t->v[t->count++].value = value;
    return 1;
}
/* Only some bits of a whole number: the two tablets may change different ones at the same moment */
static int fp_shared_bits(FpSharedTable *t, const char *name, double on, double off)
{
    int64_t value = 0;
    int i;
    if (!(on >= 0 && on <= 0x7fffffff && off >= 0 && off <= 0x7fffffff)) return 0;
    for (i = 0; i < t->count; ++i) if (!strcmp(t->v[i].name, name)) value = (int64_t)t->v[i].value;
    return fp_shared_set(t, name, (double)((value & ~(int64_t)off) | (int64_t)on));
}
/* 0 again for every name that begins like this */
static void fp_shared_clear(FpSharedTable *t, const char *begin)
{
    int i;
    for (i = 0; i < t->count; ++i) if (!strncmp(t->v[i].name, begin, strlen(begin))) t->v[i].value = 0;
}

/* ---- Base64 ------------------------------------------------------------------------------------------- */
static size_t fp_base64(const unsigned char *in, size_t n, char *out)
{
    static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t i, o = 0;
    for (i = 0; i < n; i += 3) {
        unsigned v = (unsigned)in[i] << 16 | (i + 1 < n ? (unsigned)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = a[v >> 18 & 63];
        out[o++] = a[v >> 12 & 63];
        out[o++] = i + 1 < n ? a[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? a[v & 63] : '=';
    }
    out[o] = 0;
    return o;
}

/* ---- Fuel kept between flights --------------------------------------------------------------------------- */
/* FlyByWire saves the fuel on board of every registration and loads the aircraft with it the next time. Here per
 * livery: X-Plane's nine tanks at the last stop on the ground, and the fuel X-Plane itself had loaded when that flight
 * began. X-Plane loads the same amount again until the pilot changes it in its own window: then the pilot's counts. */
#define FP_FUEL_TANKS 9
#define FP_FUEL_ROWS 40
#define FP_FUEL_SAME_KG 50
#define FP_FUEL_LEAST_KG 1000            /* less is not worth keeping: the APU could not even start */
typedef struct { char livery[80]; long given, tank[FP_FUEL_TANKS]; } FpFuelRow;   /* kg; tank all 0: not known */
typedef struct { int count; FpFuelRow row[FP_FUEL_ROWS]; } FpFuelBook;            /* the one used last comes first */
static long fp_fuel_sum(const long *tank) { long sum = 0; int i; for (i = 0; i < FP_FUEL_TANKS; ++i) sum += tank[i]; return sum; }
/* The row of this livery, brought to the front; a new one takes the place of the oldest when the book is full. */
static FpFuelRow *fp_fuel_open(FpFuelBook *b, const char *livery)
{
    FpFuelRow row;
    int i;
    for (i = 0; i < b->count && strcmp(b->row[i].livery, livery); ++i) ;
    if (i < b->count) row = b->row[i];
    else {
        memset(&row, 0, sizeof(row));
        snprintf(row.livery, sizeof(row.livery), "%s", livery);
        if (b->count < FP_FUEL_ROWS) ++b->count; else --i;
    }
    memmove(b->row + 1, b->row, (size_t)i * sizeof(row));
    b->row[0] = row;
    return b->row;
}
/* A flight begins with `given` kg from X-Plane. 1: `tank` is what the last flight of this livery left. */
static int fp_fuel_begin(FpFuelBook *b, const char *livery, double given, long tank[FP_FUEL_TANKS])
{
    FpFuelRow *r = fp_fuel_open(b, livery);
    int kept = labs(r->given - lround(given)) <= FP_FUEL_SAME_KG && fp_fuel_sum(r->tank) >= FP_FUEL_LEAST_KG;
    r->given = lround(given);
    if (kept) memcpy(tank, r->tank, sizeof(r->tank)); else memset(r->tank, 0, sizeof(r->tank));
    return kept;
}
/* The fuel on board at a stop; 1 when the book changed. */
static int fp_fuel_keep(FpFuelBook *b, const char *livery, const float kg[FP_FUEL_TANKS])
{
    const long given = b->count ? b->row[0].given : 0;   /* this flight's, also when the pilot has changed the livery since */
    FpFuelRow *r;
    long tank[FP_FUEL_TANKS];
    int i, changed = 0;
    for (i = 0; i < FP_FUEL_TANKS; ++i) {
        if (!isfinite(kg[i]) || kg[i] > 1e6f) return 0;
        tank[i] = kg[i] > 0.0f ? lroundf(kg[i]) : 0;
    }
    if (fp_fuel_sum(tank) < FP_FUEL_LEAST_KG) return 0;
    r = fp_fuel_open(b, livery);
    for (i = 0; i < FP_FUEL_TANKS; ++i) changed |= labs(r->tank[i] - tank[i]) >= 20;
    if (changed) { memcpy(r->tank, tank, sizeof(tank)); r->given = given; }
    return changed;
}
/* One line per livery: the fuel X-Plane had loaded, the nine tanks, the name (empty: the aircraft's own paint). */
static void fp_fuel_read(FpFuelBook *b, FILE *f)
{
    char line[320];
    memset(b, 0, sizeof(*b));
    while (b->count < FP_FUEL_ROWS && fgets(line, sizeof(line), f)) {
        FpFuelRow *r = &b->row[b->count];
        char *at = line, *end;
        long v[1 + FP_FUEL_TANKS];
        int i;
        line[strcspn(line, "\r\n")] = 0;
        for (i = 0; i < 1 + FP_FUEL_TANKS; ++i, at = end) {
            v[i] = strtol(at, &end, 10);
            if (end == at || v[i] < 0 || v[i] > 1000000) break;
        }
        if (i < 1 + FP_FUEL_TANKS || *at != ' ' || strlen(at + 1) >= sizeof(r->livery)) continue;
        snprintf(r->livery, sizeof(r->livery), "%s", at + 1);
        r->given = v[0];
        memcpy(r->tank, v + 1, sizeof(r->tank));
        ++b->count;
    }
}
static void fp_fuel_write(const FpFuelBook *b, FILE *f)
{
    int i, k;
    fputs("# A380X-XP12: fuel on board at the last stop, kg. X-Plane's load before that flight, nine tanks, livery\n", f);
    for (i = 0; i < b->count; ++i) {
        fprintf(f, "%ld", b->row[i].given);
        for (k = 0; k < FP_FUEL_TANKS; ++k) fprintf(f, " %ld", b->row[i].tank[k]);
        fprintf(f, " %s\n", b->row[i].livery);
    }
}

/* ---- Pushback ------------------------------------------------------------------------------------------- */
/* FlyByWire's tug (fbw-a380x Pushback_A380X.h): the page's speed factor -1 (back) .. 1 (forward) stands for 15 ft/s.
 * The tug pulls the nose gear; its direction turns the nose wheels, and the aircraft follows them around the main
 * gear, along the line the page draws (PushbackMap.tsx: radius = wheelbase / tan(90 deg * |factor|) * 1.35). */
#define FP_PUSH_MAX_MPS 4.572
#define FP_PUSH_ACCEL 0.35              /* m/s2, a heavy aircraft on a tow bar */
#define FP_PUSH_SLOW 0.8
#define FP_PUSH_BRAKE 2.0               /* parking brake */
#define FP_WHEELBASE_M 31.9
#define FP_PUSH_CG_M 4.9                /* the centre of gravity ahead of the middle of the main gear (this aircraft file) */
#define FP_PUSH_MAX_STEER_DEG 70.0
#define FP_PUSH_STEER_DPS 12.0
typedef struct { double speed, steer_deg; } FpPush;   /* of the nose wheels: m/s, + forward; degrees, + right */
static double fp_push_steer(double direction)
{
    double a = fmin(1.0, fabs(direction)), deg = a > 0.999 ? 90.0 : atan(tan(a * 90.0 * FP_RAD) / 1.35) / FP_RAD;
    return (direction < 0 ? -1.0 : 1.0) * fmin(deg, FP_PUSH_MAX_STEER_DEG);
}
static void fp_push_step(FpPush *p, double speed_factor, double direction_factor, int brake, double dt)
{
    double target = brake ? 0.0 : fmax(-1.0, fmin(1.0, speed_factor)) * FP_PUSH_MAX_MPS, rate, step;
    if (!(dt > 0.0)) return;
    rate = brake ? FP_PUSH_BRAKE : fabs(target) > fabs(p->speed) && target * p->speed >= 0.0 ? FP_PUSH_ACCEL : FP_PUSH_SLOW;
    p->speed += fmax(-rate * dt, fmin(rate * dt, target - p->speed));
    step = FP_PUSH_STEER_DPS * dt;
    p->steer_deg += fmax(-step, fmin(step, fp_push_steer(direction_factor) - p->steer_deg));
}
/* The motion of the centre of gravity, whose velocity X-Plane keeps: local axes (x east, z south) and yaw in rad/s
 * (+ nose right). */
static void fp_push_motion(const FpPush *p, double heading_deg, double *vx, double *vz, double *yaw)
{
    double h = heading_deg * FP_RAD, d = p->steer_deg * FP_RAD, along = p->speed * cos(d), across;
    *yaw = p->speed * sin(d) / FP_WHEELBASE_M;
    across = *yaw * FP_PUSH_CG_M;
    *vx = along * sin(h) + across * cos(h);
    *vz = -along * cos(h) + across * sin(h);
}
#endif
