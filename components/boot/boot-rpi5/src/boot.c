/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Raspberry Pi 5 / BCM2712 board glue for firmware direct boot.
 * The firmware passes a DTB in x0; we derive the usable memory map from it
 * and provide the platform MMIO/timer hooks consumed by the generic drivers.
 */

#include "kernel.h"
#include "mmu.h"
#include "pcie.h"
#include "serial.h"

typedef unsigned int u32;
typedef unsigned long long u64;
typedef unsigned char u8;

#define FDT_MAGIC 0xD00DFEEDu
#define FDT_BEGIN_NODE 1u
#define FDT_END_NODE 2u
#define FDT_PROP 3u
#define FDT_NOP 4u
#define FDT_END 9u

#define KERNEL_LOAD_ADDR 0x80000UL
#define DEFAULT_RAM_SIZE 0x28000000UL
#define LOW_RAM_END 0x40000000UL

#define BCM2712_PERIPH_BASE 0x1000000000UL
#define BCM2712_UART_BASE (BCM2712_PERIPH_BASE + 0x7d001000UL)
#define BCM2712_UART_CLOCK 9216000UL
/* PL011 UART10: GIC SPI 120 -> INTID 32 + 120 = 152. */
#define BCM2712_UART_IRQ 152
#define BCM2712_GICD_BASE (BCM2712_PERIPH_BASE + 0x7fff9000UL)
#define BCM2712_GICC_BASE (BCM2712_PERIPH_BASE + 0x7fffa000UL)
/* GIC INTID 27 = virtual timer PPI 11 (DTB arm,armv8-timer). */
#define BCM2712_TIMER_IRQ 27
/* RP1 sits behind PCIe2.  The Pi5 firmware leaves the non-prefetchable
 * inbound window at 0x1f00000000 mapped, so RP1 registers are directly
 * accessible there once the MMU maps that 1 GiB block as Device memory. */
#define BCM2712_RP1_BASE 0x1F00000000UL
#define BCM2712_RP1_UART0 (BCM2712_RP1_BASE + 0x30000UL)
#define BCM2712_RP1_GPIO (BCM2712_RP1_BASE + 0xD0000UL)
#define BCM2712_RP1_PADS (BCM2712_RP1_BASE + 0xF0000UL)
#define BCM2712_PCIE2_BASE 0x1000120000UL

#define BOOT_MEM_REGIONS 8

#ifndef OA_PROJECT_URL
#define OA_PROJECT_URL "https://github.com/evilbinary/OS-Anything"
#endif
#ifndef OA_BOOT_VERSION
#define OA_BOOT_VERSION "0.1.0"
#endif
#define OA_BOARD_NAME "Raspberry Pi 5 Model B (BCM2712)"
#define OA_CPU_NAME "Cortex-A76 x4 @ 2.4 GHz"

extern unsigned long long oa_boot_dtb;
extern char __kernel_end[];

static oa_mem_region_t g_memmap[BOOT_MEM_REGIONS];

static u32 fdt_be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) |
           ((u32)p[2] << 8) | p[3];
}

static const u8 *fdt_align(const u8 *p) {
    return (const u8 *)(((unsigned long)p + 3UL) & ~3UL);
}

