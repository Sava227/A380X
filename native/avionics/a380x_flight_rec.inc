/* SPDX-License-Identifier: GPL-3.0-or-later
 * Flight recorder of the flight-control law and the autopilot, for tuning after a real flight.
 *
 * Output/A380X-XP12_flight_data.bin and ..._flight_data.previous.bin: a text line with the names of the columns,
 * then one row of 32-bit floats for every frame (at most 40 a second; 5 while taxiing). A file is closed at
 * 12 MB and becomes the previous one, so the two never take more than 24 MB. No position is stored.
 * Read it with tools/read_flight_data.py. Dataref a380x/xp12/fbw/recorder = 0 switches it off.
 *
 * Unity-build include of a380x_fctl.inc. */
#include <stdio.h>

#define FREC_LIMIT (12l * 1024l * 1024l)
#define FREC_COLUMNS(C) \
    C(time) C(dt) C(on_ground) C(law) C(mode) C(prot) C(afs) C(ap) \
    C(ias) C(tas) C(gs) C(mach) C(vs) C(ra) C(theta) C(phi) C(alpha) C(beta) C(p) C(q) C(r) C(nz) \
    C(stick_p) C(stick_r) C(pedals) C(order_p) C(order_r) C(order_y) C(elevator) C(aileron_l) C(aileron_r) C(rudder) \
    C(trim) C(mass) C(flaps) C(gear_m) C(nz_cmd) C(q_cmd) C(phi_cmd) C(beta_cmd) \
    C(afs_nz) C(afs_bank) C(afs_beta) C(afs_pedals) C(afs_b1) C(afs_c1) C(afs_land) C(ils_dev_lat) C(ils_dev_vert) \
    C(sum_p) C(sum_r) C(sum_y) C(way) C(nose_order) C(nose_wheel)

#define FREC_ENUM(n) FREC_##n,
enum { FREC_COLUMNS(FREC_ENUM) FREC_COUNT };

static struct { FILE *f; int on, failed; long size; double wait; char path[1200], previous[1200]; } frec = {.on = 1};

static void frec_close(void)
{
    if (frec.f) fclose(frec.f);
    frec.f = NULL;
}
static void frec_open(void)
{
    static const char header[] = "A380X flight data 1"
#define FREC_NAME(n) " " #n
        FREC_COLUMNS(FREC_NAME) "\n";
    if (!frec.path[0]) {
        char root[1024] = "";
        XPLMGetSystemPath(root);
        if (!root[0]) { frec.failed = 1; return; }
        snprintf(frec.path, sizeof(frec.path), "%sOutput/A380X-XP12_flight_data.bin", root);
        snprintf(frec.previous, sizeof(frec.previous), "%sOutput/A380X-XP12_flight_data.previous.bin", root);
    }
    remove(frec.previous);
    (void)rename(frec.path, frec.previous);
    frec.f = fopen(frec.path, "wb");
    if (!frec.f) { frec.failed = 1; return; }
    (void)setvbuf(frec.f, NULL, _IOFBF, 1 << 16);
    frec.size = (long)fwrite(header, 1, sizeof(header) - 1, frec.f);
}
static void frec_write(const float row[FREC_COUNT], double dt)
{
    if (!frec.on || frec.failed || !(dt > 0.0)) return;
    frec.wait += dt;
    if (frec.wait < 0.0245) return;
    frec.wait = 0.0;
    if (frec.f && frec.size > FREC_LIMIT) frec_close();
    if (!frec.f) frec_open();
    if (!frec.f) return;
    if (fwrite(row, sizeof(float), FREC_COUNT, frec.f) != FREC_COUNT) { frec_close(); frec.failed = 1; return; }   /* disk full */
    frec.size += (long)(FREC_COUNT * sizeof(float));
}
