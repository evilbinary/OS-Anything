/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 *
 * vm.c -- FIFO baseline for vm.paging.v1.  Dirty frames are never evicted;
 * eviction only reuses clean frames.  The caller can consume the victim
 * through vm_take_evicted() and unmap it from its address space.
 */
#include "vm.h"

static oa_vm_t g_vm;
static int next_frame;
static int g_evict = 1;
static unsigned long g_victim_owner;
static int g_victim_page;
static int g_has_victim;

static void reset_frame(oa_frame_t *frame) {
    frame->owner = 0;
    frame->page = OA_NO_PAGE;
    frame->last_used = -1;
    frame->referenced = 0;
    frame->dirty = 0;
}

void vm_init(int frames) {
    g_vm.n_frames = frames > OA_MAX_FRAMES ? OA_MAX_FRAMES : frames;
    if (g_vm.n_frames < 1) {
        g_vm.n_frames = 1;
    }
    next_frame = 0;
    g_evict = 1;
    g_has_victim = 0;
    for (int i = 0; i < g_vm.n_frames; i++) {
        reset_frame(&g_vm.frames[i]);
    }
}

void vm_set_eviction(int enabled) {
    g_evict = enabled != 0;
}

void vm_release_frame(int frame) {
    if (frame < 0 || frame >= g_vm.n_frames) {
        return;
    }
    reset_frame(&g_vm.frames[frame]);
}

static int find_frame(unsigned long owner, int page) {
    for (int i = 0; i < g_vm.n_frames; i++) {
        if (g_vm.frames[i].owner == owner && g_vm.frames[i].page == page) {
            return i;
        }
    }
    return -1;
}

static int choose_frame(void) {
    for (int i = 0; i < g_vm.n_frames; i++) {
        int index = (next_frame + i) % g_vm.n_frames;
        if (g_vm.frames[index].page == OA_NO_PAGE) {
            next_frame = (index + 1) % g_vm.n_frames;
            return index;
        }
    }
    if (!g_evict) {
        return -1;
    }
    for (int i = 0; i < g_vm.n_frames; i++) {
        int index = (next_frame + i) % g_vm.n_frames;
        if (!g_vm.frames[index].dirty) {
            next_frame = (index + 1) % g_vm.n_frames;
            return index;
        }
    }
    return -1;
}

static int map_page(unsigned long owner, int page, int now, int write) {
    int frame = find_frame(owner, page);
    if (frame >= 0) {
        g_vm.frames[frame].last_used = now;
        g_vm.frames[frame].referenced = 1;
        if (write) {
            g_vm.frames[frame].dirty = 1;
        }
        return frame;
    }

    frame = choose_frame();
    if (frame < 0) {
        return -1;
    }
    if (g_vm.frames[frame].page != OA_NO_PAGE) {
        g_victim_owner = g_vm.frames[frame].owner;
        g_victim_page = g_vm.frames[frame].page;
        g_has_victim = 1;
    }
    g_vm.frames[frame].owner = owner;
    g_vm.frames[frame].page = page;
    g_vm.frames[frame].last_used = now;
    g_vm.frames[frame].referenced = 1;
    g_vm.frames[frame].dirty = write != 0;
    return frame;
}

int vm_handle_page_fault(oa_fault_t *fault) {
    if (!fault) {
        return -22;
    }
    return map_page(fault->owner, (int)(fault->vaddr >> 12), fault->now,
                    fault->write);
}

void vm_on_access(unsigned long owner, unsigned long vaddr, int now) {
    int frame = find_frame(owner, (int)(vaddr >> 12));
    if (frame >= 0) {
        g_vm.frames[frame].last_used = now;
        g_vm.frames[frame].referenced = 1;
    }
}

int vm_take_evicted(unsigned long *owner, unsigned long *vaddr) {
    if (!g_has_victim) {
        return 0;
    }
    if (owner) {
        *owner = g_victim_owner;
    }
    if (vaddr) {
        *vaddr = (unsigned long)g_victim_page << 12;
    }
    g_has_victim = 0;
    return 1;
}

int paging_sim_access(int page, int now) {
    if (find_frame(0, page) >= 0) {
        map_page(0, page, now, 0);
        return 1;
    }
    map_page(0, page, now, 0);
    return 0;
}
