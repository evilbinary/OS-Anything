/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 *
 * Raspberry Pi 5 / BCM2712 kernel-side board init hook.
 *
 * The boot component only supplies oa_boot_info_t and enters kernel_main;
 * privileged board bring-up (PCIe2/RP1 probe and microSD block probe) lives
 * here in the kernel domain so boot-rpi5 does not depend on driver
 * interfaces.
 */

#include "serial.h"
#include "pcie.h"
#include "rp1.h"
#include "block.h"
#include "net.h"
#include "rtc.h"
#include "display.h"
#include "cpu.h"

#define BCM2712_PCIE2_BASE 0x1000120000UL

static void board_put_hex_byte(unsigned int value) {
    static const char hex[] = "0123456789abcdef";
    serial_putc(hex[(value >> 4) & 0x0fU]);
    serial_putc(hex[value & 0x0fU]);
}

static void board_put_dec_pad(unsigned int value, int width) {
    char buf[12];
    int n = 0;
    do {
        buf[n++] = (char)('0' + value % 10U);
        value /= 10U;
    } while (value != 0);
    while (n < width) {
        buf[n++] = '0';
    }
    while (n > 0) {
        serial_putc(buf[--n]);
    }
}

/* Pi5 secondary cores start with MMU/cache off and do not snoop the primary's
 * dirty D-cache; clean the low kernel/RAM window to PoC before CPU_ON. */
void oa_smp_platform_prepare(void) {
    extern char _start[];
    cpu_cache_clean_range((unsigned long)_start,
                          (unsigned long)_start + 128UL * 1024 * 1024);
}

