/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-C3 ST7789 240x240 SPI2 LCD driver (register-level GPSPI2 master).
 * SPI mode 3, MSB first, write-only.  Chunked 16-row window flushes keep the
 * CPU FIFO transaction size bounded.
 */

#include "st7789.h"

#define GPIO_BASE 0x60004000UL
#define IO_MUX_BASE 0x60009000UL
#define SYSTEM_BASE 0x600c0000UL
#define SPI2_BASE 0x60024000UL

#define GPIO_OUT_W1TS 0x08U
#define GPIO_OUT_W1TC 0x0CU
#define GPIO_ENABLE_W1TS 0x24U
#define GPIO_PIN0 0x74U
#define GPIO_IN 0x3CU

#define GPIO_FUNC_OUT_SEL_CFG(pin) (0x554U + (unsigned int)(pin) * 4U)
#define GPIO_PIN_CFG(pin) (GPIO_PIN0 + (unsigned int)(pin) * 4U)

#define IO_MUX_CFG(pin) (0x04U + (unsigned int)(pin) * 4U)
#define IO_MUX_FUN_IE (1U << 9)
#define IO_MUX_FUN_PU (1U << 8)
#define IO_MUX_FUN_PD (1U << 7)
#define IO_MUX_MCU_SEL_GPIO (1U << 12)

#define FSPICLK_OUT_IDX 63U
#define FSPID_OUT_IDX 65U

#define SPI_CMD 0x00U
#define SPI_CTRL 0x08U
#define SPI_CLOCK 0x0CU
#define SPI_USER 0x10U
#define SPI_USER1 0x14U
#define SPI_USER2 0x18U
#define SPI_MS_DLEN 0x1CU
#define SPI_MISC 0x20U
#define SPI_DMA_CONF 0x30U
#define SPI_W0 0x98U
#define SPI_CLK_GATE 0xE8U

#define SPI_CMD_UPDATE (1U << 23)
#define SPI_CMD_USR (1U << 24)
#define SPI_USER_USR_MOSI (1U << 27)
#define SPI_MISC_CK_IDLE_EDGE (1U << 29)
#define SPI_MISC_CS0_DIS (1U << 0)
#define SPI_MISC_CS1_DIS (1U << 1)
#define SPI_MISC_CS2_DIS (1U << 2)
#define SPI_MISC_CS3_DIS (1U << 3)
#define SPI_MISC_CS4_DIS (1U << 4)
#define SPI_MISC_CS5_DIS (1U << 5)

#define SPI_FIFO_BYTES 64U
#define ST7789_CHUNK_ROWS 16U
#define ST7789_MAX_GPIO 10

#define SYSTEM_PERIP_CLK_EN0 0x010U
#define SYSTEM_PERIP_RST_EN0 0x018U
#define SYSTEM_SPI2_BIT (1U << 6)

static st7789_config_t s_cfg;
static int s_ready;

static void reg_wr(unsigned long addr, unsigned int value) {
    *(volatile unsigned int *)addr = value;
}

static unsigned int reg_rd(unsigned long addr) {
    return *(volatile unsigned int *)addr;
}

static void gpio_out_enable(int pin, int enable) {
    reg_wr(GPIO_BASE + (enable ? GPIO_ENABLE_W1TS : 0x28U), 1U << (unsigned int)pin);
}

static void gpio_set_level(int pin, int level) {
    reg_wr(GPIO_BASE + (level ? GPIO_OUT_W1TS : GPIO_OUT_W1TC),
           1U << (unsigned int)pin);
}

static void gpio_config(int pin, int input, int pullup) {
    unsigned long mux = IO_MUX_BASE + IO_MUX_CFG(pin);
    unsigned int value = reg_rd(mux);
    value &= ~(7U << 12);
    value |= IO_MUX_MCU_SEL_GPIO;
    if (input) {
        value |= IO_MUX_FUN_IE;
    } else {
        value &= ~IO_MUX_FUN_IE;
    }
    if (pullup) {
        value |= IO_MUX_FUN_PU;
        value &= ~IO_MUX_FUN_PD;
    } else {
        value &= ~(IO_MUX_FUN_PU | IO_MUX_FUN_PD);
    }
    reg_wr(mux, value);
}

