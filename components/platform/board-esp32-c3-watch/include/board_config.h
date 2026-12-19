/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * ESP32-C3 watch board pin/clock configuration.  Override with -D if needed.
 */

#ifndef OA_BOARD_CONFIG_H
#define OA_BOARD_CONFIG_H

#ifndef WATCH_LCD_SPI_HZ
#define WATCH_LCD_SPI_HZ 60000000U
#endif
#ifndef WATCH_LCD_MOSI
#define WATCH_LCD_MOSI 6
#endif
#ifndef WATCH_LCD_SCLK
#define WATCH_LCD_SCLK 4
#endif
#ifndef WATCH_LCD_CS
#define WATCH_LCD_CS -1
#endif
#ifndef WATCH_LCD_DC
#define WATCH_LCD_DC 8
#endif
#ifndef WATCH_LCD_RST
#define WATCH_LCD_RST 9
#endif
#ifndef WATCH_LCD_BL
#define WATCH_LCD_BL 10
#endif

#ifndef WATCH_TOUCH_SDA
#define WATCH_TOUCH_SDA 5
#endif
#ifndef WATCH_TOUCH_SCL
#define WATCH_TOUCH_SCL 7
#endif
#ifndef WATCH_TOUCH_ADDR
#define WATCH_TOUCH_ADDR 0x15
#endif

#endif /* OA_BOARD_CONFIG_H */
