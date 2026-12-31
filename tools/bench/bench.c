/* SPDX-License-Identifier: GPL-3.0-or-later
 * The program of the test bench: loads the aircraft's plugins as X-Plane does, runs the frames, reads the script, plays
 * a pilot who presses anything at any moment, looks at every frame and writes the report. */
#include "world.h"
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <execinfo.h>
#include <libproc.h>
#include <mach/mach_time.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static char out[1024]; static FILE *run_txt; static int passed, failed, script_line; static const char *script_name = "command line";
double slow_ms = 40;
static char paths[16][1024]; static int npaths, ours[16]; static bool real_time; static int hang_s = 300; static unsigned seed_ = 1; static atomic_long beat; static pthread_t main_thread;
static double clock_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec; }
static double stop_at;   /* --seconds: the run ends in good order when this much real time is over */
static bool late(void) { return stop_at > 0 && clock_now() > stop_at; }
static double limit(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
static void note(const char *f, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *f, ...)
{
    char s[2048]; va_list a; va_start(a, f); vsnprintf(s, sizeof s, f, a); va_end(a);
    printf("%8.1f  %s\n", sim_time, s); if (run_txt) { fprintf(run_txt, "%8.1f  %s\n", sim_time, s); fflush(run_txt); }
}

/* ---- memory and helper processes ---- */
static bool usage(int pid, double *mb, double *cpu)   /* adds: physical footprint, seconds of processor time */
{
    static mach_timebase_info_data_t tb; struct rusage_info_v2 r;
    if (!tb.denom) mach_timebase_info(&tb);
    if (proc_pid_rusage(pid, RUSAGE_INFO_V2, (rusage_info_t *)&r)) return false;
    *mb += (double)r.ri_phys_footprint / 1048576; *cpu += (double)(r.ri_user_time + r.ri_system_time) * tb.numer / tb.denom / 1e9;
    return true;
}
double memory_mb(int pid) { double mb = 0, cpu = 0; usage(pid, &mb, &cpu); return mb; }
static int children(int *pid, int max) { int all[256] = {0}, i, n = 0; struct proc_bsdinfo b; proc_listchildpids(getpid(), all, sizeof all); for (i = 0; i < 256; ++i) if (all[i] > 0 && n < max && proc_pidinfo(all[i], PROC_PIDTBSDINFO, 0, &b, sizeof b) == (int)sizeof b) pid[n++] = all[i]; return n; }   /* not the ended ones that nobody asked about */
static struct { double t, real, host, helpers, pages, cpu; long log; } mem[20000]; static int nmem; static int helpers_seen, helper_pid[16];
/* WebKit draws the pages in processes that the system starts, not the helper: only launchctl says which belong to it. */
static void pages(double *mb, double *cpu)
{
    static int pid[64], n, of; static double next; int i, k; char line[400], c; FILE *p;
    if (!helpers_seen) { n = 0; return; }
    if (clock_now() > next || of != helper_pid[0]) {
        for (next = clock_now() + 20, of = helper_pid[0], n = i = 0; i < helpers_seen; ++i) {
            snprintf(line, sizeof line, "/bin/launchctl print pid/%d 2>/dev/null", helper_pid[i]);
            if (!(p = popen(line, "r"))) continue;
            while (fgets(line, sizeof line, p)) if (sscanf(line, " %d %*s com.apple.WebKi%c", &k, &c) == 2 && k > 0 && n < COUNT(pid)) pid[n++] = k;
            pclose(p);
        }
    }
    for (i = 0; i < n; ++i) usage(pid[i], mb, cpu);
}
enum { SIMULATOR, HELPER, PAGES };
static double part(int i, int what) { return what == SIMULATOR ? mem[i].host : what == HELPER ? mem[i].helpers : mem[i].pages; }
/* MB an hour in the later half of the run: the simulator over its own time, the helper and its pages over real time. NAN: too short to say. */
static double growth(int what)
{
    double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0; int i;
    if (nmem < 20 || (what ? mem[nmem - 1].real - mem[nmem / 2].real < 120 : mem[nmem - 1].t - mem[nmem / 2].t < 300)) return NAN;
    for (i = nmem / 2; i < nmem; ++i) { double x = (what ? mem[i].real : mem[i].t) / 3600, y = part(i, what); ++n; sx += x; sy += y; sxx += x * x; sxy += x * y; }
    return n * sxx - sx * sx > 0 ? (n * sxy - sx * sy) / (n * sxx - sx * sx) : 0;
}
static void look_at_processes(void)
{
    static double t0; int pid[16], n = children(pid, 16), i, k; double h = 0, w = 0, cpu = 0;
    if (t0 == 0) t0 = clock_now();
    for (i = 0; i < helpers_seen; ++i) { for (k = 0; k < n && pid[k] != helper_pid[i]; ++k) { } if (k == n) fault(0, "helper ended", "display helper", "process %d of the plugins is gone at %.1f s", helper_pid[i], wall); }
    for (i = 0; i < n; ++i) usage(pid[i], &h, &cpu);
    helpers_seen = n; memcpy(helper_pid, pid, sizeof helper_pid);
    if (nmem < COUNT(mem)) { mem[nmem].t = wall; mem[nmem].real = clock_now() - t0; mem[nmem].host = memory_mb(getpid()); mem[nmem].helpers = h; pages(&w, &cpu); mem[nmem].pages = w; mem[nmem].cpu = cpu; mem[nmem++].log = log_txt_bytes; }
}
/* A page that is opened for the first time takes memory too, so that a verdict needs time; only the helper itself is steady at once. */
static void memory_verdict(void)
{
    static const char *const names[] = {"simulator with its plugins", "display helper", "pages of the display helper"}; static const double most[] = {60, 300, 500}, enough[] = {900, 200, 600}; int last = nmem - 1, half = nmem / 2, i; double real, sim, cpu = 0;
    if (nmem < 4) return;
    for (i = half; i < last; ++i) cpu += fmax(0, mem[i + 1].cpu - mem[i].cpu);   /* less: processes have ended */
    real = mem[last].real - mem[half].real; sim = mem[last].t - mem[half].t;
    for (i = SIMULATOR; i <= PAGES; ++i) {
        double g = growth(i), over = i ? real : sim; char s[60] = "the run is too short to see growth";
        if (!isnan(g)) snprintf(s, sizeof s, "growth %.0f MB an hour of %s time", g, i ? "real" : "simulator");
        note("memory of the %s: %.0f MB at %.0f s, %.0f MB at the end; %s", names[i], part(half, i), mem[half].t, part(last, i), s);
        if (over >= enough[i] && g > most[i]) fault(0, "memory grows", names[i], "%.0f MB an hour, seen for %.0f s", g, over);
    }
    if (real > 0) note("processor time of the display helper with its pages: %.0f %% of one core while the bench flew %.1f times faster than real time", 100 * cpu / real, sim / real);
}

/* ---- the pilot's hands between two lines of the script ---- */
enum { HANDS_OFF, HANDS_STICK, HANDS_ROLL, HANDS_FLY, HANDS_TAXI, HANDS_LAND };
static struct { int mode; double a, b, kt, lever, lever_to, lever_rate, lean, was; bool levers; } pilot_;
static void levers_put(double deg) { int i; char n[64]; for (i = 1; i <= 4; ++i) { Ref *r; snprintf(n, sizeof n, "a380x/xp12/thrust/lever_%d_input", i); r = ref_find(n); if (r && r->live) ref_put(r, -1, deg); } }
static void pilot(double dt)
{
    const Runway *w = world_in_use(); double e;
    if (pilot_.levers) { double step = pilot_.lever_rate * dt; pilot_.lever += limit(pilot_.lever_to - pilot_.lever, -step, step); levers_put(pilot_.lever); if (pilot_.lever == pilot_.lever_to) pilot_.levers = false; }
    hands.stick = true;
    if (pilot_.mode == HANDS_STICK) return;
    hands.pitch = hands.roll = hands.yaw = hands.tiller = hands.brake_l = hands.brake_r = 0;
    if (pilot_.mode == HANDS_ROLL) { e = remainder(w->hdg - st.hdg, 360) + limit(-st.across * 0.5, -6, 6); hands.yaw = limit(e * (st.gs > 60 ? 0.08 : 0.25), -1, 1); }
    if (pilot_.mode == HANDS_FLY) { hands.pitch = limit((pilot_.a - st.pitch) * 0.12, -1, 1); hands.roll = limit((pilot_.b - st.bank) * 0.04, -1, 1); if (st.ground && st.gs > 40) hands.yaw = limit((remainder(w->hdg - st.hdg, 360) + limit(-st.across * 0.5, -6, 6)) * 0.08, -1, 1); }
    if (pilot_.mode == HANDS_LAND) {   /* by eye, without any beam: 3 degrees to 400 m behind the threshold, the nose up from 50 ft, straight with the pedals from 30 ft, then along the middle of the runway */
        double ra = st.agl / 0.3048, want = 3.281 * 60 * (-st.gs * 0.51444 * 0.0524 - 0.09 * (st.agl - fmax(0, 400 - st.along) * 0.0524)), drift = st.gs * 0.51444 * sin(remainder(st.trk - w->hdg, 360) * M_PI / 180), bank = limit(-0.12 * st.across - 1.3 * drift, ra < 60 ? -5 : -18, ra < 60 ? 5 : 18);
        if (ra < 50) want = fmax(want, -110 - 11.5 * ra);
        if (!st.ground) { hands.pitch = limit((want - st.vs_fpm) * (ra < 50 ? 0.0011 : 0.0006), -0.35, 0.6); hands.roll = limit((bank - st.bank) * 0.05, -0.7, 0.7); if (ra < 30) hands.yaw = limit(remainder(w->hdg - st.hdg, 360) * 0.12, -1, 1); }
        else {   /* on the wheels: the pedals keep the way over the ground on the middle, the stick goes into the wind; a steady wind takes a steady foot */
            double turn = dt > 0 ? remainder(st.hdg - pilot_.was, 360) / dt : 0;
            e = limit(-st.across * 0.2, -4, 4) - remainder(st.trk - w->hdg, 360); pilot_.lean = limit(pilot_.lean + limit(e, -4, 4) * 0.012 * dt, -0.7, 0.7);
            hands.pitch = limit((0 - st.pitch) * 0.04, -0.3, 0.1); hands.roll = limit(-st.bank * 0.12, -1, 1); hands.yaw = limit(e * 0.2 + remainder(w->hdg - st.hdg, 360) * 0.06 - turn * 0.15 + pilot_.lean, -1, 1);
        }
        pilot_.was = st.hdg;
        if (!st.ground) pilot_.lean = 0;
    }
    if (pilot_.mode == HANDS_TAXI) {
        double dx = pilot_.a - st.along, dy = pilot_.b - st.across, want = w->hdg + atan2(dy, dx) * 180 / M_PI, kt = pilot_.kt;
        e = remainder(want - st.hdg, 360); hands.tiller = limit(e * 0.03, -1, 1); if (fabs(e) > 25) kt = fmin(kt, 9);
        if (st.gs > kt + 2) hands.brake_l = hands.brake_r = limit((st.gs - kt - 1) * 0.06, 0, 0.6);
        pilot_.lever = st.gs < kt - 0.5 ? 10 : 0; levers_put(pilot_.lever);
    }
}

/* ---- one frame, in X-Plane's order ---- */
static void track_line(void);
/* X-Plane's frames are never equally long, and one that loads something takes much longer. The loops hear the whole time; the flight model
 * steps a twentieth of a second at most (below 20 frames a second the simulator's time goes slower, says X-Plane's manual). */
static double rate_dt = 1 / 30.0, uneven;
static double frame_takes(void)
{
    static unsigned long long n = 1; double a, b;
    if (uneven <= 0) return rate_dt;
    n = n * 6364136223846793005ULL + 1442695040888963407ULL; a = (double)(n >> 40) / (1 << 24); n = n * 6364136223846793005ULL + 1442695040888963407ULL; b = (double)(n >> 40) / (1 << 24);
    return rate_dt * (1 + uneven * (2 * a - 1)) + (b < uneven / 100 ? 0.4 * a : 0);
}
static void frame(void)
{
    double t0 = clock_now(), takes = frame_takes();
    frame_dt = fmin(takes, 0.05); ++frame_no; wall += takes; atomic_store(&beat, frame_no);
    cmds_continue(); pilot(frame_dt); loops_run(0); world_step(frame_dt); loops_run(1); world_after();
    if (frame_no % gl_draw_every == 0) { draw_panel_frame(); draw_devices_frame(); draw_windows_frame(); gl_end_frame(); }
    touch_run(); camera_run(); objects_arrive(); sounds_run(); refs_check(); plugs_frame_end(); track_line();
    if (frame_no % 300 == 0 && ours[0]) look_at_processes();   /* not after the last plugin has gone */
    if (real_time) { double left = takes - (clock_now() - t0); if (left > 0) usleep((useconds_t)(left * 1e6)); }
}
static void fly(double seconds)
{   /* in a pause and in a replay the simulator's time stands still */
    double end = sim_time + seconds, left = seconds + 1;
    while (sim_time < end - 1e-6 && left > 0 && !late()) { double was = sim_time, w = wall; frame(); if (sim_time == was) left -= wall - w; }
}
static void in_real_time(double seconds) { bool was = real_time; double end = wall + seconds; real_time = true; while (wall < end && !late()) frame(); real_time = was; }

/* ---- the aircraft comes and goes ---- */
static bool wanted(const char *file, const char *only, const char *skip) { return (!only || strstr(only, file)) && (!skip || !strstr(skip, file)); }
static int by_text(const void *a, const void *b) { return strcmp(a, b); }
static void find_plugins(const char *only, const char *skip)
{
    char dir[2100], p[3200]; DIR *d; struct dirent *e;
    snprintf(dir, sizeof dir, "%s%s", root, aircraft); *strrchr(dir, '/') = 0; strcat(dir, "/plugins");
    if (!(d = opendir(dir))) return;
    while ((e = readdir(d))) if (e->d_name[0] != '.' && wanted(e->d_name, only, skip) && npaths < COUNT(paths)) { snprintf(p, sizeof p, "%s/%s/mac_x64/%s.xpl", dir, e->d_name, e->d_name); if (!access(p, R_OK)) snprintf(paths[npaths++], sizeof paths[0], "%s", p); }
    closedir(d); qsort(paths, (size_t)npaths, sizeof paths[0], by_text);   /* X-Plane 12.4 loads them by name on a Mac, but nothing promises it */
}
static void plugins_turn_round(void) { char p[1024]; int i; for (i = 0; i < npaths / 2; ++i) { memcpy(p, paths[i], sizeof p); memcpy(paths[i], paths[npaths - 1 - i], sizeof p); memcpy(paths[npaths - 1 - i], p, sizeof p); } }
static void sound_banks(bool on) { int i; for (i = 0; i < 2; ++i) plug_tell(-1, on ? XPLM_MSG_FMOD_BANK_LOADED : XPLM_MSG_FMOD_BANK_UNLOADING, (void *)(intptr_t)i); sounds_dead = !on; }
static void aircraft_load(void)
{
    int i;
    for (i = 0; i < npaths; ++i) { double t = clock_now(); ours[i] = plug_load(paths[i]); if (ours[i] && plug_start(ours[i])) note("started %s (%.1f s)", plug_name(ours[i]), clock_now() - t); else note("NOT started: %s", paths[i]); }
    for (i = 0; i < npaths; ++i) if (ours[i]) { double t = clock_now(); plug_enable(ours[i]); if (clock_now() - t > 1) note("enabled %s (%.1f s)", plug_name(ours[i]), clock_now() - t); }
    sound_banks(true); plug_tell(-1, XPLM_MSG_PLANE_LOADED, (void *)(intptr_t)0); plug_tell(-1, XPLM_MSG_LIVERY_LOADED, (void *)(intptr_t)0);
}
static void aircraft_unload(void)
{
    int i;
    ++frame_no; leaving = true;   /* what they give back now has nothing to do with what they wrote while flying */
    plug_tell(-1, XPLM_MSG_PLANE_UNLOADED, (void *)(intptr_t)0); sound_banks(false);   /* their sounds are theirs to end: what still plays when they have gone is left behind */
    for (i = 0; i < npaths; ++i) if (ours[i]) plug_disable(ours[i]);
    for (i = 0; i < npaths; ++i) if (ours[i]) plug_stop(ours[i]);
    for (i = 0; i < npaths; ++i) if (ours[i]) plug_unload(ours[i]);
    for (i = 0; i < npaths; ++i) ours[i] = 0;
    helpers_seen = 0; leaving = false;
}
/* Names in the aircraft's objects and its sound file, collected by bench.py: "D name file", "C name file", "S device file". */
static void model_names(const char *path, bool devices_only)
{
    char line[1600], kind[4], name[512], file[512]; FILE *f = fopen(path, "r"); int missing = 0, n = 0;
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%3s %511s %511[^\n]", kind, name, file) != 3) continue;
        if (*kind == 'S') { if (devices_only) device_bind(name); continue; }
        if (devices_only) continue;
        ++n;
        if (*kind == 'E' && cmd_find(name)) continue;
        if (*kind == 'F') { ++missing; fault(0, "the aircraft asks for a missing file", name, "in %s", file); }
        else if (*kind == 'C') { if (!cmd_find(name)) { ++missing; fault(0, "the aircraft asks for a missing command", name, "in %s", file); } }
        else { char *b = strchr(name, '['); Ref *r; if (b) *b = 0; r = ref_find(name); if (!r || !r->live) { ++missing; fault(0, "the aircraft asks for a missing value", name, "in %s", file); } else r->shown = true; }
    }
    fclose(f); if (!devices_only) note("the aircraft's objects ask for %d values and commands, %d do not exist", n, missing);
}

