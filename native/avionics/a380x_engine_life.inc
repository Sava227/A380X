/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane's side of a380x_engine_life.h: twenty times a second the four engines' readings that X-Plane does not have, or has
 * on another engine's scale, for the E/WD, the SD and the FWS (docs/ENGINE_BEHAVIOUR.md). Read-only float[4]:
 *   a380x/xp12/engine/n1_percent               N1 on the A380's scale (a380x_thrust.h a380x_thrust_shown_n1)
 *   a380x/xp12/engine/throttle_position_n1     N1 that belongs to the lever: the cyan ring on the THR gauge
 *   a380x/xp12/engine/egt_c                    exhaust gas temperature
 *   a380x/xp12/engine/oil_temperature_c, oil_pressure_psi, nacelle_temperature_c
 *   a380x/xp12/engine/vibration_n1, _n2, _n3   units of the SD
 *   a380x/xp12/engine/autothrust_status        int: 0 off, 1 armed, 2 active (the E/WD's IDLE needs it)
 * Nothing is written to X-Plane. While something they need is missing they give no elements, and every reader then takes
 * X-Plane's own value as before. In a replay they belong to the engines that X-Plane shows; those of the flight wait and go on
 * after it. Unity-build include of a380x_avionics.c after a380x_thrust.inc. */
#include "a380x_engine_life.h"

enum { LIFE_N1, LIFE_N2, LIFE_BURNING, LIFE_THROTTLE, LIFE_SAT, LIFE_MACH, LIFE_ALTITUDE, LIFE_NEEDED,    /* without these: no values */
       LIFE_STARTER = LIFE_NEEDED, LIFE_EGT, LIFE_NZ, LIFE_REVERSER, LIFE_PAUSED, LIFE_SPEED, LIFE_REPLAY,
       LIFE_OIL_PUMP, LIFE_REFS = LIFE_OIL_PUMP + A380X_LIFE_ENGINES };
static const char *const life_names[LIFE_REFS] = {
    "sim/cockpit2/engine/indicators/N1_percent", "sim/cockpit2/engine/indicators/N2_percent",
    "sim/flightmodel2/engines/engine_is_burning_fuel", "sim/flightmodel/engine/ENGN_thro_use",
    "sim/weather/aircraft/temperature_ambient_deg_c",
    "sim/flightmodel/misc/machno", "sim/flightmodel2/position/pressure_altitude",
    "sim/flightmodel2/engines/starter_is_running", "sim/flightmodel2/engines/EGT_deg_cel", "sim/flightmodel/forces/g_nrml",
    "sim/flightmodel2/engines/thrust_reverser_deploy_ratio", "sim/time/paused", "sim/time/sim_speed_actual",
    "sim/time/is_in_replay", "sim/operation/failures/rel_oilpmp0", "sim/operation/failures/rel_oilpmp1",
    "sim/operation/failures/rel_oilpmp2", "sim/operation/failures/rel_oilpmp3"};
enum { LIFE_OUT_N1, LIFE_OUT_LEVER, LIFE_OUT_EGT, LIFE_OUT_OIL_C, LIFE_OUT_OIL_PSI, LIFE_OUT_NACELLE, LIFE_OUT_VIB, LIFE_OUTS = LIFE_OUT_VIB + 3 };
static const char *const life_out_names[LIFE_OUTS] = {
    "a380x/xp12/engine/n1_percent", "a380x/xp12/engine/throttle_position_n1", "a380x/xp12/engine/egt_c", "a380x/xp12/engine/oil_temperature_c",
    "a380x/xp12/engine/oil_pressure_psi", "a380x/xp12/engine/nacelle_temperature_c",
    "a380x/xp12/engine/vibration_n1", "a380x/xp12/engine/vibration_n2", "a380x/xp12/engine/vibration_n3"};
static const char life_athr_name[] = "a380x/xp12/engine/autothrust_status";
#define LIFE_STEP_S 0.05

static struct {
    A380XEngineLife model, flight;      /* flight: what waits during a replay */
    XPLMDataRef ref[LIFE_REFS], out[LIFE_OUTS];
    float value[LIFE_OUTS][A380X_LIFE_ENGINES];
    double waited;
    int valid, told, athr, replay;
    XPLMDataRef athr_out;
} life;

static int life_get(void *refcon, float *values, int offset, int max)
{
    const int which = (int)(intptr_t)refcon;
    int i, n;
    if (!values) return A380X_LIFE_ENGINES;
    if (!life.valid || offset < 0 || offset >= A380X_LIFE_ENGINES) return 0;
    n = A380X_LIFE_ENGINES - offset < max ? A380X_LIFE_ENGINES - offset : max;
    for (i = 0; i < n; ++i) values[i] = life.value[which][offset + i];
    return n;
}

static int life_get_athr(void *refcon) { (void)refcon; return life.athr; }

static double life_number(int r, double missing)
{
    double v;
    if (!life.ref[r]) return missing;
    v = XPLMGetDataRefTypes(life.ref[r]) & xplmType_Double ? XPLMGetDatad(life.ref[r]) : (double)XPLMGetDataf(life.ref[r]);
    return isfinite(v) ? v : missing;
}
static int life_floats(int r, float *v) { return life.ref[r] && XPLMGetDatavf(life.ref[r], v, 0, A380X_LIFE_ENGINES) == A380X_LIFE_ENGINES; }
static int life_ints(int r, int *v) { return life.ref[r] && XPLMGetDatavi(life.ref[r], v, 0, A380X_LIFE_ENGINES) == A380X_LIFE_ENGINES; }

/* The four engines as X-Plane has them. 0: something is missing. */
static int life_read(A380XEngineLifeInputs *in, const A380XThrust *fadec, const A380XThrustInputs *levers, double dt)
{
    float n1[A380X_LIFE_ENGINES], n2[A380X_LIFE_ENGINES], throttle[A380X_LIFE_ENGINES];
    float egt[A380X_LIFE_ENGINES] = {0}, reverser[A380X_LIFE_ENGINES] = {0};
    int burning[A380X_LIFE_ENGINES], starter[A380X_LIFE_ENGINES] = {0}, egt_known, i;
    if (!fadec || !levers->limits.valid || !life_floats(LIFE_N1, n1) || !life_floats(LIFE_N2, n2) || !life_ints(LIFE_BURNING, burning)
        || !life_floats(LIFE_THROTTLE, throttle)) return 0;
    in->sat_c = life_number(LIFE_SAT, NAN);
    in->mach = life_number(LIFE_MACH, NAN);
    in->altitude_ft = life_number(LIFE_ALTITUDE, NAN);
    if (!isfinite(in->sat_c) || !isfinite(in->mach) || !isfinite(in->altitude_ft)) return 0;
    in->nz = life_number(LIFE_NZ, 1.0);
    in->idle_n1 = levers->limits.idle;
    in->toga_n1 = levers->limits.toga;
    egt_known = life_floats(LIFE_EGT, egt);
    life_ints(LIFE_STARTER, starter);
    life_floats(LIFE_REVERSER, reverser);
    for (i = 0; i < A380X_LIFE_ENGINES; ++i) {
        const double deployed = isfinite(reverser[i]) ? reverser[i] : 0.0;
        in->burning[i] = burning[i] != 0;
        in->motoring[i] = starter[i] && !burning[i];
        in->n2[i] = n2[i];
        in->xp_egt_c[i] = egt_known ? egt[i] : NAN;
        in->oil_pump_failed[i] = life.ref[LIFE_OIL_PUMP + i] && XPLMGetDatai(life.ref[LIFE_OIL_PUMP + i]) == 6;
        /* Nothing to learn in a replay (the levers of now beside the speeds of then) and from reverse thrust. */
        in->n1[i] = a380x_thrust_shown_n1(fadec, i, levers, n1[i], deployed,
                                          a380x_life_idle_n2(&life.model, i, in->burning[i] && !life.replay,
                                                             deployed > 0.01 && throttle[i] > 0.02f ? NAN : throttle[i], n2[i], dt));
        if (!isfinite(in->n1[i]) || !isfinite(in->n2[i])) return 0;
    }
    return 1;
}

/* After the engines got their throttles, before the displays read. fadec: NULL while the thrust levers are not ready;
 * athr: 0 off, 1 armed, 2 active. */
static void life_update(float wall_dt, const A380XThrust *fadec, const A380XThrustInputs *levers, int athr)
{
    A380XEngineLifeInputs in;
    A380XEngineLifeValues v;
    int i, k;
    const int replay = life.ref[LIFE_REPLAY] && XPLMGetDatai(life.ref[LIFE_REPLAY]) != 0;
    life.athr = athr;
    if (!isfinite(wall_dt) || wall_dt < 0.0f || wall_dt > 5.0f) wall_dt = 0.0f;
    if (replay != life.replay) {
        if (replay) { life.flight = life.model; life.model.known = 0; } else life.model = life.flight;
        life.replay = replay;
        life.valid = 0;
    }
    /* By the clock on the wall in a replay: the simulation stands still then, whatever X-Plane's flags say of it. */
    life.waited += (double)wall_dt * (replay ? 1.0 : life.ref[LIFE_PAUSED] && XPLMGetDatai(life.ref[LIFE_PAUSED]) ? 0.0 : life_number(LIFE_SPEED, 1.0));
    if (life.valid && life.waited < LIFE_STEP_S) return;
    if (!life_read(&in, fadec, levers, life.waited)) {      /* the temperatures stay: cold oil is still cold after a gap */
        life.valid = 0;
        return;
    }
    a380x_life_step(&life.model, &in, life.waited, &v);
    life.waited = 0.0;
    for (i = 0; i < A380X_LIFE_ENGINES; ++i) {
        life.value[LIFE_OUT_N1][i] = (float)in.n1[i];
        life.value[LIFE_OUT_LEVER][i] = (float)fadec->n1_lever[i];
        life.value[LIFE_OUT_EGT][i] = (float)v.egt_c[i];
        life.value[LIFE_OUT_OIL_C][i] = (float)v.oil_c[i];
        life.value[LIFE_OUT_OIL_PSI][i] = (float)v.oil_psi[i];
        life.value[LIFE_OUT_NACELLE][i] = (float)v.nacelle_c[i];
        for (k = 0; k < 3; ++k) life.value[LIFE_OUT_VIB + k][i] = (float)v.vibration[k][i];
    }
    life.valid = 1;
}

/* For the fans one sees turning (a380x_eng_fan.inc): the speeds the E/WD shows and the engines sound with. 0: not known. */
static int life_n1(float n1[A380X_LIFE_ENGINES])
{
    if (life.valid) memcpy(n1, life.value[LIFE_OUT_N1], sizeof(life.value[LIFE_OUT_N1]));
    return life.valid;
}

/* Another flight: engines that run or stand as if for long. */
static void life_new_flight(void)
{
    memset(&life.model, 0, sizeof(life.model));
    memset(&life.flight, 0, sizeof(life.flight));
    life.valid = 0;
}

/* Never fatal: a name another plugin already owns is left to it. */
static void life_init(void)
{
    char line[200];
    int i;
    memset(&life, 0, sizeof(life));
    for (i = 0; i < LIFE_REFS; ++i) {
        life.ref[i] = XPLMFindDataRef(life_names[i]);
        if (!life.ref[i] && i < LIFE_NEEDED && !life.told) {
            snprintf(line, sizeof(line), "A380X engines: %s is missing, the displays keep X-Plane's engine values\n", life_names[i]);
            XPLMDebugString(line);
            life.told = 1;
        }
    }
    for (i = 0; i < LIFE_OUTS; ++i)
        if (!XPLMFindDataRef(life_out_names[i]))
            life.out[i] = XPLMRegisterDataAccessor(life_out_names[i], xplmType_FloatArray, 0, NULL, NULL, NULL, NULL, NULL, NULL,
                                                   NULL, NULL, life_get, NULL, NULL, NULL, (void *)(intptr_t)i, NULL);
    if (!XPLMFindDataRef(life_athr_name))
        life.athr_out = XPLMRegisterDataAccessor(life_athr_name, xplmType_Int, 0, life_get_athr, NULL, NULL, NULL, NULL, NULL,
                                                 NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
}

static void life_shutdown(void)
{
    int i;
    for (i = 0; i < LIFE_OUTS; ++i) if (life.out[i]) XPLMUnregisterDataAccessor(life.out[i]);
    if (life.athr_out) XPLMUnregisterDataAccessor(life.athr_out);
    memset(&life, 0, sizeof(life));
}
