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
 * mk_map_phys() for firmware framebuffers and other external DMA memory.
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
#define OA_USER_MMAP_SIZE 0x200000UL

#define OA_USER_MIN OA_USER_CODE_BASE
#define OA_USER_MAX (OA_USER_MMAP_BASE + OA_USER_MMAP_SIZE)

/* Borrowed physical-memory window: 4 GiB .. 4 GiB + 128 MiB. */
#define OA_USER_PHYS_BASE 0x100000000UL
#define OA_USER_PHYS_SIZE 0x8000000UL
#define OA_USER_PHYS_MAX (OA_USER_PHYS_BASE + OA_USER_PHYS_SIZE)

#endif /* OA_USER_LAYOUT_H */
