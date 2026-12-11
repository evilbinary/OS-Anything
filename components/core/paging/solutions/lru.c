/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "vm.h"

void vm_init(oa_vm_t *vm, int n_pages, int n_frames) {
    vm->n_pages = n_pages;
    vm->n_frames = n_frames > OA_MAX_FRAMES ? OA_MAX_FRAMES : n_frames;
    for (int i = 0; i < vm->n_frames; i++) {
        vm->frames[i].page = OA_NO_PAGE;
        vm->frames[i].last_used = -1;
        vm->frames[i].referenced = 0;
    }
}

int vm_access(oa_vm_t *vm, int page, int now) {
    for (int i = 0; i < vm->n_frames; i++) {
        if (vm->frames[i].page == page) {
            vm->frames[i].last_used = now;
            vm->frames[i].referenced = 1;
            return 1;
        }
    }

    int victim = -1;
    for (int i = 0; i < vm->n_frames; i++) {
        if (vm->frames[i].page == OA_NO_PAGE) {
            victim = i;
            break;
        }
    }

    if (victim < 0) {
        victim = 0;
        for (int i = 1; i < vm->n_frames; i++) {
            if (vm->frames[i].last_used < vm->frames[victim].last_used) {
                victim = i;
            }
        }
    }

    vm->frames[victim].page = page;
    vm->frames[victim].last_used = now;
    vm->frames[victim].referenced = 1;
    return 0;
}
