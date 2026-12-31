/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#ifndef OA_KERNEL_H
#define OA_KERNEL_H

#define OA_MEM_USABLE 1
#define OA_MEM_RESERVED 2
#define OA_MEM_MMIO 3
/* Device shared buffer memory (framebuffer/DMA/GPU/NPU): Normal
 * non-cacheable, reserved from the PMM. */
#define OA_MEM_BUFFER 4

typedef struct oa_mem_region {
    unsigned long base;
    unsigned long size;
    unsigned int type;
} oa_mem_region_t;

typedef struct oa_mem_map {
    const oa_mem_region_t *regions;
    unsigned long count;
} oa_mem_map_t;

typedef struct oa_boot_info {
    void *dtb;
    unsigned long dtb_size;
    unsigned long ram_base;
    unsigned long ram_size;
    void *console;
    unsigned long platform_id;
    oa_mem_map_t memmap;
    unsigned long uart_base;
    unsigned long uart_clock;
    unsigned long gicd_base;
    unsigned long gicc_base;
    unsigned int timer_irq;
    unsigned int uart_irq;
    unsigned int psci_smc;
    unsigned int mpidr_shift;
    unsigned int smp_start_cpus;
    oa_mem_map_t mmu_map;
} oa_boot_info_t;

void kernel_main(const oa_boot_info_t *boot) __attribute__((noreturn));

/* Optional board/application hooks implemented by selected components.
 * The kernel provides weak no-op defaults. */
int oa_board_init(void);
int oa_app_start(void);

/* Optional subsystem init hook implemented by selected personality
 * components.  The kernel provides a weak no-op default. */
int oa_subsystem_init(void);

#endif
