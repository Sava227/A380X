/* SPDX-License-Identifier: GPL-3.0-or-later
 * afs_situation.inc: the autopilot in a situation file (docs/SITUATIONS.md), as the value a380x/afs/situation. A380XAvionics asks
 * for its size, which makes a new block, and reads it. A block it writes is tried on a copy at once (read as an int: 1, it fits)
 * and used at the start of the next frame, after the reset of a new flight. Included by afs_plugin.c after reset_afs. */
#include "a380x_situation_fmt.h"
#include "afs_situation_table.h"   /* made by tools/build_situation_table.py from situation_autopilot.txt: afs_module */

static XPLMDataRef g_sit_ref;
static unsigned char *g_sit_snap;
static SitBuf g_sit_out;
static SitRead g_sit_in;
static int g_sit_fits;             /* g_sit_in is to be used */

static int sit_fits(void *refcon) { (void)refcon; return g_sit_fits; }
static int sit_read(void *refcon, void *out, int at, int n)
{
    (void)refcon;
    if (!out) {
        g_sit_out.n = 0; g_sit_out.bad = 0;
        if (!g_sit_snap && !(g_sit_snap = (unsigned char *)malloc(sit_snapshot_size(&afs_module)))) return 0;
        sit_snapshot(&afs_module, g_sit_snap);
        sit_write(&g_sit_out, &afs_module, g_sit_snap);
        return g_sit_out.bad ? 0 : (int)g_sit_out.n;
    }
    if (g_sit_out.bad || at < 0 || n <= 0 || at >= (int)g_sit_out.n) return 0;
    if (n > (int)g_sit_out.n - at) n = (int)g_sit_out.n - at;
    memcpy(out, g_sit_out.p + at, (size_t)n);
    return n;
}
static void sit_put(void *refcon, void *data, int at, int n)
{
    SitReport rep;
    SitIn in = {0};
    (void)refcon;
    if (at || n <= 0 || !data) return;
    sit_read_free(&g_sit_in);
    in.p = (const unsigned char *)data; in.n = (size_t)n;
    g_sit_fits = sit_read_parse(&g_sit_in, &in, afs_module.name);
    if (g_sit_fits) { sit_read_try(&g_sit_in, &afs_module, &rep); g_sit_fits = rep.blocks > 0 && !rep.rejected_blocks; }
    if (!g_sit_fits) { sit_read_free(&g_sit_in); logline("situation: does not fit this version, the autopilot stays off"); }
}
static void sit_use_pending(void)
{
    if (!g_sit_in.r) return;
    sit_read_apply(&g_sit_in, &afs_module);
    sit_read_free(&g_sit_in);
    g_afs.lnav.requested = -1;     /* the leg that was asked for has been passed on already */
    logline("situation: autopilot, flight director and autothrust as saved");
}
static void sit_register(void)
{
    g_sit_ref = XPLMRegisterDataAccessor(A380X_AFS_SITUATION_DATAREF, xplmType_Data | xplmType_Int, 1, sit_fits, NULL, NULL, NULL, NULL,
                                         NULL, NULL, NULL, NULL, NULL, sit_read, sit_put, NULL, NULL);
}
static void sit_unregister(void)
{
    if (g_sit_ref) XPLMUnregisterDataAccessor(g_sit_ref);
    g_sit_ref = NULL;
    sit_read_free(&g_sit_in);
    free(g_sit_out.p); free(g_sit_snap);
    memset(&g_sit_out, 0, sizeof g_sit_out);
    g_sit_snap = NULL; g_sit_fits = 0;
}
