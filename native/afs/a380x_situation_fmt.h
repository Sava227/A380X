/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_situation_fmt.h: the blocks of a situation file (docs/SITUATIONS.md). A module (one translation unit) offers its saved
 * variables with a field table made by tools/build_situation_table.py from the compiler's own debug information. A file
 * carries the table of the version that wrote it, so a block is read field by field, by name: older and newer versions of the
 * structures still load. No X-Plane in here; A380XAvionics and A380XAFS both use it. */
#ifndef A380X_SITUATION_FMT_H
#define A380X_SITUATION_FMT_H
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* kind: i, u, f a number; s a structure (types[type]); p left out (pointers, handles, fields the list names with "-") */
typedef struct { const char *name; uint32_t off, size, count; int16_t type; char kind; } SitField;
typedef struct { const char *name; uint32_t size; const SitField *f; int n; } SitType;
/* key: the name of element i. A list that may grow or change its order is matched by it, not by the number. */
typedef struct { const char *name; uint32_t size, count; int16_t type; char kind; const char *(*key)(int i); } SitRoot;
typedef struct {
    const char *name;
    const SitType *types; int n_types;
    const SitRoot *roots; int n_roots;
    void *(*address)(int root);
} SitModule;
enum { SIT_MAX_TYPES = 4096, SIT_MAX_FIELDS = 4096, SIT_MAX_NAME = 96, SIT_MAX_BLOCK = 16 << 20, SIT_MAX_DEPTH = 24 };

#endif

#if !defined(SIT_TYPES_ONLY) && !defined(A380X_SITUATION_FMT_CODE)   /* a source that only hands out its module needs the types alone */
#define A380X_SITUATION_FMT_CODE
typedef struct { unsigned char *p; size_t n, cap; int bad; } SitBuf;
typedef struct { const unsigned char *p; size_t n, i; int bad; } SitIn;

