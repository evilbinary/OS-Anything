/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Asynchronous log writer.  Console forwards log bytes with one-way IPC and
 * never waits for disk I/O; this service owns the file and absorbs slow VFS /
 * USB block I/O without blocking any producer.
 */

#include "fs.h"
#include "libuser.h"
#include "runtime.h"
#include "oa_config.h"

#define LOG_BUF_SIZE 65536UL
#define LOG_WRITE_CHUNK 1024UL
#define LOG_FLUSH_BYTES 4096UL
#define LOG_SYNC_MS 500L
#define LOG_OPEN_RETRY_MS 500L

static char g_buf[LOG_BUF_SIZE];
static unsigned long g_len;
static int g_fd = -1;
static long g_next_open_ms;
static long g_last_sync_ms;
static const char *g_path;

static void log_append(const char *text, unsigned long len) {
    if (!text || len == 0) {
        return;
    }
    if (len > LOG_BUF_SIZE) {
        text += len - LOG_BUF_SIZE;
        len = LOG_BUF_SIZE;
    }
    if (len > LOG_BUF_SIZE - g_len) {
        unsigned long drop = len - (LOG_BUF_SIZE - g_len);
        if (drop > g_len) {
            drop = g_len;
        }
        if (drop > 0) {
            unsigned long keep = g_len - drop;
            for (unsigned long i = 0; i < keep; i++) {
                g_buf[i] = g_buf[i + drop];
            }
            g_len = keep;
        }
    }
    for (unsigned long i = 0; i < len && g_len < LOG_BUF_SIZE; i++) {
        g_buf[g_len++] = text[i];
    }
}

static void log_close_backoff(long now) {
    if (g_fd >= 0) {
        (void)fs_close(g_fd);
        g_fd = -1;
    }
    g_next_open_ms = now > 0 ? now + LOG_OPEN_RETRY_MS : 0;
}

static int log_open(long now) {
    if (g_fd >= 0) {
        return 0;
    }
    if (g_next_open_ms != 0 && now > 0 && now < g_next_open_ms) {
        return -1;
    }
    if (!g_path || !g_path[0]) {
        return -1;
    }
    long fd = fs_open(g_path, FS_O_WRONLY | FS_O_CREAT);
    if (fd < 0) {
        g_next_open_ms = now > 0 ? now + LOG_OPEN_RETRY_MS : 0;
        return -1;
    }
    (void)fs_lseek(fd, 0, FS_SEEK_SET);
    g_fd = (int)fd;
    g_last_sync_ms = now;
    return 0;
}

static void log_flush(long now) {
    if (g_len == 0 || log_open(now) != 0) {
        return;
    }
    unsigned long off = 0;
    while (off < g_len) {
        unsigned long chunk = g_len - off;
        if (chunk > LOG_WRITE_CHUNK) {
            chunk = LOG_WRITE_CHUNK;
        }
        long n = fs_write(g_fd, g_buf + off, chunk);
        if (n <= 0) {
            log_close_backoff(now);
            break;
        }
        off += (unsigned long)n;
    }
    if (off > 0) {
        unsigned long remain = g_len - off;
        for (unsigned long i = 0; i < remain; i++) {
            g_buf[i] = g_buf[i + off];
        }
        g_len = remain;
    }
    if (g_fd >= 0 &&
        (g_len == 0 || (now > 0 && g_last_sync_ms > 0 &&
                        now - g_last_sync_ms >= LOG_SYNC_MS))) {
        if (fs_fsync(g_fd) < 0) {
            log_close_backoff(now);
        } else {
            g_last_sync_ms = now;
        }
    }
}

int main(void) {
    g_path = oa_instance_config_get("log", "config.log_file");
    if (!g_path) {
        g_path = oa_instance_config_get("log", "log_file");
    }
    long last_flush_ms = rt_monotonic_ms();
    for (;;) {
        oa_ipc_msg_t msg;
        int got = 0;
        while (got < 64 && rt_ipc_try_recv(OA_EP_LOG, &msg) == 0) {
            got++;
            if (msg.label == OA_IPC_OP_LOG_WRITE) {
                unsigned long len = msg.words[0];
                unsigned long max = (OA_IPC_MSG_WORDS - 1) * sizeof(unsigned long);
                if (len > max) {
                    len = max;
                }
                log_append((const char *)&msg.words[1], len);
            }
        }
        long now = rt_monotonic_ms();
        if (g_len >= LOG_FLUSH_BYTES ||
            (g_len > 0 && now > 0 && last_flush_ms > 0 &&
             now - last_flush_ms >= LOG_SYNC_MS) ||
            (g_len > 0 && got == 0 && g_fd < 0)) {
            log_flush(now);
            if (g_len == 0) {
                last_flush_ms = now;
            }
        }
        if (got == 0) {
            rt_sleep_ticks(20);
        }
    }
    return 0;
}
