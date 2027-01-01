/* SPDX-License-Identifier: GPL-3.0-or-later
 * Actual xp-kit PFDs, composited into the existing A380 cockpit atlas.
 * Only the native aircraft controller is authoritative. No HTTP, stock AP
 * mode mirroring, synthetic flight state, or WebKit code in X-Plane's process.
 *
 * Frames (protocol v9, a380x_xpkit_shared.h): on macOS the helper writes each captured page into
 * IOSurfaces created here and the cockpit devices sample them directly (zero-copy, after a one-time
 * GL probe); otherwise frames are uploaded with glTexSubImage2D, at most XPKIT_UPLOADS_PER_FRAME
 * PFD/ND uploads per simulator frame, oldest pending first (macOS). On Windows the PFD/ND devices are redrawn every
 * frame and take the newest picture then: the host hands over one per frame (a380x_xpkit_pace.hpp), after the grants.
 * Where OpenGL can sample the host's Direct3D textures, PFD and ND pictures never leave the graphics card (a380x_xpkit_slots.inc).
 * PFD/ND state is published at up to 75 Hz, the MFD/SD/EFB publishers keep their 45 ms cadence, and
 * every presentation poll (health, device redraw requests, ND cursor sampling) runs every frame.
 * The helper is supervised (policy and its reasons: a380x_xpkit_supervisor.h): an exited or unresponsive helper
 * (no PFD frame or heartbeat for 15 s, 90 s before its first frame) is restarted after 2 s, three times in a row,
 * then retried every 30 s ... 5 min for as long as the plugin runs; frames for 2 min renew the budget. The PFD/ND
 * devices hold their last web frame for up to 10 s after a loss; the native PFD/ND renderers (and the native flyPad)
 * draw while no web renderer can run (helper absent, spawn failure, Windows without a host, a restart pending
 * longer than that) and the web displays come back with the next helper's frames.
 */
#if (APL || IBM) && defined(A380X_XPKIT)
#include "a380x_xpkit_shared.h"
#include <stdarg.h>
#if APL
#include <spawn.h>
#include <signal.h>
#include <errno.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include "a380x_xpkit_surface.h"
extern char **environ;
static A380XXpKitShared *xpkit_shared;
static pid_t xpkit_pid;
static char xpkit_shared_path[128];
#if APL
/* The shared region (frames, states, action rings) lives in memory only: an unlinked POSIX shared memory object,
 * handed to each helper as descriptor 3 ("fd:3"). A /tmp file is the fallback. The file needed 67 MB of disk per
 * session and was written all the time; on 2026-11-29 the helper stood still while the disk was full. */
static int xpkit_shared_fd=-1;
#define XPKIT_SHARED_CHILD_FD 3
#endif
static char xpkit_helper_path[2304], xpkit_assets_path[2304], xpkit_system_path[2048];
#else
static A380XXpKitShared *xpkit_shared;
static HANDLE xpkit_pid, xpkit_mapping, xpkit_job;
static wchar_t xpkit_shared_name[128];
#endif
static GLuint xpkit_texture[XPKIT_VIEWS];
static unsigned xpkit_uploaded[XPKIT_VIEWS];   /* frame_seq of the frame each view presents (0: none) */
static unsigned char xpkit_staging[XPKIT_MAX_VIEW_BYTES];
static int xpkit_health[26]; /* Existing PFD/ND contracts retain their indices; 22..25 = EFB tablets. */
static XPLMDataRef xpkit_health_refs[26];
static const char *xpkit_health_names[]={"helper_running","captain_active","first_officer_active","errors",
    "captain_presented_frames","first_officer_presented_frames","captain_nd_active","first_officer_nd_active",
    "captain_nd_presented_frames","first_officer_nd_presented_frames","nd_devices_active","captain_nd_bound","first_officer_nd_bound",
    "captain_mfd_active","first_officer_mfd_active","captain_mfd_presented_frames","first_officer_mfd_presented_frames","sd_active","sd_presented_frames",
    "pfd_devices_active","captain_pfd_bound","first_officer_pfd_bound",
    "captain_efb_active","first_officer_efb_active","captain_efb_presented_frames","first_officer_efb_presented_frames"};
/* Web renderer of this plugin enable: running, waiting for a restart, or impossible (native PFD/ND). */
enum { XPKIT_WEB_NONE, XPKIT_WEB_RUNNING, XPKIT_WEB_RESTARTING };
#include "a380x_xpkit_supervisor.h"   /* restart / watchdog policy */
#define XPKIT_STATE_PERIOD (1.0 / 75.0)   /* PFD/ND state publication */
#define XPKIT_SLOW_PERIOD .045            /* MFD/SD/EFB publishers (unchanged) */
#define XPKIT_UPLOADS_PER_FRAME 4         /* upload path: PFD/ND uploads per simulator frame (all four; 2 halved their rate)... */
#define XPKIT_UPLOAD_BYTES_PER_FRAME (32u << 20)   /* ...and bytes (one PFD or ND frame is 7.1 MB) */
static int xpkit_web;
static int xpkit_hold_native;   /* a lost helper's last frame held long enough (a380x_xpkit_sup_hold_expired) */
static int xpkit_web_possible(void) { return xpkit_web != XPKIT_WEB_NONE && !xpkit_hold_native; }
/* Native PFD/ND switch: a380x/xp12/displays/native_pfd_nd (0 web, 1 native; toggled by the command
 * a380x/xp12/displays/toggle_native_pfd_nd). While it is on, or no web renderer can run, the PFDs and NDs
 * are drawn by the plugin every frame (batched, a380x_gl_batch.h) instead of from the web renderer's frames:
 * no frame hand-off and no texture uploads. The helper still renders its PFD/ND pages in its own process. */
static int xpkit_native_selected;
static XPLMDataRef xpkit_native_ref;
static XPLMCommandRef xpkit_native_cmd;
static int xpkit_pfd_nd_web(void) { return !xpkit_native_selected && xpkit_web_possible(); }
static void native_nd_content(int side);
static int xpkit_draw_view(int view,float x,float y,float width,float height);
static void xpkit_device_draw_begin(void);   /* top of the PFD/ND device draws: one-time zero-copy probe */
static double xpkit_now(void);
static void draw_nd(const Side *side,float x,float y,const char *name);
static void draw_pfd(const Side *side,float x,float y,const char *name);
#include "a380x_xpkit_nd_input.inc"
#include "a380x_xpkit_pfd.inc"
#include "a380x_xpkit_efb.inc"
static XPLMDataRef xpkit_clock;
static double xpkit_last_state, xpkit_last_slow, xpkit_loop_time;
static double xpkit_restart_at;
static A380XXpKitSupervisor xpkit_sup;
static int xpkit_logged;
/* What xpkit_uploaded[] names per view: 0 nothing, 1 the uploaded 2D texture, 2 surface xpkit_front[],
 * 3 a texture shared with the Windows host, xpkit_slot_front[]. */
static unsigned char xpkit_kind[XPKIT_VIEWS];
static unsigned xpkit_requested[XPKIT_VIEWS];      /* MFD/SD/EFB: frame a redraw was requested for */
static double xpkit_requested_at[XPKIT_VIEWS];
/* Upload budget of the PFD/ND views (upload path only). */
static unsigned xpkit_frame_no, xpkit_grant[4], xpkit_waiting_since[4];
static unsigned char xpkit_grant_used[4];
/* Zero-copy for this X-Plane session: 0 not probed yet, 1 probe passed, -1 upload path only. */
static int xpkit_zero_copy;
#if APL
static unsigned char xpkit_front[XPKIT_VIEWS];
static XpKitSurface xpkit_surface[XPKIT_VIEWS][XPKIT_SURFACES];
static GLuint xpkit_surface_tex[XPKIT_VIEWS][XPKIT_SURFACES];
static XpKitSurface xpkit_surface_bound[XPKIT_VIEWS][XPKIT_SURFACES];   /* surface each texture samples */
#endif
static double xpkit_now(void) {
#if IBM
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter); QueryPerformanceFrequency(&frequency);
    return (double)counter.QuadPart/(double)frequency.QuadPart;
#else
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+t.tv_nsec*1e-9;
#endif
}
#if IBM
#include "a380x_xpkit_windows.inc"
#include "a380x_xpkit_slots.inc"
static unsigned xpkit_slot_front[XPKIT_SLOT_VIEWS];   /* xpkit_kind 3: the shared texture of each view */
#endif
static int xpkit_get_health(void *refcon) { return *(int *)refcon; }
#if APL
/* SkunkCrafts replaces files through a regular temporary file, so the
 * executable bit of the out-of-process renderer is not preserved.  Restore
 * execute permission only on the expected, non-symlink regular file. */
static int xpkit_prepare_helper(const char *path) {
    struct stat st;
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0) return 0;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<=0) { close(fd); return 0; }
    if(!(st.st_mode&S_IXUSR)) {
        mode_t mode=(st.st_mode&0777)|((st.st_mode&0444)>>2);
        if(fchmod(fd,mode)) { close(fd); return 0; }
    }
    close(fd);
    return access(path,X_OK)==0;
}
static int xpkit_spawn(void) {
    char *argv[]={xpkit_helper_path,xpkit_shared_path,xpkit_assets_path,xpkit_system_path,NULL};
    posix_spawn_file_actions_t actions;
    int failed;
    if(posix_spawn_file_actions_init(&actions)) { xpkit_pid=0; return 0; }
    /* the memory-only region as the helper's descriptor 3 (dup2 clears close-on-exec on the copy) */
    if(xpkit_shared_fd>=0 && posix_spawn_file_actions_adddup2(&actions,xpkit_shared_fd,XPKIT_SHARED_CHILD_FD)) {
        posix_spawn_file_actions_destroy(&actions); xpkit_pid=0; return 0;
    }
    failed=posix_spawn(&xpkit_pid,xpkit_helper_path,&actions,NULL,argv,environ);
    posix_spawn_file_actions_destroy(&actions);
    if(failed) { xpkit_pid=0; return 0; }
    return 1;
}
/* An unlinked, memory-only shared memory object of the region's size (descriptor above 9, close-on-exec), or -1. */
static int xpkit_shm_create(size_t size) {
    char name[32];
    int fd,high;
    for(int attempt=0;attempt<8;++attempt) {
        snprintf(name,sizeof(name),"/a380x-ck-%d-%d",(int)getpid(),attempt);
        fd=shm_open(name,O_RDWR|O_CREAT|O_EXCL,0600);
        if(fd>=0) break;
        if(errno!=EEXIST) return -1;
    }
    if(fd<0) return -1;
    high=fcntl(fd,F_DUPFD_CLOEXEC,10);
    close(fd);
    if(high<0) { shm_unlink(name); return -1; }
    if(ftruncate(high,(off_t)size)) { close(high); shm_unlink(name); return -1; }
    shm_unlink(name);   /* reachable only through descriptors and mappings from now on: nothing is left behind */
    return high;
}
/* 1 when the helper is gone (reaped here, or no longer our child); status for the log. */
static int xpkit_helper_gone(int *status) {
    pid_t r=waitpid(xpkit_pid,status,WNOHANG);
    return r==xpkit_pid || (r<0 && errno==ECHILD);
}
static void xpkit_kill_helper(void) {
    int status;
    if(xpkit_pid>0 && waitpid(xpkit_pid,&status,WNOHANG)==0) { kill(xpkit_pid,SIGKILL); waitpid(xpkit_pid,&status,0); }
}

/* ---- zero-copy surfaces (a380x_xpkit_surface.h) ---- */
static void xpkit_surfaces_release(void) {
    for(int v=0;v<XPKIT_VIEWS;++v) for(int i=0;i<XPKIT_SURFACES;++i) {
        if(xpkit_surface_tex[v][i]) { glDeleteTextures(1,&xpkit_surface_tex[v][i]); xpkit_surface_tex[v][i]=0; }
        xpkit_surface_bound[v][i]=NULL;
        if(xpkit_surface[v][i]) { xpkit_surface_release(xpkit_surface[v][i]); xpkit_surface[v][i]=NULL; }
        if(xpkit_shared) atomic_store(&xpkit_shared->surface_id[v][i],0);
    }
    if(xpkit_shared) for(int v=0;v<XPKIT_VIEWS;++v) atomic_store(&xpkit_shared->surface_mode[v],0);
}
/* Once per enable, before the helper starts. surface_mode turns 1 only once the probe has passed. */
static void xpkit_surfaces_create(void) {
    if(xpkit_zero_copy<0 || !xpkit_shared) return;
    for(int v=0;v<XPKIT_VIEWS;++v) for(int i=0;i<XPKIT_SURFACES;++i) {
        XpKitSurface s=xpkit_surface_create(xpkit_view_width(v),xpkit_view_height(v));
        if(!s) {
            xpkit_surfaces_release(); xpkit_zero_copy=-1;
            XPLMDebugString("A380X xp-kit: IOSurfaceCreate failed; display path: texture upload.\n");
            return;
        }
        xpkit_surface[v][i]=s;
        atomic_store(&xpkit_shared->surface_id[v][i],(uint32_t)xpkit_surface_id(s));
    }
    if(xpkit_zero_copy>0) {
        for(int v=0;v<XPKIT_VIEWS;++v) atomic_store_explicit(&xpkit_shared->surface_mode[v],1,memory_order_release);
        XPLMDebugString("A380X xp-kit: display path: zero-copy IOSurface frames (GL probe passed earlier this session).\n");
    }
}
/* Zero-copy off for the session: the helper re-captures every view into the pixel arrays. Surfaces a
 * texture may still reference stay allocated until the plugin is disabled. */