/* ---- bytes: numbers are little endian ---- */
static inline void sb_put(SitBuf *b, const void *d, size_t n)
{
    if (b->bad) return;
    if (n > b->cap - b->n) {
        size_t c = b->cap ? b->cap : 65536;
        unsigned char *q;
        while (c - b->n < n) c *= 2;
        if (!(q = (unsigned char *)realloc(b->p, c))) { b->bad = 1; return; }
        b->p = q; b->cap = c;
    }
    if (n) memcpy(b->p + b->n, d, n);
    b->n += n;
}
static inline void sit_bytes4(unsigned char c[4], uint32_t v)
{
    c[0] = (unsigned char)v; c[1] = (unsigned char)(v >> 8); c[2] = (unsigned char)(v >> 16); c[3] = (unsigned char)(v >> 24);
}
static inline void sb_u32(SitBuf *b, uint32_t v) { unsigned char c[4]; sit_bytes4(c, v); sb_put(b, c, 4); }
static inline void sb_str(SitBuf *b, const char *s) { uint32_t n = (uint32_t)strlen(s); sb_u32(b, n); sb_put(b, s, n); }
static inline size_t sb_length(SitBuf *b) { sb_u32(b, 0); return b->n; }   /* room for the length of what follows */
static inline void sb_length_is(SitBuf *b, size_t from) { if (!b->bad) sit_bytes4(b->p + from - 4, (uint32_t)(b->n - from)); }
static inline const unsigned char *si_get(SitIn *s, size_t n)
{
    const unsigned char *r = s->p + s->i;
    if (s->bad || n > s->n - s->i) { s->bad = 1; return NULL; }
    s->i += n;
    return r;
}
static inline uint32_t si_u32(SitIn *s)
{
    const unsigned char *p = si_get(s, 4);
    return p ? (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24 : 0;
}
static inline void si_str(SitIn *s, char o[SIT_MAX_NAME])
{
    uint32_t l = si_u32(s);
    const unsigned char *p;
    o[0] = 0;
    if (l >= SIT_MAX_NAME) s->bad = 1;
    if (!(p = si_get(s, l))) return;
    memcpy(o, p, l); o[l] = 0;
}
static inline uint32_t sit_crc(const unsigned char *p, size_t n)
{
    uint32_t t[256], c = ~0u;
    size_t i;
    int k;
    for (i = 0; i < 256; ++i) {
        uint32_t v = (uint32_t)i;
        for (k = 0; k < 8; ++k) v = v & 1 ? 0xEDB88320u ^ v >> 1 : v >> 1;
        t[i] = v;
    }
    for (i = 0; i < n; ++i) c = t[(c ^ p[i]) & 255] ^ c >> 8;
    return ~c;
}
/* pairs <zeros> <literals> <bytes>; a run of 16 zeros or more ends a literal */
static inline void sb_sparse(SitBuf *b, const unsigned char *d, size_t n)
{
    size_t i = 0;
    while (i < n) {
        size_t z = i, l;
        while (z < n && !d[z]) ++z;
        for (l = z; l < n;) {
            size_t k = l, e = n - l > 16 ? l + 16 : n;
            while (k < e && !d[k]) ++k;
            if (k == e) break;
            l = k + 1;
        }
        sb_u32(b, (uint32_t)(z - i)); sb_u32(b, (uint32_t)(l - z)); sb_put(b, d + z, l - z);
        i = l;
    }
}
static inline int si_sparse(SitIn *s, unsigned char *d, size_t n)   /* d is zeroed */
{
    size_t i = 0;
    while (i < n) {
        size_t z = si_u32(s), l = si_u32(s);
        const unsigned char *p;
        if (s->bad || z > n - i || l > n - i - z || !(z + l)) return 0;
        i += z;
        if (!(p = si_get(s, l))) return 0;
        memcpy(d + i, p, l);
        i += l;
    }
    return s->i == s->n;
}

/* ---- write ---- */
/* What is left out is zero in the file: no addresses leave the computer. */
static inline void sit_blank(const SitModule *m, unsigned char *d, int type)
{
    int k;
    uint32_t c;
    for (k = 0; k < m->types[type].n; ++k) {
        const SitField *f = &m->types[type].f[k];
        if (f->kind == 'p') memset(d + f->off, 0, (size_t)f->size * f->count);
        else if (f->kind == 's') for (c = 0; c < f->count; ++c) sit_blank(m, d + f->off + (size_t)c * f->size, f->type);
    }
}
static inline size_t sit_root_bytes(const SitRoot *r) { return (size_t)r->size * r->count; }
static inline size_t sit_snapshot_size(const SitModule *m)
{
    size_t n = 0;
    int i;
    for (i = 0; i < m->n_roots; ++i) n += sit_root_bytes(&m->roots[i]);
    return n;
}
/* Main thread, at the end of a frame: plain copies only */
static inline void sit_snapshot(const SitModule *m, unsigned char *to)
{
    int i;
    for (i = 0; i < m->n_roots; ++i) {
        const void *a = m->address(i);
        size_t n = sit_root_bytes(&m->roots[i]);
        if (a) memcpy(to, a, n); else memset(to, 0, n);
        to += n;
    }
}
/* Any thread; the snapshot is changed (blanked). */
static inline void sit_write(SitBuf *b, const SitModule *m, unsigned char *snap)
{
    int i, k;
    uint32_t c;
    sb_str(b, m->name);
    sb_u32(b, (uint32_t)m->n_types);
    for (i = 0; i < m->n_types; ++i) {
        const SitType *t = &m->types[i];
        sb_str(b, t->name); sb_u32(b, t->size); sb_u32(b, (uint32_t)t->n);
        for (k = 0; k < t->n; ++k) {
            const SitField *f = &t->f[k];
            sb_str(b, f->name); sb_u32(b, f->off); sb_u32(b, f->size); sb_u32(b, f->count);
            sb_u32(b, (uint32_t)(int32_t)f->type); sb_u32(b, (uint32_t)f->kind);
        }
    }
    sb_u32(b, (uint32_t)m->n_roots);
    for (i = 0; i < m->n_roots; ++i) {
        const SitRoot *r = &m->roots[i];
        size_t from;
        if (r->kind == 's') for (c = 0; c < r->count; ++c) sit_blank(m, snap + (size_t)c * r->size, r->type);
        sb_str(b, r->name); sb_u32(b, r->size); sb_u32(b, r->count);
        sb_u32(b, (uint32_t)(int32_t)r->type); sb_u32(b, (uint32_t)r->kind);
        from = sb_length(b); sb_sparse(b, snap, sit_root_bytes(r)); sb_length_is(b, from);
        sb_u32(b, r->key ? r->count : 0);
        if (r->key) for (c = 0; c < r->count; ++c) sb_str(b, r->key((int)c));
        snap += sit_root_bytes(r);
    }
}

/* ---- read: every number of the file is checked before it is used ---- */
typedef struct { char name[SIT_MAX_NAME]; uint32_t off, size, count; int32_t type; char kind; } SitRField;
typedef struct { char name[SIT_MAX_NAME]; uint32_t size, n; SitRField *f; } SitRType;
typedef struct {
    char name[SIT_MAX_NAME];
    uint32_t size, count; int32_t type; char kind;
    unsigned char *data;
    char (*key)[SIT_MAX_NAME];
    int fits;                                  /* sit_read_try: this version has room for all of it */
} SitRRoot;
typedef struct { SitRType *t; uint32_t n; SitRRoot *r; uint32_t nr; int missing, fits; } SitRead;
typedef struct { int blocks, unknown_blocks, rejected_blocks, missing_fields; char first_rejected[SIT_MAX_NAME]; } SitReport;

static inline void sit_read_free(SitRead *r)
{
    uint32_t i;
    if (r->t) for (i = 0; i < r->n; ++i) free(r->t[i].f);
    if (r->r) for (i = 0; i < r->nr; ++i) { free(r->r[i].data); free(r->r[i].key); }
    free(r->t); free(r->r);
    memset(r, 0, sizeof *r);
}
static inline int sit_kind_ok(char k, uint32_t size)
{
    if (k == 's' || k == 'p') return 1;
    if (k == 'f') return size == 4 || size == 8;
    return (k == 'i' || k == 'u') && (size == 1 || size == 2 || size == 4 || size == 8);
}
static inline int sit_read_types(SitRead *r, SitIn *s)
{
    uint32_t i, k;
    r->n = si_u32(s);
    if (s->bad || r->n > SIT_MAX_TYPES || !(r->t = (SitRType *)calloc(r->n + 1, sizeof *r->t))) { r->n = 0; return 0; }
    for (i = 0; i < r->n; ++i) {
        SitRType *t = &r->t[i];
        si_str(s, t->name); t->size = si_u32(s); k = si_u32(s);
        if (s->bad || k > SIT_MAX_FIELDS || !(t->f = (SitRField *)calloc(k + 1, sizeof *t->f))) return 0;
        t->n = k;
        for (k = 0; k < t->n; ++k) {
            SitRField *f = &t->f[k];
            uint64_t bytes;
            si_str(s, f->name); f->off = si_u32(s); f->size = si_u32(s); f->count = si_u32(s);
            f->type = (int32_t)si_u32(s); f->kind = (char)si_u32(s);
            bytes = (uint64_t)f->size * f->count;
            if (s->bad || !sit_kind_ok(f->kind, f->size) || bytes > t->size || f->off > t->size - bytes) return 0;
        }
    }
    for (i = 0; i < r->n; ++i) for (k = 0; k < r->t[i].n; ++k) {
        const SitRField *f = &r->t[i].f[k];
        if (f->kind == 's' && (f->type < 0 || (uint32_t)f->type >= r->n || r->t[f->type].size != f->size)) return 0;
    }
    return 1;
}
static inline int sit_read_root(SitRead *r, SitIn *s, SitRRoot *o)
{
    SitIn d = {0};
    size_t bytes;
    uint32_t k;
    si_str(s, o->name); o->size = si_u32(s); o->count = si_u32(s); o->type = (int32_t)si_u32(s); o->kind = (char)si_u32(s);
    d.n = si_u32(s); d.p = si_get(s, d.n);
    if (s->bad || !sit_kind_ok(o->kind, o->size) || !o->size || !o->count || (uint64_t)o->size * o->count > SIT_MAX_BLOCK) return 0;
    if (o->kind == 's' && (o->type < 0 || (uint32_t)o->type >= r->n || r->t[o->type].size != o->size)) return 0;
    bytes = (size_t)o->size * o->count;
    if (!(o->data = (unsigned char *)calloc(1, bytes)) || !si_sparse(&d, o->data, bytes)) return 0;
    k = si_u32(s);
    if (!k && !s->bad) return 1;
    if (s->bad || k != o->count || k > SIT_MAX_FIELDS || !(o->key = (char (*)[SIT_MAX_NAME])calloc(k, sizeof *o->key))) return 0;
    for (k = 0; k < o->count; ++k) si_str(s, o->key[k]);
    return !s->bad;
}
static inline int sit_read_parse(SitRead *r, SitIn *s, const char *module)   /* 0: nothing of it is used */
{
    char name[SIT_MAX_NAME];
    uint32_t i, k;
    memset(r, 0, sizeof *r);
    si_str(s, name);
    if (s->bad || strcmp(name, module) || !sit_read_types(r, s)) return 0;
    k = si_u32(s);
    if (s->bad || k > SIT_MAX_FIELDS || !(r->r = (SitRRoot *)calloc(k + 1, sizeof *r->r))) return 0;
    r->nr = k;
    for (i = 0; i < r->nr; ++i) if (!sit_read_root(r, s, &r->r[i])) return 0;
    return 1;
}
static inline double sit_get(const unsigned char *p, char k, uint32_t n)
{
    if (k == 'f' && n == 4) { float v; memcpy(&v, p, 4); return v; }
    if (k == 'f') { double v; memcpy(&v, p, 8); return v; }
    if (n == 1) return k == 'u' ? (double)*p : (double)(signed char)*p;
    if (n == 2) { uint16_t v; memcpy(&v, p, 2); return k == 'u' ? (double)v : (double)(int16_t)v; }
    if (n == 4) { uint32_t v; memcpy(&v, p, 4); return k == 'u' ? (double)v : (double)(int32_t)v; }
    { uint64_t v; memcpy(&v, p, 8); return k == 'u' ? (double)v : (double)(int64_t)v; }
}
static inline int sit_set(unsigned char *p, char k, uint32_t n, double v)   /* 0: the number has no room there */
{
    double hi, lo;
    int64_t i;
    if (k == 'f' && n == 4) { float f = (float)v; memcpy(p, &f, 4); return 1; }
    if (k == 'f') { memcpy(p, &v, 8); return 1; }
    if (v != v) return 0;
    hi = ldexp(1.0, n == 8 ? 62 : (int)(8 * n) - (k == 'i')) - 1.0;
    lo = k == 'i' ? -hi - 1.0 : 0.0;
    if (v < lo || v > hi) return 0;
    i = (int64_t)v;
    if (n == 1) { uint8_t x = (uint8_t)i; memcpy(p, &x, 1); }
    else if (n == 2) { uint16_t x = (uint16_t)i; memcpy(p, &x, 2); }
    else if (n == 4) { uint32_t x = (uint32_t)i; memcpy(p, &x, 4); }
    else memcpy(p, &i, 8);
    return 1;
}
static inline int sit_zero(const unsigned char *p, size_t n) { while (n && !*p) { ++p; --n; } return !n; }
/* What the file does not know keeps its value, what is left out ('p') too. r->fits = 0: the file holds more than this version
 * has room for (a plan with more legs): then a count could point outside its array, so the block is not used. */
static inline void sit_copy(SitRead *r, const SitModule *m, unsigned char *dst, int type, const unsigned char *src, int rt, int depth)
{
    const SitRType *t = &r->t[rt];
    int k;
    uint32_t c, j, n;
    if (depth > SIT_MAX_DEPTH) { r->fits = 0; return; }
    for (k = 0; k < m->types[type].n; ++k) {
        const SitField *f = &m->types[type].f[k];
        const SitRField *g = NULL;
        if (f->kind == 'p') continue;
        if ((uint32_t)k < t->n && !strcmp(t->f[k].name, f->name)) g = &t->f[k];          /* the usual case */
        else for (j = 0; j < t->n; ++j) if (!strcmp(t->f[j].name, f->name)) { g = &t->f[j]; break; }
        if (!g || g->kind == 'p' || (f->kind == 's') != (g->kind == 's')) { r->missing++; continue; }
        n = f->count < g->count ? f->count : g->count;
        if (g->count > n && !sit_zero(src + g->off + (size_t)n * g->size, (size_t)(g->count - n) * g->size)) r->fits = 0;
        if (f->kind == 's') {
            for (c = 0; c < n; ++c)
                sit_copy(r, m, dst + f->off + (size_t)c * f->size, f->type, src + g->off + (size_t)c * g->size, g->type, depth + 1);
        } else if (f->kind == g->kind && f->size == g->size) memcpy(dst + f->off, src + g->off, (size_t)n * f->size);
        else for (c = 0; c < n; ++c)
            if (!sit_set(dst + f->off + (size_t)c * f->size, f->kind, f->size,
                         sit_get(src + g->off + (size_t)c * g->size, g->kind, g->size))) r->fits = 0;
    }
}
static inline void sit_root_copy(SitRead *r, const SitModule *m, int i, const SitRRoot *o, unsigned char *dst)
{
    const SitRoot *w = &m->roots[i];
    uint32_t c, j;
    for (c = 0; c < w->count; ++c) {
        unsigned char *to = dst + (size_t)c * w->size;
        const unsigned char *from;
        j = c;
        if (w->key && o->key) {
            const char *k = w->key((int)c);
            if (c >= o->count || strcmp(o->key[c], k)) for (j = 0; j < o->count && strcmp(o->key[j], k); ++j) ;
        }
        if (j >= o->count) { r->missing++; continue; }     /* a switch the file does not know stays as it is */
        from = o->data + (size_t)j * o->size;
        if (w->kind == 's') sit_copy(r, m, to, w->type, from, o->type, 0);
        else if (w->kind == o->kind && w->size == o->size) memcpy(to, from, w->size);
        else if (!sit_set(to, w->kind, w->size, sit_get(from, o->kind, o->size))) r->fits = 0;
    }
    /* a list that is shorter now: what does not fit any more must be empty (a list with names only loses the old names) */
    if (!(w->key && o->key) && o->count > w->count &&
        !sit_zero(o->data + (size_t)w->count * o->size, (size_t)(o->count - w->count) * o->size)) r->fits = 0;
}
static inline int sit_module_root(const SitModule *m, const char *name)
{
    int i;
    for (i = 0; i < m->n_roots; ++i) if (!strcmp(m->roots[i].name, name)) return i;
    return -1;
}
/* Everything is tried on a copy first; the live variables are only read. */
static inline void sit_read_try(SitRead *r, const SitModule *m, SitReport *rep)
{
    uint32_t j;
    memset(rep, 0, sizeof *rep);
    for (j = 0; j < r->nr; ++j) {
        SitRRoot *o = &r->r[j];
        int i = sit_module_root(m, o->name);
        const void *a = i < 0 || (m->roots[i].kind == 's') != (o->kind == 's') ? NULL : m->address(i);
        unsigned char *tmp = a ? (unsigned char *)malloc(sit_root_bytes(&m->roots[i])) : NULL;
        if (!tmp) { rep->unknown_blocks++; continue; }
        memcpy(tmp, a, sit_root_bytes(&m->roots[i]));
        r->fits = 1; r->missing = 0;
        sit_root_copy(r, m, i, o, tmp);
        o->fits = r->fits;
        free(tmp);
        rep->missing_fields += r->missing;
        rep->blocks += o->fits;
        if (!o->fits && !rep->rejected_blocks++) memcpy(rep->first_rejected, o->name, sizeof o->name);
    }
}
static inline void sit_read_leave(SitRead *r, const char *name)   /* after the try: this variable stays as it is now */
{
    uint32_t j;
    for (j = 0; j < r->nr; ++j) if (!strcmp(r->r[j].name, name)) r->r[j].fits = 0;
}
static inline void sit_read_apply(SitRead *r, const SitModule *m)
{
    uint32_t j;
    for (j = 0; j < r->nr; ++j) if (r->r[j].fits) {
        int i = sit_module_root(m, r->r[j].name);
        void *a = i < 0 ? NULL : m->address(i);
        if (a) sit_root_copy(r, m, i, &r->r[j], (unsigned char *)a);
    }
}
#endif
