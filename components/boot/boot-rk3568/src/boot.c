/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * RK3568 board glue: build oa_boot_info_t, hand off to the generic kernel, and
 * provide the optional board hook.  All MMIO addresses stay in drivers.
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"
#include "block.h"

typedef unsigned int u32;
typedef unsigned long long u64;
typedef unsigned char u8;

#define FDT_MAGIC 0xD00DFEEDu
#define FDT_BEGIN_NODE 1u
#define FDT_END_NODE 2u
#define FDT_PROP 3u
#define FDT_NOP 4u
#define FDT_END 9u

#define RK3568_LOAD_ADDR 0x40000000ULL

extern unsigned long long oa_boot_dtb;

static unsigned long g_dtb_ram_base;
static unsigned long g_dtb_ram_size;
static unsigned long g_dtb_size;

static u32 fdt_be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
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
                    if (base <= RK3568_LOAD_ADDR && RK3568_LOAD_ADDR < base + size) {
                        mem_base = base;
                        mem_size = size;
                        break;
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

int oa_board_init(void) {
    serial_puts("[oa] rk3568 z96a bring-up\n");
    serial_puts("[oa] uart2 0xfe660000 1500000 8n1\n");
    if (g_dtb_ram_size) {
        serial_puts("[oa] dtb ram base=");
        serial_putu(g_dtb_ram_base);
        serial_puts(" size=");
        serial_putu(g_dtb_ram_size);
        serial_puts(" dtb size=");
        serial_putu(g_dtb_size);
        serial_putc('\n');
    }

    block_dev_t *dev = block_open(0);
    if (!dev) {
        return -1;
    }
    serial_puts("[oa] emmc capacity=");
    serial_putu(block_capacity(dev));
    serial_putc('\n');

    unsigned char sector[512] __attribute__((aligned(16)));
    if (block_read(dev, 0, 1, sector) != 0) {
        return -1;
    }
    serial_puts("[oa] emmc read ok\n");
    return 0;
}

extern char __kernel_end[];

#define BOOT_MEM_REGIONS 4

static oa_mem_region_t g_memmap[BOOT_MEM_REGIONS];

void boot_main(void) {
    oa_boot_info_t info = {0};
    unsigned long ram_base = 0x40000000UL;
    unsigned long ram_size = 0x80000000UL; /* safe default: 2 GiB */

    g_dtb_size = 0;
    if (oa_boot_dtb) {
        const u8 *fdt = (const u8 *)(unsigned long)oa_boot_dtb;
        if (fdt_be32(fdt) == FDT_MAGIC) {
            g_dtb_size = fdt_be32(fdt + 4);
            unsigned long fdt_base = 0;
            unsigned long fdt_size = 0;
            if (fdt_memory(fdt, &fdt_base, &fdt_size) == 0) {
                ram_base = fdt_base;
                ram_size = fdt_size;
                g_dtb_ram_base = fdt_base;
                g_dtb_ram_size = fdt_size;
            }
        }
    }

    unsigned long usable_base = ram_base < 0x40000000UL ? 0x40000000UL : ram_base;
    unsigned long usable_end = ram_base + ram_size;
    if (usable_end < usable_base || usable_end > 0xC0000000UL) {
        usable_end = 0xC0000000UL;
    }
    if (usable_end <= usable_base) {
        usable_base = 0x40000000UL;
        usable_end = 0x48000000UL;
    }

    unsigned long count = 0;
    g_memmap[count].base = usable_base;
    g_memmap[count].size = usable_end - usable_base;
    g_memmap[count].type = OA_MEM_USABLE;
    count++;

    unsigned long kernel_end = (unsigned long)__kernel_end;
    if (kernel_end > 0x40000000UL && count < BOOT_MEM_REGIONS) {
        g_memmap[count].base = 0x40000000UL;
        g_memmap[count].size = kernel_end - 0x40000000UL;
        g_memmap[count].type = OA_MEM_RESERVED;
        count++;
    }
    if (g_dtb_size && count < BOOT_MEM_REGIONS) {
        g_memmap[count].base = (unsigned long)oa_boot_dtb;
        g_memmap[count].size = g_dtb_size;
        g_memmap[count].type = OA_MEM_RESERVED;
        count++;
    }

    info.dtb = (void *)oa_boot_dtb;
    info.dtb_size = g_dtb_size;
    info.ram_base = usable_base;
    info.ram_size = usable_end - usable_base;
    info.console = 0;
    info.platform_id = 0x3568;
    info.memmap.regions = g_memmap;
    info.memmap.count = count;

    serial_init_with_base(0, 0);
    unsigned long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    oa_boot_banner(info.ram_size, freq);
    kernel_main(&info);
}
