/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Small zero-allocation JSON parser shared by kernel/firmware/user code.
 */

#include "json.h"

#include <limits.h>

typedef struct {
    oa_json_doc_t *doc;
    const char *cur;
    const char *end;
    int depth;
} json_parser_t;

typedef struct {
    const char *ptr;
    unsigned long len;
    unsigned long pos;
} json_str_iter_t;

static int json_hex_digit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int json_hex4(const char *p) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        int d = json_hex_digit(p[i]);
        if (d < 0) {
            return -1;
        }
        v = (v << 4) | d;
    }
    return v;
}

static int json_isdigit(char c) {
    return c >= '0' && c <= '9';
}

static void json_skip_ws(json_parser_t *ps) {
    while (ps->cur < ps->end) {
        char c = *ps->cur;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            ps->cur++;
        } else {
            break;
        }
    }
}

static int json_alloc(oa_json_doc_t *doc, oa_json_type_t type) {
    if (doc->count >= doc->capacity) {
        return OA_JSON_ENOSPC;
    }
    int index = doc->count++;
    oa_json_node_t *node = &doc->nodes[index];
    node->type = type;
    node->ptr = 0;
    node->len = 0;
    node->integer = 0;
    node->boolean = 0;
    node->is_integer = 0;
    node->first = -1;
    node->next = -1;
    return index;
}

static int json_parse_value(json_parser_t *ps);

static int json_scan_string(json_parser_t *ps, const char **out_ptr,
                            unsigned long *out_len) {
    if (ps->cur >= ps->end || *ps->cur != '"') {
        return OA_JSON_ESYNTAX;
    }
    ps->cur++;
    const char *start = ps->cur;
    while (ps->cur < ps->end) {
        unsigned char c = (unsigned char)*ps->cur;
        if (c == '"') {
            *out_ptr = start;
            *out_len = (unsigned long)(ps->cur - start);
            ps->cur++;
            return OA_JSON_OK;
        }
        if (c < 0x20) {
            return OA_JSON_ESYNTAX;
        }
        if (c != '\\') {
            ps->cur++;
            continue;
        }
        ps->cur++;
        if (ps->cur >= ps->end) {
            return OA_JSON_ESYNTAX;
        }
        char esc = *ps->cur++;
        if (esc == 'u') {
            if ((unsigned long)(ps->end - ps->cur) < 4) {
                return OA_JSON_ESYNTAX;
            }
            int cp = json_hex4(ps->cur);
            if (cp < 0) {
                return OA_JSON_ESYNTAX;
            }
            ps->cur += 4;
            if (cp >= 0xDC00 && cp <= 0xDFFF) {
                return OA_JSON_ESYNTAX;
            }
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                if ((unsigned long)(ps->end - ps->cur) < 6 ||
                    ps->cur[0] != '\\' || ps->cur[1] != 'u') {
                    return OA_JSON_ESYNTAX;
                }
                int lo = json_hex4(ps->cur + 2);
                if (lo < 0xDC00 || lo > 0xDFFF) {
                    return OA_JSON_ESYNTAX;
                }
                ps->cur += 6;
            }
        } else if (esc != '"' && esc != '\\' && esc != '/' && esc != 'b' &&
                   esc != 'f' && esc != 'n' && esc != 'r' && esc != 't') {
            return OA_JSON_ESYNTAX;
        }
    }
    return OA_JSON_ESYNTAX;
}

static int json_parse_string(json_parser_t *ps) {
    int index = json_alloc(ps->doc, OA_JSON_STRING);
    if (index < 0) {
        return index;
    }
    const char *ptr = 0;
    unsigned long len = 0;
    int rc = json_scan_string(ps, &ptr, &len);
    if (rc != OA_JSON_OK) {
        return rc;
    }
    ps->doc->nodes[index].ptr = ptr;
    ps->doc->nodes[index].len = len;
    return index;
}

