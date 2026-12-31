/* SPDX-License-Identifier: GPL-3.0-or-later
 * The flyPad's saved settings (a380x_efb.h) for the tests of the modules that follow them: a plain list with the same
 * answers as the store of a380x_efb_flypad.inc.
 */
#ifndef A380X_TEST_FLYPAD_SETTINGS_H
#define A380X_TEST_FLYPAD_SETTINGS_H
#include "a380x_efb.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct { char key[64], value[64]; } flypad_entry[16];
static int flypad_entries;
static unsigned flypad_revision = 1;
static int flypad_full;       /* the store refuses to save */
static int flypad_saves;      /* calls of a380x_efb_set_setting by the module */

/* The pilot changes a setting on the page (value as the page saves it). */
static inline void flypad_save(const char *key, const char *value)
{
    int i = 0;
    while (i < flypad_entries && strcmp(flypad_entry[i].key, key)) ++i;
    assert(i < 16);
    if (i == flypad_entries) ++flypad_entries;
    else if (!strcmp(flypad_entry[i].value, value)) return;
    snprintf(flypad_entry[i].key, sizeof(flypad_entry[i].key), "%s", key);
    snprintf(flypad_entry[i].value, sizeof(flypad_entry[i].value), "%s", value);
    ++flypad_revision;
}
const char *a380x_efb_setting(const char *key, const char *fallback)
{
    int i;
    for (i = 0; i < flypad_entries; ++i)
        if (!strcmp(flypad_entry[i].key, key) && strcmp(flypad_entry[i].value, "%")) return flypad_entry[i].value;
    return fallback;
}
unsigned a380x_efb_settings_revision(void) { return flypad_revision; }
static int flypad_turnaround;            /* the turnaround at one press is not over */
int a380x_efb_turnaround(void) { return flypad_turnaround; }
int a380x_efb_set_setting(const char *key, const char *value)
{
    ++flypad_saves;
    if (flypad_full) return 0;
    flypad_save(key, value);
    return 1;
}

#endif
