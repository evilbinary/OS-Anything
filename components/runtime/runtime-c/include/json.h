/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Zero-allocation JSON parser for freestanding C runtimes.
 *
 * The caller supplies the node pool; parsed nodes reference spans inside the
 * immutable input text.  Objects, arrays, strings (including escape
 * decoding), integer numbers, booleans and null are supported.  No malloc,
 * FILE I/O or floating point formatting is required.
 */

#ifndef OA_JSON_H
#define OA_JSON_H

#include <stddef.h>

#define OA_JSON_MAX_DEPTH 16

#define OA_JSON_OK          0
#define OA_JSON_EINVAL     (-1)
#define OA_JSON_ESYNTAX    (-2)
#define OA_JSON_ENOTFOUND  (-3)
#define OA_JSON_ETYPE      (-4)
#define OA_JSON_ENOSPC     (-5)
#define OA_JSON_ERANGE     (-6)

typedef enum oa_json_type {
    OA_JSON_NULL = 0,
    OA_JSON_BOOL,
    OA_JSON_NUMBER,
    OA_JSON_STRING,
    OA_JSON_ARRAY,
    OA_JSON_OBJECT
} oa_json_type_t;

typedef struct oa_json_node {
    oa_json_type_t type;
    const char *ptr;       /* string contents or raw number literal */
    unsigned long len;     /* length of ptr span */
    long long integer;     /* exact integer value when is_integer != 0 */
    int boolean;           /* 0/1 for OA_JSON_BOOL */
    int is_integer;        /* 1 when number has no fraction/exponent and fits */
    int first;             /* first child index, or -1 */
    int next;              /* next sibling index, or -1 */
} oa_json_node_t;

typedef struct oa_json_doc {
    const char *text;
    unsigned long len;
    oa_json_node_t *nodes;
    int capacity;
    int count;
    int root;
} oa_json_doc_t;

/*
 * Parse one complete JSON document into caller-provided nodes.  Returns
 * OA_JSON_OK, or a negative OA_JSON_E* error code.
 */
int oa_json_parse(oa_json_doc_t *doc, oa_json_node_t *nodes, int capacity,
                  const char *text, unsigned long len);

/*
 * Look up an object member or array element.  Return the node index or a
 * negative OA_JSON_E* error code (ENOTFOUND when absent).
 */
int oa_json_object_get(const oa_json_doc_t *doc, int object, const char *key);
int oa_json_array_get(const oa_json_doc_t *doc, int array, int index);

/*
 * Decode a node value.  oa_json_get_string() unescapes the string and always
 * NUL-terminates when out != NULL.  If out == NULL it only reports the
 * decoded length.  out_len may be NULL.
 */
int oa_json_get_string(const oa_json_doc_t *doc, int node, char *out,
                       unsigned long cap, unsigned long *out_len);
int oa_json_get_int(const oa_json_doc_t *doc, int node, long long *out);
int oa_json_get_bool(const oa_json_doc_t *doc, int node, int *out);

#endif /* OA_JSON_H */
