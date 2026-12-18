/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 *
 * Raspberry Pi 5 / BCM2712 SDIO1 microSD (SDHCI) block driver.
 *
 * Hardware facts from bcm2712d0-rpi-5-b.dtb:
 *   /soc@107c000000/mmc@fff000 compatible "brcm,bcm2712-sdhci",
 *   "brcm,sdhci-brcmstb"; reg = <host 0x00fff000 0x260, cfg 0x00fff400 0x200>
 *   mapped through the SoC window at 0x10_00000000 ->
 *   host registers 0x1000FFF000, SDIO cfg block 0x1000FFF400.
 *   clk-emmc2 is a fixed 200 MHz clock (no VideoCore mailbox query).
 *
 * Ported from YiYiYa's duck/modules/mmc/bcm2836.c BCM2712 path.  The
 * controller is driven in polling PIO mode: single-sector CMD17/CMD24 and
 * multi-block CMD18/CMD25 transfers with BLKCNT_EN.  Kernel builds export
 * sdhci_bcm2712_ops and the
 * strong block.v1 integer-handle wrappers.  EL0 builds use the same ops with
 * the controller page mapped at 0x48600000 (aspace_map_device); the strong
 * wrappers are omitted so libuser's generated direct-binding table owns the
 * block.v1 handles.
 */

#include "block_ops.h"

#if defined(OA_USER_MODE)
/* Kernel maps the SDHCI host+cfg page into the EL0 VFS address space. */
#define MMC_BASE 0x48600000UL
#else
#define MMC_BASE 0x1000FFF000UL
#endif
#define MMC_CFG_BASE (MMC_BASE + 0x400UL)

/* SDHCI register offsets (BCM2835_EMMC_TypeDef layout). */
#define MMC_REG_ARG2 0x00
#define MMC_REG_BLKSIZECNT 0x04
#define MMC_REG_ARGUMENT 0x08
#define MMC_REG_COMMAND 0x0c
#define MMC_REG_RESP0 0x10
#define MMC_REG_RESP1 0x14
#define MMC_REG_RESP2 0x18
#define MMC_REG_RESP3 0x1c
#define MMC_REG_DATA 0x20
#define MMC_REG_STATUS 0x24
#define MMC_REG_CONTROL0 0x28
#define MMC_REG_CONTROL1 0x2c
#define MMC_REG_INTERRUPT 0x30
#define MMC_REG_IRPT_MASK 0x34
#define MMC_REG_IRPT_EN 0x38
#define MMC_REG_CONTROL2 0x3c
#define MMC_REG_SLOTISR_VER 0xfc

/* Pi5 SDIO cfg block offsets. */
#define MMC_CFG_CTRL 0x00
#define MMC_CFG_SD_PIN_SEL 0x44

#define MMC_STATUS_CMD_INHIBIT 0x00000001u
#define MMC_STATUS_DATA_INHIBIT 0x00000002u

#define MMC_CTRL1_CLK_INTLEN 0x00000001u
#define MMC_CTRL1_CLK_STABLE 0x00000002u
#define MMC_CTRL1_CLK_EN 0x00000004u
#define MMC_CTRL1_DATA_TOUNIT_MAX 0x000e0000u
#define MMC_CTRL1_SRST_HC 0x01000000u
#define MMC_CTRL1_RESET_CMD 0x02000000u

#define MMC_CTRL0_4BITBUS 0x00000002u
#define MMC_CTRL0_POWER_BYTE_MASK 0x0000ff00u
#define MMC_CTRL0_POWER_3V3_ON 0x00000f00u

#define MMC_INT_COMMAND_COMPLETE 0x00000001u
#define MMC_INT_TRANSFER_COMPLETE 0x00000002u
#define MMC_INT_SPACE_AVAIL 0x00000010u
#define MMC_INT_DATA_AVAIL 0x00000020u
#define MMC_INT_CARD_INTERRUPT 0x00000100u
#define MMC_INT_ERROR 0x00008000u

#define MMC_CMD_RSPNS_NONE 0x00000000u
#define MMC_CMD_RSPNS_136 0x00010000u
#define MMC_CMD_RSPNS_48 0x00020000u
#define MMC_CMD_RSPNS_48B 0x00030000u
#define MMC_CMD_RSPNS_MASK 0x00030000u
#define MMC_CMD_TYPE_MASK 0x00c00000u
#define MMC_CMD_TYPE_ABORT 0x00c00000u
#define MMC_CMD_CRC 0x00080000u
#define MMC_CMD_ISDATA 0x00200000u
#define MMC_CMD_DAT_DIR_CH 0x00000010u
#define MMC_CMD_MULTI_BLOCK 0x00000020u
#define MMC_CMD_BLKCNT_EN 0x00000002u

