/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * User-space console built on serial.v1.  The kernel maps the UART MMIO page
 * at 0x48600000, routes the UART IRQ and raises MK_EVENT_UART for this owner;
 * the PL011 register access itself comes from the uart-pl011 user driver.
 */

#include "fb_console.h"
#include "fs.h"
#include "libuser.h"
#include "mk.h"
#include "oa_config.h"
#include "serial.h"

#define UART_BASE 0x48600000UL
#define UART_RX_SIZE 2048
#define CONSOLE_LINE_MAX ((MK_MSG_WORDS - 1) * sizeof(unsigned long))

static unsigned char g_rx[UART_RX_SIZE];
static unsigned int g_rx_head;
static unsigned int g_rx_tail;

static int g_read_pending;
static mk_msg_t g_read_msg;
static char g_read_line[CONSOLE_LINE_MAX];
static unsigned long g_read_len;
static unsigned long g_read_max;

#define LOG_BUF_SIZE 65536UL
static char g_log_buf[LOG_BUF_SIZE];
static unsigned long g_log_len;
static unsigned long g_log_written;
static unsigned long g_log_synced;
static int g_log_fd = -1;
static const char *g_log_path;
static long g_log_retry_ms;
#define LOG_SYNC_CHUNK 4096UL
#define LOG_RETRY_BACKOFF_MS 2000L

static void uart_write(const char *text, unsigned long len) {
    serial_write(text, len);
}

static void log_file_backoff(void) {
    if (g_log_fd >= 0) {
        (void)fs_close(g_log_fd);
        g_log_fd = -1;
    }
    /* Keep g_log_buf: early boot logs are produced before VFS has mounted
     * /fat.  Retry the whole buffered window once the log file is available
     * instead of discarding it. */
    g_log_written = 0;
    g_log_synced = 0;
    long now = mk_monotonic_ms();
    g_log_retry_ms = now > 0 ? now + LOG_RETRY_BACKOFF_MS : 0;
}

static void log_file_flush(int force) {
    if (!g_log_path || !g_log_path[0] || g_log_len == 0) {
        return;
    }
    long now = mk_monotonic_ms();
    if (g_log_retry_ms != 0 && now > 0) {
        if (now < g_log_retry_ms) {
            return;
        }
        g_log_retry_ms = 0;
    }
    if (g_log_fd < 0) {
        /* The ESP image ships a preallocated zero-filled BOOTLOG.TXT.  Keep
         * its size fixed and overwrite from offset 0 so FAT metadata does not
         * need rewriting for every 128-byte log chunk; fsync then only has to
         * push the already-allocated data sectors. */
        long fd = fs_open(g_log_path, FS_O_WRONLY | FS_O_CREAT);
        if (fd < 0) {
            log_file_backoff();
            return;
        }
        (void)fs_lseek(fd, 0, FS_SEEK_SET);
        g_log_fd = (int)fd;
        g_log_written = 0;
        g_log_synced = 0;
    }
    if (g_log_written < g_log_len) {
        long n = fs_write(g_log_fd, g_log_buf + g_log_written,
                          g_log_len - g_log_written);
        if (n < 0) {
            log_file_backoff();
            return;
        }
        g_log_written += (unsigned long)n;
    }
    if (g_log_written != g_log_synced &&
        (force || g_log_written - g_log_synced >= LOG_SYNC_CHUNK)) {
        if (fs_fsync(g_log_fd) < 0) {
            log_file_backoff();
            return;
        }
        g_log_synced = g_log_written;
    }
    if (g_log_written == g_log_len && g_log_synced == g_log_len) {
        g_log_len = 0;
        g_log_written = 0;
        g_log_synced = 0;
    }
}

