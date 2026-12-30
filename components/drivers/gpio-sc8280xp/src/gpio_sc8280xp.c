/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP TLMM GPIO driver implementing gpio.v1.
 *
 * TLMM has one 0x1000-byte register window per pin:
 *   +0x00 CFG: pull [1:0], func [5:2], drive [8:6], output enable [9]
 *   +0x04 IO:  input level [0], output level [1]
 *   +0x08 IRQ CFG
 *   +0x0c IRQ status
 */

#include "gpio_ops.h"
#include "gpio_sc8280xp.h"
#include "runtime.h"

#include <stdint.h>

#define GPIO_SC8280XP_BASE 0x00F100000UL
#define GPIO_SC8280XP_SIZE 0x00100000UL
#define GPIO_SC8280XP_MAX_PIN 255u

#define TLMM_CFG_REG 0x00u
#define TLMM_IO_REG 0x04u
#define TLMM_IRQ_CFG_REG 0x08u
#define TLMM_IRQ_STATUS_REG 0x0cu

#define TLMM_CFG_PULL_MASK 0x3u
#define TLMM_CFG_FUNC_SHIFT 2u
#define TLMM_CFG_FUNC_MASK (0xfu << TLMM_CFG_FUNC_SHIFT)
#define TLMM_CFG_DRIVE_SHIFT 6u
#define TLMM_CFG_DRIVE_MASK (0x7u << TLMM_CFG_DRIVE_SHIFT)
#define TLMM_CFG_OE (1u << 9)

static volatile uint8_t *g_tlmm;

static int tlmm_ensure(void) {
    if (g_tlmm) {
        return 0;
    }
    long mapped = rt_map_device(GPIO_SC8280XP_BASE, GPIO_SC8280XP_SIZE);
    if (mapped <= 0) {
        return -1;
    }
    g_tlmm = (volatile uint8_t *)(uintptr_t)mapped;
    return 0;
}

static uint32_t tlmm_rd(unsigned int pin, uint32_t off) {
    uint32_t value =
        *(volatile uint32_t *)(g_tlmm + (uintptr_t)pin * 0x1000u + off);
    __asm__ volatile("dmb sy" ::: "memory");
    return value;
}

static void tlmm_wr(unsigned int pin, uint32_t off, uint32_t value) {
    *(volatile uint32_t *)(g_tlmm + (uintptr_t)pin * 0x1000u + off) = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

static int pin_ok(unsigned int pin) { return pin <= GPIO_SC8280XP_MAX_PIN; }

static int gpio_sc8280xp_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    return tlmm_ensure();
}

static void gpio_sc8280xp_config_instance(int instance, unsigned int gpio,
                                         unsigned int pin, unsigned int val) {
    (void)gpio;
    if (instance != 0 || !pin_ok(pin) || tlmm_ensure() != 0) {
        return;
    }
    uint32_t cfg = tlmm_rd(pin, TLMM_CFG_REG);
    unsigned int func = 0;
    cfg &= ~(TLMM_CFG_FUNC_MASK | TLMM_CFG_DRIVE_MASK);
    cfg |= 3u << TLMM_CFG_DRIVE_SHIFT;
    if (val == GPIO_FUNC_INPUT || val == GPIO_FUNC_NONE) {
        cfg &= ~TLMM_CFG_OE;
    } else if (val == GPIO_FUNC_OUTPUT) {
        cfg |= TLMM_CFG_OE;
    } else if (val <= GPIO_FUNC_ALTF7) {
        func = val;
        cfg &= ~TLMM_CFG_OE;
    } else {
        return;
    }
    cfg |= func << TLMM_CFG_FUNC_SHIFT;
    tlmm_wr(pin, TLMM_CFG_REG, cfg);
}

static void gpio_sc8280xp_pull_instance(int instance, unsigned int gpio,
                                       unsigned int pin, unsigned int val) {
    (void)gpio;
    if (instance != 0 || !pin_ok(pin) || tlmm_ensure() != 0) {
        return;
    }
    uint32_t pull = 0;
    if (val == GPIO_PULL_DOWN) {
        pull = 1;
    } else if (val == GPIO_PULL_UP) {
        pull = 3;
    } else if (val != GPIO_PULL_NONE) {
        return;
    }
    uint32_t cfg = tlmm_rd(pin, TLMM_CFG_REG);
    cfg = (cfg & ~TLMM_CFG_PULL_MASK) | pull;
    tlmm_wr(pin, TLMM_CFG_REG, cfg);
}

static void gpio_sc8280xp_output_instance(int instance, unsigned int gpio,
                                         unsigned int pin, unsigned int val) {
    (void)gpio;
    if (instance != 0 || !pin_ok(pin) || tlmm_ensure() != 0) {
        return;
    }
    uint32_t io = tlmm_rd(pin, TLMM_IO_REG) & ~(1u << 1);
    if (val) {
        io |= 1u << 1;
    }
    tlmm_wr(pin, TLMM_IO_REG, io);
}

