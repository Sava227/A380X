/* SPDX-License-Identifier: GPL-3.0-or-later
 * Stand-in of X-Plane's plugin library, part 1: plugins, values, commands, flight loops, messages, menus, paths,
 * objects, probes, navigation data, weather, sounds, camera. It follows the comments of the SDK's headers and is
 * stricter than X-Plane: whatever the SDK forbids or leaves open is written down as a fault of the caller. */
#include "bench.h"
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>

#define API(T, name, ...) __attribute__((visibility("default"))) T name(__VA_ARGS__)
/* The caller: the plugin whose file holds the return address; its own threads are caught here as well. */
#define WHO(fn) const int who = caller(fn, __builtin_return_address(0)); (void)who
#define MANY 65536
#define HASH 32768

Plug plug[PLUGS]; int plugs = FIRST_PLUGIN, cur_plug = 0;
char doing[256] = "starting"; int drawing, in_loop_phase = -1, depth;
double wall, sim_time, frame_dt = 1 / 30.0; long frame_no;
char root[1024], aircraft[1024]; FILE *log_txt; long log_txt_bytes; bool talk;
static uint64_t unfair_ns;   /* time in slow searches of the stand-in itself: not the plugin's */

uint64_t cpu_ns(void) { return clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID); }
static void cut(char *out, size_t n, const char *s) { snprintf(out, n, "%s", s ? s : ""); }
/* Names and tables that live as long as the bench, in large blocks: with the system's guard malloc every block of its
 * own costs 32 KB, and there are half a million of them. */
static void *keep(size_t n)
{
    static char *block; static size_t left; void *p; n = (n + 15) & ~(size_t)15;
    if (n > left) { left = n > 1 << 20 ? n : 1 << 20; block = calloc(1, left); if (!block) { fprintf(stderr, "bench: no memory\n"); exit(4); } }
    p = block; block += n; left -= n;
    return p;
}
static char *keep_text(const char *s) { size_t n = strlen(s) + 1; return memcpy(keep(n), s, n); }

/* ---- faults ---- */
typedef struct { char kind[40], what[220], first[420], during[120]; int who; long count; double t0, t1; } Fault;
static Fault faults[4096]; static int nfaults; static pthread_mutex_t fault_lock = PTHREAD_MUTEX_INITIALIZER;
const char *plug_name(int who) { return who > 0 && who < PLUGS && plug[who].file[0] ? plug[who].file : who == 0 ? "bench" : "?"; }
void fault(int who, const char *kind, const char *what, const char *detail, ...)
{
    int i; va_list a;
    pthread_mutex_lock(&fault_lock);
    for (i = 0; i < nfaults; ++i) if (!strcmp(faults[i].kind, kind) && !strcmp(faults[i].what, what) && !strcmp(plug_name(faults[i].who), plug_name(who))) break;
    if (i < COUNT(faults)) {
        Fault *f = &faults[i];
        if (i == nfaults) {
            ++nfaults; f->who = who; f->t0 = wall; cut(f->kind, sizeof f->kind, kind); cut(f->what, sizeof f->what, what); cut(f->during, sizeof f->during, doing);
            va_start(a, detail); vsnprintf(f->first, sizeof f->first, detail, a); va_end(a);
            if (talk) printf("%9.2f  FAULT %s: %s: %s (%s) while %s\n", wall, plug_name(who), kind, what, f->first, doing);
        }
        ++f->count; f->t1 = wall;
    }
    pthread_mutex_unlock(&fault_lock);
}
int fault_count(const char *kind) { int i, n = 0; for (i = 0; i < nfaults; ++i) n += !kind || !strcmp(faults[i].kind, kind); return n; }
static void json_text(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; ++s) { unsigned char c = (unsigned char)*s; if (c == '"' || c == '\\') fprintf(f, "\\%c", c); else if (c < 32) fprintf(f, "\\u%04x", c); else fputc(c, f); }
    fputc('"', f);
}
void faults_write(FILE *f)
{
    int i;
    for (i = 0; i < nfaults; ++i) {
        Fault *q = &faults[i];
        fprintf(f, "{\"plugin\": "); json_text(f, plug_name(q->who)); fprintf(f, ", \"kind\": "); json_text(f, q->kind); fprintf(f, ", \"what\": "); json_text(f, q->what);
        fprintf(f, ", \"first\": "); json_text(f, q->first); fprintf(f, ", \"during\": "); json_text(f, q->during); fprintf(f, ", \"count\": %ld, \"from\": %.2f, \"to\": %.2f}\n", q->count, q->t0, q->t1);
    }
}

/* ---- the plugins ---- */
int plug_of_address(const void *address)
{
    int i; uintptr_t a = (uintptr_t)address;
    for (i = plugs - 1; i >= FIRST_PLUGIN; --i) if (plug[i].loaded && a >= plug[i].lo && a < plug[i].hi) return i;
    return 0;
}
static int caller(const char *fn, const void *address)
{
    int who = plug_of_address(address);
    if (!who) who = cur_plug;
    if (!pthread_main_np()) fault(who, "wrong thread", fn, "X-Plane's library is not made for calls from a plugin's own thread");
    ++plug[who].calls;
    return who;
}
static const char *visiting = "";   /* the innermost of their functions that runs now */
static bool in_a_value(void) { return !strcmp(visiting, "a value's function"); }
Visit visit(int who, const char *what)
{
    Visit v = {cur_plug, depth, 0, what, visiting};
    cur_plug = who; ++depth; visiting = what;
    snprintf(doing, sizeof doing, "%s: %s", plug_name(who), what);
    if (depth == 1) { unfair_ns = 0; v.t0 = cpu_ns(); }
    return v;
}
void leave(Visit v)
{
    if (depth == 1) {
        uint64_t ns = cpu_ns() - v.t0; Plug *p = &plug[cur_plug];
        ns = ns > unfair_ns ? ns - unfair_ns : 0; p->frame_ns += ns;
        if (ns > p->frame_call_ns) { p->frame_call_ns = ns; cut(p->frame_call, sizeof p->frame_call, v.what); }
        if (ns > p->worst_call_ns) { p->worst_call_ns = ns; p->worst_call_t = wall; cut(p->worst_call, sizeof p->worst_call, v.what); }
        cut(doing, sizeof doing, "between the plugins");
    }
    cur_plug = v.before; depth = v.depth; visiting = v.around;
}
static size_t image_size(const void *base)
{
    const struct mach_header_64 *h = base; const uint8_t *p = (const uint8_t *)(h + 1); uint32_t i; uintptr_t lo = UINTPTR_MAX, hi = 0;
    for (i = 0; i < h->ncmds; ++i) {
        const struct load_command *c = (const void *)p;
        if (c->cmd == LC_SEGMENT_64) { const struct segment_command_64 *s = (const void *)p; if (s->vmsize && strcmp(s->segname, "__PAGEZERO")) { if (s->vmaddr < lo) lo = s->vmaddr; if (s->vmaddr + s->vmsize > hi) hi = s->vmaddr + s->vmsize; } }
        p += c->cmdsize;
    }
    return hi > lo ? hi - lo : 0;
}
static void *symbol(Plug *p, const char *name)
{
    void *s = dlsym(p->dl, name);
    if (!s) fault((int)(p - plug), "bad plugin file", name, "the function is missing: X-Plane does not load this file");
    return s;
}
int plug_load(const char *path)
{
    Plug *p = &plug[plugs]; Dl_info in; const char *b = strrchr(path, '/'); int id = plugs;
    if (plugs >= PLUGS) { fprintf(stderr, "too many plugins\n"); return 0; }
    memset(p, 0, sizeof *p); cut(p->path, sizeof p->path, path); cut(p->file, sizeof p->file, b ? b + 1 : path);
    if ((b = strrchr(p->file, '.'))) p->file[b - p->file] = 0;
    snprintf(doing, sizeof doing, "loading %s", p->file);
    p->dl = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!p->dl) { fault(id, "bad plugin file", p->file, "%s", dlerror()); ++plugs; return 0; }
    *(void **)&p->start = symbol(p, "XPluginStart"); *(void **)&p->stop = symbol(p, "XPluginStop"); *(void **)&p->enable = symbol(p, "XPluginEnable");
    *(void **)&p->disable = symbol(p, "XPluginDisable"); *(void **)&p->message = symbol(p, "XPluginReceiveMessage");
    if (!p->start || !p->stop || !p->enable || !p->disable || !p->message) { dlclose(p->dl); p->dl = NULL; ++plugs; return 0; }
    if (dladdr(*(void **)&p->start, &in)) { p->lo = (uintptr_t)in.dli_fbase; p->hi = p->lo + image_size(in.dli_fbase); }
    p->loaded = true; ++plugs;
    return id;
}
static bool ended(const char *s, size_t n) { return memchr(s, 0, n) != NULL; }
bool plug_start(int id)
{
    Plug *p = &plug[id]; char n[256 + 64], s[256 + 64], d[256 + 64]; int ok; Visit v;
    memset(n, 0x7e, sizeof n); memset(s, 0x7e, sizeof s); memset(d, 0x7e, sizeof d);   /* the plugin has to fill them in */
    v = visit(id, "XPluginStart"); ok = p->start(n, s, d); leave(v);
    if (!ended(n, 256) || !ended(s, 256) || !ended(d, 256)) { fault(id, "bad argument", "XPluginStart", "name, signature or description is longer than 256 characters or was not given"); n[255] = s[255] = d[255] = 0; }
    cut(p->name, sizeof p->name, n); cut(p->sig, sizeof p->sig, s); cut(p->desc, sizeof p->desc, d);
    if (!ok) { fault(id, "refused to start", p->name, "XPluginStart returned 0"); left_behind(id); return false; }
    p->started = true;
    return true;
}
bool plug_enable(int id)
{
    Plug *p = &plug[id]; int ok; Visit v;
    if (!p->started || p->enabled) return p->enabled;
    v = visit(id, "XPluginEnable"); ok = p->enable(); leave(v);
    if (!ok) fault(id, "refused to run", p->name, "XPluginEnable returned 0");
    p->enabled_at = wall; return p->enabled = ok != 0;
}
void plug_disable(int id) { Visit v; if (!plug[id].enabled) return; v = visit(id, "XPluginDisable"); plug[id].disable(); leave(v); plug[id].enabled = false; }
void plug_stop(int id) { Visit v; if (!plug[id].started) return; v = visit(id, "XPluginStop"); plug[id].stop(); leave(v); plug[id].started = false; left_behind(id); }
void plug_unload(int id)
{
    Plug *p = &plug[id]; uint32_t i;
    if (!p->dl) return;
    snprintf(doing, sizeof doing, "unloading %s", p->file);
    dlclose(p->dl); p->dl = NULL; p->loaded = false;
    for (i = 0; i < (uint32_t)ref_count; ++i) if (refs[i].writer == id) refs[i].writer = 0;   /* its successor may start in the same frame */
    for (i = 0; i < _dyld_image_count(); ++i) if ((uintptr_t)_dyld_get_image_header(i) == p->lo) fault(id, "stays in memory", p->file, "the file is still mapped after it was unloaded: its old state meets the next start");
}
void plug_tell(int id, int message, void *param)
{
    int i;
    for (i = FIRST_PLUGIN; i < plugs; ++i) if ((id < 0 || i == id) && plug[i].enabled) { char t[64]; Visit v; snprintf(t, sizeof t, "message %d", message); v = visit(i, t); plug[i].message(cur_plug == i ? v.before : cur_plug, message, param); leave(v); }
}
/* 160 classes from 1 microsecond, 8 % apart */
void plugs_frame_end(void)
{
    int i;
    for (i = FIRST_PLUGIN; i < plugs; ++i) {
        Plug *p = &plug[i]; int b;
        if (!p->enabled) { p->frame_ns = 0; continue; }
        b = p->frame_ns < 1000 ? 0 : (int)(log((double)p->frame_ns / 1000) / log(1.08)); if (b >= COUNT(p->bins)) b = COUNT(p->bins) - 1;
        ++p->bins[b]; ++p->frames; p->total_ns += p->frame_ns;
        if (p->frame_ns > p->worst_ns) { p->worst_ns = p->frame_ns; p->worst_t = wall; }
        if ((double)p->frame_ns > slow_ms * 1e6 && wall > p->enabled_at + 10) fault(i, "slow frame", p->frame_call, "%.0f ms of processor time at %.0f s, this call %.0f ms", (double)p->frame_ns / 1e6, wall, (double)p->frame_call_ns / 1e6);
        p->frame_ns = p->frame_call_ns = 0;
    }
}
double plug_percentile(const Plug *p, double share)
{
    long n = 0, want = (long)ceil((double)p->frames * share); int b;
    for (b = 0; b < COUNT(p->bins); ++b) if ((n += p->bins[b]) >= want) break;
    return pow(1.08, b + 1) / 1000;
}
API(XPLMPluginID, XPLMGetMyID, void) { WHO("XPLMGetMyID"); return cur_plug ? cur_plug : who; }
static int nth_loaded(int n) { int i; for (i = FIRST_PLUGIN; i < plugs; ++i) if (plug[i].started && !n--) return i; return XPLM_NO_PLUGIN_ID; }
API(int, XPLMCountPlugins, void) { int n = 0; WHO("XPLMCountPlugins"); while (nth_loaded(n) != XPLM_NO_PLUGIN_ID) ++n; return n; }
API(XPLMPluginID, XPLMGetNthPlugin, int n) { WHO("XPLMGetNthPlugin"); return nth_loaded(n); }
API(XPLMPluginID, XPLMFindPluginByPath, const char *path) { int i; WHO("XPLMFindPluginByPath"); for (i = FIRST_PLUGIN; i < plugs; ++i) if (plug[i].loaded && !strcmp(plug[i].path, path)) return i; return XPLM_NO_PLUGIN_ID; }
API(XPLMPluginID, XPLMFindPluginBySignature, const char *sig) { int i; WHO("XPLMFindPluginBySignature"); for (i = FIRST_PLUGIN; i < plugs; ++i) if (plug[i].started && !strcmp(plug[i].sig, sig)) return i; return XPLM_NO_PLUGIN_ID; }
static bool known(int id) { return id >= FIRST_PLUGIN && id < plugs && plug[id].loaded; }
static void path_out(int who, const char *fn, char *out, size_t n, const char *path)
{
    if (plug[who].native_paths) { cut(out, n, path); return; }
    fault(who, "old paths", fn, "asked for a path without XPLM_USE_NATIVE_PATHS: X-Plane answers with colons");
    snprintf(out, n, "Macintosh HD%s", path); for (; *out; ++out) if (*out == '/') *out = ':';
}
API(void, XPLMGetPluginInfo, XPLMPluginID id, char *name, char *path, char *sig, char *desc)
{
    WHO("XPLMGetPluginInfo");
    if (!known(id)) { fault(who, "dead handle", "XPLMGetPluginInfo", "there is no plugin %d", id); if (name) *name = 0; if (path) *path = 0; if (sig) *sig = 0; if (desc) *desc = 0; return; }
    if (name) cut(name, 256, plug[id].name);
    if (path) path_out(who, "XPLMGetPluginInfo", path, 256, plug[id].path);
    if (sig) cut(sig, 256, plug[id].sig);
    if (desc) cut(desc, 256, plug[id].desc);
}
API(int, XPLMIsPluginEnabled, XPLMPluginID id) { WHO("XPLMIsPluginEnabled"); return known(id) && plug[id].enabled; }
API(int, XPLMEnablePlugin, XPLMPluginID id) { WHO("XPLMEnablePlugin"); return known(id) && plug_enable(id); }
API(void, XPLMDisablePlugin, XPLMPluginID id) { WHO("XPLMDisablePlugin"); if (known(id)) plug_disable(id); }
API(void, XPLMSendMessageToPlugin, XPLMPluginID id, int message, void *param)
{
    WHO("XPLMSendMessageToPlugin");
    if (id != XPLM_NO_PLUGIN_ID && !known(id)) { if (id != XPLM_PLUGIN_XPLANE) fault(who, "dead handle", "XPLMSendMessageToPlugin", "there is no plugin %d", id); return; }
    if (message >= 0 && message < 0x00FFFFFF) fault(who, "bad argument", "XPLMSendMessageToPlugin", "message %d belongs to X-Plane", message);
    plug_tell(id, message, param);
}
static const char *const features[] = {"XPLM_USE_NATIVE_PATHS", "XPLM_USE_NATIVE_WIDGET_WINDOWS", "XPLM_WANTS_REFLECTIONS", "XPLM_WANTS_DATAREF_NOTIFICATIONS"};
static int feature(const char *name) { int i; for (i = 0; i < COUNT(features); ++i) if (name && !strcmp(name, features[i])) return i; return -1; }
API(int, XPLMHasFeature, const char *name) { WHO("XPLMHasFeature"); return feature(name) >= 0; }
API(int, XPLMIsFeatureEnabled, const char *name) { WHO("XPLMIsFeatureEnabled"); if (feature(name) < 0) fault(who, "bad argument", "XPLMIsFeatureEnabled", "unknown feature %s", name ? name : "NULL"); return feature(name) == 0 ? plug[who].native_paths : feature(name) == 3 ? plug[who].wants_refs : 0; }
API(void, XPLMEnableFeature, const char *name, int on) { WHO("XPLMEnableFeature"); if (feature(name) < 0) fault(who, "bad argument", "XPLMEnableFeature", "unknown feature %s", name ? name : "NULL"); if (feature(name) == 0) plug[who].native_paths = on; if (feature(name) == 3) plug[who].wants_refs = on; }
API(void, XPLMEnumerateFeatures, XPLMFeatureEnumerator_f f, void *ref) { int i; WHO("XPLMEnumerateFeatures"); for (i = 0; i < COUNT(features); ++i) f(features[i], ref); }