static int json_parse_number(json_parser_t *ps) {
    const char *start = ps->cur;
    int negative = 0;
    int has_frac = 0;
    int has_exp = 0;

    if (ps->cur < ps->end && *ps->cur == '-') {
        negative = 1;
        ps->cur++;
    }
    if (ps->cur >= ps->end) {
        return OA_JSON_ESYNTAX;
    }
    if (*ps->cur == '0') {
        ps->cur++;
        if (ps->cur < ps->end && json_isdigit(*ps->cur)) {
            return OA_JSON_ESYNTAX;
        }
    } else if (*ps->cur >= '1' && *ps->cur <= '9') {
        do {
            ps->cur++;
        } while (ps->cur < ps->end && json_isdigit(*ps->cur));
    } else {
        return OA_JSON_ESYNTAX;
    }
    if (ps->cur < ps->end && *ps->cur == '.') {
        has_frac = 1;
        ps->cur++;
        if (ps->cur >= ps->end || !json_isdigit(*ps->cur)) {
            return OA_JSON_ESYNTAX;
        }
        while (ps->cur < ps->end && json_isdigit(*ps->cur)) {
            ps->cur++;
        }
    }
    if (ps->cur < ps->end && (*ps->cur == 'e' || *ps->cur == 'E')) {
        has_exp = 1;
        ps->cur++;
        if (ps->cur < ps->end && (*ps->cur == '+' || *ps->cur == '-')) {
            ps->cur++;
        }
        if (ps->cur >= ps->end || !json_isdigit(*ps->cur)) {
            return OA_JSON_ESYNTAX;
        }
        while (ps->cur < ps->end && json_isdigit(*ps->cur)) {
            ps->cur++;
        }
    }

    int index = json_alloc(ps->doc, OA_JSON_NUMBER);
    if (index < 0) {
        return index;
    }
    oa_json_node_t *node = &ps->doc->nodes[index];
    node->ptr = start;
    node->len = (unsigned long)(ps->cur - start);
    if (!has_frac && !has_exp) {
        const char *p = start + (negative ? 1 : 0);
        unsigned long long limit = negative
            ? (unsigned long long)LLONG_MAX + 1ULL
            : (unsigned long long)LLONG_MAX;
        unsigned long long value = 0;
        int overflow = 0;
        while (p < ps->cur) {
            unsigned digit = (unsigned)(*p++ - '0');
            if (value > (limit - digit) / 10ULL) {
                overflow = 1;
                break;
            }
            value = value * 10ULL + digit;
        }
        if (!overflow) {
            node->is_integer = 1;
            if (negative) {
                node->integer = value == (unsigned long long)LLONG_MAX + 1ULL
                    ? LLONG_MIN : -(long long)value;
            } else {
                node->integer = (long long)value;
            }
        }
    }
    return index;
}

static int json_parse_literal(json_parser_t *ps, const char *word,
                              oa_json_type_t type, int boolean) {
    unsigned long n = 0;
    while (word[n]) {
        if (ps->cur + n >= ps->end || ps->cur[n] != word[n]) {
            return OA_JSON_ESYNTAX;
        }
        n++;
    }
    int index = json_alloc(ps->doc, type);
    if (index < 0) {
        return index;
    }
    oa_json_node_t *node = &ps->doc->nodes[index];
    node->ptr = ps->cur;
    node->len = n;
    node->boolean = boolean;
    ps->cur += n;
    return index;
}

static int json_parse_object(json_parser_t *ps) {
    int object = json_alloc(ps->doc, OA_JSON_OBJECT);
    if (object < 0) {
        return object;
    }
    if (ps->depth >= OA_JSON_MAX_DEPTH) {
        return OA_JSON_ESYNTAX;
    }
    ps->depth++;
    ps->cur++; /* '{' */
    json_skip_ws(ps);
    if (ps->cur < ps->end && *ps->cur == '}') {
        ps->cur++;
        ps->depth--;
        return object;
    }
    int first = -1;
    int last = -1;
    for (;;) {
        json_skip_ws(ps);
        if (ps->cur >= ps->end || *ps->cur != '"') {
            return OA_JSON_ESYNTAX;
        }
        int key = json_parse_string(ps);
        if (key < 0) {
            return key;
        }
        json_skip_ws(ps);
        if (ps->cur >= ps->end || *ps->cur != ':') {
            return OA_JSON_ESYNTAX;
        }
        ps->cur++;
        int value = json_parse_value(ps);
        if (value < 0) {
            return value;
        }
        if (first < 0) {
            first = key;
        } else {
            ps->doc->nodes[last].next = key;
        }
        ps->doc->nodes[key].next = value;
        last = value;

        json_skip_ws(ps);
        if (ps->cur >= ps->end) {
            return OA_JSON_ESYNTAX;
        }
        if (*ps->cur == ',') {
            ps->cur++;
            continue;
        }
        if (*ps->cur == '}') {
            ps->cur++;
            break;
        }
        return OA_JSON_ESYNTAX;
    }
    ps->doc->nodes[object].first = first;
    ps->depth--;
    return object;
}

static int json_parse_array(json_parser_t *ps) {
    int array = json_alloc(ps->doc, OA_JSON_ARRAY);
    if (array < 0) {
        return array;
    }
    if (ps->depth >= OA_JSON_MAX_DEPTH) {
        return OA_JSON_ESYNTAX;
    }
    ps->depth++;
    ps->cur++; /* '[' */
    json_skip_ws(ps);
    if (ps->cur < ps->end && *ps->cur == ']') {
        ps->cur++;
        ps->depth--;
        return array;
    }
    int first = -1;
    int last = -1;
    for (;;) {
        int value = json_parse_value(ps);
        if (value < 0) {
            return value;
        }
        if (first < 0) {
            first = value;
        } else {
            ps->doc->nodes[last].next = value;
        }
        last = value;
        json_skip_ws(ps);
        if (ps->cur >= ps->end) {
            return OA_JSON_ESYNTAX;
        }
        if (*ps->cur == ',') {
            ps->cur++;
            continue;
        }
        if (*ps->cur == ']') {
            ps->cur++;
            break;
        }
        return OA_JSON_ESYNTAX;
    }
    ps->doc->nodes[array].first = first;
    ps->depth--;
    return array;
}

