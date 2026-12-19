/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-C3 watch board init (oa_board_init) and polling main loop.
 */

#include "board_config.h"

#include "cst816s.h"
#include "kernel.h"
#include "net_esp32c3.h"
#include "serial.h"
#include "st7789.h"
#include "watch_app.h"

#define TIMG0_BASE 0x6001f000UL
#define TIMG_T0CONFIG 0x00U
#define TIMG_T0UPDATE 0x0cU
#define TIMG_T0LO 0x04U
#define TIMG_T0LOADLO 0x18U
#define TIMG_T0LOADHI 0x1cU
#define TIMG_T0LOAD 0x20U

static int s_lcd_ready;

static void timg_wr(unsigned int off, unsigned int value) {
    *(volatile unsigned int *)(TIMG0_BASE + off) = value;
}

static unsigned int timg_rd(unsigned int off) {
    return *(volatile unsigned int *)(TIMG0_BASE + off);
}

static void board_timer_init(void) {
    /* APB 80MHz / 8000 = 10kHz free-running counter. */
    timg_wr(TIMG_T0CONFIG, (8000U << 13) | (1U << 30));
    timg_wr(TIMG_T0LOADLO, 0);
    timg_wr(TIMG_T0LOADHI, 0);
    timg_wr(TIMG_T0LOAD, 1);
    timg_wr(TIMG_T0UPDATE, 1U << 31);
    timg_wr(TIMG_T0CONFIG, (8000U << 13) | (1U << 30) | (1U << 31));
}

static unsigned int board_ticks(void) {
    timg_wr(TIMG_T0UPDATE, 1U << 31);
    return timg_rd(TIMG_T0LO);
}

static int pin_valid(int pin) {
    return pin >= 0 && pin <= 10;
}

static int touch_pins_valid(void) {
    int sda = WATCH_TOUCH_SDA;
    int scl = WATCH_TOUCH_SCL;
    if (!pin_valid(sda) || !pin_valid(scl) || sda == scl) {
        return 0;
    }
    const int lcd_pins[] = {
        WATCH_LCD_MOSI, WATCH_LCD_SCLK, WATCH_LCD_CS,
        WATCH_LCD_DC, WATCH_LCD_RST, WATCH_LCD_BL,
    };
    for (unsigned int i = 0; i < sizeof(lcd_pins) / sizeof(lcd_pins[0]); i++) {
        if (lcd_pins[i] >= 0 && (lcd_pins[i] == sda || lcd_pins[i] == scl)) {
            return 0;
        }
    }
    return 1;
}

int oa_board_init(void) {
    serial_puts("[watch] boot OS-Anything esp32-c3-watch\n");

    st7789_config_t lcd = {
        .mosi = WATCH_LCD_MOSI,
        .sclk = WATCH_LCD_SCLK,
        .cs = WATCH_LCD_CS,
        .dc = WATCH_LCD_DC,
        .rst = WATCH_LCD_RST,
        .bl = WATCH_LCD_BL,
        .spi_hz = WATCH_LCD_SPI_HZ,
    };
    s_lcd_ready = st7789_init(&lcd) == 0;
    if (s_lcd_ready) {
        serial_puts("[watch] lcd st7789 240x240\n");
    } else {
        serial_puts("[watch] lcd disabled: pins\n");
    }

    int touch_ready = 0;
    if (touch_pins_valid()) {
        cst816s_config_t touch = {
            .sda = WATCH_TOUCH_SDA,
            .scl = WATCH_TOUCH_SCL,
            .addr = WATCH_TOUCH_ADDR,
        };
        touch_ready = cst816s_init(&touch) == 0;
    }
    if (touch_ready) {
        serial_puts("[watch] touch cst816s\n");
    } else {
        serial_puts("[watch] touch cst816s disabled: pins\n");
    }

    if (s_lcd_ready && watch_app_init() == 0) {
        serial_puts("[watch] lvgl ready\n");
    } else {
        serial_puts("[watch] lvgl disabled\n");
    }

    net_esp32c3_init();

    board_timer_init();
    uint32_t last = board_ticks();
    for (;;) {
        uint32_t now = board_ticks();
        uint32_t delta = now - last;
        if (delta >= 10U) {
            uint32_t ms = delta / 10U;
            last += ms * 10U;
            watch_app_tick(ms);
            watch_app_poll();
        }
    }
    return 0;
}
