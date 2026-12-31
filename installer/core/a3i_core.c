/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380X installer engine: GitHub listing, release packs, LFS pointers, checking, download, verification, update.
 */
#include "a3i.h"
#include "a3i_platform.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define LFS_PREFIXES_COUNT 4
static const char *const lfs_prefixes[LFS_PREFIXES_COUNT] = {"objects/", "textures/", "liveries/", "plugins/"};
static const char *const prefs_end = "_prefs.txt";               /* X-Plane rewrites them, one for each aircraft file: never replaced */
/* settings the user may edit: an edited one is never replaced by Update or Repair */
static const char *const user_files[] = {"fcu-calibration.ini", "plugins/A380XDoors/door_timing.ini",
                                         "X-Camera_A380X-XP12.csv", "X-Camera_A380X-XP12_NoCabin.csv"};

typedef struct {
    char *path;
    char sha[41];          /* git blob id */
    long long tree_size;   /* blob size (the pointer for LFS files) */
    long long size;        /* content size */
    char oid[65];          /* LFS sha256 */
    int exec, lfs, need;
    int trusted;           /* update: unchanged since the installed version and present: no check */
    int force;             /* reinstall: download whatever is on disk */
    int edited;            /* one of user_files, and not as it was installed */
    int small;             /* the file comes from A3I_REPO_DIR_2K */
    int pack;              /* LFS: number of the release pack that has the content, 0 = none */
    long long offset;      /* its first byte there */
    int done;              /* downloaded in this run */
} Entry;
typedef struct { Entry *items; int count, cap; int truncated; } EntryList;

/* installer/packs.txt */
typedef struct { char tag[64], name[64]; long long size; volatile int gone; } Pack;     /* gone: given up for this run */
typedef struct { char sha[41], oid[65]; long long size, offset; int pack; } PackFile;
typedef struct {
    Pack *packs;
    PackFile *files;
    int pack_count, file_count, file_cap;
    int read;              /* asked for */
    volatile int answered; /* some pack has delivered: their server can be reached from here */
} PackList;

/* One run of a3i_install, shared by its worker threads. */
typedef struct {
    A3iProgress *p;
    const char *target, *commit;
    const A3iOptions *options;
    EntryList *l;
    PackList packs;
    Entry **list;          /* what to download, neighbours in a pack side by side */
    int list_count;
    int next, kind;        /* kind 0: check, 1: download */
    volatile int failed;
    long long pack_bytes, lfs_bytes;   /* received */
    char err[700];
} Work;

/* ---------------------------------------------------------------------------------------------- */
static void progress_set(A3iProgress *p, int phase, const char *fmt, ...)
{
    va_list args;
    a3i_lock();
    if (phase >= 0) p->phase = phase;
    if (fmt) {
        va_start(args, fmt);
        vsnprintf(p->message, sizeof(p->message), fmt, args);
        va_end(args);
    }
    a3i_unlock();
}
static void progress_current(A3iProgress *p, const char *path)
{
    a3i_lock();
    snprintf(p->current, sizeof(p->current), "%s", path ? path : "");
    a3i_unlock();
}
/* One line of the activity log (the UI shows the lines it has not shown yet). */
static void logf_(A3iProgress *p, const char *fmt, ...)
{
    va_list args;
    if (!p) return;
    a3i_lock();
    va_start(args, fmt);
    vsnprintf(p->log[p->log_count % A3I_LOG_LINES], sizeof(p->log[0]), fmt, args);
    va_end(args);
    p->log_count++;
    a3i_unlock();
}
void a3i_progress_copy(A3iProgress *to, const A3iProgress *from)
{
    a3i_lock();
    memcpy(to, (const void *)from, sizeof(*to));
    a3i_unlock();
}
void a3i_format_bytes(long long bytes, char *out, size_t size)
{
    double b = (double)(bytes < 0 ? 0 : bytes);
    if (b >= 1e9) snprintf(out, size, "%.2f GB", b / 1e9);
    else if (b >= 1e6) snprintf(out, size, "%.1f MB", b / 1e6);
    else if (b >= 1e3) snprintf(out, size, "%.0f KB", b / 1e3);
    else snprintf(out, size, "%.0f bytes", b);
}

/* ---- paths ------------------------------------------------------------------------------------ */
static void join(char *out, size_t size, const char *a, const char *b)
{
    size_t n = strlen(a);
    snprintf(out, size, "%s%s%s", a, n && (a[n - 1] == '/' || a[n - 1] == '\\') ? "" : "/", b);
}
static void parent_dir(const char *path, char *out, size_t size)
{
    char *slash;
    if (out != path) snprintf(out, size, "%s", path);
    slash = strrchr(out, '/');
    if (slash) *slash = 0;
}
/* Relative paths from GitHub stay inside the aircraft folder. */
static int safe_relative(const char *path)
{
    const char *p = path;
    if (!*path || *path == '/' || strchr(path, '\\') || strchr(path, ':')) return 0;
    while (*p) {
        const char *end = strchr(p, '/');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n == 0 || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) return 0;
        p += n;
        if (*p == '/') ++p;
    }
    return 1;
}
int a3i_is_xplane_dir(const char *dir)
{
    char a[A3I_PATH_MAX], r[A3I_PATH_MAX];
    if (!dir || !*dir) return 0;
    join(a, sizeof(a), dir, "Aircraft");
    join(r, sizeof(r), dir, "Resources");
    return a3i_is_dir(dir) && a3i_is_dir(a) && a3i_is_dir(r);
}
void a3i_target_path(const char *xplane_dir, char *out, size_t size)
{
    char aircraft[A3I_PATH_MAX];
    join(aircraft, sizeof(aircraft), xplane_dir, "Aircraft");
    join(out, size, aircraft, A3I_AIRCRAFT_DIR);
}

/* ---- asking GitHub ---------------------------------------------------------------------------- */
#define A3I_TRIES 7                    /* GitHub is busy, or the connection breaks: about a minute of pauses */
#define A3I_LONGEST_PAUSE 300          /* s: nobody watches a window longer than that; then the player is told */
void a3i_head_start(A3iHead *h, int status)
{
    memset(h, 0, sizeof(*h));
    h->status = status;
    h->length = h->first = h->last = h->total = -1;
}
/* HTTP/2 writes header names in small letters, HTTP/1.1 as it likes. */
static int header_is(const char *name, const char *small)
{
    for (; *name && tolower((unsigned char)*name) == *small; ++name, ++small) {}
    return !*name && !*small;
}
void a3i_head_field(A3iHead *h, const char *name, const char *value)
{
    long long first, last, total;
    char more;
    while (*value == ' ' || *value == '\t') ++value;
    if (header_is(name, "content-length")) h->length = isdigit((unsigned char)*value) ? strtoll(value, NULL, 10) : -1;
    else if (header_is(name, "content-range")) {
        if (sscanf(value, "bytes %lld-%lld/%lld%c", &first, &last, &total, &more) != 3) first = last = total = -1;
        h->first = first; h->last = last; h->total = total;
    } else if (header_is(name, "retry-after")) {           /* seconds; the other form, a date, needs a right clock: our own pause then */
        long long seconds = strtoll(value, NULL, 10);
        h->retry_after = seconds < 0 ? 0 : seconds > 86400 ? 86400 : (int)seconds;
    }
}
/* Answers that are different a little later. */
static int temporary(int status) { return status == 408 || status == 429 || status == 500 || (status >= 502 && status <= 504); }
/* The pause after the failed try number tries: 1, 2, 4, 8, 16, then 30 s, or as long as GitHub asks for. 0 = no next try: the run
 * is over, or the pause would be too long. */
static int wait_for_github(Work *w, int tries, int retry_after, const char *why)
{
    int seconds = tries < 6 ? 1 << (tries - 1) : 30, left;
    char text[256];
    if (retry_after > A3I_LONGEST_PAUSE) return 0;
    if (retry_after > seconds) seconds = retry_after;
    snprintf(text, sizeof(text), "GitHub: %.200s. Next try in %d s", why, seconds);
    progress_current(w->p, text);
    if (seconds >= 8) logf_(w->p, "%s", text);
    for (left = seconds * 10; left > 0 && !w->p->cancel && !w->failed; --left) a3i_sleep_ms(100);
    return !w->p->cancel && !w->failed;
}

/* Still 429 after all the pauses. */
static void busy_text(char *out, size_t size, int retry_after)
{
    snprintf(out, size, "GitHub asks for a pause of about %d minutes before it sends more to your network. The files you have so far are "
             "kept. Press Update again after that.", retry_after > 600 ? (retry_after + 59) / 60 : 10);
}

typedef struct { char *data; size_t size, cap, limit; int overflow, retry_after; A3iProgress *p; } Buffer;
static int buffer_sink(void *context, const void *data, size_t size)
{
    Buffer *b = context;
    if (b->p && b->p->cancel) return 0;
    if (b->size + size + 1 > b->limit) { b->overflow = 1; return 0; }
    if (b->size + size + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        char *grown;
        while (cap < b->size + size + 1) cap *= 2;
        grown = realloc(b->data, cap);
        if (!grown) return 0;
        b->data = grown; b->cap = cap;
    }
    memcpy(b->data + b->size, data, size);
    b->size += size;
    b->data[b->size] = 0;
    return 1;
}
/* A text in memory, asked for up to tries times. w NULL: a window waits for it (a3i_check), so one try has to do. -1 = no answer
 * (err); *status is set and b->data is a string when it returns 0. */
static int fetch_text(Work *w, const char *url, const char *accept, size_t limit, int tries, Buffer *b, int *status, char *err, size_t err_size)
{
    A3iProgress *p = w ? w->p : NULL;
    A3iRequest q = {url, accept, 0, 0, NULL, buffer_sink, b, p ? &p->cancel : NULL};
    A3iHead head;
    int n = 0, r;
    for (;;) {
        memset(b, 0, sizeof(*b));
        b->limit = limit; b->p = p;
        err[0] = 0;
        r = a3i_http_get(&q, &head, err, err_size);
        *status = head.status;
        b->retry_after = head.retry_after;
        if (r == 0 && temporary(*status)) snprintf(err, err_size, "HTTP %d", *status);
        else if (r == 0 || b->overflow || (p && p->cancel)) break;
        if (!w || ++n >= tries || (*status == 429 && !strncmp(url, "https://api.", 12)) ||       /* the hourly limit: its own message */
            !wait_for_github(w, n, r == 0 ? head.retry_after : 0, err)) break;
        free(b->data);
    }
    if (r == 0 && !b->data) buffer_sink(b, "", 0);
    if (r == 0) return 0;
    if (p && p->cancel) snprintf(err, err_size, "cancelled");
    else if (b->overflow) snprintf(err, err_size, "response too large");
    free(b->data);
    b->data = NULL;
    return -1;
}