/* All commands and values of the plugins, for whoever writes a script. */
static void ours_write(void)
{
    char p[1300]; FILE *f; int i; snprintf(p, sizeof p, "%s/ours.txt", out); if (!(f = fopen(p, "w"))) return;
    for (i = 0; i < cmd_count; ++i) if (!cmds[i].sim && cmds[i].owner) fprintf(f, "command %s  (%s) %s\n", cmds[i].name, plug_name(cmds[i].owner), cmds[i].text);
    for (i = 0; i < ref_count; ++i) if (!refs[i].sim && refs[i].live) fprintf(f, "value %s  (%s) %s%s%s\n", refs[i].name, plug_name(refs[i].owner), refs[i].types & xplmType_Data ? "text" : refs[i].types & (xplmType_FloatArray | xplmType_IntArray) ? "list" : "number", refs[i].writable ? ", can be written" : "", refs[i].shown ? ", used by the aircraft's objects" : "");
    fclose(f);
}

/* What our values are at this moment: to compare two versions of the aircraft in the same second of a flight. */
static void values_write(const char *name, const char *word)
{
    char p[1300], text[401]; FILE *f; int i, k, n, all = 0; snprintf(p, sizeof p, "%s/%s.txt", out, name); if (!(f = fopen(p, "w"))) return;
    for (i = 0; i < ref_count; ++i) {
        Ref *r = &refs[i]; if (r->sim || !r->live || !plug[r->owner].enabled || !strstr(r->name, word)) continue;
        ++all; fprintf(f, "%s", r->name); n = r->types & xplmType_FloatArray ? XPLMGetDatavf(r, NULL, 0, 0) : r->types & xplmType_IntArray ? XPLMGetDatavi(r, NULL, 0, 0) : 0;
        if (r->types & xplmType_Data) { n = XPLMGetDatab(r, text, 0, sizeof text - 1); text[n > 0 ? n : 0] = 0; text[strcspn(text, "\r\n")] = 0; fprintf(f, " %s", text); }
        else if (n) for (k = 0; k < n && k < 64; ++k) fprintf(f, " %.7g", ref_get(r, k)); else fprintf(f, " %.7g", ref_get(r, -1));
        fprintf(f, "\n");
    }
    fclose(f); note("values %s.txt (%d)", name, all);
}

