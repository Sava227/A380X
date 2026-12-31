/* SPDX-License-Identifier: GPL-3.0-or-later
 * The ATC mailbox at the bottom of the lower centre screen (canvas 768 x 1024, y down): picture and keys. No XPLM. */
#ifndef A380X_CPDLC_BOX_H
#define A380X_CPDLC_BOX_H
#include "a380x_cpdlc.h"
#include "a380x_mfd_draw.h"

typedef enum { CPD_KEY_NONE, CPD_KEY_PREVIOUS, CPD_KEY_NEXT, CPD_KEY_PAGE, CPD_KEY_RECALL, CPD_KEY_CLOSE, CPD_KEY_1, CPD_KEY_2, CPD_KEY_3,
               CPD_KEY_PRINT, CPD_KEYS } CpdKey;
typedef enum { CPD_DO_NOTHING, CPD_DO_DRAW, CPD_DO_PRINT, CPD_DO_REPLY } CpdDo;    /* what is left for the adapter */
typedef struct {
    unsigned id, recall;       /* the message pick and page belong to; a closed one shown again */
    int pick, page;            /* the answer chosen but not sent (-1 none); page of a long text */
    int pages, seen;           /* a long text can only be answered after its last page was shown */
    int demo, tuned_khz;       /* training station; a frequency just put on VHF 1 standby */
    int printed;               /* PRINT was pressed: 1 printed, -1 not */
    double now;                /* time of the picture: RECALL is grey when nothing can be shown again */
    char service[24];          /* "" or why nothing can be sent: NO DATALINK, LINK LOST ... */
} CpdBox;

void cpd_box_init(CpdBox *v);
CpdMsg *cpd_box_message(Cpdlc *c, CpdBox *v);
void cpd_box_draw(MfdDrawList *dl, Cpdlc *c, CpdBox *v);
CpdKey cpd_box_hit(float x, float y);
CpdDo cpd_box_key(Cpdlc *c, CpdBox *v, CpdKey k, double now);
CpdDo cpd_box_pick(Cpdlc *c, CpdBox *v, CpdAnswer a, double now);      /* a command: picks the answer, the second press sends it */
#endif