/* ---- URLs ------------------------------------------------------------------------------------- */
static void url_path(char *out, size_t size, const char *path)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (; *path && o + 4 < size; ++path) {
        unsigned char c = (unsigned char)*path;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/') out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}
static void file_url(char *out, size_t size, const char *commit, const Entry *e, int media)
{
    char encoded[A3I_PATH_MAX * 3];
    url_path(encoded, sizeof(encoded), e->path);
    if (media)
        snprintf(out, size, "https://media.githubusercontent.com/media/%s/%s/%s/%s/%s", A3I_OWNER, A3I_REPO, commit,
                 e->small ? A3I_REPO_DIR_2K : A3I_REPO_DIR, encoded);
    else
        snprintf(out, size, "https://raw.githubusercontent.com/%s/%s/%s/%s/%s", A3I_OWNER, A3I_REPO, commit,
                 e->small ? A3I_REPO_DIR_2K : A3I_REPO_DIR, encoded);
}

/* ---- minimal JSON (GitHub git tree) ----------------------------------------------------------- */
typedef struct { const char *s; } Json;
static void jws(Json *j) { while (*j->s == ' ' || *j->s == '\n' || *j->s == '\r' || *j->s == '\t') ++j->s; }
static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static size_t put_utf8(char *o, unsigned cp)
{
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | cp >> 6); o[1] = (char)(0x80 | (cp & 63)); return 2; }
    if (cp < 0x10000) { o[0] = (char)(0xE0 | cp >> 12); o[1] = (char)(0x80 | ((cp >> 6) & 63)); o[2] = (char)(0x80 | (cp & 63)); return 3; }
    o[0] = (char)(0xF0 | cp >> 18); o[1] = (char)(0x80 | ((cp >> 12) & 63)); o[2] = (char)(0x80 | ((cp >> 6) & 63));
    o[3] = (char)(0x80 | (cp & 63)); return 4;
}
static unsigned read_u4(const char *s)
{
    unsigned v = 0; int i;
    for (i = 0; i < 4; ++i) { int h = hexval(s[i]); if (h < 0) return 0xFFFFFFFFu; v = v * 16 + (unsigned)h; }
    return v;
}
/* Decodes a JSON string into out (NUL terminated, truncated to size); 0 on syntax error. */
static int jstring(Json *j, char *out, size_t size)
{
    size_t o = 0;
    jws(j);
    if (*j->s != '"') return 0;
    ++j->s;
    while (*j->s && *j->s != '"') {
        char tmp[4];
        size_t n = 1;
        if (*j->s == '\\') {
            ++j->s;
            switch (*j->s) {
            case '"': tmp[0] = '"'; break;
            case '\\': tmp[0] = '\\'; break;
            case '/': tmp[0] = '/'; break;
            case 'b': tmp[0] = '\b'; break;
            case 'f': tmp[0] = '\f'; break;
            case 'n': tmp[0] = '\n'; break;
            case 'r': tmp[0] = '\r'; break;
            case 't': tmp[0] = '\t'; break;
            case 'u': {
                unsigned cp = read_u4(j->s + 1);
                if (cp == 0xFFFFFFFFu) return 0;
                j->s += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && j->s[1] == '\\' && j->s[2] == 'u') {
                    unsigned lo = read_u4(j->s + 3);
                    if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); j->s += 6; }
                }
                n = put_utf8(tmp, cp);
                break;
            }
            default: return 0;
            }
            ++j->s;
        } else {
            tmp[0] = *j->s++;
        }
        if (out && o + n < size) { memcpy(out + o, tmp, n); o += n; }
    }
    if (*j->s != '"') return 0;
    ++j->s;
    if (out && size) out[o < size ? o : size - 1] = 0;
    return 1;
}
static int jskip(Json *j)
{
    jws(j);
    if (*j->s == '"') return jstring(j, NULL, 0);
    if (*j->s == '{' || *j->s == '[') {
        char close = *j->s == '{' ? '}' : ']';
        ++j->s; jws(j);
        if (*j->s == close) { ++j->s; return 1; }
        for (;;) {
            if (close == '}') { if (!jstring(j, NULL, 0)) return 0; jws(j); if (*j->s++ != ':') return 0; }
            if (!jskip(j)) return 0;
            jws(j);
            if (*j->s == ',') { ++j->s; continue; }
            if (*j->s == close) { ++j->s; return 1; }
            return 0;
        }
    }
    if (*j->s == '-' || isdigit((unsigned char)*j->s) || isalpha((unsigned char)*j->s)) {
        while (*j->s && strchr("+-.0123456789eEtruefalsn", *j->s)) ++j->s;
        return 1;
    }
    return 0;
}
static int jlong(Json *j, long long *out)
{
    char *end;
    jws(j);
    *out = strtoll(j->s, &end, 10);
    if (end == j->s) return jskip(j);
    j->s = end;
    while (*j->s && strchr("+-.0123456789eE", *j->s)) ++j->s;
    return 1;
}

static void entries_free(EntryList *l)
{
    int i;
    for (i = 0; i < l->count; ++i) free(l->items[i].path);
    free(l->items);
    memset(l, 0, sizeof(*l));
}
static int parse_tree_entry(Json *j, EntryList *l)
{
    char key[32], path[A3I_PATH_MAX] = "", type[16] = "", mode[16] = "", sha[64] = "";
    long long size = -1;
    jws(j);
    if (*j->s++ != '{') return 0;
    jws(j);
    if (*j->s == '}') { ++j->s; return 1; }
    for (;;) {
        if (!jstring(j, key, sizeof(key))) return 0;
        jws(j);
        if (*j->s++ != ':') return 0;
        if (!strcmp(key, "path")) { if (!jstring(j, path, sizeof(path))) return 0; }
        else if (!strcmp(key, "type")) { if (!jstring(j, type, sizeof(type))) return 0; }
        else if (!strcmp(key, "mode")) { if (!jstring(j, mode, sizeof(mode))) return 0; }
        else if (!strcmp(key, "sha")) { if (!jstring(j, sha, sizeof(sha))) return 0; }
        else if (!strcmp(key, "size")) { if (!jlong(j, &size)) return 0; }
        else if (!jskip(j)) return 0;
        jws(j);
        if (*j->s == ',') { ++j->s; continue; }
        if (*j->s == '}') { ++j->s; break; }
        return 0;
    }
    if (strcmp(type, "blob")) return 1;                       /* trees, submodules */
    if (!strcmp(mode, "120000")) return 1;                    /* no symbolic links */
    if (!safe_relative(path) || strlen(sha) != 40 || size < 0) return 0;
    if (l->count == l->cap) {
        int cap = l->cap ? l->cap * 2 : 1024;
        Entry *grown = realloc(l->items, (size_t)cap * sizeof(Entry));
        if (!grown) return 0;
        l->items = grown; l->cap = cap;
    }
    {
        Entry *e = &l->items[l->count];
        int k;
        memset(e, 0, sizeof(*e));
        e->path = malloc(strlen(path) + 1);
        if (!e->path) return 0;
        strcpy(e->path, path);
        memcpy(e->sha, sha, 41);
        e->tree_size = e->size = size;
        e->exec = !strcmp(mode, "100755");
        for (k = 0; k < LFS_PREFIXES_COUNT; ++k)
            if (!strncmp(path, lfs_prefixes[k], strlen(lfs_prefixes[k]))) e->lfs = 1;
        ++l->count;
    }
    return 1;
}
/* {"sha":...,"url":...,"tree":[{...},...],"truncated":false} */
static int parse_tree(const char *text, EntryList *l)
{
    Json j = {text};
    char key[32];
    int have_tree = 0;
    memset(l, 0, sizeof(*l));
    jws(&j);
    if (*j.s++ != '{') return 0;
    for (;;) {
        if (!jstring(&j, key, sizeof(key))) return 0;
        jws(&j);
        if (*j.s++ != ':') return 0;
        if (!strcmp(key, "tree")) {
            jws(&j);
            if (*j.s++ != '[') return 0;
            jws(&j);
            if (*j.s == ']') ++j.s;
            else for (;;) {
                if (!parse_tree_entry(&j, l)) return 0;
                jws(&j);
                if (*j.s == ',') { ++j.s; continue; }
                if (*j.s == ']') { ++j.s; break; }
                return 0;
            }
            have_tree = 1;
        } else if (!strcmp(key, "truncated")) {
            jws(&j);
            l->truncated = !strncmp(j.s, "true", 4);
            if (!jskip(&j)) return 0;
        } else if (!jskip(&j)) return 0;
        jws(&j);
        if (*j.s == ',') { ++j.s; continue; }
        if (*j.s == '}') break;
        return 0;
    }
    return have_tree;
}

/* ---- LFS pointer ------------------------------------------------------------------------------ */
static int parse_pointer(const char *text, char oid[65], long long *size)
{
    const char *o, *s;
    if (strncmp(text, "version https://git-lfs.github.com/spec/v1", 42)) return 0;
    o = strstr(text, "\noid sha256:");
    s = strstr(text, "\nsize ");
    if (!o || !s) return 0;
    o += 12;
    {
        int i;
        for (i = 0; i < 64; ++i) if (hexval(o[i]) < 0) return 0;
        memcpy(oid, o, 64); oid[64] = 0;
        for (i = 0; i < 64; ++i) oid[i] = (char)tolower((unsigned char)oid[i]);
    }
    *size = strtoll(s + 6, NULL, 10);
    return *size >= 0;
}
static void blob_start(A3iSha1 *s, long long size)         /* git hashes a file behind this header */
{
    char header[48];
    int n = snprintf(header, sizeof(header), "blob %lld", size);
    a3i_sha1_init(s);
    a3i_sha1_update(s, header, (size_t)n + 1);
}
/* The git blob id of the pointer to this content: what the tree list shows for a large file. */
static void pointer_id(const char *oid, long long size, char id[41])
{
    char text[200];
    int n = snprintf(text, sizeof(text), "version https://git-lfs.github.com/spec/v1\noid sha256:%s\nsize %lld\n", oid, size);
    A3iSha1 s;
    blob_start(&s, n);
    a3i_sha1_update(&s, text, (size_t)n);
    a3i_sha1_hex(&s, id);
}

/* ---- the packs of the releases ---------------------------------------------------------------- */
static void packs_free(PackList *x) { free(x->packs); free(x->files); memset(x, 0, sizeof(*x)); }
static int plain_name(const char *s)                       /* it becomes a part of an address */
{
    const char *c;
    for (c = s; isalnum((unsigned char)*c) || (*c && strchr("-_.", *c)); ++c) {}
    return !*c && *s != '.' && *s;
}
static int parse_pack(const char *line, const char *tag, PackList *x)
{
    Pack *grown = realloc(x->packs, (size_t)(x->pack_count + 1) * sizeof(Pack)), *k;
    char more;
    if (!grown) return 0;
    x->packs = grown;
    k = &grown[x->pack_count++];
    memset(k, 0, sizeof(*k));
    snprintf(k->tag, sizeof(k->tag), "%s", tag);
    return plain_name(tag) && sscanf(line, "%63s %lld %*64s%c", k->name, &k->size, &more) == 2 && plain_name(k->name) && k->size > 0;
}
static int parse_pack_file(const char *line, PackList *x)
{
    PackFile *f;
    char id[41], more;
    if (x->file_count == x->file_cap) {
        int cap = x->file_cap ? x->file_cap * 2 : 1024;
        PackFile *grown = realloc(x->files, (size_t)cap * sizeof(PackFile));
        if (!grown) return 0;
        x->files = grown; x->file_cap = cap;
    }
    f = &x->files[x->file_count++];
    if (sscanf(line, "%40s %64s %lld %d %lld%c", f->sha, f->oid, &f->size, &f->pack, &f->offset, &more) != 5 || f->size <= 0 ||
        f->pack < 1 || f->pack > x->pack_count || f->offset < 0 || f->offset > x->packs[f->pack - 1].size - f->size) return 0;
    pointer_id(f->oid, f->size, id);
    return !strcmp(f->sha, id);                            /* so no line can bring a wrong file */
}
/* "A380X packs 1"; for each release "release <tag>" and its packs, "pack <name> <size> <sha256>"; then for each file "<git blob id of
 * the LFS pointer> <sha256> <size> <number of its pack, counted from 1> <offset>". 0 = read, else the first wrong line. */
