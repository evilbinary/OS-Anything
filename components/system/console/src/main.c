/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * User-space console built on serial.v1.  The kernel maps the UART MMIO page
 * at 0x48600000, routes the UART IRQ and raises OA_EVENT_UART for this owner;
 * the PL011 register access itself comes from the uart-pl011 user driver.
 */

#include "fb_console.h"
#include "libuser.h"
#include "runtime.h"
#include "service_client.h"
#include "oa_config.h"
#include "serial.h"

#include <string.h>

#define UART_BASE 0x48600000UL
#define UART_RX_SIZE 2048
#define CONSOLE_LINE_MAX ((OA_IPC_MSG_WORDS - 1) * sizeof(unsigned long))

static unsigned char g_rx[UART_RX_SIZE];
static unsigned int g_rx_head;
static unsigned int g_rx_tail;

static int g_read_pending;
static oa_ipc_msg_t g_read_msg;
static char g_read_line[CONSOLE_LINE_MAX];
static unsigned long g_read_len;
static unsigned long g_read_max;
static int g_log_enabled = 1;

static void uart_write(const char *text, unsigned long len) {
    serial_write(text, len);
}

static void log_forward(const char *text, unsigned long len) {
    unsigned long max = (OA_IPC_MSG_WORDS - 1) * sizeof(unsigned long);
    while (len > 0) {
        unsigned long chunk = len > max ? max : len;
        oa_ipc_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = OA_IPC_OP_LOG_WRITE;
        oa_ipc_msg_set(&msg, text, chunk);
        long rc = rt_ipc_send(OA_EP_LOG, &msg);
        if (rc < 0) {
            return;
        }
        text += chunk;
        len -= chunk;
    }
}

static void console_emit(const char *text, unsigned long len) {
    if (!g_log_enabled) {
        return;
    }
    uart_write(text, len);
    fb_console_write(text, len);
    log_forward(text, len);
}

static void uart_drain(void) {
    int c;
    while ((c = serial_getc()) >= 0) {
        unsigned int next = (g_rx_head + 1) % UART_RX_SIZE;
        if (next == g_rx_tail) {
            g_rx_tail = (g_rx_tail + 1) % UART_RX_SIZE;
        }
        g_rx[g_rx_head] = (unsigned char)c;
        g_rx_head = next;
    }
}

static int rx_getc(void) {
    if (g_rx_head == g_rx_tail) {
        return -1;
    }
    int c = (int)g_rx[g_rx_tail];
    g_rx_tail = (g_rx_tail + 1) % UART_RX_SIZE;
    return c;
}

static void uart_rx_enable(void) {
    serial_rx_irq_enable();
}

static void uart_rx_disable(void) {
    serial_rx_irq_disable();
}

static void console_write(oa_ipc_msg_t *msg) {
    unsigned long len = msg->words[0];
    if (len > (OA_IPC_MSG_WORDS - 1) * sizeof(unsigned long)) {
        len = (OA_IPC_MSG_WORDS - 1) * sizeof(unsigned long);
    }
    console_emit((const char *)&msg->words[1], len);
    msg->label = OA_IPC_OP_REPLY;
    msg->words[0] = len;
}

static void console_finish_read(void) {
    if (!g_read_pending) {
        return;
    }
    g_read_msg.label = OA_IPC_OP_REPLY;
    g_read_msg.words[0] = g_read_len;
    if (g_read_len > 0) {
        memcpy(&g_read_msg.words[1], g_read_line, g_read_len);
    }
    g_read_pending = 0;
    rt_ipc_reply(&g_read_msg);
}

static void console_process_input(void) {
    if (!g_read_pending) {
        return;
    }
    while (g_read_len < g_read_max) {
        int c = rx_getc();
        if (c < 0) {
            break;
        }
        if (c == '\r' || c == '\n') {
            serial_putc('\n');
            console_finish_read();
            return;
        }
        if (c == 8 || c == 127) {
            if (g_read_len > 0) {
                g_read_len--;
                uart_write("\b \b", 3);
            }
            continue;
        }
        g_read_line[g_read_len++] = (char)c;
        serial_putc((char)c);
    }
    if (g_read_pending && g_read_len >= g_read_max) {
        console_finish_read();
    }
}

