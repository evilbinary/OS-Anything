/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * RK3568 eMMC (DWCMSHC @ 0xfe310000), SDHCI PIO.
 * Ported from YiYiYa's duck/modules/mmc/rk3568.c; one 512-byte sector per
 * CMD17/CMD24 because multi-block PIO is unreliable below HS200 on this IP.
 */

#include "block_ops.h"
#include "cpu.h"

#define EMMC_BASE 0xFE310000UL
#define CRU_BASE 0xFDD20000UL
#define CRU_CLKSEL28 (CRU_BASE + 0x170)
#define CRU_GATE(n) (CRU_BASE + 0x300 + (n) * 4)

#define CCLK_EMMC_SHIFT 12
#define CCLK_EMMC_375K 5
#define CCLK_EMMC_24M 0
#define BCLK_EMMC_SHIFT 8
#define BCLK_EMMC_125M 2

#define DWCMSHC_EMMC_CTRL 0x52c
#define DWCMSHC_CARD_IS_EMMC 1
#define DWCMSHC_DLL_CTRL 0x800
#define DWCMSHC_DLL_RXCLK 0x804
#define DWCMSHC_DLL_TXCLK 0x808
#define DWCMSHC_DLL_STRBIN 0x80c
#define DWCMSHC_DLL_CMDOUT 0x810
#define DLL_BYPASS (1u << 24)
#define DLL_START (1u << 0)
#define DLL_RXCLK_ORI_GATE (1u << 31)
#define DLL_DLYENA (1u << 27)
#define DLL_STRBIN_DELAY_NUM_SEL (1u << 26)

#define CMD_INHIBIT 0x1
#define DATA_INHIBIT 0x2
#define DATA_AVAILABLE 0x800

#define INT_RESPONSE 0x00000001
#define INT_DATA_END 0x00000002
#define INT_DATA_AVAIL 0x00000020
#define INT_SPACE_AVAIL 0x00000010
#define INT_ERROR 0x00008000

#define TRNS_BLK_CNT_EN 0x02
#define TRNS_READ 0x10
#define CMD_CRC 0x08
#define CMD_INDEX 0x10
#define CMD_DATA 0x20
#define CMD_RESP_SHORT 0x02
#define CMD_RESP_SHORT_BUSY 0x03
#define CMD_RESP_LONG 0x01

static int g_ready;
static unsigned int g_rca;
static int g_high_capacity;
static unsigned long long g_capacity;

static unsigned int rd32(unsigned int off) {
    return *(volatile unsigned int *)(EMMC_BASE + off);
}

static void wr32(unsigned int off, unsigned int value) {
    *(volatile unsigned int *)(EMMC_BASE + off) = value;
}

static void wr8(unsigned int off, unsigned char value) {
    unsigned int base = off & ~3u;
    unsigned int shift = (off & 3u) * 8;
    unsigned int word = rd32(base);
    word = (word & ~(0xffu << shift)) | ((unsigned int)value << shift);
    wr32(base, word);
}

static void delay_us(unsigned int us) {
    unsigned long long freq = cpu_counter_freq();
    if (freq < 1000000ULL) {
        freq = 24000000ULL;
    }
    unsigned long long start = cpu_counter_read();
    unsigned long long ticks = (freq / 1000000ULL) * us;
    if (ticks == 0) {
        ticks = 1;
    }
    while (cpu_counter_read() - start < ticks) {
    }
}

static void cru_mux(unsigned int shift, unsigned int width, unsigned int sel) {
    unsigned int mask = ((1u << width) - 1u) << shift;
    *(volatile unsigned int *)CRU_CLKSEL28 = (mask << 16) | ((sel << shift) & mask);
}

static void cru_ungate(unsigned int con, unsigned int bits) {
    *(volatile unsigned int *)CRU_GATE(con) = bits << 16;
}

static void emmc_clocks_on(void) {
    cru_ungate(9, 0x1fu << 5);
    cru_ungate(35, 1u << 15);
}

