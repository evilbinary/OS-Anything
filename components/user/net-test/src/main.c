/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Network test app.  It talks to the EL0 net service through the net.v1 IPC
 * client: reads MAC/link/info/stats, transmits a few raw broadcast test frames
 * over rp1-gem and polls for received Ethernet frames.
 */

#include "mk.h"
#include "net.h"

typedef struct {
    char *buf;
    unsigned long len;
    unsigned long max;
} test_line_t;

static void line_putc(test_line_t *line, char c) {
    if (line->len + 1 < line->max) {
        line->buf[line->len++] = c;
    }
}

static void line_puts(test_line_t *line, const char *text) {
    while (*text) {
        line_putc(line, *text++);
    }
}

static void line_put_u(test_line_t *line, unsigned long value) {
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        line_putc(line, tmp[--n]);
    }
}

static void line_put_hex(net_line_t *line, unsigned long value) {
    static const char hex[] = "0123456789abcdef";
    char tmp[16];
    int n = 0;
    if (value == 0) {
        line_putc(line, '0');
        return;
    }
    while (value > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = hex[value & 0xfU];
        value >>= 4;
    }
    while (n > 0) {
        line_putc(line, tmp[--n]);
    }
}

static void log_mac(const unsigned char mac[6]) {
    char buf[64];
    test_line_t line = {buf, 0, sizeof(buf)};
    line_puts(&line, "[net-test] mac ");
    for (int i = 0; i < 6; i++) {
        if (i) {
            line_putc(&line, ':');
        }
        line_put_hex(&line, mac[i]);
    }
    line_putc(&line, '\n');
    mk_console_write(buf, line.len);
}

static void log_link(int link, unsigned int speed, unsigned int duplex) {
    char buf[64];
    test_line_t line = {buf, 0, sizeof(buf)};
    line_puts(&line, "[net-test] link ");
    line_puts(&line, link > 0 ? "up" : "down");
    if (link > 0) {
        line_puts(&line, " speed ");
        line_put_u(&line, speed);
        line_puts(&line, " duplex ");
        line_put_u(&line, duplex);
    }
    line_putc(&line, '\n');
    mk_console_write(buf, line.len);
}

static void log_counts(const char *prefix, unsigned int a, unsigned int b,
                       unsigned int c) {
    char buf[80];
    test_line_t line = {buf, 0, sizeof(buf)};
    line_puts(&line, "[net-test] ");
    line_puts(&line, prefix);
    line_putc(&line, ' ');
    line_put_u(&line, a);
    line_putc(&line, ' ');
    line_put_u(&line, b);
    line_putc(&line, ' ');
    line_put_u(&line, c);
    line_putc(&line, '\n');
    mk_console_write(buf, line.len);
}

static void build_test_frame(unsigned char *frame, unsigned int len,
                             const unsigned char mac[6], unsigned int seq) {
    static const char tag[] = "OS-ANYTHING-NET-TEST";
    for (unsigned int i = 0; i < len; i++) {
        frame[i] = 0;
    }
    for (int i = 0; i < 6; i++) {
        frame[i] = 0xff;
    }
    for (int i = 0; i < 6; i++) {
        frame[6 + i] = mac[i];
    }
    frame[12] = 0x88;
    frame[13] = 0xb5;
    unsigned int i = 14;
    for (unsigned int k = 0; tag[k] && i < len - 2; k++) {
        frame[i++] = (unsigned char)tag[k];
    }
    frame[len - 2] = (unsigned char)(seq & 0xffU);
    frame[len - 1] = (unsigned char)((seq >> 8) & 0xffU);
}

int main(void) {
    int dev = net_open(0);
    if (dev < 0) {
        mk_console_puts("[net-test] open failed\n");
        mk_exit(1);
        return 1;
    }
    unsigned char mac[6] = {0, 0, 0, 0, 0, 0};
    if (net_mac(dev, mac) != 0) {
        mk_console_puts("[net-test] mac failed\n");
        net_close(dev);
        mk_exit(1);
        return 1;
    }
    log_mac(mac);

    unsigned int speed = 0;
    unsigned int duplex = 0;
    int link = net_link(dev, &speed, &duplex);
    if (link < 0) {
        mk_console_puts("[net-test] link failed\n");
        net_close(dev);
        mk_exit(1);
        return 1;
    }
    log_link(link, speed, duplex);

    unsigned int info[12];
    int info_count = net_info(dev, info, 12);
    if (info_count < 0) {
        mk_console_puts("[net-test] info failed\n");
        net_close(dev);
        mk_exit(1);
        return 1;
    }

    unsigned int stats[5] = {0, 0, 0, 0, 0};
    if (net_stats(dev, stats, 5) < 0) {
        mk_console_puts("[net-test] stats failed\n");
        net_close(dev);
        mk_exit(1);
        return 1;
    }

    unsigned char frame[60];
    int sent = 0;
    int busy = 0;
    for (unsigned int i = 0; i < 4; i++) {
        build_test_frame(frame, sizeof(frame), mac, i);
        int rc = net_write(dev, frame, sizeof(frame));
        if (rc == (int)sizeof(frame)) {
            sent++;
        } else if (rc == 0) {
            busy++;
        } else if (rc < 0) {
            mk_console_puts("[net-test] write failed\n");
            net_close(dev);
            mk_exit(1);
            return 1;
        }
        mk_clock_rpc(MK_OP_CLOCK_SLEEP, 20);
    }
    log_counts("tx", (unsigned int)sent, (unsigned int)busy, 0);

    unsigned char rx_buf[OA_NET_FRAME_MAX];
    unsigned int rx_count = 0;
    unsigned int rx_logged = 0;
    for (unsigned int i = 0; i < 50; i++) {
        int n = net_read(dev, rx_buf, sizeof(rx_buf));
        if (n > 0) {
            rx_count++;
            if (rx_logged < 4) {
                unsigned int ethertype =
                    ((unsigned int)rx_buf[12] << 8) | rx_buf[13];
                log_counts("rx", (unsigned int)n, rx_logged, ethertype);
                rx_logged++;
            }
        } else if (n < 0) {
            mk_console_puts("[net-test] read failed\n");
            net_close(dev);
            mk_exit(1);
            return 1;
        }
        mk_clock_rpc(MK_OP_CLOCK_SLEEP, 10);
    }
    mk_console_puts("[net-test] rx frames ");
    mk_print_u(rx_count);
    mk_console_puts("\n");

    if (net_stats(dev, stats, 5) >= 5) {
        log_counts("stats", stats[0], stats[2], stats[4]);
    }
    mk_console_puts("[net-test] done\n");
    net_close(dev);
    mk_exit(0);
    return 0;
}
