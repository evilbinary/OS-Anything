/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * User-mode block provider shim.  block_read/block_write consume the
 * OA_CAP_BLOCK cap from the default runtime.  A real virtio-blk user driver
 * can register that cap later; until then the calls fail cleanly.
 */

#include "runtime.h"
#include "block.h"

static const oa_block_ops_t *g_block_ops;
static void *g_block_ctx;
static int g_ready;

static void block_bind(void) {
    if (g_ready) {
        return;
    }
    g_ready = 1;
    oa_runtime_t *rt = runtime_default();
    if (!rt || !rt->ops || !rt->ops->get_cap) {
        return;
    }
    oa_iface_t cap;
    if (rt->ops->get_cap(rt, OA_CAP_BLOCK, 0, &cap) != OA_OK || !cap.ops) {
        return;
    }
    g_block_ops = (const oa_block_ops_t *)cap.ops;
    g_block_ctx = cap.ctx;
}

int block_read(unsigned long long lba, unsigned int count,
               unsigned char *buf) {
    block_bind();
    if (!g_block_ops || !g_block_ops->read) {
        return -1;
    }
    return g_block_ops->read(g_block_ctx, lba, buf, count);
}

int block_write(unsigned long long lba, unsigned int count,
                const unsigned char *buf) {
    block_bind();
    if (!g_block_ops || !g_block_ops->write) {
        return -1;
    }
    return g_block_ops->write(g_block_ctx, lba, buf, count);
}

int block_init(void) {
    block_bind();
    return g_block_ops ? 0 : -1;
}

unsigned long long block_capacity(void) {
    block_bind();
    if (!g_block_ops) {
        return 0;
    }
    return g_block_ops->sectors;
}

int block_flush(void) {
    return 0;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}