#define MMC_RESP_R1 (MMC_CMD_RSPNS_48 | MMC_CMD_CRC)
#define MMC_RESP_R1B (MMC_CMD_RSPNS_48B | MMC_CMD_CRC)
#define MMC_RESP_R2 (MMC_CMD_RSPNS_136 | MMC_CMD_CRC)
#define MMC_RESP_R3 MMC_CMD_RSPNS_48
#define MMC_RESP_R6 (MMC_CMD_RSPNS_48 | MMC_CMD_CRC)
#define MMC_RESP_R7 (MMC_CMD_RSPNS_48 | MMC_CMD_CRC)
#define MMC_DATA_READ (MMC_CMD_ISDATA | MMC_CMD_DAT_DIR_CH)
#define MMC_DATA_WRITE MMC_CMD_ISDATA

#define MMC_BASE_CLOCK_HZ 200000000u
#define MMC_INIT_CLOCK_HZ 400000u
#define MMC_TRANSFER_CLOCK_HZ 50000000u

#define MMC_WRITE_DELAY_US 6u
#define MMC_PROBE_TIMEOUT_US 100000u
#define MMC_CMD_TIMEOUT_US 1000000u
#define MMC_DATA_TIMEOUT_US 5000000u
#define MMC_ACMD41_RETRIES 5000u

static int g_ready;
static int g_high_capacity;
static unsigned int g_rca;
static unsigned long long g_capacity;
static unsigned long long g_ticks_per_us = 1;

static unsigned long long mmc_counter_freq(void) {
    unsigned long long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

static unsigned long long mmc_counter_read(void) {
    unsigned long long count;
    /* Virtual counter: EL1/EL0 access is enabled by CNTKCTL_EL1.EL0VCTEN in
     * boot-rpi5 startup.S; physical counter access can trap at EL2. */
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(count));
    return count;
}

static unsigned int mmc_read(unsigned int offset) {
    return *(volatile unsigned int *)(MMC_BASE + offset);
}

static void mmc_write(unsigned int offset, unsigned int value) {
    *(volatile unsigned int *)(MMC_BASE + offset) = value;
}

static unsigned int mmc_cfg_read(unsigned int offset) {
    return *(volatile unsigned int *)(MMC_CFG_BASE + offset);
}

static void mmc_cfg_write(unsigned int offset, unsigned int value) {
    *(volatile unsigned int *)(MMC_CFG_BASE + offset) = value;
}