/* ---- what a script can ask for ---- */
static bool ask(const char *name, double *v)
{
    static const struct { const char *n; const double *p; } own[] = {{"lat", &st.lat}, {"lon", &st.lon}, {"agl", &st.agl}, {"ias", &st.ias}, {"gs", &st.gs}, {"vs", &st.vs_fpm}, {"pitch", &st.pitch}, {"bank", &st.bank}, {"hdg", &st.hdg}, {"trk", &st.trk}, {"alpha", &st.alpha}, {"nz", &st.nz}, {"mach", &st.mach}, {"along", &st.along}, {"across", &st.across}, {"n1_1", &st.n1[0]}, {"n1_2", &st.n1[1]}, {"n1_3", &st.n1[2]}, {"n1_4", &st.n1[3]}, {"td_fpm", &st.td_fpm}, {"td_pitch", &st.td_pitch}, {"td_bank", &st.td_bank}, {"td_across", &st.td_across}, {"roll_across", &st.roll_across}, {"td_along", &st.td_along}, {"time", &sim_time}};
    int i, pid[16]; char b[600], *q; Ref *r;
    for (i = 0; i < COUNT(own); ++i) if (!strcmp(name, own[i].n)) { *v = *own[i].p; return true; }
    if (!strcmp(name, "ground")) { *v = st.ground; return true; } if (!strcmp(name, "alt")) { *v = st.h / 0.3048; return true; } if (!strcmp(name, "ra")) { *v = st.agl / 0.3048; return true; }
    if (!strcmp(name, "crashes")) { *v = crashes; return true; } if (!strcmp(name, "touchdowns")) { *v = st.touchdowns; return true; } if (!strcmp(name, "faults")) { *v = fault_count(NULL); return true; }
    if (!strcmp(name, "helpers")) { *v = children(pid, 16); return true; } if (!strcmp(name, "sounds")) { *v = sounds_playing(); return true; } if (!strcmp(name, "sounds_started")) { *v = (double)sounds_started(); return true; }
    if (!strcmp(name, "memory_mb")) { *v = memory_mb(getpid()); return true; } if (!strcmp(name, "memory_mb_per_hour")) { *v = growth(SIMULATOR); return true; } if (!strcmp(name, "helper_mb_per_hour")) { *v = growth(HELPER); return true; } if (!strcmp(name, "log_kb")) { *v = (double)log_txt_bytes / 1024; return true; }
    if (!strncmp(name, "fault:", 6)) { snprintf(b, sizeof b, "%s", name + 6); for (q = b; *q; ++q) if (*q == '_') *q = ' '; *v = fault_count(b); return true; }
    snprintf(b, sizeof b, "%s", name); if ((q = strchr(b, '['))) *q = 0;
    r = ref_find(b); if (!r || !r->live) return false;
    *v = get(name); return true;
}
static void verdict(bool ok, const char *f, ...) __attribute__((format(printf, 2, 3)));
static const char *words_after(const char *s, int n) { while (n-- > 0) { s += strcspn(s, " \t"); s += strspn(s, " \t"); } return s; }
static void verdict(bool ok, const char *f, ...) { char s[1024]; va_list a; va_start(a, f); vsnprintf(s, sizeof s, f, a); va_end(a); if (ok) ++passed; else ++failed; note("%s line %d: %s", ok ? "PASS" : "FAIL", script_line, s); }
static void picture(const char *name, const char *what)
{
    char p[1300]; int pid[16], every = gl_draw_every; bool ok;
    gl_draw_every = 1; in_real_time(children(pid, 16) ? 2.0 : 0.2);   /* the pages are drawn by another program: it needs real time */
    gl_draw_every = every; snprintf(p, sizeof p, "%s/%s.png", out, name);
    ok = !strcmp(what, "panel") ? picture_panel(p, 1) : !strcmp(what, "screens") ? picture_devices(p, 420) : !strcmp(what, "windows") ? picture_windows(p) : picture_device(what, p);
    if (ok) note("picture %s.png (%s)", name, what); else verdict(false, "no picture of %s", what);
}

