/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef A380X_EFB_H
#define A380X_EFB_H

#include <stddef.h>
#include "a380x_efb_core.h"   /* the frame's writer and the page's actions, for the parts below */

int a380x_efb_init(void);
void a380x_efb_shutdown(void);
void a380x_efb_update(float dt_seconds);
void a380x_efb_draw(void);
void a380x_efb_draw_window(int left, int bottom, int right, int top);
void a380x_efb_click(float atlas_x, float atlas_y);

/* Web EFB boundary (docs/EFB_DEVELOPMENT.md). The xp-kit adapter (a380x_xpkit_efb.inc, other
 * translation unit) registers how a tablet's web texture is drawn and whether it is live; the EFB
 * owns the cockpit devices, the touch events, the JSON frame and the validation of page actions. */
typedef struct {
    int (*live)(int tablet);                              /* fresh WebKit frame uploaded for this tablet */
    int (*draw)(int tablet, float width, float height);   /* draw it into the bound device framebuffer */
} A380XEfbWebHost;
void a380x_efb_set_web_host(const A380XEfbWebHost *host); /* NULL: no web renderer (native fallback) */
long a380x_efb_frame_json(int tablet, char *out, size_t cap); /* -1 on overflow; never NaN/Inf */
void a380x_efb_web_action(int tablet, const char *text);  /* "<id> <verb> [args]" from the page */
unsigned a380x_efb_change_serial(void);                   /* bumps on every touch, action or state change */
void a380x_efb_needs_drawing(int tablet);                 /* a new web frame for this tablet arrived */
/* GPWS / TAWS voice chosen on the EFB (Settings > Sounds): 0 = new A380, 1 = old A380. Saved in
 * X-Plane's preferences folder (A380X-XP12_efb.prf), so it survives restarts. */
int a380x_efb_gpws_voice(void);
void a380x_efb_set_gpws_voice(int old_voice);
int a380x_efb_atlas_needed(void);                         /* legacy panel-atlas tablet still needed */
/* A part of the plugin outside a380x_efb.c that has something on the tablets (throttle calibration, situations, ...): `key` is
 * the name of its object in the page's frame, frame.<key>, and the verb of its actions, post('<key> <args>'). Added once,
 * after a380x_efb_init; the part stays where it is. json writes the members of the object four times a second for each
 * tablet: values at hand, no work. action: 1 done or refused with a reason for the pilot (a380x_efb_tell), 0 not understood. */
typedef struct {
    const char *key;
    void (*json)(A380XEfbJson *j, int tablet);
    int (*action)(int tablet, const A380XEfbAction *a);
} A380XEfbPart;
int a380x_efb_add_part(const A380XEfbPart *part);         /* 0: no room, or the key is taken */
void a380x_efb_touch(void);                               /* a part's values changed: the page gets them at once */
int a380x_efb_shown(void);                                /* 1: a tablet is on; what a380x_efb_tell says to dark ones is lost */
typedef enum { A380X_EFB_STATUS, A380X_EFB_NOTICE, A380X_EFB_REFUSAL } A380XEfbTell;
void a380x_efb_tell(A380XEfbTell kind, const char *text); /* a line for the pilot: quietly, as news, as the reason of a refusal */
/* Payload split for weight & balance: passengers per cabin section (a380x_wb.h), their weight in the seat, and the
 * three holds with the bags. Returns 1 while this is the load the flyPad boarded, 0 when X-Plane's payload was set
 * elsewhere (then: that payload as passengers with bags, the rest as freight). */
int a380x_efb_payload_split(int pax[7], double *pax_kg, double cargo_kg[3]);
/* Settings saved on the flyPad, under FlyByWire's names without "A380X_" and as the page saves them (percent-encoded; some
 * are JSON: true, "NONE"). The revision changes with every saved setting. */
const char *a380x_efb_setting(const char *key, const char *fallback);
unsigned a380x_efb_settings_revision(void);
int a380x_efb_set_setting(const char *key, const char *value);   /* changed elsewhere in the cockpit; 0 = not saved */
int a380x_efb_refuelling(void);                           /* 1 refuelling, -1 defuelling, 0 neither */
int a380x_efb_turnaround(void);                           /* 1: the turnaround at one press waits or works */
void a380x_efb_plane_loaded(void);                        /* a new flight: loading, tug and ground services end */
void a380x_efb_sound_gone(void);                          /* X-Plane takes its sound system down: an announcement ends */
void a380x_efb_aircraft_loaded(void);                     /* the aircraft itself: other plugins read their files about it again */
/* Implemented by the FMS (a380x_fms_adapter.inc): an airport with its runways from X-Plane's navigation data as JSON for
 * the flyPad's performance pages (xp-kit-flypad/src/network.ts AirportData). Length, 0 when it is unknown. */
int a380x_fms_airport_text(const char *icao, char *out, size_t cap);
const char *a380x_fms_uplink_refusal(void);              /* why the FMS takes no plan from the tablet now; NULL: it does */
int a380x_fms_ap_in_nav(void);                            /* an autopilot is engaged and follows the flight plan (NAV) */

#endif