static int parse_packs(char *text, PackList *x)
{
    char *line = text, *next, tag[64] = "", more;
    int number = 1, ok = 1;
    for (; ok && line && (*line || number == 1); line = next, number += ok) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        line[strcspn(line, "\r")] = 0;
        if (number == 1) ok = !strcmp(line, "A380X packs 1");
        else if (!strncmp(line, "release ", 8)) ok = sscanf(line + 8, "%63s%c", tag, &more) == 1;
        else if (!strncmp(line, "pack ", 5)) ok = parse_pack(line + 5, tag, x);
        else ok = parse_pack_file(line, x);
    }
    return ok ? 0 : number;
}

/* ---- local files ------------------------------------------------------------------------------ */
/* sha256 (LFS) or git blob sha1 of a local file; 0 when it cannot be read. */
static int hash_file(const char *path, int lfs, char out[65], A3iProgress *p)
{
    unsigned char buffer[1 << 16];
    long long size = a3i_file_size(path);
    FILE *f;
    size_t n;
    A3iSha1 s1;
    A3iSha256 s2;
    if (size < 0 || !(f = a3i_fopen(path, "rb"))) return 0;
    if (lfs) a3i_sha256_init(&s2); else blob_start(&s1, size);
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) {
        if (p->cancel) { fclose(f); return 0; }
        if (lfs) a3i_sha256_update(&s2, buffer, n); else a3i_sha1_update(&s1, buffer, n);
    }
    fclose(f);
    if (lfs) a3i_sha256_hex(&s2, out); else a3i_sha1_hex(&s1, out);
    return 1;
}

static int copy_file(const char *from, const char *to)
{
    unsigned char buffer[1 << 14];
    char part[A3I_PATH_MAX + 16], dir[A3I_PATH_MAX];
    FILE *in, *out;
    size_t n;
    int ok = 1;
    parent_dir(to, dir, sizeof(dir));
    if (a3i_mkdirs(dir) != 0 || !(in = a3i_fopen(from, "rb"))) return 0;
    snprintf(part, sizeof(part), "%s.part", to);
    if (!(out = a3i_fopen(part, "wb"))) { fclose(in); return 0; }
    while (ok && (n = fread(buffer, 1, sizeof(buffer), in)) > 0) ok = fwrite(buffer, 1, n, out) == n;
    if (ferror(in)) ok = 0;
    fclose(in);
    if (fclose(out) != 0) ok = 0;
    if (!ok || a3i_replace(part, to) != 0) { a3i_remove(part); return 0; }
    a3i_finish_file(to, 0);
    return 1;
}

/* ---- marker (what this installer installed) --------------------------------------------------- */
static char *read_file(const char *path, size_t limit)
{
    FILE *f = a3i_fopen(path, "rb");
    long long size = a3i_file_size(path);
    char *text;
    if (!f) return NULL;
    if (size < 0 || (size_t)size > limit) { fclose(f); return NULL; }
    text = malloc((size_t)size + 1);
    if (text && fread(text, 1, (size_t)size, f) != (size_t)size) { free(text); text = NULL; }
    if (text) text[size] = 0;
    fclose(f);
    return text;
}
static int write_text(const char *path, const char *text, size_t size)
{
    char part[A3I_PATH_MAX + 16];
    FILE *f;
    int ok;
    snprintf(part, sizeof(part), "%s.part", path);
    if (!(f = a3i_fopen(part, "wb"))) return 0;
    ok = fwrite(text, 1, size, f) == size;
    ok = fclose(f) == 0 && ok;
    if (!ok || a3i_replace(part, path) != 0) { a3i_remove(part); return 0; }
    return 1;
}
A3iTargetState a3i_target_state(const char *xplane_dir, char *commit, size_t commit_size)
{
    char target[A3I_PATH_MAX], marker[A3I_PATH_MAX];
    char *text;
    if (commit && commit_size) commit[0] = 0;
    if (!a3i_is_xplane_dir(xplane_dir)) return A3I_TARGET_BAD_XP;
    a3i_target_path(xplane_dir, target, sizeof(target));
    if (a3i_is_link(target)) return A3I_TARGET_LINK;
    if (!a3i_is_dir(target)) return A3I_TARGET_NEW;
    join(marker, sizeof(marker), target, A3I_MARKER);
    text = read_file(marker, 8u << 20);
    if (!text) return A3I_TARGET_FOREIGN;
    if (commit && commit_size) {
        const char *c = strstr(text, "\ncommit ");
        if (c) { sscanf(c + 8, "%40s", commit); if (strlen(commit) >= commit_size) commit[commit_size - 1] = 0; }
    }
    free(text);
    return A3I_TARGET_OURS;
}
/* Path of a marker file line: "entry sha\toid\tsize\texec\tlfs\tpath" (v2) or "file path" (v1). */
static const char *marker_line_path(const char *line)
{
    int tabs = 0;
    if (!strncmp(line, "file ", 5)) return line + 5;
    if (strncmp(line, "entry ", 6)) return NULL;
    for (line += 6; *line && tabs < 5; ++line) if (*line == '\t') ++tabs;
    return tabs == 5 ? line : NULL;
}
static Entry *entries_add(EntryList *l, const char *path)
{
    Entry *e;
    if (l->count == l->cap) {
        int cap = l->cap ? l->cap * 2 : 1024;
        Entry *grown = realloc(l->items, (size_t)cap * sizeof(Entry));
        if (!grown) return NULL;
        l->items = grown; l->cap = cap;
    }
    e = &l->items[l->count];
    memset(e, 0, sizeof(*e));
    if (!(e->path = malloc(strlen(path) + 1))) return NULL;
    strcpy(e->path, path);
    e->size = e->tree_size = -1;
    ++l->count;
    return e;
}
static const Entry *entries_find(const EntryList *l, const char *path)
{
    int i;
    for (i = 0; i < l->count; ++i) if (!strcmp(l->items[i].path, path)) return &l->items[i];
    return NULL;
}

/* A3I_MARKER: header lines, "exclude-livery <name>", then one line per installed file. */
typedef struct {
    int found, complete, small;
    char commit[48], date[32];
    EntryList entries;                 /* v1 lines give the path only (sha "") */
    int excluded_count;
    char excluded[A3I_MAX_EXCLUDED][256];
} Marker;
static void marker_free(Marker *m) { entries_free(&m->entries); memset(m, 0, sizeof(*m)); }
static void marker_read(const char *target, Marker *m)
{
    char path[A3I_PATH_MAX];
    char *text, *line, *next;
    memset(m, 0, sizeof(*m));
    join(path, sizeof(path), target, A3I_MARKER);
    if (!(text = read_file(path, 8u << 20))) return;
    m->found = 1;
    for (line = text; line && *line; line = next) {
        const char *rel;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        if (!strncmp(line, "commit ", 7)) sscanf(line + 7, "%40s", m->commit);
        else if (!strncmp(line, "installed ", 10)) snprintf(m->date, sizeof(m->date), "%s", line + 10);
        else if (!strcmp(line, "complete 1")) m->complete = 1;
        else if (!strcmp(line, "textures 2k")) m->small = 1;
        else if (!strncmp(line, "exclude-livery ", 15)) {
            if (m->excluded_count < A3I_MAX_EXCLUDED && line[15] && !strchr(line + 15, '/'))
                snprintf(m->excluded[m->excluded_count++], 256, "%s", line + 15);
        } else if ((rel = marker_line_path(line)) && safe_relative(rel) && !entries_find(&m->entries, rel)) {
            Entry *e = entries_add(&m->entries, rel);
            char sha[48] = "", oid[72] = "";
            long long size = -1;
            int exec = 0, lfs = 0;
            if (!e) break;
            if (!strncmp(line, "entry ", 6) &&
                sscanf(line + 6, "%47[^\t]\t%71[^\t]\t%lld\t%d\t%d", sha, oid, &size, &exec, &lfs) == 5 && strlen(sha) == 40) {
                memcpy(e->sha, sha, 41);
                e->size = e->tree_size = size;
                e->exec = exec != 0;
                e->lfs = lfs != 0;
                if (e->lfs && strlen(oid) == 64) memcpy(e->oid, oid, 65);
            }
        }
    }
    free(text);
}
static int write_marker(const char *target, const char *commit, const EntryList *l, int complete, int small,
                        char excluded[][256], int excluded_count)
{
    char marker[A3I_PATH_MAX], date[32];
    time_t now = time(NULL);
    size_t cap = 4096 + (size_t)l->count * 400, used = 0;
    char *text = malloc(cap);
    int i, ok;
    if (!text) return 0;
    join(marker, sizeof(marker), target, A3I_MARKER);
    strftime(date, sizeof(date), "%Y-%m-%d %H:%M UTC", gmtime(&now));
#define PUT(...) do { int n_ = snprintf(text + used, cap - used, __VA_ARGS__); if (n_ > 0) used += (size_t)n_ < cap - used ? (size_t)n_ : cap - used - 1; } while (0)
    PUT("A380X for X-Plane 12 (FlightCore Simulations), installed by the A380X installer from https://github.com/%s/%s\n",
        A3I_OWNER, A3I_REPO);
    PUT("commit %s\nbranch %s\ninstalled %s\ncomplete %d\n", commit, A3I_BRANCH, date, complete);
    if (small) PUT("textures 2k\n");
    for (i = 0; i < excluded_count; ++i) PUT("exclude-livery %s\n", excluded[i]);
    for (i = 0; i < l->count; ++i) {
        const Entry *e = &l->items[i];
        PUT("entry %s\t%s\t%lld\t%d\t%d\t%s\n", e->sha, e->lfs ? e->oid : "-", e->size, e->exec, e->lfs, e->path);
    }
#undef PUT
    ok = write_text(marker, text, used);
    free(text);
    return ok;
}
/* Removes a file and then its folders up to (not including) target while they are empty. */
static int remove_with_folders(const char *target, const char *rel)
{
    char path[A3I_PATH_MAX], dir[A3I_PATH_MAX];
    size_t base = strlen(target);
    join(path, sizeof(path), target, rel);
    if (!a3i_is_file(path) || a3i_remove(path) != 0) return 0;
    parent_dir(path, dir, sizeof(dir));
    while (strlen(dir) > base + 1 && a3i_rmdir(dir) == 0) parent_dir(dir, dir, sizeof(dir));
    return 1;
}
/* Files the previous run installed that the new list no longer has (removed on GitHub, or a livery
 * the user unticked). */
static int remove_stale(const char *target, const EntryList *old, const EntryList *l, const char *only, A3iProgress *p)
{
    int i, removed = 0;
    for (i = 0; i < old->count && !p->cancel; ++i) {
        if (only && strncmp(old->items[i].path, only, strlen(only))) continue;     /* tests: outside the subset */
        if (entries_find(l, old->items[i].path)) continue;
        if (remove_with_folders(target, old->items[i].path)) {
            ++removed;
            logf_(p, "Removed %s", old->items[i].path);
        }
    }
    return removed;
}
/* liveries/<name>/... -> name (in out), 0 when the path is not in a livery. */
static int livery_of(const char *path, char *out, size_t size)
{
    const char *slash;
    if (strncmp(path, "liveries/", 9)) return 0;
    slash = strchr(path + 9, '/');
    if (!slash || (size_t)(slash - path - 9) >= size) return 0;
    memcpy(out, path + 9, (size_t)(slash - path - 9));
    out[slash - path - 9] = 0;
    return 1;
}

