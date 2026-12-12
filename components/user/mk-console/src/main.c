/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * User-space PL011 console.  The kernel maps the UART MMIO page at
 * 0x48600000; this task never calls kernel debug read/write syscalls.
 */

#include "mk.h"

#define UART_BASE 0x48600000UL
#define UART_DR 0x000
#define UART_FR 0x018
#define UART_FR_RXFE (1U << 4)
#define UART_FR_TXFF (1U << 5)

static volatile unsigned int *const uart = (volatile unsigned int *)UART_BASE;

static void uart_putc(char c) {
    while (uart[UART_FR / 4] & UART_FR_TXFF) {
    }
    uart[UART_DR / 4] = (unsigned int)(unsigned char)c;
}

static void uart_write(const char *text, unsigned long len) {
    for (unsigned long i = 0; i < len; i++) {
        uart_putc(text[i]);
    }
}

static int uart_getc(void) {
    if (uart[UART_FR / 4] & UART_FR_RXFE) {
        return -1;
    }
    return (int)(uart[UART_DR / 4] & 0xFFU);
}

int main(void) {
    mk_msg_t msg;
    static const char online[] = "[console] microkernel console online\n";

    uart_write(online, sizeof(online) - 1);
    for (;;) {
        if (mk_ipc_recv(MK_EP_CONSOLE, &msg) < 0) {
            break;
        }
        if (msg.label == MK_OP_CONSOLE_WRITE) {
            unsigned long len = msg.words[0];
            if (len > (MK_MSG_WORDS - 1) * sizeof(unsigned long)) {
                len = (MK_MSG_WORDS - 1) * sizeof(unsigned long);
            }
            uart_write((const char *)&msg.words[1], len);
            msg.label = MK_OP_REPLY;
            msg.words[0] = len;
        } else if (msg.label == MK_OP_CONSOLE_READ) {
            unsigned long max = msg.words[0];
            if (max > (MK_MSG_WORDS - 1) * sizeof(unsigned long)) {
                max = (MK_MSG_WORDS - 1) * sizeof(unsigned long);
            }
            char line[40];
            unsigned long n = 0;
            while (n < max) {
                int c = uart_getc();
                if (c < 0) {
                    mk_yield();
                    continue;
                }
                if (c == '\r' || c == '\n') {
                    uart_putc('\n');
                    break;
                }
                if (c == 8 || c == 127) {
                    if (n > 0) {
                        n--;
                        uart_write("\b \b", 3);
                    }
                    continue;
                }
                line[n++] = (char)c;
                uart_putc((char)c);
            }
            msg.label = MK_OP_REPLY;
            msg.words[0] = n;
            memcpy(&msg.words[1], line, n);
        } else {
            msg.label = MK_OP_REPLY;
            msg.words[0] = (unsigned long)-1;
        }
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
