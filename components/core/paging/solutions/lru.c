/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

/*
 * lru.c -- LRU default implementation of vm.paging.v1.
 * Reuses the same ABI/helper surface as src/vm.c so the teaching sim and
 * the kernel can share one component.
 */
#include "vm.h"

static oa_vm_t g_vm;
static int g_evict = 1;

void vm_init(int frames) {
    g_vm.n_frames = frames > OA_MAX_FRAMES ? OA_MAX_FRAMES : frames;
    if (g_vm.n_frames < 1) {
        g_vm.n_frames = 1;
    }
    g_evict = 1;
    for (int i = 0; i < g_vm.n_frames; i++) {
        g_vm.frames[i].owner = 0;
        g_vm.frames[i].page = OA_NO_PAGE;
        g_vm.frames[i].last_used = -1;
        g_vm.frames[i].referenced = 0;
    }
}

void vm_set_eviction(int enabled) {
    g_evict = enabled != 0;
}

void vm_release_frame(int frame) {
    if (frame < 0 || frame >= g_vm.n_frames) {
        return;
    }
    g_vm.frames[frame].owner = 0;
    g_vm.frames[frame].page = OA_NO_PAGE;
    g_vm.frames[frame].last_used = -1;
    g_vm.frames[frame].referenced = 0;
}

static int find_frame(unsigned long owner, int page) {
    for (int i = 0; i < g_vm.n_frames; i++) {
        if (g_vm.frames[i].owner == owner && g_vm.frames[i].page == page) {
            return i;
        }
    }
    return -1;
}

static int map_page(unsigned long owner, int page, int now) {
    int frame = find_frame(owner, page);
    if (frame >= 0) {
        g_vm.frames[frame].last_used = now;
        g_vm.frames[frame].referenced = 1;
        return frame;
    }

    int victim = -1;
    for (int i = 0; i < g_vm.n_frames; i++) {
        if (g_vm.frames[i].page == OA_NO_PAGE) {
            victim = i;
            break;
        }
    }
    if (victim < 0) {
        if (!g_evict) {
            return -1;
        }
        victim = 0;
        for (int i = 1; i < g_vm.n_frames; i++) {
            if (g_vm.frames[i].last_used < g_vm.frames[victim].last_used) {
                victim = i;
            }
        }
    }

    g_vm.frames[victim].owner = owner;
    g_vm.frames[victim].page = page;
    g_vm.frames[victim].last_used = now;
    g_vm.frames[victim].referenced = 1;
    return victim;
}

int vm_handle_page_fault(oa_fault_t *fault) {
    if (!fault) {
        return -22;
    }
    return map_page(fault->owner, (int)(fault->vaddr >> 12), fault->now);
}

void vm_on_access(unsigned long owner, unsigned long vaddr, int now) {
    int frame = find_frame(owner, (int)(vaddr >> 12));
    if (frame >= 0) {
        g_vm.frames[frame].last_used = now;
        g_vm.frames[frame].referenced = 1;
    }
}

int paging_sim_access(int page, int now) {
    if (find_frame(0, page) >= 0) {
        map_page(0, page, now);
        return 1;
    }
    map_page(0, page, now);
    return 0;
}