/* ---- the pack list, and refusals -------------------------------------------------------------- */
/* Reads installer/packs.txt of this version, once, when the first large file is wanted. Without it Git LFS delivers all of them. */
static void read_packs(Work *w)
{
    PackList *x = &w->packs;
    char url[512], err[256];
    Buffer b;
    int status = 0, wrong = 0, i, k;
    if (x->read) return;
    x->read = 1;
    snprintf(url, sizeof(url), "https://raw.githubusercontent.com/%s/%s/%s/%s", A3I_OWNER, A3I_REPO, w->commit, A3I_PACKS);
    if (fetch_text(w, url, NULL, 16u << 20, A3I_TRIES, &b, &status, err, sizeof(err)) == 0) {
        if (status == 200) wrong = parse_packs(b.data, x);
        else if (status != 404) snprintf(err, sizeof(err), "HTTP %d", status);
    }
    free(b.data);
    if (wrong) snprintf(err, sizeof(err), "line %d is wrong", wrong);
    if (err[0]) {                                          /* a damaged list is not worth guessing at */
        packs_free(x);
        x->read = 1;
        if (!w->p->cancel) logf_(w->p, "The list of release packs cannot be used (%s): large files come from Git LFS", err);
        return;
    }
    for (i = 0; i < w->l->count; ++i) {
        Entry *e = &w->l->items[i];
        for (k = 0; k < x->file_count && e->lfs && !e->pack; ++k) {
            const PackFile *f = &x->files[k];
            if (strcmp(e->sha, f->sha)) continue;
            memcpy(e->oid, f->oid, 65);
            e->size = f->size; e->pack = f->pack; e->offset = f->offset;
        }
    }
}
/* all: nothing here reaches the server of the releases, and it has all the packs. One log line, however many workers find out. */
static void give_up_pack(Work *w, Pack *pack, int all, const char *why)
{
    int was, i;
    a3i_lock();
    was = pack->gone;
    for (i = 0; i < w->packs.pack_count; ++i) if (all || &w->packs.packs[i] == pack) w->packs.packs[i].gone = 1;
    a3i_unlock();
    if (!was) logf_(w->p, "%s cannot be used (%.90s): %s from Git LFS", all ? "The release packs" : pack->name, why,
                    all ? "large files come" : "its files come");
}
/* Has the repository used up its Git LFS traffic of this month? 2 = GitHub says so, 1 = most likely. Its LFS server answers 403 with one
 * of these texts, and 509 is the code of the LFS protocol for it. What media.githubusercontent.com answers is not documented. */
static int used_up(int status, const char *said)
{
    static const char *const words[] = {"lfs budget", "data quota", "lfs bandwidth", "bandwidth limit", "bandwidth quota"};
    char small[600];
    size_t i;
    if (status == 0 || status == 206) return 0;
    for (i = 0; said[i] && i + 1 < sizeof(small); ++i) small[i] = (char)tolower((unsigned char)said[i]);
    small[i] = 0;
    if (status == 200) return !strncmp(small, "version https://git-lfs", 23);     /* the pointer instead of the file */
    for (i = 0; i < sizeof(words) / sizeof(words[0]); ++i) if (strstr(small, words[i])) return 2;
    return status == 402 || status == 509 ? 2 : status == 403 && !strstr(small, "rate limit");
}

/* ---- download --------------------------------------------------------------------------------- */
#ifndef A3I_RUN                        /* the tests have small files */
#define A3I_RUN (32LL << 20)           /* neighbours in a pack come with one request, up to this size */
#endif
/* A source, read from its first to its last byte over as many connections as that takes: one file of raw.githubusercontent.com or
 * of Git LFS, or files that lie side by side in a pack. Every file is checked and put in its place as soon as it is complete. */
typedef struct {
    Work *w;
    Entry **run;                       /* the files, one behind the other */
    int count, at;                     /* at: the one that is being received */
    Pack *pack;                        /* NULL: the source is run[0] itself */
    long long pos, end, total;         /* next byte, end of what is wanted, size of the source */
    long long received;                /* of run[at] */
    FILE *f;
    A3iSha1 s1;
    A3iSha256 s2;
    A3iHead head;                      /* of the final answer; status 0: none came */
    char said[512];                    /* the first bytes of the body: a refusal says why */
    size_t said_size;
    int wrong, broken;                 /* the checksum is; writing on this computer is (err says why) */
    char path[A3I_PATH_MAX], part[A3I_PATH_MAX + 16];
    char *err;
    size_t err_size;
} Stream;

static int stream_broken(Stream *s, const char *fmt, const char *what)
{
    s->broken = 1;
    snprintf(s->err, s->err_size, fmt, what);
    return 0;
}
static int file_begin(Stream *s)
{
    const Entry *e = s->run[s->at];
    char dir[A3I_PATH_MAX];
    join(s->path, sizeof(s->path), s->w->target, e->path);
    snprintf(s->part, sizeof(s->part), "%s.a380x-part", s->path);
    parent_dir(s->path, dir, sizeof(dir));
    if (a3i_mkdirs(dir) != 0) return stream_broken(s, "cannot create the folder %s", dir);
    if (!(s->f = a3i_fopen(s->part, "wb"))) return stream_broken(s, "cannot write %s (is the folder writable?)", s->part);
    if (e->lfs) a3i_sha256_init(&s->s2); else blob_start(&s->s1, e->size);
    progress_current(s->w->p, e->path);
    return 1;
}
/* Forgets what came of run[at]: it starts again, or never comes. */
static void file_drop(Stream *s)
{
    if (s->f) { fclose(s->f); s->f = NULL; a3i_remove(s->part); }
    s->pos -= s->received;
    a3i_lock();
    s->w->p->bytes_done -= s->received;
    a3i_unlock();
    s->received = 0;
}
static void file_counted(Stream *s, Entry *e)
{
    e->done = 1;
    a3i_lock();
    s->w->p->files_done++;
    a3i_unlock();
    logf_(s->w->p, "Downloaded %s", e->path);
}
static int file_end(Stream *s)
{
    Entry *e = s->run[s->at];
    char hex[65];
    int ok = fclose(s->f) == 0;
    s->f = NULL;
    if (ok) {
        if (e->lfs) a3i_sha256_hex(&s->s2, hex); else a3i_sha1_hex(&s->s1, hex);
        s->wrong = strcmp(hex, e->lfs ? e->oid : e->sha) != 0;
    }
    if (!ok || s->wrong || a3i_replace(s->part, s->path) != 0) {
        a3i_remove(s->part);
        file_drop(s);
        return !ok ? stream_broken(s, "disk write failed for %s", e->path) :
               s->wrong ? 0 : stream_broken(s, "cannot replace %s (is it open in X-Plane?)", e->path);
    }
    a3i_finish_file(s->path, e->exec);
    s->received = 0;
    file_counted(s, e);
    for (++s->at; s->at < s->count && !strcmp(s->run[s->at]->oid, e->oid); ++s->at) {       /* a pack has equal files only once */
        Entry *twin = s->run[s->at];
        char to[A3I_PATH_MAX];
        join(to, sizeof(to), s->w->target, twin->path);
        if (!copy_file(s->path, to)) return stream_broken(s, "cannot write %s", twin->path);
        a3i_finish_file(to, twin->exec);
        a3i_lock();
        s->w->p->bytes_done += twin->size;
        a3i_unlock();
        file_counted(s, twin);
    }
    return 1;
}
/* Is this answer what was asked for? A server that does not know Range sends 200 and the whole pack: gigabytes nobody wants. */
static int stream_head(void *context, const A3iHead *h)
{
    Stream *s = context;
    s->head = *h;
    if (h->status == 206)
        return h->first == s->pos && h->last == s->end - 1 && h->total == s->total && (h->length < 0 || h->length == s->end - s->pos);
    if (s->pack) return 0;
    if (h->status == 200) file_drop(s);                    /* from the first byte, also when the rest was asked for */
    return 1;
}
static int stream_sink(void *context, const void *data, size_t size)
{
    Stream *s = context;
    const char *d = data;
    size_t n = size < sizeof(s->said) - 1 - s->said_size ? size : sizeof(s->said) - 1 - s->said_size;
    if (s->w->p->cancel) return 0;
    if (!s->pack) { memcpy(s->said + s->said_size, d, n); s->said_size += n; s->said[s->said_size] = 0; }
    if (s->head.status != 200 && s->head.status != 206) return s->said_size + 1 < sizeof(s->said);
    while (size && s->at < s->count && !(s->w->failed && !s->f)) {               /* the run is over: only the file that has begun */
        const Entry *e = s->run[s->at];
        if (!s->f && !file_begin(s)) return 0;
        n = (long long)size < e->size - s->received ? size : (size_t)(e->size - s->received);
        if (fwrite(d, 1, n, s->f) != n) return stream_broken(s, "disk write failed for %s", e->path);
        if (e->lfs) a3i_sha256_update(&s->s2, d, n); else a3i_sha1_update(&s->s1, d, n);
        d += n; size -= n;
        s->received += (long long)n; s->pos += (long long)n;
        a3i_lock();
        s->w->p->bytes_done += (long long)n;
        if (s->pack) { s->w->pack_bytes += (long long)n; s->w->packs.answered = 1; }
        else if (e->lfs) s->w->lfs_bytes += (long long)n;
        a3i_unlock();
        if (s->received == e->size && !file_end(s)) return 0;
    }
    return !size;                                          /* more than announced */
}
/* 0 = the files are in their places, or their pack is given up and they are still wanted; -1 = failed; -2 = cancelled; -3 = failed,
 * and err is the whole message. */
static int download(Work *w, Entry **run, int count, char *err, size_t err_size)
{
    static const char *const kept = "The files you have so far are kept.";
    char url[A3I_PATH_MAX * 4], why[256];
    long long best;                                        /* the furthest that counted as progress */
    Stream s;
    int tries = 0, bad = 0, r = 0;
    memset(&s, 0, sizeof(s));
    s.w = w; s.run = run; s.count = count; s.err = err; s.err_size = err_size;
    if (run[0]->pack) {
        s.pack = &w->packs.packs[run[0]->pack - 1];
        s.pos = run[0]->offset;
        s.end = run[count - 1]->offset + run[count - 1]->size;
        s.total = s.pack->size;
        snprintf(url, sizeof(url), "https://github.com/%s/%s/releases/download/%s/%s", A3I_OWNER, A3I_REPO, s.pack->tag, s.pack->name);
    } else {
        s.end = s.total = run[0]->size;
        file_url(url, sizeof(url), w->commit, run[0], run[0]->lfs);
        if (!s.end && file_begin(&s)) file_end(&s);        /* an empty file has no body to wait for */
        if (s.broken) r = -1;
    }
    best = s.pos;
    while (!r && s.at < count && !w->failed && !(s.pack && s.pack->gone)) {
        A3iRequest q = {url, NULL, s.pos, s.pack || s.pos ? s.end : 0, stream_head, stream_sink, &s, &w->p->cancel};
        A3iHead head;
        const int at = s.at;
        int got, status, part, line = 0, n, limit;
        a3i_head_start(&s.head, 0);
        s.said_size = 0; s.said[0] = 0; s.wrong = 0;
        snprintf(why, sizeof(why), "the connection broke");
        progress_current(w->p, run[at]->path);
        got = a3i_http_get(&q, &head, why, sizeof(why));
        if (w->p->cancel) r = -2;
        else if (s.broken) r = -1;
        if (r || s.at == count) break;
        if (s.at > at || s.pos >= best + (1 << 20)) { tries = 0; best = s.pos; }        /* it goes on: patience starts anew */
        if (s.at > at) bad = 0;
        status = s.head.status;
        part = status == 200 || status == 206;
        if (!s.pack && run[at]->lfs && (n = used_up(status, s.said)) != 0) {
            snprintf(err, err_size, n == 2 ? "GitHub's monthly download limit for the A380X is used up. %s Get the complete zip from the "
                     "forum post, or press Update again later: the limit starts anew every month." :
                     "GitHub refuses the large files, most likely because its monthly download limit for the A380X is used up. %s Get the "
                     "complete zip from the forum post, or press Update again later.", kept);
            r = -3;
            break;
        }
        if (s.wrong || (got == 0 && status == 200 && s.head.length != run[at]->size)) {         /* another content than the list says */
            if (s.wrong) snprintf(why, sizeof(why), "checksum mismatch");
            else snprintf(why, sizeof(why), "%lld of %lld bytes", s.received, run[at]->size);
            file_drop(&s);
            n = ++bad; limit = s.pack ? 2 : 3;
        } else if (got == 1 || (status && !part)) {
            snprintf(why, sizeof(why), part ? "HTTP %d, not the part that was asked for" : "HTTP %d", status);
            if (!s.pack) file_drop(&s);
            n = ++tries; limit = part && s.pack ? 1 : temporary(status) ? s.pack ? 5 : A3I_TRIES : s.pack ? 2 : 3;
        } else {
            line = 1;
            n = ++tries; limit = s.pack && !w->packs.answered ? 5 : A3I_TRIES;
        }
        if (n < limit && wait_for_github(w, n, s.head.retry_after, why)) continue;
        if (w->p->cancel) r = -2;
        else if (w->failed) break;
        else if (s.pack && !(line && w->packs.answered)) give_up_pack(w, s.pack, line, why);    /* a bad line here is no reason to use up Git LFS */
        else if (status == 429) { busy_text(err, err_size, s.head.retry_after); r = -3; }
        else {
            snprintf(err, err_size, "%s: %s", run[at]->path, why);
            r = -1;
        }
    }
    file_drop(&s);
    return r;
}