static void gpio_route_output(int pin, unsigned int signal) {
    gpio_config(pin, 0, 0);
    reg_wr(GPIO_BASE + GPIO_FUNC_OUT_SEL_CFG(pin), signal);
    gpio_out_enable(pin, 1);
}

static int pin_ok(int pin) {
    return pin >= 0 && pin <= ST7789_MAX_GPIO;
}

static int validate_config(const st7789_config_t *cfg) {
    if (!cfg) {
        return -22;
    }
    if (!pin_ok(cfg->mosi) || !pin_ok(cfg->sclk) || !pin_ok(cfg->dc) ||
        !pin_ok(cfg->rst) || !pin_ok(cfg->bl)) {
        return -22;
    }
    if (cfg->cs != -1 && !pin_ok(cfg->cs)) {
        return -22;
    }
    const int pins[6] = {cfg->mosi, cfg->sclk, cfg->cs, cfg->dc, cfg->rst, cfg->bl};
    for (int i = 0; i < 6; i++) {
        if (pins[i] == -1) {
            continue;
        }
        for (int j = 0; j < i; j++) {
            if (pins[j] == pins[i]) {
                return -22;
            }
        }
    }
    return 0;
}

static void delay_loop(unsigned long iterations) {
    for (volatile unsigned long i = 0; i < iterations; i++) {
    }
}

static void lcd_delay_ms(unsigned int ms) {
    while (ms--) {
        delay_loop(32000UL);
    }
}

static void spi_clock_config(unsigned int hz) {
    const unsigned int fapb = 80000000U;
    if (hz == 0) {
        hz = 40000000U;
    }
    unsigned int best_n = 2;
    unsigned int best_pre = 1;
    unsigned int best_err = 0xffffffffU;
    for (unsigned int n = 2; n <= 64; n++) {
        unsigned int pre = ((fapb / n) + (hz / 2U)) / hz;
        if (pre == 0) {
            pre = 1;
        }
        if (pre > 16) {
            pre = 16;
        }
        unsigned int freq = fapb / (pre * n);
        unsigned int err = freq > hz ? freq - hz : hz - freq;
        if (err < best_err) {
            best_err = err;
            best_n = n;
            best_pre = pre;
        }
    }
    unsigned int n = best_n;
    unsigned int pre = best_pre;
    unsigned int h = (128U * n + 127U) / 256U;
    if (h == 0) {
        h = 1;
    }
    unsigned int clock = ((n - 1U) << 0) | ((h - 1U) << 6) |
                         ((n - 1U) << 12) | ((pre - 1U) << 18);
    reg_wr(SPI2_BASE + SPI_CLOCK, clock);
}

static void spi_init(unsigned int hz) {
    reg_wr(SYSTEM_BASE + SYSTEM_PERIP_CLK_EN0,
           reg_rd(SYSTEM_BASE + SYSTEM_PERIP_CLK_EN0) | SYSTEM_SPI2_BIT);
    reg_wr(SYSTEM_BASE + SYSTEM_PERIP_RST_EN0,
           reg_rd(SYSTEM_BASE + SYSTEM_PERIP_RST_EN0) | SYSTEM_SPI2_BIT);
    reg_wr(SYSTEM_BASE + SYSTEM_PERIP_RST_EN0,
           reg_rd(SYSTEM_BASE + SYSTEM_PERIP_RST_EN0) & ~SYSTEM_SPI2_BIT);

    reg_wr(SPI2_BASE + SPI_CLK_GATE, 0x7U);
    reg_wr(SPI2_BASE + SPI_CTRL, 0x0U);
    spi_clock_config(hz);
    reg_wr(SPI2_BASE + SPI_USER, SPI_USER_USR_MOSI);
    reg_wr(SPI2_BASE + SPI_USER1, 0x0U);
    reg_wr(SPI2_BASE + SPI_USER2, 0x0U);
    reg_wr(SPI2_BASE + SPI_MISC,
           SPI_MISC_CK_IDLE_EDGE | SPI_MISC_CS0_DIS | SPI_MISC_CS1_DIS |
               SPI_MISC_CS2_DIS | SPI_MISC_CS3_DIS | SPI_MISC_CS4_DIS |
               SPI_MISC_CS5_DIS);
    reg_wr(SPI2_BASE + SPI_DMA_CONF, 0x0U);

    reg_wr(SPI2_BASE + SPI_CMD, SPI_CMD_UPDATE);
    while (reg_rd(SPI2_BASE + SPI_CMD) & SPI_CMD_UPDATE) {
    }
}

