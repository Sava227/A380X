/* SPDX-License-Identifier: GPL-3.0-or-later
 * Minimal JSON reader: see a380x_json.h. */
#include "a380x_json.h"

#include <stdlib.h>
#include <string.h>

#define JSON_MAX_DEPTH 64

typedef struct { const char *p, *end; A380XJson *j; int depth; } Parser;

static int new_node(A380XJson *j, int type)
{
    if (j->count == j->cap) {
        int cap = j->cap ? j->cap * 2 : 1024;
        A380XJsonNode *n = (A380XJsonNode *)realloc(j->n, (size_t)cap * sizeof *n);
        if (!n) return -1;
        j->n = n;
        j->cap = cap;
    }
    memset(&j->n[j->count], 0, sizeof j->n[0]);
    j->n[j->count].type = type;
    j->n[j->count].key = j->n[j->count].str = -1;
    j->n[j->count].first = j->n[j->count].next = -1;
    return j->count++;
}

static int put_bytes(A380XJson *j, const char *b, size_t n)
{
    if (j->slen + n + 1 > j->scap) {
        size_t cap = j->scap ? j->scap * 2 : 65536;
        char *s;
        while (cap < j->slen + n + 1) cap *= 2;
        s = (char *)realloc(j->s, cap);
        if (!s) return 0;
        j->s = s;
        j->scap = cap;
    }
    memcpy(j->s + j->slen, b, n);
    j->slen += n;
    return 1;
}

static void skip_ws(Parser *ps)
{
    while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r')) ++ps->p;
}

static int hex4(const char *p, unsigned *out)
{
    unsigned v = 0;
    int i;
    for (i = 0; i < 4; ++i) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    *out = v;
    return 1;
}