static void xpkit_zero_copy_off(const char *why) {
    char line[320];
    xpkit_zero_copy=-1;
    if(xpkit_shared) for(int v=0;v<XPKIT_VIEWS;++v) atomic_store_explicit(&xpkit_shared->surface_mode[v],0,memory_order_release);
    for(int v=0;v<XPKIT_VIEWS;++v) if(xpkit_kind[v]==2) { xpkit_kind[v]=0; xpkit_uploaded[v]=0; }
    snprintf(line,sizeof(line),"A380X xp-kit: zero-copy display frames unavailable (%s); display path: texture upload "
             "(at most %d PFD/ND uploads per frame).\n",why,XPKIT_UPLOADS_PER_FRAME);
    XPLMDebugString(line);
}
/* First device draw (GL current): prove that this context samples a CPU-written IOSurface. */
static void xpkit_zero_copy_probe(void) {
    char why[160]; int names[2]; unsigned textures[2]; int passed;
    if(xpkit_zero_copy || !xpkit_surface[0][0]) return;
    XPLMGenerateTextureNumbers(names,2); textures[0]=(unsigned)names[0]; textures[1]=(unsigned)names[1];
    passed=xpkit_surface_probe(getenv("A380X_XPKIT_FORCE_UPLOAD")!=NULL,textures,why,sizeof(why));
    glDeleteTextures(2,(const GLuint *)textures);
    /* No texture samples a surface before the probe passed: free them (about 200 MB) right away. */
    if(!passed) { xpkit_zero_copy_off(why); xpkit_surfaces_release(); return; }
    xpkit_zero_copy=1;
    if(xpkit_shared) for(int v=0;v<XPKIT_VIEWS;++v) atomic_store_explicit(&xpkit_shared->surface_mode[v],1,memory_order_release);
    XPLMDebugString("A380X xp-kit: display path: zero-copy IOSurface frames (GL probe passed, no texture uploads).\n");
}
/* The rectangle texture sampling surface [view][index], attached lazily with CGLTexImageIOSurface2D. */
static GLuint xpkit_surface_texture(int view,int index) {
    XpKitSurface s=xpkit_surface[view][index];
    if(!s) return 0;
    if(xpkit_surface_tex[view][index] && xpkit_surface_bound[view][index]==s) return xpkit_surface_tex[view][index];
    if(!xpkit_surface_tex[view][index]) { int name; XPLMGenerateTextureNumbers(&name,1); xpkit_surface_tex[view][index]=(GLuint)name; }
    if(!xpkit_surface_attach(xpkit_surface_tex[view][index],s,xpkit_view_width(view),xpkit_view_height(view))) return 0;
    xpkit_surface_bound[view][index]=s;
    return xpkit_surface_tex[view][index];
}
#endif
static int xpkit_native_get(void *refcon) { (void)refcon; return xpkit_native_selected; }
static void xpkit_native_set(void *refcon,int value) {
    (void)refcon;
    if((value!=0)==xpkit_native_selected) return;
    xpkit_native_selected=value!=0;
    XPLMDebugString(xpkit_native_selected?"A380X displays: PFD/ND drawn natively by the plugin (batched)\n"
                                         :"A380X displays: PFD/ND from the web renderer\n");
}
static int xpkit_native_command(XPLMCommandRef cmd,XPLMCommandPhase phase,void *refcon) {
    (void)cmd;
    if(phase==xplm_CommandBegin) xpkit_native_set(refcon,!xpkit_native_selected);
    return 1;
}
static void xpkit_init(void) {
    int i; char name[128];
    xpkit_clock=XPLMFindDataRef("sim/time/total_flight_time_sec");
    for(i=0;i<ARRAY_LEN(xpkit_health);++i) {
        snprintf(name,sizeof(name),"a380x/xp12/xpkit/%s",xpkit_health_names[i]);
        xpkit_health_refs[i]=XPLMRegisterDataAccessor(name,xplmType_Int,0,xpkit_get_health,NULL,
            NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,&xpkit_health[i],NULL);
    }
    xpkit_native_ref=XPLMRegisterDataAccessor("a380x/xp12/displays/native_pfd_nd",xplmType_Int,1,xpkit_native_get,
        xpkit_native_set,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL);
    xpkit_native_cmd=XPLMCreateCommand("a380x/xp12/displays/toggle_native_pfd_nd","Displays: toggle native PFD/ND (plugin-drawn) and web PFD/ND");
    XPLMRegisterCommandHandler(xpkit_native_cmd,xpkit_native_command,1,NULL);
    xpkit_nd_init();
    xpkit_pfd_init();
    xpkit_efb_init();
}
static void xpkit_stop(void) {
#if IBM
    xpkit_windows_stop();
#else
    if(xpkit_pid>0) {
        int status, n; kill(xpkit_pid,SIGTERM);
        for(n=0;n<20;++n) {
            pid_t r=waitpid(xpkit_pid,&status,WNOHANG);
            if(r!=0) break;
            struct timespec pause={0,5000000}; nanosleep(&pause,NULL);
        }
        if(n==20) { kill(xpkit_pid,SIGKILL); waitpid(xpkit_pid,&status,0); }
    }
    xpkit_pid=0;
    xpkit_surfaces_release();
    if(xpkit_shared) munmap(xpkit_shared,sizeof(*xpkit_shared));
    xpkit_shared=NULL;
    if(xpkit_shared_fd>=0) { close(xpkit_shared_fd); xpkit_shared_fd=-1; }
    else if(xpkit_shared_path[0]) unlink(xpkit_shared_path);
    xpkit_shared_path[0]=0;
#endif
    for(int i=0;i<10;++i) xpkit_health[i]=0;
    for(int i=13;i<19;++i) xpkit_health[i]=0;
    xpkit_efb_reset();
    xpkit_nd_reset();
    memset(xpkit_uploaded,0,sizeof(xpkit_uploaded));
    memset(xpkit_kind,0,sizeof(xpkit_kind));
    memset(xpkit_requested,0,sizeof(xpkit_requested));
    memset(xpkit_waiting_since,0,sizeof(xpkit_waiting_since));
    xpkit_logged=0;
    xpkit_web=XPKIT_WEB_NONE; a380x_xpkit_sup_reset(&xpkit_sup); xpkit_hold_native=0;
}
/* The web displays cannot run here: the pilot reads once why and what helps, as soon as the flight has begun (nobody sees a
 * line while X-Plane loads). The simple tablet shows it too. */
