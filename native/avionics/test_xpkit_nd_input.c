/* SPDX-License-Identifier: GPL-3.0-or-later
 * Exercise production pointer routing and retained-texture cursor composition
 * without an X-Plane process, browser, or OpenGL context. Also the PFD devices'
 * presentation rules (a380x_xpkit_pfd.inc): bound = active, held frame while a
 * web renderer can run, native PFD redrawn every frame only without one.
 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <OpenGL/gl.h>
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMUtilities.h"
#include "XPLMDataAccess.h"
#include "a380x_xpkit_shared.h"

enum {DU_CHANNELS_PER_SIDE=3,DU_PFD=0,DU_ND=1};
static int plugin_enabled=1,xpkit_health[26];
static unsigned xpkit_uploaded[XPKIT_VIEWS];
static struct {int powered,zoom;} efis[2]={{1,1},{1,1}};
static struct {int sync;} efis_flypad;   /* the flyPad's "Sync EFIS ..." (a380x_efis.inc) */
static struct {float level;} du_channels[6]={{1},{1},{1},{1},{1},{1}};
static A380XXpKitShared memory;
static A380XXpKitShared *xpkit_shared=&memory;
typedef struct {int unused,display_valid;} Side;
static struct {Side side[2];} refs;
static int redraws,views,vertices,matrices,rotations,fallbacks;
static float translation_x,translation_y;
static void redraw(XPLMAvionicsID id){assert(id);++redraws;}
static int absent(XPLMAvionicsID id,int *x,int *y){(void)id;(void)x;(void)y;return 0;}
static int bound(XPLMAvionicsID id){assert(id);return 1;}
static struct {
    int loaded;
    void (*needs_drawing)(XPLMAvionicsID);
    void (*set_popup_visible)(XPLMAvionicsID,int);
    int (*is_popup_visible)(XPLMAvionicsID);
    XPLMAvionicsID (*create)(XPLMCreateAvionics_t *);
    int (*cursor_over)(XPLMAvionicsID,int *,int *);
    int (*is_bound)(XPLMAvionicsID);
    void (*destroy)(XPLMAvionicsID);
    void (*get_geometry)(XPLMAvionicsID,int *,int *,int *,int *);
    void (*set_geometry)(XPLMAvionicsID,int,int,int,int);
    void (*pop_out)(XPLMAvionicsID);
} mfda_av={.loaded=1,.needs_drawing=redraw,.cursor_over=absent,.is_bound=bound};
/* Pop-up window: X-Plane's default geometry is the whole 1512x982 screen. */
static int popup_shown,geom[4]={0,982,1512,0};
static void show_popup(XPLMAvionicsID id,int v){assert(id);popup_shown=v;}
static int popup_visible(XPLMAvionicsID id){assert(id);return popup_shown;}
static void get_geom(XPLMAvionicsID id,int *l,int *t,int *r,int *b){assert(id);*l=geom[0];*t=geom[1];*r=geom[2];*b=geom[3];}
static void set_geom(XPLMAvionicsID id,int l,int t,int r,int b){assert(id);geom[0]=l;geom[1]=t;geom[2]=r;geom[3]=b;}
void XPLMGetAllMonitorBoundsGlobal(XPLMReceiveMonitorBoundsGlobal_f f, void *refcon) { (void)f; (void)refcon; }   /* X-Plane in a window */
void XPLMGetMouseLocationGlobal(int *x, int *y) { *x = *y = 0; }
void XPLMGetScreenBoundsGlobal(int *l,int *t,int *r,int *b){*l=0;*t=982;*r=1512;*b=0;}
static int xpkit_draw_view(int side,float x,float y,float w,float h) {
    assert(side>=0&&side<4);assert(x==0&&y==0&&w==768&&h==1024);++views;
    if(xpkit_health[side+4])xpkit_uploaded[side]=2;
    return xpkit_health[side+4];
}
static void draw_nd(const Side *s,float x,float y,const char *label){(void)s;(void)x;(void)y;(void)label;++fallbacks;}
/* Adapter supervision state: 1 while a web renderer runs or a restart is pending. */
static int web_possible=1;
static int xpkit_web_possible(void){return web_possible;}
static int xpkit_pfd_nd_web(void){return web_possible;}   /* native PFD/ND switch off */
static void native_nd_content(int side){(void)side;++fallbacks;}
static void gb_scope_begin(void){}
static void gb_scope_end(void){}
static void xpkit_device_draw_begin(void){}
static int pfd_natives;
static void draw_pfd(const Side *s,float x,float y,const char *label){(void)s;(void)x;(void)y;(void)label;++pfd_natives;}
static int cds_overlay(int du,float x,float y,float w,float h){(void)du;(void)x;(void)y;(void)w;(void)h;return 0;}
static double xpkit_now(void){return 1.0;}
static void mfda_av_load(void){}
void XPLMDebugString(const char *text){(void)text;}
#define glLineWidth(...) ((void)0)
static void vertex(float x,float y){assert(isfinite(x)&&isfinite(y));assert(fabsf(x)<=44&&fabsf(y)<=44);++vertices;}
static void translate(float x,float y,float z){assert(z==0);translation_x=x;translation_y=y;}
static void rotate(float angle,float x,float y,float z){assert(angle==-90&&x==0&&y==0&&z==1);++rotations;}
#define glBegin(...) ((void)0)
#define glEnd() ((void)0)
#define glColor4f(...) ((void)0)
#define glVertex2f(x,y) vertex(x,y)
#define glPushMatrix() (++matrices)
#define glPopMatrix() (--matrices)
#define glTranslatef(x,y,z) translate(x,y,z)
#define glRotatef(a,x,y,z) rotate(a,x,y,z)
#define glScalef(...) ((void)0)
#define glIsEnabled(...) GL_FALSE
#define glDisable(...) ((void)0)
#define glEnable(...) ((void)0)
#define glClearColor(...) ((void)0)
#define glColorMask(...) ((void)0)
#define glBlendFunc(...) ((void)0)
#define glClear(...) ((void)0)
#define XPLMSetGraphicsState(...) ((void)0)
/* The taxi camera (a380x_etacs.inc): over the finished PFD, in the same units; a new picture asks for a redraw. */
static int camera_drawn[2],camera_new[2];
static void camera_overlay(int side){assert(matrices==1&&views+pfd_natives==1);++camera_drawn[side];}
#define PFD_CAMERA_OVERLAY(side) camera_overlay(side)
#define PFD_CAMERA_CHANGED(side) (camera_new[side]&&camera_new[side]--)
#include "a380x_xpkit_nd_input.inc"
#include "a380x_xpkit_pfd.inc"
/* 768x1024 logical unit -> device texel on the A380X_ND_SCALE denser ND device. */
#define DEV(v) ((int)((float)(v) * A380X_ND_SCALE + 0.5f))

