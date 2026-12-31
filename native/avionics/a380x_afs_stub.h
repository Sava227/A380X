/* SPDX-License-Identifier: GPL-3.0-or-later
 * Stand-alone builds of a single system adapter (the test_*_adapter.c programs) have no A380XAFS link: the C
 * AP/FD/A-THR and the C thrust path run as before. The plugin itself includes a380x_afs_link.inc first, which
 * defines A380X_AFS_LINK_INC and the real functions. */
#ifndef A380X_AFS_LINK_INC
#ifndef A380X_AFS_STUB_H
#define A380X_AFS_STUB_H
#include "../afs/a380x_afs_wire.h"
static inline int afsl_active(void) { return 0; }
static inline int afsl_took(void) { return 0; }
static inline int afsl_released(void) { return 0; }
static inline int afsl_athr_driving(void) { return 0; }
static inline const A380XAfsStateWire *afsl_state(void)
{
    static const A380XAfsStateWire zero;
    return &zero;
}
static inline int afsl_note(char *out, int size) { (void)out; (void)size; return 0; }
static inline void afsl_set(int which, double value) { (void)which; (void)value; }
#endif
#endif