int oa_board_init(void) {
    serial_puts("[oa] rpi5 bcm2712 bring-up\n");
    serial_puts("[oa] uart 0x107d001000 firmware baud 8n1\n");
    serial_puts("[oa] gic 0x107fff9000 cntv irq 27\n");

    /* Bring up the BCM2712 PCIe2 root complex and enable the downstream
     * RP1 bus.  The firmware trains the link, but the kernel still has to
     * program the outbound window, root-port bridge and RP1 BARs. */
    int pcie_rc = pcie_init_with_base(BCM2712_PCIE2_BASE);
    serial_puts("[oa] pcie status 0x");
    serial_puthex(pcie_status());
    serial_puts(" link ");
    serial_putu((unsigned long long)pcie_link_up());
    serial_puts(" init ");
    serial_putu((unsigned long long)(pcie_rc == 0 ? 0 : 1));
    serial_putc('\n');

    unsigned int rp1_id = 0;
    int rp1_ready = 0;
    if (pcie_rc == 0) {
        pcie_enable_bus(1);
        rp1_id = pcie_config_read32(1, 0, 0);
        serial_puts("[oa] pcie rp1 id 0x");
        serial_puthex(rp1_id);
        serial_putc('\n');
        if (rp1_id != 0xffffffffu && rp1_id != 0xdeaddeadu && rp1_id != 0) {
            int rp1_rc = rp1_init();
            if (rp1_rc == 0) {
                rp1_ready = 1;
                serial_puts("[oa] rp1 msix vectors ");
                serial_putu((unsigned long long)rp1_msix_vectors());
                serial_putc('\n');
            } else {
                serial_puts("[oa] rp1 init failed\n");
            }
        }
    }

    /* RP1 probe: PL011 PeriphID0 must read 0x11.  GPIO14/15 CTRL and PADS
     * values show whether the RP1 register window is live. */
    if (rp1_ready) {
        unsigned long long rp1_base = rp1_periph_base();
        volatile unsigned int *rp1_uart =
            (volatile unsigned int *)(unsigned long)(rp1_base + 0x30000UL);
        volatile unsigned int *rp1_gpio =
            (volatile unsigned int *)(unsigned long)(rp1_base + 0xD0000UL);
        volatile unsigned int *rp1_pads =
            (volatile unsigned int *)(unsigned long)(rp1_base + 0xF0000UL);
        serial_puts("[oa] rp1 uart periphid 0x");
        unsigned int periphid = rp1_uart[0xFE0 / 4];
        serial_puthex(periphid);
        serial_puts(" gpio14 0x");
        unsigned int gpio14 = rp1_gpio[0x74 / 4];
        serial_puthex(gpio14);
        serial_puts(" gpio15 0x");
        unsigned int gpio15 = rp1_gpio[0x7C / 4];
        serial_puthex(gpio15);
        serial_puts(" pad14 0x");
        unsigned int pad14 = rp1_pads[0x3C / 4];
        serial_puthex(pad14);
        serial_putc('\n');
    }

    /* BCM2712 SDIO1 microSD (SDHCI PIO).  The controller is in the SoC
     * window, so this probe works even when the RP1 bus is unavailable. */
    int dev = block_open(0);
    if (dev < 0) {
        serial_puts("[oa] mmc not ready\n");
        return -1;
    }
    serial_puts("[oa] mmc capacity=");
    serial_putu(block_capacity(dev));
    serial_putc('\n');

    unsigned char sector[512] __attribute__((aligned(16)));
    if (block_read(dev, 0, 1, sector) != 0) {
        serial_puts("[oa] mmc read failed\n");
        return -1;
    }
    serial_puts("[oa] mmc read ok\n");

    /* BCM2712 firmware mailbox framebuffer for HDMI0.  VideoCore programs
     * HDMI timing from EDID and allocates the scanout buffer; the EL0
     * system/display service paints and flushes it after init. */
    int disp = display_open(0);
    if (disp < 0) {
        serial_puts("[oa] display bcm2712 not ready\n");
    } else {
        display_info_t dinfo;
        if (display_info(disp, &dinfo) != 0) {
            serial_puts("[oa] display bcm2712 info failed\n");
        } else {
            serial_puts("[oa] display bcm2712 hdmi0 ");
            serial_putu(dinfo.width);
            serial_putc('x');
            serial_putu(dinfo.height);
            serial_puts(" bpp ");
            serial_putu(dinfo.bpp);
            serial_puts(" pitch ");
            serial_putu(dinfo.pitch);
            serial_puts(" fmt ");
            serial_putu(dinfo.format);
            serial_puts(" fb 0x");
            serial_puthex(dinfo.fb_phys);
            serial_puts(" size 0x");
            serial_puthex(dinfo.fb_size);
            serial_putc('\n');
        }
        display_close(disp);
    }

    /* RP1 Cadence GEM Ethernet.  PCIe2/RP1 BAR setup and the 0x1f00000000
     * Device window are already live above; net_open() brings up the RP1
     * clocks, PHY/MDIO and polling DMA rings.  Network is optional for
     * booting, so failure is reported but does not stop the boot. */
    int net = net_open(0);
    if (net < 0) {
        serial_puts("[oa] net rp1-gem not ready\n");
        return 0;
    }
    unsigned char mac[6] = {0, 0, 0, 0, 0, 0};
    unsigned int speed = 0;
    unsigned int duplex = 0;
    int link = net_link(net, &speed, &duplex);
    (void)net_mac(net, mac);
    serial_puts("[oa] net rp1-gem mac ");
    for (int i = 0; i < 6; i++) {
        if (i) {
            serial_putc(':');
        }
        board_put_hex_byte(mac[i]);
    }
    serial_puts(" link ");
    serial_putu((unsigned long long)(link > 0 ? 1 : 0));
    serial_puts(" speed ");
    serial_putu(speed);
    serial_puts(" duplex ");
    serial_putu(duplex);
    serial_putc('\n');
    unsigned int netinfo[12];
    int netinfo_count = net_info(net, netinfo, 12);
    if (netinfo_count >= 9) {
        serial_puts("[oa] net rp1-gem mid 0x");
        serial_puthex(netinfo[0]);
        serial_puts(" phy ");
        serial_putu(netinfo[6]);
        serial_puts(" addr ");
        if (netinfo[6]) {
            serial_putu(netinfo[4]);
        } else {
            serial_putc('-');
        }
        serial_puts(" id 0x");
        serial_puthex(netinfo[5]);
        serial_puts(" bmsr 0x");
        serial_puthex(netinfo[7]);
        serial_puts(" stat19 0x");
        serial_puthex(netinfo[8]);
        serial_putc('\n');
    }
    net_close(net);

    /* BCM2836-style tick-derived software RTC.  The timer component is
     * initialized after board bring-up, so this early probe reports the
     * epoch date; later rtc_get_time() calls advance with system ticks. */
    if (rtc_init() != 0) {
        serial_puts("[oa] rtc bcm2836 not ready\n");
        return 0;
    }
    rtc_time_t rtc_time;
    if (rtc_get_time(&rtc_time) != 0) {
        serial_puts("[oa] rtc bcm2836 time failed\n");
        return 0;
    }
    serial_puts("[oa] rtc bcm2836 ");
    board_put_dec_pad(rtc_time.year, 4);
    serial_putc('-');
    board_put_dec_pad(rtc_time.month, 2);
    serial_putc('-');
    board_put_dec_pad(rtc_time.day, 2);
    serial_putc(' ');
    board_put_dec_pad(rtc_time.hour, 2);
    serial_putc(':');
    board_put_dec_pad(rtc_time.minute, 2);
    serial_putc(':');
    board_put_dec_pad(rtc_time.second, 2);
    serial_putc('\n');
    return 0;
}
