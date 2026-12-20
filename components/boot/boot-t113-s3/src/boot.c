/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * Allwinner T113-S3 (MangoPi MQ-Dual) board glue for the ARMv7-A microkernel.
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"

#define T113_RAM_BASE 0x40000000UL
#define T113_RAM_SIZE 0x08000000UL /* 128 MiB DDR3 */
#define T113_MMIO_BASE 0x02000000UL
#define T113_MMIO_SIZE 0x03000000UL /* PIO/CCU/timer/GIC/SDMMC/USB */
#define T113_R_CPUCFG_MMIO_BASE 0x07000000UL
#define T113_R_CPUCFG_MMIO_SIZE 0x00100000UL
#define T113_CPUX_MMIO_BASE 0x09000000UL
#define T113_CPUX_MMIO_SIZE 0x00100000UL

#define T113_PIO_BASE 0x02000000UL
#define T113_CCU_BASE 0x02001000UL
#define T113_UART_BASE 0x02500000UL /* UART0, GIC SPI 2 -> INTID 34 */
#define T113_UART_CLOCK 24000000UL
#define T113_GICD_BASE 0x03021000UL
#define T113_GICC_BASE 0x03022000UL
#define T113_TIMER_IRQ 27U /* GIC PPI 11: virtual timer (CNTV) */
#define T113_UART_IRQ 34U
#define T113_CNTFRQ_DEFAULT 24000000UL
#define T113_CPUS 2U

/* R528/T113 CPUX / R_CPUCFG secondary-core bring-up (see Linux/U-Boot PSCI). */
#define T113_CPUCFG_BASE 0x09010000UL
#define T113_R_CPUCFG_BASE 0x07000400UL
#define T113_CPU_SOFT_ENTRY (T113_R_CPUCFG_BASE + 0x1C8UL)
#define T113_CPU_RST_CTRL (T113_CPUCFG_BASE + 0x0000UL)
#define T113_CPU_CTRL_REG0 (T113_CPUCFG_BASE + 0x0010UL)

/* PIO bank stride is 0x30; CFG0/PUL0 live at the start of each bank. */
#define T113_PIO_BANK(bank) (T113_PIO_BASE + (unsigned long)(bank) * 0x30UL)
#define T113_PIO_CFG0(bank) (T113_PIO_BANK(bank) + 0x00UL)
#define T113_PIO_PUL0(bank) (T113_PIO_BANK(bank) + 0x24UL)
#define T113_PIO_PUL1(bank) (T113_PIO_BANK(bank) + 0x28UL)

/* CCU gate/reset registers (1 = pass / deassert reset). */
#define T113_CCU_MMC_BGR (T113_CCU_BASE + 0x84CUL)
#define T113_CCU_UART_BGR (T113_CCU_BASE + 0x90CUL)

extern char __kernel_end[];

static oa_mem_region_t g_memmap[2];
static oa_mem_region_t g_mmu_regions[4];

static inline unsigned int t113_rd(unsigned long addr) {
    return *(volatile unsigned int *)addr;
}

static inline void t113_wr(unsigned long addr, unsigned int value) {
    *(volatile unsigned int *)addr = value;
}

static void t113_iomux_init(void) {
    /* UART0: PE2 TX, PE3 RX = function 6 (UART0). */
    unsigned long pe_cfg0 = T113_PIO_CFG0(4); /* bank E */
    unsigned int val = t113_rd(pe_cfg0);
    val &= ~(0xFFu << 8);
    val |= 0x66u << 8;
    t113_wr(pe_cfg0, val);

    /* SDMMC0: PF0..PF5 = function 2 (SMHC0), pull-up. */
    unsigned long pf_cfg0 = T113_PIO_CFG0(5); /* bank F */
    val = t113_rd(pf_cfg0);
    val &= ~0x00FFFFFFu;
    val |= 0x00222222u;
    t113_wr(pf_cfg0, val);

    unsigned long pf_pul0 = T113_PIO_PUL0(5);
    unsigned long pf_pul1 = T113_PIO_PUL1(5);
    val = t113_rd(pf_pul0);
    /* PF0..PF7 use pull register 0 (2 bits per pin); pull-up = 1. */
    val &= ~0x0000FFFFu;
    val |= 0x00005555u;
    t113_wr(pf_pul0, val);
    (void)pf_pul1;

    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
}

