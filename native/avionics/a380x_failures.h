/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_failures.h: every failure this aircraft offers, in one table (a380x_failures_table.h), whoever holds it: X-Plane
 * (sim/operation/failures/rel_*), one of our models (a380x/xp12/<system>/fail/...) or this module (rows without a dataref; a model asks
 * a380x_failed(id)). Used by the flyPad (a380x_efb*.c), the FWS, the display units and the bridge to FlyByWire's Wasm systems. */
#ifndef A380X_FAILURES_H
#define A380X_FAILURES_H
enum { A380X_FAIL_UNAVAILABLE = -1, A380X_FAIL_NONE, A380X_FAIL_ARMED, A380X_FAIL_ACTIVE };
enum { A380X_ARM_OFF, A380X_ARM_AFTER_S, A380X_ARM_ABOVE_KT, A380X_ARM_ABOVE_FT, A380X_ARM_BELOW_FT, A380X_ARM_MODES };
typedef struct { float sim_dt, ias_kt, altitude_ft; int airborne; } A380XFailureFlight;   /* sim_dt: 0 while paused */

int a380x_failure_count(void);
int a380x_failure_find(int id);                            /* row or -1 */
int a380x_failure_id(int row);
const char *a380x_failure_name(int row);
int a380x_failure_state(int row);                          /* A380X_FAIL_* */
int a380x_failure_set(int row, int fail);                  /* 0: not available in this X-Plane / configuration */
int a380x_failure_arm(int row, int mode, float value);     /* mode 0 disarms */
int a380x_failure_armed(int row, float *value);            /* mode, 0 = not armed here */
int a380x_failed(int id);                                  /* for the models: 1 while the failure is active */
int a380x_failures_active(int *ids, int max);              /* ids of all active failures (FwsInputs.failed) */
int a380x_failures_fbw(unsigned short *ids, int max);      /* FlyByWire's ids of them, without repeats (A380XWasm) */
int a380x_failures_chapter(int ata);                       /* 1 while a failure of that ATA chapter is active (ids ata * 1000 + n) */
unsigned a380x_failures_revision(void);                    /* changes whenever a state changes */
void a380x_failures_set_random(float mean_hours);          /* one random failure per that many flight hours; 0 = off */
void a380x_failures_seed(unsigned seed);                   /* with the clock at start, or every session has the same ones */
float a380x_failures_random(void);
void a380x_failures_repair_all(void);
void a380x_failures_update(float wall_dt, const A380XFailureFlight *flight);   /* every frame */
void a380x_failures_plane_loaded(void);
void a380x_failures_extinguish(int zone, int released, int bottles, float sim_dt);   /* zone 0..3 engines, 4 APU, 5..7 cargo; every frame */
void a380x_failures_on_repair(void (*hook)(int id));       /* e.g. refill a leaked hydraulic reservoir; 0: all were repaired */
#endif
