/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ELF user-image loader: ELF64/EM_AARCH64 and ELF32/EM_ARM.
 * Header fields are decoded byte-wise so the loader is safe on strict
 * alignment targets with unaligned accesses disabled.
 */

#include "loader.h"

typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

#define ELFCLASS32 1
#define ELFCLASS64 2
#define ELFDATA2LSB 1
#define EM_ARM 40
#define EM_X86_64 62
#define EM_AARCH64 183
#if defined(__x86_64__) || defined(_M_X64)
#define OA_ELF64_HOST_MACHINE EM_X86_64
#else
#define OA_ELF64_HOST_MACHINE EM_AARCH64
#endif
#define PT_LOAD 1

#define OA_USER_CODE_LO 0x48000000UL
#define OA_USER_CODE_HI 0x48200000UL
#define OA_USER_DATA_LO 0x48400000UL
#define OA_USER_DATA_HI 0x48600000UL
#define OA_USER_EXT_CODE_LO 0x50000000UL
#define OA_USER_EXT_CODE_HI 0x54000000UL
#define OA_USER_EXT_DATA_LO 0x54000000UL
#define OA_USER_EXT_DATA_HI 0x5C000000UL

static int code_region_ok(u64 entry) {
    return (entry >= OA_USER_CODE_LO && entry < OA_USER_CODE_HI) ||
           (entry >= OA_USER_EXT_CODE_LO && entry < OA_USER_EXT_CODE_HI);
}

void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

