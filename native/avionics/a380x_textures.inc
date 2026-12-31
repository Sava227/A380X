/* SPDX-License-Identifier: GPL-3.0-or-later
 * The installed texture set (a380x_textures.h) for the flyPad, Settings > X-Plane Options, and for Log.txt. Looked up once when the
 * plugin starts: the installer changes the files only while X-Plane is closed. */
#include "a380x_textures.h"

static struct { A380XTextureSet set; int mb; } texset;

static void texset_json(A380XEfbJson *j, int tablet)
{
    (void)tablet;
    a380x_efbj_string(j, "set", texset.set == TEXSET_2K ? "2k" : "full");
    a380x_efbj_int(j, "mb", texset.mb);
}

/* After a380x_efb_init. An unknown set is no part of the flyPad: the page then shows nothing about textures. */
static void texset_init(void)
{
    static const A380XEfbPart part = {"textures", texset_json, NULL};
    char plugin[1024] = "", path[1200], line[120];
    unsigned char head[TEXSET_HEADER];
    FILE *f = NULL;
    texset.set = TEXSET_UNKNOWN;
    XPLMGetPluginInfo(XPLMGetMyID(), NULL, plugin, NULL, NULL);
    if (a380x_texture_probe_path(path, sizeof(path), plugin)) f = fopen(path, "rb");
    if (f) {
        texset.set = a380x_texture_set(head, fread(head, 1, sizeof(head), f), &texset.mb);
        fclose(f);
    }
    if (texset.set == TEXSET_UNKNOWN) {
        XPLMDebugString("A380X textures: set unknown, no picture of 4096 or 2048 pixels at " TEXSET_PROBE "\n");
        return;
    }
    snprintf(line, sizeof(line), "A380X textures: %s, about %d MB of video memory\n", texset.set == TEXSET_2K ? "2K" : "full size", texset.mb);
    XPLMDebugString(line);
    if (!a380x_efb_add_part(&part)) XPLMDebugString("A380X textures: the flyPad has no room for this information\n");
}
