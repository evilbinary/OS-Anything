/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "context.h"

#define OA_CONTEXT_MAX 8
#define OA_CONTEXT_FRAME_WORDS 20
#define OA_CONTEXT_FRAME_BYTES (OA_CONTEXT_FRAME_WORDS * 8)

enum {
    CTX_FREE = 0,
    CTX_ROOT = 1,
    CTX_READY = 2,
    CTX_RUNNING = 3,
    CTX_DEAD = 4,
};

struct oa_context {
    unsigned long sp;
    unsigned char *stack;
    unsigned long stack_size;
    int state;
};

static struct oa_context g_pool[OA_CONTEXT_MAX];
static oa_context_t g_current;
static int g_initialized;

extern void oa_context_switch_asm(oa_context_t from, oa_context_t to);
extern void oa_context_trampoline(void);

int context_init(void) {
    if (g_initialized) {
        return OA_CONTEXT_EBUSY;
    }
    for (int i = 0; i < OA_CONTEXT_MAX; i++) {
        g_pool[i].sp = 0;
        g_pool[i].stack = 0;
        g_pool[i].stack_size = 0;
        g_pool[i].state = CTX_FREE;
    }
    g_pool[0].state = CTX_ROOT;
    g_current = &g_pool[0];
    g_initialized = 1;
    return 0;
}

unsigned int context_capacity(void) {
    return OA_CONTEXT_MAX;
}

int context_create(oa_context_entry_t entry,
                   void *arg,
                   void *stack,
                   unsigned long stack_size,
                   unsigned int flags,
                   oa_context_t *out) {
    if (!g_initialized || !entry || !stack || !out) {
        return OA_CONTEXT_EINVAL;
    }
    if (flags != OA_CONTEXT_FLAG_NONE) {
        return OA_CONTEXT_ENOTSUP;
    }
    if (stack_size < 4096 || (((unsigned long)stack) & 15UL) != 0) {
        return OA_CONTEXT_EINVAL;
    }

    int slot = -1;
    for (int i = 1; i < OA_CONTEXT_MAX; i++) {
        if (g_pool[i].state == CTX_FREE) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return OA_CONTEXT_ENOSPC;
    }

    unsigned long top = ((unsigned long)stack + stack_size) & ~15UL;
    unsigned long *frame = (unsigned long *)(top - OA_CONTEXT_FRAME_BYTES);
    for (int i = 0; i < OA_CONTEXT_FRAME_WORDS; i++) {
        frame[i] = 0;
    }

    /* Restore path: x19=entry, x20=arg, x30=trampoline. */
    frame[0] = (unsigned long)entry;
    frame[1] = (unsigned long)arg;
    frame[11] = (unsigned long)oa_context_trampoline;

    g_pool[slot].sp = (unsigned long)frame;
    g_pool[slot].stack = (unsigned char *)stack;
    g_pool[slot].stack_size = stack_size;
    g_pool[slot].state = CTX_READY;
    *out = &g_pool[slot];
    return 0;
}

void context_switch(oa_context_t next) {
    if (!g_initialized || !next || next->state == CTX_FREE || next == g_current) {
        return;
    }
    oa_context_t prev = g_current;
    if (prev->state == CTX_RUNNING) {
        prev->state = CTX_READY;
    }
    next->state = CTX_RUNNING;
    g_current = next;
    oa_context_switch_asm(prev, next);
}

oa_context_t context_current(void) {
    return g_current;
}

int context_destroy(oa_context_t ctx) {
    if (!ctx || ctx == g_current || ctx->state == CTX_ROOT) {
        return OA_CONTEXT_EBUSY;
    }
    if (ctx->state == CTX_FREE) {
        return OA_CONTEXT_EINVAL;
    }
    ctx->state = CTX_FREE;
    ctx->sp = 0;
    return 0;
}

unsigned long context_caps(void) {
    return 0;
}

unsigned long context_stack_peak(oa_context_t ctx) {
    (void)ctx;
    return 0;
}
