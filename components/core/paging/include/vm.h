/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_VM_H
#define OA_VM_H

#define OA_MAX_FRAMES 1024
#define OA_NO_PAGE (-1)

typedef struct {
    unsigned long owner;
    int page;
    int last_used;
    int referenced;
    int dirty;
} oa_frame_t;

typedef struct {
    unsigned long owner;
    unsigned long vaddr;
    int write;
    int now;
} oa_fault_t;

typedef struct {
    int n_frames;
    oa_frame_t frames[OA_MAX_FRAMES];
} oa_vm_t;

/* vm.paging.v1 ABI */
void vm_init(int frames);
int vm_handle_page_fault(oa_fault_t *fault);
void vm_on_access(unsigned long owner, unsigned long vaddr, int now);
void vm_release_frame(int frame);
void vm_set_eviction(int enabled);
int vm_take_evicted(unsigned long *owner, unsigned long *vaddr);

/* Teaching/sim helper: returns 1 on hit, 0 on fault. */
int paging_sim_access(int page, int now);

#endif
