/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 */

#ifndef OA_HYP_H
#define OA_HYP_H

#include "hyp_boot.h"

typedef unsigned long u64;
typedef unsigned int u32;
typedef unsigned char u8;

typedef struct {
    u64 x[31];
    u64 elr;
    u64 spsr;
} hyp_trap_frame_t;

void hyp_console_init(unsigned long base, unsigned long clock);
void hyp_putc(char c);
void hyp_puts(const char *s);
void hyp_puthex(u64 value);
void hyp_putdec(u64 value);
void hyp_halt(void);
void hyp_qemu_exit(void);

void hyp_vectors_install(void);
void hyp_enter_el1(u64 entry, u64 dtb);

int hyp_fdt_patch(void *dtb, u64 mem_base, u64 mem_size);
int hyp_fdt_log_chosen(void *dtb);

void hyp_stage2_init(const oa_hyp_boot_info_t *info);
void hyp_stage2_enable(void);

u64 hyp_psci_handle(u64 fn, u64 a1, u64 a2, u64 a3);

void el2_sync_handler(hyp_trap_frame_t *frame);
void el2_unexpected_handler(hyp_trap_frame_t *frame);

#endif
