/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_situation.h: the situations (a380x_situation.inc, docs/SITUATIONS.md) for the ISCS window and the tablet, which are
 * another translation unit. The list is newest first; it changes with the revision. */
#ifndef A380X_SITUATION_H
#define A380X_SITUATION_H

typedef struct {
    const char *name, *from, *to;
    char where[12], when[16];                               /* "FL330", "3400 FT", "GND"; "23DEC 2135" */
    int automatic;                                          /* written by itself: its name is not for the pilot's files */
} A380XSituationLine;
int a380x_situation_line(int i, A380XSituationLine *out);   /* 0: no such line */
unsigned a380x_situation_revision(void);
const char *a380x_situation_text(void);                     /* the last message for the pilot */
int a380x_situation_working(void);                          /* a flight is being loaded */
int a380x_situation_last(void);                             /* the line "continue the last flight" takes, -1: none */
int a380x_situation_minutes(void);                          /* an automatic file every so many minutes; 0: off */
void a380x_situation_every(int minutes);
void a380x_situation_save(const char *name);                /* NULL: a name made from the flight */
void a380x_situation_load(int i, int cockpit_only);
void a380x_situation_continue(void);
void a380x_situation_delete(int i);

#ifdef A380X_SITUATION_FMT_H    /* what the tablets and the ground services keep in a file (a380x_efb_situation.inc) */
const SitModule *a380x_efb_situation_module(void);
void a380x_efb_situation_hold(void);                        /* every frame of a load */
void a380x_efb_situation_done(void);                        /* their block has been read */
#endif
#endif