static void console_emit(const char *text, unsigned long len) {
    uart_write(text, len);
    fb_console_write(text, len);
    if (!g_log_path || !g_log_path[0] || len == 0) {
        return;
    }
    if (g_log_len >= LOG_BUF_SIZE) {
        log_file_flush(0);
        if (g_log_len >= LOG_BUF_SIZE) {
            return;
        }
    }
    if (len > LOG_BUF_SIZE - g_log_len) {
        len = LOG_BUF_SIZE - g_log_len;
    }
    memcpy(g_log_buf + g_log_len, text, len);
    g_log_len += len;
    /* Async console bursts (WCN boot) are drained with cheap memcpy; flush
     * in small batches so the console keeps up without blocking the sender. */
    if (g_log_len >= 128UL) {
        log_file_flush(0);
    }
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

static void console_write(mk_msg_t *msg) {
    unsigned long len = msg->words[0];
    if (len > (MK_MSG_WORDS - 1) * sizeof(unsigned long)) {
        len = (MK_MSG_WORDS - 1) * sizeof(unsigned long);
    }
    console_emit((const char *)&msg->words[1], len);
    msg->label = MK_OP_REPLY;
    msg->words[0] = len;
}

static void console_finish_read(void) {
    if (!g_read_pending) {
        return;
    }
    g_read_msg.label = MK_OP_REPLY;
    g_read_msg.words[0] = g_read_len;
    if (g_read_len > 0) {
        memcpy(&g_read_msg.words[1], g_read_line, g_read_len);
    }
    g_read_pending = 0;
    mk_ipc_reply(&g_read_msg);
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

static int console_read_begin(mk_msg_t *msg) {
    if (g_read_pending) {
        msg->label = MK_OP_REPLY;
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

int main(void) {
    mk_msg_t msg;

    serial_init_with_base(UART_BASE, 0);
    int fb_debug = oa_instance_config_get_int("console", "config.fb_debug", -1);
    if (fb_debug < 0) {
        fb_debug = oa_instance_config_get_int("console", "fb_debug", 0);
    }
    fb_console_init(fb_debug);
    g_log_path = oa_instance_config_get("console", "config.log_file");
    if (!g_log_path) {
        g_log_path = oa_instance_config_get("console", "log_file");
    }
    char online[96];
    int online_len = oa_snprintf(
        online, sizeof(online),
        "[console] microkernel console online t=%ldms\n",
        mk_monotonic_ms());
    if (online_len > 0) {
        unsigned long n = (unsigned long)online_len < sizeof(online)
                              ? (unsigned long)online_len
                              : sizeof(online) - 1;
        console_emit(online, n);
    }
    mk_service_register("console", 1, MK_EP_CONSOLE);
    uart_rx_enable();
    long irq = mk_irq_attach(MK_IRQ_ROLE_UART, MK_EVENT_UART);
    if (irq < 0) {
        static const char no_irq[] = "[console] irq attach failed\n";
        console_emit(no_irq, sizeof(no_irq) - 1);
    }
    for (;;) {
        unsigned long events = mk_wait(MK_EVENT_IPC | MK_EVENT_UART);
        if (events & MK_EVENT_UART) {
            uart_drain();
            console_process_input();
        }
        if ((events & MK_EVENT_IPC) == 0) {
            continue;
        }
        while (mk_ipc_try_recv(MK_EP_CONSOLE, &msg) == 0) {
            if (msg.label == MK_OP_CONSOLE_WRITE) {
                console_write(&msg);
                log_file_flush(1);
                mk_ipc_reply(&msg);
            } else if (msg.label == MK_OP_CONSOLE_WRITE_ASYNC) {
                console_write(&msg);
                /* one-way send: no reply slot exists */
            } else if (msg.label == MK_OP_CONSOLE_READ) {
                if (console_read_begin(&msg)) {
                    mk_ipc_reply(&msg);
                }
            } else {
                msg.label = MK_OP_REPLY;
                msg.words[0] = (unsigned long)-1;
                mk_ipc_reply(&msg);
            }
        }
    }
    mk_exit(0);
    return 0;
}
