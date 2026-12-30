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
#define ET_EXEC 2
#define ET_DYN 3
#define EM_ARM 40
#define EM_X86_64 62
#define EM_AARCH64 183
#if defined(__x86_64__) || defined(_M_X64)
#define OA_ELF64_HOST_MACHINE EM_X86_64
#else
#define OA_ELF64_HOST_MACHINE EM_AARCH64
#endif
#define PT_LOAD 1
#define PT_DYNAMIC 2
#define DT_NULL 0
#define DT_PLTRELSZ 2
#define DT_SYMTAB 6
#define DT_RELA 7
#define DT_RELASZ 8
#define DT_RELAENT 9
#define DT_SYMENT 11
#define DT_PLTREL 20
#define DT_JMPREL 23
#define R_AARCH64_NONE 0
#define R_AARCH64_ABS64 257
#define R_AARCH64_GLOB_DAT 1025
#define R_AARCH64_JUMP_SLOT 1026
#define R_AARCH64_RELATIVE 1027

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

static void wr64(unsigned char *p, u64 value) {
    for (int i = 0; i < 8; i++) {
        p[i] = (unsigned char)(value >> (8 * i));
    }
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

static int apply_elf64_rela_table(u64 rela, u64 relasz, u64 relaent,
                                  u64 symtab, u64 syment, u64 image_lo,
                                  u64 image_hi) {
    if (relasz == 0) {
        return 0;
    }
    if (rela == 0 || relaent < 24 || (relasz % relaent) != 0 ||
        rela < image_lo || rela > image_hi || relasz > image_hi - rela) {
        return -22;
    }
    const unsigned char *rel = (const unsigned char *)(unsigned long)rela;
    for (u64 off = 0; off < relasz; off += relaent) {
        const unsigned char *r = rel + off;
        u64 r_offset = rd64(r);
        u64 r_info = rd64(r + 8);
        u64 addend = rd64(r + 16);
        u32 type = (u32)(r_info & 0xffffffffUL);
        u64 sym_index = r_info >> 32;
        if (type == R_AARCH64_NONE) {
            continue;
        }
        if (r_offset < image_lo || r_offset > image_hi ||
            image_hi - r_offset < 8) {
            return -22;
        }
        unsigned char *target = (unsigned char *)(unsigned long)r_offset;
        if (type == R_AARCH64_RELATIVE) {
            /* ET_DYN images linked at fixed user VAs already carry absolute
             * offsets in r_addend; the load bias is zero. */
            wr64(target, addend);
        } else if (type == R_AARCH64_ABS64 ||
                   type == R_AARCH64_GLOB_DAT ||
                   type == R_AARCH64_JUMP_SLOT) {
            if (symtab == 0 || syment < 24 || symtab < image_lo ||
                symtab >= image_hi) {
                return -22;
            }
            u64 sym_addr = symtab + sym_index * syment;
            if (sym_addr < symtab || sym_addr > image_hi ||
                image_hi - sym_addr < 24) {
                return -22;
            }
            const unsigned char *sym =
                (const unsigned char *)(unsigned long)sym_addr;
            u16 shndx = rd16(sym + 6);
            u64 value = rd64(sym + 8);
            if (shndx == 0) {
                unsigned int bind = (unsigned int)(sym[4] >> 4);
                if (bind == 2) {
                    /* Undefined weak references resolve to zero. */
                    wr64(target, addend);
                    continue;
                }
                return -22;
            }
            wr64(target, value + addend);
        } else {
            return -22;
        }
    }
    return 0;
}

static int apply_elf64_relocations(u64 dyn_vaddr, u64 image_lo,
                                   u64 image_hi) {
    if (dyn_vaddr < image_lo || dyn_vaddr >= image_hi ||
        image_hi - dyn_vaddr < 16) {
        return -22;
    }
    u64 rela = 0;
    u64 relasz = 0;
    u64 relaent = 24;
    u64 jmprel = 0;
    u64 pltrelsz = 0;
    u64 pltrel = 7;
    u64 symtab = 0;
    u64 syment = 24;
    const unsigned char *dyn = (const unsigned char *)(unsigned long)dyn_vaddr;
    u64 dyn_limit = image_hi - dyn_vaddr;
    for (u64 off = 0; off + 16 <= dyn_limit; off += 16) {
        u64 tag = rd64(dyn + off);
        u64 val = rd64(dyn + off + 8);
        if (tag == DT_NULL) {
            break;
        }
        if (tag == DT_RELA) {
            rela = val;
        } else if (tag == DT_RELASZ) {
            relasz = val;
        } else if (tag == DT_RELAENT) {
            relaent = val;
        } else if (tag == DT_JMPREL) {
            jmprel = val;
        } else if (tag == DT_PLTRELSZ) {
            pltrelsz = val;
        } else if (tag == DT_PLTREL) {
            pltrel = val;
        } else if (tag == DT_SYMTAB) {
            symtab = val;
        } else if (tag == DT_SYMENT) {
            syment = val;
        }
    }
    int rc = apply_elf64_rela_table(rela, relasz, relaent, symtab, syment,
                                    image_lo, image_hi);
    if (rc != 0) {
        return rc;
    }
    if (pltrelsz != 0) {
        if (pltrel != 7) {
            return -22;
        }
        rc = apply_elf64_rela_table(jmprel, pltrelsz, relaent, symtab,
                                    syment, image_lo, image_hi);
        if (rc != 0) {
            return rc;
        }
    }
    return 0;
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
    u64 dyn_vaddr = 0;
    int segments = 0;
    int entry_covered = 0;

    if (phoff > size || phentsize < 56 ||
        (u64)phnum > (size - phoff) / phentsize) {
        return -22;
    }

    for (u16 i = 0; i < phnum; i++) {
        const unsigned char *ph = p + phoff + (u64)i * phentsize;
        u32 ph_type = rd32(ph);
        if (ph_type == PT_DYNAMIC) {
            dyn_vaddr = rd64(ph + 16);
            continue;
        }
        if (ph_type != PT_LOAD) {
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
    if (rd16(p + 16) == ET_DYN && dyn_vaddr != 0) {
        int rrc = apply_elf64_relocations(dyn_vaddr, base, end);
        if (rrc != 0) {
            return rrc;
        }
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
