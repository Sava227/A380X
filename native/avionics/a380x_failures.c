/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdint.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#include "a380x_failures.h"
#include "a380x_failures_table.h"

enum { FLR_MAX = 256, FLR_SCAN_HZ = 5, FLR_ZONES = 8 };
_Static_assert(sizeof a380x_failure_defs / sizeof a380x_failure_defs[0] <= FLR_MAX, "raise FLR_MAX");
static struct {
    XPLMDataRef ref[FLR_MAX];
    unsigned char array[FLR_MAX], flag[FLR_MAX], mode[FLR_MAX], crossed[FLR_MAX];
    signed char state[FLR_MAX];
    float value[FLR_MAX];
    int bound;
    unsigned revision;
    uint32_t seed;
    float random_h, scan, agent[FLR_ZONES];
    int spent[FLR_ZONES];   /* bottles that were discharged before this fire: their pushbuttons stay pressed */
    void (*hook)(int id);
} flr = {.seed = 0x2545F491u};

static int flr_ok(int i) { return i >= 0 && i < A380X_FAILURE_COUNT; }
static void flr_bind(void)   /* our own datarefs exist once every module has started: first use, not XPluginStart */
{
    int i;
    for (i = 0; i < A380X_FAILURE_COUNT; ++i) {
        if (flr.ref[i] || !a380x_failure_defs[i].ref) continue;
        flr.ref[i] = XPLMFindDataRef(a380x_failure_defs[i].ref);
        flr.array[i] = flr.ref[i] && a380x_failure_defs[i].index >= 0 && (XPLMGetDataRefTypes(flr.ref[i]) & xplmType_IntArray);
    }
    flr.bound = 1;
}
static int flr_raw(int i)
{
    int v = 0;
    if (!a380x_failure_defs[i].ref) return flr.flag[i];
    if (flr.array[i]) XPLMGetDatavi(flr.ref[i], &v, a380x_failure_defs[i].index, 1); else v = XPLMGetDatai(flr.ref[i]);
    return v;
}
static void flr_write(int i, int v)
{
    if (!a380x_failure_defs[i].ref) flr.flag[i] = (unsigned char)(v != 0);
    else if (flr.array[i]) XPLMSetDatavi(flr.ref[i], &v, a380x_failure_defs[i].index, 1);
    else XPLMSetDatai(flr.ref[i], v);
}
static signed char flr_read(int i)
{
    int v, on = a380x_failure_defs[i].on;
    if (a380x_failure_defs[i].ref && !flr.ref[i]) return A380X_FAIL_UNAVAILABLE;
    v = flr_raw(i);
    if (on == 6 ? v >= 6 : v != 0) return A380X_FAIL_ACTIVE;
    return on == 6 && v > 0 ? A380X_FAIL_ARMED : flr.mode[i] ? A380X_FAIL_ARMED : A380X_FAIL_NONE;   /* 1..5: X-Plane may fail it later */
}
static void flr_scan(void)
{
    int i;
    if (!flr.bound) flr_bind();
    for (i = 0; i < A380X_FAILURE_COUNT; ++i) {
        signed char s = flr_read(i);
        if (s != flr.state[i]) { flr.state[i] = s; ++flr.revision; }
    }
}

