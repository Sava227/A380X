/* SPDX-License-Identifier: GPL-3.0-or-later
 * Which texture set is installed: made-up aircraft folders on the disk, a mock of X-Plane and of the tablets. */
/* with: a380x_efb_core.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "XPLMPlugin.h"
#include "XPLMUtilities.h"
#include "a380x_efb.h"

static char plugin_file[1024], said[400];
static const A380XEfbPart *added;
static int room = 1;
XPLMPluginID XPLMGetMyID(void) { return 7; }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *signature, char *description)
{
    (void)id; (void)name; (void)signature; (void)description;
    strcpy(path, plugin_file);
}
void XPLMDebugString(const char *text) { snprintf(said + strlen(said), sizeof(said) - strlen(said), "%s", text); }
int a380x_efb_add_part(const A380XEfbPart *part) { if (room) added = part; return room; }
#include "a380x_textures.inc"

static int errors, checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++errors; fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #expr, said); } } while (0)

static void folders(char *file)   /* makes every folder above the file */
{
    char *cut;
    for (cut = file + 1; (cut = strchr(cut, '/')) != NULL; ++cut) { *cut = 0; mkdir(file, 0755); *cut = '/'; }
}
static void start(const char *plugin) { snprintf(plugin_file, sizeof(plugin_file), "%s", plugin); added = NULL; said[0] = 0; texset_init(); }
/* What the page gets; "" when the plugin has nothing to say */
static const char *frame(void)
{
    static char text[200];
    A380XEfbJson j;
    if (!added) return "";
    a380x_efbj_init(&j, text, sizeof(text));
    a380x_efbj_object(&j, NULL);
    added->json(&j, 0);
    a380x_efbj_end(&j, '}');
    a380x_efbj_finish(&j);
    return text;
}
static void png(const char *path, unsigned width, int colour, size_t bytes)
{
    unsigned char b[33] = {137, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    FILE *f = fopen(path, "wb");
    b[16] = b[20] = (unsigned char)(width >> 24); b[17] = b[21] = (unsigned char)(width >> 16);
    b[18] = b[22] = (unsigned char)(width >> 8); b[19] = b[23] = (unsigned char)width; b[24] = 8; b[25] = (unsigned char)colour;
    if (!f || fwrite(b, 1, bytes, f) != bytes) exit(2);
    fclose(f);
}

int main(int argc, char **argv)
{
    char plugin[1024], probe[1200], path[64];
    if (argc < 2) return 2;
    snprintf(plugin, sizeof(plugin), "%s/Aircraft/A 380/plugins/A380XAvionics/mac_x64/A380XAvionics.xpl", argv[1]);
    snprintf(probe, sizeof(probe), "%s/Aircraft/A 380/" TEXSET_PROBE, argv[1]);
    folders(probe);

    start(plugin);
    CHECK(!added && strstr(said, "set unknown") && strstr(said, "mip01"));              /* no such file */
    png(probe, 4096, 2, 33); start(plugin);
    CHECK(!strcmp(frame(), "{\"set\":\"full\",\"mb\":1250}") && !strcmp(said, "A380X textures: full size, about 1250 MB of video memory\n"));
    CHECK(added && !strcmp(added->key, "textures") && !added->action);
    png(probe, 4096, 6, 33); start(plugin);
    CHECK(!strcmp(frame(), "{\"set\":\"full\",\"mb\":1730}"));                          /* still with its alpha channel */
    png(probe, 2048, 2, 33); start(plugin);
    CHECK(!strcmp(frame(), "{\"set\":\"2k\",\"mb\":550}") && !strcmp(said, "A380X textures: 2K, about 550 MB of video memory\n"));
    room = 0; start(plugin); room = 1;
    CHECK(!added && strstr(said, "no room"));
    png(probe, 1024, 2, 33); start(plugin); CHECK(!added && strstr(said, "set unknown"));  /* neither of the two */
    png(probe, 4096, 2, 20); start(plugin); CHECK(!added);                                  /* cut off */
    { FILE *f = fopen(probe, "wb"); fputs("version https://git-lfs.github.com/spec/v1\n", f); fclose(f); }
    start(plugin); CHECK(!added && strstr(said, "set unknown"));                            /* a Git LFS pointer, no picture */
    start("A380XAvionics.xpl"); CHECK(!added); start(""); CHECK(!added);                    /* no folder to look in */

    CHECK(a380x_texture_probe_path(probe, sizeof(probe), "C:\\X\\Aircraft\\A380\\plugins\\A380XAvionics\\win_x64\\A380XAvionics.xpl"));
    CHECK(!strcmp(probe, "C:\\X\\Aircraft\\A380/" TEXSET_PROBE));
    CHECK(!a380x_texture_probe_path(path, sizeof(path), plugin));                           /* never past the end of the buffer */
    if (errors) return 1;
    printf("%d checks passed\n", checks);
    return 0;
}