int main(void) {
    XpKitNd *d=&xpkit_nd[0];d->device=(XPLMAvionicsID)1;
    xpkit_health[6]=xpkit_health[7]=1;
    assert(xpkit_nd_cursor(DEV(320),DEV(700),d)==xplm_CursorHidden);
    assert(d->x==320&&d->y==323&&d->inside&&d->serial==1&&redraws==1);
    assert(xpkit_nd_cursor(DEV(320),DEV(700),d)==xplm_CursorHidden);
    assert(d->serial==1&&redraws==1);
    assert(xpkit_nd_touch(DEV(320),DEV(700),xplm_MouseDown,d)==1);
    assert(d->down&&d->events[1].type==1);
    assert(xpkit_nd_touch(DEV(325),DEV(695),xplm_MouseDrag,d)==1);
    assert(d->down&&d->events[2].type==0);
    assert(xpkit_nd_touch(DEV(325),DEV(695),xplm_MouseUp,d)==1);
    assert(!d->down&&d->events[3].type==2);
    assert(xpkit_nd_right(0,0,xplm_MouseDown,d)==0);
    int count=redraws;
    xpkit_nd_draw_device(d);
    assert(views==1&&vertices==72&&matrices==0&&rotations==0);
    assert(translation_x==325&&translation_y==695&&redraws==count);
    assert(atomic_load(&memory.nd_profile[0].draw_count)==1);
    assert(d->presented_frame==2);
    d->draw_live=d->draw_powered=1;
#if IBM
    assert(xpkit_nd_frame_pending(d,2,1,1)); /* Windows draws every frame while live */
#else
    assert(!xpkit_nd_frame_pending(d,2,1,1));
#endif
    xpkit_uploaded[2]=4; /* Legacy atlas uploaded a new texture first. */
    assert(xpkit_nd_frame_pending(d,4,1,1));
    assert(xpkit_nd_frame_pending(d,2,0,1));
    assert(xpkit_nd_frame_pending(d,2,1,0));
    assert(!atomic_load(&memory.nd_profile[0].snapshot_count)&&!atomic_load(&memory.nd_profile[0].upload_count));
    d->side=1;xpkit_nd_draw_cursor(d);assert(rotations==1&&matrices==0);
    xpkit_health[7]=0;vertices=0;xpkit_nd_draw_cursor(d);assert(vertices==0);
    assert(xpkit_nd_cursor(100,100,d)==xplm_CursorDefault);
    d->side=0;d->seen=0;xpkit_nd_poll();assert(!d->inside&&d->events[4].type==4);
    assert(xpkit_nd_scroll(100,100,1,1,d)==0);
    assert(xpkit_nd_scroll(100,100,0,1,d)==1&&d->events[5].type==3);
    xpkit_nd[1].side=1;xpkit_nd[1].device=(XPLMAvionicsID)2;
    xpkit_nd[0].inside=xpkit_nd[0].down=xpkit_nd[0].seen=1;
    xpkit_nd[1].inside=xpkit_nd[1].down=xpkit_nd[1].seen=1;
    xpkit_health[6]=xpkit_health[7]=1;count=redraws;
    xpkit_nd_renderer_lost();
    assert(redraws==count+2&&!xpkit_health[6]&&!xpkit_health[7]);
    for(int side=0;side<2;++side)assert(!xpkit_nd[side].inside&&!xpkit_nd[side].down&&!xpkit_nd[side].seen);
    /* Helper restart pending: the device holds its last frame (here none: black), never the native ND. */
    vertices=0;xpkit_nd_draw_device(d);assert(fallbacks==0&&vertices==0&&matrices==0);
    assert(!d->presented_frame&&!xpkit_nd_frame_pending(d,4,0,1));
    /* No web renderer can run (restarts used up): the native ND. */
    web_possible=0;views=0;xpkit_nd_draw_device(d);assert(fallbacks==1&&views==0&&matrices==0);
    web_possible=1;
    assert(!atomic_load(&memory.nd_profile[0].snapshot_count)&&!atomic_load(&memory.nd_profile[0].upload_count));
    assert(XPKIT_ND_ZOOM_DEFAULT==0&&XPKIT_ND_ZOOM_MAX==4);
    d->zoom=XPKIT_ND_ZOOM_DEFAULT;
    d->command[3]=(XPLMCommandRef)3;d->command[4]=(XPLMCommandRef)4;
    for(int i=0;i<10;++i)xpkit_nd_command(d->command[4],xplm_CommandBegin,d);
    assert(d->zoom==4);
    for(int i=0;i<10;++i)xpkit_nd_command(d->command[3],xplm_CommandBegin,d);
    assert(d->zoom==0);
    atomic_store(&memory.zoom_delta[0],99);xpkit_nd_poll();assert(d->zoom==4);
    atomic_store(&memory.zoom_delta[0],-99);xpkit_nd_poll();assert(d->zoom==0);
    /* Each ND has its own step; with the panels synced on the flyPad a new step applies to both. */
    XpKitNd *fo=&xpkit_nd[1];
    atomic_store(&memory.zoom_delta[1],2);xpkit_nd_poll();assert(d->zoom==0&&fo->zoom==2);
    efis_flypad.sync=1;xpkit_nd_poll();assert(d->zoom==0&&fo->zoom==2);   /* switching it on copies nothing */
    xpkit_nd_command(d->command[3],xplm_CommandBegin,d);assert(d->zoom==0&&fo->zoom==2);   /* already the closest: no change */
    xpkit_nd_command(d->command[4],xplm_CommandBegin,d);assert(d->zoom==1&&fo->zoom==1);
    atomic_store(&memory.zoom_delta[1],1);xpkit_nd_poll();assert(d->zoom==2&&fo->zoom==2);
    atomic_store(&memory.zoom_delta[0],1);xpkit_nd_poll();xpkit_nd_poll();assert(d->zoom==3&&fo->zoom==3);
    efis_flypad.sync=0;atomic_store(&memory.zoom_delta[0],-1);xpkit_nd_poll();assert(d->zoom==2&&fo->zoom==3);
    /* Pop-up: 3:4 at 80 % of the screen height instead of X-Plane's full-screen default. */
    mfda_av.set_popup_visible=show_popup;mfda_av.is_popup_visible=popup_visible;
    mfda_av.get_geometry=get_geom;mfda_av.set_geometry=set_geom;
    d->command[0]=(XPLMCommandRef)10;xpkit_nd_command(d->command[0],xplm_CommandBegin,d);
    assert(popup_shown&&geom[1]-geom[3]==785&&geom[2]-geom[0]==785*768/1024);
    xpkit_nd_command(d->command[0],xplm_CommandBegin,d);assert(!popup_shown);
    /* PFD devices: active = both bound (no library frame needed), so the atlas PFD never shows. */
    XpKitPfd *f=&xpkit_pfd[0];
    xpkit_pfd[0].side=0;xpkit_pfd[1].side=1;xpkit_pfd[0].device=(XPLMAvionicsID)20;xpkit_pfd[1].device=(XPLMAvionicsID)21;
    refs.side[0].display_valid=refs.side[1].display_valid=1;
    memset(&memory,0,sizeof(memory));memset(xpkit_health,0,sizeof(xpkit_health));memset(xpkit_uploaded,0,sizeof(xpkit_uploaded));
    web_possible=1;xpkit_pfd_poll();assert(xpkit_health[19]==1&&xpkit_pfd[0].rendered_draws==0);
    /* Web renderer starting (no frame yet): black, never the native PFD, no per-frame redraws. */
    views=0;pfd_natives=0;xpkit_pfd_draw_device(f);assert(views==1&&pfd_natives==0&&f->presented_frame==0);
    count=redraws;xpkit_pfd_poll();xpkit_pfd_poll();assert(redraws==count);
    /* A new frame: one redraw request, presented, then quiet (held). */
    atomic_store(&memory.frame_seq[0],2);xpkit_pfd_poll();assert(redraws==count+1);
    xpkit_health[4]=1;xpkit_uploaded[0]=2;f->presented_frame=2;count=redraws;
    xpkit_pfd_poll();xpkit_pfd_poll();assert(redraws==count);
    /* Live and nothing new: quiet on macOS; Windows draws every frame, for a picture that arrives after the check. */
    xpkit_health[0]=xpkit_health[1]=1;xpkit_pfd_poll();count=redraws;
    xpkit_pfd_poll();xpkit_pfd_poll();
#if IBM
    assert(redraws==count+2);
#else
    assert(redraws==count);
#endif
    xpkit_health[0]=xpkit_health[1]=0;xpkit_pfd_poll();
    /* No web renderer can run: native PFD, redrawn every frame. */
    web_possible=0;count=redraws;xpkit_pfd_poll();xpkit_pfd_poll();xpkit_pfd_poll();assert(redraws==count+6);
    views=0;xpkit_pfd_draw_device(f);assert(pfd_natives==1&&views==0);
    web_possible=1;
    /* The taxi camera: last on a lit PFD, whichever renderer drew it, and never on a dark one; one redraw per picture. */
    views=pfd_natives=0;xpkit_pfd_draw_device(f);assert(views==1&&camera_drawn[0]==3&&!camera_drawn[1]);xpkit_pfd_poll();
    camera_new[1]=2;count=redraws;for(int i=0;i<4;++i)xpkit_pfd_poll();assert(redraws==count+2);
    views=pfd_natives=0;xpkit_pfd_draw_device(&xpkit_pfd[1]);assert(camera_drawn[1]==1&&views==1);
    refs.side[1].display_valid=0;xpkit_pfd_draw_device(&xpkit_pfd[1]);assert(camera_drawn[1]==1);refs.side[1].display_valid=1;
    puts("Native PFD devices: bound = active, held web frame (black before the first) while a web renderer can run, native PFD every frame only without one, the taxi camera last and one redraw per picture passed");
    puts("Native ND input: ordered clicks, five airport zoom levels (on both NDs with the panels synced), native cursor geometry, separate texture/presentation scheduling, no cursor uploads, held frame while the helper restarts, native ND only without a web renderer and 3:4 pop-up passed");
    return 0;
}
