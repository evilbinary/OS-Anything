/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * Minimal FDT parser/patcher: shrink /memory so Linux never touches the
 * hypervisor's 0x40000000..0x40200000 region, and log /chosen.
 */

#include "boot_fdt.h"
#include "serial.h"

#define FDT_MAGIC 0xD00DFEEDU
#define FDT_BEGIN_NODE 1U
#define FDT_END_NODE 2U
#define FDT_PROP 3U
#define FDT_NOP 4U
#define FDT_END 9U

typedef unsigned char fdt_u8;
typedef unsigned int fdt_u32;
typedef unsigned long fdt_u64;

static fdt_u32 fdt_be32(const fdt_u8 *p) {
    const volatile fdt_u8 *vp = p;
    return ((fdt_u32)vp[0] << 24) | ((fdt_u32)vp[1] << 16) |
           ((fdt_u32)vp[2] << 8) | (fdt_u32)vp[3];
}

static void fdt_put_be32(fdt_u8 *p, fdt_u32 v) {
    volatile fdt_u8 *vp = p;
    vp[0] = (fdt_u8)(v >> 24);
    vp[1] = (fdt_u8)(v >> 16);
    vp[2] = (fdt_u8)(v >> 8);
    vp[3] = (fdt_u8)v;
}

static int fdt_str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a++ != *b++) {
            return 0;
        }
    }
    return *a == *b;
}

static int fdt_name_has_prefix(const char *name, const char *prefix) {
    while (*prefix) {
        if (*name++ != *prefix++) {
            return 0;
        }
    }
    return *name == '\0' || *name == '@';
}

static fdt_u32 fdt_align(fdt_u32 value) {
    return (value + 3U) & ~3U;
}

static fdt_u32 fdt_str_len(const char *s) {
    fdt_u32 n = 0;
    while (s[n]) {
        n++;
    }
    return n + 1;
}

static void fdt_log_hex(fdt_u64 value) {
    serial_puts("0x");
    serial_puthex(value);
}

int boot_fdt_patch(void *dtb, unsigned long mem_base, unsigned long mem_size) {
    fdt_u8 *base = (fdt_u8 *)dtb;
    fdt_u32 totalsize;
    fdt_u32 off_struct;
    fdt_u32 off_strings;
    fdt_u32 size_struct;
    fdt_u32 size_strings;
    fdt_u32 pos;
    int depth = 0;
    int in_memory = 0;
    int patched = 0;

    if (!base) {
        return -1;
    }
    if (fdt_be32(base) != FDT_MAGIC) {
        return -1;
    }
    totalsize = fdt_be32(base + 4);
    off_struct = fdt_be32(base + 8);
    off_strings = fdt_be32(base + 12);
    size_strings = fdt_be32(base + 32);
    size_struct = fdt_be32(base + 36);
    if (totalsize == 0 || off_struct + size_struct > totalsize ||
        off_strings + size_strings > totalsize) {
        return -1;
    }

    pos = off_struct;
    while (pos + 4 <= off_struct + size_struct) {
        fdt_u32 token = fdt_be32(base + pos);
        pos += 4;
        if (token == FDT_BEGIN_NODE) {
            const char *name = (const char *)(base + pos);
            fdt_u32 len = fdt_str_len(name);
            depth++;
            if (depth == 2 && fdt_name_has_prefix(name, "memory")) {
                in_memory = 1;
            }
            pos += fdt_align(len);
        } else if (token == FDT_END_NODE) {
            if (depth == 2 && in_memory) {
                in_memory = 0;
            }
            if (depth > 0) {
                depth--;
            }
        } else if (token == FDT_PROP) {
            fdt_u32 len;
            fdt_u32 nameoff;
            const char *pname;
            if (pos + 8 > off_struct + size_struct) {
                break;
            }
            len = fdt_be32(base + pos);
            nameoff = fdt_be32(base + pos + 4);
            pos += 8;
            if (nameoff >= size_strings) {
                break;
            }
            pname = (const char *)(base + off_strings + nameoff);
            if (in_memory && depth == 2 && fdt_str_eq(pname, "reg") &&
                len >= 16) {
                /* #address-cells = 2, #size-cells = 2 */
                fdt_put_be32(base + pos + 0, (fdt_u32)(mem_base >> 32));
                fdt_put_be32(base + pos + 4, (fdt_u32)mem_base);
                fdt_put_be32(base + pos + 8, (fdt_u32)(mem_size >> 32));
                fdt_put_be32(base + pos + 12, (fdt_u32)mem_size);
                patched = 1;
            }
            pos += fdt_align(len);
        } else if (token == FDT_NOP) {
            continue;
        } else if (token == FDT_END) {
            break;
        } else {
            break;
        }
    }
    return patched ? 0 : -1;
}