static int fdt_streq(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int fdt_starts_with(const char *text, const char *prefix) {
    while (*prefix) {
        if (*text++ != *prefix++) {
            return 0;
        }
    }
    return 1;
}

static int fdt_memory(const void *blob, unsigned long *base_out,
                      unsigned long *size_out) {
    if (!blob) {
        return -1;
    }
    const u8 *fdt = (const u8 *)blob;
    if (fdt_be32(fdt) != FDT_MAGIC) {
        return -2;
    }
    u32 total = fdt_be32(fdt + 4);
    u32 off_struct = fdt_be32(fdt + 8);
    u32 off_strings = fdt_be32(fdt + 12);
    if (total < 40 || off_struct >= total || off_strings >= total) {
        return -3;
    }

    const u8 *p = fdt + off_struct;
    const u8 *end = fdt + total;
    const char *strings = (const char *)(fdt + off_strings);
    u32 address_cells = 2;
    u32 size_cells = 2;
    int depth = 0;
    int in_memory = 0;
    int found = 0;
    u64 mem_base = 0;
    u64 mem_size = 0;

    while (p + 4 <= end) {
        u32 token = fdt_be32(p);
        p += 4;
        if (token == FDT_BEGIN_NODE) {
            const char *name = (const char *)p;
            while (p < end && *p) {
                p++;
            }
            p++;
            p = fdt_align(p);
            depth++;
            if (depth == 2 && (fdt_streq(name, "memory") ||
                               fdt_starts_with(name, "memory@"))) {
                in_memory = 1;
            }
        } else if (token == FDT_END_NODE) {
            if (in_memory) {
                in_memory = 0;
            }
            depth--;
            if (depth <= 0) {
                break;
            }
        } else if (token == FDT_PROP) {
            if (p + 8 > end) {
                return -4;
            }
            u32 len = fdt_be32(p);
            u32 name_off = fdt_be32(p + 4);
            p += 8;
            if (p + len > end || name_off >= total - off_strings) {
                return -4;
            }
            const char *name = strings + name_off;
            const u8 *value = p;
            p = fdt_align(p + len);
            if (depth == 1) {
                if (len >= 4 && fdt_streq(name, "#address-cells")) {
                    address_cells = fdt_be32(value);
                } else if (len >= 4 && fdt_streq(name, "#size-cells")) {
                    size_cells = fdt_be32(value);
                }
            } else if (in_memory && depth == 2 && fdt_streq(name, "reg")) {
                if (address_cells < 1) {
                    address_cells = 1;
                }
                if (size_cells < 1) {
                    size_cells = 1;
                }
                if (address_cells > 2) {
                    address_cells = 2;
                }
                if (size_cells > 2) {
                    size_cells = 2;
                }
                u32 cells = address_cells + size_cells;
                u32 offset = 0;
                while (offset + cells * 4 <= len) {
                    u64 base = 0;
                    u64 size = 0;
                    for (u32 i = 0; i < address_cells; i++) {
                        base = (base << 32) | fdt_be32(value + (offset + i) * 4);
                    }
                    for (u32 i = 0; i < size_cells; i++) {
                        size = (size << 32) |
                               fdt_be32(value + (offset + address_cells + i) * 4);
                    }
                    offset += cells * 4;
                    if (size == 0) {
                        continue;
                    }
                    if (!found) {
                        mem_base = base;
                        mem_size = size;
                        found = 1;
                    }
                }
            }
        } else if (token == FDT_NOP) {
            continue;
        } else if (token == FDT_END) {
            break;
        } else {
            return -5;
        }
    }

    if (!found) {
        return -6;
    }
    *base_out = (unsigned long)mem_base;
    *size_out = (unsigned long)mem_size;
    return 0;
}

static const oa_mem_region_t g_rpi5_mmu_regions[] = {
    { 0x00000000UL, 0x40000000UL, OA_MEM_USABLE },
    { BCM2712_PERIPH_BASE, 0x100000000UL, OA_MEM_MMIO },
    /* RP1 registers via the PCIe2 non-prefetchable inbound window.  The MMU
     * currently maps 1 GiB L1 blocks, so cover the whole block. */
    { BCM2712_RP1_BASE, 0x40000000UL, OA_MEM_MMIO },
};

static void boot_banner(const oa_boot_info_t *info) {
    unsigned long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));

    serial_puts("\n");
    serial_puts("   ____  _____    _    \n");
    serial_puts("  / __ \\/ ____|  / \\   \n");
    serial_puts(" | |  | | (___   / _ \\  \n");
    serial_puts(" | |__| |\\___ \\ / ___ \\ \n");
    serial_puts("  \\____/|_____//_/   \\_\\\n");
    serial_puts("\n");
    serial_puts("OS-Anything " OA_BOOT_VERSION "\n");
    serial_puts("project  " OA_PROJECT_URL "\n");
    serial_puts("author   evilbinary <rootntsd@gmail.com>\n");
    serial_puts("board    " OA_BOARD_NAME "\n");
    serial_puts("firmware Pi firmware + BL31\n");
    serial_puts("cpu      " OA_CPU_NAME "\n");
    serial_puts("memory   ");
    serial_putu((unsigned long long)(info->ram_size / (1024UL * 1024UL)));
    serial_puts(" MiB usable\n");
    serial_puts("timer    ");
    serial_putu((unsigned long long)(freq / 1000000UL));
    serial_puts(" MHz\n");
    serial_puts("uart     PL011 UART10 115200 8n1\n");
    serial_puts("boot     kernel8.img @ 0x80000\n\n");
}

