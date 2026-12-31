/* SPDX-License-Identifier: GPL-3.0-or-later
 * A small scenery tile (.dsf) with facades, for the tests of a380x_jetway_scenery.h. */
#ifndef TEST_DSF_MAKE_H
#define TEST_DSF_MAKE_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *name; int height, n; double lat[8], lon[8]; int kind[8]; } DsfFac;      /* kind: of the wall from this corner to the next */
typedef struct { unsigned char b[1 << 16]; size_t n; } DsfFile;

static void dsf_w(DsfFile *f, unsigned v, int bytes) { while (bytes-- > 0 && f->n < sizeof f->b) { f->b[f->n++] = (unsigned char)v; v >>= 8; } }
static void dsf_wf(DsfFile *f, double v) { const float x = (float)v; unsigned u; memcpy(&u, &x, 4); dsf_w(f, u, 4); }
static void dsf_ws(DsfFile *f, const char *text) { do dsf_w(f, (unsigned char)*text, 1); while (*text++); }
static size_t dsf_begin(DsfFile *f, const char *name) { const size_t at = f->n; int i; for (i = 3; i >= 0; --i) dsf_w(f, (unsigned char)name[i], 1); dsf_w(f, 0, 4); return at; }
static void dsf_end(DsfFile *f, size_t at) { const size_t n = f->n; f->n = at + 4; dsf_w(f, (unsigned)(n - at), 4); f->n = n; }
/* One plane of a pool. code: 1 as differences, 2 in runs, 3 both */
static void dsf_plane(DsfFile *f, const unsigned *v, int n, int code)
{
    unsigned d[8];
    int i, k;
    for (i = 0; i < n; ++i) d[i] = code & 1 ? (v[i] - (i ? v[i - 1] : 0)) & 65535 : v[i];
    dsf_w(f, (unsigned)code, 1);
    for (i = 0; i < n; i += k) {
        for (k = 1; i + k < n && d[i + k] == d[i]; ++k) { }
        if (code < 2) { dsf_w(f, d[i], 2); k = 1; }
        else if (k > 1) { dsf_w(f, 128u | (unsigned)k, 1); dsf_w(f, d[i], 2); }
        else { dsf_w(f, 1, 1); dsf_w(f, d[i], 2); }
    }
}
/* code: of the pools; polygon: the command 12 to 15; noise: with roads, objects, ground and remarks between them */
static void dsf_make(DsfFile *f, const DsfFac *fac, int count, int code, int polygon, int noise)
{
    size_t atom, part;
    int i, j, k;
    unsigned v[8];
    f->n = 0;
    memcpy(f->b, "XPLNEDSF", 8); f->n = 8; dsf_w(f, 1, 4);
    atom = dsf_begin(f, "HEAD"); part = dsf_begin(f, "PROP"); dsf_ws(f, "sim/planet"); dsf_ws(f, "earth"); dsf_end(f, part); dsf_end(f, atom);
    atom = dsf_begin(f, "DEFN");
    part = dsf_begin(f, "OBJT"); dsf_ws(f, "lib/none.obj"); dsf_end(f, part);
    part = dsf_begin(f, "POLY"); for (i = 0; i < count; ++i) dsf_ws(f, fac[i].name); dsf_end(f, part);
    dsf_end(f, atom);
    atom = dsf_begin(f, "GEOD");
    for (i = 0; i < count; ++i) {
        part = dsf_begin(f, "POOL"); dsf_w(f, (unsigned)fac[i].n, 4); dsf_w(f, 3, 1);
        for (k = 0; k < 3; ++k) {
            for (j = 0; j < fac[i].n; ++j) v[j] = k == 2 ? (unsigned)fac[i].kind[j] : (unsigned)floor(((k ? fac[i].lat[j] : fac[i].lon[j]) - floor((k ? fac[i].lat[0] : fac[i].lon[0]) * 32.0 - 0.5) / 32.0) * 16.0 * 65535.0 + 0.5);
            dsf_plane(f, v, fac[i].n, (code + k) & 3);
        }
        dsf_end(f, part);
    }
    for (i = 0; i < count; ++i) {
        part = dsf_begin(f, "SCAL");
        dsf_wf(f, 1.0 / 16.0); dsf_wf(f, floor(fac[i].lon[0] * 32.0 - 0.5) / 32.0); dsf_wf(f, 1.0 / 16.0); dsf_wf(f, floor(fac[i].lat[0] * 32.0 - 0.5) / 32.0); dsf_wf(f, 0.0); dsf_wf(f, 0.0);
        dsf_end(f, part);
    }
    dsf_end(f, atom);
    atom = dsf_begin(f, "CMDS");
    for (i = 0; i < count; ++i) {
        if (noise) {
            static const unsigned char other[] = {2, 1, 2, 3, 4,  6, 9,  7, 0, 0,  8, 0, 0, 1, 0,  9, 2, 1, 0, 2, 0,  10, 0, 0, 2, 0,  11, 1, 1, 2, 3, 4,  16,  17, 1,  18, 1, 0, 0, 0, 0, 0, 0, 0, 0,
                23, 1, 12, 13,  24, 1, 12, 13, 14, 15,  25, 0, 0, 3, 0,  26, 0,  27, 0,  28, 0, 0, 3, 0,  29, 1, 13, 13,  30, 0,  31, 0, 0, 3, 0,  32, 2, 12, 12,  33, 1, 0, 14,  34, 1, 0, 0, 0, 15};
            for (j = 0; j < (int)sizeof other; ++j) dsf_w(f, other[j], 1);
        }
        dsf_w(f, 1, 1); dsf_w(f, (unsigned)i, 2);
        dsf_w(f, 3u + (unsigned)i % 3, 1); dsf_w(f, (unsigned)i, i % 3 == 0 ? 1 : i % 3 == 1 ? 2 : 4);
        dsf_w(f, (unsigned)polygon, 1); dsf_w(f, (unsigned)fac[i].height, 2);
        if (polygon == 13) { dsf_w(f, 0, 2); dsf_w(f, (unsigned)fac[i].n, 2); continue; }
        if (polygon == 15) { dsf_w(f, 1, 1); dsf_w(f, 0, 2); dsf_w(f, (unsigned)fac[i].n, 2); continue; }
        if (polygon == 14) dsf_w(f, 2, 1);
        dsf_w(f, (unsigned)fac[i].n, 1); for (j = 0; j < fac[i].n; ++j) dsf_w(f, (unsigned)j, 2);
        if (polygon == 14) { dsf_w(f, 2, 1); dsf_w(f, 1, 2); dsf_w(f, 0, 2); }                  /* a hole */
    }
    dsf_end(f, atom);
    for (i = 0; i < 4; ++i) dsf_w(f, 0x5A5A5A5Au, 4);                                             /* its check sum, which nobody looks at */
}
static void dsf_save(const char *path, const void *bytes, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(bytes, 1, n, f) != n || fclose(f)) { fprintf(stderr, "cannot write the test's tile\n"); exit(2); }
}
#endif
