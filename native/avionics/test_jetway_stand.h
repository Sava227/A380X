/* SPDX-License-Identifier: GPL-3.0-or-later
 * The stand around the aircraft of test_efb_adapter.c, for its checks and for the page's session: the airport's jet bridges in an apt.dat, openSAM
 * (test_opensam_mock.h) with its list of aircraft, A380XGround's answer. Datarefs and commands are that file's. */
#ifndef TEST_JETWAY_STAND_H
#define TEST_JETWAY_STAND_H
#include <sys/stat.h>
#include <unistd.h>
#include "test_opensam_mock.h"

#define STAND_LAT 51.4706        /* where aircraft_parked() puts it */
#define STAND_LON -0.4619
#define STAND_M 111194.93        /* metres of a degree */
enum { STAND_NO_DATA = -1, STAND_NO_BRIDGE, STAND_ONE_BRIDGE, STAND_TWO_BRIDGES };
static struct {
    char folder[700];
    int bridges;                 /* STAND_..: X-Plane without airport data, a stand without a bridge, one for M1L only, one each and room for ours */
    int sam;                     /* 0 not installed, 1 its list is right, 2 its second door is wrong */
    int drawer;                  /* A380XGround: -1 not there, else a380x/xp12/ground/upper/status */
    OpenSam os;
} stand = {.bridges = STAND_NO_DATA, .drawer = -1};

void XPLMWorldToLocal(double lat, double lon, double alt, double *x, double *y, double *z)
{
    *x = (lon - STAND_LON) * STAND_M * cos(STAND_LAT * FP_RAD); *y = alt; *z = (STAND_LAT - lat) * STAND_M;
}
void XPLMLocalToWorld(double x, double y, double z, double *lat, double *lon, double *alt)
{
    *lat = STAND_LAT - z / STAND_M; *lon = STAND_LON + x / (STAND_M * cos(STAND_LAT * FP_RAD)); *alt = y;
}
static XPLMPluginID stand_plugin(const char *signature)
{
    return !strcmp(signature, "openSAM.hotbso") && stand.sam ? 7 : !strcmp(signature, "org.a380x.xp12.ground") && stand.drawer >= 0 ? 8 : XPLM_NO_PLUGIN_ID;
}
static int stand_enabled(XPLMPluginID id) { return id == 7 || id == 8; }
static const char *stand_opensam(XPLMPluginID id) { return id == 7 ? stand.folder : NULL; }
AptPath *a380x_airport_files(int *count)
{
    AptPath *p = stand.bridges == STAND_NO_DATA ? NULL : (AptPath *)calloc(1, sizeof(AptPath));
    if (p) { snprintf(p[0], sizeof(p[0]), "%s/apt.dat", stand.folder); *count = 1; }
    return p;
}

