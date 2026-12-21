/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Shared contract between the SC8280XP UEFI PE/COFF loader and the kernel
 * boot glue.  The exact same header is compiled into both sides; keep every
 * field at an 8-byte friendly offset.
 */

#ifndef OA_SC8280XP_BOOT_DESC_H
#define OA_SC8280XP_BOOT_DESC_H

#define SC8280XP_BOOT_MAGIC 0x53433832u /* "SC82" */

#define SC8280XP_BOOT_VERSION 1u

/* Loader-detected board variant.  Real MateBook E Go firmware reports a
 * Qualcomm MIDR and provides GOP; the QEMU virt smoke-test profile uses an
 * ARM MIDR (cortex-a53) and no display device. */
#define SC8280XP_BOARD_METAL 0u
#define SC8280XP_BOARD_QEMU 1u

/* MateBook E Go UEFI GOP fallback: mainline sc8280xp-huawei-gaokun3.dts
 * chosen/framebuffer0 is:
 *   reg    = <0 0xc6200000 0 0x02400000>;
 *   width  = <1600>; height = <2560>; stride = <1600 * 4>;
 *   format = "a8r8g8b8";
 * The UEFI GOP text mode reports the panel rotated as 2560x1600 ppsl=2560
 * with FrameBufferBase=0; the linear framebuffer at 0xC6200000 is the
 * portrait 1600x2560 surface described by the DTS. */
#define SC8280XP_FB_ADDR 0xC6200000ULL
#define SC8280XP_FB_SIZE 0x02400000ULL
#define SC8280XP_FB_WIDTH 1600u
#define SC8280XP_FB_HEIGHT 2560u

/* Fixed link/load address used by boot-sc8280xp/linker.ld.  YiYiYa verified
 * this window is conventional RAM on the gaokun3 UEFI firmware. */
#define SC8280XP_KERNEL_LOAD_ADDR 0xF1000000ULL
#define SC8280XP_KERNEL_RESERVE 0x04000000ULL

/* Layout shared with UEFI EFI_MEMORY_DESCRIPTOR (40 bytes, UEFI 2.10). */
typedef struct {
    unsigned int type;
    unsigned int pad;
    unsigned long long phys_start;
    unsigned long long virt_start;
    unsigned long long pages;
    unsigned long long attr;
} sc8280xp_efi_mem_desc_t;

typedef struct {
    unsigned int magic;
    unsigned int version;
    unsigned int board_kind;
    unsigned int fb_valid;

    unsigned int fb_width;
    unsigned int fb_height;
    unsigned int fb_stride;
    unsigned int fb_bpp;
    unsigned int fb_format;
    unsigned int pad0;

    unsigned long long fb_addr;
    unsigned long long fb_size;

    unsigned long long kernel_entry;
    unsigned long long kernel_base;
    unsigned long long kernel_size;
    unsigned long long kernel_reserve;

    unsigned long long rsdp_addr;

    unsigned long long mmap_addr;
    unsigned int mmap_size;
    unsigned int mmap_desc_size;
    unsigned int mmap_desc_count;
    unsigned int pad1;

    /* Loader BSS block holding this descriptor and the copied UEFI memory
     * map.  The kernel must reserve it before handing pages to PMM. */
    unsigned long long block_addr;
    unsigned long long block_size;
} sc8280xp_boot_desc_t;

#endif /* OA_SC8280XP_BOOT_DESC_H */
