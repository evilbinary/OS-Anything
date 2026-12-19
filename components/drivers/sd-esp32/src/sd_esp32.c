/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Classic ESP32-CAM microSD slot block driver (SPI mode, bit-banged).
 *
 * AI-Thinker ESP32-CAM microSD wiring:
 *   CLK  GPIO14   CMD/MOSI GPIO15   D0/MISO GPIO2
 *   D1   GPIO4    D2       GPIO12   D3/CS   GPIO13
 *
 * Exposes a single block.v1 device backed by SDSC/SDHC/SDXC sector I/O.
 * SPI mode only needs CLK/CMD/D0/D3; D1/D2 are held pulled up.
 */

#include <stdint.h>

#include "block.h"
#include "gpio.h"
#include "sd_esp32.h"

#define SD_PIN_CLK 14U
#define SD_PIN_CMD 15U
#define SD_PIN_D0 2U
#define SD_PIN_D1 4U
#define SD_PIN_D2 12U
#define SD_PIN_D3 13U

#define SD_CLK SD_PIN_CLK
#define SD_CS SD_PIN_D3
#define SD_MOSI SD_PIN_CMD
#define SD_MISO SD_PIN_D0

#define SD_INIT_HALF_CYCLES 400U   /* ~100 kHz at 80 MHz */
#define SD_FAST_HALF_CYCLES 40U    /* ~1 MHz at 80 MHz */

#define SD_TOKEN_START_BLOCK 0xFEU
#define SD_DATA_RESPONSE_MASK 0x1FU
#define SD_DATA_RESPONSE_OK 0x05U

static uint32_t g_half_cycles = SD_INIT_HALF_CYCLES;
static int g_ready;
static int g_sdhc;
static unsigned long long g_sectors;
static int g_handle_used;
static int g_last_error;

static inline uint32_t ccount_read(void) {
    uint32_t value;
    __asm__ volatile("rsr %0, ccount" : "=r"(value));
    return value;
}

static void delay_cycles(uint32_t cycles) {
    uint32_t start = ccount_read();
    while ((uint32_t)(ccount_read() - start) < cycles) {
    }
}

static void delay_ms(uint32_t ms) {
    /* boot-esp32 runs the CPU at 80 MHz (80000 cycles/ms). */
    while (ms-- > 0) {
        delay_cycles(80000U);
    }
}

static unsigned char spi_xfer(unsigned char out) {
    unsigned char in = 0;
    for (int i = 7; i >= 0; i--) {
        gpio_output(0, SD_MOSI, ((unsigned int)out >> i) & 1U);
        delay_cycles(g_half_cycles);
        gpio_output(0, SD_CLK, 1);
        delay_cycles(g_half_cycles);
        if (gpio_input(0, SD_MISO)) {
            in |= (unsigned char)(1U << i);
        }
        gpio_output(0, SD_CLK, 0);
    }
    return in;
}

static void sd_cs_high_release(void) {
    gpio_output(0, SD_CS, 1);
    (void)spi_xfer(0xFF);
    delay_cycles(g_half_cycles);
}

static void sd_pins_init(void) {
    /* Set output latches before enabling output drivers to avoid glitches. */
    gpio_output(0, SD_CS, 1);
    gpio_output(0, SD_MOSI, 1);
    gpio_output(0, SD_CLK, 0);
    gpio_config(0, SD_CS, GPIO_FUNC_OUTPUT);
    gpio_config(0, SD_MOSI, GPIO_FUNC_OUTPUT);
    gpio_config(0, SD_CLK, GPIO_FUNC_OUTPUT);

    gpio_config(0, SD_MISO, GPIO_FUNC_INPUT);
    gpio_pull(0, SD_MISO, GPIO_PULL_UP);
    gpio_config(0, SD_PIN_D1, GPIO_FUNC_INPUT);
    gpio_pull(0, SD_PIN_D1, GPIO_PULL_UP);
    gpio_config(0, SD_PIN_D2, GPIO_FUNC_INPUT);
    gpio_pull(0, SD_PIN_D2, GPIO_PULL_UP);
}

static int sd_cmd_begin(unsigned char cmd, uint32_t arg, unsigned char crc,
                        unsigned char *r1) {
    gpio_output(0, SD_CS, 0);
    delay_cycles(g_half_cycles);
    (void)spi_xfer((unsigned char)(0x40U | cmd));
    (void)spi_xfer((unsigned char)(arg >> 24));
    (void)spi_xfer((unsigned char)(arg >> 16));
    (void)spi_xfer((unsigned char)(arg >> 8));
    (void)spi_xfer((unsigned char)arg);
    (void)spi_xfer(crc);

    for (int i = 0; i < 128; i++) {
        unsigned char resp = spi_xfer(0xFF);
        if ((resp & 0x80U) == 0U) {
            *r1 = resp;
            return 0;
        }
    }
    *r1 = 0xFF;
    return -1;
}

