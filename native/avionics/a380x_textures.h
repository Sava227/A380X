/* SPDX-License-Identifier: GPL-3.0-or-later
 * Which texture set is installed, full size or 2K (docs/TEXTURES.md): told from the PNG header of one texture that is
 * smaller in the 2K set. */
#ifndef A380X_TEXTURES_H
#define A380X_TEXTURES_H
#include <stddef.h>
#include <string.h>

/* The captain's main panel: in every version of the aircraft, and no livery brings its own (test_texture_sets.py checks both widths) */
#define TEXSET_PROBE "textures/interior/cockpit-panels/a380_cockpit_mip01_8k_albedo.png"
#define TEXSET_FULL_WIDTH 4096
#define TEXSET_SMALL_WIDTH 2048
#define TEXSET_HEADER 26   /* bytes of a PNG file up to its colour type */

typedef enum { TEXSET_UNKNOWN, TEXSET_FULL, TEXSET_2K } A380XTextureSet;

/* The set, and in *mb about how much video memory all its textures need: measured with tools/texture_sets.py report, default livery.
 * An aircraft that has not been through "everyone" there still has colour files with an alpha channel: 480 MB more. */
static A380XTextureSet a380x_texture_set(const unsigned char *b, size_t n, int *mb)
{
    static const unsigned char png[16] = {137, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    unsigned long width;
    *mb = 0;
    if (n < TEXSET_HEADER || memcmp(b, png, sizeof(png))) return TEXSET_UNKNOWN;
    width = (unsigned long)b[16] << 24 | (unsigned long)b[17] << 16 | (unsigned long)b[18] << 8 | b[19];
    if (width == TEXSET_SMALL_WIDTH) { *mb = 550; return TEXSET_2K; }
    if (width != TEXSET_FULL_WIDTH) return TEXSET_UNKNOWN;
    *mb = b[25] == 6 ? 1730 : 1250;
    return TEXSET_FULL;
}

/* .../<aircraft>/plugins/A380XAvionics/<system>/A380XAvionics.xpl -> .../<aircraft>/ and the texture; 0 when that does not fit */
static int a380x_texture_probe_path(char *path, size_t size, const char *plugin)
{
    size_t n = strlen(plugin);
    int level;
    for (level = 0; level < 4; ++level) {
        while (n && plugin[n - 1] != '/' && plugin[n - 1] != '\\') --n;
        if (!n) return 0;
        --n;
    }
    if (n + 1 + sizeof(TEXSET_PROBE) > size) return 0;
    memcpy(path, plugin, n);
    path[n] = '/';
    memcpy(path + n + 1, TEXSET_PROBE, sizeof(TEXSET_PROBE));
    return 1;
}
#endif
