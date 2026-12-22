/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * SC8280XP / MateBook E Go UART17 (GENI QUP2, 0x00884000) TX-only console.
 *
 * There is no usable PL011 on this board and UEFI ConOut is unavailable once
 * Boot Services are gone.  The UEFI firmware has already brought up the QUP
 * clock, TLMM pinmux and 115200 baud; this driver reproduces the minimal raw
 * TX command/packing sequence used by YiYiYa's platform_raw_putc()/EwokOS,
 * including the firmware 1-byte vs 4-byte packing detection at 0x260.
 * RX is intentionally absent: keyboard/touch input arrives later via USB HID.
 */

#include "serial.h"
#include "ascii_font8x16.h"

typedef unsigned char u8;
typedef unsigned int u32;

#if defined(__aarch64__) && !defined(OA_USER_MODE)
/* Early kernel screen console for SC8280XP bring-up (no UART adapter on
 * tablet hardware).  The boot page tables identity-map the GOP framebuffer
 * (0xC6200000, 1600x2560, stride 6400) as Device memory. */
#define KFB_PHYS 0xC6200000UL
#define KFB_WIDTH 1600u
#define KFB_HEIGHT 2560u
#define KFB_STRIDE 6400u
#define KFB_SCALE 2u
#define KFB_CHAR_W (8u * KFB_SCALE)
#define KFB_CHAR_H (16u * KFB_SCALE)
#define KFB_COLS (KFB_WIDTH / KFB_CHAR_W)
#define KFB_ROWS (KFB_HEIGHT / KFB_CHAR_H)
#define KFB_BG 0xFF0A1018u
#define KFB_FG 0xFFF5F7FAu

static int g_kfb_ready;
static unsigned int g_kfb_col;
static unsigned int g_kfb_row;

static void kfb_pixel(unsigned int x, unsigned int y, unsigned int color) {
    if (x >= KFB_WIDTH || y >= KFB_HEIGHT) {
        return;
    }
    volatile unsigned int *row =
        (volatile unsigned int *)(KFB_PHYS + (unsigned long)y * KFB_STRIDE);
    row[x] = color;
}

static void kfb_clear(void) {
    for (unsigned int y = 0; y < KFB_HEIGHT; y++) {
        volatile unsigned int *row =
            (volatile unsigned int *)(KFB_PHYS +
                                      (unsigned long)y * KFB_STRIDE);
        for (unsigned int x = 0; x < KFB_WIDTH; x++) {
            row[x] = KFB_BG;
        }
    }
    __asm__ volatile("dsb sy" ::: "memory");
    g_kfb_ready = 1;
}

static void kfb_newline(void) {
    g_kfb_col = 0;
    g_kfb_row++;
    if (g_kfb_row >= KFB_ROWS) {
        kfb_clear();
        g_kfb_col = 0;
        g_kfb_row = 0;
    }
}

static void kfb_putc(char ch) {
    if (!g_kfb_ready) {
        kfb_clear();
    }
    if (ch == '\r') {
        return;
    }
    if (ch == '\n') {
        kfb_newline();
        return;
    }
    if (ch == '\b') {
        if (g_kfb_col > 0) {
            g_kfb_col--;
        }
        return;
    }
    unsigned int idx = (unsigned char)ch;
    if (idx < 32u || idx > 126u) {
        idx = '?';
    }
    const unsigned char *glyph = gfx_font8x16[idx - 32u];
    unsigned int x0 = g_kfb_col * KFB_CHAR_W;
    unsigned int y0 = g_kfb_row * KFB_CHAR_H;
    for (unsigned int gy = 0; gy < 16u; gy++) {
        unsigned char bits = glyph[gy];
        for (unsigned int gx = 0; gx < 8u; gx++) {
            unsigned int color = (bits & (0x80u >> gx)) ? KFB_FG : KFB_BG;
            for (unsigned int sy = 0; sy < KFB_SCALE; sy++) {
                for (unsigned int sx = 0; sx < KFB_SCALE; sx++) {
                    kfb_pixel(x0 + gx * KFB_SCALE + sx,
                              y0 + gy * KFB_SCALE + sy, color);
                }
            }
        }
    }
    g_kfb_col++;
    if (g_kfb_col >= KFB_COLS) {
        kfb_newline();
    }
}
#endif

static unsigned long g_uart_base;
static volatile u32 g_uart_lock;

static inline void uart_wr(u32 off, u32 value) {
    *(volatile u32 *)(unsigned long)(g_uart_base + off) = value;
}

static inline u32 uart_rd(u32 off) {
    return *(volatile u32 *)(unsigned long)(g_uart_base + off);
}

#if defined(OA_USER_MODE)
static void uart_lock(void) {
    u32 tmp;
    u32 one = 1;
    __asm__ volatile(
        "1:\n"
        "ldaxr %w0, [%1]\n"
        "cbnz %w0, 1b\n"
        "stxr %w0, %w2, [%1]\n"
        "cbnz %w0, 1b\n"
        : "=&r"(tmp)
        : "r"(&g_uart_lock), "r"(one)
        : "memory");
}