int boot_fdt_log_chosen(void *dtb) {
    fdt_u8 *base = (fdt_u8 *)dtb;
    fdt_u32 off_struct;
    fdt_u32 off_strings;
    fdt_u32 size_struct;
    fdt_u32 size_strings;
    fdt_u32 pos;
    int depth = 0;
    int in_chosen = 0;
    int found = 0;

    if (!base || fdt_be32(base) != FDT_MAGIC) {
        return -1;
    }
    off_struct = fdt_be32(base + 8);
    off_strings = fdt_be32(base + 12);
    size_strings = fdt_be32(base + 32);
    size_struct = fdt_be32(base + 36);
    pos = off_struct;
    while (pos + 4 <= off_struct + size_struct) {
        fdt_u32 token = fdt_be32(base + pos);
        pos += 4;
        if (token == FDT_BEGIN_NODE) {
            const char *name = (const char *)(base + pos);
            depth++;
            if (depth == 2 && fdt_str_eq(name, "chosen")) {
                in_chosen = 1;
            }
            pos += fdt_align(fdt_str_len(name));
        } else if (token == FDT_END_NODE) {
            if (depth == 2 && in_chosen) {
                in_chosen = 0;
            }
            if (depth > 0) {
                depth--;
            }
        } else if (token == FDT_PROP) {
            fdt_u32 len;
            fdt_u32 nameoff;
            const char *pname;
            if (pos + 8 > off_struct + size_struct) {
                break;
            }
            len = fdt_be32(base + pos);
            nameoff = fdt_be32(base + pos + 4);
            pos += 8;
            if (nameoff < size_strings && in_chosen && depth == 2) {
                pname = (const char *)(base + off_strings + nameoff);
                if (fdt_str_eq(pname, "bootargs") && len > 0) {
                    const char *value = (const char *)(base + pos);
                    fdt_u32 n = 0;
                    serial_puts("[hyp] bootargs=");
                    while (n < len && value[n]) {
                        serial_putc(value[n++]);
                    }
                    serial_putc('\n');
                    found = 1;
                } else if (fdt_str_eq(pname, "linux,initrd-start") && len >= 4) {
                    fdt_u64 v = fdt_be32(base + pos);
                    if (len >= 8) {
                        v = ((fdt_u64)fdt_be32(base + pos) << 32) |
                            (fdt_u64)fdt_be32(base + pos + 4);
                    }
                    serial_puts("[hyp] initrd-start=");
                    fdt_log_hex(v);
                    serial_putc('\n');
                    found = 1;
                } else if (fdt_str_eq(pname, "linux,initrd-end") && len >= 4) {
                    fdt_u64 v = fdt_be32(base + pos);
                    if (len >= 8) {
                        v = ((fdt_u64)fdt_be32(base + pos) << 32) |
                            (fdt_u64)fdt_be32(base + pos + 4);
                    }
                    serial_puts("[hyp] initrd-end=");
                    fdt_log_hex(v);
                    serial_putc('\n');
                    found = 1;
                }
            }
            pos += fdt_align(len);
        } else if (token == FDT_NOP) {
            continue;
        } else if (token == FDT_END) {
            break;
        } else {
            break;
        }
    }
    return found ? 0 : -1;
}
