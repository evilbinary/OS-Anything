/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * SC8280XP TLMM GPIO implementation for the Himax touchscreen / SPI6 pinmux.
 * Ported from YiYiYa duck/modules/gpio/sc8280xp.c.
 */

#include "tlmm_gpio_sc8280xp.h"

#include "mk.h"
#include "touch_himax_log.h"

typedef unsigned int u32;
typedef unsigned long long u64;

#define TLMM_BASE 0x00F100000UL
#define TLMM_SIZE 0x00100000UL

#define TLMM_CFG_PULL_MSK 0x3u
#define TLMM_CFG_FUNC_SHIFT 2
#define TLMM_CFG_FUNC_MSK (0x7u << TLMM_CFG_FUNC_SHIFT)
#define TLMM_CFG_DRIVE_SHIFT 6
#define TLMM_CFG_OE (1u << 9)

static volatile u32 *g_tlmm;

static u32 tlmm_rd(u32 pin, u32 off) {
    return g_tlmm[((u64)pin * 0x1000u + off) / 4u];
}

static void tlmm_wr(u32 pin, u32 off, u32 val) {
    g_tlmm[((u64)pin * 0x1000u + off) / 4u] = val;
}

int tlmm_gpio_sc8280xp_init(void) {
    if (g_tlmm) {
        return 0;
    }
    long mapped = mk_map_device(TLMM_BASE, TLMM_SIZE);
    if (mapped <= 0) {
        touch_himax_log("[touch] tlmm map failed %ld\n", mapped);
        return -1;
    }
    g_tlmm = (volatile u32 *)(unsigned long)mapped;
    return 0;
}

void tlmm_gpio_sc8280xp_config(unsigned int pin, unsigned int func_val) {
    if (!g_tlmm) {
        return;
    }
    u32 cfg = tlmm_rd(pin, 0x00);
    u32 func;
    cfg &= ~TLMM_CFG_FUNC_MSK;
    cfg |= (3u << TLMM_CFG_DRIVE_SHIFT);
    if (func_val == TLMM_GPIO_FUNC_INPUT) {
        func = 0;
        cfg &= ~TLMM_CFG_OE;
    } else if (func_val == TLMM_GPIO_FUNC_OUTPUT) {
        func = 0;
        cfg |= TLMM_CFG_OE;
    } else {
        func = func_val & 0x7u;
        cfg &= ~TLMM_CFG_OE;
    }
    cfg |= (func << TLMM_CFG_FUNC_SHIFT);
    tlmm_wr(pin, 0x00, cfg);
}

void tlmm_gpio_sc8280xp_pull(unsigned int pin, unsigned int pull_val) {
    if (!g_tlmm) {
        return;
    }
    u32 cfg = tlmm_rd(pin, 0x00);
    u32 pull = 0;
    if (pull_val == TLMM_GPIO_PULL_UP) {
        pull = 3;
    } else if (pull_val == TLMM_GPIO_PULL_DOWN) {
        pull = 1;
    }
    cfg &= ~TLMM_CFG_PULL_MSK;
    cfg |= pull;
    tlmm_wr(pin, 0x00, cfg);
}

void tlmm_gpio_sc8280xp_output(unsigned int pin, unsigned int val) {
    if (!g_tlmm) {
        return;
    }
    u32 v = tlmm_rd(pin, 0x04);
    v &= ~(1u << 1);
    if (val) {
        v |= (1u << 1);
    }
    tlmm_wr(pin, 0x04, v);
}

unsigned int tlmm_gpio_sc8280xp_input(unsigned int pin) {
    if (!g_tlmm) {
        return 0;
    }
    return tlmm_rd(pin, 0x04) & 1u;
}

/* Enable falling-edge raw status latching on an input pin without routing a
 * summary IRQ to the CPU.  The Himax touch record pulse is only ~25 us wide,
 * so polling the GPIO level misses most frames; the latched status bit lets a
 * 200 Hz poll observe every edge.  Matches pinctrl-msm sc8280xp intr_cfg:
 * raw_status_en bit4, polarity bit1, falling edge detection bits2:3 = 2. */
void tlmm_gpio_sc8280xp_irq_falling(unsigned int pin) {
    if (!g_tlmm) {
        return;
    }
    u32 cfg = tlmm_rd(pin, 0x08);
    cfg &= ~((3u << 2) | (1u << 1) | 1u);
    cfg |= (2u << 2) | (1u << 1) | (1u << 4);
    tlmm_wr(pin, 0x08, cfg);
    tlmm_wr(pin, 0x0c, 0); /* sc8280xp acks by writing 0 */
}

int tlmm_gpio_sc8280xp_irq_take(unsigned int pin) {
    if (!g_tlmm) {
        return 0;
    }
    if (tlmm_rd(pin, 0x0c) & 1u) {
        tlmm_wr(pin, 0x0c, 0);
        return 1;
    }
    return 0;
}
