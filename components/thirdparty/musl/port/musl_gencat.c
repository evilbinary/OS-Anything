/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * Minimal gencat-compatible message catalog writer used by our system()
 * compatibility shim when a test invokes gencat without a shell toolchain.
 * Produces the same big-endian catalog layout consumed by upstream musl
 * catopen/catgets/catclose.
 */

#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "musl_internal.h"

#define OA_GENCAT_MAX_SETS 64
#define OA_GENCAT_MAX_MSGS 512
#define OA_GENCAT_MAX_TEXT 65536UL

typedef struct {
    int set;
    int id;
    const char *text;
    unsigned long len;
} oa_gencat_msg_t;

static void put_be32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static int parse_int(const char **pp, int *out) {
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    int neg = 0;
    if (*p == '-') {
        neg = 1;
        p++;
    }
    if (*p < '0' || *p > '9') {
        return -1;
    }
    long v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        if (v > 100000000L) {
            return -1;
        }
        p++;
    }
    *pp = p;
    *out = neg ? -(int)v : (int)v;
    return 0;
}

static int append_set(int *sets, int *nsets, int id) {
    for (int i = 0; i < *nsets; i++) {
        if (sets[i] == id) {
            return 0;
        }
    }
    if (*nsets >= OA_GENCAT_MAX_SETS) {
        return -1;
    }
    sets[(*nsets)++] = id;
    return 0;
}

static int parse_catalog(char *buf, unsigned long len,
                         oa_gencat_msg_t *msgs, int *nmsgs,
                         int *sets, int *nsets) {
    int curset = -1;
    char *p = buf;
    char *end = buf + len;
    while (p < end) {
        char *line = p;
        while (p < end && *p != '\n') {
            p++;
        }
        if (p < end) {
            *p++ = 0;
        }
        unsigned long ll = strlen(line);
        while (ll > 0 && line[ll - 1] == '\r') {
            line[--ll] = 0;
        }
        char *q = line;
        while (*q == ' ' || *q == '\t') {
            q++;
        }
        if (*q == '$') {
            if (strncmp(q, "$set", 4) == 0) {
                const char *r = q + 4;
                int id = 0;
                if (parse_int(&r, &id) == 0) {
                    curset = id;
                    (void)append_set(sets, nsets, id);
                }
            }
            continue;
        }
        if (curset < 0 || *q < '0' || *q > '9') {
            continue;
        }
        const char *r = q;
        int id = 0;
        if (parse_int(&r, &id) != 0) {
            continue;
        }
        while (*r == ' ' || *r == '\t') {
            r++;
        }
        if (*nmsgs >= OA_GENCAT_MAX_MSGS) {
            return -1;
        }
        msgs[*nmsgs].set = curset;
        msgs[*nmsgs].id = id;
        msgs[*nmsgs].text = r;
        msgs[*nmsgs].len = strlen(r);
        (*nmsgs)++;
    }
    return 0;
}

static void sort_sets(int *sets, int nsets) {
    for (int i = 1; i < nsets; i++) {
        int v = sets[i];
        int j = i - 1;
        while (j >= 0 && sets[j] > v) {
            sets[j + 1] = sets[j];
            j--;
        }
        sets[j + 1] = v;
    }
}

static int read_all(int fd, char **out, unsigned long *out_len) {
    unsigned long cap = OA_GENCAT_MAX_TEXT;
    unsigned long len = 0;
    char *buf = malloc(cap + 1);
    if (!buf) {
        return -1;
    }
    while (len < cap) {
        long n = read(fd, buf + len, cap - len);
        if (n < 0) {
            free(buf);
            return -1;
        }
        if (n == 0) {
            break;
        }
        len += (unsigned long)n;
    }
    buf[len] = 0;
    *out = buf;
    *out_len = len;
    return 0;
}

static int write_all(int fd, const unsigned char *buf, unsigned long len) {
    unsigned long written = 0;
    while (written < len) {
        long w = write(fd, buf + written, len - written);
        if (w <= 0) {
            return -1;
        }
        written += (unsigned long)w;
    }
    return 0;
}

