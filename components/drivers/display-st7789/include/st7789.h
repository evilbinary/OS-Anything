/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_ST7789_H
#define OA_ST7789_H

#include <stdint.h>

#define ST7789_WIDTH 240
#define ST7789_HEIGHT 240

typedef struct st7789_config {
    int mosi;
    int sclk;
    int cs; /* -1 when tied low on the board */
    int dc;
    int rst;
    int bl;
    unsigned int spi_hz;
} st7789_config_t;

int st7789_init(const st7789_config_t *cfg);
void st7789_draw(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                 const uint16_t *pixels);

#endif /* OA_ST7789_H */