/* The flight as a table, one line a second or as often as "track" says; "watch" adds columns. */
static char watched[24][160]; static int nwatched; static FILE *track; static double track_at, track_step = 1;
static void track_line(void)
{
    static const char *const fixed[] = {"along", "across", "alt", "ra", "ias", "gs", "vs", "pitch", "bank", "hdg", "nz", "n1_1", "n1_2", "n1_3", "n1_4"}; char p[1300]; int i; double v;
    if (sim_time < track_at && sim_time > track_at - 2) return;
    track_at = sim_time + track_step; if (!track) { snprintf(p, sizeof p, "%s/track.txt", out); if (!(track = fopen(p, "w"))) return; fprintf(track, "time"); for (i = 0; i < COUNT(fixed); ++i) fprintf(track, " %s", fixed[i]); fprintf(track, "\n"); }
    fprintf(track, "%.*f", track_step < 1 ? 2 : 0, wall); for (i = 0; i < COUNT(fixed) + nwatched; ++i) { v = NAN; ask(i < COUNT(fixed) ? fixed[i] : watched[i - COUNT(fixed)], &v); fprintf(track, " %.5g", v); } fprintf(track, "\n");
}

/* ---- the random pilot ---- */
static unsigned long long luck; static FILE *acts; static Cmd **mine; static int nmine; static char last_acts[12][160]; static int nacts;
static unsigned rnd(unsigned n) { luck = luck * 6364136223846793005ULL + 1442695040888963407ULL; return (unsigned)(luck >> 33) % n; }
static double rndf(double lo, double hi) { return lo + (hi - lo) * rnd(100001) / 100000.0; }
static void act(const char *f, ...) __attribute__((format(printf, 1, 2)));
static void act(const char *f, ...) { char *s = last_acts[nacts++ % COUNT(last_acts)]; va_list a; va_start(a, f); vsnprintf(s, sizeof last_acts[0], f, a); va_end(a); if (acts) { fprintf(acts, "%9.2f %s\n", wall, s); fflush(acts); } }
static void frames(int n) { while (n-- > 0) frame(); }
/* What happens to the computer and not to the aircraft. */
static void computer(int what)
{
    if (what == 0) { act("another sound device"); sound_banks(false); sounds_all_end(); frames(20); sound_banks(true); }
    if (what == 1) { act("no sound starts"); sounds_dead = true; frames(90); sounds_dead = false; }
    if (what == 2) { act("virtual reality"); plug_tell(-1, XPLM_MSG_ENTERED_VR, NULL); frames(60); plug_tell(-1, XPLM_MSG_EXITING_VR, NULL); }
    if (what == 3) { no_joystick = !no_joystick; act("the stick is %s", no_joystick ? "unplugged" : "plugged in"); frames(2); }
}
static void collect_commands(void) { int i; free(mine); mine = calloc((size_t)cmd_count, sizeof *mine); nmine = 0; for (i = 0; i < cmd_count; ++i) if (!cmds[i].sim && cmds[i].owner && cmds[i].n) mine[nmine++] = &cmds[i]; }
static void anything(bool wide)
{
    static const char *const sim_cmds[] = {"sim/flight_controls/landing_gear_toggle", "sim/flight_controls/flaps_down", "sim/flight_controls/flaps_up", "sim/flight_controls/brakes_toggle_max", "sim/lights/strobe_lights_toggle", "sim/lights/beacon_lights_toggle", "sim/lights/nav_lights_toggle", "sim/lights/landing_lights_toggle", "sim/electrical/APU_start", "sim/electrical/APU_off", "sim/flight_controls/speed_brakes_down_all", "sim/flight_controls/speed_brakes_up_all", "sim/engines/TOGA_power"};
    static const double levers[] = {0, 5, 12, 25, 35, 45}; unsigned k = rnd(1000); int i, w, h; Cmd *c; char n[80];
    if (k < 430 && nmine) { c = mine[rnd((unsigned)nmine)]; if (c->n) { act("press %s", c->name); cmd_once(c); } }
    else if (k < 490 && nmine) { c = mine[rnd((unsigned)nmine)]; if (c->n) { act("hold %s", c->name); cmd_begin(c); for (i = 3 + (int)rnd(40); i > 0; --i) frame(); if (!rnd(5)) { cmd_begin(c); frame(); cmd_end(c); frame(); }   /* a key and a button of the stick for the same command: the SDK promises a second begin before any end */ cmd_end(c); } }
    else if (k < 550) { c = cmd_find(sim_cmds[rnd(COUNT(sim_cmds))]); if (c) { act("press %s", c->name); cmd_once(c); } }
    else if (k < 610) { double d = levers[rnd(COUNT(levers))]; act("levers %.0f", d); pilot_.lever_to = d; pilot_.lever_rate = 30; pilot_.levers = true; }
    else if (k < 625) { i = 1 + (int)rnd(4); snprintf(n, sizeof n, "a380x/xp12/thrust/lever_%d_input", i); if (ref_find(n)) { double d = rndf(-2, 47); act("lever %d %.1f", i, d); put(n, d); } }
    else if (k < 800 && device_count()) { int b = rnd(6) == 0; i = (int)rnd((unsigned)device_count()); device_size(i, &w, &h); { char id[80]; int x = (int)rnd((unsigned)w), y = (int)rnd((unsigned)h); snprintf(id, sizeof id, "%s", device_id(i)); if (rnd(5) == 0) { act("wheel %s %d %d", id, x, y); wheel(id, x, y, rnd(2) ? 1 : -1); } else { act("touch %s %d %d %d", id, x, y, b); touch(id, x, y, b); } } }
    else if (k < 830) { int ch = 32 + (int)rnd(95); act("key %d", ch); type_key(ch, 0, toupper(ch)); }
    else if (k < 900) { pilot_.mode = HANDS_FLY; pilot_.a = rndf(-12, 25); pilot_.b = rndf(-60, 60); act("stick for pitch %.0f bank %.0f", pilot_.a, pilot_.b); }
    else if (k < 925) { pilot_.mode = HANDS_STICK; hands.pitch = rndf(-1, 1); hands.roll = rndf(-1, 1); hands.yaw = rndf(-1, 1); hands.tiller = rndf(-1, 1); hands.brake_l = rnd(3) ? 0 : rndf(0, 1); hands.brake_r = hands.brake_l; act("stick %.2f %.2f %.2f", hands.pitch, hands.roll, hands.yaw); }
    else if (k < 940) { static const int views[] = {1026, 1026, 1017, 1018, 1014, 1023}; i = views[rnd(COUNT(views))]; act("view %d", i); world_view(i); }
    else if (k < 948 && window_count()) { act("click into a window"); if (rnd(4)) window_click(rnd(100000), rnd(1000000)); else window_no_keys(); }
    else if (k < 956 && menu_items()) { i = (int)rnd((unsigned)menu_items()); act("menu %d", i); menu_click(i); }
    else if (k < 962) { act("pause"); world_pause(true); for (i = 0; i < 20; ++i) frame(); world_pause(false); }
    else if (k < 966) { act("replay"); world_replay(rndf(1, 60)); for (i = 0; i < 60; ++i) frame(); world_replay_end(); }
    else if (k < 972) { static const double sp[] = {1, 1, 2, 4, 8}; sim_speed = sp[rnd(COUNT(sp))]; act("speed %.0f", sim_speed); }
    else if (k < 978) { i = (int)rnd(4); act("engine %d", i + 1); world_fail_engine(i, rnd(2)); }
    else if (k < 984) { double from = rndf(0, 360), kt = rndf(0, 60), t = rndf(0, 3), q = rndf(950, 1050), c1 = rndf(-40, 45); act("weather %.0f/%.0f %.0f hPa %.0f C", from, kt, q, c1); world_wind(from, kt, t); world_air(q, c1); }
    else if (k < 988) { double z = rndf(0, 24); act("clock %.1f", z); world_clock(z, 1 + (int)rnd(365)); }
    else if (k < 992) { double f = rndf(1500, 38000), kt = rndf(150, 330); act("in the air %.0f ft %.0f kt", f, kt); world_place(rndf(2, 60), f, kt, rndf(-20000, 20000), rnd(2)); }
    else if (k < 994) { act("battery"); for (i = 0; i < 4; ++i) { snprintf(n, sizeof n, "sim/cockpit2/electrical/battery_on[%d]", i); put(n, rnd(2)); } }
    else if (wide && k < 996) { static const char *const ap[] = {"EDDM", "EGLL", "KJFK", "OMDB", "WSSS"}; i = (int)rnd(COUNT(ap)); if (world_runway(ap[i], NULL)) { act("airport %s", ap[i]); world_defaults(); world_stand(60, 0); plug_tell(-1, XPLM_MSG_AIRPORT_LOADED, NULL); plug_tell(-1, XPLM_MSG_SCENERY_LOADED, NULL); } }
    else if (wide && k == 996) { act("the aircraft again"); aircraft_unload(); if (rnd(2)) plugins_turn_round(); aircraft_load(); plug_tell(-1, XPLM_MSG_AIRPORT_LOADED, NULL); collect_commands(); }
    else if (k == 997) { i = (int)rnd(12); act("traffic %d", i); world_traffic(i); }
    else if (k == 998 || !wide) { act("another livery"); plug_tell(-1, XPLM_MSG_LIVERY_LOADED, (void *)(intptr_t)0); }
    else if (rnd(4)) computer((int)rnd(4));
    else { static const double fps[] = {12, 20, 30, 45, 60, 90}; double f = fps[rnd(COUNT(fps))]; uneven = rndf(0, 0.6); act("%.0f frames a second, uneven by %.0f %%", f, uneven * 100); rate_dt = 1 / f; }
}
static void new_fault_after(int before) { int i; if (fault_count(NULL) == before || !acts) return; fprintf(acts, "          a new fault after:"); for (i = nacts > 4 ? nacts - 4 : 0; i < nacts; ++i) fprintf(acts, " | %s", last_acts[i % COUNT(last_acts)]); fprintf(acts, "\n"); }
/* Every command of ours once: chance leaves some out. */
static void press_all(void)
{
    int before = fault_count(NULL), i, f;
    collect_commands();
    for (i = 0; i < nmine && !late(); ++i) if (mine[i]->n) { f = fault_count(NULL); act("press %s", mine[i]->name); cmd_once(mine[i]); frame(); frame(); new_fault_after(f); }
    note("each of our %d commands was pressed once: %d kinds of faults more", nmine, fault_count(NULL) - before);
}
/* Every failure of X-Plane that a plugin asks about, one after the other: the warnings, pages and systems must take it.
 * which: only names with this word in them, or with a "-" before it only names without it. */
