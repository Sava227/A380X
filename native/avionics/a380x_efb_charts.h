/* SPDX-License-Identifier: GPL-3.0-or-later
 * The pilot's own charts for the flyPad (XPLM-free): the PDF, PNG and JPG files in one folder and its subfolders.
 * Listing, reading and drawing run on a worker thread, one request at a time per tablet, as the web requests of
 * a380x_simbrief_net.c. macOS draws PDF pages and reduces large pictures; elsewhere both are refused with the reason.
 */
#ifndef A380X_EFB_CHARTS_H
#define A380X_EFB_CHARTS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void a380x_charts_init(const char *folder);   /* UTF-8, "" / NULL = none; the first listing creates it */
void a380x_charts_shutdown(void);             /* waits for running workers, frees everything */

/* slot: 0, 1 = the tablets. what:
 *   charts                  the listing: {"files":[["EGLL/ILS 27R.pdf","PDF",3],...],"more":<files not listed>}
 *                           (name, PDF | IMAGE, pages: 0 = not known)
 *   chart/<index>/<page>    one page as a picture, PNG or JPEG; index: position in this tablet's last listing
 * get: 1 = started, 0 = the slot is busy. poll (main thread): 0 = idle or busy, 1 = answered (data/size valid until
 * free or the next get), -1 = failed (error: text for the pilot). */
int a380x_charts_get(int slot, const char *what);
int a380x_charts_poll(int slot, const char **data, size_t *size, const char **error);
void a380x_charts_free(int slot);

#ifdef __cplusplus
}
#endif

#endif