/* ---- parallel checking / downloading ---------------------------------------------------------- */
#define A3I_WORKERS 4
/* The LFS pointer (oid, size) and whether the installed copy is missing or different. */
static int check_entry(Work *w, Entry *e, char *err, size_t err_size)
{
    char url[A3I_PATH_MAX * 4], local[A3I_PATH_MAX], hex[65], why[512];
    Buffer b;
    int status = 0;
    if (e->trusted) { e->need = 0; return 0; }
    if (e->lfs && !e->oid[0]) {
        int ok = 0;
        file_url(url, sizeof(url), w->commit, e, 0);
        if (fetch_text(w, url, NULL, 4096, A3I_TRIES, &b, &status, why, sizeof(why)) != 0) ok = b.overflow;
        else if (status == 200) ok = !parse_pointer(b.data, e->oid, &e->size) ? 1 : 2;
        else snprintf(why, sizeof(why), "HTTP %d", status);
        free(b.data);
        if (w->p->cancel) return -1;
        if (!ok && status == 429) { busy_text(err, err_size, b.retry_after); return -1; }
        if (!ok) { snprintf(err, err_size, "Cannot read the GitHub entry for %s (%s).", e->path, why); return -1; }
        if (ok == 1) { e->lfs = 0; e->size = e->tree_size; }                    /* no pointer: an ordinary file */
    }
    join(local, sizeof(local), w->target, e->path);
    if (!strchr(e->path, '/') && strstr(e->path, prefs_end) && a3i_is_file(local)) e->need = 0;     /* keep the user's prefs */
    else if (e->force) e->need = 1;
    else if (a3i_file_size(local) == e->size && hash_file(local, e->lfs, hex, w->p) &&
             !strcmp(hex, e->lfs ? e->oid : e->sha)) {
        e->need = 0;
        a3i_finish_file(local, e->exec);                   /* unpacked by hand: macOS blocks its plugins until then */
    } else if (e->edited) {
        e->need = 0;
        logf_(w->p, "Kept your %s (delete it and press Update to get the original)", e->path);
    } else e->need = 1;
    if (w->options && w->options->max_bytes > 0 && e->size > w->options->max_bytes) e->need = 0;   /* tests */
    return w->p->cancel ? -1 : 0;
}
/* Has the user changed this setting? The hash of the last run tells an edited file from an old one. Without a record nobody
 * knows: an old setting does less harm than a lost one. An empty file is a damaged one. */
static int user_edited(const char *path, const char *local, const Entry *was, A3iProgress *p)
{
    char hex[65];
    size_t i;
    for (i = 0; i < sizeof(user_files) / sizeof(user_files[0]) && strcmp(path, user_files[i]); ++i) {}
    if (i == sizeof(user_files) / sizeof(user_files[0]) || a3i_file_size(local) <= 0) return 0;
    if (!was || was->size < 0 || (was->lfs && !was->oid[0])) return 1;
    return a3i_file_size(local) != was->size || !hash_file(local, was->lfs, hex, p) || strcmp(hex, was->lfs ? was->oid : was->sha) != 0;
}
/* How many files of the list come with one request. */
static int run_length(Entry *const *e, int left)
{
    long long size = e[0]->size;
    int n;
    for (n = 1; n < left && e[0]->pack && e[n]->pack == e[0]->pack; ++n) {
        if (!strcmp(e[n]->oid, e[n - 1]->oid)) continue;                        /* equal files: received once */
        size += e[n]->size;
        if (e[n]->offset != e[n - 1]->offset + e[n - 1]->size || size > A3I_RUN) break;
    }
    return n;
}
static void work_thread(void *arg)
{
    Work *w = arg;
    A3iProgress *p = w->p;
    const int count = w->kind == 0 ? w->l->count : w->list_count;
    char err[700];
    for (;;) {
        int i, n = 1, r;
        a3i_lock();
        i = w->failed || p->cancel ? count : w->next;
        if (i < count && w->kind == 1) n = run_length(w->list + i, count - i);
        w->next = i + n;
        a3i_unlock();
        if (i >= count) break;
        err[0] = 0;
        if (w->kind == 0) { progress_current(p, w->l->items[i].path); r = check_entry(w, &w->l->items[i], err, sizeof(err)); }
        else r = download(w, w->list + i, n, err, sizeof(err));
        a3i_lock();
        if (r == 0 && w->kind == 0) {
            const Entry *e = &w->l->items[i];
            p->files_checked++;
            if (e->need) { p->files_needed++; p->bytes_total += e->size; }
            else p->files_skipped++;
        } else if (r != 0 && !w->failed) {
            w->failed = 1;
            snprintf(w->err, sizeof(w->err), r == -1 && w->kind == 1 ? "Download failed: %.500s. Run the installer again to retry." : "%s", err);
        }
        a3i_unlock();
        if (r != 0) break;
    }
}
static int run_workers(Work *w, int kind)
{
    A3iThread threads[A3I_WORKERS];
    int started = 0, i;
    w->kind = kind; w->next = 0; w->failed = 0;
    for (i = 0; i < A3I_WORKERS; ++i)
        if (a3i_thread_start(work_thread, w, &threads[started]) == 0) ++started;
    if (!started) work_thread(w);
    for (i = 0; i < started; ++i) a3i_thread_join(threads[i]);
    return w->failed || w->p->cancel ? -1 : 0;
}
static int by_source(const void *a, const void *b)
{
    const Entry *x = *(Entry *const *)a, *y = *(Entry *const *)b;
    if (x->pack != y->pack) return x->pack < y->pack ? -1 : 1;
    if (x->offset != y->offset) return x->offset < y->offset ? -1 : 1;
    return strcmp(x->path, y->path);
}
/* Everything that is needed. Git LFS comes last, with what the packs do not have: when its traffic is used up, the rest is in place. */
static int download_all(Work *w)
{
    int lfs, i, r = 0;
    if (!(w->list = malloc(((size_t)w->l->count + 1) * sizeof(Entry *)))) { snprintf(w->err, sizeof(w->err), "Out of memory."); return -1; }
    for (lfs = 0; lfs < 2 && r == 0; ++lfs) {
        w->list_count = 0;
        for (i = 0; i < w->l->count; ++i) {
            Entry *e = &w->l->items[i];
            if (lfs) { e->pack = 0; e->offset = 0; }
            if (e->need && !e->done && (lfs || !e->lfs || e->pack)) w->list[w->list_count++] = e;
        }
        qsort(w->list, (size_t)w->list_count, sizeof(Entry *), by_source);
        if (w->list_count) r = run_workers(w, 1);
    }
    free(w->list);
    if (w->packs.pack_count && (w->pack_bytes || w->lfs_bytes)) {
        char packs[32], rest[32];
        a3i_format_bytes(w->pack_bytes, packs, sizeof(packs));
        a3i_format_bytes(w->lfs_bytes, rest, sizeof(rest));
        logf_(w->p, "Large files: %s from the release packs, %s from Git LFS", packs, rest);
    }
    return r;
}

/* ---------------------------------------------------------------------------------------------- */
static int fail(A3iProgress *p, const char *fmt, const char *detail)
{
    if (p->cancel) { progress_set(p, A3I_CANCELLED, "Cancelled. Run the installer again to continue."); return A3I_CANCELLED; }
    progress_set(p, A3I_FAILED, fmt, detail ? detail : "");
    return A3I_FAILED;
}
static int is_hex40(const char *s)
{
    int i;
    for (i = 0; i < 40; ++i) if (hexval(s[i]) < 0) return 0;
    return 1;
}

/* strstr over binary data (the ref advertisement contains NUL bytes). */
static const char *find_bytes(const char *data, size_t size, const char *needle)
{
    size_t n = strlen(needle), i;
    for (i = 0; n && i + n <= size; ++i) if (data[i] == needle[0] && !memcmp(data + i, needle, n)) return data + i;
    return NULL;
}
/* refs/heads/<branch> from git's smart HTTP ref advertisement; the GitHub API as a fallback.
 * err is "rate" when the API refused because of its rate limit. */
static int current_commit(Work *w, char commit[41], char *err, size_t err_size)
{
    char url[512], want[64];
    Buffer b;
    int status = 0;
    const char *at;
    snprintf(url, sizeof(url), "https://github.com/%s/%s.git/info/refs?service=git-upload-pack", A3I_OWNER, A3I_REPO);
    snprintf(want, sizeof(want), " refs/heads/%s\n", A3I_BRANCH);
    if (fetch_text(w, url, NULL, 4u << 20, 3, &b, &status, err, err_size) == 0 && status == 200 &&      /* 3: who is offline should know soon */
        (at = find_bytes(b.data, b.size, want)) != NULL && at - b.data >= 40 && is_hex40(at - 40)) {
        memcpy(commit, at - 40, 40); commit[40] = 0;
        free(b.data);
        return 1;
    }
    free(b.data);
    if (w && w->p->cancel) return 0;
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/%s/commits/%s", A3I_OWNER, A3I_REPO, A3I_BRANCH);
    if (fetch_text(w, url, "application/vnd.github.sha", 4096, 3, &b, &status, err, err_size) != 0) return 0;
    if (status == 403 || status == 429) { free(b.data); snprintf(err, err_size, "rate"); return 0; }
    if (status != 200 || b.size < 40 || !is_hex40(b.data)) { free(b.data); snprintf(err, err_size, "HTTP %d", status); return 0; }
    memcpy(commit, b.data, 40); commit[40] = 0;
    free(b.data);
    return 1;
}
/* ---- the aircraft's own version ---------------------------------------------------------------- */
/* Every plugin of ours carries it behind this mark (native/a380x_version.h), so it is what flies, whoever put the folder there. None: an
 * aircraft from before the versions, or somebody's own build. Of two systems' files the newer one counts. */