static void fail_all(double seconds, const char *which)
{
    int before = fault_count(NULL), n = 0, i, f;
    for (i = 0; i < ref_count; ++i) {
        Ref *r = &refs[i];
        if (late()) break;
        if (!r->sim || !r->reads || strncmp(r->name, "sim/operation/failures/rel_", 27)) continue;
        if (*which && !strstr(r->name + 27, which + (*which == '-')) != (*which == '-')) continue;
        f = fault_count(NULL); act("fail %s", r->name + 27); ref_put(r, -1, 6); fly(seconds); ref_put(r, -1, 0); new_fault_after(f); ++n;
    }
    note("each of the %d failures our plugins ask about for %.0f s: %d kinds of faults more", n, seconds, fault_count(NULL) - before);
}
static void random_run(double seconds, unsigned seed, bool wide)
{
    double end = wall + seconds; int before = fault_count(NULL), f;
    luck = seed * 2654435761u + 1; collect_commands(); note("random pilot for %.0f s, seed %u, %d commands of ours", seconds, seed, nmine); act("--- seed %u", seed);
    while (wall < end && !late()) { f = fault_count(NULL); if (rnd(3) == 0) anything(wide); frame(); new_fault_after(f); }
    sim_speed = 1; world_pause(false); pilot_.mode = HANDS_OFF;
    note("random pilot ends: %d kinds of faults more, %d crashes of the aircraft", fault_count(NULL) - before, crashes);
}

/* The captain's MFD as he uses it: a touch, places from the top left as in the pages' source (768 by 1024), then a text on his keyboard and ENT. */
static bool mfd(double x, double y, const char *text)
{
    static const char id[] = "a380x.xp12.mfd.captain"; char n[80]; bool ok; int i, w = 768, h = 1024;
    for (i = 0; i < device_count(); ++i) if (!strcmp(device_id(i), id)) device_size(i, &w, &h);   /* the plugin made it with more pixels than the page has */
    ok = touch(id, (int)(x * w / 768), h - 1 - (int)(y * h / 1024), 0); fly(0.6);
    if (!text || !*text) return ok;
    for (; ok; ++text) {
        const char *key = *text == '.' ? "dot" : *text == '/' ? "slash" : *text == '-' || *text == '+' ? "plusminus" : *text == ' ' ? "sp" : NULL; char one[2] = {(char)tolower(*text), 0}; Cmd *c;
        snprintf(n, sizeof n, "a380x/xp12/kccu/captain/%s", !*text || *text == '\n' ? "ent" : key ? key : one); c = cmd_find(n); ok = c && c->n; if (ok) { cmd_once(c); fly(0.2); }
        if (!*text || *text == '\n') break;
    }
    fly(0.6); return ok;
}