int musl_gencat_build(const char *out, const char *in) {
    int rc = -1;
    int ifd = open(in, O_RDONLY, 0);
    if (ifd < 0) {
        return -1;
    }
    char *buf = 0;
    unsigned long len = 0;
    if (read_all(ifd, &buf, &len) != 0) {
        close(ifd);
        return -1;
    }
    close(ifd);

    oa_gencat_msg_t *msgs = calloc(OA_GENCAT_MAX_MSGS, sizeof(*msgs));
    int *sets = calloc(OA_GENCAT_MAX_SETS, sizeof(*sets));
    int *used = calloc(OA_GENCAT_MAX_MSGS, sizeof(*used));
    int *idx = calloc(OA_GENCAT_MAX_MSGS, sizeof(*idx));
    unsigned char *strings = malloc(OA_GENCAT_MAX_TEXT);
    unsigned char *msg_entries = calloc(OA_GENCAT_MAX_MSGS, 12);
    if (!msgs || !sets || !used || !idx || !strings || !msg_entries) {
        goto out;
    }

    int nsets = 0;
    int nmsgs = 0;
    if (parse_catalog(buf, len, msgs, &nmsgs, sets, &nsets) != 0) {
        goto out;
    }
    sort_sets(sets, nsets);

    int set_ids[OA_GENCAT_MAX_SETS];
    int set_counts[OA_GENCAT_MAX_SETS];
    int set_starts[OA_GENCAT_MAX_SETS];
    unsigned long strings_len = 0;
    unsigned long msg_bytes = 0;
    for (int si = 0; si < nsets; si++) {
        int cnt = 0;
        for (int i = 0; i < nmsgs; i++) {
            if (!used[i] && msgs[i].set == sets[si]) {
                idx[cnt++] = i;
            }
        }
        for (int i = 1; i < cnt; i++) {
            int v = idx[i];
            int j = i - 1;
            while (j >= 0 && msgs[idx[j]].id > msgs[v].id) {
                idx[j + 1] = idx[j];
                j--;
            }
            idx[j + 1] = v;
        }
        set_ids[si] = sets[si];
        set_counts[si] = cnt;
        set_starts[si] = (int)(msg_bytes / 12);
        for (int i = 0; i < cnt; i++) {
            oa_gencat_msg_t *m = &msgs[idx[i]];
            used[idx[i]] = 1;
            if (strings_len + m->len + 1 > OA_GENCAT_MAX_TEXT) {
                goto out;
            }
            unsigned long off = strings_len;
            memcpy(strings + strings_len, m->text, m->len + 1);
            strings_len += m->len + 1;
            put_be32(msg_entries + msg_bytes, (uint32_t)m->id);
            put_be32(msg_entries + msg_bytes + 4, (uint32_t)m->len);
            put_be32(msg_entries + msg_bytes + 8, (uint32_t)off);
            msg_bytes += 12;
        }
    }

    unsigned long sets_bytes = (unsigned long)nsets * 12;
    unsigned long msgs_off = sets_bytes;
    unsigned long strings_off = sets_bytes + msg_bytes;
    unsigned long total = strings_off + strings_len;
    unsigned long out_len = 20 + total;
    unsigned char *outbuf = malloc(out_len);
    if (!outbuf) {
        goto out;
    }
    put_be32(outbuf, 0xff88ff89U);
    put_be32(outbuf + 4, (uint32_t)nsets);
    put_be32(outbuf + 8, (uint32_t)total);
    put_be32(outbuf + 12, (uint32_t)msgs_off);
    put_be32(outbuf + 16, (uint32_t)strings_off);
    unsigned char *sp = outbuf + 20;
    for (int i = 0; i < nsets; i++) {
        put_be32(sp, (uint32_t)set_ids[i]);
        put_be32(sp + 4, (uint32_t)set_counts[i]);
        put_be32(sp + 8, (uint32_t)set_starts[i]);
        sp += 12;
    }
    memcpy(sp, msg_entries, msg_bytes);
    memcpy(sp + msg_bytes, strings, strings_len);

    int ofd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (ofd >= 0) {
        rc = write_all(ofd, outbuf, out_len);
        close(ofd);
    }
    free(outbuf);

out:
    free(msgs);
    free(sets);
    free(used);
    free(idx);
    free(strings);
    free(msg_entries);
    free(buf);
    return rc;
}