static void t113_clock_init(void) {
    /* Ungate and deassert reset for UART0 and SMHC0. */
    t113_wr(T113_CCU_UART_BGR, t113_rd(T113_CCU_UART_BGR) | (1u << 0) | (1u << 16));
    t113_wr(T113_CCU_MMC_BGR, t113_rd(T113_CCU_MMC_BGR) | (1u << 0) | (1u << 16));

    /* Make sure CNTFRQ is programmed for the ARM generic timer. */
    unsigned int freq = 0;
    __asm__ volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(freq));
    if (freq == 0) {
        freq = (unsigned int)T113_CNTFRQ_DEFAULT;
        __asm__ volatile("mcr p15, 0, %0, c14, c0, 0" :: "r"(freq));
    }
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
}

int oa_board_init(void) {
    t113_iomux_init();
    t113_clock_init();
    return 0;
}

/*
 * Platform hook for smp-armv7a: release CPU1 from reset at `entry`.
 * T113 keeps both cores powered after reset and uses the CPUX reset bit
 * plus the R_CPUCFG soft-entry register to start CPU1, mirroring the
 * upstream sunxi R528 PSCI CPU_ON sequence.
 */
int oa_smp_platform_start_cpu(unsigned int cpu, void *entry) {
    if (!entry || cpu == 0 || cpu >= T113_CPUS) {
        return -22;
    }
    unsigned int bit = 1u << cpu;
    t113_wr(T113_CPU_SOFT_ENTRY, (unsigned int)(unsigned long)entry);
    t113_wr(T113_CPU_RST_CTRL, t113_rd(T113_CPU_RST_CTRL) & ~bit);
    t113_wr(T113_CPU_CTRL_REG0, t113_rd(T113_CPU_CTRL_REG0) & ~bit);
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    t113_wr(T113_CPU_RST_CTRL, t113_rd(T113_CPU_RST_CTRL) | bit);
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    return 0;
}

void boot_main(void) {
    /* Configure pinmux before the first console write: the firmware console
     * must work even if U-Boot's debug UART pinmux was not enabled. */
    t113_iomux_init();
    t113_clock_init();

    oa_boot_info_t info = {0};
    unsigned long kernel_end = ((unsigned long)__kernel_end + 15UL) & ~15UL;
    if (kernel_end <= T113_RAM_BASE ||
        kernel_end >= T113_RAM_BASE + T113_RAM_SIZE) {
        kernel_end = T113_RAM_BASE + 0x02400000UL;
    }

    g_memmap[0].base = T113_RAM_BASE;
    g_memmap[0].size = kernel_end - T113_RAM_BASE;
    g_memmap[0].type = OA_MEM_RESERVED;
    g_memmap[1].base = kernel_end;
    g_memmap[1].size = T113_RAM_BASE + T113_RAM_SIZE - kernel_end;
    g_memmap[1].type = OA_MEM_USABLE;

    g_mmu_regions[0].base = T113_RAM_BASE;
    g_mmu_regions[0].size = T113_RAM_SIZE;
    g_mmu_regions[0].type = OA_MEM_USABLE;
    g_mmu_regions[1].base = T113_MMIO_BASE;
    g_mmu_regions[1].size = T113_MMIO_SIZE;
    g_mmu_regions[1].type = OA_MEM_MMIO;
    g_mmu_regions[2].base = T113_R_CPUCFG_MMIO_BASE;
    g_mmu_regions[2].size = T113_R_CPUCFG_MMIO_SIZE;
    g_mmu_regions[2].type = OA_MEM_MMIO;
    g_mmu_regions[3].base = T113_CPUX_MMIO_BASE;
    g_mmu_regions[3].size = T113_CPUX_MMIO_SIZE;
    g_mmu_regions[3].type = OA_MEM_MMIO;

    info.ram_base = T113_RAM_BASE;
    info.ram_size = T113_RAM_SIZE;
    info.platform_id = 0x1859; /* Allwinner T113-S3 / R528 */
    info.memmap.regions = g_memmap;
    info.memmap.count = 2;
    info.mmu_map.regions = g_mmu_regions;
    info.mmu_map.count = 4;
    info.uart_base = T113_UART_BASE;
    info.uart_clock = T113_UART_CLOCK;
    info.gicd_base = T113_GICD_BASE;
    info.gicc_base = T113_GICC_BASE;
    info.timer_irq = T113_TIMER_IRQ;
    info.uart_irq = T113_UART_IRQ;
    info.psci_smc = 0;
    info.mpidr_shift = 0;
    info.smp_start_cpus = T113_CPUS;

    serial_init_with_base(info.uart_base, info.uart_clock);
    unsigned long freq = 0;
    __asm__ volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(freq));
    if (freq == 0) {
        freq = T113_CNTFRQ_DEFAULT;
    }
    oa_boot_banner(info.ram_size, freq);
    serial_puts("platform t113-s3\n");
    kernel_main(&info);
}
