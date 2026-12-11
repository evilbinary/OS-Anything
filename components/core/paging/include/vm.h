/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_VM_H
#define OA_VM_H

#define OA_MAX_FRAMES 64
#define OA_NO_PAGE (-1)

typedef struct {
    int page;
    int last_used;
    int referenced;
} oa_frame_t;

typedef struct {
    int n_pages;
    int n_frames;
    oa_frame_t frames[OA_MAX_FRAMES];
} oa_vm_t;

void vm_init(oa_vm_t *vm, int n_pages, int n_frames);
int  vm_access(oa_vm_t *vm, int page, int now);

#endif
