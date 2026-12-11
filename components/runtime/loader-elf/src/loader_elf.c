/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "loader.h"

typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long u64;

#define ELF_MAGIC 0x464C457FUL
#define ELFCLASS64 2
#define ELFDATA2LSB 1
#define EM_AARCH64 183
#define PT_LOAD 1

#define OA_USER_CODE_LO 0x48000000UL
#define OA_USER_CODE_HI 0x48200000UL
#define OA_USER_DATA_LO 0x48500000UL
#define OA_USER_DATA_HI 0x48600000UL

void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

static int in_region(u64 va, u64 size, u64 lo, u64 hi) {
    return va >= lo && va < hi && size <= hi - va;
}

static int check_header(const unsigned char *p, unsigned long size) {
    if (size < 64) {
        return -22;
    }
    if (*(const u32 *)p != ELF_MAGIC) {
        return -22;
    }
    if (p[4] != ELFCLASS64 || p[5] != ELFDATA2LSB) {
        return -22;
    }
    if (*(const u16 *)(p + 18) != EM_AARCH64) {
        return -22;
    }
    if (*(const u16 *)(p + 54) != 56 || *(const u16 *)(p + 56) == 0) {
        return -22;
    }
    return 0;
}

int loader_probe(const void *image, unsigned long size) {
    return check_header((const unsigned char *)image, size);
}

int loader_load(const void *image, unsigned long size, oa_loaded_image_t *out) {
    const unsigned char *p = (const unsigned char *)image;
    if (!out || check_header(p, size) != 0) {
        return -22;
    }

    u64 entry = *(const u64 *)(p + 24);
    u64 phoff = *(const u64 *)(p + 32);
    u16 phnum = *(const u16 *)(p + 56);
    u64 base = ~0UL;
    u64 end = 0;
    int segments = 0;
    int entry_covered = 0;

    if (phoff > size || (u64)phnum > (size - phoff) / 56) {
        return -22;
    }

    for (u16 i = 0; i < phnum; i++) {
        const unsigned char *ph = p + phoff + (u64)i * 56;
        if (ph + 56 > p + size) {
            return -22;
        }
        if (*(const u32 *)ph != PT_LOAD) {
            continue;
        }

        u64 off = *(const u64 *)(ph + 8);
        u64 vaddr = *(const u64 *)(ph + 16);
        u64 paddr = *(const u64 *)(ph + 24);
        u64 filesz = *(const u64 *)(ph + 32);
        u64 memsz = *(const u64 *)(ph + 40);

        if (off > size || filesz > size - off || memsz < filesz) {
            return -22;
        }
        if (paddr != 0 && paddr != vaddr) {
            return -22;
        }
        if (!in_region(vaddr, memsz, OA_USER_CODE_LO, OA_USER_CODE_HI) &&
            !in_region(vaddr, memsz, OA_USER_DATA_LO, OA_USER_DATA_HI)) {
            return -22;
        }
        if (entry >= vaddr && entry < vaddr + memsz) {
            entry_covered = 1;
        }

        u64 dst = vaddr;
        memcpy((void *)dst, p + off, filesz);
        if (memsz > filesz) {
            memset((void *)(dst + filesz), 0, memsz - filesz);
        }

        if (dst < base) {
            base = dst;
        }
        if (dst + memsz > end) {
            end = dst + memsz;
        }
        segments++;
    }

    if (segments == 0 || entry == 0) {
        return -22;
    }
    if (entry < OA_USER_CODE_LO || entry >= OA_USER_CODE_HI || !entry_covered) {
        return -22;
    }

    out->entry = entry;
    out->base = base;
    out->size = end - base;
    out->segments = segments;
    return 0;
}