#define VERSION_MARK "A380X version: "
/* The version at the beginning of text; 0 = something else is there. */
static int read_version(const char *text, char out[40])
{
    size_t n = strspn(text, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.+-");
    if (!isdigit((unsigned char)*text) || n >= 40) return 0;
    memcpy(out, text, n); out[n] = 0;
    return 1;
}
/* As strcmp: 0.2.0-alpha.20261224 < 0.2.0-beta.20261231 < 0.2.0 < 0.10.0 */
static int compare_versions(const char *a, const char *b)
{
    for (;;) {
        if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
            char *x, *y;
            const long long m = strtoll(a, &x, 10), n = strtoll(b, &y, 10);
            if (m != n) return m < n ? -1 : 1;
            a = x; b = y;
        } else if (*a == *b) {
            if (!*a) return 0;
            ++a; ++b;
        } else return *a == '-' ? -1 : *b == '-' ? 1 : *a < *b ? -1 : 1;
    }
}
static void version_here(const char *target, char out[40])
{
    static const char *const files[] = {"plugins/A380XAvionics/win_x64/A380XAvionics.xpl", "plugins/A380XAvionics/mac_x64/A380XAvionics.xpl"};
    char path[A3I_PATH_MAX], found[40];
    int i;
    out[0] = 0;
    for (i = 0; i < 2; ++i) {
        long long size;
        char *data;
        const char *at;
        join(path, sizeof(path), target, files[i]);
        size = a3i_file_size(path);
        if (!(data = read_file(path, 64u << 20))) continue;
        for (at = data; (at = find_bytes(at, (size_t)(data + size - at), VERSION_MARK)) != NULL; ) {
            at += strlen(VERSION_MARK);
            if (read_version(at, found) && (!out[0] || compare_versions(found, out) > 0)) snprintf(out, 40, "%s", found);
        }
        free(data);
    }
}
/* The file VERSION of the commit, from which its plugins got theirs. "" when there is none; 0 = no answer (err). */
static int version_on_github(Work *w, const char *commit, char out[40], char *err, size_t err_size)
{
    char url[256];
    Buffer b;
    int status = 0;
    out[0] = 0;
    snprintf(url, sizeof(url), "https://raw.githubusercontent.com/%s/%s/%s/VERSION", A3I_OWNER, A3I_REPO, commit);
    if (fetch_text(w, url, NULL, 4096, A3I_TRIES, &b, &status, err, err_size) != 0) return 0;
    if (status == 200) read_version(b.data, out);
    free(b.data);
    if (status != 200 && status != 404) snprintf(err, err_size, "HTTP %d", status);
    return status == 200 || status == 404;
}

/* "GitHub allows 60 file-list requests an hour from one network... try again after 14:05". */
static void rate_limit_text(char *out, size_t size)
{
    Buffer b;
    int status = 0;
    char err[128], when[32] = "";
    const char *reset;
    if (fetch_text(NULL, "https://api.github.com/rate_limit", "application/vnd.github+json", 65536, 1, &b, &status, err, sizeof(err)) == 0 &&
        status == 200) {
        /* the last "reset" is the one of "rate" (the core API limit) */
        const char *at = b.data;
        reset = NULL;
        while ((at = strstr(at, "\"reset\":")) != NULL) { reset = at; at += 8; }
        if (reset) {
            time_t t = (time_t)strtoll(reset + 8, NULL, 10);
            struct tm *local = localtime(&t);
            if (t > 0 && local) strftime(when, sizeof(when), "%H:%M", local);
        }
    }
    free(b.data);
    snprintf(out, size, "GitHub limits how often a network can ask for the A380X file list (60 times an hour), and that limit "
             "is used up for now. Try again %s%s.", when[0] ? "after " : "in an hour", when);
}

/* The file list of output/A380X-XP12 at commit: cached per commit on this computer, else one GitHub API
 * request. err is "rate" when GitHub's API rate limit refused it. */
static int load_tree(Work *w, const char *commit, int small, EntryList *l, char *err, size_t err_size)
{
    char cache[A3I_PATH_MAX], file[A3I_PATH_MAX], url[1024];
    char *text;
    Buffer b;
    int status = 0;
    a3i_cache_dir(cache, sizeof(cache));
    snprintf(file, sizeof(file), "%s/tree%s-%s.json", cache, small ? "2k" : "", commit);
    if ((text = read_file(file, 64u << 20)) != NULL) {
        int ok = parse_tree(text, l) && !l->truncated && l->count > 0;
        free(text);
        if (ok) return 1;
        entries_free(l);
    }
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/%s/git/trees/%s:%s?recursive=1", A3I_OWNER, A3I_REPO,
             commit, small ? A3I_REPO_DIR_2K : A3I_REPO_DIR);
    if (fetch_text(w, url, "application/vnd.github+json", 64u << 20, A3I_TRIES, &b, &status, err, err_size) != 0) return 0;
    if (status == 403 || status == 429) { free(b.data); snprintf(err, err_size, "rate"); return 0; }
    if (status != 200) { free(b.data); snprintf(err, err_size, "HTTP %d", status); return 0; }
    if (!parse_tree(b.data, l) || l->truncated || l->count == 0) {
        free(b.data); entries_free(l);
        snprintf(err, err_size, "the file list could not be read");
        return 0;
    }
    if (cache[0]) write_text(file, b.data, b.size);
    free(b.data);
    return 1;
}
static int name_listed(char names[][256], int count, const char *name)
{
    int i;
    for (i = 0; i < count; ++i) if (!strcmp(names[i], name)) return 1;
    return 0;
}

/* ---- sounds that are not on GitHub ------------------------------------------------------------ */
/* Does the bank have every event of the sound list? A later X-Plane may rename them. */
static int bank_has_events(const char *list_path, const char *guids_path, char *missing, size_t size)
{
    char *list = read_file(list_path, 8u << 20), *guids = read_file(guids_path, 8u << 20);
    const char *s;
    int ok = list && guids;
    snprintf(missing, size, "%s", ok ? "" : "its GUIDS.txt");
    for (s = ok ? strstr(list, "_NAME ") : NULL; s; s = strstr(s, "_NAME ")) {
        char name[256], key[260];
        s += 6;
        if (sscanf(s, "%255s", name) != 1) continue;
        snprintf(key, sizeof(key), ":%s", name);
        if (!strstr(guids, key)) { snprintf(missing, size, "%s", name); ok = 0; break; }
    }
    free(list);
    free(guids);
    return ok;
}
/* Has another copy of the A380X in this X-Plane the FBW sound pack? The script works for every folder with A380X-XP12 in its name. */
static int other_fbw_sounds(const char *xplane_dir)
{
    static char names[256][256];
    char aircraft[A3I_PATH_MAX], folder[A3I_PATH_MAX], path[A3I_PATH_MAX];
    int i, n;
    join(aircraft, sizeof(aircraft), xplane_dir, "Aircraft");
    for (i = 0, n = a3i_list_dirs(aircraft, names, 256); i < n; ++i) {
        if (!strstr(names[i], A3I_AIRCRAFT_DIR)) continue;
        join(folder, sizeof(folder), aircraft, names[i]);
        join(path, sizeof(path), folder, A3I_FBW_SOUNDS);
        if (a3i_is_file(path)) return 1;
    }
    return 0;
}
void a3i_add_local_sounds(const char *xplane_dir, int own_bank, A3iProgress *p)
{
    static const char *const bank_files[] = {"Master Bank.bank", "GUIDS.txt"};
    static const char *const lists[] = {A3I_SOUND_LIST, A3I_SOUND_LIST_NO_CABIN};       /* X-Plane looks for the aircraft file's name */
    char target[A3I_PATH_MAX], folder[A3I_PATH_MAX], bank_dir[A3I_PATH_MAX], from[A3I_PATH_MAX], to[A3I_PATH_MAX];
    char missing[256], *list, *line, *next;
    int i, ok = 1;
    a3i_target_path(xplane_dir, target, sizeof(target));

    /* 1. <X-Plane 12>/A380X sounds, shared between the developers: files.txt lists what to copy */
    join(folder, sizeof(folder), xplane_dir, A3I_SOUNDS_DIR);
    join(from, sizeof(from), folder, "files.txt");
    if ((list = read_file(from, 1u << 20)) != NULL) {
        int copied = 0, failed = 0;
        for (line = list; line && *line; line = next) {
            next = strchr(line, '\n');
            if (next) *next++ = 0;
            line[strcspn(line, "\r")] = 0;
            if (!safe_relative(line)) { ++failed; continue; }
            join(from, sizeof(from), folder, line);
            join(to, sizeof(to), target, line);
            if (copy_file(from, to)) ++copied; else ++failed;
        }
        free(list);
        logf_(p, "Added %d files from \"%s\"%s", copied, A3I_SOUNDS_DIR, failed ? " (some could not be copied)" : "");
    }

    /* 2. the helper script mutes the plugin's own beeps, so only together with the FBW sound pack: without the pack it has to go */
    join(from, sizeof(from), target, A3I_FBW_SOUNDS);
    join(folder, sizeof(folder), xplane_dir, "Resources/plugins/FlyWithLua/Scripts");
    join(to, sizeof(to), folder, A3I_SOUND_SCRIPT);
    if (a3i_is_file(from)) {
        join(from, sizeof(from), target, A3I_EXTRA_DIR "/" A3I_SOUND_SCRIPT);
        if (a3i_is_dir(folder) && a3i_is_file(from) && !copy_file(from, to)) logf_(p, "Cannot copy %s to FlyWithLua", A3I_SOUND_SCRIPT);
    } else if (a3i_is_file(to) && !other_fbw_sounds(xplane_dir) && a3i_remove(to) == 0)
        logf_(p, "Removed %s from FlyWithLua: the sounds it helps are gone", A3I_SOUND_SCRIPT);

    /* 3. Laminar's A330-300 bank from this computer's X-Plane; not once the A380X has a bank of its own */
    if (own_bank) return;
    join(from, sizeof(from), target, A3I_EXTRA_DIR "/" A3I_SOUND_LIST);
    if (!a3i_is_file(from)) return;
    join(folder, sizeof(folder), xplane_dir, "Aircraft/Laminar Research/Airbus A330-300/fmod");
    join(to, sizeof(to), folder, "GUIDS.txt");
    if (!a3i_is_file(to)) { logf_(p, "X-Plane's A330-300 was not found: its sounds were not added"); return; }
    if (!bank_has_events(from, to, missing, sizeof(missing))) {
        logf_(p, "The A330 sounds were not added: the bank lacks %s", missing);
        return;
    }
    join(bank_dir, sizeof(bank_dir), target, "fmod");
    for (i = 0; i < 2 && ok; ++i) {
        char bank[A3I_PATH_MAX];
        join(bank, sizeof(bank), folder, bank_files[i]);
        join(to, sizeof(to), bank_dir, bank_files[i]);
        ok = copy_file(bank, to);
    }
    for (i = 0; i < 2 && ok; ++i) {                                 /* last: they make X-Plane use the bank */
        join(to, sizeof(to), bank_dir, lists[i]);
        ok = copy_file(from, to);
    }
    logf_(p, ok ? "Added the A330 sounds from this X-Plane" : "Copying the A330 sounds failed");
}
/* Uninstall: what a3i_add_local_sounds copied. */
static void remove_local_sounds(const char *xplane_dir, const char *target)
{
    char path[A3I_PATH_MAX], *text, *line, *next;
    join(path, sizeof(path), xplane_dir, A3I_SOUNDS_DIR "/files.txt");
    if ((text = read_file(path, 1u << 20)) != NULL) {
        for (line = text; line && *line; line = next) {
            next = strchr(line, '\n');
            if (next) *next++ = 0;
            line[strcspn(line, "\r")] = 0;
            if (safe_relative(line)) remove_with_folders(target, line);
        }
        free(text);
    }
    join(path, sizeof(path), target, "fmod/" A3I_SOUND_LIST);
    if ((text = read_file(path, 8u << 20)) != NULL) {
        if (strstr(text, "EVENT_NAME /a330/")) {                /* ours, not a bank the user made */
            remove_with_folders(target, "fmod/Master Bank.bank");
            remove_with_folders(target, "fmod/GUIDS.txt");
            remove_with_folders(target, "fmod/" A3I_SOUND_LIST_NO_CABIN);
            remove_with_folders(target, "fmod/" A3I_SOUND_LIST);
        }
        free(text);
    }
    join(path, sizeof(path), xplane_dir, "Resources/plugins/FlyWithLua/Scripts/" A3I_SOUND_SCRIPT);
    if (a3i_is_file(path)) a3i_remove(path);
}

