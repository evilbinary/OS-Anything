/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-C3 USB Serial/JTAG polled console driver (TX FIFO).
 */

#include "serial.h"

#include "cpu.h"

#define USB_SERIAL_JTAG_BASE 0x60043000UL
#define USB_EP1_REG 0x00U
#define USB_EP1_CONF_REG 0x04U
#define USB_CONF0_REG 0x18U

#define USB_EP1_CONF_WR_DONE (1U << 0)
#define USB_EP1_CONF_TX_FREE (1U << 1)
#define USB_EP1_CONF_RX_AVAIL (1U << 2)
#define USB_CONF0_PHY_SEL (1U << 0)
#define USB_CONF0_USB_PAD_ENABLE (1U << 14)

#define SYSTEM_BASE 0x600c0000UL
#define SYSTEM_PERIP_CLK_EN0_REG 0x010U
#define SYSTEM_PERIP_RST_EN0_REG 0x018U
#define SYSTEM_USB_DEVICE_BIT (1U << 23)

static volatile unsigned int *usb_reg(unsigned int off) {
    return (volatile unsigned int *)(USB_SERIAL_JTAG_BASE + off);
}

static unsigned int usb_rd(unsigned int off) {
    return *usb_reg(off);
}

static void usb_wr(unsigned int off, unsigned int value) {
    *usb_reg(off) = value;
}

static void usb_wait_tx_free(void) {
    for (unsigned long i = 0; i < 4000000UL; i++) {
        if (usb_rd(USB_EP1_CONF_REG) & USB_EP1_CONF_TX_FREE) {
            return;
        }
    }
}

static void usb_flush(void) {
    usb_wr(USB_EP1_CONF_REG, USB_EP1_CONF_WR_DONE);
}

int serial_init_with_base(unsigned long base, unsigned long clock) {
    (void)base;
    (void)clock;
    volatile unsigned int *sys = (volatile unsigned int *)SYSTEM_BASE;
    sys[SYSTEM_PERIP_CLK_EN0_REG / 4] |= SYSTEM_USB_DEVICE_BIT;
    sys[SYSTEM_PERIP_RST_EN0_REG / 4] &= ~SYSTEM_USB_DEVICE_BIT;

    unsigned int conf0 = usb_rd(USB_CONF0_REG);
    conf0 &= ~USB_CONF0_PHY_SEL;
    conf0 |= USB_CONF0_USB_PAD_ENABLE;
    usb_wr(USB_CONF0_REG, conf0);
    return 0;
}

int serial_init(void) {
    return serial_init_with_base(0, 0);
}

static void usb_put_byte(char c) {
    usb_wait_tx_free();
    usb_wr(USB_EP1_REG, (unsigned int)(unsigned char)c);
}

void serial_putc(char c) {
    if (c == '\n') {
        usb_put_byte('\r');
    }
    usb_put_byte(c);
    usb_flush();
}

void serial_write(const char *s, unsigned long len) {
    if (!s) {
        return;
    }
    unsigned long irq_flags = cpu_flags_save();
    cpu_irq_disable();
    unsigned int chunk = 0;
    for (unsigned long i = 0; i < len; i++) {
        char c = s[i];
        if (c == '\n') {
            usb_wait_tx_free();
            usb_wr(USB_EP1_REG, '\r');
            chunk++;
        }
        usb_wait_tx_free();
        usb_wr(USB_EP1_REG, (unsigned int)(unsigned char)c);
        chunk++;
        if (chunk >= 63U) {
            usb_flush();
            chunk = 0;
        }
    }
    if (chunk > 0) {
        usb_flush();
    }
    cpu_flags_restore(irq_flags);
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
    while (n > 0) {
        serial_putc(buf[--n]);
    }
}

void serial_putu(unsigned long long v) {
    char buf[32];
    int n = 0;
    if (v == 0) {
        serial_putc('0');
        return;
    }
    while (v > 0 && n < (int)sizeof(buf)) {
        buf[n++] = (char)('0' + (int)(v % 10ULL));
        v /= 10ULL;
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
    return (usb_rd(USB_EP1_CONF_REG) & USB_EP1_CONF_RX_AVAIL) != 0;
}

int serial_getc(void) {
    if (!serial_has_input()) {
        return -1;
    }
    return (int)(usb_rd(USB_EP1_REG) & 0xFFU);
}