static u16 rd16(const unsigned char *p) {
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static u32 rd32(const unsigned char *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
           ((u32)p[3] << 24);
}

static u64 rd64(const unsigned char *p) {
    return (u64)rd32(p) | ((u64)rd32(p + 4) << 32);
}

static int in_region(u64 va, u64 size, u64 lo, u64 hi) {
    return va >= lo && va < hi && size <= hi - va;
}

static int check_header(const unsigned char *p, unsigned long size) {
    if (size < 52) {
        return -22;
    }
    if (p[0] != 0x7f || p[1] != 'E' || p[2] != 'L' || p[3] != 'F') {
        return -22;
    }
    if (p[5] != ELFDATA2LSB) {
        return -22;
    }
    unsigned char cls = p[4];
    u16 machine = rd16(p + 18);
    if (cls == ELFCLASS64) {
        if (size < 64 || machine != OA_ELF64_HOST_MACHINE) {
            return -22;
        }
        if (rd16(p + 54) != 56 || rd16(p + 56) == 0) {
            return -22;
        }
        return 0;
    }
    if (cls == ELFCLASS32) {
        if (machine != EM_ARM) {
            return -22;
        }
        if (rd16(p + 42) != 32 || rd16(p + 44) == 0) {
            return -22;
        }
        return 0;
    }
    return -22;
}

int loader_probe(const void *image, unsigned long size) {
    return check_header((const unsigned char *)image, size);
}

static int load_elf32(const unsigned char *p, unsigned long size,
                      oa_loaded_image_t *out) {
    u64 entry = rd32(p + 24);
    u64 phoff = rd32(p + 28);
    u16 phentsize = rd16(p + 42);
    u16 phnum = rd16(p + 44);
    u64 base = ~0ULL;
    u64 end = 0;
    int segments = 0;
    int entry_covered = 0;

    if (phoff > size || phentsize < 32 ||
        (u64)phnum > (size - phoff) / phentsize) {
        return -22;
    }

    for (u16 i = 0; i < phnum; i++) {
        const unsigned char *ph = p + phoff + (u64)i * phentsize;
        if (rd32(ph) != PT_LOAD) {
            continue;
        }
        u64 off = rd32(ph + 4);
        u64 vaddr = rd32(ph + 8);
        u64 paddr = rd32(ph + 12);
        u64 filesz = rd32(ph + 16);
        u64 memsz = rd32(ph + 20);

        if (off > size || filesz > size - off || memsz < filesz) {
            return -22;
        }
        if (paddr != 0 && paddr != vaddr) {
            return -22;
        }
        if (!in_region(vaddr, memsz, OA_USER_CODE_LO, OA_USER_CODE_HI) &&
            !in_region(vaddr, memsz, OA_USER_DATA_LO, OA_USER_DATA_HI) &&
            !in_region(vaddr, memsz, OA_USER_EXT_CODE_LO, OA_USER_EXT_CODE_HI) &&
            !in_region(vaddr, memsz, OA_USER_EXT_DATA_LO, OA_USER_EXT_DATA_HI)) {
            return -22;
        }
        if (entry >= vaddr && entry < vaddr + memsz) {
            entry_covered = 1;
        }

        u64 dst = vaddr;
        memcpy((void *)(unsigned long)dst, p + off, (unsigned long)filesz);
        if (memsz > filesz) {
            u64 zva = dst + filesz;
            u64 zlen = memsz - filesz;
            /* Extended data BSS (e.g. the large NSH runtime heap arena) is
             * demand-zeroed page by page when first touched; zeroing it
             * eagerly here would fault in tens of MiB during boot. */
            if (!in_region(zva, zlen, OA_USER_EXT_DATA_LO,
                           OA_USER_EXT_DATA_HI)) {
                memset((void *)(unsigned long)zva, 0,
                       (unsigned long)zlen);
            }
        }
        if (dst < base) {
            base = dst;
        }
        if (dst + memsz > end) {
            end = dst + memsz;
        }
        segments++;
    }

    if (segments == 0 || entry == 0 ||
        !code_region_ok(entry) || !entry_covered) {
        return -22;
    }
    out->entry = (unsigned long)entry;
    out->base = (unsigned long)base;
    out->size = (unsigned long)(end - base);
    out->segments = segments;
    return 0;
}

static int load_elf64(const unsigned char *p, unsigned long size,
                      oa_loaded_image_t *out) {
    u64 entry = rd64(p + 24);
    u64 phoff = rd64(p + 32);
    u16 phentsize = rd16(p + 54);
    u16 phnum = rd16(p + 56);
    u64 base = ~0ULL;
    u64 end = 0;
    int segments = 0;
    int entry_covered = 0;

    if (phoff > size || phentsize < 56 ||
        (u64)phnum > (size - phoff) / phentsize) {
        return -22;
    }

    for (u16 i = 0; i < phnum; i++) {
        const unsigned char *ph = p + phoff + (u64)i * phentsize;
        if (rd32(ph) != PT_LOAD) {
            continue;
        }
        u64 off = rd64(ph + 8);
        u64 vaddr = rd64(ph + 16);
        u64 paddr = rd64(ph + 24);
        u64 filesz = rd64(ph + 32);
        u64 memsz = rd64(ph + 40);

        if (off > size || filesz > size - off || memsz < filesz) {
            return -22;
        }
        if (paddr != 0 && paddr != vaddr) {
            return -22;
        }
        if (!in_region(vaddr, memsz, OA_USER_CODE_LO, OA_USER_CODE_HI) &&
            !in_region(vaddr, memsz, OA_USER_DATA_LO, OA_USER_DATA_HI) &&
            !in_region(vaddr, memsz, OA_USER_EXT_CODE_LO, OA_USER_EXT_CODE_HI) &&
            !in_region(vaddr, memsz, OA_USER_EXT_DATA_LO, OA_USER_EXT_DATA_HI)) {
            return -22;
        }
        if (entry >= vaddr && entry < vaddr + memsz) {
            entry_covered = 1;
        }

        u64 dst = vaddr;
        memcpy((void *)(unsigned long)dst, p + off, (unsigned long)filesz);
        if (memsz > filesz) {
            u64 zva = dst + filesz;
            u64 zlen = memsz - filesz;
            /* Extended data BSS (e.g. the large NSH runtime heap arena) is
             * demand-zeroed page by page when first touched; zeroing it
             * eagerly here would fault in tens of MiB during boot. */
            if (!in_region(zva, zlen, OA_USER_EXT_DATA_LO,
                           OA_USER_EXT_DATA_HI)) {
                memset((void *)(unsigned long)zva, 0,
                       (unsigned long)zlen);
            }
        }
        if (dst < base) {
            base = dst;
        }
        if (dst + memsz > end) {
            end = dst + memsz;
        }
        segments++;
    }

    if (segments == 0 || entry == 0 ||
        !code_region_ok(entry) || !entry_covered) {
        return -22;
    }
    out->entry = (unsigned long)entry;
    out->base = (unsigned long)base;
    out->size = (unsigned long)(end - base);
    out->segments = segments;
    return 0;
}

int loader_load(const void *image, unsigned long size, oa_loaded_image_t *out) {
    const unsigned char *p = (const unsigned char *)image;
    if (!out || check_header(p, size) != 0) {
        return -22;
    }
    if (p[4] == ELFCLASS32) {
        return load_elf32(p, size, out);
    }
    return load_elf64(p, size, out);
}