/* The 2K version of every file that has one. The marker then holds what is really installed, so Update and Repair need nothing else. */
static int use_small(EntryList *l, const EntryList *s)
{
    int i, n = 0;
    for (i = 0; i < l->count; ++i) {
        Entry *e = &l->items[i];
        const Entry *k = entries_find(s, e->path);
        if (!k || !k->lfs || !e->lfs) continue;
        memcpy(e->sha, k->sha, 41);
        e->tree_size = e->size = k->tree_size;
        e->oid[0] = 0;
        e->small = 1;
        ++n;
    }
    return n;
}
/* Every file of the marker, then the empty folders; the user's own files stay. */
static int uninstall(Work *w, const Marker *old, const char *xplane_dir)
{
    A3iProgress *p = w->p;
    char marker[A3I_PATH_MAX];
    int i, count = 0;
    if (!old->found || !old->entries.count) return fail(p, "Nothing to uninstall: %s was not installed by this installer.", w->target);
    logf_(p, "Uninstall: %d files in %s", old->entries.count, w->target);
    a3i_lock();
    p->phase = A3I_DOWNLOADING;
    p->files_total = p->files_needed = old->entries.count;
    a3i_unlock();
    for (i = 0; i < old->entries.count && !p->cancel; ++i) {
        progress_current(p, old->entries.items[i].path);
        if (remove_with_folders(w->target, old->entries.items[i].path)) ++count;
        a3i_lock(); p->files_done++; a3i_unlock();
    }
    if (p->cancel) return fail(p, "", NULL);
    remove_local_sounds(xplane_dir, w->target);
    join(marker, sizeof(marker), w->target, A3I_MARKER);
    a3i_remove(marker);
    progress_current(p, "");
    logf_(p, "Removed %d files", count);
    if (a3i_rmdir(w->target) == 0)
        progress_set(p, A3I_DONE, "The A380X is uninstalled (%d files removed).", count);
    else
        progress_set(p, A3I_DONE, "The A380X is uninstalled (%d files removed). Your own files in A380X-XP12 were kept.", count);
    return A3I_DONE;
}
/* Install, Update, Repair and Reinstall */
static int install(Work *w, const Marker *old, const char *xplane_dir, int mode)
{
    static const char *const mode_names[] = {"Update", "Repair", "Reinstall"};
    static char excluded[A3I_MAX_EXCLUDED][256];
    A3iProgress *p = w->p;
    const A3iOptions *options = w->options;
    const char *target = w->target;
    EntryList *l = w->l;
    char err[512] = "", commit[41], here[40], there[40];
    int newer = 0;
    int testing = options && (options->max_files > 0 || options->max_bytes > 0);       /* partial runs: no removal */
    int i, removed, excluded_count = 0, small;
    long long free_bytes;

    /* liveries the user does not want: chosen now, or kept from the last run */
    if (options && options->set_exclusions) {
        for (i = 0; i < options->excluded_count && i < A3I_MAX_EXCLUDED; ++i)
            snprintf(excluded[excluded_count++], 256, "%s", options->excluded[i]);
    } else {
        for (i = 0; i < old->excluded_count; ++i) snprintf(excluded[excluded_count++], 256, "%s", old->excluded[i]);
    }

    small = options && options->textures ? options->textures == A3I_TEXTURES_2K : old->small;

    /* 1. the current commit of main (git's own endpoint: not limited like the GitHub API) */
    if (!current_commit(w, commit, err, sizeof(err))) {
        if (p->cancel) return fail(p, "", NULL);
        if (!strcmp(err, "rate")) { rate_limit_text(err, sizeof(err)); return fail(p, "%s", err); }
        return fail(p, "Cannot reach GitHub: %s. Check the internet connection.", err);
    }
    w->commit = commit;
    a3i_lock();
    snprintf(p->commit, sizeof(p->commit), "%s", commit);
    a3i_unlock();
    logf_(p, "%s: GitHub version %.7s%s%.7s", mode_names[mode], commit,
          old->commit[0] ? ", installed " : "", old->commit[0] ? old->commit : "");

    /* an aircraft that is newer than GitHub's came from somewhere else, a zip for example: not to be lost without a question */
    version_here(target, here);
    if (here[0]) {
        if (!version_on_github(w, commit, there, err, sizeof(err))) return fail(p, "Cannot read the version of the A380X on GitHub: %s.", err);
        newer = there[0] && compare_versions(here, there) > 0;
        logf_(p, "Version in this X-Plane: %s, on GitHub: %s", here, there[0] ? there : "not known");
        if (newer && !(options && options->allow_older)) {
            progress_set(p, A3I_OLDER, "The A380X in this X-Plane (%s) is newer than the one on GitHub (%s). Nothing was changed.", here, there);
            return A3I_OLDER;
        }
    }

    /* 2. the file list at that commit */
    if (!load_tree(w, commit, 0, l, err, sizeof(err))) {
        if (p->cancel) return fail(p, "", NULL);
        if (!strcmp(err, "rate")) { rate_limit_text(err, sizeof(err)); return fail(p, "%s", err); }
        return fail(p, "Cannot read the A380X file list from GitHub: %s.", err);
    }
    {
        int kept = 0;
        for (i = 0; i < l->count; ++i) {
            char livery[256];
            int keep = !(livery_of(l->items[i].path, livery, sizeof(livery)) && name_listed(excluded, excluded_count, livery));
            if (options && options->only && strncmp(l->items[i].path, options->only, strlen(options->only))) keep = 0;
            if (keep) l->items[kept++] = l->items[i];
            else free(l->items[i].path);
        }
        l->count = kept;
    }
    if (small) {
        EntryList s;
        if (load_tree(w, commit, 1, &s, err, sizeof(err))) {
            logf_(p, "2K textures: %d files", use_small(l, &s));
            entries_free(&s);
        } else if (!strcmp(err, "HTTP 404")) {
            logf_(p, "This version has no 2K textures: full size is installed");
        } else {
            if (p->cancel) return fail(p, "", NULL);
            if (!strcmp(err, "rate")) { rate_limit_text(err, sizeof(err)); return fail(p, "%s", err); }
            return fail(p, "Cannot read the list of 2K textures from GitHub: %s.", err);
        }
    }
    if (options && options->max_files > 0 && l->count > options->max_files) {
        for (i = options->max_files; i < l->count; ++i) free(l->items[i].path);
        l->count = options->max_files;
    }
    /* what the installed version already has: its LFS ids (no pointer requests), and for an update the
     * files GitHub did not change are trusted when present with their recorded size (not when others have come over them) */
    for (i = 0; i < l->count; ++i) {
        Entry *e = &l->items[i];
        const Entry *was = entries_find(&old->entries, e->path);
        char local[A3I_PATH_MAX];
        join(local, sizeof(local), target, e->path);
        if (mode == A3I_MODE_REINSTALL) e->force = 1;
        else e->edited = user_edited(e->path, local, was, p);
        if (!was || strcmp(was->sha, e->sha) || was->size < 0) continue;
        if (e->lfs && was->lfs && was->oid[0]) { memcpy(e->oid, was->oid, 65); e->size = was->size; }
        if (mode == A3I_MODE_UPDATE && old->complete && !newer && !e->edited && a3i_file_size(local) == was->size) e->trusted = 1;
    }
    a3i_lock();
    p->phase = A3I_CHECKING;
    p->files_total = l->count;
    snprintf(p->message, sizeof(p->message), "Checking %d files...", l->count);
    a3i_unlock();

    /* 3. what the large files are (the pack list knows, else one pointer request for each), and which files are missing or different
     * on disk (A3I_WORKERS at a time) */
    for (i = 0; i < l->count && !w->packs.read; ++i) if (l->items[i].lfs && !l->items[i].oid[0]) read_packs(w);
    if (run_workers(w, 0) != 0) return fail(p, "%s", w->err);
    for (i = 0; i < l->count && !w->packs.read; ++i) if (l->items[i].lfs && l->items[i].need) read_packs(w);
    {
        char size[32];
        a3i_format_bytes(p->bytes_total, size, sizeof(size));
        logf_(p, "Checked %d files: %d to download (%s)", l->count, p->files_needed, size);
    }

    /* only now: an empty folder left by a failed first try would look like one made by hand */
    if (a3i_mkdirs(target) != 0) return fail(p, "Cannot create %s. Is the X-Plane folder writable?", target);
    free_bytes = a3i_free_space(target);
    if (free_bytes >= 0 && free_bytes < p->bytes_total + (100LL << 20)) {
        a3i_rmdir(target);
        char need[32], have[32], detail[96];
        a3i_format_bytes(p->bytes_total, need, sizeof(need));
        a3i_format_bytes(free_bytes, have, sizeof(have));
        snprintf(detail, sizeof(detail), "%s needed, %s free", need, have);
        return fail(p, "Not enough disk space: %s.", detail);
    }

    /* 4. download what is missing or changed. Before the first file the marker gets the new choice and "unfinished": a run that is
     * cut off, also by closing the installer, goes on with the same textures, and nobody calls a mixture up to date */
    if (!testing && (!old->found || small != old->small || newer))
        write_marker(target, old->found ? old->commit : commit, old->found ? &old->entries : l, 0, small, excluded, excluded_count);
    progress_set(p, A3I_DOWNLOADING, "Downloading...");
    if (download_all(w) != 0) return fail(p, "%s", w->err);

    /* 5. files of the previous version that are gone (or unticked liveries), then the marker */
    removed = testing ? 0 : remove_stale(target, &old->entries, l, options ? options->only : NULL, p);
    if (options && options->only) {          /* tests on a subset: the marker keeps the other installed files */
        for (i = 0; i < old->entries.count; ++i) {
            const Entry *was = &old->entries.items[i];
            Entry *e;
            if (!strncmp(was->path, options->only, strlen(options->only)) || entries_find(l, was->path)) continue;
            if ((e = entries_add(l, was->path)) != NULL) {
                char *path = e->path;
                *e = *was;
                e->path = path;
            }
        }
    }
    if (!write_marker(target, commit, l, !testing, small, excluded, excluded_count)) return fail(p, "Cannot write %s.", A3I_MARKER);

    /* 6. the sounds that may not be on GitHub, from this computer */
    if (!testing && !(options && options->only)) {
        int own_bank = 0;
        for (i = 0; i < l->count; ++i) if (!strncmp(l->items[i].path, "fmod/", 5)) own_bank = 1;
        progress_current(p, "Sounds");
        a3i_add_local_sounds(xplane_dir, own_bank, p);
        if ((i = a3i_add_views(target)) > 0) logf_(p, "Added %d cockpit view%s (number pad 0 to 9). Views of your own stay.", i, i == 1 ? "" : "s");
        else if (i < 0) logf_(p, "The cockpit views could not be added.");
    }
    {
        char done[32];
        a3i_format_bytes(p->bytes_total, done, sizeof(done));
        progress_current(p, "");
        if (p->files_needed == 0 && removed == 0)
            progress_set(p, A3I_DONE, "The A380X is installed and up to date (GitHub version %.7s).", commit);
        else if (p->files_needed == 0)
            progress_set(p, A3I_DONE, "Done: %d file%s removed. The A380X is up to date (GitHub version %.7s).",
                         removed, removed == 1 ? "" : "s", commit);
        else
            progress_set(p, A3I_DONE, "Done: %d file%s downloaded (%s), %d already up to date%s. Version %.7s.",
                         p->files_done, p->files_done == 1 ? "" : "s", done, p->files_skipped,
                         removed ? ", old files removed" : "", commit);
        logf_(p, "%s", p->message);
    }
    return A3I_DONE;
}
int a3i_install(const char *xplane_dir, A3iProgress *p, const A3iOptions *options)
{
    char target[A3I_PATH_MAX];
    EntryList l;
    Marker old;
    Work w;
    int result, mode = options ? options->mode : A3I_MODE_UPDATE;
    A3iTargetState state;

    if (mode < A3I_MODE_UPDATE || mode > A3I_MODE_UNINSTALL) mode = A3I_MODE_UPDATE;
    a3i_lock();
    p->phase = A3I_LISTING;
    p->files_total = p->files_checked = p->files_needed = p->files_done = p->files_skipped = 0;
    p->bytes_total = p->bytes_done = 0;
    p->commit[0] = p->current[0] = 0;
    snprintf(p->message, sizeof(p->message), mode == A3I_MODE_UNINSTALL ? "Uninstalling..." : "Asking GitHub for the latest A380X...");
    a3i_unlock();

    state = a3i_target_state(xplane_dir, NULL, 0);
    if (state == A3I_TARGET_BAD_XP) return fail(p, "%s is not an X-Plane 12 folder (no Aircraft / Resources inside).", xplane_dir);
    a3i_target_path(xplane_dir, target, sizeof(target));
    if (state == A3I_TARGET_LINK)
        return fail(p, "%s is a link to another folder. Rename or remove it, then try again.", target);
    marker_read(target, &old);
    memset(&l, 0, sizeof(l));
    memset(&w, 0, sizeof(w));
    w.p = p; w.target = target; w.options = options; w.l = &l;
    result = mode == A3I_MODE_UNINSTALL ? uninstall(&w, &old, xplane_dir) : install(&w, &old, xplane_dir, mode);
    entries_free(&l);
    packs_free(&w.packs);
    marker_free(&old);
    return result;
}