static int json_parse_value(json_parser_t *ps) {
    json_skip_ws(ps);
    if (ps->cur >= ps->end) {
        return OA_JSON_ESYNTAX;
    }
    char c = *ps->cur;
    if (c == '{') {
        return json_parse_object(ps);
    }
    if (c == '[') {
        return json_parse_array(ps);
    }
    if (c == '"') {
        return json_parse_string(ps);
    }
    if (c == 't') {
        return json_parse_literal(ps, "true", OA_JSON_BOOL, 1);
    }
    if (c == 'f') {
        return json_parse_literal(ps, "false", OA_JSON_BOOL, 0);
    }
    if (c == 'n') {
        return json_parse_literal(ps, "null", OA_JSON_NULL, 0);
    }
    if (c == '-' || json_isdigit(c)) {
        return json_parse_number(ps);
    }
    return OA_JSON_ESYNTAX;
}

int oa_json_parse(oa_json_doc_t *doc, oa_json_node_t *nodes, int capacity,
                  const char *text, unsigned long len) {
    if (!doc || !nodes || capacity <= 0 || !text) {
        return OA_JSON_EINVAL;
    }
    doc->text = text;
    doc->len = len;
    doc->nodes = nodes;
    doc->capacity = capacity;
    doc->count = 0;
    doc->root = -1;

    json_parser_t ps;
    ps.doc = doc;
    ps.cur = text;
    ps.end = text + len;
    ps.depth = 0;
    int root = json_parse_value(&ps);
    if (root < 0) {
        return root;
    }
    json_skip_ws(&ps);
    if (ps.cur != ps.end) {
        return OA_JSON_ESYNTAX;
    }
    doc->root = root;
    return OA_JSON_OK;
}

static int json_str_next(json_str_iter_t *it, unsigned int *out_cp) {
    if (it->pos >= it->len) {
        return 0;
    }
    unsigned char c = (unsigned char)it->ptr[it->pos++];
    if (c != '\\') {
        *out_cp = c;
        return 1;
    }
    if (it->pos >= it->len) {
        return -1;
    }
    char esc = it->ptr[it->pos++];
    switch (esc) {
    case '"': *out_cp = '"'; return 1;
    case '\\': *out_cp = '\\'; return 1;
    case '/': *out_cp = '/'; return 1;
    case 'b': *out_cp = '\b'; return 1;
    case 'f': *out_cp = '\f'; return 1;
    case 'n': *out_cp = '\n'; return 1;
    case 'r': *out_cp = '\r'; return 1;
    case 't': *out_cp = '\t'; return 1;
    case 'u': {
        if ((it->len - it->pos) < 4) {
            return -1;
        }
        int cp = json_hex4(it->ptr + it->pos);
        if (cp < 0) {
            return -1;
        }
        it->pos += 4;
        unsigned int value = (unsigned int)cp;
        if (value >= 0xD800 && value <= 0xDBFF) {
            if ((it->len - it->pos) < 6 || it->ptr[it->pos] != '\\' ||
                it->ptr[it->pos + 1] != 'u') {
                return -1;
            }
            int lo = json_hex4(it->ptr + it->pos + 2);
            if (lo < 0xDC00 || lo > 0xDFFF) {
                return -1;
            }
            it->pos += 6;
            value = 0x10000u + (((value - 0xD800u) << 10) |
                                ((unsigned int)lo - 0xDC00u));
        } else if (value >= 0xDC00 && value <= 0xDFFF) {
            return -1;
        }
        *out_cp = value;
        return 1;
    }
    default:
        return -1;
    }
}