/* ---- values ---- */
Ref *refs; int ref_count; static Ref *ref_hash[HASH];
static unsigned hash(const char *s) { unsigned h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h % HASH; }
Ref *ref_find(const char *name) { Ref *r; for (r = ref_hash[hash(name)]; r; r = r->next) if (!strcmp(r->name, name)) return r; return NULL; }
static Ref *ref_make(const char *name)
{
    Ref *r = ref_find(name); unsigned h = hash(name);
    if (r) return r;
    if (!refs) refs = mmap(NULL, MANY * sizeof *refs, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (ref_count == MANY) { fprintf(stderr, "too many values\n"); exit(4); }
    r = &refs[ref_count++]; r->name = keep_text(name); r->next = ref_hash[h]; ref_hash[h] = r;
    return r;
}
void refs_read_list(const char *path)
{
    char line[4096]; FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "cannot read %s\n", path); exit(4); }
    while (fgets(line, sizeof line, f)) {
        char name[512], type[64], w[16], *b; int n = 1; Ref *r;
        if (sscanf(line, "%511[^\t]\t%63[^\t]\t%15[^\t\n]", name, type, w) != 3 || strncmp(name, "sim/", 4)) continue;
        for (b = strchr(type, '['); b; b = strchr(b + 1, '[')) n *= atoi(b + 1);
        b = strchr(type, '['); if (n < 1) n = 1;
        r = ref_make(name); r->sim = r->live = true; r->writable = w[0] == 'y'; r->n = n;
        /* X-Plane's double values answer the float calls too: Laminar's camera sample reads local_x that way */
        r->types = !strncmp(type, "int", 3) ? b ? xplmType_IntArray : xplmType_Int : !strncmp(type, "float", 5) ? b ? xplmType_FloatArray : xplmType_Float : !strncmp(type, "double", 6) ? xplmType_Double | xplmType_Float : xplmType_Data;
        if (r->types == xplmType_IntArray) r->vi = keep((size_t)n * sizeof(int));
        if (r->types == xplmType_FloatArray) r->vf = keep((size_t)n * sizeof(float));
        if (r->types == xplmType_Data) r->vb = keep((size_t)n + 1);
    }
    fclose(f);
}
Ref *ref_need(const char *name) { Ref *r = ref_find(name); if (!r || !r->live) { fprintf(stderr, "bench: there is no value %s\n", name); exit(4); } return r; }
const Ref *last_ref;
#define ENTER_OWNER(r) Visit v_ = visit((r)->owner, "a value's function"); last_ref = (r)
#define LEAVE_OWNER leave(v_)
static bool awake(const Ref *r) { return r->sim || plug[r->owner].enabled || cur_plug == r->owner; }
double ref_get(Ref *r, int index)
{
    double v = 0;
    if (r->sim) {
        if (r->types & (xplmType_Double | xplmType_Float)) return r->d;
        if (r->types == xplmType_Int) return r->i;
        if (index < 0) index = 0;
        if (index >= r->n) return 0;
        return r->vf ? (double)r->vf[index] : r->vi ? r->vi[index] : r->vb ? r->vb[index] : 0;
    }
    if (!r->live || !awake(r)) return 0;
    {
        ENTER_OWNER(r);
        if (index < 0 && r->rd && r->types & xplmType_Double) v = r->rd(r->rr);
        else if (index < 0 && r->rf && r->types & xplmType_Float) v = r->rf(r->rr);
        else if (index < 0 && r->ri && r->types & xplmType_Int) v = r->ri(r->rr);
        else if (r->rvf && r->types & xplmType_FloatArray) { float f = 0; r->rvf(r->rr, &f, index < 0 ? 0 : index, 1); v = f; }
        else if (r->rvi && r->types & xplmType_IntArray) { int i = 0; r->rvi(r->rr, &i, index < 0 ? 0 : index, 1); v = i; }
        LEAVE_OWNER;
    }
    return v;
}
void ref_put(Ref *r, int index, double v)
{
    r->given = true;
    if (r->sim) {
        if (r->types & (xplmType_Double | xplmType_Float)) r->d = r->types & xplmType_Double ? v : (double)(float)v;
        else if (r->types == xplmType_Int) r->i = (int)lrint(v);
        else if (index < r->n) { if (index < 0) index = 0; if (r->vf) r->vf[index] = (float)v; else if (r->vi) r->vi[index] = (int)lrint(v); else if (r->vb) r->vb[index] = (unsigned char)lrint(v); }
        return;
    }
    if (!r->live || !awake(r)) return;
    {
        ENTER_OWNER(r);
        if (index < 0 && r->wd && r->types & xplmType_Double) r->wd(r->wr, v);
        else if (index < 0 && r->wf && r->types & xplmType_Float) r->wf(r->wr, (float)v);
        else if (index < 0 && r->wi && r->types & xplmType_Int) r->wi(r->wr, (int)lrint(v));
        else if (r->wvf && r->types & xplmType_FloatArray) { float f = (float)v; r->wvf(r->wr, &f, index < 0 ? 0 : index, 1); }
        else if (r->wvi && r->types & xplmType_IntArray) { int i = (int)lrint(v); r->wvi(r->wr, &i, index < 0 ? 0 : index, 1); }
        LEAVE_OWNER;
    }
}
static Ref *indexed(const char *name, int *index)
{
    char n[512], *b; cut(n, sizeof n, name); *index = -1;
    if ((b = strchr(n, '['))) { *index = atoi(b + 1); *b = 0; }
    return ref_need(n);
}
double get(const char *name) { int i; Ref *r = indexed(name, &i); return ref_get(r, i); }
void put(const char *name, double v) { int i; Ref *r = indexed(name, &i); ref_put(r, i, v); }
void put_text(const char *name, const char *text) { Ref *r = ref_need(name); r->given = true; if (r->vb) { memset(r->vb, 0, (size_t)r->n); cut((char *)r->vb, (size_t)r->n, text); } }
/* Every value the plugins offer is read once a frame, as X-Plane's cockpit objects do. */
static void check_number(Ref *r, double v, int index)
{
    char n[300]; if (index < 0) cut(n, sizeof n, r->name); else snprintf(n, sizeof n, "%s[%d]", r->name, index);
    if (!isfinite(v)) fault(r->owner, r->shown ? "not a number" : "no number for others", n, "the plugin's own value reads %f%s", v, r->shown ? " and an object or a sound of the aircraft uses it" : "");
    else if (fabs(v) > (strncmp(n, "a380x/fbw/L/", 12) ? 1e10 : 9.1e15)) fault(r->owner, "absurd value", n, "the plugin's own value reads %g", v);   /* FlyByWire's variables are also words of 32 + 2 bits and masks of 53 */
}
void refs_check(void)
{   /* what the aircraft's objects show in every frame, the rest in turn */
    int i, k, who = 0; Visit v = {0}; static float f[4096]; static int iv[4096];
    for (i = 0; i < ref_count; ++i) {
        Ref *r = &refs[i];
        if (r->sim || !r->live || !plug[r->owner].enabled || (!r->shown && (i + frame_no) % 15)) continue;
        if (r->owner != who) { if (who) leave(v); who = r->owner; v = visit(who, "a value's function"); }   /* one visit for all of them: the clock is expensive */
        last_ref = r;
        if (r->types & xplmType_Float && r->rf) check_number(r, r->rf(r->rr), -1);
        if (r->types & xplmType_Double && r->rd) check_number(r, r->rd(r->rr), -1);
        if (r->types & xplmType_Int && r->ri) (void)r->ri(r->rr);
        if (r->types & xplmType_FloatArray && r->rvf) { int n = r->rvf(r->rr, NULL, 0, 0), got; if (n > 4096) n = 4096; if (n > 0) { got = r->rvf(r->rr, f, 0, n); for (k = 0; k < got && k < n; ++k) check_number(r, f[k], k); } }
        if (r->types & xplmType_IntArray && r->rvi) { int n = r->rvi(r->rr, NULL, 0, 0); if (n > 4096) n = 4096; if (n > 0) r->rvi(r->rr, iv, 0, n); }
    }
    if (who) leave(v);
}
const Ref *traced; int trace_left;   /* the script order "trace": who touches this value, and what is in it */
static Ref *any_ref(int who, const char *fn, XPLMDataRef h)
{
    Ref *r = h; ptrdiff_t o = (char *)h - (char *)refs;
    if (!h) { fault(who, "empty handle", fn, "a value that was never found is used"); return NULL; }
    if (o < 0 || o >= (ptrdiff_t)(ref_count * sizeof(Ref)) || o % (ptrdiff_t)sizeof(Ref)) { fault(who, "dead handle", fn, "this is no value of X-Plane: %p", h); return NULL; }
    if (r == traced && trace_left > 0) { --trace_left; printf("%8.2f  %s %s: %s, now %g\n", wall, plug_name(who), fn, r->name, ref_get(r, -1)); }
    return r;
}
/* Between "start" and "enable" a plugin's values exist, with their types, but reading gives 0 and writing does nothing. When the owner has
 * gone the handle stays good, reads 0, and works again as soon as somebody offers the value again. */