static FILE *stand_file(const char *name)
{
    char path[900];
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", stand.folder, name);
    f = fopen(path, "wb");
    assert(f);
    return f;
}
static void stand_where(double x, double z, double *lat, double *lon)      /* of a point in the frame of upper_bridge.h */
{
    const UbAnchor a = {0.0, 0.0, data_named("sim/flightmodel/position/true_psi")->value};
    double px, pz, y;
    ub_to_local(&a, x, z, &px, &pz);
    XPLMLocalToWorld(px, 0.0, pz, lat, lon, &y);
}
static int stand_order(XPLMCommandRef command, XPLMCommandPhase phase, void *dock)
{
    (void)command;
    if (phase == xplm_CommandBegin && stand.sam) os_order(&stand.os, dock != NULL);
    return 0;
}
/* Another stand, as after a new flight there */
static void stand_make(int bridges, int sam, int drawer)
{
    static const struct { double x, z, h, len, cab; int style, size; } towers[2] = {{26.0, 43.0, 112.0, 16.0, 93.0, 3, 1}, {28.5, 34.5, 113.0, 16.0, 116.0, 3, 11}};
    static const char *const names[] = {"opensam/jetway/status", "opensam/jetway/number", "opensam/jetway/door/status", "opensam/manage_xp12_jetways"};
    const double psi = data_named("sim/flightmodel/position/true_psi")->value;
    const XPLMCommandRef dock = XPLMFindCommand("openSAM/dock_jwy"), undock = XPLMFindCommand("openSAM/undock_jwy");
    const int had = stand.sam;
    double lat, lon;
    char path[900];
    FILE *f;
    int i;
    stand.bridges = bridges; stand.sam = sam; stand.drawer = drawer;
    os_init(&stand.os);
    if (bridges < 2) { stand.os.bridges = bridges > 0; stand.os.door[0] = 0; stand.os.row = bridges > 0; }
    for (i = 0; i < 4; ++i) foreign(names[i])->registered = sam != 0;
    foreign("a380x/xp12/ground/upper/status")->registered = drawer >= 0; data_named("a380x/xp12/ground/upper/status")->value = drawer;
    if (sam && !had) {
        XPLMRegisterCommandHandler(dock ? dock : XPLMCreateCommand("openSAM/dock_jwy", ""), stand_order, 1, &stand);
        XPLMRegisterCommandHandler(undock ? undock : XPLMCreateCommand("openSAM/undock_jwy", ""), stand_order, 1, NULL);
    } else if (!sam && had) {
        XPLMUnregisterCommandHandler(dock, stand_order, 1, &stand);
        XPLMUnregisterCommandHandler(undock, stand_order, 1, NULL);
    }
    f = stand_file("apt.dat");
    fprintf(f, "I\n1200 made up\n\n1 83 1 0 ZZJB Test field\n");
    stand_where(0.0, UB_NOSE_Z, &lat, &lon);
    fprintf(f, "1300 %.8f %.8f %.2f gate jets|heavy Gate 1\n", lat, lon, psi);
    for (i = 0; i < bridges; ++i) {
        stand_where(towers[i].x, towers[i].z, &lat, &lon);
        fprintf(f, "1500 %.8f %.8f %.1f %d %d %.1f %.2f %.1f\n", lat, lon, fmod(towers[i].h + psi, 360.0), towers[i].style, towers[i].size, fmod(towers[i].h + psi, 360.0), towers[i].len, fmod(towers[i].cab + psi, 360.0));
    }
    fputs("99\n", f); fclose(f);
    f = stand_file("plane.acf");
    fputs("I\n1200 Version\nP acf/_ICAO A388\nP acf/_board_2/2 53.920000000\nP acf/_cgZ 99.108001709\nP acf/_studio Non-commercial open-source development build\n", f);
    fclose(f);
    snprintf(path, sizeof(path), "%s/openSAM", stand.folder); mkdir(path, 0755);
    f = stand_file("openSAM/planes.cfg");
    fprintf(f, "icao\tfallback\nstudio\topenSAM\n\nicao A388\ndoor_2 %s\n", sam == 2 ? "-3.50 0.83 -12.50" : "-3.58 -0.06 -14.37");
    fclose(f);
    jetway_reset(); a380x_efb_aircraft_loaded();
}
/* Before every step of the flight loop. The checks' minutes pass in milliseconds: the worker thread gets the time it has in a simulator */
static void stand_step(double dt)
{
    double x, y, z;
    int done = 0;
    while (jetway_busy() && !done) {
        pthread_mutex_lock(&jetway_lock); done = jetway.done; pthread_mutex_unlock(&jetway_lock);
        if (!done) usleep(200);
    }
    if (!stand.sam) return;
    XPLMWorldToLocal(data_named("sim/flightmodel/position/latitude")->value, data_named("sim/flightmodel/position/longitude")->value, 0.0, &x, &y, &z);
    if (!data_named("sim/time/paused")->value)
        os_step(&stand.os, dt, data_named("sim/cockpit2/switches/beacon_on")->value > 0.5, data_named("sim/flightmodel/failures/onground_any")->value > 0.5, x, z);
    data_named("opensam/jetway/status")->value = os_status(&stand.os); data_named("opensam/jetway/number")->value = os_number(&stand.os);
    data_named("opensam/manage_xp12_jetways")->value = stand.os.managed;
    memcpy(data_named("opensam/jetway/door/status")->ints, stand.os.docked, sizeof(stand.os.docked));
}
#endif
