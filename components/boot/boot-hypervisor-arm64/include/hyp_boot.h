/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * Platform boot information passed from the boot component to the EL2
 * hypervisor core. Platform-specific addresses live in the boot component,
 * not in the generic hypervisor monitor.
 */

#ifndef OA_HYP_BOOT_H
#define OA_HYP_BOOT_H

typedef struct {
    unsigned long ram_base;
    unsigned long linux_load_addr;
    unsigned long linux_mem_base;
    unsigned long linux_mem_size;
    unsigned long dtb_addr;
    unsigned long initrd_addr;
    unsigned long uart_base;
    unsigned long uart_clock;
} oa_hyp_boot_info_t;

#endif
