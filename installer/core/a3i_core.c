/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380X installer engine: GitHub listing, LFS pointers, checking, download, verification, update.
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
static const char *const prefs_file = "A380X-XP12_prefs.txt";   /* X-Plane rewrites it: never replaced */

typedef struct {
    char *path;
    char sha[41];          /* git blob id */
    long long tree_size;   /* blob size (the pointer for LFS files) */
    long long size;        /* content size */
    char oid[65];          /* LFS sha256 */
    int exec, lfs, need;
    int trusted;           /* update: unchanged since the installed version and present: no check */
    int force;             /* reinstall: download whatever is on disk */
} Entry;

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

/* ---- memory sink ------------------------------------------------------------------------------ */
typedef struct { char *data; size_t size, cap, limit; int overflow; A3iProgress *p; } Buffer;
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
static int fetch_text(const char *url, const char *accept, size_t limit, A3iProgress *p, Buffer *b, int *status,
                      char *err, size_t err_size)
{
    memset(b, 0, sizeof(*b));
    b->limit = limit; b->p = p;
    if (a3i_http_get(url, accept, buffer_sink, b, status, err, err_size) != 0) {
        if (p && p->cancel) snprintf(err, err_size, "cancelled");
        else if (b->overflow) snprintf(err, err_size, "response too large");
        return -1;
    }
    if (!b->data) buffer_sink(b, "", 0);
    return 0;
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
                 A3I_REPO_DIR, encoded);
    else
        snprintf(out, size, "https://raw.githubusercontent.com/%s/%s/%s/%s/%s", A3I_OWNER, A3I_REPO, commit,
                 A3I_REPO_DIR, encoded);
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

typedef struct { Entry *items; int count, cap; int truncated; } EntryList;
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

