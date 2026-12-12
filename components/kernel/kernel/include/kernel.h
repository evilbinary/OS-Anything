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
} oa_boot_info_t;

#define OA_BOOT_MAP_MAX 16

/* Build a private PMM map: boot RAM/MMIO regions plus the kernel image and
 * DTB as explicitly reserved regions.  PMM never needs a linker symbol. */
static inline oa_mem_map_t oa_boot_memmap(const oa_boot_info_t *boot,
                                          unsigned long kernel_end,
                                          oa_mem_region_t *out,
                                          unsigned long capacity) {
    oa_mem_map_t map;
    map.regions = out;
    map.count = 0;
    if (!boot || !out || capacity == 0) {
        return map;
    }
    if (boot->memmap.regions && boot->memmap.count) {
        for (unsigned long i = 0; i < boot->memmap.count && map.count < capacity;
             i++) {
            out[map.count++] = boot->memmap.regions[i];
        }
    } else if (boot->ram_size) {
        out[map.count].base = boot->ram_base;
        out[map.count].size = boot->ram_size;
        out[map.count].type = OA_MEM_USABLE;
        map.count++;
    } else {
        return map;
    }
    if (kernel_end > boot->ram_base && map.count < capacity) {
        out[map.count].base = boot->ram_base;
        out[map.count].size = kernel_end - boot->ram_base;
        out[map.count].type = OA_MEM_RESERVED;
        map.count++;
    }
    if (boot->dtb && boot->dtb_size && map.count < capacity) {
        out[map.count].base = (unsigned long)boot->dtb;
        out[map.count].size = boot->dtb_size;
        out[map.count].type = OA_MEM_RESERVED;
        map.count++;
    }
    return map;
}

void kernel_main(const oa_boot_info_t *boot) __attribute__((noreturn));

/* Optional board hook implemented by the selected boot/board component.
 * The kernel provides a weak no-op default. */
int oa_board_init(void);

#endif