static void mmc_barrier(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

static void mmc_delay_us(unsigned int us) {
    unsigned long long start = mmc_counter_read();
    unsigned long long ticks = g_ticks_per_us * (unsigned long long)us;
    if (ticks == 0) {
        ticks = 1;
    }
    while (mmc_counter_read() - start < ticks) {
    }
}

static int mmc_expired(unsigned long long start, unsigned int timeout_us) {
    return (mmc_counter_read() - start) >=
           g_ticks_per_us * (unsigned long long)timeout_us;
}

static int mmc_wait_status_clear(unsigned int offset, unsigned int mask,
                                 unsigned int timeout_us) {
    unsigned long long start = mmc_counter_read();
    for (;;) {
        if ((mmc_read(offset) & mask) == 0) {
            return 0;
        }
        if (mmc_expired(start, timeout_us)) {
            return -1;
        }
    }
}

static int mmc_wait_status_set(unsigned int offset, unsigned int mask,
                               unsigned int timeout_us) {
    unsigned long long start = mmc_counter_read();
    for (;;) {
        if ((mmc_read(offset) & mask) == mask) {
            return 0;
        }
        if (mmc_expired(start, timeout_us)) {
            return -1;
        }
    }
}

static int mmc_wait_interrupt(unsigned int mask, unsigned int timeout_us,
                              unsigned int *status) {
    unsigned long long start = mmc_counter_read();
    for (;;) {
        unsigned int value = mmc_read(MMC_REG_INTERRUPT);
        if (value & mask) {
            if (status) {
                *status = value;
            }
            return 0;
        }
        if (mmc_expired(start, timeout_us)) {
            if (status) {
                *status = value;
            }
            return -1;
        }
    }
}

static unsigned int mmc_clock_divider(unsigned int target_clock) {
    unsigned int target_divisor;
    int divisor = -1;

    if (target_clock > MMC_BASE_CLOCK_HZ) {
        target_divisor = 1;
    } else {
        target_divisor = MMC_BASE_CLOCK_HZ / target_clock;
        if (MMC_BASE_CLOCK_HZ % target_clock) {
            target_divisor++;
        }
    }

    for (int bit = 31; bit >= 0; bit--) {
        unsigned int test = 1u << bit;
        if (target_divisor & test) {
            divisor = bit;
            target_divisor &= ~test;
            if (target_divisor) {
                divisor++;
            }
            break;
        }
    }

    if (divisor < 0) {
        divisor = 31;
    }
    if (divisor >= 32) {
        divisor = 31;
    }
    if (divisor != 0) {
        divisor = 1 << (divisor - 1);
    }
    if (divisor >= 0x400) {
        divisor = 0x3ff;
    }

    unsigned int divider = ((unsigned int)divisor & 0xffu) << 8;
    divider |= (((unsigned int)divisor & 0x300u) >> 8) << 6;
    return divider;
}

static int mmc_set_clock(unsigned int target_clock) {
    unsigned int divider = mmc_clock_divider(target_clock);

    if (mmc_wait_status_clear(MMC_REG_STATUS,
                              MMC_STATUS_CMD_INHIBIT |
                                  MMC_STATUS_DATA_INHIBIT,
                              MMC_CMD_TIMEOUT_US) != 0) {
        return -1;
    }

    unsigned int control1 = mmc_read(MMC_REG_CONTROL1);
    control1 &= ~MMC_CTRL1_CLK_EN;
    mmc_write(MMC_REG_CONTROL1, control1);
    mmc_delay_us(MMC_WRITE_DELAY_US);

    /* Pi5 routes SDIO1: SD_PIN_SEL=SD (bit1), force card-detect present,
     * then power 3.3V while SDCLK is stopped. */
    unsigned int pin_sel = mmc_cfg_read(MMC_CFG_SD_PIN_SEL);
    mmc_cfg_write(MMC_CFG_SD_PIN_SEL, (pin_sel & ~0x3u) | 0x2u);
    unsigned int cfg_ctrl = mmc_cfg_read(MMC_CFG_CTRL);
    mmc_cfg_write(MMC_CFG_CTRL,
                  (cfg_ctrl & ~(1u << 30)) | (1u << 31));

    unsigned int control0 = mmc_read(MMC_REG_CONTROL0);
    if ((control0 & MMC_CTRL0_POWER_BYTE_MASK) != MMC_CTRL0_POWER_3V3_ON) {
        control0 = (control0 & ~MMC_CTRL0_POWER_BYTE_MASK) |
                   MMC_CTRL0_POWER_3V3_ON;
        mmc_write(MMC_REG_CONTROL0, control0);
        mmc_barrier();
        mmc_delay_us(2000);
    } else {
        mmc_delay_us(MMC_WRITE_DELAY_US);
    }

    control1 &= ~0xffe0u;
    control1 |= divider;
    mmc_write(MMC_REG_CONTROL1, control1);
    mmc_delay_us(MMC_WRITE_DELAY_US);

    control1 |= MMC_CTRL1_CLK_EN;
    mmc_write(MMC_REG_CONTROL1, control1);
    mmc_delay_us(MMC_WRITE_DELAY_US);

    if (mmc_wait_status_set(MMC_REG_CONTROL1, MMC_CTRL1_CLK_STABLE,
                            MMC_CMD_TIMEOUT_US) != 0) {
        return -1;
    }
    return 0;
}

static int mmc_reset_controller(void) {
    mmc_write(MMC_REG_CONTROL0, 0);
    mmc_write(MMC_REG_CONTROL2, 0);

    unsigned int control1 = mmc_read(MMC_REG_CONTROL1);
    control1 |= MMC_CTRL1_SRST_HC;
    mmc_write(MMC_REG_CONTROL1, control1);
    mmc_delay_us(MMC_WRITE_DELAY_US);
    if (mmc_wait_status_clear(MMC_REG_CONTROL1, MMC_CTRL1_SRST_HC,
                              MMC_CMD_TIMEOUT_US) != 0) {
        return -1;
    }

    control1 = mmc_read(MMC_REG_CONTROL1);
    control1 |= MMC_CTRL1_CLK_INTLEN | MMC_CTRL1_DATA_TOUNIT_MAX;
    mmc_write(MMC_REG_CONTROL1, control1);
    mmc_delay_us(MMC_WRITE_DELAY_US);

    if (mmc_set_clock(MMC_INIT_CLOCK_HZ) != 0) {
        return -1;
    }

    mmc_write(MMC_REG_IRPT_EN, 0);
    mmc_write(MMC_REG_INTERRUPT, 0xffffffffu);
    mmc_write(MMC_REG_IRPT_MASK,
              0xffffffffu & ~MMC_INT_CARD_INTERRUPT);
    mmc_delay_us(MMC_WRITE_DELAY_US);
    return 0;
}

static int mmc_reset_cmd(void) {
    unsigned int control1 = mmc_read(MMC_REG_CONTROL1);
    mmc_write(MMC_REG_CONTROL1, control1 | MMC_CTRL1_RESET_CMD);
    mmc_delay_us(MMC_WRITE_DELAY_US);
    if (mmc_wait_status_clear(MMC_REG_CONTROL1, MMC_CTRL1_RESET_CMD,
                              MMC_CMD_TIMEOUT_US) != 0) {
        return -1;
    }
    mmc_write(MMC_REG_INTERRUPT, 0xffff0000u);
    mmc_delay_us(MMC_WRITE_DELAY_US);
    return 0;
}

static int mmc_wait_transfer_complete(void) {
    if ((mmc_read(MMC_REG_STATUS) & MMC_STATUS_DATA_INHIBIT) == 0) {
        mmc_write(MMC_REG_INTERRUPT, 0xffff0002u);
        return 0;
    }

    unsigned int irq = 0;
    if (mmc_wait_interrupt(MMC_INT_ERROR | MMC_INT_TRANSFER_COMPLETE,
                           MMC_DATA_TIMEOUT_US, &irq) != 0) {
        return -1;
    }
    mmc_write(MMC_REG_INTERRUPT, 0xffff0002u);

    /* A data timeout may coincide with transfer complete; HCSS 2.2.17 lets
     * transfer complete override it (0x00100002 is the allowed pair). */
    if (((irq & 0xffff0002u) != 0x2u) &&
        ((irq & 0xffff0002u) != 0x00100002u)) {
        return -1;
    }
    return 0;
}

static int mmc_cmd_blocks(unsigned int index, unsigned int argument,
                          unsigned int flags, unsigned int data_block_size,
                          unsigned int data_block_count,
                          unsigned int timeout_us, unsigned int resp[4]) {
    unsigned int inhibit = MMC_STATUS_CMD_INHIBIT;
    unsigned int rsp_type = flags & MMC_CMD_RSPNS_MASK;
    int is_abort = (flags & MMC_CMD_TYPE_MASK) == MMC_CMD_TYPE_ABORT;
    if (!is_abort &&
        (rsp_type == MMC_CMD_RSPNS_48B || (flags & MMC_CMD_ISDATA))) {
        inhibit |= MMC_STATUS_DATA_INHIBIT;
    }
    if (mmc_wait_status_clear(MMC_REG_STATUS, inhibit,
                              MMC_CMD_TIMEOUT_US) != 0) {
        return -1;
    }

    unsigned int blksizecnt = 0;
    if (data_block_size) {
        unsigned int blocks = data_block_count ? data_block_count : 1u;
        if (blocks > 0xffffu) {
            blocks = 0xffffu;
        }
        blksizecnt = (blocks << 16) | (data_block_size & 0x3ffu);
    }
    mmc_write(MMC_REG_BLKSIZECNT, blksizecnt);
    mmc_write(MMC_REG_ARGUMENT, argument);
    mmc_write(MMC_REG_INTERRUPT, 0xffffffffu);
    mmc_barrier();
    mmc_write(MMC_REG_COMMAND,
              ((index & 0x3fu) << 24) | (flags & 0x00ff00ffu));
    mmc_delay_us(MMC_WRITE_DELAY_US);

    unsigned int irq = 0;
    if (mmc_wait_interrupt(MMC_INT_ERROR | MMC_INT_COMMAND_COMPLETE,
                           timeout_us, &irq) != 0) {
        return -1;
    }
    mmc_write(MMC_REG_INTERRUPT, 0xffff0001u);
    if ((irq & 0xffff0001u) != 1u) {
        return -1;
    }

    if (resp) {
        if (rsp_type == MMC_CMD_RSPNS_136) {
            unsigned int r0 = mmc_read(MMC_REG_RESP0);
            unsigned int r1 = mmc_read(MMC_REG_RESP1);
            unsigned int r2 = mmc_read(MMC_REG_RESP2);
            unsigned int r3 = mmc_read(MMC_REG_RESP3);
            /* Convert SDHCI RESP0..3 to the 128-bit response layout with
             * CRC stripped (Linux sdhci_read_rsp_136). */
            resp[0] = (r3 << 8) | (r2 >> 24);
            resp[1] = (r2 << 8) | (r1 >> 24);
            resp[2] = (r1 << 8) | (r0 >> 24);
            resp[3] = r0 << 8;
        } else if (rsp_type != MMC_CMD_RSPNS_NONE) {
            resp[0] = mmc_read(MMC_REG_RESP0);
            resp[1] = 0;
            resp[2] = 0;
            resp[3] = 0;
        }
    }

    if (rsp_type == MMC_CMD_RSPNS_48B) {
        if (mmc_wait_transfer_complete() != 0) {
            return -1;
        }
    }
    return 0;
}

static int mmc_cmd(unsigned int index, unsigned int argument,
                   unsigned int flags, unsigned int data_block_size,
                   unsigned int timeout_us, unsigned int resp[4]) {
    return mmc_cmd_blocks(index, argument, flags, data_block_size, 1u,
                          timeout_us, resp);
}

static int mmc_pio_wait(unsigned int ready_bit, unsigned int timeout_us) {
    unsigned int irq = 0;
    if (mmc_wait_interrupt(MMC_INT_ERROR | ready_bit, timeout_us, &irq) != 0) {
        return -1;
    }
    mmc_write(MMC_REG_INTERRUPT, 0xffff0000u | ready_bit);
    if ((irq & (0xffff0000u | ready_bit)) != ready_bit) {
        return -1;
    }
    return 0;
}

static int mmc_pio_read(unsigned char *buf, unsigned int bytes) {
    if ((bytes & 3u) != 0) {
        return -1;
    }
    if (mmc_pio_wait(MMC_INT_DATA_AVAIL, MMC_DATA_TIMEOUT_US) != 0) {
        return -1;
    }
    for (unsigned int off = 0; off < bytes; off += 4) {
        unsigned int word = mmc_read(MMC_REG_DATA);
        buf[off] = (unsigned char)word;
        buf[off + 1] = (unsigned char)(word >> 8);
        buf[off + 2] = (unsigned char)(word >> 16);
        buf[off + 3] = (unsigned char)(word >> 24);
    }
    mmc_barrier();
    return mmc_wait_transfer_complete();
}

static int mmc_pio_read_blocks(unsigned char *buf, unsigned int blocks) {
    for (unsigned int block = 0; block < blocks; block++) {
        if (mmc_pio_wait(MMC_INT_DATA_AVAIL, MMC_DATA_TIMEOUT_US) != 0) {
            return -1;
        }
        unsigned char *dst = buf + (unsigned long)block * 512UL;
        for (unsigned int off = 0; off < 512; off += 4) {
            unsigned int word = mmc_read(MMC_REG_DATA);
            dst[off] = (unsigned char)word;
            dst[off + 1] = (unsigned char)(word >> 8);
            dst[off + 2] = (unsigned char)(word >> 16);
            dst[off + 3] = (unsigned char)(word >> 24);
        }
        mmc_barrier();
    }
    return mmc_wait_transfer_complete();
}

static int mmc_pio_write_blocks(const unsigned char *buf, unsigned int blocks) {
    for (unsigned int block = 0; block < blocks; block++) {
        if (mmc_pio_wait(MMC_INT_SPACE_AVAIL, MMC_DATA_TIMEOUT_US) != 0) {
            return -1;
        }
        const unsigned char *src = buf + (unsigned long)block * 512UL;
        for (unsigned int off = 0; off < 512; off += 4) {
            unsigned int word = (unsigned int)src[off] |
                                ((unsigned int)src[off + 1] << 8) |
                                ((unsigned int)src[off + 2] << 16) |
                                ((unsigned int)src[off + 3] << 24);
            mmc_write(MMC_REG_DATA, word);
        }
        mmc_barrier();
    }
    return mmc_wait_transfer_complete();
}

static unsigned int mmc_bswap32(unsigned int value) {
    return ((value & 0x000000ffu) << 24) |
           ((value & 0x0000ff00u) << 8) |
           ((value & 0x00ff0000u) >> 8) |
           ((value & 0xff000000u) >> 24);
}

static unsigned int mmc_unstuff_bits(const unsigned int resp[4],
                                     unsigned int start, unsigned int size) {
    unsigned int off = 3u - (start / 32u);
    unsigned int shift = start & 31u;
    unsigned int mask = (size < 32u) ? ((1u << size) - 1u) : 0xffffffffu;
    unsigned int value = resp[off] >> shift;
    if (size + shift > 32u) {
        value |= resp[off - 1u] << ((32u - shift) % 32u);
    }
    return value & mask;
}

static int mmc_decode_capacity(const unsigned int resp[4]) {
    unsigned int csd_struct = mmc_unstuff_bits(resp, 126, 2);
    if (csd_struct == 0) {
        unsigned int c_size = mmc_unstuff_bits(resp, 62, 12);
        unsigned int c_size_mult = mmc_unstuff_bits(resp, 47, 3);
        unsigned int read_blkbits = mmc_unstuff_bits(resp, 80, 4);
        unsigned long long bytes =
            (1ULL + (unsigned long long)c_size)
            << (c_size_mult + 2u + read_blkbits);
        g_capacity = bytes >> 9;
    } else if (csd_struct == 1) {
        unsigned int c_size = mmc_unstuff_bits(resp, 48, 22);
        g_capacity = (1ULL + (unsigned long long)c_size) << 10;
        g_high_capacity = 1;
    } else {
        return -1;
    }
    return g_capacity ? 0 : -1;
}

static unsigned int mmc_sector_arg(unsigned int lba) {
    if (g_high_capacity) {
        return lba;
    }
    return lba * 512u;
}

static int mmc_stop_transmission(void) {
    unsigned int flags = MMC_RESP_R1B | MMC_CMD_TYPE_ABORT;
    if (mmc_cmd_blocks(12, 0, flags, 0, 1, MMC_CMD_TIMEOUT_US, 0) != 0) {
        return -1;
    }
    return 0;
}

static int mmc_read_sectors(unsigned int lba, unsigned char *buf,
                            unsigned int count) {
    if (count == 1) {
        if (mmc_cmd(17, mmc_sector_arg(lba), MMC_RESP_R1 | MMC_DATA_READ,
                    512, MMC_CMD_TIMEOUT_US, 0) != 0) {
            return -1;
        }
        return mmc_pio_read_blocks(buf, count);
    }
    unsigned int flags = MMC_RESP_R1 | MMC_DATA_READ |
                         MMC_CMD_MULTI_BLOCK | MMC_CMD_BLKCNT_EN;
    if (mmc_cmd_blocks(18, mmc_sector_arg(lba), flags, 512, count,
                       MMC_CMD_TIMEOUT_US, 0) != 0) {
        return -1;
    }
    int rc = mmc_pio_read_blocks(buf, count);
    int stop_rc = mmc_stop_transmission();
    if (rc != 0) {
        return -1;
    }
    return stop_rc;
}

static int mmc_write_sectors(unsigned int lba, const unsigned char *buf,
                             unsigned int count) {
    if (count == 1) {
        if (mmc_cmd(24, mmc_sector_arg(lba), MMC_RESP_R1 | MMC_DATA_WRITE,
                    512, MMC_CMD_TIMEOUT_US, 0) != 0) {
            return -1;
        }
        return mmc_pio_write_blocks(buf, count);
    }
    unsigned int flags = MMC_RESP_R1 | MMC_DATA_WRITE |
                         MMC_CMD_MULTI_BLOCK | MMC_CMD_BLKCNT_EN;
    if (mmc_cmd_blocks(25, mmc_sector_arg(lba), flags, 512, count,
                       MMC_CMD_TIMEOUT_US, 0) != 0) {
        return -1;
    }
    int rc = mmc_pio_write_blocks(buf, count);
    int stop_rc = mmc_stop_transmission();
    if (rc != 0) {
        return -1;
    }
    return stop_rc;
}

static int mmc_switch_to_4bit(void) {
    unsigned int resp[4] = {0, 0, 0, 0};
    unsigned int scr[2] = {0, 0};

    if (mmc_cmd(55, g_rca << 16, MMC_RESP_R1, 0,
                MMC_CMD_TIMEOUT_US, resp) != 0) {
        return -1;
    }
    if (mmc_cmd(51, 0, MMC_RESP_R1 | MMC_DATA_READ, 8,
                MMC_CMD_TIMEOUT_US, 0) != 0) {
        return -1;
    }
    if (mmc_pio_read((unsigned char *)scr, 8) != 0) {
        return -1;
    }

    unsigned int scr0 = mmc_bswap32(scr[0]);
    unsigned int bus_widths = (scr0 >> (48 - 32)) & 0xfu;
    if ((bus_widths & 0x4u) == 0) {
        return 0;
    }

    if (mmc_cmd(55, g_rca << 16, MMC_RESP_R1, 0,
                MMC_CMD_TIMEOUT_US, resp) != 0) {
        return -1;
    }
    if (mmc_cmd(6, 2, MMC_RESP_R1, 0, MMC_CMD_TIMEOUT_US, resp) != 0) {
        return -1;
    }

    unsigned int control0 = mmc_read(MMC_REG_CONTROL0);
    control0 |= MMC_CTRL0_4BITBUS;
    mmc_write(MMC_REG_CONTROL0, control0);
    mmc_delay_us(MMC_WRITE_DELAY_US);
    return 0;
}

static int mmc_card_init(void) {
    g_ready = 0;
    g_high_capacity = 0;
    g_capacity = 0;
    g_rca = 0;

    unsigned int version = mmc_read(MMC_REG_SLOTISR_VER);
    if (((version >> 16) & 0xffu) < 2u) {
        return -1;
    }

    unsigned long long freq = mmc_counter_freq();
    g_ticks_per_us = freq / 1000000ULL;
    if (g_ticks_per_us == 0) {
        g_ticks_per_us = 1;
    }

    if (mmc_reset_controller() != 0) {
        return -1;
    }

    /* CMD0: reset card to idle state. */
    if (mmc_cmd(0, 0, MMC_CMD_RSPNS_NONE, 0,
                MMC_CMD_TIMEOUT_US, 0) != 0) {
        return -1;
    }

    /* CMD8: SD v2.0+ interface condition.  Old cards time out; reset the
     * command circuit and continue with the v1 ACMD41 argument. */
    unsigned int resp[4] = {0, 0, 0, 0};
    int v2 = 0;
    if (mmc_cmd(8, 0x1aau, MMC_RESP_R7, 0,
                MMC_PROBE_TIMEOUT_US, resp) == 0) {
        if ((resp[0] & 0xfffu) != 0x1aau) {
            return -1;
        }
        v2 = 1;
    } else {
        if (mmc_reset_cmd() != 0) {
            return -1;
        }
    }

    /* ACMD41: wait for card power-up / OCR busy bit. */
    unsigned int ocr = 0;
    int ready = 0;
    for (unsigned int retry = 0; retry < MMC_ACMD41_RETRIES; retry++) {
        if (mmc_cmd(55, 0, MMC_RESP_R1, 0,
                    MMC_CMD_TIMEOUT_US, resp) != 0) {
            return -1;
        }
        unsigned int arg = 0x00ff8000u;
        if (v2) {
            arg |= (1u << 30); /* HCS: SDHC/SDXC support */
            arg |= (1u << 28); /* XPC: maximum performance */
        }
        if (mmc_cmd(41, arg, MMC_RESP_R3, 0,
                    MMC_CMD_TIMEOUT_US, resp) != 0) {
            return -1;
        }
        ocr = resp[0];
        if (ocr & 0x80000000u) {
            ready = 1;
            break;
        }
        mmc_delay_us(1000);
    }
    if (!ready) {
        return -1;
    }
    g_high_capacity = (ocr & 0x40000000u) != 0;

    if (mmc_set_clock(MMC_TRANSFER_CLOCK_HZ) != 0) {
        return -1;
    }
    mmc_delay_us(1000);

    /* CMD2: all cards send CID (R2 long response). */
    if (mmc_cmd(2, 0, MMC_RESP_R2, 0, MMC_CMD_TIMEOUT_US, resp) != 0) {
        return -1;
    }

    /* CMD3: card publishes its RCA in R6 bits [31:16]. */
    if (mmc_cmd(3, 0, MMC_RESP_R6, 0, MMC_CMD_TIMEOUT_US, resp) != 0) {
        return -1;
    }
    unsigned int r6 = resp[0];
    if ((r6 & (1u << 15)) || (r6 & (1u << 14)) || (r6 & (1u << 13)) ||
        !(r6 & (1u << 8))) {
        return -1;
    }
    g_rca = (r6 >> 16) & 0xffffu;
    if (g_rca == 0) {
        return -1;
    }

    /* CMD9: read CSD while the card is still in stand-by state with its RCA
     * assigned (after CMD7 the card is in transfer state and may ignore
     * SEND_CSD).  Linux also fetches CSD between CMD3 and CMD7. */
    if (mmc_cmd(9, g_rca << 16, MMC_RESP_R2, 0,
                MMC_CMD_TIMEOUT_US, resp) != 0) {
        return -1;
    }
    if (mmc_decode_capacity(resp) != 0) {
        return -1;
    }

    /* CMD7: select card and enter transfer state. */
    if (mmc_cmd(7, g_rca << 16, MMC_RESP_R1B, 0,
                MMC_DATA_TIMEOUT_US, resp) != 0) {
        return -1;
    }
    unsigned int card_state = (resp[0] >> 9) & 0xfu;
    if (card_state != 2u && card_state != 3u && card_state != 4u) {
        return -1;
    }

    if (!g_high_capacity) {
        if (mmc_cmd(16, 512, MMC_RESP_R1, 0,
                    MMC_CMD_TIMEOUT_US, resp) != 0) {
            return -1;
        }
    }

    /* ACMD51/ACMD6: switch to the 4-bit bus when the SCR advertises it. */
    int switch_rc = mmc_switch_to_4bit();
    if (switch_rc != 0) {
        return switch_rc;
    }

    mmc_write(MMC_REG_INTERRUPT, 0xffffffffu);
    g_ready = 1;
    return 0;
}

static int mmc_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    if (g_ready) {
        return 0;
    }
    int rc = mmc_card_init();
    if (rc != 0) {
        g_ready = 0;
        return rc;
    }
    return 0;
}

