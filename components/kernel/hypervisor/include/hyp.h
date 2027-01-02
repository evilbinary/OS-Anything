/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 */

#ifndef OA_HYP_H
#define OA_HYP_H

#include "hyp_boot.h"
#include "serial.h"
#include "exception_el2.h"
#include "psci.h"
#include "mmu_el2.h"

typedef unsigned long u64;
typedef unsigned int u32;
typedef unsigned char u8;

static inline void hyp_puthex(u64 value) {
    serial_puts("0x");
    serial_puthex(value);
}

static inline void hyp_putdec(u64 value) {
    serial_putu(value);
}

void hyp_halt(void);
void hyp_qemu_exit(void);

#endif