/* Decoded string at the current '"'; returns its offset in j->s, -1 on error. */
static int parse_string(Parser *ps)
{
    int start = (int)ps->j->slen;
    ++ps->p;
    while (ps->p < ps->end && *ps->p != '"') {
        char c = *ps->p++;
        if ((unsigned char)c < 0x20) return -1;
        if (c != '\\') { if (!put_bytes(ps->j, &c, 1)) return -1; continue; }
        if (ps->p >= ps->end) return -1;
        c = *ps->p++;
        switch (c) {
        case '"': case '\\': case '/': break;
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        case 'u': {
            unsigned cp, lo;
            char u[4];
            size_t n;
            if (ps->end - ps->p < 4 || !hex4(ps->p, &cp)) return -1;
            ps->p += 4;
            if (cp >= 0xD800 && cp <= 0xDBFF && ps->end - ps->p >= 6 && ps->p[0] == '\\' && ps->p[1] == 'u' &&
                hex4(ps->p + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                ps->p += 6;
            }
            if (cp < 0x80) { u[0] = (char)cp; n = 1; }
            else if (cp < 0x800) { u[0] = (char)(0xC0 | (cp >> 6)); u[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
            else if (cp < 0x10000) {
                u[0] = (char)(0xE0 | (cp >> 12)); u[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); u[2] = (char)(0x80 | (cp & 0x3F)); n = 3;
            } else {
                u[0] = (char)(0xF0 | (cp >> 18)); u[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
                u[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); u[3] = (char)(0x80 | (cp & 0x3F)); n = 4;
            }
            if (!put_bytes(ps->j, u, n)) return -1;
            continue;
        }
        default: return -1;
        }
        if (!put_bytes(ps->j, &c, 1)) return -1;
    }
    if (ps->p >= ps->end) return -1;
    ++ps->p;
    if (!put_bytes(ps->j, "", 1)) return -1;
    return start;
}

static int parse_value(Parser *ps);

static int add_child(A380XJson *j, int parent, int *last, int child)
{
    if (*last < 0) j->n[parent].first = child;
    else j->n[*last].next = child;
    *last = child;
    ++j->n[parent].count;
    return 1;
}

static int parse_container(Parser *ps, int is_obj)
{
    A380XJson *j = ps->j;
    int self = new_node(j, is_obj ? A380X_JSON_OBJ : A380X_JSON_ARR), last = -1;
    if (self < 0 || ++ps->depth > JSON_MAX_DEPTH) return -1;
    ++ps->p;
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == (is_obj ? '}' : ']')) { ++ps->p; --ps->depth; return self; }
    for (;;) {
        int key = -1, child;
        skip_ws(ps);
        if (is_obj) {
            if (ps->p >= ps->end || *ps->p != '"' || (key = parse_string(ps)) < 0) return -1;
            skip_ws(ps);
            if (ps->p >= ps->end || *ps->p != ':') return -1;
            ++ps->p;
        }
        child = parse_value(ps);
        if (child < 0) return -1;
        j->n[child].key = key;
        add_child(j, self, &last, child);
        skip_ws(ps);
        if (ps->p >= ps->end) return -1;
        if (*ps->p == ',') { ++ps->p; continue; }
        if (*ps->p == (is_obj ? '}' : ']')) { ++ps->p; break; }
        return -1;
    }
    --ps->depth;
    return self;
}

static int parse_value(Parser *ps)
{
    A380XJson *j = ps->j;
    skip_ws(ps);
    if (ps->p >= ps->end) return -1;
    switch (*ps->p) {
    case '{': return parse_container(ps, 1);
    case '[': return parse_container(ps, 0);
    case '"': {
        int self = new_node(j, A380X_JSON_STR);
        if (self < 0) return -1;
        j->n[self].str = parse_string(ps);
        return j->n[self].str < 0 ? -1 : self;
    }
    case 't': case 'f': case 'n': {
        static const char *const words[3] = {"true", "false", "null"};
        int w;
        for (w = 0; w < 3; ++w) {
            size_t len = strlen(words[w]);
            if ((size_t)(ps->end - ps->p) >= len && !memcmp(ps->p, words[w], len)) {
                int self = new_node(j, w == 2 ? A380X_JSON_NULL : A380X_JSON_BOOL);
                if (self < 0) return -1;
                j->n[self].num = w == 0;
                ps->p += len;
                return self;
            }
        }
        return -1;
    }
    default: {
        char buf[64], *endp;
        size_t n = 0;
        int self;
        while (ps->p + n < ps->end && n < sizeof buf - 1 && strchr("+-0123456789.eE", ps->p[n])) { buf[n] = ps->p[n]; ++n; }
        if (n == 0) return -1;
        buf[n] = 0;
        self = new_node(j, A380X_JSON_NUM);
        if (self < 0) return -1;
        j->n[self].num = strtod(buf, &endp);
        if (endp != buf + n) return -1;
        ps->p += n;
        return self;
    }
    }
}

int a380x_json_parse(A380XJson *j, const char *text, size_t len)
{
    Parser ps;
    memset(j, 0, sizeof *j);
    if (!text) return 0;
    ps.p = text;
    ps.end = text + len;
    ps.j = j;
    ps.depth = 0;
    if (parse_value(&ps) != 0) return 0;
    skip_ws(&ps);
    return ps.p == ps.end;
}

void a380x_json_free(A380XJson *j)
{
    if (!j) return;
    free(j->n);
    free(j->s);
    memset(j, 0, sizeof *j);
}

int a380x_json_get(const A380XJson *j, int node, const char *key)
{
    int c;
    if (!j || node < 0 || node >= j->count || j->n[node].type != A380X_JSON_OBJ || !key) return -1;
    for (c = j->n[node].first; c >= 0; c = j->n[c].next)
        if (j->n[c].key >= 0 && !strcmp(j->s + j->n[c].key, key)) return c;
    return -1;
}

int a380x_json_path(const A380XJson *j, int node, const char *dotted)
{
    char part[64];
    while (dotted && *dotted && node >= 0) {
        size_t n = strcspn(dotted, ".");
        if (n >= sizeof part) return -1;
        memcpy(part, dotted, n);
        part[n] = 0;
        node = a380x_json_get(j, node, part);
        dotted += n + (dotted[n] == '.');
    }
    return node;
}

int a380x_json_items(const A380XJson *j, int node)
{
    if (!j || node < 0 || node >= j->count) return 0;
    if (j->n[node].type == A380X_JSON_ARR) return j->n[node].count;
    return j->n[node].type == A380X_JSON_OBJ ? 1 : 0;
}

int a380x_json_item(const A380XJson *j, int node, int i)
{
    int c;
    if (!j || node < 0 || node >= j->count || i < 0) return -1;
    if (j->n[node].type == A380X_JSON_OBJ) return i == 0 ? node : -1;
    if (j->n[node].type != A380X_JSON_ARR) return -1;
    for (c = j->n[node].first; c >= 0 && i > 0; c = j->n[c].next) --i;
    return c;
}

const char *a380x_json_str(const A380XJson *j, int node)
{
    if (!j || node < 0 || node >= j->count || j->n[node].type != A380X_JSON_STR) return "";
    return j->s + j->n[node].str;
}

double a380x_json_num(const A380XJson *j, int node, double fallback)
{
    const char *s;
    char *end;
    double v;
    if (!j || node < 0 || node >= j->count) return fallback;
    if (j->n[node].type == A380X_JSON_NUM) return j->n[node].num;
    if (j->n[node].type != A380X_JSON_STR) return fallback;
    s = j->s + j->n[node].str;
    v = strtod(s, &end);
    return end != s && *end == 0 ? v : fallback;
}
