/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "serial.h"
#include "kernel.h"

/* PE/COFF targets reference _fltused when floating point is emitted. */
int _fltused = 0;

typedef unsigned long long u64;
typedef unsigned short u16;
typedef unsigned char u8;

typedef void *EFI_HANDLE;
typedef void *EFI_SYSTEM_TABLE;
typedef u64 EFI_STATUS;

static inline void outb(u16 port, u8 val) {
    __asm__ volatile("outb %0, %1" :: "a"(val), "Nd"(port));
}

static inline u8 inb(u16 port) {
    u8 r;
    __asm__ volatile("inb %1, %0" : "=a"(r) : "Nd"(port));
    return r;
}

void oa_serial_init(void) {
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x80);
    outb(0x3F8 + 0, 0x03);
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);
    outb(0x3F8 + 2, 0xC7);
    outb(0x3F8 + 4, 0x0B);
}

void oa_serial_putc(char c) {
    while ((inb(0x3F8 + 5) & 0x20) == 0) {
    }
    outb(0x3F8, (u8)c);
}

void oa_serial_puts(const char *s) {
    while (*s) {
        oa_serial_putc(*s++);
    }
}

void oa_serial_putu(unsigned long long v) {
    char buf[32];
    int i = 0;
    if (v == 0) {
        oa_serial_putc('0');
        return;
    }
    while (v > 0 && i < (int)sizeof(buf)) {
        buf[i++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    while (i > 0) {
        oa_serial_putc(buf[--i]);
    }
}

#define OA_BANNER_PUTS oa_serial_puts
#define OA_BANNER_PUTU oa_serial_putu
#include "boot_banner.h"

void oa_serial_putf(double v, int prec) {
    if (v < 0.0) {
        oa_serial_putc('-');
        v = -v;
    }
    unsigned long long ip = (unsigned long long)v;
    oa_serial_putu(ip);
    if (prec > 0) {
        oa_serial_putc('.');
        double frac = v - (double)ip;
        for (int i = 0; i < prec; i++) {
            frac *= 10.0;
            int d = (int)frac;
            if (d < 0) d = 0;
            if (d > 9) d = 9;
            oa_serial_putc((char)('0' + d));
            frac -= (double)d;
        }
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st) {
    (void)image;
    (void)st;

    oa_serial_init();
    oa_boot_banner(0, 0);
    oa_serial_puts("[oa] boot: UEFI unikernel\n");
    oa_boot_info_t info = {0};
    kernel_main(&info);
    oa_serial_puts("[oa] halt\n");

    for (;;) {
        __asm__ volatile("hlt");
    }
}
