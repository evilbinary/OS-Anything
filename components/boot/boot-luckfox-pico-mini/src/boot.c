/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * Luckfox Pico Mini A (RV1103/RV1106) board glue for the ARMv7-A microkernel.
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"

#define LUCKFOX_RAM_BASE 0x00000000UL
#define LUCKFOX_RAM_SIZE 0x04000000UL /* 64 MiB DDR */
#define LUCKFOX_MMIO_BASE 0xFF000000UL
#define LUCKFOX_MMIO_SIZE 0x01000000UL

#define LUCKFOX_UART_BASE 0xFF4C0000UL /* UART2, GIC SPI 27 -> INTID 59 */
#define LUCKFOX_UART_CLOCK 24000000UL
#define LUCKFOX_GICD_BASE 0xFF1F1000UL
#define LUCKFOX_GICC_BASE 0xFF1F2000UL
#define LUCKFOX_TIMER_IRQ 29U /* GIC PPI 13: secure physical timer */
#define LUCKFOX_UART_IRQ 59U

/* RV1106-format CRU (0xff3a0000) vi_clksel_con[1] / vi_clkgate_con[1]. */
#define LUCKFOX_CRU_VICLKSEL1 (0xFF3A0000UL + 0x14304UL)
#define LUCKFOX_CRU_VICLKGL1 (0xFF3A0000UL + 0x14804UL)
/* GPIO3 IOC iomux registers for SDMMC0 (GPIO3_A1..A7). */
#define LUCKFOX_GPIO3_IOC_A_L (0xFF558000UL + 0x40UL)
#define LUCKFOX_GPIO3_IOC_A_H (0xFF558000UL + 0x44UL)
/* GPIO1 IOC GPIO1_B2/B3 iomux (UART2 M1). */
#define LUCKFOX_GPIO1_IOC_B (0xFF538000UL + 0x08UL)

extern char __kernel_end[];

static oa_mem_region_t g_memmap[2];
static oa_mem_region_t g_mmu_regions[2];

static void luckfox_iomux_init(void) {
    volatile unsigned int *sd_l = (volatile unsigned int *)LUCKFOX_GPIO3_IOC_A_L;
    volatile unsigned int *sd_h = (volatile unsigned int *)LUCKFOX_GPIO3_IOC_A_H;
    volatile unsigned int *uart = (volatile unsigned int *)LUCKFOX_GPIO1_IOC_B;
    /* SDMMC0: DET/D0/D1/D2/D3/CMD/CLK = mux 1 on GPIO3_A1..A7. */
    *sd_l = 0xFFF01110UL;
    *sd_h = 0xFFFF1111UL;
    /* UART2 M1: RX=GPIO1_B3, TX=GPIO1_B2 = mux 2. */
    *uart = 0xFF002200UL;
}

static void luckfox_sdmmc_clock_init(void) {
    volatile unsigned int *gate = (volatile unsigned int *)LUCKFOX_CRU_VICLKGL1;
    volatile unsigned int *sel = (volatile unsigned int *)LUCKFOX_CRU_VICLKSEL1;
    /* Gate bits 11/12/13 are set-to-disable: clear them to ungate
     * CCLK_SRC_SDMMC, HCLK_SDMMC and CLK_SDMMC_DETN_FLT. */
    *gate = 0x00003800UL << 16;
    /* Select 24MHz for CCLK_SRC_SDMMC (SEL bit14=1) and DIV=1 (bits13:8=0). */
    *sel = 0x00004000UL | (0x00007F00UL << 16);
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
}

int oa_board_init(void) {
    luckfox_iomux_init();
    luckfox_sdmmc_clock_init();
    return 0;
}

void boot_main(void) {
    /* Configure pinmux before the first console write: the firmware console
     * must work even if U-Boot's debug UART pinmux was not enabled. */
    luckfox_iomux_init();
    oa_boot_info_t info = {0};
    unsigned long kernel_end = ((unsigned long)__kernel_end + 15UL) & ~15UL;
    if (kernel_end <= LUCKFOX_RAM_BASE ||
        kernel_end >= LUCKFOX_RAM_BASE + LUCKFOX_RAM_SIZE) {
        kernel_end = LUCKFOX_RAM_BASE + 0x02400000UL;
    }

    g_memmap[0].base = LUCKFOX_RAM_BASE;
    g_memmap[0].size = kernel_end - LUCKFOX_RAM_BASE;
    g_memmap[0].type = OA_MEM_RESERVED;
    g_memmap[1].base = kernel_end;
    g_memmap[1].size = LUCKFOX_RAM_BASE + LUCKFOX_RAM_SIZE - kernel_end;
    g_memmap[1].type = OA_MEM_USABLE;

    g_mmu_regions[0].base = LUCKFOX_RAM_BASE;
    g_mmu_regions[0].size = LUCKFOX_RAM_SIZE;
    g_mmu_regions[0].type = OA_MEM_USABLE;
    g_mmu_regions[1].base = LUCKFOX_MMIO_BASE;
    g_mmu_regions[1].size = LUCKFOX_MMIO_SIZE;
    g_mmu_regions[1].type = OA_MEM_MMIO;

    info.ram_base = LUCKFOX_RAM_BASE;
    info.ram_size = LUCKFOX_RAM_SIZE;
    info.platform_id = 0x1103;
    info.memmap.regions = g_memmap;
    info.memmap.count = 2;
    info.mmu_map.regions = g_mmu_regions;
    info.mmu_map.count = 2;
    info.uart_base = LUCKFOX_UART_BASE;
    info.uart_clock = LUCKFOX_UART_CLOCK;
    info.gicd_base = LUCKFOX_GICD_BASE;
    info.gicc_base = LUCKFOX_GICC_BASE;
    info.timer_irq = LUCKFOX_TIMER_IRQ;
    info.uart_irq = LUCKFOX_UART_IRQ;
    info.psci_smc = 0;
    info.mpidr_shift = 0;
    info.smp_start_cpus = 1;

    serial_init_with_base(info.uart_base, info.uart_clock);
    unsigned long freq = 0;
    __asm__ volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(freq));
    oa_boot_banner(info.ram_size, freq);
    serial_puts("platform luckfox-pico-mini\n");
    kernel_main(&info);
}
