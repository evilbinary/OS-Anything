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

#include "libuser.h"
#include "mk.h"
#include "net.h"

static void log_mac(const unsigned char mac[6]) {
    char buf[64];
    oa_snprintf(buf, sizeof(buf),
                "[net-test] mac %02x:%02x:%02x:%02x:%02x:%02x\n",
                (unsigned int)mac[0], (unsigned int)mac[1],
                (unsigned int)mac[2], (unsigned int)mac[3],
                (unsigned int)mac[4], (unsigned int)mac[5]);
    mk_console_puts(buf);
}

static void log_link(int link, unsigned int speed, unsigned int duplex) {
    char buf[64];
    if (link > 0) {
        oa_snprintf(buf, sizeof(buf),
                    "[net-test] link up speed %u duplex %u\n", speed, duplex);
    } else {
        oa_snprintf(buf, sizeof(buf), "[net-test] link down\n");
    }
    mk_console_puts(buf);
}

static void log_counts(const char *prefix, unsigned int a, unsigned int b,
                       unsigned int c) {
    char buf[80];
    oa_snprintf(buf, sizeof(buf), "[net-test] %s %u %u %u\n", prefix, a, b, c);
    mk_console_puts(buf);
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
    char rx_line[48];
    oa_snprintf(rx_line, sizeof(rx_line), "[net-test] rx frames %u\n",
                rx_count);
    mk_console_puts(rx_line);

    if (net_stats(dev, stats, 5) >= 5) {
        log_counts("stats", stats[0], stats[2], stats[4]);
    }
    mk_console_puts("[net-test] done\n");
    net_close(dev);
    mk_exit(0);
    return 0;
}