int a380x_failure_count(void) { return A380X_FAILURE_COUNT; }
int a380x_failure_find(int id) { int i; for (i = 0; i < A380X_FAILURE_COUNT; ++i) if (a380x_failure_defs[i].id == id) return i; return -1; }
int a380x_failure_id(int i) { return flr_ok(i) ? a380x_failure_defs[i].id : 0; }
const char *a380x_failure_name(int i) { return flr_ok(i) ? a380x_failure_defs[i].name : ""; }
int a380x_failure_state(int i) { if (!flr.bound) flr_scan(); return flr_ok(i) ? flr.state[i] : A380X_FAIL_UNAVAILABLE; }
int a380x_failed(int id) { return a380x_failure_state(a380x_failure_find(id)) == A380X_FAIL_ACTIVE; }
unsigned a380x_failures_revision(void) { return flr.revision; }
void a380x_failures_on_repair(void (*hook)(int id)) { flr.hook = hook; }
int a380x_failure_set(int i, int fail)
{
    if (a380x_failure_state(i) == A380X_FAIL_UNAVAILABLE) return 0;
    flr.mode[i] = A380X_ARM_OFF;
    flr_write(i, fail ? a380x_failure_defs[i].on : 0);
    if (!fail && flr.hook) flr.hook(a380x_failure_defs[i].id);
    flr_scan();
    return 1;
}
int a380x_failure_arm(int i, int mode, float value)
{
    if (a380x_failure_state(i) == A380X_FAIL_UNAVAILABLE || mode < 0 || mode >= A380X_ARM_MODES || !(value >= 0.0f)) return 0;
    if (flr.state[i] == A380X_FAIL_ACTIVE) return 0;
    flr.mode[i] = (unsigned char)mode; flr.value[i] = value; flr.crossed[i] = 0;
    flr_scan();
    return 1;
}
int a380x_failure_armed(int i, float *value) { if (!flr_ok(i)) return 0; if (value) *value = flr.value[i]; return flr.mode[i]; }
int a380x_failures_active(int *ids, int max)
{
    int i, n = 0;
    for (i = 0; i < A380X_FAILURE_COUNT && n < max; ++i) if (flr.state[i] == A380X_FAIL_ACTIVE) ids[n++] = a380x_failure_defs[i].id;
    return n;
}
int a380x_failures_fbw(unsigned short *ids, int max)
{
    int i, k, m, n = 0;
    for (i = 0; i < A380X_FAILURE_COUNT; ++i) {
        if (flr.state[i] != A380X_FAIL_ACTIVE) continue;
        for (k = 0; k < 4 && a380x_failure_defs[i].fbw[k]; ++k) {
            for (m = 0; m < n && ids[m] != a380x_failure_defs[i].fbw[k]; ++m) {}
            if (m == n && n < max) ids[n++] = a380x_failure_defs[i].fbw[k];
        }
    }
    return n;
}
int a380x_failures_chapter(int ata)
{
    int i;
    for (i = 0; i < A380X_FAILURE_COUNT; ++i) if (flr.state[i] == A380X_FAIL_ACTIVE && a380x_failure_defs[i].id / 1000 == ata) return 1;
    return 0;
}
void a380x_failures_set_random(float h) { flr.random_h = h > 0.0f ? h : 0.0f; }
float a380x_failures_random(void) { return flr.random_h; }
void a380x_failures_seed(unsigned s) { flr.seed = s ? s : 1u; }   /* a xorshift never leaves 0 */
static uint32_t flr_rand(void) { uint32_t x = flr.seed; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return flr.seed = x; }
void a380x_failures_repair_all(void)
{
    int i;
    XPLMCommandRef fix = XPLMFindCommand("sim/operation/fix_all_systems");
    if (fix) XPLMCommandOnce(fix);   /* also what X-Plane failed and this table does not know */
    if (!flr.bound) flr_bind();
    for (i = 0; i < A380X_FAILURE_COUNT; ++i) {
        flr.mode[i] = A380X_ARM_OFF;
        if (a380x_failure_defs[i].ref && !flr.ref[i]) continue;
        if (flr_raw(i)) flr_write(i, 0);
        if (flr.hook) flr.hook(a380x_failure_defs[i].id);
    }
    if (flr.hook) flr.hook(0);
    flr_scan();
}
void a380x_failures_plane_loaded(void)   /* a new aircraft or a new flight is a healthy one; X-Plane resets its own failures */
{
    int i;
    flr_bind();
    for (i = 0; i < A380X_FAILURE_COUNT; ++i) {
        flr.mode[i] = A380X_ARM_OFF;
        if ((a380x_failure_defs[i].ref && !flr.ref[i]) || a380x_failure_defs[i].on == 6 || !flr_raw(i)) continue;
        flr_write(i, 0);
        if (flr.hook) flr.hook(a380x_failure_defs[i].id);   /* a leak has emptied a system */
    }
    flr_scan();
}
static int flr_due(int i, const A380XFailureFlight *f)
{
    float v = flr.value[i];
    int over;
    switch (flr.mode[i]) {
    case A380X_ARM_AFTER_S: return (flr.value[i] -= f->sim_dt) <= 0.0f;
    case A380X_ARM_ABOVE_KT: over = f->ias_kt >= v; break;
    case A380X_ARM_ABOVE_FT: over = f->altitude_ft >= v; break;
    case A380X_ARM_BELOW_FT: over = f->altitude_ft <= v; break;
    default: return 0;
    }
    if (!over) flr.crossed[i] = 1;   /* the limit has to be crossed: "below 3000 ft" does not fire on the ground before the flight */
    return over && flr.crossed[i];
}
/* A bottle into a zone puts the fire or smoke out 10 s later (5 s with two); an engine's or the APU's only with its FIRE
 * pushbutton released. X-Plane has no A380 bottles. */
void a380x_failures_extinguish(int zone, int released, int bottles, float sim_dt)
{
    static const int fire[FLR_ZONES] = {26001, 26002, 26003, 26004, 26005, 26501, 26502, 26503};   /* engines, APU, forward, aft, bulk cargo */
    int row;
    if (zone < 0 || zone >= FLR_ZONES) return;
    row = a380x_failure_find(fire[zone]);
    if (bottles < flr.spent[zone] || a380x_failure_state(row) != A380X_FAIL_ACTIVE) flr.spent[zone] = bottles;
    bottles -= flr.spent[zone];
    if (!released || bottles <= 0 || a380x_failure_state(row) != A380X_FAIL_ACTIVE) { flr.agent[zone] = 0.0f; return; }
    flr.agent[zone] += sim_dt;
    if (flr.agent[zone] >= (bottles > 1 ? 5.0f : 10.0f)) { flr.agent[zone] = 0.0f; a380x_failure_set(row, 0); }
}
static int flr_by_chance(int i) { return flr.state[i] == A380X_FAIL_NONE && a380x_failure_defs[i].id != 21000; }   /* never the rapid decompression: it ends the flight */
void a380x_failures_update(float wall_dt, const A380XFailureFlight *f)
{
    int i;
    if (f->sim_dt > 0.0f) {
        for (i = 0; i < A380X_FAILURE_COUNT; ++i) if (flr.mode[i] && flr_due(i, f)) a380x_failure_set(i, 1);
        if (flr.random_h > 0.0f && f->airborne && flr_rand() / 4294967296.0 < f->sim_dt / (flr.random_h * 3600.0)) {
            int healthy = 0, pick;
            for (i = 0; i < A380X_FAILURE_COUNT; ++i) healthy += flr_by_chance(i);
            pick = healthy ? (int)(flr_rand() % (unsigned)healthy) : -1;
            for (i = 0; i < A380X_FAILURE_COUNT && pick >= 0; ++i) if (flr_by_chance(i) && pick-- == 0) a380x_failure_set(i, 1);
        }
    }
    flr.scan -= wall_dt;
    if (flr.scan <= 0.0f) { flr.scan = 1.0f / FLR_SCAN_HZ; flr_scan(); }
}
