/* SPDX-License-Identifier: GPL-3.0-or-later
 * SimBrief fetch (XPLM-free): the latest OFP of the stored pilot ID / Navigraph alias, over HTTPS on a worker
 * thread (macOS libcurl, Windows WinHTTP), parsed there (a380x_simbrief.c) and handed to the main thread by
 * a380x_simbrief_poll(). Requests are only made on a crew action (SimBrief asks clients not to poll).
 * The ID is kept in <X-Plane>/Output/preferences/A380X-XP12_simbrief.prf.
 */
#ifndef A380X_SIMBRIEF_NET_H
#define A380X_SIMBRIEF_NET_H

#include <stddef.h>
#include "a380x_simbrief.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { A380X_SB_IDLE = 0, A380X_SB_BUSY, A380X_SB_DONE, A380X_SB_FAILED } A380XSimbriefStatus;

void a380x_simbrief_init(const char *prefs_file);   /* loads the stored ID; "" / NULL = none stored */
void a380x_simbrief_shutdown(void);                 /* waits for a running fetch, frees the OFP */

/* Pilot ID (1..7 digits) or Navigraph alias (letters, digits, _ - .); saved at once, "" forgets it. 0 = rejected. */
int a380x_simbrief_set_pilot_id(const char *id);
const char *a380x_simbrief_pilot_id(void);

int a380x_simbrief_fetch(void);                     /* the saved ID: 1 = started; 0 = no ID or already busy */
int a380x_simbrief_fetch_for(const char *id);       /* another user: the ID is not saved */
/* Does SimBrief know this ID? 1 = started. The answer is SimBrief's own JSON text, also when it says no; the OFP taken
 * in before stays. A fetch like the others for busy, status and message. */
int a380x_simbrief_check(const char *id);
const char *a380x_simbrief_checked(size_t *size);   /* the answer of the last check; NULL: it failed */
const char *a380x_simbrief_fetching(void);          /* whose plan the running (or last) fetch asks for */
int a380x_simbrief_checking(void);                  /* ... and 1 when it only checks the ID */
A380XSimbriefStatus a380x_simbrief_poll(void);      /* main thread, every frame: takes a finished fetch in */
A380XSimbriefStatus a380x_simbrief_status(void);
const A380XOfp *a380x_simbrief_ofp(void);           /* the last good OFP, NULL if none */
unsigned a380x_simbrief_revision(void);             /* +1 for every OFP taken in */
const char *a380x_simbrief_message(void);           /* why the last fetch failed */
/* SimBrief's own JSON text of the last good OFP (the flyPad page parses it itself); NULL if none. */
const char *a380x_simbrief_raw(size_t *size);

/* flyPad weather / controller lists: GET https://api.flybywiresim.com<path> on a worker thread, only for a path
 * that starts with /metar, /taf, /atis or /api/v1/atc, one request per slot (0, 1 = the tablets, 2 = D-ATIS on the MFD).
 * get: 1 = started. poll (main thread): 0 = idle or busy, 1 = answered (data/size valid until free or the next get),
 * -1 = failed (error). The service is FlyByWire's public API; nothing but the path is sent. */
int a380x_web_get(int slot, const char *path);
int a380x_web_poll(int slot, const char **data, size_t *size, const char **error);
void a380x_web_free(int slot);
/* flyPad "Load into FMS": the current OFP goes to the FMS as a company F-PLN (MFD INIT INSERT* / CLEAR*).
 * The FMS side takes the request once per post. */
void a380x_simbrief_post_uplink(void);
int  a380x_simbrief_take_uplink(void);

#ifdef __cplusplus
}
#endif

#endif
