/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Shared user virtual address layout for microkernel profiles.
 *
 * The arm64 microkernel aspace reserves four 2 MiB regions for code, stack,
 * data and mmap/MMIO, plus a high borrowed-physical mapping window used by
 * rt_map_phys() for firmware framebuffers and other external DMA memory.
 * usercopy validates pointers against the same ranges; keep all layout
 * constants here instead of duplicating them across kernel components.
 */

#ifndef OA_USER_LAYOUT_H
#define OA_USER_LAYOUT_H

#define OA_USER_CODE_BASE 0x48000000UL
#define OA_USER_STACK_BASE 0x48200000UL
#define OA_USER_DATA_BASE 0x48400000UL
#define OA_USER_MMAP_BASE 0x48600000UL
#define OA_USER_REGION_SIZE 0x200000UL
/* AArch64 keeps one contiguous 122 MiB demand-paged mmap/SHM/MMIO arena
 * (0x48600000..0x50000000).  SHM mappings are placed dynamically inside this
 * range (va=0 in rt_shm_map()/mk_shm_map()), so no fixed service window may
 * fragment the arena.  The non-AArch64 targets keep the legacy 2 MiB window. */
#if defined(__aarch64__)
#define OA_USER_MMAP_SIZE 0x7a00000UL
#else
#define OA_USER_MMAP_SIZE 0x200000UL
#endif

/* Extended regions for large EL0 runtimes (the upstream Rust NSH runtime
 * embeds QuickJS/Taffy/oxc and needs more than the legacy 2 MiB code/1 MiB
 * data windows).  Legacy apps keep their existing layout untouched. */
#define OA_USER_EXT_CODE_BASE 0x50000000UL
#define OA_USER_EXT_CODE_SIZE 0x04000000UL /* 64 MiB */
#define OA_USER_EXT_DATA_BASE 0x54000000UL
#define OA_USER_EXT_DATA_SIZE 0x08000000UL /* 128 MiB */
#define OA_USER_EXT_CODE_MAX (OA_USER_EXT_CODE_BASE + OA_USER_EXT_CODE_SIZE)
#define OA_USER_EXT_DATA_MAX (OA_USER_EXT_DATA_BASE + OA_USER_EXT_DATA_SIZE)

#define OA_USER_MIN OA_USER_CODE_BASE
#define OA_USER_MAX (OA_USER_MMAP_BASE + OA_USER_MMAP_SIZE)

/* Borrowed physical-memory window used by rt_map_phys()/rt_map_device().
 * 32-bit targets have no address space above 4 GiB, so they use a 32 MiB
 * window above the user regions; AArch64 keeps the high window. */
#if defined(__aarch64__)
/* 4 GiB .. 4 GiB + 128 MiB. */
#define OA_USER_PHYS_BASE 0x100000000UL
#define OA_USER_PHYS_SIZE 0x8000000UL
#else
#define OA_USER_PHYS_BASE 0x60000000UL
#define OA_USER_PHYS_SIZE 0x02000000UL
#endif
#define OA_USER_PHYS_MAX (OA_USER_PHYS_BASE + OA_USER_PHYS_SIZE)

#if defined(OA_HOST_SIM)
/* Host-simulator executable image/static data (linked at 0x10000000 so
 * macOS dyld ASLR stays below the fixed user windows).  Simulated processes
 * receive argument strings from simulator context storage there, so usercopy
 * must accept pointers into the host image just like the old 0x50000000 base
 * which happened to sit inside the extended code window. */
#define OA_HOST_MAIN_BASE 0x10000000UL
#define OA_HOST_MAIN_SIZE 0x04000000UL
#define OA_HOST_MAIN_MAX (OA_HOST_MAIN_BASE + OA_HOST_MAIN_SIZE)
#endif

/* Keep the shared EL0 layout internally consistent: every region is page
 * aligned and the legacy code/stack/data/mmap/extended regions do not
 * overlap.  Add compile-time assertions here instead of relying on each
 * architecture backend to notice a bad layout constant at runtime. */
#if ((OA_USER_CODE_BASE & 0xFFFUL) != 0) || \
    ((OA_USER_STACK_BASE & 0xFFFUL) != 0) || \
    ((OA_USER_DATA_BASE & 0xFFFUL) != 0) || \
    ((OA_USER_MMAP_BASE & 0xFFFUL) != 0) || \
    ((OA_USER_MMAP_SIZE & 0xFFFUL) != 0) || \
    ((OA_USER_EXT_CODE_BASE & 0xFFFUL) != 0) || \
    ((OA_USER_EXT_DATA_BASE & 0xFFFUL) != 0)
#error "OA user layout regions must be page aligned"
#endif
#if (OA_USER_STACK_BASE < OA_USER_CODE_BASE + OA_USER_REGION_SIZE) || \
    (OA_USER_DATA_BASE < OA_USER_STACK_BASE + OA_USER_REGION_SIZE) || \
    (OA_USER_MMAP_BASE < OA_USER_DATA_BASE + OA_USER_REGION_SIZE) || \
    (OA_USER_MMAP_BASE + OA_USER_MMAP_SIZE > OA_USER_EXT_CODE_BASE)
#error "OA user layout regions overlap or are out of order"
#endif
#if (OA_USER_EXT_DATA_BASE < OA_USER_EXT_CODE_BASE + OA_USER_EXT_CODE_SIZE) || \
    (OA_USER_EXT_DATA_BASE + OA_USER_EXT_DATA_SIZE > OA_USER_PHYS_BASE)
#error "OA extended user layout regions overlap or exceed physical window"
#endif

#endif /* OA_USER_LAYOUT_H */