static int emmc_clock(int ident) {
    emmc_clocks_on();
    wr8(0x2c, 0);
    if (ident) {
        cru_mux(CCLK_EMMC_SHIFT, 3, CCLK_EMMC_375K);
    } else {
        cru_mux(CCLK_EMMC_SHIFT, 3, CCLK_EMMC_24M);
    }
    cru_mux(BCLK_EMMC_SHIFT, 2, BCLK_EMMC_125M);
    wr8(0x2c, 0x01);
    for (int i = 0; i < 1000; i++) {
        if (rd32(0x2c) & 0x2) {
            break;
        }
        delay_us(10);
    }
    if ((rd32(0x2c) & 0x2) == 0 && ident) {
        cru_mux(CCLK_EMMC_SHIFT, 3, CCLK_EMMC_24M);
        wr8(0x2c, 0x01);
        for (int i = 0; i < 1000; i++) {
            if (rd32(0x2c) & 0x2) {
                break;
            }
            delay_us(10);
        }
    }
    unsigned int clk = rd32(0x2c);
    if ((clk & 0x2) == 0) {
        return -1;
    }
    wr32(0x2c, (clk & ~0xffffu) | ((clk & 0xffffu) | 0x5u));
    return 0;
}

static void dll_bypass(void) {
    wr32(DWCMSHC_DLL_CTRL, DLL_BYPASS | DLL_START);
    wr32(DWCMSHC_DLL_RXCLK, DLL_RXCLK_ORI_GATE);
    wr32(DWCMSHC_DLL_TXCLK, 0);
    wr32(DWCMSHC_DLL_CMDOUT, 0);
    wr32(DWCMSHC_DLL_STRBIN, DLL_DLYENA | DLL_STRBIN_DELAY_NUM_SEL | (0x10u << 16));
}

static int wait_inhibit(unsigned int bits) {
    for (int i = 0; i < 100000; i++) {
        if ((rd32(0x24) & bits) == 0) {
            return 0;
        }
    }
    return -1;
}

static int wait_bits(unsigned int mask) {
    for (int i = 0; i < 200000; i++) {
        unsigned int status = rd32(0x30);
        if (status & INT_ERROR) {
            wr32(0x30, status);
            return -1;
        }
        if ((status & mask) == mask) {
            wr32(0x30, mask);
            return 0;
        }
    }
    return -1;
}

static int emmc_cmd(unsigned char idx, unsigned int arg, unsigned int flags,
                    unsigned int mode, unsigned int *resp) {
    if (wait_inhibit(CMD_INHIBIT | ((flags & CMD_DATA) ? DATA_INHIBIT : 0)) != 0) {
        return -1;
    }
    wr32(0x30, 0xffffffffu);
    wr32(0x08, arg);
    wr32(0x0c, mode | (((unsigned int)idx << 8 | (flags & 0xffu)) << 16));
    if (flags & 3) {
        if (wait_bits(INT_RESPONSE) != 0) {
            return -1;
        }
        if (resp) {
            resp[0] = rd32(0x10);
            resp[1] = rd32(0x14);
            resp[2] = rd32(0x18);
            resp[3] = rd32(0x1c);
        }
        if ((flags & 3) == CMD_RESP_SHORT_BUSY) {
            if (wait_inhibit(DATA_INHIBIT) != 0) {
                return -1;
            }
        }
    } else if (wait_bits(INT_RESPONSE) != 0) {
        return -1;
    }
    return 0;
}

static int pio_read(unsigned char *buf, unsigned int n) {
    unsigned int off = 0;
    if (wait_bits(INT_DATA_AVAIL) != 0) {
        return -1;
    }
    while (off + 4 <= n) {
        int spins = 0;
        while ((rd32(0x24) & DATA_AVAILABLE) == 0) {
            if (++spins > 1000000) {
                return -1;
            }
        }
        unsigned int word = rd32(0x20);
        buf[off + 0] = (unsigned char)word;
        buf[off + 1] = (unsigned char)(word >> 8);
        buf[off + 2] = (unsigned char)(word >> 16);
        buf[off + 3] = (unsigned char)(word >> 24);
        off += 4;
    }
    return wait_bits(INT_DATA_END);
}