static unsigned long long mmc_capacity_instance(int instance) {
    return instance == 0 && g_ready ? g_capacity : 0;
}

static int mmc_read_instance(int instance, unsigned long long lba,
                             unsigned int count, unsigned char *buf) {
    if (instance != 0 || !g_ready || !buf || count == 0) {
        return -1;
    }
    if (lba >= g_capacity || count > g_capacity - lba) {
        return -1;
    }
    if (lba + count > 0x100000000ULL) {
        return -1;
    }
    if (!g_high_capacity && (lba + count) > (0x100000000ULL / 512ULL)) {
        return -1;
    }
    while (count > 0) {
        unsigned int chunk = count > 0xffffu ? 0xffffu : count;
        if (mmc_read_sectors((unsigned int)lba, buf, chunk) != 0) {
            return -1;
        }
        lba += chunk;
        count -= chunk;
        buf += (unsigned long)chunk * 512UL;
    }
    return 0;
}

static int mmc_write_instance(int instance, unsigned long long lba,
                              unsigned int count, const unsigned char *buf) {
    if (instance != 0 || !g_ready || !buf || count == 0) {
        return -1;
    }
    if (lba >= g_capacity || count > g_capacity - lba) {
        return -1;
    }
    if (lba + count > 0x100000000ULL) {
        return -1;
    }
    if (!g_high_capacity && (lba + count) > (0x100000000ULL / 512ULL)) {
        return -1;
    }
    while (count > 0) {
        unsigned int chunk = count > 0xffffu ? 0xffffu : count;
        if (mmc_write_sectors((unsigned int)lba, buf, chunk) != 0) {
            return -1;
        }
        lba += chunk;
        count -= chunk;
        buf += (unsigned long)chunk * 512UL;
    }
    return 0;
}