/* ---- the script: one order per line ---- */
/* "a|b": the first of these commands that somebody answers; names change from one version of the aircraft to the next. */
static Cmd *command_of(char *names) { char *p, *q = names; while (q) { Cmd *c; p = q; if ((q = strchr(p, '|'))) *q++ = 0; c = cmd_find(p); if (c && (c->n || c->sim)) return c; } return NULL; }
static double num(char **w, int n, int i, double none) { return i < n ? atof(w[i]) : none; }
static void script(const char *path);
static bool order(char **w, int n, const char *rest)
{
    const char *o = w[0]; double v; int i;
#define IS(name, least) (!strcmp(o, name) && n > (least))
    if (IS("say", 0)) note("---- %s", rest);
    else if (IS("wait", 1)) fly(num(w, n, 1, 0));
    else if (IS("press", 1)) { Cmd *c = command_of(w[1]); int k = (int)num(w, n, 2, 1); if (!c) { verdict(false, "there is no command %s", w[1]); return true; } for (i = 0; i < k; ++i) { cmd_once(c); frame(); frame(); frame(); } }
    else if (IS("hold", 2)) { Cmd *c = command_of(w[1]); if (!c) { verdict(false, "there is no command %s", w[1]); return true; } cmd_begin(c); fly(num(w, n, 2, 1)); cmd_end(c); }
    else if (IS("set", 2)) { if (!ask(w[1], &v)) verdict(false, "there is no value %s", w[1]); else put(w[1], num(w, n, 2, 0)); }
    else if (IS("turn", 3)) { /* a knob: press the command until the value is there */ Cmd *up = cmd_find(w[2]), *down = cmd_find(w[3]); double to = num(w, n, 4, 0), tol = num(w, n, 5, 0.5); if (!up || !down || !ask(w[1], &v)) { verdict(false, "turn: %s, %s or %s is missing", w[1], w[2], w[3]); return true; } for (i = 0; i < 900 && fabs(v - to) > tol && !late(); ++i) { cmd_once(v < to ? up : down); frame(); frame(); ask(w[1], &v); } if (fabs(v - to) > tol) verdict(false, "%s stays at %g, wanted %g", w[1], v, to); }
    else if (IS("switch", 3)) { /* a button that turns something on and off: pressed only when it is not yet so */ Cmd *c = command_of(w[3]); if (!c || !ask(w[1], &v)) { verdict(false, "switch: %s or %s is missing", w[1], w[3]); return true; } if (fabs(v - num(w, n, 2, 1)) > 0.5) { cmd_once(c); fly(1); } }
    else if (IS("expect", 3)) { if (!ask(w[1], &v)) verdict(false, "there is no value %s", w[1]); else verdict(v >= num(w, n, 2, 0) && v <= num(w, n, 3, 0), "%s is %.6g, wanted %s to %s%s%s", w[1], v, w[2], w[3], n > 4 ? ": " : "", n > 4 ? words_after(rest, 3) : ""); }
    else if (IS("until", 5)) { double end = sim_time + num(w, n, 5, 60), t0 = sim_time; if (!ask(w[1], &v)) { verdict(false, "there is no value %s", w[1]); return true; } while (sim_time < end && !late() && !(v >= num(w, n, 2, 0) && v <= num(w, n, 3, 0))) { frame(); ask(w[1], &v); } if (!late()) verdict(sim_time < end, "%s is %.6g after %.0f s, wanted %s to %s within %s s%s%s", w[1], v, sim_time - t0, w[2], w[3], w[5], n > 6 ? ": " : "", n > 6 ? words_after(rest, 5) : ""); }
    else if (IS("show", 1)) { char s[900] = ""; size_t k = 0; for (i = 1; i < n; ++i) { if (ask(w[i], &v)) k += (size_t)snprintf(s + k, sizeof s - k, "%s %.5g  ", w[i], v); else k += (size_t)snprintf(s + k, sizeof s - k, "%s ?  ", w[i]); if (k > sizeof s - 80) break; } note("%s", s); }
    else if (IS("trace", 1)) { traced = ref_find(w[1]); trace_left = (int)num(w, n, 2, 20); if (!traced) verdict(false, "there is no value %s", w[1]); }
    else if (IS("watch", 1)) { for (i = 1; i < n && nwatched < COUNT(watched); ++i) snprintf(watched[nwatched++], sizeof watched[0], "%s", w[i]); if (track) { fprintf(track, "from here also:"); for (i = 0; i < nwatched; ++i) fprintf(track, " %s", watched[i]); fprintf(track, "\n"); } }
    else if (IS("picture", 2)) picture(w[1], w[2]);
    else if (IS("runway", 2)) {   /* standing at another airport it would be below or above the new ground */
        const bool moves = st.ground && strcmp(world_in_use()->airport, w[1]);
        if (!world_runway(w[1], w[2])) verdict(false, "there is no runway %s %s", w[1], w[2]); else if (moves) { world_stand(60, 0); pilot_.mode = HANDS_OFF; }
    }
    else if (IS("stand", 2)) { world_stand(num(w, n, 1, 0), num(w, n, 2, 0)); pilot_.mode = HANDS_OFF; }
    else if (IS("cold", 0)) { world_defaults(); }
    else if (IS("place", 3)) { bool clean = !strcmp(w[n - 1], "clean"); world_place(num(w, n, 1, 0), num(w, n, 2, 0), num(w, n, 3, 0), n - clean > 4 ? num(w, n, 4, 0) : 0, clean); if (st.alpha > 11) note("placed too slowly: the angle of attack is %.1f degrees, alpha floor answers from about 12 on", st.alpha); }
    else if (IS("new_flight", 0)) { plug_tell(-1, XPLM_MSG_AIRPORT_LOADED, NULL); plug_tell(-1, XPLM_MSG_SCENERY_LOADED, NULL); }
    else if (IS("levers", 1)) { pilot_.lever_to = num(w, n, 1, 0); pilot_.lever_rate = 45 / num(w, n, 2, 2); pilot_.levers = true; }
    else if (IS("hands", 1)) { pilot_.mode = !strcmp(w[1], "off") ? HANDS_OFF : !strcmp(w[1], "runway") ? HANDS_ROLL : !strcmp(w[1], "fly") ? HANDS_FLY : !strcmp(w[1], "land") ? HANDS_LAND : HANDS_STICK; pilot_.a = num(w, n, 2, 0); pilot_.b = num(w, n, 3, 0); if (pilot_.mode == HANDS_STICK) { hands.pitch = num(w, n, 1, 0); hands.roll = num(w, n, 2, 0); hands.yaw = num(w, n, 3, 0); hands.tiller = num(w, n, 4, 0); hands.brake_l = hands.brake_r = num(w, n, 5, 0); } }
    else if (IS("taxi", 3)) { double end; pilot_.mode = HANDS_TAXI; pilot_.a = num(w, n, 1, 0); pilot_.b = num(w, n, 2, 0); pilot_.kt = num(w, n, 3, 0); end = sim_time + num(w, n, 4, 300); while (sim_time < end && !late() && hypot(pilot_.a - st.along, pilot_.b - st.across) > 12) frame(); if (!late()) verdict(sim_time < end, "taxi to %s %s: at %.0f %.0f, %.0f kt", w[1], w[2], st.along, st.across, st.gs); pilot_.mode = HANDS_STICK; hands.brake_l = hands.brake_r = 0; levers_put(0); }
    else if (IS("wind", 2)) world_wind(num(w, n, 1, 0), num(w, n, 2, 0), num(w, n, 3, 0));
    else if (IS("air", 2)) world_air(num(w, n, 1, 1013), num(w, n, 2, 15));
    else if (IS("clock", 1)) world_clock(num(w, n, 1, 12), (int)num(w, n, 2, 0));
    else if (IS("pause", 1)) world_pause(!strcmp(w[1], "on"));
    else if (IS("replay", 1)) { if (!strcmp(w[1], "end")) world_replay_end(); else world_replay(num(w, n, 1, 10)); }
    else if (IS("speed", 1)) sim_speed = num(w, n, 1, 1);
    else if (IS("view", 1)) world_view(!strcmp(w[1], "outside") ? 1017 : 1026);
    else if (IS("engine", 2)) world_fail_engine((int)num(w, n, 1, 1) - 1, !strcmp(w[2], "fails"));
    else if (IS("touch", 3)) { if (!touch(w[1], (int)num(w, n, 2, 0), (int)num(w, n, 3, 0), (int)num(w, n, 4, 0))) verdict(false, "no screen %s", w[1]); fly(0.4); }
    else if (IS("mfd", 2)) { if (!mfd(num(w, n, 1, 0), num(w, n, 2, 0), words_after(rest, 2))) verdict(false, "the captain's MFD or its keyboard is missing"); }
    else if (IS("wheel", 4)) { if (!wheel(w[1], (int)num(w, n, 2, 0), (int)num(w, n, 3, 0), (int)num(w, n, 4, 1))) verdict(false, "no wheel on %s", w[1]); fly(0.1); }
    else if (IS("keys", 1)) { const char *k; for (k = rest; *k; ++k) { type_key(*k, 0, toupper(*k)); fly(0.1); } }
    else if (IS("helper", 1)) {   /* a busy Mac lets it stand still for a while, or it crashes */
        int pid[16], k = children(pid, 16); bool dies = !strcmp(w[1], "dies");
        for (i = 0; i < k; ++i) kill(pid[i], dies ? SIGKILL : SIGSTOP);
        if (dies) helpers_seen = 0; else { in_real_time(num(w, n, 2, 2)); for (i = 0; i < k; ++i) kill(pid[i], SIGCONT); }
    }
    else if (IS("again", 0)) { note("the aircraft is loaded again"); aircraft_unload(); fly(0.3); aircraft_load(); plug_tell(-1, XPLM_MSG_AIRPORT_LOADED, NULL); plug_tell(-1, XPLM_MSG_SCENERY_LOADED, NULL); }
    else if (IS("plugin", 2)) { for (i = 0; i < npaths; ++i) if (ours[i] && !strcmp(plug_name(ours[i]), w[1])) { if (!strcmp(w[2], "off")) plug_disable(ours[i]); else plug_enable(ours[i]); } }
    else if (IS("computer", 1)) { static const char *const what[] = {"sound_device", "no_sound", "vr", "stick"}; for (i = 0; i < COUNT(what) && strcmp(w[1], what[i]); ++i) { } if (i == COUNT(what)) return false; computer(i); }
    else if (IS("press_all", 0)) press_all();
    else if (IS("fail_all", 1)) fail_all(num(w, n, 1, 2), n > 2 ? w[2] : "");
    else if (IS("traffic", 1)) world_traffic((int)num(w, n, 1, 0));
    else if (IS("random", 2)) random_run(num(w, n, 1, 10), !strcmp(w[2], "seed") ? seed_ : (unsigned)num(w, n, 2, 1), n > 3 && !strcmp(w[3], "all"));
    else if (IS("real_time", 1)) { if (!strcmp(w[1], "on") || !strcmp(w[1], "off")) real_time = !strcmp(w[1], "on"); else in_real_time(num(w, n, 1, 1)); }
    else if (IS("draw_every", 1)) gl_draw_every = (int)limit(num(w, n, 1, 1), 1, 1000);
    else if (IS("values", 1)) values_write(w[1], n > 2 ? w[2] : "");
    else if (IS("track", 1)) { track_step = 1 / limit(num(w, n, 1, 1), 0.01, 240) - 1e-6; track_at = 0; }
    else if (IS("rate", 1)) { rate_dt = 1 / limit(num(w, n, 1, 30), 5, 240); uneven = limit(num(w, n, 2, 0) / 100, 0, 0.9); }
    else if (IS("include", 1)) script(w[1]);
    else return false;
#undef IS
    return true;
}
static void script(const char *path)
{
    char p[1300], *text, *next, *l; long size; FILE *f; const char *was = script_name; int at = script_line;
    snprintf(p, sizeof p, "%s", path); if (access(p, R_OK)) snprintf(p, sizeof p, "%sscripts/%s", root, path);
    if (!(f = fopen(p, "r"))) { verdict(false, "cannot read the script %s", path); return; }
    fseek(f, 0, SEEK_END); size = ftell(f); rewind(f); next = text = calloc(1, (size_t)size + 1); fread(text, 1, (size_t)size, f); fclose(f);   /* all at once: somebody may edit it while it is flown */
    script_name = path; script_line = 0;
    while ((l = strsep(&next, "\n"))) {
        char line[2400], copy[2400], *w[40], *q, *rest = line; int n = 0;
        ++script_line; if (snprintf(line, sizeof line, "%s", l) >= (int)sizeof line) verdict(false, "the line is too long"); line[strcspn(line, "#\r")] = 0; memcpy(copy, line, sizeof copy);
        for (q = strtok(copy, " \t"); q && n < COUNT(w); q = strtok(NULL, " \t")) w[n++] = q;
        if (q) verdict(false, "more than %d words in the line", COUNT(w));
        if (!n) continue;
        if (late()) break;
        while (isspace((unsigned char)*rest)) ++rest;
        while (*rest && !isspace((unsigned char)*rest)) ++rest;
        while (isspace((unsigned char)*rest)) ++rest;
        if (!order(w, n, rest)) verdict(false, "not understood: %s", line);
    }
    free(text); script_name = was; script_line = at;
}

