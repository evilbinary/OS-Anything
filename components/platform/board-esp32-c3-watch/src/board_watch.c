/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-C3 watch board init (oa_board_init): LCD/touch/LVGL/network
 * bring-up only; process runtime and scheduling live in the kernel.
 */

#include "board_config.h"

#include "cst816s.h"
#include "kernel.h"
#include "serial.h"
#include "st7789.h"
#include "watch_app.h"
#include "wlan.h"

/* The ESP-IDF bootloader leaves RTC WDT running (~9s); disable it before
 * entering the application so the watch is not reset periodically. */
static void watch_disable_rwdt(void) {
    volatile unsigned int *wprotect = (volatile unsigned int *)0x600080a8UL;
    volatile unsigned int *config0 = (volatile unsigned int *)0x60008090UL;
    *wprotect = 0x50d83aa1UL;
    *config0 &= ~((1UL << 31) | (1UL << 12));
    *wprotect = 0UL;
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
    watch_disable_rwdt();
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
    int lcd_ready = st7789_init(&lcd) == 0;
    if (lcd_ready) {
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

    if (lcd_ready && watch_app_init() == 0) {
        serial_puts("[watch] lvgl ready\n");
    } else {
        serial_puts("[watch] lvgl disabled\n");
    }

    if (wlan_init() == 0) {
        serial_puts("[watch] wifi init mode=scan\n");
    } else {
        serial_puts("[watch] wifi disabled: init\n");
    }
    return 0;
}