static int mmc_flush_instance(int instance) {
    return instance == 0 && g_ready ? 0 : -1;
}


const oa_block_ops_t sdhci_bcm2712_ops = {
    .init = mmc_init_instance,
    .capacity = mmc_capacity_instance,
    .read = mmc_read_instance,
    .write = mmc_write_instance,
    .flush = mmc_flush_instance,
};

#ifndef OA_BLOCK_OPS_ONLY
#define MMC_HANDLES 2

static int g_handle_used[MMC_HANDLES];

static int mmc_handle_valid(int dev) {
    return dev >= 0 && dev < MMC_HANDLES && g_handle_used[dev];
}

int block_open(const char *name) {
    (void)name;
    if (sdhci_bcm2712_ops.init(0) != 0) {
        return -2;
    }
    for (int i = 0; i < MMC_HANDLES; i++) {
        if (!g_handle_used[i]) {
            g_handle_used[i] = 1;
            return i;
        }
    }
    return -12;
}

int block_close(int dev) {
    if (!mmc_handle_valid(dev)) {
        return -22;
    }
    g_handle_used[dev] = 0;
    return 0;
}

unsigned long long block_capacity(int dev) {
    return mmc_handle_valid(dev) ? sdhci_bcm2712_ops.capacity(0) : 0;
}

int block_read(int dev, unsigned long long lba,
               unsigned int count, unsigned char *buf) {
    if (!mmc_handle_valid(dev)) {
        return -22;
    }
    return sdhci_bcm2712_ops.read(0, lba, count, buf);
}

int block_write(int dev, unsigned long long lba,
                unsigned int count, const unsigned char *buf) {
    if (!mmc_handle_valid(dev)) {
        return -22;
    }
    return sdhci_bcm2712_ops.write(0, lba, count, buf);
}

int block_flush(int dev) {
    if (!mmc_handle_valid(dev)) {
        return -22;
    }
    return sdhci_bcm2712_ops.flush(0);
}
#endif