/* ---- the report ---- */
static void report(const char *end)
{
    char p[1300]; FILE *f; int i; double sum = 0;
    memory_verdict(); snprintf(p, sizeof p, "%s/faults.jsonl", out); if ((f = fopen(p, "w"))) { faults_write(f); fclose(f); }
    snprintf(p, sizeof p, "%s/quiet_values.txt", out); if ((f = fopen(p, "w"))) { world_quiet(f); fclose(f); }
    snprintf(p, sizeof p, "%s/never_found.txt", out); if ((f = fopen(p, "w"))) { for (i = 0; i < ref_count; ++i) if (refs[i].seeker && !refs[i].types) fprintf(f, "%s %s\n", plug_name(refs[i].seeker), refs[i].name); fclose(f); }
    snprintf(p, sizeof p, "%s/sounds.txt", out); if ((f = fopen(p, "w"))) { sounds_list(f); fclose(f); }
    snprintf(p, sizeof p, "%s/memory.txt", out); if ((f = fopen(p, "w"))) { for (i = 0; i < nmem; ++i) fprintf(f, "%.0f %.0f %.1f %.1f %.1f %.1f %ld\n", mem[i].t, mem[i].real, mem[i].host, mem[i].helpers, mem[i].pages, mem[i].cpu, mem[i].log); fclose(f); }
    note("==== %s after %.0f s of simulator time, %ld frames", end, sim_time, frame_no);
    note("script: %d passed, %d failed; %d kinds of faults; %d crashes of the aircraft; %ld sounds", passed, failed, fault_count(NULL), crashes, sounds_started());
    note("processor time of a frame in ms   mean    99 %%   worst  (at)     longest call");
    for (i = FIRST_PLUGIN; i < plugs; ++i) if (plug[i].frames > 30) { const Plug *q = &plug[i]; double m = (double)q->total_ns / 1e6 / (double)q->frames; sum += (double)q->total_ns / 1e6 / (double)frame_no; note("  %-24s %10.3f %7.2f %7.1f (%.0f s)  %.1f %s; %ld calls, log %ld lines %ld bytes", q->file, m, plug_percentile(q, 0.99), (double)q->worst_ns / 1e6, q->worst_t, (double)q->worst_call_ns / 1e6, q->worst_call, q->calls, q->log_lines, q->log_bytes); }
    note("  together %.3f ms", sum);
}
static void stopped(int sig)
{   /* not safe in the sense of POSIX, but the last chance to say who it was */
    void *a[64]; int n = backtrace(a, 64), i; char t[64]; Dl_info in;
    signal(sig, SIG_DFL); snprintf(t, sizeof t, "%s", sig == SIGUSR1 ? "HANGS" : strsignal(sig));
    printf("\nbench: %s in %s (last value asked for: %s), %s\n", t, pthread_main_np() ? doing : "a thread of its own", last_ref ? last_ref->name : "none", script_name);
    for (i = 0; i < n; ++i) if (dladdr(a[i], &in)) { const char *b = strrchr(in.dli_fname, '/'); printf("  %s +0x%lx %s\n", b ? b + 1 : in.dli_fname, (unsigned long)((uintptr_t)a[i] - (uintptr_t)in.dli_fbase), in.dli_sname ? in.dli_sname : ""); }
    fflush(stdout); fault(cur_plug, sig == SIGUSR1 ? "hang" : "crash", doing, "signal %d at line %d of %s", sig, script_line, script_name);
    report(sig == SIGUSR1 ? "HUNG" : "CRASHED"); fflush(NULL); _exit(3);
}
static void *watch(void *unused)
{
    long last = -1; int still = 0; (void)unused;
    for (;;) { sleep(5); { long now = atomic_load(&beat); still = now == last ? still + 5 : 0; last = now; } if (still >= hang_s) { pthread_kill(main_thread, SIGUSR1); return NULL; } }
}

