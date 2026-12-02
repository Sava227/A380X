/* SPDX-License-Identifier: GPL-3.0-or-later
 * Minimal JSON reader (XPLM-free): parses a whole document into a node array for read-only lookups.
 * Used for the SimBrief OFP (a380x_simbrief.c). Strings are decoded (escapes, \uXXXX to UTF-8).
 * Node 0 is the root. Lookups return node indices, -1 when absent; accessors tolerate -1.
 */
#ifndef A380X_JSON_H
#define A380X_JSON_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { A380X_JSON_NULL, A380X_JSON_BOOL, A380X_JSON_NUM, A380X_JSON_STR, A380X_JSON_ARR, A380X_JSON_OBJ } A380XJsonType;

typedef struct {
    int    type;
    int    key;             /* offset of the member name in A380XJson.s, -1 for array items / root */
    int    str;             /* offset of the decoded string (STR), -1 otherwise */
    double num;             /* NUM value, BOOL 0/1 */
    int    first, next;     /* first child / next sibling, -1 */
    int    count;           /* children (ARR / OBJ) */
} A380XJsonNode;

typedef struct {
    A380XJsonNode *n;
    int count, cap;
    char *s;
    size_t slen, scap;
} A380XJson;

/* 1 = parsed (free with a380x_json_free even on failure). */
int  a380x_json_parse(A380XJson *j, const char *text, size_t len);
void a380x_json_free(A380XJson *j);

int a380x_json_get(const A380XJson *j, int node, const char *key);        /* object member */
int a380x_json_path(const A380XJson *j, int node, const char *dotted);    /* "general.initial_altitude" */
/* List items: an array's elements, or a lone object treated as a one-item list (SimBrief writes a single
 * alternate / fix / wind level as an object). */
int a380x_json_items(const A380XJson *j, int node);
int a380x_json_item(const A380XJson *j, int node, int i);
const char *a380x_json_str(const A380XJson *j, int node);                 /* "" unless a string */
double a380x_json_num(const A380XJson *j, int node, double fallback);     /* number or numeric string */

#ifdef __cplusplus
}
#endif

#endif