static unsigned int gpio_sc8280xp_input_instance(int instance,
                                                 unsigned int gpio,
                                                 unsigned int pin) {
    (void)gpio;
    if (instance != 0 || !pin_ok(pin) || tlmm_ensure() != 0) {
        return 0u;
    }
    return tlmm_rd(pin, TLMM_IO_REG) & 1u;
}

const oa_gpio_ops_t gpio_sc8280xp_ops = {
    .init = gpio_sc8280xp_init_instance,
    .config = gpio_sc8280xp_config_instance,
    .pull = gpio_sc8280xp_pull_instance,
    .output = gpio_sc8280xp_output_instance,
    .input = gpio_sc8280xp_input_instance,
};

void gpio_sc8280xp_config_mux(unsigned int pin, unsigned int func,
                              unsigned int pull, unsigned int drive,
                              int output_enable) {
    if (!pin_ok(pin) || tlmm_ensure() != 0) {
        return;
    }
    uint32_t cfg = tlmm_rd(pin, TLMM_CFG_REG);
    cfg &= ~(TLMM_CFG_FUNC_MASK | TLMM_CFG_DRIVE_MASK | TLMM_CFG_PULL_MASK |
             TLMM_CFG_OE);
    cfg |= ((func & 0xfu) << TLMM_CFG_FUNC_SHIFT) |
           (pull & TLMM_CFG_PULL_MASK) |
           ((drive & 0x7u) << TLMM_CFG_DRIVE_SHIFT);
    if (output_enable) {
        cfg |= TLMM_CFG_OE;
    }
    tlmm_wr(pin, TLMM_CFG_REG, cfg);
}

void gpio_sc8280xp_set_drive(unsigned int pin, unsigned int drive) {
    if (!pin_ok(pin) || tlmm_ensure() != 0) {
        return;
    }
    uint32_t cfg = tlmm_rd(pin, TLMM_CFG_REG);
    cfg &= ~TLMM_CFG_DRIVE_MASK;
    cfg |= (drive & 0x7u) << TLMM_CFG_DRIVE_SHIFT;
    tlmm_wr(pin, TLMM_CFG_REG, cfg);
}

int gpio_sc8280xp_output_level(unsigned int pin) {
    if (!pin_ok(pin) || tlmm_ensure() != 0) {
        return 0;
    }
    return (tlmm_rd(pin, TLMM_IO_REG) >> 1) & 1u;
}

/* Enable falling-edge raw status latching on an input pin without routing a
 * summary IRQ to the CPU.  The touch record pulse is only ~25 us wide, so
 * polling the GPIO level misses most frames; the latched status bit lets a
 * 200 Hz poll observe every edge.  Matches pinctrl-msm sc8280xp intr_cfg:
 * raw_status_en bit4, polarity bit1, falling edge detection bits2:3 = 2. */
void gpio_sc8280xp_irq_falling(unsigned int pin) {
    if (!pin_ok(pin) || tlmm_ensure() != 0) {
        return;
    }
    uint32_t cfg = tlmm_rd(pin, TLMM_IRQ_CFG_REG);
    cfg &= ~((3u << 2) | (1u << 1) | 1u);
    cfg |= (2u << 2) | (1u << 1) | (1u << 4);
    tlmm_wr(pin, TLMM_IRQ_CFG_REG, cfg);
    tlmm_wr(pin, TLMM_IRQ_STATUS_REG, 0);
}

int gpio_sc8280xp_irq_take(unsigned int pin) {
    if (!pin_ok(pin) || tlmm_ensure() != 0) {
        return 0;
    }
    if (tlmm_rd(pin, TLMM_IRQ_STATUS_REG) & 1u) {
        tlmm_wr(pin, TLMM_IRQ_STATUS_REG, 0);
        return 1;
    }
    return 0;
}

#ifndef OA_GPIO_OPS_ONLY
void gpio_config(unsigned int gpio, unsigned int pin, unsigned int val) {
    gpio_sc8280xp_ops.config(0, gpio, pin, val);
}

void gpio_pull(unsigned int gpio, unsigned int pin, unsigned int val) {
    gpio_sc8280xp_ops.pull(0, gpio, pin, val);
}

void gpio_output(unsigned int gpio, unsigned int pin, unsigned int val) {
    gpio_sc8280xp_ops.output(0, gpio, pin, val);
}

unsigned int gpio_input(unsigned int gpio, unsigned int pin) {
    return gpio_sc8280xp_ops.input(0, gpio, pin);
}
#endif /* OA_GPIO_OPS_ONLY */
