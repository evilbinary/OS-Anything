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
#include "block.h"

#define BCM2712_RP1_BASE 0x1F00000000UL
#define BCM2712_RP1_UART0 (BCM2712_RP1_BASE + 0x30000UL)
#define BCM2712_RP1_GPIO (BCM2712_RP1_BASE + 0xD0000UL)
#define BCM2712_RP1_PADS (BCM2712_RP1_BASE + 0xF0000UL)
#define BCM2712_PCIE2_BASE 0x1000120000UL

extern volatile unsigned int g_sdhci_bcm2712_dbg_cmd;
extern volatile unsigned int g_sdhci_bcm2712_dbg_irq;
extern volatile unsigned int g_sdhci_bcm2712_dbg_status;
extern volatile unsigned int g_sdhci_bcm2712_dbg_ctrl1;
extern volatile unsigned int g_sdhci_bcm2712_dbg_ver;
extern volatile unsigned int g_sdhci_bcm2712_dbg_scr0;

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
    if (pcie_rc == 0) {
        pcie_enable_bus(1);
        rp1_id = pcie_config_read32(1, 0, 0);
        serial_puts("[oa] pcie rp1 id 0x");
        serial_puthex(rp1_id);
        serial_putc('\n');
        if (rp1_id != 0xffffffffu && rp1_id != 0xdeaddeadu && rp1_id != 0) {
            unsigned int cache_line = pcie_config_read32(1, 0, 0x0c);
            pcie_config_write32(1, 0, 0x0c,
                                (cache_line & ~0xffu) | 16u);
            /* BAR0 (64-bit) at PCI address 0, BAR2 (64-bit) at 0x400000. */
            pcie_config_write32(1, 0, 0x10, 0x00000004u);
            pcie_config_write32(1, 0, 0x14, 0);
            pcie_config_write32(1, 0, 0x18, 0x00400004u);
            pcie_config_write32(1, 0, 0x1c, 0);
            pcie_config_write16(1, 0, 0x04, 0x0006u);
        }
    }

    /* RP1 probe: PL011 PeriphID0 must read 0x11.  GPIO14/15 CTRL and PADS
     * values show whether the RP1 register window is live. */
    if (pcie_rc == 0 && rp1_id != 0xffffffffu && rp1_id != 0xdeaddeadu &&
        rp1_id != 0) {
        volatile unsigned int *rp1_uart =
            (volatile unsigned int *)BCM2712_RP1_UART0;
        volatile unsigned int *rp1_gpio =
            (volatile unsigned int *)BCM2712_RP1_GPIO;
        volatile unsigned int *rp1_pads =
            (volatile unsigned int *)BCM2712_RP1_PADS;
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
        serial_puts("[oa] mmc not ready err=");
        serial_putu((unsigned long long)(0u - (unsigned int)dev));
        serial_puts(" cmd=");
        serial_putu((unsigned long long)g_sdhci_bcm2712_dbg_cmd);
        serial_puts(" irq=0x");
        serial_puthex(g_sdhci_bcm2712_dbg_irq);
        serial_puts(" status=0x");
        serial_puthex(g_sdhci_bcm2712_dbg_status);
        serial_puts(" ctrl1=0x");
        serial_puthex(g_sdhci_bcm2712_dbg_ctrl1);
        serial_puts(" ver=0x");
        serial_puthex(g_sdhci_bcm2712_dbg_ver);
        serial_puts(" scr0=0x");
        serial_puthex(g_sdhci_bcm2712_dbg_scr0);
        serial_putc('\n');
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
    return 0;
}
