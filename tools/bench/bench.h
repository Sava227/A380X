/* SPDX-License-Identifier: GPL-3.0-or-later
 * Test bench: flies the finished plugin files (.xpl) of the aircraft without X-Plane. This header joins its parts:
 * the stand-in of X-Plane's plugin library (xplm.c, xplm_draw.c), the aircraft and its world (world.c), and the
 * program with scripts, random pilot and checks (bench.c). What the stand-in knows about X-Plane comes from the
 * SDK's headers, from X-Plane's own text files and from flights recorded by our plugin. */
#ifndef A380X_BENCH_H
#define A380X_BENCH_H
#define APL 1
#define IBM 0
#define LIN 0
#define XPLM200 1
#define XPLM210 1
#define XPLM300 1
#define XPLM301 1
#define XPLM302 1
#define XPLM303 1
#define XPLM400 1
#define XPLM410 1
#define XPLM411 1
#define XPLM420 1
#define XPLM430 1
#define XPLM_DEPRECATED 1
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "XPLMCamera.h"
#include "XPLMDataAccess.h"
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMInstance.h"
#include "XPLMMenus.h"
#include "XPLMNavigation.h"
#include "XPLMPlanes.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMScenery.h"
#include "XPLMSound.h"
#include "XPLMUtilities.h"
#include "XPLMWeather.h"

#define PLUGS 960         /* every reload uses new numbers, as X-Plane may; a random pilot reloads often */
#define FIRST_PLUGIN 5    /* other people's plugins come before ours in a real installation */
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* ---- faults: what a plugin did that X-Plane does not forgive, counted by kind and name ---- */
void fault(int who, const char *kind, const char *what, const char *detail, ...) __attribute__((format(printf, 4, 5)));
int fault_count(const char *kind);               /* NULL: all */
void faults_write(FILE *f);                      /* JSON lines */
const char *plug_name(int who);

/* ---- the plugins ---- */
typedef struct {
    char path[1024], name[256], sig[256], desc[256], file[64];
    void *dl; uintptr_t lo, hi;
    int (*start)(char *, char *, char *); void (*stop)(void); int (*enable)(void); void (*disable)(void); void (*message)(XPLMPluginID, int, void *);
    bool loaded, started, enabled, native_paths, wants_refs;
    uint64_t frame_ns, total_ns, worst_ns; double worst_t; unsigned bins[160]; long frames;   /* processor time of a frame */
    uint64_t worst_call_ns; char worst_call[96]; double worst_call_t;
    uint64_t frame_call_ns; char frame_call[96]; double enabled_at;    /* the longest call of this frame */
    long log_bytes, log_lines, calls, minute_lines; double minute;
} Plug;
extern Plug plug[PLUGS]; extern int plugs, cur_plug; extern bool leaving;   /* the aircraft is being unloaded */
int plug_load(const char *path);                 /* its number, or 0 */
bool plug_start(int id); bool plug_enable(int id); void plug_disable(int id); void plug_stop(int id); void plug_unload(int id);
void plug_tell(int id, int message, void *param);            /* id -1: all enabled ones */
void plugs_frame_end(void);
int plug_of_address(const void *address);
double plug_percentile(const Plug *p, double share);         /* ms */

/* ---- into a plugin and out again: who runs, what, how long ---- */
typedef struct { int before, depth; uint64_t t0; const char *what, *around; } Visit;
Visit visit(int who, const char *what); void leave(Visit v);
extern char doing[256];                          /* for the report of a crash or a hang */
extern int drawing, in_loop_phase;               /* 1 while a drawing callback runs; phase of the running flight loop, -1 none */
uint64_t cpu_ns(void);