static int pio_write(const unsigned char *buf, unsigned int n) {
    unsigned int off = 0;
    if (wait_bits(INT_SPACE_AVAIL) != 0) {
        return -1;
    }
    while (off + 4 <= n) {
        unsigned int word = (unsigned int)buf[off] |
                            ((unsigned int)buf[off + 1] << 8) |
                            ((unsigned int)buf[off + 2] << 16) |
                            ((unsigned int)buf[off + 3] << 24);
        wr32(0x20, word);
        off += 4;
    }
    return wait_bits(INT_DATA_END);
}

static unsigned int sector_arg(unsigned int lba) {
    return g_high_capacity ? lba : lba * 512u;
}

static int read_one(unsigned int lba, unsigned char *buf) {
    wr32(0x04, 512 | (1u << 16));
    if (emmc_cmd(17, sector_arg(lba),
                 CMD_CRC | CMD_INDEX | CMD_DATA | CMD_RESP_SHORT,
                 TRNS_BLK_CNT_EN | TRNS_READ, 0) != 0) {
        return -1;
    }
    return pio_read(buf, 512);
}

static int write_one(unsigned int lba, const unsigned char *buf) {
    wr32(0x04, 512 | (1u << 16));
    if (emmc_cmd(24, sector_arg(lba),
                 CMD_CRC | CMD_INDEX | CMD_DATA | CMD_RESP_SHORT,
                 TRNS_BLK_CNT_EN, 0) != 0) {
        return -1;
    }
    return pio_write(buf, 512);
}

static int read_ext_csd(void) {
    unsigned char csd[512];
    wr32(0x04, 512 | (1u << 16));
    if (emmc_cmd(8, 0, CMD_CRC | CMD_INDEX | CMD_DATA | CMD_RESP_SHORT,
                 TRNS_BLK_CNT_EN | TRNS_READ, 0) != 0) {
        return -1;
    }
    if (pio_read(csd, 512) != 0) {
        return -1;
    }
    g_capacity = (unsigned long long)csd[212] |
                 ((unsigned long long)csd[213] << 8) |
                 ((unsigned long long)csd[214] << 16) |
                 ((unsigned long long)csd[215] << 24);
    return g_capacity ? 0 : -1;
}

static int emmc_start(void) {
    unsigned int resp[4];
    unsigned int ocr = 0;
    int i;

    if (emmc_clock(1) != 0) {
        return -1;
    }
    wr8(0x2f, 0x01);
    for (i = 0; i < 1000; i++) {
        if ((rd32(0x2c) & 0x01000000u) == 0) {
            break;
        }
        delay_us(10);
    }
    wr8(0x29, 0x0f);
    wr8(0x2e, 0x0e);
    wr32(0x34, 0xffffffffu);
    wr32(0x38, 0);
    unsigned int ctrl = rd32(DWCMSHC_EMMC_CTRL) & 0xffffu;
    wr32(DWCMSHC_EMMC_CTRL,
         (rd32(DWCMSHC_EMMC_CTRL) & ~0xffffu) | (ctrl | DWCMSHC_CARD_IS_EMMC));
    dll_bypass();
    if (emmc_clock(1) != 0) {
        return -1;
    }
    delay_us(1000);

    if (emmc_cmd(0, 0, 0, 0, 0) != 0) {
        return -1;
    }
    g_high_capacity = 0;
    for (i = 0; i < 1000; i++) {
        if (emmc_cmd(1, 0x40ff8080u, CMD_RESP_SHORT, 0, resp) != 0) {
            return -1;
        }
        if (resp[0] & 0x80000000u) {
            ocr = resp[0];
            g_high_capacity = (resp[0] & 0x40000000u) != 0;
            break;
        }
        delay_us(1000);
    }
    (void)ocr;
    if (i == 1000) {
        return -1;
    }
    if (emmc_cmd(2, 0, CMD_CRC | CMD_RESP_LONG, 0, resp) != 0) {
        return -1;
    }
    g_rca = 1;
    if (emmc_cmd(3, g_rca << 16, CMD_CRC | CMD_INDEX | CMD_RESP_SHORT, 0, resp) != 0) {
        return -1;
    }
    if (emmc_cmd(7, g_rca << 16, CMD_CRC | CMD_INDEX | CMD_RESP_SHORT_BUSY, 0, resp) != 0) {
        return -1;
    }
    if (emmc_cmd(16, 512, CMD_CRC | CMD_INDEX | CMD_RESP_SHORT, 0, resp) != 0) {
        return -1;
    }
    if (emmc_clock(0) != 0) {
        return -1;
    }
    return read_ext_csd();
}