static int json_utf8(unsigned int cp, unsigned char out[4]) {
    if (cp < 0x80) {
        out[0] = (unsigned char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (unsigned char)(0xC0 | (cp >> 6));
        out[1] = (unsigned char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (unsigned char)(0xE0 | (cp >> 12));
        out[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (unsigned char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (unsigned char)(0xF0 | (cp >> 18));
    out[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (unsigned char)(0x80 | (cp & 0x3F));
    return 4;
}

static int json_key_equals(const oa_json_node_t *node, const char *key) {
    if (!node || node->type != OA_JSON_STRING || !key) {
        return 0;
    }
    json_str_iter_t it;
    it.ptr = node->ptr;
    it.len = node->len;
    it.pos = 0;
    unsigned long k = 0;
    for (;;) {
        unsigned int cp = 0;
        int rc = json_str_next(&it, &cp);
        if (rc < 0) {
            return 0;
        }
        if (rc == 0) {
            return key[k] == 0;
        }
        unsigned char bytes[4];
        int n = json_utf8(cp, bytes);
        for (int i = 0; i < n; i++) {
            if (key[k] == 0 || (unsigned char)key[k] != bytes[i]) {
                return 0;
            }
            k++;
        }
    }
}

static const oa_json_node_t *json_node(const oa_json_doc_t *doc, int index) {
    if (!doc || !doc->nodes || index < 0 || index >= doc->count) {
        return 0;
    }
    return &doc->nodes[index];
}

int oa_json_object_get(const oa_json_doc_t *doc, int object, const char *key) {
    const oa_json_node_t *obj = json_node(doc, object);
    if (!obj || !key) {
        return OA_JSON_EINVAL;
    }
    if (obj->type != OA_JSON_OBJECT) {
        return OA_JSON_ETYPE;
    }
    int child = obj->first;
    while (child >= 0) {
        const oa_json_node_t *key_node = json_node(doc, child);
        if (!key_node) {
            return OA_JSON_ESYNTAX;
        }
        int value = key_node->next;
        if (value < 0) {
            return OA_JSON_ESYNTAX;
        }
        if (json_key_equals(key_node, key)) {
            return value;
        }
        const oa_json_node_t *value_node = json_node(doc, value);
        if (!value_node) {
            return OA_JSON_ESYNTAX;
        }
        child = value_node->next;
    }
    return OA_JSON_ENOTFOUND;
}

int oa_json_array_get(const oa_json_doc_t *doc, int array, int index) {
    const oa_json_node_t *arr = json_node(doc, array);
    if (!arr || index < 0) {
        return OA_JSON_EINVAL;
    }
    if (arr->type != OA_JSON_ARRAY) {
        return OA_JSON_ETYPE;
    }
    int child = arr->first;
    int i = 0;
    while (child >= 0) {
        if (i == index) {
            return child;
        }
        const oa_json_node_t *node = json_node(doc, child);
        if (!node) {
            return OA_JSON_ESYNTAX;
        }
        child = node->next;
        i++;
    }
    return OA_JSON_ENOTFOUND;
}

int oa_json_get_string(const oa_json_doc_t *doc, int node_index, char *out,
                       unsigned long cap, unsigned long *out_len) {
    const oa_json_node_t *node = json_node(doc, node_index);
    if (!node) {
        return OA_JSON_EINVAL;
    }
    if (node->type != OA_JSON_STRING) {
        return OA_JSON_ETYPE;
    }
    json_str_iter_t it;
    it.ptr = node->ptr;
    it.len = node->len;
    it.pos = 0;
    unsigned long used = 0;
    unsigned long limit = (out && cap > 0) ? cap - 1 : 0;
    int overflow = 0;
    for (;;) {
        unsigned int cp = 0;
        int rc = json_str_next(&it, &cp);
        if (rc < 0) {
            return OA_JSON_ESYNTAX;
        }
        if (rc == 0) {
            break;
        }
        unsigned char bytes[4];
        int n = json_utf8(cp, bytes);
        for (int i = 0; i < n; i++) {
            if (out) {
                if (used < limit) {
                    out[used] = (char)bytes[i];
                } else {
                    overflow = 1;
                }
            }
            used++;
        }
    }
    if (out_len) {
        *out_len = used;
    }
    if (!out) {
        return OA_JSON_OK;
    }
    if (cap == 0 || overflow) {
        if (cap > 0) {
            out[cap - 1] = 0;
        }
        return OA_JSON_ENOSPC;
    }
    out[used] = 0;
    return OA_JSON_OK;
}

int oa_json_get_int(const oa_json_doc_t *doc, int node_index,
                    long long *out) {
    const oa_json_node_t *node = json_node(doc, node_index);
    if (!node || !out) {
        return OA_JSON_EINVAL;
    }
    if (node->type != OA_JSON_NUMBER) {
        return OA_JSON_ETYPE;
    }
    if (!node->is_integer) {
        return OA_JSON_ERANGE;
    }
    *out = node->integer;
    return OA_JSON_OK;
}

int oa_json_get_bool(const oa_json_doc_t *doc, int node_index, int *out) {
    const oa_json_node_t *node = json_node(doc, node_index);
    if (!node || !out) {
        return OA_JSON_EINVAL;
    }
    if (node->type != OA_JSON_BOOL) {
        return OA_JSON_ETYPE;
    }
    *out = node->boolean;
    return OA_JSON_OK;
}