/* ---- values ---- */
typedef struct Ref {
    char *name; int types, n; bool sim, writable, live, given, shown; int owner, seeker;   /* shown: an object or a sound of the aircraft uses it */
    double d; int i; float *vf; int *vi; unsigned char *vb;
    XPLMGetDatai_f ri; XPLMSetDatai_f wi; XPLMGetDataf_f rf; XPLMSetDataf_f wf; XPLMGetDatad_f rd; XPLMSetDatad_f wd;
    XPLMGetDatavi_f rvi; XPLMSetDatavi_f wvi; XPLMGetDatavf_f rvf; XPLMSetDatavf_f wvf; XPLMGetDatab_f rb; XPLMSetDatab_f wb;
    void *rr, *wr; long asked, reads, writes; int writer; long wrote_frame, quarrel_frame; int quarrels; struct Ref *next;
} Ref;
extern Ref *refs; extern int ref_count; extern const Ref *last_ref, *traced; extern int trace_left;   /* the plugin's value that was asked for last */
Ref *ref_find(const char *name);                 /* live or not, NULL: never heard of */
Ref *ref_need(const char *name);                 /* ends the run when it does not exist: the script or the world is wrong */
double ref_get(Ref *r, int index); void ref_put(Ref *r, int index, double v);   /* as X-Plane itself or the pilot */
double get(const char *name); void put(const char *name, double v);             /* name or name[3] */
void put_text(const char *name, const char *text);
void refs_read_list(const char *path);
void refs_check(void);                           /* reads every value of the plugins once */

/* ---- commands ---- */
typedef struct { XPLMCommandCallback_f f; void *ref; int before, who; } Handler;
typedef struct Cmd { char *name, *text; bool sim; int owner; Handler *h; int n, cap, held; long pressed, unknown_action; struct Cmd *next; } Cmd;
extern Cmd *cmds; extern int cmd_count;
Cmd *cmd_find(const char *name); void cmds_read_list(const char *path);
void cmd_begin(Cmd *c); void cmd_end(Cmd *c); void cmd_once(Cmd *c); void cmds_continue(void);
bool world_command(const char *name, int phase);             /* X-Plane's own action; false: the world has none */

/* ---- time ---- */
extern double wall, sim_time; extern long frame_no; extern double frame_dt;
void loops_run(int phase); int loops_alive(int who);

/* ---- drawing ---- */
bool gl_start(int panel_w, int panel_h);
void draw_panel_frame(void); void draw_devices_frame(void); void draw_windows_frame(void); void gl_end_frame(void);
bool picture_panel(const char *path, double scale); bool picture_devices(const char *path, int height); bool picture_windows(const char *path); bool picture_device(const char *id, const char *path);
int device_count(void); const char *device_id(int i); void device_size(int i, int *w, int *h); int device_owner(int i); void device_popup(int i, int visible);
bool touch(const char *id, int x, int y, int button); void touch_run(void); bool wheel(const char *id, int x, int y, int clicks);
void type_key(int c, int flags, int vkey); int window_count(void); void window_click(unsigned r1, unsigned r2);
void window_no_keys(void);   /* the pilot clicks beside all windows */
int menu_items(void); void menu_click(int n);
extern int gl_draw_every;                        /* 1: every frame */
extern float ambient_light;                      /* 0..1, for the brightness of the screens */
void device_bind(const char *id);                /* an object of the aircraft shows this device */

/* ---- things that wait ---- */
void objects_arrive(void); void sounds_run(void); void sounds_all_end(void); void camera_run(void);
extern bool sounds_dead;                         /* no sound starts */
int sounds_playing(void); long sounds_started(void); void sounds_list(FILE *f);
void left_behind(int who); void draw_left_behind(int who);   /* what a plugin did not give back */

/* ---- the world, for the library ---- */
void world_to_local(double lat, double lon, double h, double *x, double *y, double *z);
void local_to_world(double x, double y, double z, double *lat, double *lon, double *h);
double world_ground(double lat, double lon, int *wet); double world_variation(double lat, double lon);   /* degrees, east is + */
extern double variation_sign;                    /* +1: X-Plane tells the variation with east as +, -1: with west as + */
extern bool no_joystick;                         /* nothing plugged in: the hands move the yoke values as a mouse does */
void world_weather(double lat, double lon, double h, XPLMWeatherInfo_t *w);
int world_init_flight(const char *json, int update);
double world_bus_ratio(void);
extern char root[1024], aircraft[1024];          /* the pretended X-Plane folder with a slash at its end; the .acf below it */
extern FILE *log_txt; extern long log_txt_bytes; extern bool talk;
void nav_load(const char *nav, const char *fix, const char *airports); int nav_count(void);
typedef struct { int type, freq; float lat, lon, h, hdg; char id[8]; char *name; double dlat, dlon; } Nav;
extern Nav *navs;

/* ---- files and memory ---- */
double memory_mb(int pid);                       /* physical footprint; 0: no such process */
extern double slow_ms;   /* processor time of one plugin in one frame that a pilot sees as a jerk */
#define LOG_LINES 200    /* in one minute: Log.txt grows for nobody */
#endif