static int console_read_begin(oa_ipc_msg_t *msg) {
    if (g_read_pending) {
        msg->label = OA_IPC_OP_REPLY;
        msg->words[0] = 0;
        return 1;
    }
    unsigned long max = msg->words[0];
    if (max > CONSOLE_LINE_MAX) {
        max = CONSOLE_LINE_MAX;
    }
    g_read_msg = *msg;
    g_read_len = 0;
    g_read_max = max;
    g_read_pending = 1;
    uart_drain();
    console_process_input();
    return 0;
}

static void format_utc_date(long long ms, char *out, unsigned long cap) {
    if (ms < 0) {
        ms = 0;
    }
    long long sec = ms / 1000;
    int ss = (int)(sec % 60);
    long long min = sec / 60;
    int mi = (int)(min % 60);
    long long hr = min / 60;
    int hh = (int)(hr % 24);
    long long days = hr / 24;
    long long z = days + 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned int doe = (unsigned int)(z - era * 146097);
    unsigned int yoe =
        (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long year = (long long)yoe + era * 400;
    unsigned int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned int mp = (5 * doy + 2) / 153;
    unsigned int day = doy - (153 * mp + 2) / 5 + 1;
    unsigned int month = mp + (mp < 10 ? 3 : -9);
    year += month <= 2;
    (void)oa_snprintf(out, cap, "%04d-%02d-%02d %02d:%02d:%02d UTC",
                      (int)year, (int)month, (int)day, hh, mi, ss);
}

int main(void) {
    oa_ipc_msg_t msg;

    serial_init_with_base(UART_BASE, 0);
    int fb_debug = oa_instance_config_get_int("console", "config.fb_debug", -1);
    if (fb_debug < 0) {
        fb_debug = oa_instance_config_get_int("console", "fb_debug", 0);
    }
    fb_console_init(fb_debug);
    int log_enable =
        oa_instance_config_get_int("console", "config.log_enable", -1);
    if (log_enable < 0) {
        log_enable = oa_instance_config_get_int("console", "log_enable", 1);
    }
    g_log_enabled = log_enable != 0;
    char date[32];
    format_utc_date(oa_clock_ms_for(0), date, sizeof(date));
    char online[128];
    int online_len = oa_snprintf(
        online, sizeof(online),
        "[console] microkernel console online t=%ldms date=%s\n",
        rt_monotonic_ms(), date);
    if (online_len > 0) {
        unsigned long n = (unsigned long)online_len < sizeof(online)
                              ? (unsigned long)online_len
                              : sizeof(online) - 1;
        console_emit(online, n);
    }
    oa_service_register("console", 1, OA_EP_CONSOLE);
    uart_rx_enable();
    long irq = rt_irq_attach(OA_IRQ_ROLE_UART, OA_EVENT_UART);
    if (irq < 0) {
        static const char no_irq[] = "[console] irq attach failed\n";
        console_emit(no_irq, sizeof(no_irq) - 1);
    }
    for (;;) {
        unsigned long events = rt_wait(OA_EVENT_IPC | OA_EVENT_UART);
        if (events & OA_EVENT_UART) {
            uart_drain();
            console_process_input();
        }
        if ((events & OA_EVENT_IPC) == 0) {
            continue;
        }
        while (rt_ipc_try_recv(OA_EP_CONSOLE, &msg) == 0) {
            if (msg.label == OA_IPC_OP_CONSOLE_WRITE) {
                console_write(&msg);
                rt_ipc_reply(&msg);
            } else if (msg.label == OA_IPC_OP_CONSOLE_WRITE_ASYNC) {
                console_write(&msg);
                /* one-way send: no reply slot exists */
            } else if (msg.label == OA_IPC_OP_CONSOLE_READ) {
                if (console_read_begin(&msg)) {
                    rt_ipc_reply(&msg);
                }
            } else {
                msg.label = OA_IPC_OP_REPLY;
                msg.words[0] = (unsigned long)-1;
                rt_ipc_reply(&msg);
            }
        }
    }
    rt_exit(0);
    return 0;
}
