/* SPDX-License-Identifier: GPL-3.0-or-later
 * The autopilot plugin A380XAFS as one more plugin in the stand-in X-Plane of test_xplane.h: its five entry points have other names
 * here, so that a test can have the cockpit's plugin beside it. */
#define XPluginStart afs_start
#define XPluginStop afs_stop
#define XPluginEnable afs_enable
#define XPluginDisable afs_disable
#define XPluginReceiveMessage afs_message
#include "../afs/afs_geo.c"
#include "../afs/afs_plan.c"
#include "../afs/afs_lnav.c"
#include "../afs/afs_vnav.c"
#include "../afs/afs_laws.c"
#include "../afs/afs_fg.c"
#include "../afs/afs_plugin.c"