int bench_main(int argc, char **argv);
__attribute__((visibility("default"))) int bench_main(int argc, char **argv)
{
    const char *only = NULL, *skip = NULL, *file = NULL, *acf = "Aircraft/A380X/A380X-XP12.acf"; char p[2200], exe[1100]; uint32_t len = sizeof exe; int i, pid[16]; stack_t alt = {0}; struct sigaction sa = {0}; pthread_t t; double hours = 12; extern int _NSGetExecutablePath(char *, uint32_t *); static char stack[1 << 17]; bool turned = false, early = false; const char *running = NULL;
    static const int bad[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGUSR1};
    setvbuf(stdout, NULL, _IOLBF, 0); main_thread = pthread_self();
    unsetenv("DYLD_INSERT_LIBRARIES");   /* what main.c put in front is for this program, not for the display helper */
    _NSGetExecutablePath(exe, &len); if (!realpath(exe, root)) return 4;
    for (i = 0; i < 4; ++i) *strrchr(root, '/') = 0;   /* bench, MacOS, Contents, Bench.app */
    strcat(root, "/"); snprintf(out, sizeof out, "%sreport", root);
    for (i = 1; i < argc; ++i) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : "";
        if (!strcmp(a, "--script")) { file = v; ++i; } else if (!strcmp(a, "--only")) { only = v; ++i; } else if (!strcmp(a, "--skip")) { skip = v; ++i; } else if (!strcmp(a, "--acf")) { acf = v; ++i; }
        else if (!strcmp(a, "--plugin") && npaths < COUNT(paths)) { if (!realpath(v, paths[npaths++])) { fprintf(stderr, "no file %s\n", v); return 4; } ++i; } else if (!strcmp(a, "--out")) { snprintf(out, sizeof out, "%s", v); ++i; }
        else if (!strcmp(a, "--talk")) talk = true; else if (!strcmp(a, "--clock")) note("the watchdogs of the plugins see the clock"); else if (!strcmp(a, "--guard")) { note("with guard malloc"); slow_ms = 1000; } else if (!strcmp(a, "--real-time")) real_time = true; else if (!strcmp(a, "--hour")) { hours = atof(v); ++i; } else if (!strcmp(a, "--hang")) { hang_s = atoi(v); ++i; } else if (!strcmp(a, "--seed")) { seed_ = (unsigned)atoi(v); ++i; } else if (!strcmp(a, "--seconds")) { stop_at = clock_now() + atof(v); ++i; } else if (!strcmp(a, "--rate")) { rate_dt = 1 / limit(atof(v), 5, 240); ++i; } else if (!strcmp(a, "--uneven")) { uneven = limit(atof(v) / 100, 0, 0.9); ++i; } else if (!strcmp(a, "--turned")) turned = true; else if (!strcmp(a, "--running")) { running = v; ++i; } else if (!strcmp(a, "--early")) early = true; else if (!strcmp(a, "--variation-east")) variation_sign = 1; else { fprintf(stderr, "unknown word %s\n", a); return 4; }
    }
    snprintf(aircraft, sizeof aircraft, "%s", acf); mkdir(out, 0755);
    snprintf(p, sizeof p, "%s/run.txt", out); run_txt = fopen(p, "w"); snprintf(p, sizeof p, "%s/acts.txt", out); acts = fopen(p, "w"); snprintf(p, sizeof p, "%sLog.txt", root); log_txt = fopen(p, "w");
    alt.ss_sp = stack; alt.ss_size = sizeof stack; sigaltstack(&alt, NULL); sa.sa_handler = stopped; sa.sa_flags = SA_ONSTACK; for (i = 0; i < COUNT(bad); ++i) sigaction(bad[i], &sa, NULL);
    signal(SIGPIPE, SIG_IGN); pthread_create(&t, NULL, watch, NULL);
    if (chdir(root)) return 4;   /* X-Plane works in its own folder */
    snprintf(p, sizeof p, "%sResources/plugins/DataRefs.txt", root); refs_read_list(p); snprintf(p, sizeof p, "%sResources/plugins/Commands.txt", root); cmds_read_list(p);
    nav_load("lists/earth_nav.dat", "lists/earth_fix.dat", "lists/airports.txt");
    if (!world_start("lists/runways.txt", hours)) { fprintf(stderr, "bench: no runways\n"); return 4; }
    if (!gl_start(2048, 2048)) { fprintf(stderr, "bench: no OpenGL context\n"); return 4; }
    model_names("lists/model.txt", true); world_runway("EDDM", "26L"); world_defaults(); world_stand(60, 0);
    if (!npaths) find_plugins(only, skip);
    if (turned) plugins_turn_round();
    note("%d values, %d commands of X-Plane, %d navaids; memory %.0f MB", ref_count, cmd_count, nav_count(), memory_mb(getpid()));
    aircraft_load();
    if (running && !strcmp(running, "air")) { engines_run(); world_place(10, 3000, 190, 0, true); }
    plug_tell(-1, XPLM_MSG_AIRPORT_LOADED, NULL); plug_tell(-1, XPLM_MSG_SCENERY_LOADED, NULL);
    if (running && strcmp(running, "air")) { frame(); frame(); engines_run(); }   /* on the ground they come a frame or two after the message */
    if (!early) fly(2);
    look_at_processes(); model_names("lists/model.txt", false);
    note("%d values and %d commands with the plugins; memory %.0f MB; %d helper processes", ref_count, cmd_count, memory_mb(getpid()), children(pid, 16));
    ours_write(); if (file) script(file);
    plug_tell(-1, XPLM_MSG_WILL_WRITE_PREFS, NULL); aircraft_unload(); fly(0.2);
    for (i = 0; i < cmd_count; ++i) if (cmds[i].held) fault(0, "command not balanced", cmds[i].name, "still held when all plugins are gone");
    for (i = 0; i < 40 && children(pid, 16); ++i) usleep(100000);
    for (i = children(pid, 16); i-- > 0;) { fault(0, "helper stays", "display helper", "process %d still runs 4 s after the plugins were stopped", pid[i]); kill(pid[i], SIGTERM); }
    report(late() ? "the time was over: the run ended early" : "the run ended"); if (log_txt) fclose(log_txt);
    return failed || fault_count("crash") ? 1 : late() ? 5 : 0;
}