static const char *xpkit_advice, *xpkit_advised;   /* what is to be said, what has been said: the flyPad's Aircraft Check shows it */
static const char *xpkit_advice;
#if IBM
#define XPKIT_ADVICE(status) a380x_xpkit_sup_advice(1,status)
#else
#define XPKIT_ADVICE(status) a380x_xpkit_sup_advice(0,status)
#endif
static void xpkit_advise(void) {
    static int said;
    if(!xpkit_advice || !xpkit_clock || XPLMGetDataf(xpkit_clock)<10.0f) return;
    if(!said) { said=1; XPLMSpeakString(xpkit_advice); a380x_efb_tell(A380X_EFB_NOTICE,xpkit_advice); }
    xpkit_advised=xpkit_advice; xpkit_advice=NULL;
    xpkit_advice=NULL;
}
static void xpkit_start(void) {
    char plugin[2048], *slash;
#if IBM
    char helper[2304], assets[2304], system[2048];
#else
    int fd;
#endif
    xpkit_stop();
    XPLMGetPluginInfo(XPLMGetMyID(),NULL,plugin,NULL,NULL);
    slash=strrchr(plugin,'/');
#if IBM
    { char *backslash=strrchr(plugin,'\\'); if(backslash && (!slash||backslash>slash))slash=backslash; }
#endif
    if(!slash) return;
    *slash=0;
#if IBM
    snprintf(helper,sizeof(helper),"%s/A380XDisplayHost.exe",plugin);
    snprintf(assets,sizeof(assets),"%s/xp-kit",plugin);
    XPLMGetSystemPath(system);
    if(!xpkit_windows_start(helper,assets,system,a380x_xpkit_sup_png(&xpkit_sup))) {
        XPLMDebugString("A380X xp-kit: Windows helper could not start; native PFD/ND (inspect aircraft plugin files and display-host.log).\n");
        xpkit_advice=XPKIT_ADVICE(0);
        xpkit_stop();return;
    }
#else
    snprintf(xpkit_helper_path,sizeof(xpkit_helper_path),"%s/A380XDisplayHost",plugin);
    snprintf(xpkit_assets_path,sizeof(xpkit_assets_path),"%s/xp-kit",plugin);
    if(!xpkit_prepare_helper(xpkit_helper_path)) {
        xpkit_advice=XPKIT_ADVICE(0);
        XPLMDebugString("A380X xp-kit: display helper absent; native PFD/ND.\n"); return;
    }
    xpkit_shared_fd=xpkit_shm_create(sizeof(A380XXpKitShared));
    if(xpkit_shared_fd>=0) {
        snprintf(xpkit_shared_path,sizeof(xpkit_shared_path),"fd:%d",XPKIT_SHARED_CHILD_FD);
        xpkit_shared=mmap(NULL,sizeof(*xpkit_shared),PROT_READ|PROT_WRITE,MAP_SHARED,xpkit_shared_fd,0);
    } else {
        strcpy(xpkit_shared_path,"/tmp/a380x-cockpit-XXXXXX");
        fd=mkstemp(xpkit_shared_path);
        if(fd<0) { xpkit_shared_path[0]=0; return; }
        if(ftruncate(fd,sizeof(A380XXpKitShared))) { close(fd); xpkit_stop(); return; }
        xpkit_shared=mmap(NULL,sizeof(*xpkit_shared),PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
        close(fd);
    }
    if(xpkit_shared==MAP_FAILED) { xpkit_shared=NULL; xpkit_stop(); return; }
    memset(xpkit_shared,0,sizeof(*xpkit_shared));
    xpkit_shared->magic=XPKIT_MAGIC; xpkit_shared->version=XPKIT_VERSION;
    for(int v=0;v<XPKIT_VIEWS;++v) atomic_store(&xpkit_shared->surface_front[v],XPKIT_SURFACE_PIXELS);
    xpkit_surfaces_create();
    XPLMGetSystemPath(xpkit_system_path);
    if(!xpkit_spawn()) {
        XPLMDebugString("A380X xp-kit: display helper could not be started; native PFD/ND.\n");
        xpkit_stop(); return;
    }
#endif
    xpkit_web=XPKIT_WEB_RUNNING; a380x_xpkit_sup_reset(&xpkit_sup); xpkit_hold_native=0;
    xpkit_health[0]=1; xpkit_last_state=xpkit_last_slow=0; xpkit_loop_time=0;
    a380x_xpkit_sup_spawned(&xpkit_sup,xpkit_now(),0,0.0);
    XPLMDebugString("A380X xp-kit: aircraft-local display renderer started (no web server).\n");
}
static void xpkit_shutdown(void) {
    int i; xpkit_stop();
    if(xpkit_native_cmd) XPLMUnregisterCommandHandler(xpkit_native_cmd,xpkit_native_command,1,NULL);
    if(xpkit_native_ref) XPLMUnregisterDataAccessor(xpkit_native_ref);
    xpkit_native_cmd=NULL; xpkit_native_ref=NULL;
    xpkit_efb_shutdown();
    xpkit_nd_shutdown();
    xpkit_pfd_shutdown();
    for(i=0;i<ARRAY_LEN(xpkit_health_refs);++i) if(xpkit_health_refs[i]) {
        XPLMUnregisterDataAccessor(xpkit_health_refs[i]); xpkit_health_refs[i]=NULL;
    }
#if IBM
    xpkit_slots_shutdown(); gb_ring_close();
#endif
    for(i=0;i<XPKIT_VIEWS;++i) if(xpkit_texture[i]) { glDeleteTextures(1,&xpkit_texture[i]); xpkit_texture[i]=0; }
}
typedef struct { char data[XPKIT_JSON_CAP]; size_t size; int failed; } XpKitJson;
/* Text and numbers without printf: most of what is sent every frame. */
static char *xpkit_room(XpKitJson *j,size_t n) {
    if(j->failed || n>=sizeof(j->data)-j->size) { j->failed=1; return NULL; }
    return j->data+j->size;
}
static void xpkit_text(XpKitJson *j,const char *text,size_t n) {
    char *to=xpkit_room(j,n);
    if(to) { memcpy(to,text,n); to[n]=0; j->size+=n; }
}
static void xpkit_digits(XpKitJson *j,double value,int digits) {
    char *to=xpkit_room(j,40);
    if(to) j->size+=(size_t)a380x_json_number(to,value,digits);
}
/* "name":value, */
static void xpkit_pair(XpKitJson *j,const char *name,double value,int digits) {
    xpkit_text(j,"\"",1); xpkit_text(j,name,strlen(name)); xpkit_text(j,"\":",2); xpkit_digits(j,value,digits); xpkit_text(j,",",1);
}
static void xpkit_append(XpKitJson *j,const char *format,...) {
    if(j->failed) return;
    va_list args; va_start(args,format);
    int n=a380x_vformat(j->data+j->size,sizeof(j->data)-j->size,format,args); va_end(args);
    if(n<0 || (size_t)n>=sizeof(j->data)-j->size) j->failed=1; else j->size+=(size_t)n;
}
static void xpkit_number(XpKitJson *j,const char *name,double value) {
    double fbw;
    if(wasm_display_value(name,&fbw)) { xpkit_append(j,"\"%s\":%.17g,",name,fbw); return; }   /* owns & DISPLAYS */
    if(isfinite(value)) xpkit_pair(j,name,value,10);
}
/* What FlyByWire's PFD reads (PFDSimvarPublisher.tsx) that nothing else published (2026-12-01 audit of the
 * installed pfd.html): the MSFS A:vars from X-Plane, in the units the page asks for, and the FMS speeds and
 * minimums. The sidestick position is X-Plane's stick (FlyByWire's own L:var of it replaces it while it owns the
 * displays). The sidestick cross shows on the ground with an engine running (GENERAL ENG COMBUSTION). */
static void xpkit_word(XpKitJson *j,const char *prefix,const char *suffix,double value,int valid);
static XPLMDataRef xpkit_pfd_ref(XPLMDataRef *ref,const char *name) { if(!*ref) *ref=XPLMFindDataRef(name); return *ref; }
static double xpkit_pfd_f(XPLMDataRef *ref,const char *name,int index) {
    XPLMDataRef r=xpkit_pfd_ref(ref,name);
    if(!r) return NAN;
    {
        XPLMDataTypeID t=XPLMGetDataRefTypes(r);
        if(t&xplmType_FloatArray) { float v=0; return XPLMGetDatavf(r,&v,index,1)==1?v:NAN; }
        if(t&xplmType_IntArray) { int v=0; return XPLMGetDatavi(r,&v,index,1)==1?v:NAN; }
        if(t&xplmType_Double) return XPLMGetDatad(r);
        if(t&xplmType_Float) return XPLMGetDataf(r);
        if(t&xplmType_Int) return XPLMGetDatai(r);
    }
    return NAN;
}
/* X-Plane OpenGL world (x east, y up, z south) -> body (right, up, forward), as simvars.lua's to_body. */
static void xpkit_pfd_to_body(double e,double u,double n,double psi,double th,double ph,double *r3,double *f2) {
    double f=n*cos(psi)+e*sin(psi), r=e*cos(psi)-n*sin(psi);
    double f_=f*cos(th)+u*sin(th), u2=u*cos(th)-f*sin(th);
    *r3=r*cos(ph)-u2*sin(ph); *f2=f_;
}
/* FD orders: the same test for the words and for their "no computed data" (xpkit_pfd_inputs). */
typedef struct { int roll, pitch, yaw; double yaw_command; } XpKitFd;
static XpKitFd xpkit_fd_orders(void) {
    const A380XGuidanceState *g=&guidance;
    XpKitFd fd; int lat;
    fd.roll=g->initialized && g->guidance_valid && !g->fd_bars_hidden && isfinite(g->fd_roll_error_deg);
    fd.pitch=fd.roll && g->vertical_guidance_selected && isfinite(g->fd_pitch_error_deg);
    /* FD yaw bar (FDYawBar: -cmd x 0.44 px, as the v2024.1 PFD's A32NX_FLIGHT_DIRECTOR_YAW): RWY, FLARE, ROLL OUT */
    lat=(int)lround(wasm_get_lvar("A32NX_FMA_LATERAL_MODE",0.0));
    fd.yaw=wasm_owned(A380X_WASM_OWNS_AUTOPILOT) && (lat==40 || lat==41 || lat==33 || lat==34);
    fd.yaw_command=wasm_get_lvar("A32NX_FLIGHT_DIRECTOR_YAW",0.0);
    if(afsl_active()) {
        /* A380XAFS: its pedal order (+1 full right). The bar moves -cmd x 0.44 px, so a right order is a negative
         * command; 20 per full pedal (8.8 px). TODO: confirm the scale against the real yaw bar. */
        fd.yaw=afsl_state()->fd_yaw_valid && (g->fd1 || g->fd2);
        fd.yaw_command=fd.yaw ? -20.0*afsl_state()->fd_yaw_cmd : 0.0;
    }
    fd.yaw=fd.yaw && isfinite(fd.yaw_command);
    return fd;
}
/* Plain L:vars and A:vars only: this is the state's "numbers" object. An ARINC word (xpkit_word) put here reaches the page as
 * an array and is never valid; words go into xpkit_pfd_words. */
static void xpkit_pfd_inputs(XpKitJson *j) {
    static XPLMDataRef burning,psi,theta,phi,vx,vy,vz,ax,ay,az,aoa,trim,trim_up,trim_dn,true_psi,om,mm,im,lat,lon,nav_hz,
        nav_dme,nav_has_dme,yoke_roll,yoke_pitch;
    char name[64];
    double d=3.14159265358979323846/180.0, p,t,r,right,fwd,v;
    const double north=guidance.true_heading?a380x_magvar_here():0;   /* the pages' scales are true while TRUE is selected (bridge.js) */
    int i,mode;
    for(i=0;i<4;++i) {
        snprintf(name,sizeof(name),"GENERAL ENG COMBUSTION:%d",i+1);
        xpkit_number(j,name,xpkit_pfd_f(&burning,"sim/flightmodel2/engines/engine_is_burning_fuel",i)!=0);
    }
    p=xpkit_pfd_f(&psi,"sim/flightmodel/position/psi",0)*d;
    t=xpkit_pfd_f(&theta,"sim/flightmodel/position/theta",0)*d;
    r=xpkit_pfd_f(&phi,"sim/flightmodel/position/phi",0)*d;
    if(isfinite(p)&&isfinite(t)&&isfinite(r)) {
        /* sideslip (+ = moving right of the nose) and the lateral specific force in g (the "ball", + right) */
        xpkit_pfd_to_body(xpkit_pfd_f(&vx,"sim/flightmodel/position/local_vx",0),xpkit_pfd_f(&vy,"sim/flightmodel/position/local_vy",0),
                          -xpkit_pfd_f(&vz,"sim/flightmodel/position/local_vz",0),p,t,r,&right,&fwd);
        if(isfinite(right)&&isfinite(fwd)&&(fabs(right)+fabs(fwd))>1.0) xpkit_number(j,"INCIDENCE BETA",atan2(right,fwd)/d);
        else xpkit_number(j,"INCIDENCE BETA",0);
        xpkit_pfd_to_body(xpkit_pfd_f(&ax,"sim/flightmodel/position/local_ax",0),xpkit_pfd_f(&ay,"sim/flightmodel/position/local_ay",0)+9.80665,
                          -xpkit_pfd_f(&az,"sim/flightmodel/position/local_az",0),p,t,r,&right,&fwd);
        if(isfinite(right)) xpkit_number(j,"ACCELERATION BODY X",right/9.80665);
    }
    xpkit_number(j,"INCIDENCE ALPHA",xpkit_pfd_f(&aoa,"sim/flightmodel2/misc/AoA_angle_degrees",0));
    /* THS (PitchTrimDisplay: radians, + nose up) from X-Plane's trim and the ACF stabiliser travel */
    v=xpkit_pfd_f(&trim,"sim/cockpit2/controls/elevator_trim",0);
    if(isfinite(v)) {
        double up=xpkit_pfd_f(&trim_up,"sim/aircraft/controls/acf_hstb_trim_up",0), dn=xpkit_pfd_f(&trim_dn,"sim/aircraft/controls/acf_hstb_trim_dn",0);
        double range=v>=0?up:dn;
        if(!(range>0.5)) range=12.0;
        xpkit_number(j,"ELEVATOR TRIM POSITION",v*range*d);
    }
    xpkit_number(j,"GPS GROUND TRUE HEADING",fmod(xpkit_pfd_f(&true_psi,"sim/flightmodel/position/true_psi",0)+360.0,360.0));
    xpkit_number(j,"GPS GROUND TRUE TRACK",a380x_track_here(0));
    xpkit_number(j,"L:A32NX_PUSH_TRUE_REF",guidance.true_heading);
    xpkit_number(j,"MARKER BEACON STATE",xpkit_pfd_f(&im,"sim/cockpit2/radios/indicators/inner_marker_lit",0)>0?3:
                 xpkit_pfd_f(&mm,"sim/cockpit2/radios/indicators/middle_marker_lit",0)>0?2:
                 xpkit_pfd_f(&om,"sim/cockpit2/radios/indicators/outer_marker_lit",0)>0?1:0);
    xpkit_number(j,"PLANE LATITUDE",xpkit_pfd_f(&lat,"sim/flightmodel/position/latitude",0));
    xpkit_number(j,"PLANE LONGITUDE",xpkit_pfd_f(&lon,"sim/flightmodel/position/longitude",0));
    /* the ILS receiver (MMR = X-Plane's NAV 1): LS frequency and DME on the PFD */
    xpkit_number(j,"NAV FREQUENCY:3",xpkit_pfd_f(&nav_hz,"sim/cockpit2/radios/actuators/nav1_frequency_hz",0)/100.0);
    xpkit_number(j,"NAV HAS DME:3",xpkit_pfd_f(&nav_has_dme,"sim/cockpit2/radios/indicators/nav1_has_dme",0)!=0);
    xpkit_number(j,"NAV DME:3",xpkit_pfd_f(&nav_dme,"sim/cockpit2/radios/indicators/nav1_dme_distance_nm",0));
    {   /* LS deviation in the pages' units (LandingSystemIndicator.tsx, the ND's G/S scale): LOC 0.8 deg per dot, + = fly
         * right; G/S 0.4 deg per dot, + = aircraft above. One receiver for both PFDs, as FlyByWire's. */
        const A380XIlsInputs *ls=&guidance_inputs.ils[0];
        xpkit_number(j,"L:A32NX_RADIO_RECEIVER_LOC_IS_VALID",ls->loc_valid);
        xpkit_number(j,"L:A32NX_RADIO_RECEIVER_LOC_DEVIATION",ls->loc_valid?ls->loc_deviation_dots*0.8:0);
        xpkit_number(j,"L:A32NX_RADIO_RECEIVER_GS_IS_VALID",ls->gs_valid);
        xpkit_number(j,"L:A32NX_RADIO_RECEIVER_GS_DEVIATION",ls->gs_valid?-ls->gs_deviation_dots*0.4:0);
    }
    /* the LOC / G/S scale is dark in this half second (excessive deviation below 200 ft, with the AUTOLAND light; animation-clock.js) */
    xpkit_number(j,"L:A380X_XP_LS_DARK",glare.land_mode && fmodf(glare.flash_time,1.0f)>=0.5f ? (glare.autoland_mask>>1)&3 : 0);
    /* ROSE LS on the NDs: the F/O's shows MMR 1 (index 3), the captain's MMR 2 (index 4) */
    for(i=0;i<2;++i) {
        const Side *s=&refs.side[i]; const A380XIlsInputs *ls=&guidance_inputs.ils[i]; const int n=3+i;
#define XPN(simvar,value) do { snprintf(name,sizeof(name),simvar ":%d",n); xpkit_number(j,name,value); } while(0)
        XPN("NAV ACTIVE FREQUENCY",s->nav_frequency_mhz);
        XPN("NAV HAS NAV",s->loc_valid);
        XPN("NAV OBS",s->loc_valid && isfinite(ls->course_deg)?fmod(ls->course_deg+north+360.0,360.0):0);
        XPN("NAV RADIAL ERROR",s->loc_valid?s->loc_dots*0.8:0);
        if(i) { XPN("NAV HAS DME",s->nav_dme_valid); XPN("NAV DME",s->nav_dme_valid?s->nav_dme_nm:0); }
#undef XPN
    }
    /* Flight phases: V1/VR marks, THS display after landing, landing-elevation band, QNH/STD reminder */
    xpkit_number(j,"L:A32NX_FWC_FLIGHT_PHASE",published.flight_phase);
    if(!wd.active) {   /* FlyByWire's echo of the same values while its modules run */
        xpkit_number(j,"L:A32NX_FMGC_FLIGHT_PHASE",fms_feed.phase_valid?fms_feed.phase:0);
        for(i=0;i<4;++i) {   /* thrust lever angles (IDLE 0, CL 25, FLX/MCT 35, TOGA 45): tail-strike pitch limit, THS display */
            snprintf(name,sizeof(name),"L:A32NX_AUTOTHRUST_TLA:%d",i+1);
            xpkit_number(j,name,thr.core.tla[i]);
        }
    }
    {   /* FD orders the AFS does not give: ARINC 429 "no computed data" (SSM 1 = 1 << 32). A word published as invalid is a
         * failure warning: a red FD flag on both PFDs at the gate. The valid orders are in the words (xpkit_guidance_words). */
        const XpKitFd fd=xpkit_fd_orders();
        for(int unit=1;unit<=3;++unit) for(i=1;i<=2;++i) {
            snprintf(name,sizeof(name),"L:A32NX_PRIM_%d_ROLL_FD_COMMAND_%d",unit,i); if(!fd.roll) xpkit_number(j,name,4294967296.0);
            snprintf(name,sizeof(name),"L:A32NX_PRIM_%d_PITCH_FD_COMMAND_%d",unit,i); if(!fd.pitch) xpkit_number(j,name,4294967296.0);
            snprintf(name,sizeof(name),"L:A32NX_PRIM_%d_YAW_FD_COMMAND_%d",unit,i); if(!fd.yaw) xpkit_number(j,name,4294967296.0);
        }
    }
    /* sidestick (FBW: X + right, Y + aft = X-Plane's yoke ratios) */
    xpkit_number(j,"L:A32NX_SIDESTICK_POSITION_X",xpkit_pfd_f(&yoke_roll,"sim/joystick/yoke_roll_ratio",0));
    xpkit_number(j,"L:A32NX_SIDESTICK_POSITION_Y",xpkit_pfd_f(&yoke_pitch,"sim/joystick/yoke_pitch_ratio",0));
    /* FMS: V1 / VR marks, DH / MDA (FBW: -1 = no DH) */
    xpkit_number(j,"L:AIRLINER_V1_SPEED",fms_feed.valid?fms_feed.v1_knots:0);
    xpkit_number(j,"L:AIRLINER_VR_SPEED",fms_feed.valid?fms_feed.vr_knots:0);
    mode=fms_feed.valid?fms_feed.minimum_mode:0;
    xpkit_number(j,"L:AIRLINER_DECISION_HEIGHT",mode==1?fms_feed.minimum_ft:-1);
    xpkit_number(j,"L:AIRLINER_MINIMUM_DESCENT_ALTITUDE",mode==2?fms_feed.minimum_ft:0);
    /* FMA "FLX +nn" (FBW PFD flexTemp; 0 = none, 0.1 = FLEX 0 degC): it showed "FLX +0" with 50 entered (2026-12-15) */
    if(fmsa_initialized) {
        A380XFmsValue fx=a380x_fms_get(&fmsa_fms,A380X_FMS_PLAN_ACTIVE,A380X_FMS_F_FLEX_TEMP);
        xpkit_number(j,"L:A32NX_AIRLINER_TO_FLEX_TEMP",fx.has && isfinite(fx.v) ? (fx.v==0.0 ? 0.1 : fx.v) : 0.0);
    } else xpkit_number(j,"L:A32NX_AIRLINER_TO_FLEX_TEMP",0.0);
    xpkit_number(j,"L:A32NX_FM1_HEALTHY_DISCRETE",fms_feed.valid);
    xpkit_number(j,"L:A32NX_FM2_HEALTHY_DISCRETE",fms_feed.valid);
    xpkit_number(j,"L:A32NX_SPEEDS_MANAGED_PFD",fms_feed.valid && fms_feed.managed_speed_valid ? fms_feed.managed_speed_knots : 0);
    /* LS course pointer on the heading scale (-1: none) and the L/DEV scale (LS pb, a non-ILS FMS approach) */
    for(i=0;i<2;++i) {
        const A380XIlsInputs *ils=&guidance_inputs.ils[i];
        if(i==0) xpkit_number(j,"L:A32NX_FM_LS_COURSE",ils->valid && isfinite(ils->course_deg) ? fmod(ils->course_deg+north+360.0,360.0) : -1);
        xpkit_number(j,i?"L:A32NX_FMGC_R_LDEV_REQUEST":"L:A32NX_FMGC_L_LDEV_REQUEST",
                     (i?guidance.ls2:guidance.ls1) && !ils->valid && fms_feed.valid && fms_feed.route_valid &&
                     fms_feed.phase==A380X_FMS_PHASE_APPROACH);
    }
    /* sideslip target (engine-out beta target): not modelled, inactive */
    xpkit_number(j,"L:A32NX_BETA_TARGET_ACTIVE",0);
    xpkit_number(j,"L:A32NX_BETA_TARGET",0);
    /* EGPWS alert words: xpkit_taws_words */
    /* FWS lines in the PFD's lower area (FwsPfdPublisher): memo lines 1-3, limitations 1-8, FlyByWire codes */
    {
        const FwsStatusLists *lists=&fwsa_fws.status;
        int up=fwsa_available();
        for(i=0;i<3;++i) {
            snprintf(name,sizeof(name),"L:A32NX_PFD_MEMO_LINE_%d",i+1);
            xpkit_number(j,name,up && i<fwsa_fws.memo_pfd_count ? (double)fwsa_fws.memo_pfd[i] : 0);
        }
        for(i=0;i<8;++i) {
            snprintf(name,sizeof(name),"L:A32NX_PFD_LIMITATIONS_LINE_%d",i+1);
            xpkit_number(j,name,up && (unsigned)i<lists->limitations_pfd.n ? (double)lists->limitations_pfd.id[i] : 0);
        }
        /* FwsPfdAvailabilityChecker: without FWS 1/2 healthy and an AFDX path to them the page shows MEMO NOT AVAIL
         * and LIMITATIONS NOT AVAIL instead of the lines. FWS health is this plugin's FWS (the SD's source, FlyByWire
         * v2024.1's FWS is JavaScript); the AFDX switches are FlyByWire's (replacement hook) or reachable. */
        xpkit_number(j,"L:A32NX_FWS1_IS_HEALTHY",up);
        xpkit_number(j,"L:A32NX_FWS2_IS_HEALTHY",up);
        xpkit_number(j,"L:A32NX_AFDX_3_1_REACHABLE",1);
        xpkit_number(j,"L:A32NX_AFDX_13_11_REACHABLE",1);
        xpkit_number(j,"L:A32NX_AFDX_4_2_REACHABLE",1);
        xpkit_number(j,"L:A32NX_AFDX_14_12_REACHABLE",1);
    }
    /* CPIOMs C3 / D2 / E3 powered with the FMS */
    xpkit_number(j,"L:A32NX_CPIOM_C3_AVAIL",fms_feed.valid);
    xpkit_number(j,"L:A32NX_CPIOM_D2_AVAIL",fms_feed.valid);
    xpkit_number(j,"L:A32NX_CPIOM_E3_AVAIL",fms_feed.valid);
}
static void xpkit_word(XpKitJson *j,const char *prefix,const char *suffix,double value,int valid) {
    if(wd.active) {   /* FlyByWire's word of that name (owns & DISPLAYS) */
        char name[200]; double raw;
        snprintf(name,sizeof(name),"%s%s",prefix,suffix);
        if(wasm_display_value(name,&raw)) wasm_display_word(raw,&value,&valid);
    }
    xpkit_text(j,"\"",1); xpkit_text(j,prefix,strlen(prefix)); xpkit_text(j,suffix,strlen(suffix)); xpkit_text(j,"\":[",3);
    xpkit_digits(j,isfinite(value)?value:0,10);
    if(valid && isfinite(value)) xpkit_text(j,",true],",7); else xpkit_text(j,",false],",8);
}
#define XPKIT_BIT(n,condition) ((condition)?(UINT32_C(1)<<((n)-1)):0)
static int ndl_is_rwy_ahead(void);   /* a380x_nd_lines.inc */
/* The PFD's ARINC 429 words beside the guidance words (the state's "words" object). */
static void xpkit_pfd_words(XpKitJson *j) {
    const A380XFmsOutputs *fms=fmsa_initialized?a380x_fms_outputs(&fmsa_fms):NULL;
    double ta=fmsa_initialized?fmsa_perf(A380X_FMS_F_TRANS_ALT):0, tl=fmsa_initialized?fmsa_perf(A380X_FMS_F_TRANS_FL):0;
    int elevation=fms_feed.valid && fms && fms->landing_elevation_valid && isfinite(fms->landing_elevation_ft);
    for(int unit=1;unit<=2;++unit) {
        char prefix[40]; snprintf(prefix,sizeof(prefix),"L:A32NX_FM%d_",unit);
        xpkit_word(j,prefix,"TRANS_ALT",ta,ta>0);
        xpkit_word(j,prefix,"TRANS_LVL",tl,tl>0);   /* FL (the PFD compares it x 100 in descent) */
        xpkit_word(j,prefix,"LANDING_ELEVATION",elevation?fms->landing_elevation_ft:0,elevation);   /* band on the altitude tape */
        xpkit_word(j,prefix,"NAV_DISCRETE",0,fms_feed.valid);   /* no manual tuning: the ND's ident without the RMP "R" */
    }
    xpkit_word(j,"L:A32NX_OANS_","WORD_1",XPKIT_BIT(11,ndl_is_rwy_ahead()),1);
    for(int unit=1;unit<=2;++unit) {   /* FWC word 126: 17 stall warning, 28 on ground (STALL on the PFD, the rudder trim's failed-engine case) */
        char prefix[40]; snprintf(prefix,sizeof(prefix),"L:A32NX_FWC_%d_",unit);
        xpkit_word(j,prefix,"DISCRETE_WORD_126",XPKIT_BIT(17,pfd_guidance.stall_warning && !guidance_inputs.on_ground)|XPKIT_BIT(28,guidance_inputs.on_ground),1);
    }
    /* Below: FlyByWire's own values win in xpkit_word() while its modules fly and brake (wasm_display_ours). */
    /* FCDC word 1 (Fcdc.cpp): 11 pitch normal law, 15 pitch direct, 16 lateral normal, 17 lateral direct: the green "=" marks */
    for(int unit=1;unit<=2;++unit) {
        char prefix[40]; int direct=fctl.out.law==A380X_FCTL_LAW_DIRECT;
        snprintf(prefix,sizeof(prefix),"L:A32NX_FCDC_%d_",unit);
        xpkit_word(j,prefix,"DISCRETE_WORD_1",XPKIT_BIT(11,!direct)|XPKIT_BIT(15,direct)|XPKIT_BIT(16,!direct)|XPKIT_BIT(17,direct),1);
    }
    {   /* ROW / ROP (AttitudeIndicatorWarnings): 11 MAX BRAKING (the page adds MAX REVERSE), 14 IF WET: RWY TOO SHORT,
         * 15 RWY TOO SHORT, from the brake-to-vacate core; nothing in pause or replay */
        const XwbBtv *b=&btva.b; int live=btva.bound && !guidance_inputs.paused;
        xpkit_word(j,"L:A32NX_ROW_ROP_","WORD_1",XPKIT_BIT(11,live && (b->rop || b->abrop || b->mrop==1))|
            XPKIT_BIT(14,live && b->row==1)|XPKIT_BIT(15,live && b->row==2),1);
    }
}
static void xpkit_guidance_words(XpKitJson *j) {
    const A380XGuidanceState *g=&guidance;
    uint32_t d1=XPKIT_BIT(11,g->ap1)|XPKIT_BIT(12,g->ap2)|XPKIT_BIT(13,g->fd1)|XPKIT_BIT(14,g->fd2);
    /* Armed modes: ALT 11, G/S 13, CLB 15, DES 16, NAV 22, LOC 23 (FBW A380 PFD B2/C2 cells). */
    uint32_t d2=XPKIT_BIT(11,g->altitude_armed)|XPKIT_BIT(13,g->gs_armed)|XPKIT_BIT(23,g->loc_armed)|
        XPKIT_BIT(15,g->clb_armed)|XPKIT_BIT(16,g->des_armed)|XPKIT_BIT(22,g->nav_armed);
    uint32_t d3=0,d4=0,ats=0;
    switch(g->vertical_mode) {
        case A380X_B1_CLB:d3=XPKIT_BIT(11,1);break;
        case A380X_B1_DES:d3=XPKIT_BIT(12,1);break;
        case A380X_B1_OP_CLB:d3=XPKIT_BIT(13,1);break;
        case A380X_B1_OP_DES:d3=XPKIT_BIT(14,1);break;
        case A380X_B1_VS:d3=XPKIT_BIT(17,1);break;
        case A380X_B1_FPA:d3=XPKIT_BIT(18,1);break;
        case A380X_B1_ALT_STAR:d3=XPKIT_BIT(19,1);break;
        case A380X_B1_ALT:d3=XPKIT_BIT(20,1);break;
        case A380X_B1_GS_STAR:d3=XPKIT_BIT(21,1);break;
        case A380X_B1_GS:d3=XPKIT_BIT(22,1);break;
        /* SRS: takeoff (FMGC) or go-around (autoland, PITCH GA). */
        case A380X_B1_SRS:d3=g->land.go_around_active?XPKIT_BIT(16,1):XPKIT_BIT(15,1);break;
        default:break; /* Unsupported modes are not invented. */
    }
    /* ALT CST(*) / ALT CRZ(*) qualifiers of ALT / ALT* (bit 28 also makes an armed ALT magenta). */
    d3|=XPKIT_BIT(28,g->alt_constraint)|XPKIT_BIT(29,g->alt_cruise&&!g->alt_constraint);
    switch(g->lateral_mode) {
        case A380X_C1_RWY:d4=XPKIT_BIT(11,1)|XPKIT_BIT(18,1);break;   /* the page shows RWY for both together */
        case A380X_C1_NAV:d4=XPKIT_BIT(12,1);break;
        case A380X_C1_LOC_STAR:d4=XPKIT_BIT(13,1);break;
        case A380X_C1_LOC:d4=XPKIT_BIT(14,1);break;
        case A380X_C1_GA_TRK:d4=XPKIT_BIT(15,1);break;
        case A380X_C1_HDG:d4=XPKIT_BIT(16,1);break;
        case A380X_C1_TRACK:d4=XPKIT_BIT(17,1);break;
        case A380X_C1_RWY_TRK:d4=XPKIT_BIT(11,1)|XPKIT_BIT(19,1);break;
        default:break;
    }
    {
        /* PrimFgPublisher.ts bit map: word 1 bit 23 LAND, 27/28/29 LAND 2 / LAND 3 fail-passive (SINGLE) /
         * fail-op (DUAL) capability, only the annunciated one; word 2 bit 28 LAND armed; word 3 bit 24
         * FLARE; word 4 bits 25 ALIGN / 26 ROLL OUT. LAND replaces the G/S and LOC words (BC1Cell). */
        const A380XLandingState *l=&g->land;
        int cap_bit=a380x_land_capability_bit(l->capability);
        if(l->land_active) {
            d3&=~(XPKIT_BIT(21,1)|XPKIT_BIT(22,1)); d4&=~(XPKIT_BIT(13,1)|XPKIT_BIT(14,1));
        }
        d1|=XPKIT_BIT(23,l->land_active)|(cap_bit>=0?XPKIT_BIT(27+cap_bit,1):0);
        d2|=XPKIT_BIT(28,guidance_land_armed());
        d3|=XPKIT_BIT(24,l->land_active && l->flare_active);
        d4|=XPKIT_BIT(25,l->align_active)|XPKIT_BIT(26,l->rollout_active);
    }
    uint32_t d5=XPKIT_BIT(11,g->trk_fpa_mode)|XPKIT_BIT(12,g->mach_mode)|XPKIT_BIT(13,g->true_heading)|
        XPKIT_BIT(14,g->metric_alt)|XPKIT_BIT(17,g->speed_managed)|XPKIT_BIT(18,!g->speed_managed)|XPKIT_BIT(28,g->mode_reversion);
    switch(g->thrust_mode) {
        case A380X_A1A2_MAN_TOGA:ats=XPKIT_BIT(11,1);break;
        case A380X_A1A2_MAN_MCT:case A380X_A1A2_THR_MCT:ats=XPKIT_BIT(12,1);break;
        case A380X_A1A2_MAN_FLEX:ats=XPKIT_BIT(13,1);break;
        case A380X_A1A2_THR_CLB:case A380X_A1A2_THR_NOISE:ats=XPKIT_BIT(14,1);break;   /* FBW PFD has no NOISE text */
        case A380X_A1A2_MAN_THR:case A380X_A1A2_THR_LVR:ats=XPKIT_BIT(15,1);break;
        case A380X_A1A2_THR_IDLE:ats=XPKIT_BIT(16,1);break;
        case A380X_A1A2_A_FLOOR:ats=XPKIT_BIT(17,1);break;
        case A380X_A1A2_TOGA_LK:ats=XPKIT_BIT(18,1);break;
        case A380X_A1A2_SPEED:ats=XPKIT_BIT(19,1);break;
        case A380X_A1A2_MACH:ats=XPKIT_BIT(20,1);break;
        default:break;
    }
    /* FMA line 3 (FBW PrimFgPublisher): bit 25 LVR ASYM, 26 LVR CLB, 27 LVR MCT. THR LK has no bit
     * there; the native PFD and the FWS show it. */
    ats|=XPKIT_BIT(25,g->a3_message==A380X_A3_LVR_ASYM)|XPKIT_BIT(26,g->a3_message==A380X_A3_LVR_CLB)|
        XPKIT_BIT(27,g->a3_message==A380X_A3_LVR_MCT);
    const XpKitFd fd=xpkit_fd_orders();   /* absent orders: "no computed data" in xpkit_pfd_inputs, no word here */
    for(int unit=1;unit<=3;++unit) {
        char prefix[64]; snprintf(prefix,sizeof(prefix),"L:A32NX_PRIM_%d_",unit);
        /* These are display encodings of ONE native controller, not three simulated PRIMs. */
#define XPW(s,v,ok) xpkit_word(j,prefix,s,v,ok)
        XPW("PFD_SELECTED_SPEED",g->speed_target_knots,g->initialized);
        XPW("SELECTED_AIRSPEED",g->selected_speed_knots,g->initialized);
        XPW("SELECTED_MACH",g->selected_mach,g->initialized);
        XPW("SELECTED_HEADING",g->selected_heading_deg,g->initialized && !g->heading_dashes);   /* dashes in the window: no blue mark */
        XPW("SELECTED_TRACK",g->selected_heading_deg,g->initialized && !g->heading_dashes);
        XPW("SELECTED_ALTITUDE",g->selected_altitude_ft,g->initialized);
        XPW("SELECTED_VERTICAL_SPEED",g->selected_vs_fpm,g->initialized);
        XPW("SELECTED_FPA",g->selected_fpa_deg,g->initialized);
        XPW("FG_DISCRETE_WORD_1",d1,g->initialized);
        XPW("FG_DISCRETE_WORD_2",d2,g->initialized);
        XPW("FG_DISCRETE_WORD_3",d3,g->initialized);
        XPW("FG_DISCRETE_WORD_4",d4,g->initialized);
        XPW("FG_DISCRETE_WORD_5",d5,g->initialized);
        XPW("FG_DISCRETE_WORD_6",0,g->initialized);
        XPW("FG_ATS_DISCRETE_WORD",XPKIT_BIT(11,g->athr_armed)|XPKIT_BIT(12,g->athr_active)|
            XPKIT_BIT(19,g->land.retard_active),g->initialized);
        /* A3 (PFD computeA3Message): bit 25 LVR ASYM, 26 LVR CLB, 27 LVR MCT (THR LK is not drawn by this PFD). */
        XPW("FG_ATS_FMA_DISCRETE_WORD",ats|XPKIT_BIT(25,published.fma_a3==A380X_A3_LVR_ASYM)|
            XPKIT_BIT(26,published.fma_a3==A380X_A3_LVR_CLB)|XPKIT_BIT(27,published.fma_a3==A380X_A3_LVR_MCT),g->initialized);
        /* FM altitude constraint (magenta target) while it limits the managed CLB/DES target. */
        if (afsl_active()) {   /* A380XAFS: its FM altitude constraint (NAN when none limits the managed target) */
            double cst=afsl_state()->fm_altitude_constraint_ft;
            XPW("FM_ALTITUDE_CONSTRAINT",cst,g->initialized && isfinite(cst) && g->altitude_managed);
        } else
        XPW("FM_ALTITUDE_CONSTRAINT",guidance_inputs.managed_altitude_ft,
            g->initialized && g->alt_constraint && guidance_inputs.managed_altitude_is_constraint);
        /* FCOM DSC-22-FG-40-30: the FD bars disappear at excessive attitudes (FDs stay engaged). */
        if(fd.roll) { XPW("ROLL_FD_COMMAND_1",g->fd_roll_error_deg,1); XPW("ROLL_FD_COMMAND_2",g->fd_roll_error_deg,1); }
        if(fd.pitch) { XPW("PITCH_FD_COMMAND_1",-g->fd_pitch_error_deg,1); XPW("PITCH_FD_COMMAND_2",-g->fd_pitch_error_deg,1); }
        if(fd.yaw) { XPW("YAW_FD_COMMAND_1",fd.yaw_command,1); XPW("YAW_FD_COMMAND_2",fd.yaw_command,1); }
        /* VMAX: VMO/MMO, VFE and landing-gear limits (a380x_pfd_inputs.inc): the overspeed barber pole. */
        XPW("V_MAX",pfd_guidance.vmax_knots,pfd_guidance.vmax_knots>0);
        /* Low-speed envelope: VSW (red/black barber pole) from the port stall-warning speed; alpha prot /
         * alpha max only from an aircraft-systems provider (no alpha protection in this port).
         * NCD on the ground, as FBW's PRIM and the native renderer: otherwise the barber pole filled the
         * parked speed scale (user sim check 2026-11-23). */
        XPW("V_STALL_WARN",pfd_guidance.stall_warning_knots,pfd_guidance.stall_warning_knots>0 && !pfd_guidance.on_ground);
        XPW("V_ALPHA_PROT",pfd_guidance.alpha_prot_knots,pfd_guidance.alpha_prot_knots>0 && !pfd_guidance.on_ground);
        XPW("V_ALPHA_LIM",pfd_guidance.alpha_limit_knots,pfd_guidance.alpha_limit_knots>0 && !pfd_guidance.on_ground);
        XPW("V_LS",pfd_guidance.vls_knots,pfd_guidance.clean_performance_valid && pfd_guidance.vls_knots>0);
        XPW("V_MAN",pfd_guidance.green_dot_knots,pfd_guidance.clean_performance_valid && pfd_guidance.green_dot_knots>0);
        XPW("V_FE_NEXT",pfd_guidance.vfe_next_knots,pfd_guidance.envelope_valid && pfd_guidance.vfe_next_knots>0);
        /* F (V_3) and S (V_4): the FMS speeds, already limited to the PRIM's visible configurations
         * (a380x_pfd_apply_fms_flap_speeds), so a zero is "not shown" (NCD). */
        XPW("V_3",pfd_guidance.f_speed_knots,pfd_guidance.f_speed_knots>0);
        XPW("V_4",pfd_guidance.s_speed_knots,pfd_guidance.s_speed_knots>0);
        /* Speed trend arrow (SpeedTrendArrow: kt in 10 s, shown above |2| kt): the IAS trend of the native PFD
         * (read_guidance_inputs: d(IAS)/dt x 10 s, 1.5 s lag, 12 kt/s rate limit), from the captain's ADR. */
        XPW("SPEED_TREND",refs.side[0].ias_trend_value,refs.side[0].air_valid && refs.side[0].trend_initialized);
        /* the FMS's managed speed while the selected one flies (magenta short-term target) */
        XPW("PFD_SHORT_TERM_MANAGED_SPEED",fms_feed.managed_speed_knots,fms_feed.valid && fms_feed.managed_speed_valid);
        {   /* DES speed margins (FBW SpeedMargins), as the legacy L:A32NX_PFD_*_SPEED_MARGIN below */
            int des=g->vertical_mode==A380X_B1_DES && guidance_inputs.managed_path_valid;
            int margins=des && g->des_submode==0 && g->speed_managed;
            XPW("SPEED_MARGIN_HIGH",g->speed_target_knots+10,margins);
            XPW("SPEED_MARGIN_LOW",g->speed_target_knots-10,margins);
        }
#undef XPW
    }
    /* FcdcPublisher.ts FG word 1 (FMA D1D2 capability): bit 18 LAND, 19 GA, 24/25/26 LAND 2 / LAND 3
     * SINGLE / LAND 3 DUAL (exactly one: computeD1D2Message tests LAND 2 first). */
    for(int unit=1;unit<=2;++unit) {
        char prefix[64]; int cap_bit=a380x_land_capability_bit(g->land.capability);
        snprintf(prefix,sizeof(prefix),"L:A32NX_FCDC_%d_",unit);
        xpkit_word(j,prefix,"FG_DISCRETE_WORD_1",XPKIT_BIT(18,g->land.land_active)|
            XPKIT_BIT(19,g->land.go_around_active)|(cap_bit>=0?XPKIT_BIT(24+cap_bit,1):0),
            g->initialized);
    }
    /* FMA D3 minimums (FMA.tsx D3Cell, PFDSimvarPublisher.tsx fm1/fm2 words): EIS discrete word 2
     * bit 29 NO DH, DECISION_HEIGHT (RADIO) and MINIMUM_DESCENT_ALTITUDE (BARO, also the altitude
     * tape minimum) from the native FMS PERF APPR entry (fms_feed.minimum_mode). */
    for(int unit=1;unit<=2;++unit) {
        char prefix[64]; int mode=fms_feed.valid?fms_feed.minimum_mode:0;
        snprintf(prefix,sizeof(prefix),"L:A32NX_FM%d_",unit);
        xpkit_word(j,prefix,"EIS_DISCRETE_WORD_2",XPKIT_BIT(29,mode==3),fms_feed.valid);
        xpkit_word(j,prefix,"DECISION_HEIGHT",mode==1?fms_feed.minimum_ft:0,mode==1);
        xpkit_word(j,prefix,"MINIMUM_DESCENT_ALTITUDE",mode==2?fms_feed.minimum_ft:0,mode==2);
    }
    for(int side=0;side<2;++side) {
        const EfisSide *e=&efis[side]; char prefix[64];
        snprintf(prefix,sizeof(prefix),"L:A32NX_FCU_EFIS_%c_",side?'R':'L');
        uint32_t d=XPKIT_BIT(11,e->baro_std)|XPKIT_BIT(12,!e->baro_std)|XPKIT_BIT(13,e->baro_inhg)|
            XPKIT_BIT(14,e->ls)|XPKIT_BIT(15,e->vv)|XPKIT_BIT(17,e->cstr)|XPKIT_BIT(18,e->wpt)|
            XPKIT_BIT(19,e->vord)|XPKIT_BIT(20,e->ndb)|XPKIT_BIT(21,e->arpt);
        xpkit_word(j,prefix,"DISCRETE_WORD_2",d,e->powered);
        xpkit_word(j,prefix,"BARO_HPA",e->qnh_hpa,e->powered);
        xpkit_word(j,prefix,"BARO_INHG",e->qnh_hpa/33.8638867,e->powered);
        xpkit_word(j,prefix,"BARO",e->qnh_hpa/33.8638867,e->powered);   /* the name FlyByWire's PFD reads (inHg) */
        snprintf(prefix,sizeof(prefix),"L:A32NX_ADIRS_ADR_%d_",adirs.adr_source[side]+1);
        xpkit_word(j,prefix,side?"BARO_CORRECTED_ALTITUDE_2":"BARO_CORRECTED_ALTITUDE_1",
                   refs.side[side].altitude_value,refs.side[side].altitude_valid);
    }
    /* FBW SFCC words for the PFD slat/flap display (a380x_flaps.inc). Both SFCC label sets carry the one
     * native controller, as FBW's two SFCCs compute the same words. */
    if(flaps_feed.ready) for(int unit=1;unit<=2;++unit) {
        char prefix[64]; snprintf(prefix,sizeof(prefix),"L:A32NX_SFCC_%d_",unit);
        xpkit_word(j,prefix,"SLAT_FLAP_SYSTEM_STATUS_WORD",(double)flaps_feed.status_word,1);
        xpkit_word(j,prefix,"SLAT_FLAP_ACTUAL_POSITION_WORD",(double)flaps_feed.actual_position_word,1);
        xpkit_word(j,prefix,"SLAT_ACTUAL_POSITION_WORD",flaps_feed.slat_fppu,1);
        xpkit_word(j,prefix,"FLAP_ACTUAL_POSITION_WORD",flaps_feed.flap_fppu,1);
    }
}
#undef XPKIT_BIT
#include "a380x_tcas.inc"             /* TCAS on ND and PFD */
#include "a380x_nd_lines.inc"         /* ND title, FM messages, RWY AHEAD */
#include "a380x_xpkit_nd_data.inc"
#include "a380x_xpkit_terrain.inc"   /* TERRAIN on ND rasters for the web NDs */
#include "a380x_xpkit_vd.inc"        /* the terrain on their vertical display */
#include "a380x_wxr.inc"             /* WX on ND from X-Plane 12's weather (XPLMGetWeatherAtLocation) */
#include "a380x_xpkit_mfd.inc"
#include "a380x_xpkit_sd.inc"
/* ---- helper supervision ---- */
static void xpkit_helper_lost(double now,const char *what,int permanent) {   /* permanent: its exit status when it cannot run here */
    char line[360];
    int quick=0;
    double delay=a380x_xpkit_sup_lost(&xpkit_sup,now,permanent,&quick);
#if IBM
    CloseHandle(xpkit_pid);
    if(xpkit_job){CloseHandle(xpkit_job);xpkit_job=NULL;}
#endif
    xpkit_pid=0; xpkit_health[0]=xpkit_health[1]=xpkit_health[2]=xpkit_health[6]=xpkit_health[7]=xpkit_health[13]=xpkit_health[14]=xpkit_health[17]=0;
    xpkit_health[XPKIT_EFB_HEALTH]=xpkit_health[XPKIT_EFB_HEALTH+1]=0;
    if(delay<0) {
        xpkit_web=XPKIT_WEB_NONE; xpkit_advice=XPKIT_ADVICE(permanent);
        snprintf(line,sizeof(line),"A380X xp-kit: display helper %s: it cannot run here; native PFD/ND and flyPad until the plugin is re-enabled.\n",what);
    } else if(quick) {
        xpkit_web=XPKIT_WEB_RESTARTING; xpkit_restart_at=now+delay;
        snprintf(line,sizeof(line),"A380X xp-kit: display helper %s; restart %d/%d in %.0f s (PFD/ND hold their last frame up to %.0f s, then native until it is back).\n",
                 what,xpkit_sup.restarts,XPKIT_MAX_RESTARTS,delay,XPKIT_HOLD);
    } else {
        xpkit_web=XPKIT_WEB_RESTARTING; xpkit_restart_at=now+delay;
        snprintf(line,sizeof(line),"A380X xp-kit: display helper %s; %d quick restarts used, native PFD/ND and flyPad meanwhile, next try in %.0f s.\n",
                 what,XPKIT_MAX_RESTARTS,delay);
    }
    XPLMDebugString(line);
    a380x_efb_needs_drawing(0); a380x_efb_needs_drawing(1);   /* repaint the native fallback */
    xpkit_nd_renderer_lost();
    xpkit_pfd_renderer_lost();
}
/* Same mapping, same surfaces: the restarted helper continues the sequences and writes the next
 * surface, so the last presented frame stays valid. A frame the dead helper left half-written (odd
 * sequence) is closed and never presented. */
static void xpkit_restart(double now) {
    char line[200];
    A380XXpKitShared *s=xpkit_shared;
    int started;
    if(s) for(int v=0;v<XPKIT_VIEWS;++v) {
        atomic_store(&s->ready[v],0);
        unsigned seq=atomic_load(&s->frame_seq[v]);
        if(seq&1) { atomic_store(&s->frame_seq[v],seq+1); xpkit_uploaded[v]=seq+1; }
    }
#if IBM
    started=s && xpkit_windows_spawn(a380x_xpkit_sup_png(&xpkit_sup));
#else
    started=s && xpkit_spawn();
#endif
    if(!started) {   /* no process (a busy Mac): the next try follows the same back-off */
        xpkit_web=XPKIT_WEB_RUNNING;
        xpkit_helper_lost(now,s?"could not be started":"has no shared memory",s?0:3);
        return;
    }
    xpkit_web=XPKIT_WEB_RUNNING; xpkit_health[0]=1;
    a380x_xpkit_sup_spawned(&xpkit_sup,now,atomic_load(&s->frame_seq[0]),s->frame_time[0]);
    if(xpkit_sup.retries) snprintf(line,sizeof(line),"A380X xp-kit: display helper started again (try %d after the quick restarts).\n",xpkit_sup.retries);
    else snprintf(line,sizeof(line),"A380X xp-kit: display helper restarted (%d/%d).\n",xpkit_sup.restarts,XPKIT_MAX_RESTARTS);
    XPLMDebugString(line);
}
static void xpkit_supervise(double now) {
    xpkit_advise();
    if(xpkit_web==XPKIT_WEB_RUNNING && xpkit_pid) {
        char what[112];
        int exited, permanent=0;
#if APL
        int status=0;
        exited=xpkit_helper_gone(&status);
        if(exited) {
            if(WIFSIGNALED(status)) snprintf(what,sizeof(what),"exited (signal %d)",WTERMSIG(status));
            else snprintf(what,sizeof(what),"exited (status %d)",WIFEXITED(status)?WEXITSTATUS(status):-1);
            permanent=WIFEXITED(status) && a380x_xpkit_sup_permanent_exit(WEXITSTATUS(status)) ? WEXITSTATUS(status) : 0;
        }
#else
        DWORD code=0;
        exited=WaitForSingleObject(xpkit_pid,0)!=WAIT_TIMEOUT;
        if(exited) {
            GetExitCodeProcess(xpkit_pid,&code); snprintf(what,sizeof(what),"exited (code %lu)",(unsigned long)code);
            permanent=a380x_xpkit_sup_permanent_exit((int)code) ? (int)code : 0;
        }
#endif
        if(!exited && xpkit_shared) {
            /* Progress = a PFD frame or heartbeat. A stalled simulator loop (loading) is not the helper's fault.
             * Before this helper's first PFD frame the startup allowance applies, also after a restart. */
            int recovered=0, started_before;
            started_before=xpkit_sup.first_frame_at>0.0;
            if(a380x_xpkit_sup_watch(&xpkit_sup,now,atomic_load(&xpkit_shared->frame_seq[0]),xpkit_shared->frame_time[0],
                                     a380x_xpkit_sup_sim_stalled(xpkit_loop_time,now),&recovered)) {
#if APL
                xpkit_kill_helper();
#else
                xpkit_windows_kill();
#endif
                if(started_before) snprintf(what,sizeof(what),"unresponsive (no PFD frame or heartbeat for %.0f s), killed",XPKIT_WATCHDOG);
                else snprintf(what,sizeof(what),"not started (no PFD frame %.0f s after its start), killed",XPKIT_STARTUP_WATCHDOG);
                exited=1;
            } else if(recovered) {
                XPLMDebugString("A380X xp-kit: display helper delivering frames again: web PFD/ND/MFD/SD and flyPad back.\n");
                a380x_efb_needs_drawing(0); a380x_efb_needs_drawing(1);
            }
        }
        if(exited) {
#if IBM
            if(!permanent && a380x_xpkit_sup_ended(&xpkit_sup))
                XPLMDebugString("A380X xp-kit: the display helper was lost twice; until X-Plane is started again it takes its pictures the slower way (PNG, about 5 a second).\n");
#endif
            xpkit_helper_lost(now,what,permanent);
        }
    }
    if(xpkit_web==XPKIT_WEB_RESTARTING && now>=xpkit_restart_at) xpkit_restart(now);
    xpkit_hold_native=xpkit_web!=XPKIT_WEB_NONE && a380x_xpkit_sup_hold_expired(&xpkit_sup,now);
    xpkit_loop_time=now;
}

/* ---- frames: acquire (surface or upload) and present ---- */
static void xpkit_presented(int view,unsigned seq) {
    xpkit_uploaded[view]=seq;
    xpkit_health[view<2?view+4:view<4?view+6:view<6?view+11:view<XPKIT_EFB_VIEW0?18:XPKIT_EFB_HEALTH+2+view-XPKIT_EFB_VIEW0]=(int)(seq/2);
}
/* Take the newest complete frame of a view, if it is new: a surface index (zero-copy) or an upload
 * (PFD/ND only with this frame's upload grant). Otherwise the view keeps presenting its last frame. */
static void xpkit_acquire(int view) {
    if(!xpkit_shared) return;
    unsigned seq=atomic_load_explicit(&xpkit_shared->frame_seq[view],memory_order_acquire);
    if((seq&1) || seq==xpkit_uploaded[view]) return;
    uint32_t front=atomic_load_explicit(&xpkit_shared->surface_front[view],memory_order_acquire);
    if(front!=XPKIT_SURFACE_PIXELS) {
#if APL
        if(xpkit_zero_copy>0 && atomic_load_explicit(&xpkit_shared->frame_seq[view],memory_order_acquire)==seq) {
            if(!xpkit_surface_texture(view,(int)front)) { xpkit_zero_copy_off("CGLTexImageIOSurface2D failed for a display surface"); return; }
            xpkit_kind[view]=2; xpkit_front[view]=(unsigned char)front; xpkit_presented(view,seq);
        }
#endif
#if IBM
        if(xpkit_slot_texture(view,front)) {
            xpkit_kind[view]=3; xpkit_slot_front[view]=front; xpkit_presented(view,seq);
            if(xpkit_texture[view]) { glDeleteTextures(1,&xpkit_texture[view]); xpkit_texture[view]=0; }   /* made again if pixels come */
        }
#endif
        return;   /* a surface frame this session cannot sample: the helper re-captures into the pixel arrays */
    }
#if !IBM   /* Windows: the picture for this frame arrives after the grants were given; waiting for one lost half of them */
    if(view<4 && (xpkit_grant[view]!=xpkit_frame_no || xpkit_grant_used[view])) return;
#endif
    memcpy(xpkit_staging,xpkit_view_pixels(xpkit_shared,view),xpkit_view_bytes(view));
    atomic_thread_fence(memory_order_acquire);
#if APL
    if(atomic_load_explicit(&xpkit_shared->frame_seq[view],memory_order_acquire)!=seq) return;
#endif  /* Windows: use the copy. The helper finishes up to 60 frames a second, so dropping it could starve a
         * display; a copy taken across two frames is replaced in the next simulator frame. */
    if(!xpkit_texture[view]) {
        int texture; XPLMGenerateTextureNumbers(&texture,1); xpkit_texture[view]=(GLuint)texture;
        XPLMBindTexture2d(texture,0);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D,0,view>=2&&view<4?GL_RGBA8:GL_RGBA,
            xpkit_view_width(view),xpkit_view_height(view),0,GL_RGBA,GL_UNSIGNED_BYTE,xpkit_staging);
    } else {
        XPLMBindTexture2d((int)xpkit_texture[view],0);
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,xpkit_view_width(view),xpkit_view_height(view),GL_RGBA,GL_UNSIGNED_BYTE,xpkit_staging);
    }
    if(view<4) { xpkit_grant_used[view]=1; xpkit_waiting_since[view]=0; }
    if(view>=2 && view<4) {
        atomic_fetch_add_explicit(&xpkit_shared->nd_profile[view-2].upload_count,1,memory_order_relaxed);
        atomic_fetch_add_explicit(&xpkit_shared->nd_profile[view-2].upload_bytes,xpkit_view_bytes(view),memory_order_relaxed);
    }
    xpkit_kind[view]=1; xpkit_presented(view,seq);
}
static int xpkit_present(int view,float x,float y,float width,float height) {
#if APL
    if(xpkit_kind[view]==2) {
        GLuint texture=xpkit_surface_texture(view,xpkit_front[view]);
        if(!texture) return 0;
        XPLMSetGraphicsState(0,0,0,0,1,0,0);
        xpkit_surface_quad(texture,xpkit_view_width(view),xpkit_view_height(view),x,y,width,height);
        return 1;
    }
#endif
    GLuint shown=xpkit_kind[view]==1?xpkit_texture[view]:0;
#if IBM
    if(xpkit_kind[view]==3 && (shown=xpkit_slot_texture(view,xpkit_slot_front[view]))!=0) (void)xpkit_slot_hold(view,xpkit_slot_front[view]);
#endif
    if(!shown) return 0;
    XPLMSetGraphicsState(0,1,0,0,1,0,0); XPLMBindTexture2d((int)shown,0);
    glColor4f(1,1,1,1); glBegin(GL_QUADS);
    glTexCoord2f(0,1);glVertex2f(x,y);glTexCoord2f(1,1);glVertex2f(x+width,y);
    glTexCoord2f(1,0);glVertex2f(x+width,y+height);glTexCoord2f(0,0);glVertex2f(x,y+height);
    glEnd(); XPLMSetGraphicsState(0,0,0,0,1,0,0);
    return 1;
}
/* PFD/ND (views 0..3) present their last frame whatever its age; the MFD/SD/EFB views only a fresh
 * frame of a live helper (their callers then draw the native page). device: a cockpit-device draw
 * callback (runs the one-time zero-copy probe), not the panel atlas. */