static void spi_tx(const unsigned char *data, unsigned int len) {
    unsigned int offset = 0;
    while (offset < len) {
        unsigned int chunk = len - offset;
        if (chunk > SPI_FIFO_BYTES) {
            chunk = SPI_FIFO_BYTES;
        }
        for (unsigned int i = 0; i < chunk; i += 4U) {
            unsigned int word = 0;
            for (unsigned int j = 0; j < 4U && i + j < chunk; j++) {
                word |= (unsigned int)data[offset + i + j] << (8U * j);
            }
            reg_wr(SPI2_BASE + SPI_W0 + (i / 4U) * 4U, word);
        }
        reg_wr(SPI2_BASE + SPI_MS_DLEN, chunk * 8U - 1U);
        reg_wr(SPI2_BASE + SPI_CMD, SPI_CMD_UPDATE);
        while (reg_rd(SPI2_BASE + SPI_CMD) & SPI_CMD_UPDATE) {
        }
        reg_wr(SPI2_BASE + SPI_CMD, SPI_CMD_USR);
        while (reg_rd(SPI2_BASE + SPI_CMD) & SPI_CMD_USR) {
        }
        offset += chunk;
    }
}

static void lcd_cs(int active) {
    if (s_cfg.cs >= 0) {
        gpio_set_level(s_cfg.cs, active ? 0 : 1);
    }
}

static void lcd_cmd_raw(uint8_t cmd) {
    gpio_set_level(s_cfg.dc, 0);
    spi_tx(&cmd, 1U);
}

static void lcd_data_raw(const uint8_t *data, unsigned int len) {
    if (!data || len == 0) {
        return;
    }
    gpio_set_level(s_cfg.dc, 1);
    spi_tx(data, len);
}

static void lcd_write_cmd(uint8_t cmd, const uint8_t *data, unsigned int len) {
    lcd_cs(1);
    lcd_cmd_raw(cmd);
    lcd_data_raw(data, len);
    lcd_cs(0);
}

static void lcd_set_window_unsafe(uint16_t x0, uint16_t y0, uint16_t x1,
                                  uint16_t y1) {
    uint8_t col[4] = {
        (uint8_t)(x0 >> 8), (uint8_t)(x0 & 0xffU),
        (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xffU),
    };
    uint8_t row[4] = {
        (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xffU),
        (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xffU),
    };
    lcd_cmd_raw(0x2A);
    lcd_data_raw(col, sizeof(col));
    lcd_cmd_raw(0x2B);
    lcd_data_raw(row, sizeof(row));
}

