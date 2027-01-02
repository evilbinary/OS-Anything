/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * Architecture-neutral hypervisor core API and arch backend interface.
 */

#ifndef OA_HYP_H
#define OA_HYP_H

#include "hyp_boot.h"
#include "serial.h"

typedef unsigned long u64;
typedef unsigned int u32;
typedef unsigned char u8;

typedef struct hyp_guest_entry {
    unsigned long entry;
    unsigned long dtb;
} hyp_guest_entry_t;

typedef enum hyp_exit_kind {
    HYP_EXIT_HYPERCALL = 0,
    HYP_EXIT_MMIO,
    HYP_EXIT_WFI,
    HYP_EXIT_IRQ,
    HYP_EXIT_FIQ,
    HYP_EXIT_FATAL,
} hyp_exit_kind_t;

typedef struct hyp_exit {
    hyp_exit_kind_t kind;
    unsigned long esr;
    unsigned long far;
    unsigned long hpfar;
    unsigned long elr;
    unsigned long args[4];
    unsigned long ret;
    int advance_pc;
} hyp_exit_t;

typedef struct hyp_arch_ops {
    const char *name;
    int (*init)(const oa_hyp_boot_info_t *info);
    int (*prepare_guest)(const oa_hyp_boot_info_t *info,
                         hyp_guest_entry_t *entry);
    void (*enter_guest)(const hyp_guest_entry_t *entry);
    unsigned long (*hypercall)(unsigned long fn, unsigned long a1,
                               unsigned long a2, unsigned long a3);
    void (*halt)(void);
    void (*power_off)(void);
    void (*reset)(void);
} hyp_arch_ops_t;

static inline void hyp_puthex(u64 value) {
    serial_puts("0x");
    serial_puthex(value);
}

static inline void hyp_putdec(u64 value) {
    serial_putu(value);
}

const hyp_arch_ops_t *hyp_arch_ops(void);
void hyp_handle_exit(hyp_exit_t *exit);
void hypervisor_main(const oa_hyp_boot_info_t *info);

#endif