static int xpkit_draw_view_from(int view,float x,float y,float width,float height,int device) {
#if APL
    if(device) xpkit_zero_copy_probe();
#else
    (void)device;
    xpkit_slots_check(view);
#endif
    if(view>=4) {
        int health=view<6?view+9:view<XPKIT_EFB_VIEW0?17:XPKIT_EFB_HEALTH+view-XPKIT_EFB_VIEW0;
        if(!xpkit_shared || !xpkit_health[0] || !xpkit_health[health] ||
           xpkit_now()-xpkit_shared->frame_time[view]>=1.0) return 0;
    }
#if !APL
    if(view<XPKIT_SLOT_VIEWS) {
        if(xpkit_slots_taken!=xpkit_frame_no) {
            xpkit_slots_taken=xpkit_frame_no; xpkit_slots_release(0);
            for(int v=0;v<XPKIT_SLOT_VIEWS;++v) if(xpkit_slot_drawn[v]) {   /* the displays of the last frame */
                xpkit_slot_drawn[v]=0; xpkit_acquire(v);
                if(xpkit_kind[v]==3) xpkit_slot_hold(v,xpkit_slot_front[v]);
            }
        }
        xpkit_slot_drawn[view]=1; xpkit_slots_idle=0;
        if(xpkit_kind[view]==3 && xpkit_slot_held[view]) return xpkit_present(view,x,y,width,height);   /* this frame's picture */
    }
#endif
    xpkit_acquire(view);
    return xpkit_present(view,x,y,width,height);
}
static int xpkit_draw_view(int view,float x,float y,float width,float height) {
    return xpkit_draw_view_from(view,x,y,width,height,1);
}
static void xpkit_device_draw_begin(void) {
#if APL
    xpkit_zero_copy_probe();
#endif
}
static int xpkit_draw(int side,float x,float y) { return xpkit_pfd_nd_web() && xpkit_draw_view_from(side,x,y,320,416,0); }
static int xpkit_draw_nd(int side,float x,float y) { return xpkit_pfd_nd_web() && xpkit_draw_view_from(side+2,x,y,180,234,0); }
static int xpkit_draw_mfd(int side,float x,float y,float scale) { return xpkit_draw_view(side+4,x,y,768*scale,1024*scale); }
static int xpkit_draw_sd(void) { return xpkit_draw_view(6,0,0,768,1024); }
/* The panel-atlas PFD/ND regions are drawn only while their cockpit devices are not active: exactly
 * the values a380x_mfd_screens.obj / a380x_cockpit_controls.obj hide them with. */
