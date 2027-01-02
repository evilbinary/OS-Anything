/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-01
 */

#ifndef OA_HYP_H
#define OA_HYP_H

typedef unsigned long u64;
typedef unsigned int u32;
typedef unsigned char u8;

#define HYP_UART_BASE 0x09000000UL
#define HYP_RAM_BASE 0x40000000UL
#define HYP_LINUX_LOAD_ADDR 0x40200000UL
#define HYP_LINUX_MEM_BASE 0x40200000UL
#define HYP_LINUX_MEM_SIZE 0x3FE00000UL
#define HYP_DTB_ADDR 0x43F00000UL
#define HYP_INITRD_ADDR 0x44000000UL

typedef struct {
    u64 x[31];
    u64 elr;
    u64 spsr;
} hyp_trap_frame_t;

void hyp_uart_init(void);
void hyp_putc(char c);
void hyp_puts(const char *s);
void hyp_puthex(u64 value);
void hyp_putdec(u64 value);
void hyp_halt(void);
void hyp_qemu_exit(void);

void hyp_vectors_install(void);
void hyp_enter_el1(u64 entry, u64 dtb);

int hyp_fdt_patch(void *dtb);
int hyp_fdt_log_chosen(void *dtb);

void hyp_stage2_init(void);
void hyp_stage2_enable(void);

u64 hyp_psci_handle(u64 fn, u64 a1, u64 a2, u64 a3);

void el2_sync_handler(hyp_trap_frame_t *frame);
void el2_unexpected_handler(hyp_trap_frame_t *frame);

#endif
