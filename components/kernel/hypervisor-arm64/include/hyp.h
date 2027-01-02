/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 */

#ifndef OA_HYP_H
#define OA_HYP_H

#include "hyp_boot.h"
#include "console.h"
#include "exception_el2.h"

typedef unsigned long u64;
typedef unsigned int u32;
typedef unsigned char u8;

void hyp_halt(void);
void hyp_qemu_exit(void);

int hyp_fdt_patch(void *dtb, u64 mem_base, u64 mem_size);
int hyp_fdt_log_chosen(void *dtb);

void hyp_stage2_init(const oa_hyp_boot_info_t *info);
void hyp_stage2_enable(void);

u64 hyp_psci_handle(u64 fn, u64 a1, u64 a2, u64 a3);

#endif