static int xpkit_pfd_atlas_needed(void) { return !xpkit_health[19]; }
static int xpkit_nd_atlas_needed(void) { return !xpkit_health[10]; }

/* ---- per-frame presentation polls ---- */
/* Upload path: grant at most XPKIT_UPLOADS_PER_FRAME PFD/ND uploads (XPKIT_UPLOAD_BYTES_PER_FRAME) to
 * the views whose frame has waited longest. A grant its device did not draw sends the view to the back. */
static void xpkit_grant_uploads(void) {
    int order[4], n=0, granted=0; size_t bytes=0;
    ++xpkit_frame_no;
    for(int v=0;v<4;++v) {
        unsigned seq=xpkit_shared?atomic_load(&xpkit_shared->frame_seq[v]):0;
        int pending=seq && !(seq&1) && seq!=xpkit_uploaded[v] &&
                    atomic_load(&xpkit_shared->surface_front[v])>=XPKIT_SURFACES;
        if(!pending) { xpkit_waiting_since[v]=0; continue; }
        if(!xpkit_waiting_since[v] || (xpkit_grant[v]==xpkit_frame_no-1 && !xpkit_grant_used[v]))
            xpkit_waiting_since[v]=xpkit_frame_no;
        int k=n++;
        while(k>0 && xpkit_waiting_since[order[k-1]]>xpkit_waiting_since[v]) { order[k]=order[k-1]; --k; }
        order[k]=v;
    }
    for(int k=0;k<n;++k) {
        int v=order[k]; size_t size=xpkit_view_bytes(v);
        if(granted>=XPKIT_UPLOADS_PER_FRAME || (granted && bytes+size>XPKIT_UPLOAD_BYTES_PER_FRAME)) break;
        xpkit_grant[v]=xpkit_frame_no; xpkit_grant_used[v]=0; bytes+=size; ++granted;
    }
}
/* MFD/SD/EFB: request one device redraw per new frame (retried every 250 ms while not drawn). */
static int xpkit_frame_unclaimed(int view,double now) {
    unsigned seq=xpkit_shared?atomic_load(&xpkit_shared->frame_seq[view]):0;
    if(!seq || (seq&1) || seq==xpkit_uploaded[view]) return 0;
    if(seq==xpkit_requested[view] && now-xpkit_requested_at[view]<.25) return 0;
    xpkit_requested[view]=seq; xpkit_requested_at[view]=now;
    return 1;
}
static int xpkit_view_live(int view,double now) {
    A380XXpKitShared *s=xpkit_shared;
    return s && atomic_load(&s->ready[view]) && atomic_load(&s->frame_seq[view])>0 && now-s->frame_time[view]<1.0;
}
/* An airport the NDs have no map of: one line in the log with the page's reason (docs/AIRPORT_MAP_READER.md) */
static void xpkit_log_airport(void) {
    static char said[160];
    static int errors;
    char text[sizeof(said)],line[200];
    if(!xpkit_shared || errors==xpkit_health[3]) return;
    errors=xpkit_health[3];
    snprintf(text,sizeof(text),"%.*s",(int)sizeof(text)-1,xpkit_shared->error);
    if(strncmp(text,"Airport map ",12) || !strcmp(text,said)) return;
    strcpy(said,text);
    for(char *p=text;*p;++p) if(*p<32||*p>126) *p='?';
    snprintf(line,sizeof(line),"A380X xp-kit: %s\n",text);
    XPLMDebugString(line);
}
static void xpkit_present_poll(double now) {
    int web=xpkit_pfd_nd_web();
    display_native_pfd_nd=!web;   /* the native ND's VD terrain profile (a380x_efis_nd.inc) */
    if(xpkit_shared) xpkit_health[3]=(int)atomic_load_explicit(&xpkit_shared->errors,memory_order_acquire);
    xpkit_log_airport();
    for(int i=0;i<2;++i) xpkit_health[i+1]=xpkit_health[0] && xpkit_view_live(i,now);
    for(int i=0;i<2;++i) xpkit_health[i+6]=xpkit_health[0] && xpkit_view_live(i+2,now);
    for(int i=0;i<2;++i) {
        xpkit_health[i+13]=xpkit_health[0] && xpkit_view_live(i+4,now);
        /* mfda_update requests page/cursor redraws; only a newly completed
         * texture needs another request here (not an unconditional per-frame draw). */
        if(mfda_dev[i].handle && mfda_av.loaded && xpkit_frame_unclaimed(i+4,now))
            mfda_av.needs_drawing(mfda_dev[i].handle);
    }
    for(int i=0;i<2;++i) {
        /* power value also changes with the CDS boot / self-test state (device redraw) */
        XpKitNd *d=&xpkit_nd[i]; int live=xpkit_health[i+6],powered=xpkit_nd_on(d)?8:a380x_power_du_state(xpkit_nd_du(d))+1;
        unsigned seq=xpkit_shared?atomic_load(&xpkit_shared->frame_seq[i+2]):0;
        /* Native ND (no web renderer): drawOnDemand device, animated every frame. */
        if(d->device && mfda_av.loaded &&
           (xpkit_nd_frame_pending(d,seq,live,powered) || (!web && powered==8)))
            mfda_av.needs_drawing(d->device);
        d->draw_live=live;d->draw_powered=powered;
    }
    xpkit_health[17]=xpkit_view_live(6,now);
    if(sda.device&&mfda_av.loaded&&xpkit_frame_unclaimed(6,now))mfda_av.needs_drawing(sda.device);
    xpkit_efb_poll(now);
    xpkit_pfd_poll();
    xpkit_grant_uploads();
    if(!xpkit_logged && xpkit_health[1] && xpkit_health[2]) {
        char line[200];
        snprintf(line,sizeof(line),"A380X xp-kit: BOTH FlyByWire library PFDs active (%dx%d cockpit devices, %s).\n",
                 xpkit_view_width(0),xpkit_view_height(0),xpkit_zero_copy>0?"zero-copy frames":"texture uploads");
        XPLMDebugString(line); xpkit_logged=1;
    }
}
static void xpkit_publish_state(double now) {
    static XpKitJson j; j.size=0;j.failed=0; float bus[1]={0};
    ndl_refresh(now);
    XPLMGetDatavf(adirs_raw[AR_BUS],bus,0,1);
    xpkit_append(&j,"{\"ok\":true,\"mode\":\"native\",\"values\":{");
    xpkit_append(&j,"\"sim/cockpit2/electrical/bus_volts\":[%.5g],",isfinite(bus[0])?bus[0]:0);
    xpkit_number(&j,"sim/time/total_flight_time_sec",xpkit_clock?XPLMGetDataf(xpkit_clock):0);
    xpkit_number(&j,"sim/time/sim_speed_actual",XPLMGetDataf(adirs_raw[AR_SPEED]));
    xpkit_number(&j,"sim/time/paused",XPLMGetDatai(adirs_raw[AR_PAUSED]));
    xpkit_number(&j,"sim/flightmodel/failures/onground_any",XPLMGetDatai(refs.on_ground));
    for(int i=0;i<ARRAY_LEN(adirs_refs);++i) xpkit_number(&j,adirs_refs[i].name,adirs_get_double(&adirs_refs[i]));
    for(int side=0;side<2;++side) {
        const Side *s=&refs.side[side]; char name[160];
        a380x_format(name,sizeof(name),"a380x/xp12/du/%s_pfd",side?"first_officer":"captain");
        xpkit_number(&j,name,s->display_valid?du_channels[side*DU_CHANNELS_PER_SIDE+DU_PFD].level:0);
        a380x_format(name,sizeof(name),"a380x/xp12/du/%s_nd",side?"first_officer":"captain");
        xpkit_number(&j,name,s->nd_valid?du_channels[side*DU_CHANNELS_PER_SIDE+DU_ND].level:0);
        a380x_format(name,sizeof(name),"sim/cockpit2/gauges/indicators/radio_altimeter_height_ft_%s",side?"copilot":"pilot");
        xpkit_number(&j,name,s->radio_altitude_value);
        a380x_format(name,sizeof(name),"sim/operation/failures/rel_%s_radalt",side?"cop":"pil");
        xpkit_number(&j,name,failed(s->fail_radio_altitude)?6:0);
        /* glareshield CHRONO (start / stop / reset): the ND's chrono follows it (native-bridge.js) */
        a380x_format(name,sizeof(name),"a380x/xp12/glareshield/chrono_%s_mode",side?"right":"left");
        xpkit_number(&j,name,glare.chrono_mode[side]);
    }
    xpkit_append(&j,"\"_end\":0},\"words\":{");
    xpkit_guidance_words(&j);
    xpkit_taws_words(&j);   /* a380x_xpkit_terrain.inc: PULL UP / TERRAIN on the FBW PFD */
    xpkit_pfd_words(&j);
    xpkit_append(&j,"\"_end\":[0,false]},\"numbers\":{");
    {   /* FlyByWire's module stopped: the page never forgets a name, so its last values would stay for the rest of the
         * flight. 0 for 3 s, before our own numbers (of a name given twice the last one wins; words win over numbers). */
        static int had; static double until;
        if(wd.active) had=1; else if(had) { had=0; until=now+3.0; }
        if(!wd.active && now<until) for(int k=0;k<ARRAY_LEN(wasm_pfd_fbw_names);++k) {
            char name[200]; a380x_format(name,sizeof(name),"L:%s",wasm_pfd_fbw_names[k]); xpkit_number(&j,name,0);
        }
    }
    if(flaps_feed.ready) {   /* plain L: vars of the FBW PFD (pitch-trim display, TRUE reference) */
        xpkit_number(&j,"L:A32NX_FLAPS_HANDLE_INDEX",flaps_feed.handle_index);
        xpkit_number(&j,"L:A32NX_FLAPS_CONF_INDEX",flaps_feed.conf);
        xpkit_number(&j,"L:A32NX_LEFT_SLATS_ANGLE",flaps_feed.slat_deg);
        xpkit_number(&j,"L:A32NX_RIGHT_SLATS_ANGLE",flaps_feed.slat_deg);
        xpkit_number(&j,"L:A32NX_LEFT_FLAPS_ANGLE",flaps_feed.flap_deg);
        xpkit_number(&j,"L:A32NX_RIGHT_FLAPS_ANGLE",flaps_feed.flap_deg);
    }
    {   /* FBW PFD autobrake: FMA BRK mode (cyan armed, green braking), DECEL under the speed tape */
        xpkit_number(&j,"L:A32NX_AUTOBRAKES_ARMED_MODE",center_right.autobrake_armed);
        xpkit_number(&j,"L:A32NX_AUTOBRAKES_ACTIVE",center_right.autobrake_active);
        xpkit_number(&j,"L:A32NX_AUTOBRAKES_DECEL_LIGHT",center_right.autobrake_decel);
        xpkit_number(&j,"L:A32NX_AUTOBRAKES_RTO_ARMED",center_right.rto_arm);
    }
    if(speedbrake_feed.ready) {   /* FBW PFD lower area: speed brake symbol, GND SPLRS armed triangle */
        xpkit_number(&j,"L:A32NX_SPOILERS_ARMED",speedbrake_feed.armed);
        xpkit_number(&j,"L:A32NX_SPOILERS_HANDLE_POSITION",speedbrake_feed.handle);
        xpkit_number(&j,"L:A32NX_LEFT_SPOILER_1_COMMANDED_POSITION",speedbrake_feed.panel_deg[0]);
    }
    {   /* FMGC VNAV indications (FBW PFD L:vars): linear deviation, DES speed margins, T/D REACHED. */
        const A380XFmgcOutputs *v=a380x_fmgc_outputs(&fmsa_fmgc);
        int des=guidance.vertical_mode==A380X_B1_DES, path=des&&guidance_inputs.managed_path_valid;
        int margins=path&&guidance.des_submode==0&&guidance.speed_managed;
        xpkit_number(&j,"L:A32NX_PFD_LINEAR_DEVIATION_ACTIVE",path);
        xpkit_number(&j,"L:A32NX_PFD_TARGET_ALTITUDE",path?guidance_inputs.managed_path_altitude_ft:0);
        xpkit_number(&j,"L:A32NX_PFD_VERTICAL_PROFILE_LATCHED",0);
        xpkit_number(&j,"L:A32NX_PFD_SHOW_SPEED_MARGINS",margins);
        xpkit_number(&j,"L:A32NX_PFD_UPPER_SPEED_MARGIN",margins?guidance.speed_target_knots+10:0);
        xpkit_number(&j,"L:A32NX_PFD_LOWER_SPEED_MARGIN",margins?guidance.speed_target_knots-10:0);
        xpkit_number(&j,"L:A32NX_PFD_MSG_TD_REACHED",a380x_fms_phase(&fmsa_fms)==A380X_FMS_PHASE_CRUISE&&v->vnav_valid
            &&isfinite(v->tod_dist_nm)&&!v->before_tod&&!des&&guidance.vertical_mode!=A380X_B1_OP_DES);
        /* FBW sign (PFD/ND show "R" for a negative value): positive = aircraft left of the path. */
        xpkit_number(&j,"L:A32NX_FG_CROSS_TRACK_ERROR",v->lnav_valid?v->fbw_xtk_nm:0);
    }
    xpkit_pfd_inputs(&j);
    wasm_display_emit_list(j.data,&j.size,sizeof(j.data),&j.failed,wasm_pfd_fbw_names,
                           sizeof(wasm_pfd_fbw_names)/sizeof(wasm_pfd_fbw_names[0]));   /* owns & DISPLAYS */
    tcas_pfd_numbers(&j); ndl_numbers(&j);
    xpkit_nd_fma_numbers(&j);   /* behind that list, the last value counts: fbw.wasm's own autopilot does not fly (A380XAFS) */
    {   /* text simvars (animation-clock.js and fpln-layer.js put them in the bridge's text map): the LS ident on the PFD and
         * on the first officer's ND, and MMR 2's for the captain's ND */
        static XPLMDataRef nav_id[2];
        char ident[2][16];
        for(int r=0;r<2;++r) {
            char raw[160]={0}; int n=0;
            if(!nav_id[r]) nav_id[r]=XPLMFindDataRef(r?"sim/cockpit2/radios/indicators/nav2_nav_id":"sim/cockpit2/radios/indicators/nav1_nav_id");
            if(nav_id[r]) XPLMGetDatab(nav_id[r],raw,0,(int)sizeof(raw)-1);
            for(int k=0;raw[k] && n<(int)sizeof(ident[r])-1;++k) {
                char c=raw[k];
                if((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')) ident[r][n++]=c;
            }
            ident[r][n]=0;
        }
        xpkit_append(&j,"\"_end\":0},\"strings\":{\"NAV IDENT:3\":\"%s\",\"A:NAV IDENT:3\":\"%s\",\"NAV IDENT:4\":\"%s\",\"A:NAV IDENT:4\":\"%s\"},\"nav\":",
                     ident[0],ident[0],ident[1],ident[1]);
    }
    xpkit_nd_json(&j);
    xpkit_append(&j,",\"terrain\":");
    xpkit_terrain_json(&j);
    xpkit_append(&j,",\"vd\":");
    xpkit_vd_json(&j);
    xpkit_append(&j,",\"wx\":");
    xpkit_wx_json(&j);
    xpkit_append(&j,"}");
    if(j.failed) { xpkit_health[3]++; return; }
    uint32_t seq=atomic_load_explicit(&xpkit_shared->state_seq,memory_order_relaxed);
    atomic_store_explicit(&xpkit_shared->state_seq,seq+1,memory_order_release);
    memcpy(xpkit_shared->state,j.data,j.size+1); xpkit_shared->state_size=(uint32_t)j.size;
    xpkit_shared->state_time=now;
    atomic_store_explicit(&xpkit_shared->state_seq,seq+2,memory_order_release);
}
/* Every flight loop: supervision, ND cursor sampling, publication (PFD/ND state up to 75 Hz, the
 * MFD/SD/EFB publishers every 45 ms) and the presentation polls - also without a helper, so the
 * on-demand devices are still redrawn (native PFD/ND every frame). */
/* v10: the ND pages' OANS brake-to-vacate selections (seqlock; the page that changed last wins). */
static void xpkit_btv_poll(void) {
    static uint32_t seen[2];
    if(!xpkit_shared)return;
    for(int s=0;s<2;++s) {
        A380XXpKitNdBtv *b=&xpkit_shared->nd_btv[s],copy;
        uint32_t seq=atomic_load_explicit(&b->sequence,memory_order_acquire);
        if(!seq||(seq&1)||seq==seen[s])continue;
        memcpy(copy.runway,b->runway,sizeof(copy.runway));memcpy(copy.exit,b->exit,sizeof(copy.exit));
        copy.exit_lat=b->exit_lat;copy.exit_lon=b->exit_lon;copy.manual_m=b->manual_m;
        atomic_thread_fence(memory_order_acquire);
        if(atomic_load_explicit(&b->sequence,memory_order_acquire)!=seq)continue;
        seen[s]=seq;
        copy.runway[sizeof(copy.runway)-1]=copy.exit[sizeof(copy.exit)-1]=0;
        btva_oans_select(copy.runway,copy.exit,isfinite(copy.exit_lat)?copy.exit_lat:0.0,isfinite(copy.exit_lon)?copy.exit_lon:0.0,
                         isfinite(copy.manual_m)?copy.manual_m:0.0);
    }
}
/* Seconds between two publications without a rate from the flyPad: PFD and ND are painted once for each of them, so this is
 * what the helper costs. (The page still counts as live for 1 s, a380x_xpkit_supervisor.h waits 15 s.) */
static double xpkit_state_period(void) {
    int away=1;
    for(int s=0;s<2;++s) away&=screen_away(xpkit_pfd[s].device)&&screen_away(xpkit_nd[s].device);
    return away?SCREEN_AWAY_PERIOD:XPKIT_STATE_PERIOD;
}
static void xpkit_update(void) {
    double now=xpkit_now();
#if IBM
    if(wglGetCurrentContext()) xpkit_slots_frame(now);
#endif
    xpkit_supervise(now);
    tcas_refresh(now);
    xpkit_nd_poll();
    xpkit_btv_poll();
    if(xpkit_shared && xpkit_pid) {
        /* The SD's values are the largest piece: nothing else of these in the same frame, unless the
         * simulator is so slow that they fall behind. In a frame that is busy already they all wait. */
        int large=0; static int waited,put_off;
        const int busy=frame_load_wait(now,&put_off);
        /* Each of the three every XPKIT_SLOW_PERIOD, but in turn and not all in the same frame. */
        static double turns=3; static int turn;
        turns+=fmax(0,now-xpkit_last_slow)*3/XPKIT_SLOW_PERIOD; xpkit_last_slow=now; if(turns>3) turns=3;
        const int behind=turns>2.5;
        for(int done=0;turns>=1&&!busy&&(behind||!(large||(done&&turn==1)));turns-=1,turn=(turn+1)%3,++done) {
            if(turn==0) xpkit_mfd_publish(); else if(turn==1) { xpkit_sd_publish(); large=1; } else { xpkit_efb_drain(); xpkit_efb_publish(); }
        }
        if((large||busy)&&waited<FRAME_LOAD_WAITS) ++waited; else { waited=0; wxr_update(); }
        if(screen_due(now,xpkit_last_state,xpkit_state_period())) { xpkit_last_state=now; xpkit_publish_state(now); }
    }
    xpkit_present_poll(now);
}
#else
static void xpkit_init(void) {}
static void xpkit_start(void) {}
static void xpkit_update(void) {}
static void xpkit_stop(void) {}
static void xpkit_shutdown(void) {}
static int xpkit_draw(int side,float x,float y) { (void)side;(void)x;(void)y;return 0; }
static int xpkit_draw_nd(int side,float x,float y) { (void)side;(void)x;(void)y;return 0; }
static int xpkit_draw_mfd(int side,float x,float y,float scale) { (void)side;(void)x;(void)y;(void)scale;return 0; }
static int xpkit_draw_sd(void) { return 0; }
#endif
