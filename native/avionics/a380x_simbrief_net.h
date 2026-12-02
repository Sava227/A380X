/* SPDX-License-Identifier: GPL-3.0-or-later
 * SimBrief fetch (XPLM-free): the latest OFP of the stored pilot ID / Navigraph alias, over HTTPS on a worker
 * thread (macOS libcurl, Windows WinHTTP), parsed there (a380x_simbrief.c) and handed to the main thread by
 * a380x_simbrief_poll(). Requests are only made on a crew action (SimBrief asks clients not to poll).
 * The ID is kept in <X-Plane>/Output/preferences/A380X-XP12_simbrief.prf.
 */
#ifndef A380X_SIMBRIEF_NET_H
#define A380X_SIMBRIEF_NET_H

#include "a380x_simbrief.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { A380X_SB_IDLE = 0, A380X_SB_BUSY, A380X_SB_DONE, A380X_SB_FAILED } A380XSimbriefStatus;

void a380x_simbrief_init(const char *prefs_file);   /* loads the stored ID; "" / NULL = none stored */
void a380x_simbrief_shutdown(void);                 /* waits for a running fetch, frees the OFP */

/* Pilot ID (1..7 digits) or Navigraph alias (letters, digits, _ - .); saved at once. 0 = rejected. */
int a380x_simbrief_set_pilot_id(const char *id);
const char *a380x_simbrief_pilot_id(void);

int a380x_simbrief_fetch(void);                     /* 1 = started; 0 = no ID or already busy */
A380XSimbriefStatus a380x_simbrief_poll(void);      /* main thread, every frame: takes a finished fetch in */
A380XSimbriefStatus a380x_simbrief_status(void);
const A380XOfp *a380x_simbrief_ofp(void);           /* the last good OFP, NULL if none */
unsigned a380x_simbrief_revision(void);             /* +1 for every OFP taken in */
const char *a380x_simbrief_message(void);           /* why the last fetch failed */
/* flyPad "Load into FMS": the current OFP goes to the FMS as a company F-PLN (MFD INIT INSERT* / CLEAR*).
 * The FMS side takes the request once per post. */
void a380x_simbrief_post_uplink(void);
int  a380x_simbrief_take_uplink(void);

#ifdef __cplusplus
}
#endif

#endif