static int sd_cmd(unsigned char cmd, uint32_t arg, unsigned char crc,
                  unsigned char *r1) {
    int rc = sd_cmd_begin(cmd, arg, crc, r1);
    sd_cs_high_release();
    return rc;
}

static int sd_read_csd(unsigned long long *sectors_out) {
    unsigned char r1 = 0xFF;
    unsigned char csd[16];
    if (sd_cmd_begin(9, 0, 0x01, &r1) != 0 || r1 != 0x00) {
        sd_cs_high_release();
        return -1;
    }
    unsigned char token = 0xFF;
    for (unsigned long i = 0; i < 200000UL; i++) {
        token = spi_xfer(0xFF);
        if (token != 0xFF) {
            break;
        }
    }
    if (token != SD_TOKEN_START_BLOCK) {
        sd_cs_high_release();
        return -1;
    }
    for (int i = 0; i < 16; i++) {
        csd[i] = spi_xfer(0xFF);
    }
    (void)spi_xfer(0xFF);
    (void)spi_xfer(0xFF);
    sd_cs_high_release();

    unsigned int structure = ((unsigned int)csd[0] >> 6) & 3U;
    if (structure == 1U) {
        unsigned int c_size = ((unsigned int)(csd[7] & 0x3FU) << 16) |
                              ((unsigned int)csd[8] << 8) |
                              (unsigned int)csd[9];
        *sectors_out = ((unsigned long long)c_size + 1ULL) * 1024ULL;
    } else {
        unsigned int c_size =
            ((unsigned int)(csd[6] & 0x03U) << 10) |
            ((unsigned int)csd[7] << 2) |
            ((unsigned int)(csd[8] & 0xC0U) >> 6);
        unsigned int c_size_mult =
            ((unsigned int)(csd[9] & 0x03U) << 1) |
            ((unsigned int)(csd[10] & 0x80U) >> 7);
        unsigned int read_bl_len = (unsigned int)(csd[5] & 0x0FU);
        unsigned long long block_len = 1ULL << read_bl_len;
        unsigned long long mult = 1ULL << (c_size_mult + 2U);
        unsigned long long bytes =
            ((unsigned long long)c_size + 1ULL) * mult * block_len;
        *sectors_out = bytes / 512ULL;
    }
    return *sectors_out > 0 ? 0 : -1;
}

static int sd_init(void) {
    if (g_ready) {
        return 0;
    }
    g_last_error = 0;
    g_half_cycles = SD_INIT_HALF_CYCLES;
    sd_pins_init();

    /* >= 74 clocks with CS high and DI high for native -> SPI transition. */
    for (int i = 0; i < 12; i++) {
        (void)spi_xfer(0xFF);
    }
    delay_ms(2);

    unsigned char r1 = 0xFF;
    int in_idle = 0;
    for (int attempt = 0; attempt < 8; attempt++) {
        if (sd_cmd(0, 0, 0x95, &r1) == 0 && r1 == 0x01) {
            in_idle = 1;
            break;
        }
        delay_ms(5);
    }
    if (!in_idle) {
        g_last_error = -101;
        return -1;
    }

    int v2 = 0;
    if (sd_cmd_begin(8, 0x000001AAUL, 0x87, &r1) == 0) {
        unsigned char r7[4];
        for (int i = 0; i < 4; i++) {
            r7[i] = spi_xfer(0xFF);
        }
        sd_cs_high_release();
        if (r1 == 0x01 && r7[2] == 0x01 && r7[3] == 0xAA) {
            v2 = 1;
        } else if ((r1 & 0x04U) == 0 && r1 != 0x05) {
            g_last_error = -102;
            return -1;
        }
    } else {
        sd_cs_high_release();
        g_last_error = -102;
        return -1;
    }

    uint32_t acmd41_arg = v2 ? 0x40000000UL : 0UL;
    int ready = 0;
    for (int i = 0; i < 1000; i++) {
        unsigned char r55 = 0xFF;
        unsigned char r41 = 0xFF;
        if (sd_cmd(55, 0, 0x01, &r55) != 0) {
            g_last_error = -103;
            return -1;
        }
        if ((r55 & 0xFEU) != 0U) {
            g_last_error = -104;
            return -1;
        }
        if (sd_cmd(41, acmd41_arg, 0x01, &r41) != 0) {
            g_last_error = -105;
            return -1;
        }
        if (r41 == 0x00) {
            ready = 1;
            break;
        }
        if ((r41 & 0xFEU) != 0U) {
            g_last_error = -106;
            return -1;
        }
        delay_ms(1);
    }
    if (!ready) {
        g_last_error = -107;
        return -1;
    }

    g_sdhc = 0;
    unsigned char ocr[4];
    if (sd_cmd_begin(58, 0, 0x01, &r1) != 0 || r1 != 0x00) {
        sd_cs_high_release();
        g_last_error = -108;
        return -1;
    }
    for (int i = 0; i < 4; i++) {
        ocr[i] = spi_xfer(0xFF);
    }
    sd_cs_high_release();
    if (v2 && (ocr[0] & 0x40U) != 0U) {
        g_sdhc = 1;
    }

    if (!g_sdhc) {
        if (sd_cmd(16, 512, 0x01, &r1) != 0 || r1 != 0x00) {
            g_last_error = -109;
            return -1;
        }
    }

    if (sd_read_csd(&g_sectors) != 0) {
        /* Capacity is informational; keep a conservative fallback. */
        g_sectors = 0;
    }
    g_ready = 1;
    g_half_cycles = SD_FAST_HALF_CYCLES;
    return 0;
}