static Ref *handle(int who, const char *fn, XPLMDataRef h) { Ref *r = any_ref(who, fn, h); return r && r->live && awake(r) ? r : NULL; }
static bool typed(int who, const char *fn, const Ref *r, int type)
{
    if (r->types & type) return true;
    fault(who, "wrong type", r->name, "%s, but the value has type %d%s", fn, r->types, r->sim ? "" : " (a plugin's)");
    return false;
}
static bool allowed(int who, const char *fn, Ref *r, double v)
{
    if (!isfinite(v)) { fault(who, "not a number", r->name, "%s writes %f", fn, v); return false; }
    if (fabs(v) > 1e10) fault(who, "absurd value", r->name, "%s writes %g", fn, v);
    if (!r->writable) { fault(who, "read-only value written", r->name, "%s writes %g, X-Plane ignores it", fn, v); return false; }
    return true;
}
/* One value that two plugins write in the same frame to different numbers: only one of them can win. When they all leave, one hands back what the
 * other gave it, and then that one gives it up: that is no quarrel. Nor is one frame in which one hands it over to the other. */
bool leaving;
static void quarrel(int who, Ref *r, double before, double v)
{
    const bool apart = !leaving && r->sim && r->writer && r->writer != who && r->wrote_frame == frame_no && fabs(before - v) > 1e-4 * fmax(1, fabs(v));
    if (apart && r->quarrel_frame != frame_no) { r->quarrels = frame_no - r->quarrel_frame <= 2 ? r->quarrels + 1 : 1; r->quarrel_frame = frame_no; }
    if (apart && r->quarrels > 2) fault(who, "two writers", r->name, "%s wrote %g, then %s %g in one frame", plug_name(r->writer), before, plug_name(who), v);
    r->writer = who; r->wrote_frame = frame_no; ++r->writes;
}
API(XPLMDataRef, XPLMFindDataRef, const char *name)
{
    Ref *r; WHO("XPLMFindDataRef");
    if (!name) { fault(who, "bad argument", "XPLMFindDataRef", "the name is NULL"); return NULL; }
    r = ref_find(name);
    if (r && (r->live || r->types)) { ++r->asked; return r; }   /* the second: nobody offers it now, but somebody did */
    if (!strncmp(name, "sim/", 4)) fault(who, "unknown value", name, "X-Plane has no such value (DataRefs.txt)");
    else { r = ref_make(name); r->seeker = who; }   /* may come later, or another add-on's */
    return NULL;
}
API(int, XPLMCanWriteDataRef, XPLMDataRef h) { Ref *r; WHO("XPLMCanWriteDataRef"); r = any_ref(who, "XPLMCanWriteDataRef", h); return r && r->live ? r->writable : 0; }
API(int, XPLMIsDataRefGood, XPLMDataRef h) { WHO("XPLMIsDataRefGood"); return h && (Ref *)h >= refs && (Ref *)h < refs + ref_count && ((Ref *)h)->live; }
API(XPLMDataTypeID, XPLMGetDataRefTypes, XPLMDataRef h) { Ref *r; WHO("XPLMGetDataRefTypes"); r = any_ref(who, "XPLMGetDataRefTypes", h); return r ? r->types : 0; }
API(int, XPLMCountDataRefs, void) { WHO("XPLMCountDataRefs"); return ref_count; }
API(void, XPLMGetDataRefsByIndex, int offset, int count, XPLMDataRef *out) { int i; WHO("XPLMGetDataRefsByIndex"); for (i = 0; i < count && offset + i < ref_count; ++i) out[i] = &refs[offset + i]; }
API(void, XPLMGetDataRefInfo, XPLMDataRef h, XPLMDataRefInfo_t *out) { Ref *r; WHO("XPLMGetDataRefInfo"); r = any_ref(who, "XPLMGetDataRefInfo", h); if (r) { out->name = r->name; out->type = r->types; out->writable = r->writable; out->owner = r->owner; } }
#define GET1(fn, T, bit, own, sim_v) API(T, fn, XPLMDataRef h) { Ref *r; T v; WHO(#fn); r = handle(who, #fn, h); if (!r || !typed(who, #fn, r, bit)) return 0; ++r->reads; if (r->sim) return sim_v; if (!r->own) return 0; { ENTER_OWNER(r); v = r->own(r->rr); LEAVE_OWNER; } return v; }
#define SET1(fn, T, bit, own, store, old) API(void, fn, XPLMDataRef h, T v) { Ref *r; WHO(#fn); r = handle(who, #fn, h); if (!r || !typed(who, #fn, r, bit) || !allowed(who, #fn, r, (double)v)) return; quarrel(who, r, old, (double)v); if (r->sim) { store; return; } if (!r->own) return; { ENTER_OWNER(r); r->own(r->wr, v); LEAVE_OWNER; } }
GET1(XPLMGetDatai, int, xplmType_Int, ri, r->i)
GET1(XPLMGetDataf, float, xplmType_Float, rf, (float)r->d)
GET1(XPLMGetDatad, double, xplmType_Double, rd, r->d)
SET1(XPLMSetDatai, int, xplmType_Int, wi, r->i = v, r->i)
SET1(XPLMSetDataf, float, xplmType_Float, wf, r->d = v, r->d)
SET1(XPLMSetDatad, double, xplmType_Double, wd, r->d = v, r->d)
/* Asking for more than there is gets what there is; the count comes back. */
static int span(int who, const char *fn, const Ref *r, int offset, int max, bool write)
{
    if (offset < 0 || max < 0 || offset >= r->n || (write && offset + max > r->n)) { fault(who, "beyond the array", r->name, "%s asks for %d from %d, there are %d", fn, max, offset, r->n); if (offset < 0 || max < 0 || offset >= r->n) return 0; }
    return max < r->n - offset ? max : r->n - offset;
}
#define GETV(fn, T, bit, own, field) API(int, fn, XPLMDataRef h, T *out, int offset, int max) { Ref *r; int n; WHO(#fn); r = handle(who, #fn, h); if (!r || !typed(who, #fn, r, bit)) return 0; ++r->reads; \
    if (!r->sim) { if (!r->own) return 0; { ENTER_OWNER(r); n = r->own(r->rr, out, offset, max); LEAVE_OWNER; } return n; } if (!out) return r->n; n = span(who, #fn, r, offset, max, false); if (n > 0) memcpy(out, r->field + offset, (size_t)n * sizeof *r->field); return n; }
GETV(XPLMGetDatavi, int, xplmType_IntArray, rvi, vi)
GETV(XPLMGetDatavf, float, xplmType_FloatArray, rvf, vf)
GETV(XPLMGetDatab, void, xplmType_Data, rb, vb)
#define SETV(fn, T, bit, own, field, look) API(void, fn, XPLMDataRef h, T *in, int offset, int n) { Ref *r; int k; WHO(#fn); r = handle(who, #fn, h); if (!r || !typed(who, #fn, r, bit)) return; if (!in) { fault(who, "bad argument", #fn, "no data for %s", r->name); return; } \
    for (k = 0; k < n; ++k) if (!allowed(who, #fn, r, look)) return; ++r->writes; r->writer = who; r->wrote_frame = frame_no; \
    if (!r->sim) { if (!r->own) return; { ENTER_OWNER(r); r->own(r->wr, in, offset, n); LEAVE_OWNER; } return; } n = span(who, #fn, r, offset, n, true); if (n > 0) memcpy(r->field + offset, in, (size_t)n * sizeof *r->field); }
SETV(XPLMSetDatavi, int, xplmType_IntArray, wvi, vi, in[k])
SETV(XPLMSetDatavf, float, xplmType_FloatArray, wvf, vf, (double)in[k])
SETV(XPLMSetDatab, void, xplmType_Data, wb, vb, 0.0)
API(XPLMDataRef, XPLMRegisterDataAccessor, const char *name, XPLMDataTypeID types, int writable, XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf, XPLMGetDatad_f rd, XPLMSetDatad_f wd,
    XPLMGetDatavi_f rvi, XPLMSetDatavi_f wvi, XPLMGetDatavf_f rvf, XPLMSetDatavf_f wvf, XPLMGetDatab_f rb, XPLMSetDatab_f wb, void *rr, void *wr)
{
    Ref *r; WHO("XPLMRegisterDataAccessor");
    if (!name || !*name) { fault(who, "bad argument", "XPLMRegisterDataAccessor", "the value has no name"); return NULL; }
    if (!strncmp(name, "sim/", 4)) fault(who, "bad argument", name, "names with sim/ belong to X-Plane");
    r = ref_make(name);
    if (r->live) { fault(who, "made twice", name, "the value belongs to %s already", r->sim ? "X-Plane" : plug_name(r->owner)); return NULL; }
    if ((types & xplmType_Int && !ri) || (types & xplmType_Float && !rf) || (types & xplmType_Double && !rd) || (types & xplmType_IntArray && !rvi) || (types & xplmType_FloatArray && !rvf) || (types & xplmType_Data && !rb)) fault(who, "bad argument", name, "the value has a type without a function that reads it");
    if (writable && !wi && !wf && !wd && !wvi && !wvf && !wb) fault(who, "bad argument", name, "the value is writable but nothing takes what is written");
    r->types = types; r->writable = writable != 0; r->live = true; r->sim = false; r->owner = who; r->ri = ri; r->wi = wi; r->rf = rf; r->wf = wf; r->rd = rd; r->wd = wd; r->rvi = rvi; r->wvi = wvi; r->rvf = rvf; r->wvf = wvf; r->rb = rb; r->wb = wb; r->rr = rr; r->wr = wr;
    return r;
}
API(void, XPLMUnregisterDataAccessor, XPLMDataRef h)
{
    Ref *r; WHO("XPLMUnregisterDataAccessor");
    r = any_ref(who, "XPLMUnregisterDataAccessor", h);
    if (r && !r->live) fault(who, "dead handle", r->name, "gives back a value that nobody offers (any more)");
    else if (r && r->owner != who) fault(who, "dead handle", r->name, "gives back a value that belongs to %s", plug_name(r->owner));
    else if (r) r->live = false;
}

/* ---- commands ---- */
Cmd *cmds; int cmd_count; static Cmd *cmd_hash[HASH]; static int cmd_depth;
Cmd *cmd_find(const char *name) { Cmd *c; for (c = cmd_hash[hash(name)]; c; c = c->next) if (!strcmp(c->name, name)) return c; return NULL; }
static Cmd *cmd_make(const char *name, const char *text)
{
    Cmd *c = cmd_find(name); unsigned h = hash(name);
    if (c) return c;
    if (!cmds) cmds = mmap(NULL, MANY * sizeof *cmds, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (cmd_count == MANY) { fprintf(stderr, "too many commands\n"); exit(4); }
    c = &cmds[cmd_count++]; c->name = keep_text(name); c->text = keep_text(text ? text : ""); c->next = cmd_hash[h]; cmd_hash[h] = c;
    return c;
}
void cmds_read_list(const char *path)
{
    char line[2048]; FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "cannot read %s\n", path); exit(4); }
    while (fgets(line, sizeof line, f)) { char name[512]; if (sscanf(line, "%511s", name) == 1 && !strncmp(name, "sim/", 4)) cmd_make(name, "")->sim = true; }
    fclose(f);
}
static void cmd_run(Cmd *c, int phase)
{
    Handler h[32]; int i, n = c->n < COUNT(h) ? c->n : COUNT(h), go = 1; char t[200];
    if (cmd_depth > 12) { fault(cur_plug, "runs in circles", c->name, "a command that starts itself again and again"); return; }
    ++cmd_depth; if (n) memcpy(h, c->h, (size_t)n * sizeof *h);
    snprintf(t, sizeof t, "command %s", c->name);
    for (i = n - 1; i >= 0 && go; --i) if (h[i].before && plug[h[i].who].enabled) { Visit v = visit(h[i].who, t); go = h[i].f((XPLMCommandRef)c, phase, h[i].ref); leave(v); if (go != 0 && go != 1) fault(h[i].who, "bad argument", c->name, "the command's function returned %d instead of 0 or 1", go); }
    if (go && c->sim && !world_command(c->name, phase) && phase == xplm_CommandBegin) ++c->unknown_action;
    for (i = n - 1; i >= 0 && go; --i) if (!h[i].before && plug[h[i].who].enabled) { Visit v = visit(h[i].who, t); go = h[i].f((XPLMCommandRef)c, phase, h[i].ref); leave(v); }
    --cmd_depth;
}
void cmd_begin(Cmd *c) { ++c->pressed; ++c->held; cmd_run(c, xplm_CommandBegin); }
void cmd_end(Cmd *c) { if (c->held > 0) { --c->held; cmd_run(c, xplm_CommandEnd); } }
void cmd_once(Cmd *c) { cmd_begin(c); cmd_end(c); }
void cmds_continue(void) { int i; for (i = 0; i < cmd_count; ++i) if (cmds[i].held) cmd_run(&cmds[i], xplm_CommandContinue); }
static Cmd *command(int who, const char *fn, XPLMCommandRef h)
{
    ptrdiff_t o = (char *)h - (char *)cmds;
    if (!h) { fault(who, "empty handle", fn, "a command that was never found is used"); return NULL; }
    if (o < 0 || o >= (ptrdiff_t)(cmd_count * sizeof(Cmd)) || o % (ptrdiff_t)sizeof(Cmd)) { fault(who, "dead handle", fn, "this is no command of X-Plane: %p", h); return NULL; }
    return (Cmd *)h;
}
API(XPLMCommandRef, XPLMFindCommand, const char *name) { Cmd *c; WHO("XPLMFindCommand"); if (!name) { fault(who, "bad argument", "XPLMFindCommand", "the name is NULL"); return NULL; }
    c = cmd_find(name); if (!c && !strncmp(name, "sim/", 4)) fault(who, "unknown command", name, "X-Plane has no such command (Commands.txt)"); return c; }
API(XPLMCommandRef, XPLMCreateCommand, const char *name, const char *text)
{
    Cmd *c; WHO("XPLMCreateCommand");
    if (!name || !*name) { fault(who, "bad argument", "XPLMCreateCommand", "the command has no name"); return NULL; }
    if (!strncmp(name, "sim/", 4) && !cmd_find(name)) fault(who, "bad argument", name, "names with sim/ belong to X-Plane");
    c = cmd_make(name, text); if (!c->sim) c->owner = who;
    return c;
}
API(void, XPLMCommandBegin, XPLMCommandRef h) { Cmd *c; WHO("XPLMCommandBegin"); if ((c = command(who, "XPLMCommandBegin", h))) cmd_begin(c); }
API(void, XPLMCommandEnd, XPLMCommandRef h) { Cmd *c; WHO("XPLMCommandEnd"); if ((c = command(who, "XPLMCommandEnd", h))) { if (!c->held) fault(who, "command not balanced", c->name, "ended without a begin"); cmd_end(c); } }
API(void, XPLMCommandOnce, XPLMCommandRef h) { Cmd *c; WHO("XPLMCommandOnce"); if ((c = command(who, "XPLMCommandOnce", h))) cmd_once(c); }
API(void, XPLMRegisterCommandHandler, XPLMCommandRef h, XPLMCommandCallback_f f, int before, void *ref)
{
    Cmd *c; int i; WHO("XPLMRegisterCommandHandler");
    if (!(c = command(who, "XPLMRegisterCommandHandler", h))) return;
    if (!f) { fault(who, "bad argument", c->name, "the command's function is NULL"); return; }
    for (i = 0; i < c->n; ++i) if (c->h[i].f == f && c->h[i].ref == ref && c->h[i].before == (before != 0)) { fault(who, "made twice", c->name, "the same function is registered twice for the command"); return; }
    if (c->n == c->cap) c->h = realloc(c->h, (size_t)(c->cap = c->cap * 2 + 2) * sizeof *c->h);
    c->h[c->n++] = (Handler){f, ref, before != 0, who};
}
API(void, XPLMUnregisterCommandHandler, XPLMCommandRef h, XPLMCommandCallback_f f, int before, void *ref)
{
    Cmd *c; int i; WHO("XPLMUnregisterCommandHandler");
    if (!(c = command(who, "XPLMUnregisterCommandHandler", h))) return;
    for (i = 0; i < c->n; ++i) if (c->h[i].f == f && c->h[i].ref == ref && c->h[i].before == (before != 0)) { memmove(c->h + i, c->h + i + 1, (size_t)(c->n - i - 1) * sizeof *c->h); --c->n; return; }
    fault(who, "dead handle", c->name, "gives back a command function that is not registered");
}

/* ---- flight loops ---- */
typedef struct { bool used, created, on, by_frames, running; int who, phase; XPLMFlightLoop_f f; void *ref; double last, due; long due_frame; } Loop;
static Loop loops[1024]; static double last_dispatch; static int loop_counter;
static Loop *loop_new(int who) { int i; for (i = 0; i < COUNT(loops); ++i) if (!loops[i].used) { memset(&loops[i], 0, sizeof loops[i]); loops[i].used = true; loops[i].who = who; loops[i].last = wall; return &loops[i]; } fprintf(stderr, "too many flight loops\n"); exit(4); }
static void loop_when(Loop *l, float interval, double from) { l->on = interval != 0; l->by_frames = interval < 0; l->due = from + (double)interval; l->due_frame = frame_no + (long)ceilf(-interval); }
void loops_run(int phase)
{
    int i;
    in_loop_phase = phase;
    for (i = 0; i < COUNT(loops); ++i) {
        Loop *l = &loops[i]; float since, any, next; Visit v;
        if (!l->used || !l->on || l->phase != phase || !plug[l->who].enabled) continue;
        if (l->by_frames ? frame_no < l->due_frame : wall < l->due) continue;
        since = (float)(wall - l->last); any = (float)(wall - last_dispatch); last_dispatch = wall; l->last = wall; l->running = true;
        v = visit(l->who, phase ? "flight loop after the flight model" : "flight loop"); next = l->f(since, any, ++loop_counter, l->ref); leave(v);
        l->running = false;
        if (!l->used) continue;
        if (!isfinite(next)) { fault(l->who, "not a number", "flight loop", "the loop asks to be called again after %f s", (double)next); next = -1; }
        loop_when(l, next, wall);
    }
    in_loop_phase = -1;
}
int loops_alive(int who) { int i, n = 0; for (i = 0; i < COUNT(loops); ++i) n += loops[i].used && loops[i].who == who; return n; }
static Loop *loop_of(int who, const char *fn, XPLMFlightLoop_f f, void *ref)
{
    int i; for (i = 0; i < COUNT(loops); ++i) if (loops[i].used && !loops[i].created && loops[i].f == f && loops[i].ref == ref) return &loops[i];
    fault(who, "dead handle", fn, "this flight loop is not registered"); return NULL;
}
static Loop *loop_at(int who, const char *fn, XPLMFlightLoopID h)
{
    Loop *l = (Loop *)h; if (l >= loops && l < loops + COUNT(loops) && l->used && l->created) return l;
    fault(who, "dead handle", fn, "this flight loop does not exist (any more)"); return NULL;
}
API(float, XPLMGetElapsedTime, void) { WHO("XPLMGetElapsedTime"); return (float)wall; }
API(int, XPLMGetCycleNumber, void) { WHO("XPLMGetCycleNumber"); return (int)frame_no; }
API(void, XPLMRegisterFlightLoopCallback, XPLMFlightLoop_f f, float interval, void *ref)
{
    int i; Loop *l; WHO("XPLMRegisterFlightLoopCallback");
    for (i = 0; i < COUNT(loops); ++i) if (loops[i].used && !loops[i].created && loops[i].f == f && loops[i].ref == ref) { fault(who, "made twice", "XPLMRegisterFlightLoopCallback", "the same flight loop is registered twice"); return; }
    l = loop_new(who); l->f = f; l->ref = ref; loop_when(l, interval, wall);
}
API(void, XPLMUnregisterFlightLoopCallback, XPLMFlightLoop_f f, void *ref) { Loop *l; WHO("XPLMUnregisterFlightLoopCallback"); if ((l = loop_of(who, "XPLMUnregisterFlightLoopCallback", f, ref))) { if (l->running) fault(who, "loop changes itself", "XPLMUnregisterFlightLoopCallback", "the SDK forbids it from inside the loop"); l->used = false; } }
API(void, XPLMSetFlightLoopCallbackInterval, XPLMFlightLoop_f f, float interval, int from_now, void *ref) { Loop *l; WHO("XPLMSetFlightLoopCallbackInterval"); if ((l = loop_of(who, "XPLMSetFlightLoopCallbackInterval", f, ref))) { if (l->running) fault(who, "loop changes itself", "XPLMSetFlightLoopCallbackInterval", "the SDK forbids it from inside the loop"); loop_when(l, interval, from_now ? wall : l->last); } }
API(XPLMFlightLoopID, XPLMCreateFlightLoop, XPLMCreateFlightLoop_t *p)
{
    Loop *l; WHO("XPLMCreateFlightLoop");
    if (!p || p->structSize != (int)sizeof *p) { fault(who, "bad argument", "XPLMCreateFlightLoop", "structSize is %d instead of %d", p ? p->structSize : 0, (int)sizeof *p); return NULL; }
    if (!p->callbackFunc || p->phase < 0 || p->phase > 1) { fault(who, "bad argument", "XPLMCreateFlightLoop", "no function or phase %d", p->phase); return NULL; }
    l = loop_new(who); l->created = true; l->phase = p->phase; l->f = p->callbackFunc; l->ref = p->refcon;
    return (XPLMFlightLoopID)l;
}
API(void, XPLMDestroyFlightLoop, XPLMFlightLoopID h) { Loop *l; WHO("XPLMDestroyFlightLoop"); if ((l = loop_at(who, "XPLMDestroyFlightLoop", h))) { if (l->running) fault(who, "loop changes itself", "XPLMDestroyFlightLoop", "from inside the loop"); l->used = false; } }
API(void, XPLMScheduleFlightLoop, XPLMFlightLoopID h, float interval, int from_now) { Loop *l; WHO("XPLMScheduleFlightLoop"); if ((l = loop_at(who, "XPLMScheduleFlightLoop", h)) && !l->running) loop_when(l, interval, from_now ? wall : l->last); }

/* ---- menus ---- */
typedef struct { bool used; char name[128]; void *ref; Cmd *c; int check, on; } Item;
typedef struct { bool used; int who; char name[128]; XPLMMenuHandler_f f; void *ref; Item item[128]; int n; } Menu;
static Menu menus[64], tops[PLUGS][2];   /* "Plugins" and the aircraft's menu, as each plugin sees them: the SDK numbers the lines of each plugin by themselves */
static bool is_top(const Menu *m) { return (const char *)m >= (const char *)tops && (const char *)m < (const char *)tops + sizeof tops; }
static Menu *menu_at(int who, const char *fn, XPLMMenuID h)
{
    Menu *m = (Menu *)h;
    if (is_top(m)) return m;
    if (m >= menus && m < menus + COUNT(menus) && m->used) return m;
    fault(who, "dead handle", fn, "this menu does not exist (any more)");
    return NULL;
}
API(XPLMMenuID, XPLMFindPluginsMenu, void) { WHO("XPLMFindPluginsMenu"); return (XPLMMenuID)&tops[who][0]; }
API(XPLMMenuID, XPLMFindAircraftMenu, void) { WHO("XPLMFindAircraftMenu"); return (XPLMMenuID)&tops[who][1]; }
API(XPLMMenuID, XPLMCreateMenu, const char *name, XPLMMenuID parent, int item, XPLMMenuHandler_f f, void *ref)
{
    int i; Menu *up; WHO("XPLMCreateMenu");
    if (!name || !*name) { fault(who, "bad argument", "XPLMCreateMenu", "the SDK asks for a title"); return NULL; }
    if (parent && (up = menu_at(who, "XPLMCreateMenu", parent)) && (item < 0 || item >= up->n)) fault(who, "bad argument", "XPLMCreateMenu", "%s hangs on line %d of %d", name, item, up->n);
    for (i = 0; i < COUNT(menus); ++i) if (!menus[i].used) { memset(&menus[i], 0, sizeof menus[i]); menus[i].used = true; menus[i].who = who; menus[i].f = f; menus[i].ref = ref; cut(menus[i].name, sizeof menus[i].name, name); return (XPLMMenuID)&menus[i]; }
    return NULL;
}
API(void, XPLMDestroyMenu, XPLMMenuID h) { Menu *m; WHO("XPLMDestroyMenu"); if ((m = menu_at(who, "XPLMDestroyMenu", h))) { if (is_top(m)) fault(who, "bad argument", "XPLMDestroyMenu", "this menu belongs to X-Plane"); else m->used = false; } }
API(void, XPLMClearAllMenuItems, XPLMMenuID h) { Menu *m; WHO("XPLMClearAllMenuItems"); if ((m = menu_at(who, "XPLMClearAllMenuItems", h))) m->n = 0; }
static int menu_add(int who, const char *fn, XPLMMenuID h, const char *name, void *ref, Cmd *c)
{
    Menu *m = menu_at(who, fn, h); Item *i;
    if (!m) return -1;
    if (m->n == COUNT(m->item)) return -1;
    i = &m->item[m->n]; memset(i, 0, sizeof *i); i->used = true; i->ref = ref; i->c = c; i->on = 1; cut(i->name, sizeof i->name, name);
    return m->n++;
}
API(int, XPLMAppendMenuItem, XPLMMenuID h, const char *name, void *ref, int unused) { WHO("XPLMAppendMenuItem"); (void)unused; return menu_add(who, "XPLMAppendMenuItem", h, name, ref, NULL); }
API(int, XPLMAppendMenuItemWithCommand, XPLMMenuID h, const char *name, XPLMCommandRef c) { WHO("XPLMAppendMenuItemWithCommand"); return menu_add(who, "XPLMAppendMenuItemWithCommand", h, name, NULL, command(who, "XPLMAppendMenuItemWithCommand", c)); }
API(void, XPLMAppendMenuSeparator, XPLMMenuID h) { WHO("XPLMAppendMenuSeparator"); menu_add(who, "XPLMAppendMenuSeparator", h, "-", NULL, NULL); }
static Item *menu_item(int who, const char *fn, XPLMMenuID h, int n) { Menu *m = menu_at(who, fn, h); if (!m) return NULL; if (n < 0 || n >= m->n) { fault(who, "bad argument", fn, "line %d of %d", n, m->n); return NULL; } return &m->item[n]; }
API(void, XPLMSetMenuItemName, XPLMMenuID h, int n, const char *name, int unused) { Item *i; WHO("XPLMSetMenuItemName"); (void)unused; if ((i = menu_item(who, "XPLMSetMenuItemName", h, n))) cut(i->name, sizeof i->name, name); }
API(void, XPLMCheckMenuItem, XPLMMenuID h, int n, XPLMMenuCheck c) { Item *i; WHO("XPLMCheckMenuItem"); if ((i = menu_item(who, "XPLMCheckMenuItem", h, n))) i->check = c; }
API(void, XPLMCheckMenuItemState, XPLMMenuID h, int n, XPLMMenuCheck *c) { Item *i; WHO("XPLMCheckMenuItemState"); if ((i = menu_item(who, "XPLMCheckMenuItemState", h, n)) && c) *c = i->check; }
API(void, XPLMEnableMenuItem, XPLMMenuID h, int n, int on) { Item *i; WHO("XPLMEnableMenuItem"); if ((i = menu_item(who, "XPLMEnableMenuItem", h, n))) i->on = on; }
API(void, XPLMRemoveMenuItem, XPLMMenuID h, int n) { Menu *m; WHO("XPLMRemoveMenuItem"); if (menu_item(who, "XPLMRemoveMenuItem", h, n)) { m = (Menu *)h; memmove(m->item + n, m->item + n + 1, (size_t)(m->n - n - 1) * sizeof *m->item); --m->n; } }
static Menu *menu_nth(int i) { return i < COUNT(menus) ? &menus[i] : i < COUNT(menus) + plugs * 2 ? &tops[(i - COUNT(menus)) / 2][(i - COUNT(menus)) % 2] : NULL; }
int menu_items(void) { int i, n = 0; Menu *m; for (i = 0; (m = menu_nth(i)); ++i) n += m->n; return n; }
void menu_click(int n)
{
    int i; Menu *m;
    for (i = 0; (m = menu_nth(i)); ++i) {
        if (n >= m->n) { n -= m->n; continue; }
        if (m->item[n].c) cmd_once(m->item[n].c);
        else if (m->used && m->f && plug[m->who].enabled) { Visit v = visit(m->who, "menu"); m->f(m->ref, m->item[n].ref); leave(v); }
        return;
    }
}

/* ---- paths, texts, versions ---- */
API(void, XPLMGetSystemPath, char *out) { WHO("XPLMGetSystemPath"); path_out(who, "XPLMGetSystemPath", out, 512, root); }
API(void, XPLMGetPrefsPath, char *out) { char p[1100]; WHO("XPLMGetPrefsPath"); snprintf(p, sizeof p, "%sOutput/preferences/X-Plane.prf", root); path_out(who, "XPLMGetPrefsPath", out, 512, p); }
API(const char *, XPLMGetDirectorySeparator, void) { WHO("XPLMGetDirectorySeparator"); return plug[who].native_paths ? "/" : ":"; }
API(char *, XPLMExtractFileAndPath, char *path) { char *s; WHO("XPLMExtractFileAndPath"); s = strrchr(path, plug[who].native_paths ? '/' : ':'); if (!s) return path; *s = 0; return s + 1; }
API(int, XPLMInitialized, void) { WHO("XPLMInitialized"); return 1; }
API(void, XPLMGetVersions, int *xp, int *xplm, XPLMHostApplicationID *host) { WHO("XPLMGetVersions"); if (xp) *xp = 12441; if (xplm) *xplm = 440;   /* X-Plane 12.4.4 (Log.txt of a real flight) */ if (host) *host = xplm_Host_XPlane; }
API(XPLMLanguageCode, XPLMGetLanguage, void) { WHO("XPLMGetLanguage"); return xplm_Language_English; }
API(void *, XPLMFindSymbol, const char *name) { void *p; WHO("XPLMFindSymbol"); p = strncmp(name, "XP", 2) ? NULL : dlsym(RTLD_DEFAULT, name); if (!p) fault(who, "unknown function", name, "XPLMFindSymbol found nothing"); return p; }
API(void, XPLMSetErrorCallback, XPLMError_f f) { WHO("XPLMSetErrorCallback"); (void)f; fault(who, "left for developers", "XPLMSetErrorCallback", "the SDK asks not to ship plugins with it"); }
/* A plugin that writes such a word tells of a trouble: nobody reads Log.txt during a flight. */
static void trouble(int who, const char *s)
{
    static const char *const words[] = {"trapped", "panicked", "error", "Error", "ERROR", "failed", "could not", "cannot "}; char name[110], *p; int i;
    for (i = 0; i < COUNT(words); ++i) if (strstr(s, words[i])) { cut(name, sizeof name, s); name[strcspn(name, "\n")] = 0; for (p = name; *p; ++p) if (isdigit((unsigned char)*p)) *p = '#'; fault(who, "tells of a trouble", name, "Log.txt"); return; }
}
static void to_log(int who, const char *s)
{
    size_t n = strlen(s), i; Plug *p = &plug[who]; char first[90];
    p->log_bytes += (long)n; for (i = 0; i < n; ++i) if (s[i] == '\n') { ++p->log_lines; ++p->minute_lines; }
    if (wall > p->minute + 60 || wall < p->minute) { p->minute = wall; p->minute_lines = 0; }
    if (p->minute_lines == LOG_LINES) { cut(first, sizeof first, s); first[strcspn(first, "\n")] = 0; fault(who, "too much in Log.txt", "Log.txt", "%d lines within a minute, the last: %s", LOG_LINES, first); }
    log_txt_bytes += (long)n; if (log_txt) { fputs(s, log_txt); fflush(log_txt); }
}
API(void, XPLMDebugString, const char *s) { WHO("XPLMDebugString"); if (!s) { fault(who, "bad argument", "XPLMDebugString", "the text is NULL"); return; } trouble(who, s); to_log(who, s); if (talk) printf("%9.2f  %s: %s%s", wall, plug_name(who), s, *s && s[strlen(s) - 1] == '\n' ? "" : "\n"); }
API(void, XPLMSpeakString, const char *s) { char b[600]; WHO("XPLMSpeakString"); snprintf(b, sizeof b, "SPOKEN: %s\n", s); to_log(who, b); if (talk) printf("%9.2f  %s %s", wall, plug_name(who), b); }
API(const char *, XPLMGetVirtualKeyDescription, char k) { static char b[8]; WHO("XPLMGetVirtualKeyDescription"); snprintf(b, sizeof b, "0x%02X", (unsigned char)k); return b; }

/* ---- objects and instances ---- */
typedef struct { char path[700]; int count, who; } Obj;
typedef struct { bool used; int who, n; Obj *o; char *names[96]; float x, y, z; long moves; } Inst;
typedef struct { bool used; int who; char path[700]; XPLMObjectLoaded_f f; void *ref; long frame; } Load;
static Obj objs[1024]; static Inst insts[4096]; static Load loads[1024];
/* "It is important that the datarefs an object uses for animation already be registered before you load the object" (XPLMScenery.h) */
static void obj_values(int who, const char *file, const char *path)
{
    char line[1024]; FILE *f = fopen(file, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char *p = line + strspn(line, " \t"), *w;
        if (strncmp(p, "ANIM_", 5) && strncmp(p, "ATTR_light_level", 16)) continue;
        for (w = strtok(p, " \t\r\n"); w; w = strtok(NULL, " \t\r\n")) if (strchr(w, '/')) {
            Ref *r; w[strcspn(w, "[")] = 0; r = ref_find(w); if (!r || !r->live) fault(who, "made too late", w, "%s is loaded before this value of it exists: it does not move", path);
        }
    }
    fclose(f);
}
static Obj *obj_load(int who, const char *path)
{
    char p[2048]; int i, at = -1; struct stat st; FILE *f; char l1[16] = "", l2[16] = "", l3[16] = "";
    if (!path) { fault(who, "bad argument", "XPLMLoadObject", "no path"); return NULL; }
    if (path[0] == '/') fault(who, "bad argument", path, "the SDK asks for a path inside the X-Plane folder");
    snprintf(p, sizeof p, "%s%s", path[0] == '/' ? "" : root, path);
    if (stat(p, &st)) { fault(who, "missing file", path, "the object cannot be loaded"); return NULL; }
    if ((f = fopen(p, "r"))) { if (fscanf(f, "%15s %15s %15s", l1, l2, l3) != 3 || (strcmp(l1, "I") && strcmp(l1, "A")) || strcmp(l3, "OBJ")) fault(who, "bad file", path, "this is no object of X-Plane"); fclose(f); }
    for (i = 0; i < COUNT(objs); ++i) { if (objs[i].count && !strcmp(objs[i].path, path)) { ++objs[i].count; return &objs[i]; } if (!objs[i].count && at < 0) at = i; }
    if (at < 0) return NULL;
    cut(objs[at].path, sizeof objs[at].path, path); objs[at].count = 1; objs[at].who = who; obj_values(who, p, path); return &objs[at];
}
static Obj *obj_at(int who, const char *fn, XPLMObjectRef h) { Obj *o = h; if (o >= objs && o < objs + COUNT(objs) && o->count > 0) return o; fault(who, "dead handle", fn, "this object is not loaded (any more)"); return NULL; }
static void making_moment(int who, const char *fn) { if (in_loop_phase == 1) fault(who, "wrong moment", fn, "the SDK forbids making anything in loops after the flight model"); }
API(XPLMObjectRef, XPLMLoadObject, const char *path) { WHO("XPLMLoadObject"); making_moment(who, "XPLMLoadObject"); return obj_load(who, path); }
API(void, XPLMLoadObjectAsync, const char *path, XPLMObjectLoaded_f f, void *ref)
{
    int i; WHO("XPLMLoadObjectAsync"); making_moment(who, "XPLMLoadObjectAsync");
    for (i = 0; i < COUNT(loads); ++i) if (!loads[i].used) { loads[i].used = true; loads[i].who = who; loads[i].f = f; loads[i].ref = ref; loads[i].frame = frame_no + 3 + i % 20; cut(loads[i].path, sizeof loads[i].path, path); return; }
}
void objects_arrive(void)
{
    int i;
    for (i = 0; i < COUNT(loads); ++i) if (loads[i].used && frame_no >= loads[i].frame && plug[loads[i].who].enabled) { Load l = loads[i]; Obj *o; Visit v; loads[i].used = false; o = obj_load(l.who, l.path); v = visit(l.who, "a loaded object arrives"); l.f(o, l.ref); leave(v); }
}
API(void, XPLMUnloadObject, XPLMObjectRef h) { Obj *o; WHO("XPLMUnloadObject"); if ((o = obj_at(who, "XPLMUnloadObject", h))) --o->count; }
static Inst *inst_at(int who, const char *fn, XPLMInstanceRef h) { Inst *n = h; if (n >= insts && n < insts + COUNT(insts) && n->used) return n; fault(who, "dead handle", fn, "this instance does not exist (any more)"); return NULL; }
API(XPLMInstanceRef, XPLMCreateInstance, XPLMObjectRef h, const char **names)
{
    int i, k; Obj *o; Inst *n; WHO("XPLMCreateInstance"); making_moment(who, "XPLMCreateInstance");
    if (!(o = obj_at(who, "XPLMCreateInstance", h))) return NULL;
    if (!names) { fault(who, "bad argument", "XPLMCreateInstance", "the list of values is NULL: X-Plane reads it anyway"); return NULL; }
    for (i = 0; i < COUNT(insts); ++i) if (!insts[i].used) break;
    if (i == COUNT(insts)) return NULL;
    n = &insts[i]; memset(n, 0, sizeof *n); n->used = true; n->who = who; n->o = o; ++o->count;
    for (k = 0; names[k] && k < COUNT(n->names); ++k) {
        char b[512], *c; Ref *r; cut(b, sizeof b, names[k]); if ((c = strchr(b, '['))) *c = 0;
        n->names[k] = strdup(names[k]); r = ref_find(b); if (!r || !r->live) fault(who, "unknown value", names[k], "an object of %s is drawn with a value that nobody made", o->path);
    }
    n->n = k; return n;
}
API(void, XPLMInstanceSetAutoShift, XPLMInstanceRef h) { WHO("XPLMInstanceSetAutoShift"); inst_at(who, "XPLMInstanceSetAutoShift", h); }
API(void, XPLMDestroyInstance, XPLMInstanceRef h) { Inst *n; int k; WHO("XPLMDestroyInstance"); if ((n = inst_at(who, "XPLMDestroyInstance", h))) { for (k = 0; k < n->n; ++k) free(n->names[k]); n->used = false; --n->o->count; } }
static void inst_move(int who, const char *fn, XPLMInstanceRef h, const double *p, const float *data)
{
    int k; Inst *n = inst_at(who, fn, h);
    if (!n) return;
    if (drawing) fault(who, "wrong moment", fn, "the SDK forbids it while drawing");
    for (k = 0; k < 6; ++k) if (!isfinite(p[k])) { fault(who, "not a number", n->o->path, "the object's position or attitude is %f", p[k]); return; }
    if (n->n && !data) { fault(who, "bad argument", n->o->path, "the object's values are missing"); return; }
    for (k = 0; k < n->n; ++k) if (!isfinite(data[k])) fault(who, "not a number", n->names[k], "for the object %s", n->o->path);
    n->x = (float)p[0]; n->y = (float)p[1]; n->z = (float)p[2]; ++n->moves;
}
API(void, XPLMInstanceSetPosition, XPLMInstanceRef h, const XPLMDrawInfo_t *i, const float *data)
{
    WHO("XPLMInstanceSetPosition");
    if (!i || i->structSize != (int)sizeof *i) { fault(who, "bad argument", "XPLMInstanceSetPosition", "structSize is %d instead of %d", i ? i->structSize : 0, (int)sizeof *i); return; }
    inst_move(who, "XPLMInstanceSetPosition", h, (double[]){(double)i->x, (double)i->y, (double)i->z, (double)i->pitch, (double)i->heading, (double)i->roll}, data);
}
API(void, XPLMInstanceSetPositionDouble, XPLMInstanceRef h, const XPLMDrawInfoDouble_t *i, const float *data)
{
    WHO("XPLMInstanceSetPositionDouble");
    if (!i || i->structSize != (int)sizeof *i) { fault(who, "bad argument", "XPLMInstanceSetPositionDouble", "structSize is wrong"); return; }
    inst_move(who, "XPLMInstanceSetPositionDouble", h, (double[]){i->x, i->y, i->z, i->pitch, i->heading, i->roll}, data);
}

/* ---- ground, magnetism, world ---- */
typedef struct { bool used; int who; } Probe;
static Probe probes[4096];
API(XPLMProbeRef, XPLMCreateProbe, XPLMProbeType t) { int i; WHO("XPLMCreateProbe"); if (t != xplm_ProbeY) return NULL; for (i = 0; i < COUNT(probes); ++i) if (!probes[i].used) { probes[i] = (Probe){true, who}; return &probes[i]; } return NULL; }
static Probe *probe_at(int who, const char *fn, XPLMProbeRef h) { Probe *p = h; if (p >= probes && p < probes + COUNT(probes) && p->used) return p; fault(who, "dead handle", fn, "this probe does not exist (any more)"); return NULL; }
API(void, XPLMDestroyProbe, XPLMProbeRef h) { Probe *p; WHO("XPLMDestroyProbe"); if ((p = probe_at(who, "XPLMDestroyProbe", h))) p->used = false; }
API(XPLMProbeResult, XPLMProbeTerrainXYZ, XPLMProbeRef h, float x, float y, float z, XPLMProbeInfo_t *o)
{
    double la, lo, al, lx, ly, lz, y0 = (double)y; int k, wet = 0; WHO("XPLMProbeTerrainXYZ");
    if (!probe_at(who, "XPLMProbeTerrainXYZ", h)) return xplm_ProbeError;
    if (!o || o->structSize != (int)sizeof *o) { fault(who, "bad argument", "XPLMProbeTerrainXYZ", "structSize is wrong"); return xplm_ProbeError; }
    if (!isfinite(x) || !isfinite(y) || !isfinite(z)) { fault(who, "not a number", "XPLMProbeTerrainXYZ", "asks for the ground at %f %f %f", (double)x, (double)y, (double)z); return xplm_ProbeMissed; }
    for (k = 0; k < 3; ++k) { local_to_world((double)x, y0, (double)z, &la, &lo, &al); y0 += world_ground(la, lo, &wet) - al; }   /* straight down along the local y axis */
    world_to_local(la, lo, 0, &lx, &ly, &lz);
    { double r = 6378145.0, n[3] = {(double)x / r, (y0 + r) / r, (double)z / r}, l = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); o->normalX = (float)(n[0] / l); o->normalY = (float)(n[1] / l); o->normalZ = (float)(n[2] / l); }
    o->locationX = x; o->locationY = (float)y0; o->locationZ = z; o->velocityX = o->velocityY = o->velocityZ = 0; o->is_wet = wet;
    return xplm_ProbeHitTerrain;
}
API(void, XPLMWorldToLocal, double la, double lo, double al, double *x, double *y, double *z) { WHO("XPLMWorldToLocal"); if (!isfinite(la) || !isfinite(lo) || !isfinite(al)) fault(who, "not a number", "XPLMWorldToLocal", "%f %f %f", la, lo, al); world_to_local(la, lo, al, x, y, z); }
API(void, XPLMLocalToWorld, double x, double y, double z, double *la, double *lo, double *al) { WHO("XPLMLocalToWorld"); if (!isfinite(x) || !isfinite(y) || !isfinite(z)) fault(who, "not a number", "XPLMLocalToWorld", "%f %f %f", x, y, z); local_to_world(x, y, z, la, lo, al); }
API(float, XPLMGetMagneticVariation, double la, double lo) { WHO("XPLMGetMagneticVariation"); return (float)(variation_sign * world_variation(la, lo)); }
API(float, XPLMDegTrueToDegMagnetic, float h) { WHO("XPLMDegTrueToDegMagnetic"); return h - (float)world_variation(get("sim/flightmodel/position/latitude"), get("sim/flightmodel/position/longitude")); }
API(float, XPLMDegMagneticToDegTrue, float h) { WHO("XPLMDegMagneticToDegTrue"); return h + (float)world_variation(get("sim/flightmodel/position/latitude"), get("sim/flightmodel/position/longitude")); }
static long weather_frame[PLUGS], weather_run[PLUGS];
static void weather_moment(int who, const char *fn) { if (in_loop_phase != 0 || in_a_value()) fault(who, "wrong moment", fn, "the SDK allows it only in loops before the flight model"); }
API(int, XPLMGetWeatherAtLocation, double la, double lo, double h, XPLMWeatherInfo_t *w)
{
    WHO("XPLMGetWeatherAtLocation");
    weather_moment(who, "XPLMGetWeatherAtLocation");
    weather_run[who] = weather_frame[who] == frame_no - 1 ? weather_run[who] + 1 : weather_frame[who] == frame_no ? weather_run[who] : 0; weather_frame[who] = frame_no;
    if (weather_run[who] > 30) fault(who, "too often", "XPLMGetWeatherAtLocation", "in every frame, the SDK asks not to");
    if (!w || w->structSize < (int)offsetof(XPLMWeatherInfo_t, temp_layers) || w->structSize > (int)sizeof *w) { fault(who, "bad argument", "XPLMGetWeatherAtLocation", "structSize is %d", w ? w->structSize : 0); return 0; }
    if (!isfinite(la) || !isfinite(lo) || !isfinite(h)) { fault(who, "not a number", "XPLMGetWeatherAtLocation", "%f %f %f", la, lo, h); return 0; }
    { XPLMWeatherInfo_t all; int n = w->structSize; memset(&all, 0, sizeof all); all.structSize = n; world_weather(la, lo, h, &all); memcpy(w, &all, (size_t)n); }
    return 1;
}
API(void, XPLMGetMETARForAirport, const char *id, XPLMFixedString150_t *out) { WHO("XPLMGetMETARForAirport"); weather_moment(who, "XPLMGetMETARForAirport"); if (!id || !out) fault(who, "bad argument", "XPLMGetMETARForAirport", "no airport or no room for the text"); if (out) memset(out, 0, sizeof *out); }

/* ---- navigation data ---- */
Nav *navs; static int nnav; static struct { XPLMNavType type; char id[64]; int ref, alt; float lat, lon; } fms[100]; static int fms_n, fms_shown, fms_to;
int nav_count(void) { return nnav; }
static int by_type(const void *a, const void *b) { const Nav *p = a, *q = b; return p->type != q->type ? (p->type < q->type ? -1 : 1) : strcmp(p->id, q->id); }
static Nav *nav_new(void) { static int cap; if (nnav == cap) navs = realloc(navs, (size_t)(cap = cap ? cap * 2 : 65536) * sizeof *navs); memset(&navs[nnav], 0, sizeof *navs); return &navs[nnav++]; }
void nav_load(const char *nav, const char *fix, const char *airports)
{
    char line[1024]; FILE *f;
    if ((f = fopen(nav, "r"))) {
        while (fgets(line, sizeof line, f)) {
            int row, n = 0, freq; double la, lo, h, range, hdg; char id[16], region[16], area[16]; Nav *v; static const int type[] = {0, 0, xplm_Nav_NDB, xplm_Nav_VOR, xplm_Nav_ILS, xplm_Nav_Localizer, xplm_Nav_GlideSlope, xplm_Nav_OuterMarker, xplm_Nav_MiddleMarker, xplm_Nav_InnerMarker, 0, 0, xplm_Nav_DME, xplm_Nav_DME};
            if (sscanf(line, "%d %lf %lf %lf %d %lf %lf %15s %15s %15s %n", &row, &la, &lo, &h, &freq, &range, &hdg, id, region, area, &n) < 10 || row < 2 || row >= COUNT(type) || !type[row]) continue;
            v = nav_new(); v->type = type[row]; v->freq = freq; v->dlat = la; v->dlon = lo; v->lat = (float)la; v->lon = (float)lo; v->h = (float)(h * 0.3048); v->hdg = (float)hdg; cut(v->id, sizeof v->id, id); line[strcspn(line, "\r\n")] = 0; v->name = keep_text(n ? line + n : "");
        }
        fclose(f);
    }
    if ((f = fopen(fix, "r"))) { while (fgets(line, sizeof line, f)) { double la, lo; char id[16]; Nav *v; if (sscanf(line, "%lf %lf %15s", &la, &lo, id) != 3 || strchr(line, '.') == NULL) continue; v = nav_new(); v->type = xplm_Nav_Fix; v->dlat = la; v->dlon = lo; v->lat = (float)la; v->lon = (float)lo; cut(v->id, sizeof v->id, id); v->name = NULL; } fclose(f); }
    if ((f = fopen(airports, "r"))) { while (fgets(line, sizeof line, f)) { double la, lo, h; char id[16]; int n = 0; Nav *v; if (sscanf(line, "%15s %lf %lf %lf %n", id, &la, &lo, &h, &n) < 4) continue; v = nav_new(); v->type = xplm_Nav_Airport; v->dlat = la; v->dlon = lo; v->lat = (float)la; v->lon = (float)lo; v->h = (float)(h * 0.3048); cut(v->id, sizeof v->id, id); line[strcspn(line, "\r\n")] = 0; v->name = keep_text(line + n); } fclose(f); }
    qsort(navs, (size_t)nnav, sizeof *navs, by_type);
}
API(XPLMNavRef, XPLMGetFirstNavAid, void) { WHO("XPLMGetFirstNavAid"); return nnav ? 0 : XPLM_NAV_NOT_FOUND; }
API(XPLMNavRef, XPLMGetNextNavAid, XPLMNavRef r) { WHO("XPLMGetNextNavAid"); return r >= 0 && r + 1 < nnav ? r + 1 : XPLM_NAV_NOT_FOUND; }
API(XPLMNavRef, XPLMFindFirstNavAidOfType, XPLMNavType t) { int i; WHO("XPLMFindFirstNavAidOfType"); for (i = 0; i < nnav; ++i) if (navs[i].type == t) return i; return XPLM_NAV_NOT_FOUND; }
API(XPLMNavRef, XPLMFindLastNavAidOfType, XPLMNavType t) { int i; WHO("XPLMFindLastNavAidOfType"); for (i = nnav - 1; i >= 0; --i) if (navs[i].type == t) return i; return XPLM_NAV_NOT_FOUND; }
API(XPLMNavRef, XPLMFindNavAid, const char *name, const char *id, float *la, float *lo, int *freq, XPLMNavType t)
{
    int i, best = XPLM_NAV_NOT_FOUND; double bd = 1e300, c; uint64_t t0 = cpu_ns(); WHO("XPLMFindNavAid");
    c = la ? cos((double)*la * M_PI / 180) : 1;
    for (i = 0; i < nnav; ++i) {
        const Nav *v = &navs[i]; double d, x;
        if (!(v->type & t) || (freq && v->type != xplm_Nav_Fix && v->type != xplm_Nav_Airport && v->freq != *freq) || (id && !strstr(v->id, id)) || (name && !strstr(v->name ? v->name : v->id, name))) continue;
        if (!la || !lo) { best = i; continue; }
        x = remainder(v->dlon - (double)*lo, 360) * c; d = (v->dlat - (double)*la) * (v->dlat - (double)*la) + x * x; if (d < bd) { bd = d; best = i; }
    }
    unfair_ns += cpu_ns() - t0;
    return best;
}
API(void, XPLMGetNavAidInfo, XPLMNavRef r, XPLMNavType *t, float *la, float *lo, float *h, int *freq, float *hdg, char *id, char *name, char *reg)
{
    static const Nav none = {0}; const Nav *v = &none; WHO("XPLMGetNavAidInfo");
    if (r >= 0 && r < nnav) v = &navs[r]; else fault(who, "dead handle", "XPLMGetNavAidInfo", "navaid %d of %d", r, nnav);
    if (t) *t = v->type; if (la) *la = v->lat; if (lo) *lo = v->lon; if (h) *h = v->h; if (freq) *freq = v->freq; if (hdg) *hdg = v->hdg; if (id) strcpy(id, v->id); if (name) cut(name, 41, v->name ? v->name : v->id); if (reg) *reg = fabsf(v->lat - (float)get("sim/flightmodel/position/latitude")) < 1.5f && fabsf(v->lon - (float)get("sim/flightmodel/position/longitude")) < 1.5f;
}
API(int, XPLMCountFMSEntries, void) { WHO("XPLMCountFMSEntries"); return fms_n; }
API(int, XPLMGetDisplayedFMSEntry, void) { WHO("XPLMGetDisplayedFMSEntry"); return fms_shown; }
API(int, XPLMGetDestinationFMSEntry, void) { WHO("XPLMGetDestinationFMSEntry"); return fms_to; }
static bool fms_index(int who, const char *fn, int i, int max) { if (i >= 0 && i < max) return true; fault(who, "beyond the array", fn, "flight plan line %d of %d", i, fms_n); return false; }
API(void, XPLMSetDisplayedFMSEntry, int i) { WHO("XPLMSetDisplayedFMSEntry"); if (fms_index(who, "XPLMSetDisplayedFMSEntry", i, fms_n + 1)) fms_shown = i; }
API(void, XPLMSetDestinationFMSEntry, int i) { WHO("XPLMSetDestinationFMSEntry"); if (fms_index(who, "XPLMSetDestinationFMSEntry", i, fms_n + 1)) fms_to = i; }
API(void, XPLMGetFMSEntryInfo, int i, XPLMNavType *t, char *id, XPLMNavRef *ref, int *alt, float *la, float *lo)
{
    WHO("XPLMGetFMSEntryInfo");
    if (!fms_index(who, "XPLMGetFMSEntryInfo", i, fms_n)) { if (t) *t = 0; if (id) *id = 0; if (ref) *ref = XPLM_NAV_NOT_FOUND; if (alt) *alt = 0; if (la) *la = 0; if (lo) *lo = 0; return; }
    if (t) *t = fms[i].type; if (id) strcpy(id, fms[i].id); if (ref) *ref = fms[i].ref; if (alt) *alt = fms[i].alt; if (la) *la = fms[i].lat; if (lo) *lo = fms[i].lon;
}
static bool fms_put(int who, const char *fn, int i) { if (!fms_index(who, fn, i, fms_n + 1) || i >= COUNT(fms)) return false; if (i == fms_n) ++fms_n; return true; }
API(void, XPLMSetFMSEntryInfo, int i, XPLMNavRef r, int alt) { WHO("XPLMSetFMSEntryInfo"); if (r < 0 || r >= nnav) { fault(who, "dead handle", "XPLMSetFMSEntryInfo", "navaid %d", r); return; } if (fms_put(who, "XPLMSetFMSEntryInfo", i)) { fms[i].type = navs[r].type; cut(fms[i].id, sizeof fms[i].id, navs[r].id); fms[i].ref = r; fms[i].alt = alt; fms[i].lat = navs[r].lat; fms[i].lon = navs[r].lon; } }
API(void, XPLMSetFMSEntryLatLon, int i, float la, float lo, int alt) { WHO("XPLMSetFMSEntryLatLon"); if (fms_put(who, "XPLMSetFMSEntryLatLon", i)) { fms[i].type = xplm_Nav_LatLon; snprintf(fms[i].id, sizeof fms[i].id, "%+08.3f_%+08.3f", (double)la, (double)lo); fms[i].ref = XPLM_NAV_NOT_FOUND; fms[i].alt = alt; fms[i].lat = la; fms[i].lon = lo; } }
API(void, XPLMClearFMSEntry, int i) { WHO("XPLMClearFMSEntry"); if (!fms_index(who, "XPLMClearFMSEntry", i, fms_n)) return; memmove(fms + i, fms + i + 1, (size_t)(fms_n - i - 1) * sizeof *fms); --fms_n; if (fms_to > fms_n) fms_to = fms_n; if (fms_shown > fms_n) fms_shown = fms_n; }

/* ---- sounds: remembered, never heard ---- */
typedef struct { bool used, loop; int who, bus; const unsigned char *data; uint32_t size; double end; XPLMPCMComplete_f done; void *ref; float volume, pitch; unsigned print; bool refused; } Sound;
static Sound sounds[1024]; static long sound_n; typedef struct { unsigned print; double seconds, first; long n; int who, bus; } Heard; static Heard heard[4096]; static int nheard;
static unsigned fingerprint(const unsigned char *d, uint32_t n) { unsigned h = 2166136261u; uint32_t i, s = n / 4096 + 1; for (i = 0; i < n; i += s) h = (h ^ d[i]) * 16777619u; return h ^ n; }
static Sound *sound_at(int who, const char *fn, FMOD_CHANNEL *c) { Sound *s = (Sound *)c; if (s >= sounds && s < sounds + COUNT(sounds) && s->used && !s->refused) return s; fault(who, "dead handle", fn, "this sound has ended: its channel must not be used any more"); return NULL; }
static void sound_end(Sound *s, int code) { Sound c = *s; s->used = false; if (c.done && plug[c.who].loaded) { Visit v = visit(c.who, "a sound has ended"); c.done(c.ref, (FMOD_RESULT)code); leave(v); } }
bool sounds_dead;   /* no sound starts: no device, or no free channel */
/* A sound that does not start is told twice, with NULL and through the callback: at once or in the next frame, the SDK does not say when. */
static FMOD_CHANNEL *sound_refused(int who, XPLMPCMComplete_f done, void *ref)
{
    static const unsigned char nothing[2]; int i; Sound s = {.used = true, .who = who, .data = nothing, .size = 2, .end = wall, .done = done, .ref = ref, .refused = true};
    if (frame_no % 2) for (i = 0; i < COUNT(sounds); ++i) if (!sounds[i].used) { sounds[i] = s; return NULL; }
    sound_end(&s, 32); return NULL;
}
API(FMOD_CHANNEL *, XPLMPlayPCMOnBus, void *data, uint32_t size, FMOD_SOUND_FORMAT format, int hz, int channels, int loop, XPLMAudioBus bus, XPLMPCMComplete_f done, void *ref)
{
    int i; Sound *s; WHO("XPLMPlayPCMOnBus"); making_moment(who, "XPLMPlayPCMOnBus");
    if (!data || size < 2 || format != FMOD_SOUND_FORMAT_PCM16 || hz < 4000 || hz > 192000 || channels < 1 || channels > 8 || bus < 0 || bus > xplm_Master) { fault(who, "bad argument", "XPLMPlayPCMOnBus", "%u bytes, format %d, %d Hz, %d channels, bus %d", size, (int)format, hz, channels, bus); return sound_refused(who, done, ref); }
    for (i = 0; i < COUNT(sounds); ++i) if (!sounds[i].used) break;
    if (sounds_playing() > 128) fault(who, "too many sounds", "XPLMPlayPCMOnBus", "%d play at once", sounds_playing());
    if (i == COUNT(sounds) || sounds_dead) return sound_refused(who, done, ref);
    s = &sounds[i]; *s = (Sound){true, loop != 0, who, bus, data, size, wall + (double)size / (2.0 * hz * channels), done, ref, 1, 1, fingerprint(data, size), false}; ++sound_n;
    for (i = 0; i < nheard; ++i) if (heard[i].print == s->print && heard[i].who == who) break;
    if (i < COUNT(heard)) { if (i == nheard) { ++nheard; heard[i] = (Heard){s->print, (double)size / (2.0 * hz * channels), wall, 0, who, bus}; } ++heard[i].n; }
    return (FMOD_CHANNEL *)s;
}
/* X-Plane lets its sound banks go: another aircraft, another sound device. Whatever still plays ends. */
void sounds_all_end(void) { int i; for (i = 0; i < COUNT(sounds); ++i) if (sounds[i].used) sound_end(&sounds[i], 0); }
/* The full FMOD is Laminar's: a plugin that asks for it is told that there is none. */
void *XPLMGetFMODStudio(void); void *XPLMGetFMODChannelGroup(XPLMAudioBus bus);
API(void *, XPLMGetFMODStudio, void) { WHO("XPLMGetFMODStudio"); return NULL; }
API(void *, XPLMGetFMODChannelGroup, XPLMAudioBus bus) { WHO("XPLMGetFMODChannelGroup"); (void)bus; return NULL; }
API(FMOD_RESULT, XPLMStopAudio, FMOD_CHANNEL *c) { Sound *s; WHO("XPLMStopAudio"); if (!(s = sound_at(who, "XPLMStopAudio", c))) return (FMOD_RESULT)30; sound_end(s, 0); return FMOD_OK; }
static FMOD_RESULT sound_set(int who, const char *fn, FMOD_CHANNEL *c, const float *v, int n) { int k; if (!sound_at(who, fn, c)) return (FMOD_RESULT)30; for (k = 0; k < n; ++k) if (!isfinite(v[k])) { fault(who, "not a number", fn, "%f", (double)v[k]); return (FMOD_RESULT)31; } return FMOD_OK; }
API(FMOD_RESULT, XPLMSetAudioPosition, FMOD_CHANNEL *c, FMOD_VECTOR *p, FMOD_VECTOR *v) { FMOD_RESULT r; WHO("XPLMSetAudioPosition"); if (!p) return (FMOD_RESULT)31; r = sound_set(who, "XPLMSetAudioPosition", c, &p->x, 3); return r == FMOD_OK && v ? sound_set(who, "XPLMSetAudioPosition", c, &v->x, 3) : r; }
API(FMOD_RESULT, XPLMSetAudioFadeDistance, FMOD_CHANNEL *c, float a, float b) { WHO("XPLMSetAudioFadeDistance"); return sound_set(who, "XPLMSetAudioFadeDistance", c, (float[]){a, b}, 2); }
API(FMOD_RESULT, XPLMSetAudioVolume, FMOD_CHANNEL *c, float v) { FMOD_RESULT r; WHO("XPLMSetAudioVolume"); r = sound_set(who, "XPLMSetAudioVolume", c, &v, 1); if (r == FMOD_OK) { ((Sound *)c)->volume = v; if (v < 0 || v > 16) fault(who, "absurd value", "XPLMSetAudioVolume", "volume %g", (double)v); } return r; }
API(FMOD_RESULT, XPLMSetAudioPitch, FMOD_CHANNEL *c, float v) { FMOD_RESULT r; WHO("XPLMSetAudioPitch"); r = sound_set(who, "XPLMSetAudioPitch", c, &v, 1); if (r == FMOD_OK) ((Sound *)c)->pitch = v; return r; }
API(FMOD_RESULT, XPLMSetAudioCone, FMOD_CHANNEL *c, float a, float b, float v, FMOD_VECTOR *o) { WHO("XPLMSetAudioCone"); (void)o; return sound_set(who, "XPLMSetAudioCone", c, (float[]){a, b, v}, 3); }
static unsigned char touched;
void sounds_run(void)
{   /* the samples have to stay in memory until the sound ends: read them like a mixer does */
    int i;
    for (i = 0; i < COUNT(sounds); ++i) {
        Sound *s = &sounds[i]; if (!s->used) continue;
        snprintf(doing, sizeof doing, "%s: a sound that plays is read from its memory", plug_name(s->who));
        touched ^= (unsigned char)(s->data[0] ^ s->data[(size_t)frame_no * 6400 % s->size] ^ s->data[s->size - 1]);
        if (!s->loop && wall >= s->end) sound_end(s, s->refused ? 32 : 0);
    }
    cut(doing, sizeof doing, "between the plugins");
}
int sounds_playing(void) { int i, n = 0; for (i = 0; i < COUNT(sounds); ++i) n += sounds[i].used && !sounds[i].refused; return n; }
long sounds_started(void) { return sound_n; }
void sounds_list(FILE *f) { int i; for (i = 0; i < nheard; ++i) fprintf(f, "%s bus %d %.2f s x%ld, first at %.1f, print %08x\n", plug_name(heard[i].who), heard[i].bus, heard[i].seconds, heard[i].n, heard[i].first, heard[i].print); }

/* ---- camera ---- */
static struct { XPLMCameraControl_f f; void *ref; int how, who; XPLMCameraPosition_t at; } cam;
API(void, XPLMControlCamera, XPLMCameraControlDuration how, XPLMCameraControl_f f, void *ref)
{
    WHO("XPLMControlCamera");
    if (!f) { fault(who, "bad argument", "XPLMControlCamera", "no function"); return; }
    if (cam.f && cam.f != f) { Visit v = visit(cam.who, "camera is taken away"); cam.f(NULL, 1, cam.ref); leave(v); }
    cam.f = f; cam.ref = ref; cam.how = how; cam.who = who;
}
API(void, XPLMDontControlCamera, void) { WHO("XPLMDontControlCamera"); if (!cam.f || cam.who != who) fault(who, "bad argument", "XPLMDontControlCamera", "without having the camera"); else cam.f = NULL; }
API(int, XPLMIsCameraBeingControlled, XPLMCameraControlDuration *how) { WHO("XPLMIsCameraBeingControlled"); if (cam.f && how) *how = cam.how; return cam.f != NULL; }
API(void, XPLMReadCameraPosition, XPLMCameraPosition_t *p) { WHO("XPLMReadCameraPosition"); *p = cam.at; }
void camera_run(void)
{
    XPLMCameraPosition_t p; const float *q = &p.x; int k, go; Visit v;
    cam.at = (XPLMCameraPosition_t){(float)get("sim/graphics/view/view_x"), (float)get("sim/graphics/view/view_y"), (float)get("sim/graphics/view/view_z"), (float)get("sim/graphics/view/view_pitch"), (float)get("sim/graphics/view/view_heading"), (float)get("sim/graphics/view/view_roll"), 1};
    if (!cam.f || !plug[cam.who].enabled) return;
    p = cam.at; v = visit(cam.who, "camera"); go = cam.f(&p, 0, cam.ref); leave(v);
    if (!go) { cam.f = NULL; return; }
    for (k = 0; k < 7; ++k) if (!isfinite(q[k])) { fault(cam.who, "not a number", "camera", "value %d of the position", k); return; }
    cam.at = p;
}

/* ---- aircraft and flights ---- */
API(void, XPLMCountAircraft, int *total, int *active, XPLMPluginID *owner) { WHO("XPLMCountAircraft"); if (total) *total = 20; if (active) *active = 1; if (owner) *owner = XPLM_NO_PLUGIN_ID; }
API(void, XPLMGetNthAircraftModel, int i, char *file, char *path) { const char *b = strrchr(aircraft, '/'); char p[2100]; WHO("XPLMGetNthAircraftModel"); if (i) { if (file) *file = 0; if (path) *path = 0; return; } snprintf(p, sizeof p, "%s%s", root, aircraft); if (file) cut(file, 256, b ? b + 1 : aircraft); if (path) path_out(who, "XPLMGetNthAircraftModel", path, 512, p); }
static bool flight_moment(int who, const char *fn) { if (!drawing && in_loop_phase != 1 && !in_a_value()) return true; fault(who, "wrong moment", fn, "the SDK forbids it while drawing, after the flight model and in a value's function"); return false; }
API(XPLMInitResult, XPLMInitFlight, const char *json) { WHO("XPLMInitFlight"); return flight_moment(who, "XPLMInitFlight") ? world_init_flight(json, 0) : xplm_Init_Invalid; }
API(XPLMInitResult, XPLMUpdateFlight, const char *json) { WHO("XPLMUpdateFlight"); return flight_moment(who, "XPLMUpdateFlight") ? world_init_flight(json, 1) : xplm_Init_Invalid; }
API(void, XPLMPlaceUserAtAirport, const char *id) { char j[128]; WHO("XPLMPlaceUserAtAirport"); snprintf(j, sizeof j, "{\"runway_start\":{\"airport_id\":\"%.8s\"}}", id); if (flight_moment(who, "XPLMPlaceUserAtAirport")) world_init_flight(j, 0); }

/* ---- what a plugin did not give back ---- */
#define LEFT(cond, what, name) if (cond) { fault(who, "left behind", what, "%s", name)
void left_behind(int who)
{
    int i, k;
    for (i = 0; i < COUNT(loops); ++i) LEFT(loops[i].used && loops[i].who == who, "a flight loop", loops[i].created ? "created" : "registered"); loops[i].used = false; }
    for (i = 0; i < ref_count; ++i) LEFT(refs[i].live && !refs[i].sim && refs[i].owner == who, "values", refs[i].name); refs[i].live = false; }
    for (i = 0; i < cmd_count; ++i) for (k = 0; k < cmds[i].n; ++k) LEFT(cmds[i].h[k].who == who, "command functions", cmds[i].name); memmove(cmds[i].h + k, cmds[i].h + k + 1, (size_t)(cmds[i].n - k - 1) * sizeof *cmds[i].h); --cmds[i].n; --k; }
    for (i = 0; i < cmd_count; ++i) if (cmds[i].owner == who && cmds[i].held) { fault(who, "command not balanced", cmds[i].name, "still held when the plugin stopped"); cmds[i].held = 0; }
    for (i = 0; i < COUNT(menus); ++i) if (menus[i].used && menus[i].who == who) { menus[i].used = false; menus[i].n = 0; }   /* X-Plane takes menus back itself */
    tops[who][0].n = tops[who][1].n = 0;
    for (i = 0; i < COUNT(insts); ++i) LEFT(insts[i].used && insts[i].who == who, "an instance", insts[i].o->path); insts[i].used = false; --insts[i].o->count; }
    for (i = 0; i < COUNT(objs); ++i) LEFT(objs[i].count > 0 && objs[i].who == who, "an object", objs[i].path); objs[i].count = 0; }
    for (i = 0; i < COUNT(loads); ++i) if (loads[i].used && loads[i].who == who) loads[i].used = false;
    for (i = 0; i < COUNT(probes); ++i) LEFT(probes[i].used && probes[i].who == who, "a terrain probe", ""); probes[i].used = false; }
    for (i = 0; i < COUNT(sounds); ++i) LEFT(sounds[i].used && sounds[i].who == who, sounds[i].loop || sounds[i].done ? "a playing sound" : "the end of a click", sounds[i].loop ? "a loop" : sounds[i].done ? "X-Plane would tell its end to a plugin that is gone" : "a single sound"); sound_end(&sounds[i], 0); }
    if (cam.f && cam.who == who) { fault(who, "left behind", "the camera", "still under control"); cam.f = NULL; }
    draw_left_behind(who);
}