/* ---- local hashes ----------------------------------------------------------------------------- */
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
    if (lfs) a3i_sha256_init(&s2);
    else {
        char header[48];
        int len = snprintf(header, sizeof(header), "blob %lld", size);
        a3i_sha1_init(&s1);
        a3i_sha1_update(&s1, header, (size_t)len + 1);
    }
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) {
        if (p->cancel) { fclose(f); return 0; }
        if (lfs) a3i_sha256_update(&s2, buffer, n); else a3i_sha1_update(&s1, buffer, n);
    }
    fclose(f);
    if (lfs) a3i_sha256_hex(&s2, out); else a3i_sha1_hex(&s1, out);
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
    int found, complete;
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
static int write_marker(const char *target, const char *commit, const EntryList *l, int complete,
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

/* ---- download --------------------------------------------------------------------------------- */
typedef struct {
    FILE *f;
    int lfs;
    A3iSha1 s1;
    A3iSha256 s2;
    long long received, expected;
    A3iProgress *p;
} FileSink;
static int file_sink(void *context, const void *data, size_t size)
{
    FileSink *s = context;
    if (s->p->cancel) return 0;
    if (s->received + (long long)size > s->expected) return 0;   /* larger than announced */
    if (fwrite(data, 1, size, s->f) != size) return 0;
    if (s->lfs) a3i_sha256_update(&s->s2, data, size); else a3i_sha1_update(&s->s1, data, size);
    s->received += (long long)size;
    a3i_lock();
    s->p->bytes_done += (long long)size;
    a3i_unlock();
    return 1;
}
static int download(const char *target, const char *commit, const Entry *e, A3iProgress *p, char *err, size_t err_size)
{
    char path[A3I_PATH_MAX], part[A3I_PATH_MAX], dir[A3I_PATH_MAX], url[A3I_PATH_MAX * 4], hex[65];
    int attempt, status = 0;
    join(path, sizeof(path), target, e->path);
    snprintf(part, sizeof(part), "%s.a380x-part", path);
    parent_dir(path, dir, sizeof(dir));
    if (a3i_mkdirs(dir) != 0) { snprintf(err, err_size, "cannot create the folder %s", dir); return -1; }
    file_url(url, sizeof(url), commit, e, e->lfs);
    for (attempt = 0; attempt < 3; ++attempt) {
        FileSink s;
        int got;
        memset(&s, 0, sizeof(s));
        s.lfs = e->lfs; s.expected = e->size; s.p = p;
        if (!(s.f = a3i_fopen(part, "wb"))) { snprintf(err, err_size, "cannot write %s (is the folder writable?)", part); return -1; }
        if (s.lfs) a3i_sha256_init(&s.s2);
        else {
            char header[48];
            int len = snprintf(header, sizeof(header), "blob %lld", e->size);
            a3i_sha1_init(&s.s1);
            a3i_sha1_update(&s.s1, header, (size_t)len + 1);
        }
        got = a3i_http_get(url, NULL, file_sink, &s, &status, err, err_size);
        if (fclose(s.f) != 0 && got == 0) { got = -1; snprintf(err, err_size, "disk write failed for %s", e->path); }
        a3i_lock();
        p->bytes_done -= s.received;               /* counted again on success below */
        a3i_unlock();
        if (p->cancel) { a3i_remove(part); return -2; }
        if (got == 0 && status == 200 && s.received == e->size) {
            if (s.lfs) a3i_sha256_hex(&s.s2, hex); else a3i_sha1_hex(&s.s1, hex);
            if (!strcmp(hex, e->lfs ? e->oid : e->sha)) {
                if (a3i_replace(part, path) != 0) {
                    a3i_remove(part);
                    snprintf(err, err_size, "cannot replace %s (is it open in X-Plane?)", e->path);
                    return -1;
                }
                a3i_finish_file(path, e->exec);
                a3i_lock();
                p->bytes_done += e->size;
                a3i_unlock();
                return 0;
            }
            snprintf(err, err_size, "%s: checksum mismatch", e->path);
        } else if (got == 0) {
            snprintf(err, err_size, "%s: HTTP %d, %lld of %lld bytes", e->path, status, s.received, e->size);
        }
        a3i_remove(part);
    }
    return -1;
}

/* ---- parallel checking / downloading ---------------------------------------------------------- */
#define A3I_WORKERS 4
typedef struct {
    const char *target, *commit;
    A3iProgress *p;
    EntryList *l;
    const A3iOptions *options;
    int next, kind, failed;   /* kind 0: check, 1: download */
    char err[700];
} Work;

/* The LFS pointer (oid, size) and whether the installed copy is missing or different. */
static int check_entry(Work *w, Entry *e, char *err, size_t err_size)
{
    char url[A3I_PATH_MAX * 4], local[A3I_PATH_MAX], hex[65], why[512] = "";
    Buffer b;
    int status = 0;
    if (e->trusted) { e->need = 0; return 0; }
    if (e->lfs && !e->oid[0]) {
        int attempt, ok = 0;
        file_url(url, sizeof(url), w->commit, e, 0);
        for (attempt = 0; attempt < 3 && !ok && !w->p->cancel; ++attempt) {
            if (fetch_text(url, NULL, 4096, w->p, &b, &status, why, sizeof(why)) == 0 && status == 200)
                ok = parse_pointer(b.data, e->oid, &e->size) ? 1 : 2;
            else if (b.overflow) ok = 2;                      /* not a pointer: an ordinary file */
            else if (!why[0]) snprintf(why, sizeof(why), "HTTP %d", status);
            free(b.data);
        }
        if (w->p->cancel) return -1;
        if (ok == 2) { e->lfs = 0; e->size = e->tree_size; }
        else if (!ok) { snprintf(err, err_size, "Cannot read the GitHub entry for %s (%s).", e->path, why); return -1; }
    }
    join(local, sizeof(local), w->target, e->path);
    if (!strcmp(e->path, prefs_file) && a3i_is_file(local)) e->need = 0;     /* keep the user's prefs */
    else if (e->force) e->need = 1;
    else if (a3i_file_size(local) == e->size && hash_file(local, e->lfs, hex, w->p) &&
             !strcmp(hex, e->lfs ? e->oid : e->sha)) e->need = 0;
    else e->need = 1;
    if (w->options && w->options->max_bytes > 0 && e->size > w->options->max_bytes) e->need = 0;   /* tests */
    return w->p->cancel ? -1 : 0;
}
static void work_thread(void *arg)
{
    Work *w = arg;
    A3iProgress *p = w->p;
    char err[700];
    for (;;) {
        int i, r;
        Entry *e;
        a3i_lock();
        i = w->failed || p->cancel ? w->l->count : w->next++;
        a3i_unlock();
        if (i >= w->l->count) break;
        e = &w->l->items[i];
        if (w->kind == 1 && !e->need) continue;
        progress_current(p, e->path);
        err[0] = 0;
        if (w->kind == 0) r = check_entry(w, e, err, sizeof(err));
        else r = download(w->target, w->commit, e, p, err, sizeof(err));
        a3i_lock();
        if (r == 0 && w->kind == 0) {
            p->files_checked++;
            if (e->need) { p->files_needed++; p->bytes_total += e->size; }
            else p->files_skipped++;
        } else if (r == 0) {
            p->files_done++;
        } else if (!w->failed) {
            w->failed = 1;
            snprintf(w->err, sizeof(w->err), "%s", err[0] ? err : "unknown error");
        }
        a3i_unlock();
        if (r == 0 && w->kind == 1) logf_(p, "Downloaded %s", e->path);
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
static int current_commit(char commit[41], A3iProgress *p, char *err, size_t err_size)
{
    char url[512], want[64];
    Buffer b;
    int status = 0;
    const char *at;
    snprintf(url, sizeof(url), "https://github.com/%s/%s.git/info/refs?service=git-upload-pack", A3I_OWNER, A3I_REPO);
    snprintf(want, sizeof(want), " refs/heads/%s\n", A3I_BRANCH);
    if (fetch_text(url, NULL, 4u << 20, p, &b, &status, err, err_size) == 0 && status == 200 &&
        (at = find_bytes(b.data, b.size, want)) != NULL && at - b.data >= 40 && is_hex40(at - 40)) {
        memcpy(commit, at - 40, 40); commit[40] = 0;
        free(b.data);
        return 1;
    }
    free(b.data);
    if (p && p->cancel) return 0;
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/%s/commits/%s", A3I_OWNER, A3I_REPO, A3I_BRANCH);
    if (fetch_text(url, "application/vnd.github.sha", 4096, p, &b, &status, err, err_size) != 0) return 0;
    if (status == 403 || status == 429) { free(b.data); snprintf(err, err_size, "rate"); return 0; }
    if (status != 200 || b.size < 40 || !is_hex40(b.data)) { free(b.data); snprintf(err, err_size, "HTTP %d", status); return 0; }
    memcpy(commit, b.data, 40); commit[40] = 0;
    free(b.data);
    return 1;
}
/* "GitHub allows 60 file-list requests an hour from one network... try again after 14:05". */
static void rate_limit_text(char *out, size_t size)
{
    Buffer b;
    int status = 0;
    char err[128], when[32] = "";
    const char *reset;
    if (fetch_text("https://api.github.com/rate_limit", "application/vnd.github+json", 65536, NULL, &b, &status, err, sizeof(err)) == 0 &&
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
static int load_tree(const char *commit, EntryList *l, A3iProgress *p, char *err, size_t err_size)
{
    char cache[A3I_PATH_MAX], file[A3I_PATH_MAX], url[1024];
    char *text;
    Buffer b;
    int status = 0;
    a3i_cache_dir(cache, sizeof(cache));
    snprintf(file, sizeof(file), "%s/tree-%s.json", cache, commit);
    if ((text = read_file(file, 64u << 20)) != NULL) {
        int ok = parse_tree(text, l) && !l->truncated && l->count > 0;
        free(text);
        if (ok) return 1;
        entries_free(l);
    }
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/%s/git/trees/%s:%s?recursive=1", A3I_OWNER, A3I_REPO,
             commit, A3I_REPO_DIR);
    if (fetch_text(url, "application/vnd.github+json", 64u << 20, p, &b, &status, err, err_size) != 0) {
        free(b.data);
        return 0;
    }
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
void a3i_add_local_sounds(const char *xplane_dir, int own_bank, A3iProgress *p)
{
    static const char *const bank_files[] = {"Master Bank.bank", "GUIDS.txt"};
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
    } else logf_(p, "No \"%s\" folder in X-Plane 12: its sounds were not added", A3I_SOUNDS_DIR);

    /* 2. the helper script mutes the plugin's own beeps, so only together with the FBW sound pack */
    join(to, sizeof(to), target, "plugins/A380XAvionics/sounds/fbw/events.txt");
    join(folder, sizeof(folder), xplane_dir, "Resources/plugins/FlyWithLua/Scripts");
    if (a3i_is_file(to) && a3i_is_dir(folder)) {
        join(from, sizeof(from), target, A3I_EXTRA_DIR "/" A3I_SOUND_SCRIPT);
        join(to, sizeof(to), folder, A3I_SOUND_SCRIPT);
        if (a3i_is_file(from) && !copy_file(from, to)) logf_(p, "Cannot copy %s to FlyWithLua", A3I_SOUND_SCRIPT);
    }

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
    join(to, sizeof(to), bank_dir, A3I_SOUND_LIST);                 /* last: it makes X-Plane use the bank */
    ok = ok && copy_file(from, to);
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
            remove_with_folders(target, "fmod/" A3I_SOUND_LIST);
        }
        free(text);
    }
    join(path, sizeof(path), xplane_dir, "Resources/plugins/FlyWithLua/Scripts/" A3I_SOUND_SCRIPT);
    if (a3i_is_file(path)) a3i_remove(path);
}

int a3i_install(const char *xplane_dir, A3iProgress *p, const A3iOptions *options)
{
    static const char *const mode_names[] = {"Update", "Repair", "Reinstall", "Uninstall"};
    char target[A3I_PATH_MAX], err[512] = "", commit[41];
    EntryList l;
    Marker old;
    int i, removed, testing, mode = options ? options->mode : A3I_MODE_UPDATE;
    int excluded_count = 0;
    static char excluded[A3I_MAX_EXCLUDED][256];
    long long free_bytes;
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
    testing = options && (options->max_files > 0 || options->max_bytes > 0);   /* partial runs: no removal */

    /* ---- uninstall: every file of the marker, then the empty folders; the user's own files stay */
    if (mode == A3I_MODE_UNINSTALL) {
        char marker[A3I_PATH_MAX];
        int count = 0;
        if (!old.found || !old.entries.count) {
            marker_free(&old);
            return fail(p, "Nothing to uninstall: %s was not installed by this installer.", target);
        }
        logf_(p, "Uninstall: %d files in %s", old.entries.count, target);
        a3i_lock();
        p->phase = A3I_DOWNLOADING;
        p->files_total = p->files_needed = old.entries.count;
        a3i_unlock();
        for (i = 0; i < old.entries.count && !p->cancel; ++i) {
            progress_current(p, old.entries.items[i].path);
            if (remove_with_folders(target, old.entries.items[i].path)) ++count;
            a3i_lock(); p->files_done++; a3i_unlock();
        }
        if (p->cancel) { marker_free(&old); return fail(p, "", NULL); }
        remove_local_sounds(xplane_dir, target);
        join(marker, sizeof(marker), target, A3I_MARKER);
        a3i_remove(marker);
        progress_current(p, "");
        logf_(p, "Removed %d files", count);
        marker_free(&old);
        if (a3i_rmdir(target) == 0)
            progress_set(p, A3I_DONE, "The A380X is uninstalled (%d files removed).", count);
        else
            progress_set(p, A3I_DONE, "The A380X is uninstalled (%d files removed). Your own files in A380X-XP12 were kept.", count);
        return A3I_DONE;
    }

    if (a3i_mkdirs(target) != 0) { marker_free(&old); return fail(p, "Cannot create %s. Is the X-Plane folder writable?", target); }

    /* liveries the user does not want: chosen now, or kept from the last run */
    if (options && options->set_exclusions) {
        for (i = 0; i < options->excluded_count && i < A3I_MAX_EXCLUDED; ++i)
            snprintf(excluded[excluded_count++], 256, "%s", options->excluded[i]);
    } else {
        for (i = 0; i < old.excluded_count; ++i) snprintf(excluded[excluded_count++], 256, "%s", old.excluded[i]);
    }

    /* 1. the current commit of main (git's own endpoint: not limited like the GitHub API) */
    if (!current_commit(commit, p, err, sizeof(err))) {
        marker_free(&old);
        if (p->cancel) return fail(p, "", NULL);
        if (!strcmp(err, "rate")) { rate_limit_text(err, sizeof(err)); return fail(p, "%s", err); }
        return fail(p, "Cannot reach GitHub: %s. Check the internet connection.", err);
    }
    a3i_lock();
    snprintf(p->commit, sizeof(p->commit), "%s", commit);
    a3i_unlock();
    logf_(p, "%s: GitHub version %.7s%s%.7s", mode_names[mode], commit,
          old.commit[0] ? ", installed " : "", old.commit[0] ? old.commit : "");

    /* 2. the file list at that commit */
    if (!load_tree(commit, &l, p, err, sizeof(err))) {
        marker_free(&old);
        if (p->cancel) return fail(p, "", NULL);
        if (!strcmp(err, "rate")) { rate_limit_text(err, sizeof(err)); return fail(p, "%s", err); }
        return fail(p, "Cannot read the A380X file list from GitHub: %s.", err);
    }
    {
        int kept = 0;
        for (i = 0; i < l.count; ++i) {
            char livery[256];
            int keep = !(livery_of(l.items[i].path, livery, sizeof(livery)) && name_listed(excluded, excluded_count, livery));
            if (options && options->only && strncmp(l.items[i].path, options->only, strlen(options->only))) keep = 0;
            if (keep) l.items[kept++] = l.items[i];
            else free(l.items[i].path);
        }
        l.count = kept;
    }
    if (options && options->max_files > 0 && l.count > options->max_files) {
        for (i = options->max_files; i < l.count; ++i) free(l.items[i].path);
        l.count = options->max_files;
    }
    /* what the installed version already has: its LFS ids (no pointer requests), and for an update the
     * files GitHub did not change are trusted when present with their recorded size */
    for (i = 0; i < l.count; ++i) {
        Entry *e = &l.items[i];
        const Entry *was = entries_find(&old.entries, e->path);
        char local[A3I_PATH_MAX];
        if (mode == A3I_MODE_REINSTALL) e->force = 1;
        if (!was || strcmp(was->sha, e->sha) || was->size < 0) continue;
        if (e->lfs && was->lfs && was->oid[0]) { memcpy(e->oid, was->oid, 65); e->size = was->size; }
        join(local, sizeof(local), target, e->path);
        if (mode == A3I_MODE_UPDATE && old.complete && a3i_file_size(local) == was->size) e->trusted = 1;
    }
    a3i_lock();
    p->phase = A3I_CHECKING;
    p->files_total = l.count;
    snprintf(p->message, sizeof(p->message), "Checking %d files...", l.count);
    a3i_unlock();

    /* 3. LFS pointers, and which files are missing or different on disk (A3I_WORKERS at a time) */
    {
        Work w;
        memset(&w, 0, sizeof(w));
        w.target = target; w.commit = commit; w.p = p; w.l = &l; w.options = options;
        if (run_workers(&w, 0) != 0) { entries_free(&l); marker_free(&old); return fail(p, "%s", w.err); }
    }
    {
        char size[32];
        a3i_format_bytes(p->bytes_total, size, sizeof(size));
        logf_(p, "Checked %d files: %d to download (%s)", l.count, p->files_needed, size);
    }

    free_bytes = a3i_free_space(target);
    if (free_bytes >= 0 && free_bytes < p->bytes_total + (100LL << 20)) {
        char need[32], have[32], detail[96];
        a3i_format_bytes(p->bytes_total, need, sizeof(need));
        a3i_format_bytes(free_bytes, have, sizeof(have));
        snprintf(detail, sizeof(detail), "%s needed, %s free", need, have);
        entries_free(&l); marker_free(&old);
        return fail(p, "Not enough disk space: %s.", detail);
    }

    /* 4. download what is missing or changed */
    progress_set(p, A3I_DOWNLOADING, "Downloading...");
    {
        Work w;
        memset(&w, 0, sizeof(w));
        w.target = target; w.commit = commit; w.p = p; w.l = &l; w.options = options;
        if (run_workers(&w, 1) != 0) {
            entries_free(&l); marker_free(&old);
            return fail(p, "Download failed: %s. Run the installer again to retry.", w.err);
        }
    }

    /* 5. files of the previous version that are gone (or unticked liveries), then the marker */
    removed = testing ? 0 : remove_stale(target, &old.entries, &l, options ? options->only : NULL, p);
    if (options && options->only) {          /* tests on a subset: the marker keeps the other installed files */
        for (i = 0; i < old.entries.count; ++i) {
            const Entry *was = &old.entries.items[i];
            Entry *e;
            if (!strncmp(was->path, options->only, strlen(options->only)) || entries_find(&l, was->path)) continue;
            if ((e = entries_add(&l, was->path)) != NULL) {
                char *path = e->path;
                *e = *was;
                e->path = path;
            }
        }
    }
    if (!write_marker(target, commit, &l, !testing, excluded, excluded_count)) {
        entries_free(&l); marker_free(&old);
        return fail(p, "Cannot write %s.", A3I_MARKER);
    }

    /* 6. the sounds that may not be on GitHub, from this computer */
    if (!testing && !(options && options->only)) {
        int own_bank = 0;
        for (i = 0; i < l.count; ++i) if (!strncmp(l.items[i].path, "fmod/", 5)) own_bank = 1;
        progress_current(p, "Sounds");
        a3i_add_local_sounds(xplane_dir, own_bank, p);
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
    entries_free(&l);
    marker_free(&old);
    return A3I_DONE;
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
        for (i = 0; i < m.entries.count; ++i) {
            char path[A3I_PATH_MAX];
            long long size;
            join(path, sizeof(path), target, m.entries.items[i].path);
            if ((size = a3i_file_size(path)) > 0) info->installed_bytes += size;
        }
    }
    /* GitHub: latest version and its liveries */
    if (current_commit(info->latest, NULL, err, sizeof(err))) {
        info->online = 1;
        if (load_tree(info->latest, &l, NULL, err, sizeof(err))) {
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
