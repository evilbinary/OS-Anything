/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "serial.h"

#define UART0_BASE_DEFAULT 0x09000000UL
#define UART_DR    0x00
#define UART_FR    0x18
#define UART_IBRD  0x24
#define UART_FBRD  0x28
#define UART_LCR_H 0x2C
#define UART_CR    0x30
#define UART_IFLS  0x34
#define UART_IMSC  0x38
#define UART_ICR   0x44

#define UART_FR_TXFF (1u << 5)
#define UART_FR_RXFE (1u << 4)
#define UART_RXIM (1u << 4)
#define UART_RTIM (1u << 6)
#define UART_ICR_ALL 0x7FFu

#if defined(__aarch64__) || defined(__ARM_ARCH_7A__)
#define UART_DSB() __asm__ volatile("dsb sy" ::: "memory")
#else
/* ARMv5 has no DSB instruction; CP15 c7,c10,4 drains the write buffer. */
#define UART_DSB() \
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(0UL) : "memory")
#endif

static volatile unsigned int *uart =
    (volatile unsigned int *)UART0_BASE_DEFAULT;
static unsigned long g_uart_base = UART0_BASE_DEFAULT;
static unsigned long g_uart_clock;
static volatile unsigned int g_uart_lock;

static int uart_lock_usable(void) {
#if defined(OA_USER_MODE)
    /* EL0 user apps always run with MMU and D-cache enabled. */
    return 1;
#elif defined(__aarch64__)
    /* AArch64 exclusive monitors do not work while stage 1 is off/caches are
     * off (Device-nGnRnE).  Pi5 firmware hands control to the kernel with
     * MMU disabled, and the first serial_puts() happens before mmu_enable(). */
    unsigned long sctlr;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    return (sctlr & 1UL) != 0 && (sctlr & 4UL) != 0;
#else
    /* ARM32 bring-up runs single-core polled serial before enabling MMU. */
    return 0;
#endif
}

static void uart_lock(void) {
#if defined(__aarch64__)
    if (!uart_lock_usable()) {
        return;
    }
    unsigned int tmp;
    unsigned int one = 1;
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
    if (!uart_lock_usable()) {
        return;
    }
    __asm__ volatile("stlr %w0, [%1]" :: "r"(0u), "r"(&g_uart_lock)
                     : "memory");
#endif
}

int serial_init_with_base(unsigned long base, unsigned long clock) {
    if (base) {
        g_uart_base = base;
    }
    g_uart_clock = clock;
    return serial_init();
}

int serial_init(void) {
    uart = (volatile unsigned int *)g_uart_base;
    unsigned long clock = g_uart_clock;

    if (clock) {
        /* Reconfigure only when the caller knows the real UART clock. */
        uart[UART_CR / 4] = 0;
        unsigned long div = 16UL * 115200UL;
        unsigned int ibrd = (unsigned int)(clock / div);
        unsigned long rem = clock % div;
        unsigned int fbrd =
            (unsigned int)((rem * 64UL + div / 2UL) / div);
        if (fbrd > 63U) {
            fbrd = 63U;
        }
        uart[UART_IBRD / 4] = ibrd;
        uart[UART_FBRD / 4] = fbrd;
    }
    /* clock == 0: keep the firmware-programmed divisors and baud rate. */
    uart[UART_LCR_H / 4] = 0x70;
    uart[UART_CR / 4] = 0x301;
    return 0;
}

static void uart_putc_raw(char c) {
    if (c == '\n') {
        while (uart[UART_FR / 4] & UART_FR_TXFF) {
        }
        uart[UART_DR / 4] = '\r';
    }
    while (uart[UART_FR / 4] & UART_FR_TXFF) {
    }
    uart[UART_DR / 4] = (unsigned int)(unsigned char)c;
}

void serial_putc(char c) {
    uart_lock();
    uart_putc_raw(c);
    uart_unlock();
}

void serial_write(const char *s, unsigned long len) {
    if (!s) {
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
    static const unsigned long long pow10[20] = {
        10000000000000000000ULL, 1000000000000000000ULL,
        100000000000000000ULL, 10000000000000000ULL,
        1000000000000000ULL, 100000000000000ULL,
        10000000000000ULL, 1000000000000ULL,
        100000000000ULL, 10000000000ULL,
        1000000000ULL, 100000000ULL,
        10000000ULL, 1000000ULL,
        100000ULL, 10000ULL,
        1000ULL, 100ULL, 10ULL, 1ULL,
    };
    char out[20];
    int n = 0;
    int started = 0;
    for (int i = 0; i < 20; i++) {
        unsigned int digit = 0;
        unsigned long long base = pow10[i];
        while (v >= base) {
            v -= base;
            digit++;
        }
        if (digit || started || i == 19) {
            out[n++] = (char)('0' + digit);
            started = 1;
        }
    }
    if (n == 0) {
        out[n++] = '0';
    }
    serial_write(out, (unsigned long)n);
}

int serial_rx_irq_enable(void) {
    if (!uart) {
        return -1;
    }
    /* RX/TX FIFO trigger at 1/8; RXIM handles the threshold and RTIM handles
     * the receive-timeout case so a single byte still raises an interrupt. */
    uart[UART_IFLS / 4] = 0;
    uart[UART_ICR / 4] = UART_ICR_ALL;
    uart[UART_IMSC / 4] = UART_RXIM | UART_RTIM;
    UART_DSB();
    return 0;
}

int serial_rx_irq_disable(void) {
    if (!uart) {
        return -1;
    }
    uart[UART_IMSC / 4] = 0;
    uart[UART_ICR / 4] = UART_ICR_ALL;
    UART_DSB();
    return 0;
}

int serial_has_input(void) {
    return (uart[UART_FR / 4] & UART_FR_RXFE) == 0;
}

int serial_getc(void) {
    if (!serial_has_input()) {
        return -1;
    }
    return (int)(uart[UART_DR / 4] & 0xFFu);
}