/* ---- version check and liveries ---------------------------------------------------------------- */
static A3iLivery *livery_slot(A3iInfo *info, const char *name)
{
    int i;
    for (i = 0; i < info->livery_count; ++i) if (!strcmp(info->liveries[i].name, name)) return &info->liveries[i];
    if (info->livery_count >= A3I_MAX_LIVERIES) return NULL;
    memset(&info->liveries[info->livery_count], 0, sizeof(A3iLivery));
    snprintf(info->liveries[info->livery_count].name, 256, "%s", name);
    info->liveries[info->livery_count].size = -1;
    return &info->liveries[info->livery_count++];
}
void a3i_check(const char *xplane_dir, A3iInfo *info)
{
    char target[A3I_PATH_MAX], err[512] = "";
    static char dirs[A3I_MAX_LIVERIES][256];
    Marker m;
    EntryList l;
    int i, n;
    memset(info, 0, sizeof(*info));
    info->latest_bytes = -1;
    info->state = a3i_target_state(xplane_dir, NULL, 0);
    if (info->state == A3I_TARGET_BAD_XP) { snprintf(info->message, sizeof(info->message), "Not an X-Plane 12 folder."); return; }
    a3i_target_path(xplane_dir, target, sizeof(target));
    marker_read(target, &m);
    if (m.found) {
        snprintf(info->installed, sizeof(info->installed), "%s", m.commit);
        snprintf(info->installed_date, sizeof(info->installed_date), "%s", m.date);
        info->installed_complete = m.complete;
        info->textures = m.small ? A3I_TEXTURES_2K : A3I_TEXTURES_FULL;
        for (i = 0; i < m.entries.count; ++i) {
            char path[A3I_PATH_MAX];
            long long size;
            join(path, sizeof(path), target, m.entries.items[i].path);
            if ((size = a3i_file_size(path)) > 0) info->installed_bytes += size;
        }
    }
    version_here(target, info->installed_version);
    /* GitHub: latest version and its liveries */
    if (current_commit(NULL, info->latest, err, sizeof(err))) {
        info->online = 1;
        if (info->installed_version[0] && version_on_github(NULL, info->latest, info->latest_version, err, sizeof(err)))
            info->newer = info->latest_version[0] && compare_versions(info->installed_version, info->latest_version) > 0;
        if (load_tree(NULL, info->latest, 0, &l, err, sizeof(err))) {
            for (i = 0; i < l.count; ++i) {
                char name[256];
                A3iLivery *v;
                if (!livery_of(l.items[i].path, name, sizeof(name)) || !(v = livery_slot(info, name))) continue;
                v->on_github = 1;
                v->files++;
            }
            entries_free(&l);
        } else if (!strcmp(err, "rate")) {
            rate_limit_text(info->message, sizeof(info->message));
        } else {
            snprintf(info->message, sizeof(info->message), "Cannot read the A380X file list from GitHub: %s.", err);
        }
        if (m.found && !strcmp(m.commit, info->latest) && m.complete) {
            info->latest_bytes = 0;
            for (i = 0; i < m.entries.count; ++i) if (m.entries.items[i].size > 0) info->latest_bytes += m.entries.items[i].size;
        }
    } else {
        info->latest[0] = 0;
        snprintf(info->message, sizeof(info->message), "GitHub cannot be reached (%s): check the internet connection.", err);
    }
    /* installed liveries (GitHub ones and the user's own), their size and preview */
    if (info->state != A3I_TARGET_NEW) {
        char dir[A3I_PATH_MAX];
        join(dir, sizeof(dir), target, "liveries");
        n = a3i_list_dirs(dir, dirs, A3I_MAX_LIVERIES);
        for (i = 0; i < n; ++i) {
            A3iLivery *v = livery_slot(info, dirs[i]);
            if (v) v->installed = 1;
        }
    }
    for (i = 0; i < info->livery_count; ++i) {
        A3iLivery *v = &info->liveries[i];
        char folder[A3I_PATH_MAX], file[A3I_PATH_MAX], prefix[300];
        int k;
        static const char *const previews[] = {"Preview.png", "preview.png", "A380X-XP12_icon11.png", "icon11.png"};
        v->excluded = name_listed(m.excluded, m.excluded_count, v->name);
        snprintf(prefix, sizeof(prefix), "liveries/%s/", v->name);
        if (v->installed) {
            long long total = 0;
            int known = 0;
            for (k = 0; k < m.entries.count; ++k) {
                if (strncmp(m.entries.items[k].path, prefix, strlen(prefix))) continue;
                join(file, sizeof(file), target, m.entries.items[k].path);
                if (a3i_file_size(file) > 0) { total += a3i_file_size(file); known = 1; }
            }
            if (known) v->size = total;
            snprintf(file, sizeof(file), "liveries/%s", v->name);
            join(folder, sizeof(folder), target, file);
            for (k = 0; k < 4 && !v->preview[0]; ++k) {
                join(file, sizeof(file), folder, previews[k]);
                if (a3i_is_file(file)) snprintf(v->preview, sizeof(v->preview), "%s", file);
            }
        } else {
            for (k = 0; k < m.entries.count; ++k)       /* the size it had when it was last installed */
                if (!strncmp(m.entries.items[k].path, prefix, strlen(prefix)) && m.entries.items[k].size > 0)
                    v->size = (v->size < 0 ? 0 : v->size) + m.entries.items[k].size;
        }
    }
    marker_free(&m);
}

int a3i_import_livery(const char *xplane_dir, const char *folder, char *err, size_t err_size)
{
    char target[A3I_PATH_MAX], liveries[A3I_PATH_MAX], dest[A3I_PATH_MAX], probe[A3I_PATH_MAX], name[256];
    const char *base;
    size_t n;
    snprintf(probe, sizeof(probe), "%s", folder);
    n = strlen(probe);
    while (n > 1 && (probe[n - 1] == '/' || probe[n - 1] == '\\')) probe[--n] = 0;
    base = strrchr(probe, '/');
    if (!base || (strrchr(probe, '\\') && strrchr(probe, '\\') > base)) base = strrchr(probe, '\\');
    snprintf(name, sizeof(name), "%s", base ? base + 1 : probe);
    if (!name[0] || !a3i_is_dir(probe)) { snprintf(err, err_size, "Choose the livery's folder."); return -1; }
    {
        char objects[A3I_PATH_MAX], textures[A3I_PATH_MAX];
        join(objects, sizeof(objects), probe, "objects");
        join(textures, sizeof(textures), probe, "textures");
        if (!a3i_is_dir(objects) && !a3i_is_dir(textures)) {
            snprintf(err, err_size, "\"%s\" does not look like an X-Plane livery (no objects or textures folder inside).", name);
            return -1;
        }
    }
    a3i_target_path(xplane_dir, target, sizeof(target));
    if (!a3i_is_dir(target)) { snprintf(err, err_size, "Install the A380X first."); return -1; }
    join(liveries, sizeof(liveries), target, "liveries");
    join(dest, sizeof(dest), liveries, name);
    if (a3i_is_dir(dest)) { snprintf(err, err_size, "A livery called \"%s\" is already installed.", name); return -1; }
    if (a3i_mkdirs(liveries) != 0 || a3i_copy_tree(probe, dest) != 0) {
        snprintf(err, err_size, "Copying \"%s\" into the liveries folder failed.", name);
        return -1;
    }
    return 0;
}

/* ---- X-Plane folder candidates ---------------------------------------------------------------- */
int a3i_add_candidate(const char *dir, char list[][A3I_PATH_MAX], int count, int max)
{
    char clean[A3I_PATH_MAX];
    size_t n;
    int i;
    snprintf(clean, sizeof(clean), "%s", dir);
    n = strlen(clean);
    while (n > 1 && (clean[n - 1] == '/' || clean[n - 1] == '\\' || clean[n - 1] == '\r' || clean[n - 1] == ' ')) clean[--n] = 0;
    if (!n || count >= max || !a3i_is_xplane_dir(clean)) return count;
    for (i = 0; i < count; ++i) if (!strcmp(list[i], clean)) return count;
    snprintf(list[count], A3I_PATH_MAX, "%s", clean);
    return count + 1;
}
/* x-plane_install_12.txt: one install folder per line. */
int a3i_parse_install_txt(const char *text, char list[][A3I_PATH_MAX], int count, int max)
{
    char line[A3I_PATH_MAX];
    while (text && *text) {
        const char *end = strchr(text, '\n');
        size_t n = end ? (size_t)(end - text) : strlen(text);
        if (n < sizeof(line)) {
            memcpy(line, text, n); line[n] = 0;
            count = a3i_add_candidate(line, list, count, max);
        }
        text += n;
        if (*text == '\n') ++text;
    }
    return count;
}
/* Steam libraryfolders.vdf: "path"  "D:\\SteamLibrary" -> <library>/steamapps/common/X-Plane 12 */
int a3i_parse_steam_libraries(const char *vdf, char list[][A3I_PATH_MAX], int count, int max)
{
    const char *s = vdf;
    while (s && (s = strstr(s, "\"path\"")) != NULL) {
        char lib[A3I_PATH_MAX], dir[A3I_PATH_MAX];
        size_t o = 0;
        s += 6;
        while (*s == ' ' || *s == '\t') ++s;
        if (*s != '"') continue;
        ++s;
        while (*s && *s != '"' && o + 1 < sizeof(lib)) {
            if (*s == '\\' && s[1]) ++s;
            lib[o++] = *s++;
        }
        lib[o] = 0;
        snprintf(dir, sizeof(dir), "%s/steamapps/common/X-Plane 12", lib);
        count = a3i_add_candidate(dir, list, count, max);
    }
    return count;
}
