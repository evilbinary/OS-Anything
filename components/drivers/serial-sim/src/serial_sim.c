/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host serial console (stdio) with an in-memory capture buffer used to
 * check boot scripts in simulated-system verify workloads.  Input is polled
 * non-blocking so a shell waiting for console input does not hold the SMP
 * BKL while other vCPUs run background processes.
 */

#include "serial.h"

#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <conio.h>
#include <io.h>
#include <windows.h>
#else
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#endif

#define SERIAL_CAPTURE_MAX (64UL * 1024UL)

static char g_capture[SERIAL_CAPTURE_MAX];
static unsigned long g_capture_len;

#ifndef _WIN32
static struct termios g_saved_tty;
static int g_tty_raw;

static void serial_sim_tty_restore(void) {
    if (g_tty_raw) {
        (void)tcsetattr(STDIN_FILENO, TCSANOW, &g_saved_tty);
        g_tty_raw = 0;
    }
}

static void serial_sim_tty_init(void) {
    if (g_tty_raw || !isatty(STDIN_FILENO)) {
        return;
    }
    if (tcgetattr(STDIN_FILENO, &g_saved_tty) != 0) {
        return;
    }
    struct termios raw = g_saved_tty;
    /* The shell implements its own line editing and echoes input through
     * serial_putc(); keep the terminal out of canonical/echo mode so the host
     * tty does not echo a second copy or translate keystrokes line-wise.
     * Keep OPOST/ONLCR so '\n' still advances to column zero. */
    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ECHOE | ECHOK | ECHONL |
                               IEXTEN | ISIG);
    raw.c_iflag &= ~(tcflag_t)(IXON | ISTRIP);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) {
        g_tty_raw = 1;
        atexit(serial_sim_tty_restore);
    }
}
#endif

int serial_init_with_base(unsigned long base, unsigned long clock) {
    (void)base;
    (void)clock;
#ifndef _WIN32
    serial_sim_tty_init();
#endif
    return 0;
}

int serial_init(void) {
#ifndef _WIN32
    serial_sim_tty_init();
#endif
    return 0;
}

void serial_sim_capture_reset(void) {
    g_capture_len = 0;
    g_capture[0] = 0;
}

const char *serial_sim_capture_buffer(void) {
    g_capture[g_capture_len < SERIAL_CAPTURE_MAX ? g_capture_len
                                                 : SERIAL_CAPTURE_MAX - 1] = 0;
    return g_capture;
}

unsigned long serial_sim_capture_len(void) {
    return g_capture_len;
}

static void capture_char(char c) {
    if (g_capture_len + 1 < SERIAL_CAPTURE_MAX) {
        g_capture[g_capture_len++] = c;
        g_capture[g_capture_len] = 0;
    }
}

void serial_putc(char c) {
    capture_char(c);
    fputc((unsigned char)c, stdout);
#ifndef _WIN32
    if (c == '\n' || g_tty_raw) {
        fflush(stdout);
    }
#else
    if (c == '\n') {
        fflush(stdout);
    }
#endif
}

void serial_write(const char *s, unsigned long len) {
    if (!s) {
        return;
    }
    for (unsigned long i = 0; i < len; i++) {
        serial_putc(s[i]);
    }
    fflush(stdout);
}

void serial_puts(const char *s) {
    if (!s) {
        return;
    }
    while (*s) {
        serial_putc(*s++);
    }
}

void serial_putu(unsigned long long v) {
    char buf[24];
    int n = 0;
    if (v == 0) {
        buf[n++] = '0';
    }
    while (v > 0 && n < (int)sizeof(buf)) {
        buf[n++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    }
    while (n > 0) {
        serial_putc(buf[--n]);
    }
}

void serial_puthex(unsigned long long v) {
    static const char digits[] = "0123456789abcdef";
    serial_puts("0x");
    char buf[16];
    int n = 0;
    if (v == 0) {
        buf[n++] = '0';
    }
    while (v > 0 && n < 16) {
        buf[n++] = digits[v & 0xfULL];
        v >>= 4;
    }
    while (n > 0) {
        serial_putc(buf[--n]);
    }
}

int serial_rx_irq_enable(void) {
    return 0;
}

int serial_rx_irq_disable(void) {
    return 0;
}

int serial_has_input(void) {
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    if (h == INVALID_HANDLE_VALUE || h == NULL) {
        return 0;
    }
    DWORD type = GetFileType(h);
    if (type == FILE_TYPE_PIPE) {
        DWORD avail = 0;
        return PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL) && avail > 0;
    }
    if (type == FILE_TYPE_CHAR) {
        return _kbhit() ? 1 : 0;
    }
    return 1;
#else
    struct pollfd pfd;
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int rc = poll(&pfd, 1, 0);
    return rc > 0 && (pfd.revents & (POLLIN | POLLHUP)) != 0;
#endif
}

int serial_getc(void) {
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    if (h == INVALID_HANDLE_VALUE || h == NULL) {
        return -1;
    }
    DWORD type = GetFileType(h);
    if (type == FILE_TYPE_CHAR) {
        if (!_kbhit()) {
            return -1;
        }
        return _getch();
    }
    if (type == FILE_TYPE_PIPE) {
        DWORD avail = 0;
        if (!PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL) || avail == 0) {
            return -1;
        }
    }
    unsigned char c = 0;
    DWORD n = 0;
    if (!ReadFile(h, &c, 1, &n, NULL) || n == 0) {
        return -1;
    }
    return (int)c;
#else
    if (!serial_has_input()) {
        return -1;
    }
    unsigned char c = 0;
    ssize_t n = read(STDIN_FILENO, &c, 1);
    if (n <= 0) {
        return -1;
    }
    return (int)c;
#endif
}
