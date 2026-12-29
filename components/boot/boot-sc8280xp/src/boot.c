/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * SC8280XP / gaokun3 kernel-side boot glue.
 *
 * The UEFI loader (BOOTAA64.EFI) has already loaded this microkernel ELF to
 * its fixed link address 0xF1000000, exited Boot Services, cleaned caches and
 * branched here with MMU/caches off.  This file turns the loader descriptor
 * (GOP/ACPI + final UEFI memory map) into the generic oa_boot_info_t consumed
 * by the microkernel and hands off to kernel_main().
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"
#include "boot_desc.h"

#define SC8280XP_MEM_REGIONS 72
#define SC8280XP_MMU_REGIONS 96

#define UEFI_MEM_LOADER_CODE 1u
#define UEFI_MEM_LOADER_DATA 2u
#define UEFI_MEM_BOOT_CODE 3u
#define UEFI_MEM_BOOT_DATA 4u
#define UEFI_MEM_CONVENTIONAL 7u
#define UEFI_MEM_PAL_CODE 13u

#define SC8280XP_PLATFORM_ID 0x8280u
#define SC8280XP_GICD_BASE 0x17A00000UL
#define SC8280XP_GICR_BASE 0x17A60000UL
#define SC8280XP_GIC_MMIO_SIZE 0x00200000UL
#define SC8280XP_UART17_BASE 0x00884000UL
#define SC8280XP_UART17_SIZE 0x00004000UL
#define SC8280XP_UART17_IRQ 615u

#define QEMU_GICD_BASE 0x08000000UL
#define QEMU_GICR_BASE 0x080A0000UL
#define QEMU_GIC_MMIO_SIZE 0x00200000UL
#define QEMU_PL011_BASE 0x09000000UL
#define QEMU_PL011_SIZE 0x00001000UL
#define QEMU_PL011_IRQ 33u

#define LOW_RAM_MIN 0x40000000ULL
#define LOW_RAM_END 0x100000000ULL

extern char __kernel_end[];

static oa_mem_region_t g_memmap[SC8280XP_MEM_REGIONS];
static oa_mem_region_t g_mmu_map[SC8280XP_MMU_REGIONS];
static oa_boot_info_t g_boot_info;
static int g_is_qemu;
static int g_smp_prepare_done;

static void clean_dcache_range(unsigned long start, unsigned long end) {
    for (unsigned long p = start & ~63UL; p < end; p += 64UL) {
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
    }
}

/* Called by smp-arm64 on CPU0 right before PSCI CPU_ON.  Secondary cores
 * start with MMU/caches off; clean the kernel image and all PMM RAM regions
 * to PoC so APs see the page tables and initialized process/IPC state. */
void oa_smp_platform_prepare(void) {
    if (g_smp_prepare_done) {
        return;
    }
    g_smp_prepare_done = 1;
    clean_dcache_range((unsigned long)SC8280XP_KERNEL_LOAD_ADDR,
                       (unsigned long)__kernel_end);
    if (!g_is_qemu) {
        const unsigned long fb_start = SC8280XP_FB_ADDR;
        const unsigned long fb_end =
            (unsigned long)(SC8280XP_FB_ADDR + SC8280XP_FB_SIZE);
        for (unsigned long i = 0; i < g_boot_info.memmap.count; i++) {
            const oa_mem_region_t *r = &g_memmap[i];
            if (r->type != OA_MEM_USABLE || r->size == 0) {
                continue;
            }
            unsigned long start = r->base;
            unsigned long end = r->base + r->size;
            if (end <= start) {
                continue;
            }
            if (end <= fb_start || start >= fb_end) {
                clean_dcache_range(start, end);
            } else {
                if (start < fb_start) {
                    clean_dcache_range(start, fb_start);
                }
                if (end > fb_end) {
                    clean_dcache_range(fb_end, end);
                }
            }
        }
    }
    __asm__ volatile("dsb sy\nisb" ::: "memory");
}