static int sdhci_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    if (g_ready) {
        return 0;
    }
    g_capacity = 0;
    if (emmc_start() != 0) {
        return -1;
    }
    g_ready = 1;
    return 0;
}

static unsigned long long sdhci_capacity_instance(int instance) {
    return instance == 0 ? g_capacity : 0;
}

static int sdhci_read_instance(int instance, unsigned long long lba,
                               unsigned int count, unsigned char *buf) {
    if (instance != 0 || !g_ready || !buf || lba > 0xFFFFFFFFULL) {
        return -1;
    }
    for (unsigned int i = 0; i < count; i++) {
        if (read_one((unsigned int)(lba + i), buf + i * 512u) != 0) {
            return -1;
        }
    }
    return 0;
}

static int sdhci_write_instance(int instance, unsigned long long lba,
                                unsigned int count, const unsigned char *buf) {
    if (instance != 0 || !g_ready || !buf || lba > 0xFFFFFFFFULL) {
        return -1;
    }
    for (unsigned int i = 0; i < count; i++) {
        if (write_one((unsigned int)(lba + i), buf + i * 512u) != 0) {
            return -1;
        }
    }
    return 0;
}

static int sdhci_flush_instance(int instance) {
    return instance == 0 && g_ready ? 0 : -1;
}

const oa_block_ops_t sdhci_rk3568_ops = {
    .init = sdhci_init_instance,
    .capacity = sdhci_capacity_instance,
    .read = sdhci_read_instance,
    .write = sdhci_write_instance,
    .flush = sdhci_flush_instance,
};

#ifndef OA_BLOCK_OPS_ONLY
#define SDHCI_HANDLES 2

static int g_handle_used[SDHCI_HANDLES];

static int handle_valid(int dev) {
    return dev >= 0 && dev < SDHCI_HANDLES && g_handle_used[dev];
}

int block_open(const char *name) {
    (void)name;
    if (sdhci_rk3568_ops.init(0) != 0) {
        return -2;
    }
    for (int i = 0; i < SDHCI_HANDLES; i++) {
        if (!g_handle_used[i]) {
            g_handle_used[i] = 1;
            return i;
        }
    }
    return -12;
}

int block_close(int dev) {
    if (!handle_valid(dev)) {
        return -22;
    }
    g_handle_used[dev] = 0;
    return 0;
}

unsigned long long block_capacity(int dev) {
    return handle_valid(dev) ? sdhci_rk3568_ops.capacity(0) : 0;
}

int block_read(int dev, unsigned long long lba,
               unsigned int count, unsigned char *buf) {
    if (!handle_valid(dev)) {
        return -22;
    }
    return sdhci_rk3568_ops.read(0, lba, count, buf);
}

int block_write(int dev, unsigned long long lba,
                unsigned int count, const unsigned char *buf) {
    if (!handle_valid(dev)) {
        return -22;
    }
    return sdhci_rk3568_ops.write(0, lba, count, buf);
}

int block_flush(int dev) {
    if (!handle_valid(dev)) {
        return -22;
    }
    return sdhci_rk3568_ops.flush(0);
}
#endif