int oa_board_init(void) {
    serial_puts("[oa] rpi5 bcm2712 bring-up\n");
    serial_puts("[oa] uart 0x107d001000 firmware baud 8n1\n");
    serial_puts("[oa] gic 0x107fff9000 cntv irq 27\n");

    /* Bring up the BCM2712 PCIe2 root complex and enable the downstream
     * RP1 bus.  The firmware trains the link, but the kernel still has to
     * program the outbound window, root-port bridge and RP1 BARs. */
    int pcie_rc = pcie_init_with_base(BCM2712_PCIE2_BASE);
    serial_puts("[oa] pcie status 0x");
    serial_puthex(pcie_status());
    serial_puts(" link ");
    serial_putu((unsigned long long)pcie_link_up());
    serial_puts(" init ");
    serial_putu((unsigned long long)(pcie_rc == 0 ? 0 : 1));
    serial_putc('\n');

    unsigned int rp1_id = 0;
    if (pcie_rc == 0) {
        pcie_enable_bus(1);
        rp1_id = pcie_config_read32(1, 0, 0);
        serial_puts("[oa] pcie rp1 id 0x");
        serial_puthex(rp1_id);
        serial_putc('\n');
        if (rp1_id != 0xffffffffu && rp1_id != 0xdeaddeadu && rp1_id != 0) {
            unsigned int cache_line = pcie_config_read32(1, 0, 0x0c);
            pcie_config_write32(1, 0, 0x0c,
                                (cache_line & ~0xffu) | 16u);
            /* BAR0 (64-bit) at PCI address 0, BAR2 (64-bit) at 0x400000. */
            pcie_config_write32(1, 0, 0x10, 0x00000004u);
            pcie_config_write32(1, 0, 0x14, 0);
            pcie_config_write32(1, 0, 0x18, 0x00400004u);
            pcie_config_write32(1, 0, 0x1c, 0);
            pcie_config_write16(1, 0, 0x04, 0x0006u);
        }
    }

    /* RP1 probe: PL011 PeriphID0 must read 0x11.  GPIO14/15 CTRL and PADS
     * values show whether the RP1 register window is live. */
    if (pcie_rc == 0 && rp1_id != 0xffffffffu && rp1_id != 0xdeaddeadu &&
        rp1_id != 0) {
        volatile unsigned int *rp1_uart =
            (volatile unsigned int *)BCM2712_RP1_UART0;
        volatile unsigned int *rp1_gpio =
            (volatile unsigned int *)BCM2712_RP1_GPIO;
        volatile unsigned int *rp1_pads =
            (volatile unsigned int *)BCM2712_RP1_PADS;
        serial_puts("[oa] rp1 uart periphid 0x");
        unsigned int periphid = rp1_uart[0xFE0 / 4];
        serial_puthex(periphid);
        serial_puts(" gpio14 0x");
        unsigned int gpio14 = rp1_gpio[0x74 / 4];
        serial_puthex(gpio14);
        serial_puts(" gpio15 0x");
        unsigned int gpio15 = rp1_gpio[0x7C / 4];
        serial_puthex(gpio15);
        serial_puts(" pad14 0x");
        unsigned int pad14 = rp1_pads[0x3C / 4];
        serial_puthex(pad14);
        serial_putc('\n');
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Boot memory map                                                            */
/* ------------------------------------------------------------------------- */

void boot_main(void) {
    oa_boot_info_t info;
    unsigned long dtb = (unsigned long)oa_boot_dtb;
    unsigned long dtb_size = 0;
    unsigned long ram_base = 0;
    unsigned long ram_size = DEFAULT_RAM_SIZE;

    if (dtb) {
        const u8 *fdt = (const u8 *)dtb;
        if (fdt_be32(fdt) == FDT_MAGIC) {
            dtb_size = fdt_be32(fdt + 4);
            unsigned long parsed_base = 0;
            unsigned long parsed_size = 0;
            if (fdt_memory(fdt, &parsed_base, &parsed_size) == 0) {
                ram_base = parsed_base;
                ram_size = parsed_size;
            }
        }
    }

    unsigned long ram_end = ram_base + ram_size;
    if (ram_end < ram_base || ram_end > LOW_RAM_END) {
        ram_end = LOW_RAM_END;
    }
    if (ram_end <= ram_base) {
        ram_base = 0;
        ram_end = DEFAULT_RAM_SIZE;
    }

    unsigned long kernel_end = (unsigned long)__kernel_end;
    unsigned long count = 0;

    g_memmap[count].base = ram_base;
    g_memmap[count].size = ram_end - ram_base;
    g_memmap[count].type = OA_MEM_USABLE;
    count++;

    if (KERNEL_LOAD_ADDR > ram_base &&
        KERNEL_LOAD_ADDR < ram_end && count < BOOT_MEM_REGIONS) {
        g_memmap[count].base = ram_base;
        g_memmap[count].size = KERNEL_LOAD_ADDR - ram_base;
        g_memmap[count].type = OA_MEM_RESERVED;
        count++;
    }
    if (kernel_end > KERNEL_LOAD_ADDR &&
        kernel_end <= ram_end && count < BOOT_MEM_REGIONS) {
        g_memmap[count].base = KERNEL_LOAD_ADDR;
        g_memmap[count].size = kernel_end - KERNEL_LOAD_ADDR;
        g_memmap[count].type = OA_MEM_RESERVED;
        count++;
    }
    if (dtb_size && count < BOOT_MEM_REGIONS) {
        g_memmap[count].base = dtb;
        g_memmap[count].size = dtb_size;
        g_memmap[count].type = OA_MEM_RESERVED;
        count++;
    }

    info.dtb = (void *)oa_boot_dtb;
    info.dtb_size = dtb_size;
    info.ram_base = ram_base;
    info.ram_size = ram_end - ram_base;
    info.console = 0;
    info.platform_id = 0x2712;
    info.memmap.regions = g_memmap;
    info.memmap.count = count;
    info.uart_base = BCM2712_UART_BASE;
    /* The Pi5 firmware already programs the RP1 PL011 divisors for 115200.
     * Recomputing them from a guessed clock produces garbage on real hardware,
     * so keep the firmware values (clock == 0 means "do not touch IBRD/FBRD"). */
    info.uart_clock = 0;
    info.gicd_base = BCM2712_GICD_BASE;
    info.gicc_base = BCM2712_GICC_BASE;
    info.timer_irq = BCM2712_TIMER_IRQ;
    info.uart_irq = BCM2712_UART_IRQ;
    /* Pi5 DTB: psci.method = "smc"; Cortex-A76 DynamIQ uses MPIDR Aff1. */
    info.psci_smc = 1;
    info.mpidr_shift = 8;
    /* Bring up single-core first; PSCI SMP needs cache maintenance on Pi5. */
    info.smp_start_cpus = 1;
    info.mmu_map.regions = g_rpi5_mmu_regions;
    info.mmu_map.count =
        sizeof(g_rpi5_mmu_regions) / sizeof(g_rpi5_mmu_regions[0]);

    serial_init_with_base(info.uart_base, info.uart_clock);
    boot_banner(&info);
    kernel_main(&info);
}