static unsigned int read_u32(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static unsigned long long read_u64(const unsigned char *p) {
    return (unsigned long long)read_u32(p) |
           ((unsigned long long)read_u32(p + 4) << 32);
}

static void halt_forever(void) __attribute__((noreturn));

static void halt_forever(void) {
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static void put_hex(unsigned long long v) {
    serial_puthex(v);
}

/* Coalesce same-kind overlapping/adjacent regions so the UEFI map's small
 * fragmented loader entries do not exhaust the static arrays. */
static int add_region(oa_mem_region_t *regions, unsigned long capacity,
                      unsigned long *count, unsigned long long base,
                      unsigned long long size, unsigned int type) {
    if (size == 0 || capacity == 0) {
        return -1;
    }
    unsigned long long end = base + size;
    if (end < base) {
        return -1;
    }
    for (unsigned long i = 0; i < *count; i++) {
        if (regions[i].type != type) {
            continue;
        }
        unsigned long long old_base = regions[i].base;
        unsigned long long old_end = old_base + regions[i].size;
        if (old_end < old_base) {
            continue;
        }
        if (base <= old_end && end >= old_base) {
            if (base < old_base) {
                old_base = base;
            }
            if (end > old_end) {
                old_end = end;
            }
            regions[i].base = (unsigned long)old_base;
            regions[i].size = (unsigned long)(old_end - old_base);
            return 0;
        }
    }
    if (*count >= capacity) {
        return -1;
    }
    regions[*count].base = (unsigned long)base;
    regions[*count].size = (unsigned long)size;
    regions[*count].type = type;
    (*count)++;
    return 0;
}

static int add_mem(unsigned long long base, unsigned long long size,
                   unsigned int type) {
    return add_region(g_memmap, SC8280XP_MEM_REGIONS,
                      &g_boot_info.memmap.count, base, size, type);
}

static int add_mmu(unsigned long long base, unsigned long long size,
                   unsigned int type) {
    return add_region(g_mmu_map, SC8280XP_MMU_REGIONS,
                      &g_boot_info.mmu_map.count, base, size, type);
}

static int is_uefi_usable(unsigned int type) {
    return type == UEFI_MEM_LOADER_CODE || type == UEFI_MEM_LOADER_DATA ||
           type == UEFI_MEM_BOOT_CODE || type == UEFI_MEM_BOOT_DATA ||
           type == UEFI_MEM_CONVENTIONAL || type == UEFI_MEM_PAL_CODE;
}

static int build_maps(const sc8280xp_boot_desc_t *desc, int qemu,
                      unsigned long long *ram_base_out,
                      unsigned long long *ram_size_out) {
    g_boot_info.memmap.regions = g_memmap;
    g_boot_info.memmap.count = 0;
    g_boot_info.mmu_map.regions = g_mmu_map;
    g_boot_info.mmu_map.count = 0;

    if (!desc->mmap_addr || desc->mmap_desc_size < 40u ||
        desc->mmap_desc_count == 0u || desc->mmap_size == 0u) {
        serial_puts("[oa] sc8280xp: empty UEFI memory map\n");
        return -1;
    }

    const unsigned char *map =
        (const unsigned char *)(unsigned long)desc->mmap_addr;
    unsigned long long ram_base = ~0ULL;
    unsigned long long ram_size = 0;

    for (unsigned int i = 0; i < desc->mmap_desc_count; i++) {
        const unsigned char *p = map + (unsigned long)i * desc->mmap_desc_size;
        unsigned int type = read_u32(p);
        if (!is_uefi_usable(type)) {
            continue;
        }
        unsigned long long base = read_u64(p + 8);
        unsigned long long pages = read_u64(p + 24);
        if (pages == 0 || pages > ((1ULL << 52) / 4096ULL)) {
            continue;
        }
        unsigned long long bytes = pages * 4096ULL;
        unsigned long long end = base + bytes;
        if (end < base || base >= LOW_RAM_END) {
            continue;
        }
        if (base < LOW_RAM_MIN) {
            base = LOW_RAM_MIN;
        }
        if (end > LOW_RAM_END) {
            end = LOW_RAM_END;
        }
        base = (base + 4095ULL) & ~4095ULL;
        end &= ~4095ULL;
        if (end <= base) {
            continue;
        }
        unsigned long long size = end - base;
        if (add_mem(base, size, OA_MEM_USABLE) != 0 ||
            add_mmu(base, size, OA_MEM_USABLE) != 0) {
            serial_puts("[oa] sc8280xp: memory map too fragmented\n");
            return -1;
        }
        if (base < ram_base) {
            ram_base = base;
        }
        ram_size += size;
    }

    if (ram_size == 0 || ram_base == ~0ULL) {
        serial_puts("[oa] sc8280xp: no usable low RAM\n");
        return -1;
    }

    /* Kernel image + stack/BSS link window. */
    unsigned long long kbase = SC8280XP_KERNEL_LOAD_ADDR;
    unsigned long long kend = (unsigned long long)(unsigned long)__kernel_end;
    unsigned long long kreserve = desc->kernel_reserve;
    if (kreserve == 0 || kreserve > SC8280XP_KERNEL_RESERVE) {
        kreserve = SC8280XP_KERNEL_RESERVE;
    }
    if (kend <= kbase || kend > kbase + kreserve) {
        serial_puts("[oa] sc8280xp: kernel image exceeds reserved window\n");
        return -1;
    }
    if (add_mem(kbase, kend - kbase, OA_MEM_RESERVED) != 0 ||
        add_mmu(kbase, kend - kbase, OA_MEM_USABLE) != 0) {
        return -1;
    }

    /* Loader descriptor + copied UEFI map (lives in loader BSS). */
    unsigned long long block_addr = desc->block_addr;
    unsigned long long block_size = desc->block_size;
    if (block_addr && block_size && block_addr < LOW_RAM_END) {
        unsigned long long block_end = block_addr + block_size;
        if (block_end < block_addr || block_end > LOW_RAM_END) {
            block_end = LOW_RAM_END;
        }
        unsigned long long aligned_base = block_addr & ~4095ULL;
        unsigned long long aligned_size =
            ((block_end - aligned_base) + 4095ULL) & ~4095ULL;
        if (aligned_size &&
            add_mem(aligned_base, aligned_size, OA_MEM_RESERVED) != 0) {
            return -1;
        }
        if (aligned_size &&
            add_mmu(aligned_base, aligned_size, OA_MEM_USABLE) != 0) {
            return -1;
        }
    }

    /* Framebuffer is written by EL0 display-gop through mk_map_device().
     * Reserve it out of PMM (also on the QEMU smoke test where the fixed
     * fallback address falls inside low RAM) and map it as device buffer
     * memory in the boot page tables. */
    if (add_mem(SC8280XP_FB_ADDR, SC8280XP_FB_SIZE, OA_MEM_RESERVED) != 0 ||
        add_mmu(SC8280XP_FB_ADDR, SC8280XP_FB_SIZE, OA_MEM_BUFFER) != 0) {
        return -1;
    }

    /* Qualcomm shared memory and the ADSP PAS 1 firmware carveout are
     * accessed through fixed physical addresses by the EL0 audio driver.
     * Keep them out of the PMM pool even if UEFI reported the surrounding
     * RAM as conventional memory. */
    if (!qemu) {
        if (add_mem(0x80900000ULL, 0x00200000ULL, OA_MEM_RESERVED) != 0 ||
            add_mem(0x86c00000ULL, 0x02000000ULL, OA_MEM_RESERVED) != 0) {
            return -1;
        }
    }

    /* Device windows last so their 2 MiB/1 GiB mappings override RAM entries
     * when a block is shared (framebuffer is 2 MiB aligned on SC8280XP). */
    if (qemu) {
        if (add_mmu(QEMU_GICD_BASE, QEMU_GIC_MMIO_SIZE, OA_MEM_MMIO) != 0 ||
            add_mmu(QEMU_PL011_BASE, QEMU_PL011_SIZE, OA_MEM_MMIO) != 0) {
            return -1;
        }
    } else {
        if (add_mmu(SC8280XP_UART17_BASE, SC8280XP_UART17_SIZE,
                    OA_MEM_MMIO) != 0 ||
            add_mmu(SC8280XP_GICD_BASE, SC8280XP_GIC_MMIO_SIZE,
                    OA_MEM_MMIO) != 0) {
            return -1;
        }
    }

    *ram_base_out = ram_base;
    *ram_size_out = ram_size;
    return 0;
}

void boot_main(const sc8280xp_boot_desc_t *desc) {
    if (!desc || desc->magic != SC8280XP_BOOT_MAGIC ||
        desc->version != SC8280XP_BOOT_VERSION) {
        /* Serial base is not known without a valid descriptor. */
        halt_forever();
    }

    int qemu = desc->board_kind == SC8280XP_BOARD_QEMU;
    g_is_qemu = qemu;

    g_boot_info.dtb = 0;
    g_boot_info.dtb_size = 0;
    g_boot_info.console = 0;
    g_boot_info.platform_id = SC8280XP_PLATFORM_ID;
    g_boot_info.uart_clock = qemu ? 24000000UL : 0UL;
    g_boot_info.uart_base = qemu ? QEMU_PL011_BASE : SC8280XP_UART17_BASE;
    g_boot_info.uart_irq = qemu ? QEMU_PL011_IRQ : SC8280XP_UART17_IRQ;
    g_boot_info.gicd_base = qemu ? QEMU_GICD_BASE : SC8280XP_GICD_BASE;
    /* gic-v3 interprets gicc_base as the redistributor base. */
    g_boot_info.gicc_base = qemu ? QEMU_GICR_BASE : SC8280XP_GICR_BASE;
    g_boot_info.timer_irq = 27;
    g_boot_info.psci_smc = qemu ? 0u : 1u;
    g_boot_info.mpidr_shift = qemu ? 0u : 8u;
    g_boot_info.smp_start_cpus = qemu ? 2u : 4u;

    serial_init_with_base(g_boot_info.uart_base, g_boot_info.uart_clock);

    unsigned long long ram_base = 0;
    unsigned long long ram_size = 0;
    if (build_maps(desc, qemu, &ram_base, &ram_size) != 0) {
        halt_forever();
    }
    g_boot_info.ram_base = (unsigned long)ram_base;
    g_boot_info.ram_size = (unsigned long)ram_size;

    unsigned long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    oa_boot_banner(g_boot_info.ram_size, freq);

    serial_puts("[oa] sc8280xp uefi -> el1\n");
    serial_puts("[oa] sc8280xp gicd 0x");
    put_hex(g_boot_info.gicd_base);
    serial_puts(" gicr 0x");
    put_hex(g_boot_info.gicc_base);
    serial_puts(" timer irq ");
    serial_putu(g_boot_info.timer_irq);
    serial_puts("\n");
    serial_puts("[oa] sc8280xp fb 0x");
    put_hex(SC8280XP_FB_ADDR);
    serial_puts(" 1600x2560 32bpp stride 6400\n");

    if (desc->fb_valid) {
        serial_puts("[oa] sc8280xp gop 0x");
        put_hex(desc->fb_addr);
        serial_puts(" ");
        serial_putu(desc->fb_width);
        serial_puts("x");
        serial_putu(desc->fb_height);
        serial_puts(" stride ");
        serial_putu(desc->fb_stride);
        serial_puts("\n");
    } else {
        serial_puts("[oa] sc8280xp gop fallback\n");
    }

    kernel_main(&g_boot_info);
}