static void lcd_panel_init(void) {
    gpio_set_level(s_cfg.bl, 0);
    gpio_set_level(s_cfg.rst, 1);
    lcd_delay_ms(10);
    gpio_set_level(s_cfg.rst, 0);
    lcd_delay_ms(20);
    gpio_set_level(s_cfg.rst, 1);
    lcd_delay_ms(120);

    static const uint8_t b6[] = {0x0A, 0x82};
    static const uint8_t b0[] = {0x00, 0xE0};
    static const uint8_t colmod[] = {0x55};
    static const uint8_t b2[] = {0x0C, 0x0C, 0x00, 0x33, 0x33};
    static const uint8_t b7[] = {0x35};
    static const uint8_t bb[] = {0x28};
    static const uint8_t c0[] = {0x0C};
    static const uint8_t c2[] = {0x01, 0xFF};
    static const uint8_t c3[] = {0x10};
    static const uint8_t c4[] = {0x20};
    static const uint8_t c6[] = {0x0F};
    static const uint8_t d0[] = {0xA4, 0xA1};
    static const uint8_t e0[] = {
        0xD0, 0x00, 0x02, 0x07, 0x0A, 0x28, 0x32,
        0x44, 0x42, 0x06, 0x0E, 0x12, 0x14, 0x17,
    };
    static const uint8_t e1[] = {
        0xD0, 0x00, 0x02, 0x07, 0x0A, 0x28, 0x31,
        0x54, 0x47, 0x0E, 0x1C, 0x17, 0x1B, 0x1E,
    };

    lcd_write_cmd(0x11, 0, 0);
    lcd_delay_ms(120);
    lcd_write_cmd(0x13, 0, 0);
    {
        static const uint8_t madctl[] = {0x08};
        lcd_write_cmd(0x36, madctl, sizeof(madctl));
    }
    lcd_write_cmd(0xB6, b6, sizeof(b6));
    lcd_write_cmd(0xB0, b0, sizeof(b0));
    lcd_write_cmd(0x3A, colmod, sizeof(colmod));
    lcd_delay_ms(10);
    lcd_write_cmd(0xB2, b2, sizeof(b2));
    lcd_write_cmd(0xB7, b7, sizeof(b7));
    lcd_write_cmd(0xBB, bb, sizeof(bb));
    lcd_write_cmd(0xC0, c0, sizeof(c0));
    lcd_write_cmd(0xC2, c2, sizeof(c2));
    lcd_write_cmd(0xC3, c3, sizeof(c3));
    lcd_write_cmd(0xC4, c4, sizeof(c4));
    lcd_write_cmd(0xC6, c6, sizeof(c6));
    lcd_write_cmd(0xD0, d0, sizeof(d0));
    lcd_write_cmd(0xE0, e0, sizeof(e0));
    lcd_write_cmd(0xE1, e1, sizeof(e1));
    lcd_write_cmd(0x21, 0, 0);
    lcd_write_cmd(0x29, 0, 0);
    lcd_delay_ms(120);
    gpio_set_level(s_cfg.bl, 1);
}

int st7789_init(const st7789_config_t *cfg) {
    s_ready = 0;
    int rc = validate_config(cfg);
    if (rc != 0) {
        return rc;
    }
    s_cfg = *cfg;

    gpio_route_output(s_cfg.sclk, FSPICLK_OUT_IDX);
    gpio_route_output(s_cfg.mosi, FSPID_OUT_IDX);

    gpio_config(s_cfg.dc, 0, 0);
    gpio_out_enable(s_cfg.dc, 1);
    gpio_set_level(s_cfg.dc, 0);
    gpio_config(s_cfg.rst, 0, 0);
    gpio_out_enable(s_cfg.rst, 1);
    gpio_set_level(s_cfg.rst, 1);
    gpio_config(s_cfg.bl, 0, 0);
    gpio_out_enable(s_cfg.bl, 1);
    gpio_set_level(s_cfg.bl, 0);
    if (s_cfg.cs >= 0) {
        gpio_config(s_cfg.cs, 0, 0);
        gpio_out_enable(s_cfg.cs, 1);
        gpio_set_level(s_cfg.cs, 1);
    }

    spi_init(s_cfg.spi_hz);
    lcd_panel_init();
    s_ready = 1;
    return 0;
}

void st7789_draw(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                 const uint16_t *pixels) {
    if (!s_ready || !pixels || w == 0 || h == 0) {
        return;
    }
    if (x >= ST7789_WIDTH || y >= ST7789_HEIGHT) {
        return;
    }
    if (x + w > ST7789_WIDTH) {
        w = (uint16_t)(ST7789_WIDTH - x);
    }
    if (y + h > ST7789_HEIGHT) {
        h = (uint16_t)(ST7789_HEIGHT - y);
    }
    while (h > 0) {
        uint16_t rows = h > ST7789_CHUNK_ROWS ? ST7789_CHUNK_ROWS : h;
        lcd_cs(1);
        lcd_set_window_unsafe(x, y, (uint16_t)(x + w - 1),
                              (uint16_t)(y + rows - 1));
        lcd_cmd_raw(0x2C);
        gpio_set_level(s_cfg.dc, 1);
        spi_tx((const unsigned char *)pixels, (unsigned int)w * rows * 2U);
        lcd_cs(0);
        pixels += (unsigned int)w * rows;
        y = (uint16_t)(y + rows);
        h = (uint16_t)(h - rows);
    }
}