static uint32_t sd_block_address(unsigned long long lba) {
    if (g_sdhc) {
        return (uint32_t)lba;
    }
    return (uint32_t)(lba << 9);
}

static int sd_read_sector(unsigned long long lba, unsigned char *buf) {
    unsigned char r1 = 0xFF;
    if (sd_cmd_begin(17, sd_block_address(lba), 0x01, &r1) != 0 ||
        r1 != 0x00) {
        sd_cs_high_release();
        return -1;
    }
    unsigned char token = 0xFF;
    for (unsigned long i = 0; i < 200000UL; i++) {
        token = spi_xfer(0xFF);
        if (token != 0xFF) {
            break;
        }
    }
    if (token != SD_TOKEN_START_BLOCK) {
        sd_cs_high_release();
        return -1;
    }
    for (int i = 0; i < 512; i++) {
        buf[i] = spi_xfer(0xFF);
    }
    (void)spi_xfer(0xFF);
    (void)spi_xfer(0xFF);
    sd_cs_high_release();
    return 0;
}

static int sd_write_sector(unsigned long long lba, const unsigned char *buf) {
    unsigned char r1 = 0xFF;
    if (sd_cmd_begin(24, sd_block_address(lba), 0x01, &r1) != 0 ||
        r1 != 0x00) {
        sd_cs_high_release();
        return -1;
    }
    (void)spi_xfer(0xFF);
    (void)spi_xfer(SD_TOKEN_START_BLOCK);
    for (int i = 0; i < 512; i++) {
        (void)spi_xfer(buf[i]);
    }
    (void)spi_xfer(0xFF);
    (void)spi_xfer(0xFF);

    unsigned char resp = 0xFF;
    for (int i = 0; i < 128; i++) {
        resp = spi_xfer(0xFF);
        if (resp != 0xFF) {
            break;
        }
    }
    if ((resp & SD_DATA_RESPONSE_MASK) != SD_DATA_RESPONSE_OK) {
        sd_cs_high_release();
        return -1;
    }

    unsigned char busy = 0x00;
    for (unsigned long i = 0; i < 400000UL; i++) {
        busy = spi_xfer(0xFF);
        if (busy == 0xFF) {
            break;
        }
    }
    if (busy != 0xFF) {
        sd_cs_high_release();
        return -1;
    }
    sd_cs_high_release();
    return 0;
}

int sd_esp32_last_error(void) {
    return g_last_error;
}

int block_open(const char *name) {
    (void)name;
    if (!g_ready && sd_init() != 0) {
        return -2;
    }
    if (g_handle_used) {
        return -16;
    }
    g_handle_used = 1;
    return 0;
}

int block_close(int dev) {
    if (dev != 0 || !g_handle_used) {
        return -22;
    }
    g_handle_used = 0;
    return 0;
}

unsigned long long block_capacity(int dev) {
    if (dev != 0 || !g_handle_used) {
        return 0;
    }
    return g_sectors;
}

int block_read(int dev, unsigned long long lba,
               unsigned int count, unsigned char *buf) {
    if (dev != 0 || !g_handle_used || !buf) {
        return -22;
    }
    if (count == 0) {
        return 0;
    }
    if (g_sectors != 0 && (lba >= g_sectors || count > g_sectors - lba)) {
        return -22;
    }
    for (unsigned int i = 0; i < count; i++) {
        if (sd_read_sector(lba + i, buf + (unsigned long)i * 512UL) != 0) {
            g_last_error = -201;
            return -5;
        }
    }
    return 0;
}

int block_write(int dev, unsigned long long lba,
                unsigned int count, const unsigned char *buf) {
    if (dev != 0 || !g_handle_used || !buf) {
        return -22;
    }
    if (count == 0) {
        return 0;
    }
    if (g_sectors != 0 && (lba >= g_sectors || count > g_sectors - lba)) {
        return -22;
    }
    for (unsigned int i = 0; i < count; i++) {
        if (sd_write_sector(lba + i,
                            buf + (unsigned long)i * 512UL) != 0) {
            g_last_error = -202;
            return -5;
        }
    }
    return 0;
}

int block_flush(int dev) {
    if (dev != 0 || !g_handle_used) {
        return -22;
    }
    return 0;
}
