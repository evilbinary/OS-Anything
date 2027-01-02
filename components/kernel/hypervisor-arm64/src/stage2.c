/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * Minimal stage-2 translation for the QEMU virt AArch64 guest.
 * Memory layout is supplied by the boot component via oa_hyp_boot_info_t.
 */

#include "hyp.h"

#define S2_DESC_VALID 0x1UL
#define S2_DESC_TABLE 0x3UL
#define S2_DESC_BLOCK 0x1UL
#define S2_AF (1UL << 10)
#define S2_SH_IS (3UL << 8)
#define S2_S2AP_RW (3UL << 6)
#define S2_MEMATTR_NORMAL (0xFUL << 2)
#define S2_MEMATTR_DEVICE (0x0UL << 2)

#define S2_BLOCK_SIZE 0x200000UL
#define S2_BLOCK_MASK (~(S2_BLOCK_SIZE - 1UL))

static u64 s2_l1[512] __attribute__((aligned(4096)));
static u64 s2_l2_low[512] __attribute__((aligned(4096)));
static u64 s2_l2_ram[512] __attribute__((aligned(4096)));

static u64 hyp_phys_addr(const void *ptr) {
    return (u64)(unsigned long)ptr;
}

void hyp_stage2_init(const oa_hyp_boot_info_t *info) {
    u64 i;
    u64 low_desc = S2_AF | S2_S2AP_RW | S2_MEMATTR_DEVICE | S2_DESC_BLOCK;
    u64 ram_desc = S2_AF | S2_SH_IS | S2_S2AP_RW | S2_MEMATTR_NORMAL | S2_DESC_BLOCK;
    u64 ram_base = info->ram_base;
    u64 guest_base = info->linux_mem_base;
    u64 guest_end = info->linux_mem_base + info->linux_mem_size;

    for (i = 0; i < 512; i++) {
        s2_l1[i] = 0;
        s2_l2_low[i] = 0;
        s2_l2_ram[i] = 0;
    }

    /* Low 1 GiB: device MMIO (QEMU virt UART/GIC/virtio). */
    for (i = 0; i < 512; i++) {
        s2_l2_low[i] = (i * S2_BLOCK_SIZE) | low_desc;
    }

    /* 1 GiB window starting at ram_base: guest RAM, hypervisor area unmapped. */
    for (i = 0; i < 512; i++) {
        u64 pa = ram_base + i * S2_BLOCK_SIZE;
        if (pa < guest_base || pa >= guest_end) {
            s2_l2_ram[i] = 0;
        } else {
            s2_l2_ram[i] = (pa & S2_BLOCK_MASK) | ram_desc;
        }
    }

    s2_l1[0] = (hyp_phys_addr(s2_l2_low) & ~0xFFFUL) | S2_DESC_TABLE;
    s2_l1[(ram_base >> 30) & 0x1FFUL] =
        (hyp_phys_addr(s2_l2_ram) & ~0xFFFUL) | S2_DESC_TABLE;
}

void hyp_stage2_enable(void) {
    u64 vtcr;
    u64 vttbr;
    u64 hcr;

    /*
     * T0SZ=25 (39-bit IPA, 512 GiB), SL0=1 (level 1), IRGN0/ORGN0=WB,
     * SH0=inner-shareable, TG0=4KiB, PS=40-bit, bit31 RES1.
     */
    vtcr = (25UL << 0) | (1UL << 6) | (1UL << 8) | (1UL << 10) |
           (3UL << 12) | (0UL << 14) | (2UL << 16) | (1UL << 31);
    vttbr = (hyp_phys_addr(s2_l1) & ~0xFFFUL) | (1UL << 48);

    __asm__ volatile(
        "dsb ishst\n"
        "msr vtcr_el2, %0\n"
        "msr vttbr_el2, %1\n"
        "isb\n"
        :
        : "r"(vtcr), "r"(vttbr)
        : "memory");

    /* HCR_EL2: RW=1, VM=1, TSC=1; E2H=0, IMO/FMO=0 (physical IRQ/FIQ to EL1). */
    hcr = (1UL << 31) | (1UL << 0) | (1UL << 19);
    __asm__ volatile(
        "msr hcr_el2, %0\n"
        "isb\n"
        "tlbi vmalls12e1is\n"
        "dsb ish\n"
        "isb\n"
        :
        : "r"(hcr)
        : "memory");
}