static void uart_unlock(void) {
    __asm__ volatile("stlr %w0, [%1]" :: "r"(0u), "r"(&g_uart_lock)
                     : "memory");
}
#else
static void uart_lock(void) {
#if defined(__aarch64__)
    unsigned long sctlr;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    if ((sctlr & 1UL) == 0 || (sctlr & 4UL) == 0) {
        return;
    }
    u32 tmp;
    u32 one = 1;
    __asm__ volatile(
        "1:\n"
        "ldaxr %w0, [%1]\n"
        "cbnz %w0, 1b\n"
        "stxr %w0, %w2, [%1]\n"
        "cbnz %w0, 1b\n"
        : "=&r"(tmp)
        : "r"(&g_uart_lock), "r"(one)
        : "memory");
#endif
}

static void uart_unlock(void) {
#if defined(__aarch64__)
    unsigned long sctlr;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    if ((sctlr & 1UL) == 0 || (sctlr & 4UL) == 0) {
        return;
    }
    __asm__ volatile("stlr %w0, [%1]" :: "r"(0u), "r"(&g_uart_lock)
                     : "memory");
#endif
}
#endif

static int uart_poll(u32 off, u32 mask, int set) {
    for (volatile u32 i = 0; i < 200000u; i++) {
        u32 v = uart_rd(off);
        if (((v & mask) != 0) == (set != 0)) {
            return 0;
        }
    }
    return -1;
}

static void uart_geni_tx(char c) {
    u32 pack;
    u32 word;

    uart_wr(0x80c, 2u);
    uart_wr(0x618, (1u << 0) | (1u << 5) | (1u << 30));
    uart_wr(0x270, 1u);
    uart_wr(0x600, 1u << 27); /* UART_START_TX */
    if (uart_poll(0x610, 1u << 30, 1) != 0) {
        uart_wr(0x604, 1u << 1);
        uart_wr(0x618, 1u << 5);
        return;
    }
    pack = uart_rd(0x260);
    word = (pack & 0x0f) ? ((u32)(u8)c << 24) : (u32)(u8)c;
    uart_wr(0x700, word);
    uart_wr(0x618, 1u << 30);
    if (uart_poll(0x610, 1u << 0, 1) != 0) {
        uart_wr(0x604, 1u << 1);
        uart_wr(0x618, 1u << 5);
    }
    uart_wr(0x618, 1u << 0);
}

int serial_init_with_base(unsigned long base, unsigned long clock) {
    (void)clock;
    if (base) {
        g_uart_base = base;
    }
    return serial_init();
}

int serial_init(void) {
    /* UEFI firmware already configured UART17 speed/packing; do not touch
     * baud divisors or reset the QUP engine here. */
    return g_uart_base ? 0 : -22;
}

static void uart_putc_raw(char c) {
#if defined(__aarch64__) && !defined(OA_USER_MODE)
    kfb_putc(c);
#endif
    if (c == '\n') {
        uart_geni_tx('\r');
    }
    uart_geni_tx(c);
}

void serial_putc(char c) {
    if (!g_uart_base) {
        return;
    }
    uart_lock();
    uart_putc_raw(c);
    uart_unlock();
}

void serial_write(const char *s, unsigned long len) {
    if (!s || !g_uart_base) {
        return;
    }
    uart_lock();
    for (unsigned long i = 0; i < len; i++) {
        uart_putc_raw(s[i]);
    }
    uart_unlock();
}

void serial_puts(const char *s) {
    if (!s) {
        return;
    }
    unsigned long len = 0;
    while (s[len]) {
        len++;
    }
    serial_write(s, len);
}

void serial_puthex(unsigned long long v) {
    char buf[16];
    int n = 0;
    if (v == 0) {
        serial_putc('0');
        return;
    }
    while (v && n < (int)sizeof(buf)) {
        unsigned int d = (unsigned int)(v & 0xFU);
        buf[n++] = (char)(d < 10U ? ('0' + d) : ('a' + d - 10U));
        v >>= 4;
    }
    char out[16];
    int i = 0;
    while (n > 0) {
        out[i++] = buf[--n];
    }
    serial_write(out, (unsigned long)i);
}

void serial_putu(unsigned long long v) {
    char buf[24];
    int n = 0;
    if (v == 0) {
        serial_putc('0');
        return;
    }
    while (v && n < (int)sizeof(buf)) {
        buf[n++] = (char)('0' + (unsigned int)(v % 10ULL));
        v /= 10ULL;
    }
    char out[24];
    int i = 0;
    while (n > 0) {
        out[i++] = buf[--n];
    }
    serial_write(out, (unsigned long)i);
}

int serial_rx_irq_enable(void) {
    return 0;
}

int serial_rx_irq_disable(void) {
    return 0;
}

int serial_has_input(void) {
    return 0;
}

int serial_getc(void) {
    return -1;
}
