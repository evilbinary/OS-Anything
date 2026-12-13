/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * User-space PL011 console with RX interrupt notification.  The kernel maps
 * the UART MMIO page at 0x48600000 and raises MK_EVENT_UART for its owner.
 */

#include "mk.h"

#define UART_BASE 0x48600000UL
#define UART_DR 0x000
#define UART_FR 0x018
#define UART_IMSC 0x038
#define UART_ICR 0x044
#define UART_FR_RXFE (1U << 4)
#define UART_FR_TXFF (1U << 5)
#define UART_RXIM (1U << 4)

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

static void uart_rx_enable(void) {
    uart[UART_ICR / 4] = 0x7FFU;
    uart[UART_IMSC / 4] = UART_RXIM;
}

static void uart_rx_disable(void) {
    uart[UART_IMSC / 4] = 0;
    uart[UART_ICR / 4] = 0x7FFU;
}

static void console_write(mk_msg_t *msg) {
    unsigned long len = msg->words[0];
    if (len > (MK_MSG_WORDS - 1) * sizeof(unsigned long)) {
        len = (MK_MSG_WORDS - 1) * sizeof(unsigned long);
    }
    uart_write((const char *)&msg->words[1], len);
    msg->label = MK_OP_REPLY;
    msg->words[0] = len;
}

static void console_read(mk_msg_t *msg) {
    unsigned long max = msg->words[0];
    if (max > (MK_MSG_WORDS - 1) * sizeof(unsigned long)) {
        max = (MK_MSG_WORDS - 1) * sizeof(unsigned long);
    }
    char line[40];
    unsigned long n = 0;
    uart_rx_enable();
    while (n < max) {
        int c = uart_getc();
        if (c < 0) {
            mk_wait(MK_EVENT_UART);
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
    uart_rx_disable();
    msg->label = MK_OP_REPLY;
    msg->words[0] = n;
    memcpy(&msg->words[1], line, n);
}

int main(void) {
    mk_msg_t msg;
    static const char online[] = "[console] microkernel console online\n";

    uart_write(online, sizeof(online) - 1);
    mk_service_register("console", 1, MK_EP_CONSOLE);
    for (;;) {
        unsigned long events = mk_wait(MK_EVENT_IPC);
        if ((events & MK_EVENT_IPC) == 0) {
            continue;
        }
        while (mk_ipc_try_recv(MK_EP_CONSOLE, &msg) == 0) {
            if (msg.label == MK_OP_CONSOLE_WRITE) {
                console_write(&msg);
            } else if (msg.label == MK_OP_CONSOLE_READ) {
                console_read(&msg);
            } else {
                msg.label = MK_OP_REPLY;
                msg.words[0] = (unsigned long)-1;
            }
            mk_ipc_reply(&msg);
        }
    }
    mk_exit(0);
    return 0;
}
