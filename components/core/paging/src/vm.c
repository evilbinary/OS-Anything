/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

/*
 * vm.c -- 这是你要改的文件。
 *
 * 当前实现：FIFO。
 *   每个缺页都换到下一个帧，不管这个页最近有没有被访问。
 *
 * 它能让程序继续跑，但在 hot/cold 负载下会把热页换出去，
 * fault_rate 会很难看。
 */
#include "vm.h"

static int next_frame;

void vm_init(oa_vm_t *vm, int n_pages, int n_frames) {
    vm->n_pages = n_pages;
    vm->n_frames = n_frames > OA_MAX_FRAMES ? OA_MAX_FRAMES : n_frames;
    next_frame = 0;
    for (int i = 0; i < vm->n_frames; i++) {
        vm->frames[i].page = OA_NO_PAGE;
        vm->frames[i].last_used = -1;
        vm->frames[i].referenced = 0;
    }
}

int vm_access(oa_vm_t *vm, int page, int now) {
    for (int i = 0; i < vm->n_frames; i++) {
        if (vm->frames[i].page == page) {
            vm->frames[i].referenced = 1;
            vm->frames[i].last_used = now;
            return 1;
        }
    }

    int f = next_frame;
    next_frame = (next_frame + 1) % vm->n_frames;
    vm->frames[f].page = page;
    vm->frames[f].last_used = now;
    vm->frames[f].referenced = 1;
    return 0;
}
