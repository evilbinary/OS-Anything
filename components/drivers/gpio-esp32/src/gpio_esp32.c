/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Classic ESP32 GPIO driver implementing gpio.v1.
 */

#include "gpio.h"
#include "gpio_matrix.h"

#define GPIO_BASE 0x3ff44000UL
#define GPIO_OUT_W1TS_REG (GPIO_BASE + 0x08UL)
#define GPIO_OUT_W1TC_REG (GPIO_BASE + 0x0cUL)
#define GPIO_OUT1_W1TS_REG (GPIO_BASE + 0x14UL)
#define GPIO_OUT1_W1TC_REG (GPIO_BASE + 0x18UL)
#define GPIO_ENABLE_W1TS_REG (GPIO_BASE + 0x24UL)
#define GPIO_ENABLE_W1TC_REG (GPIO_BASE + 0x28UL)
#define GPIO_ENABLE1_W1TS_REG (GPIO_BASE + 0x30UL)
#define GPIO_ENABLE1_W1TC_REG (GPIO_BASE + 0x34UL)
#define GPIO_IN_REG (GPIO_BASE + 0x3cUL)
#define GPIO_IN1_REG (GPIO_BASE + 0x40UL)

#define IO_MUX_BASE 0x3ff49000UL
#define IO_MUX_FUN_PD (1UL << 7)
#define IO_MUX_FUN_PU (1UL << 8)
#define IO_MUX_FUN_IE (1UL << 9)
#define IO_MUX_MCU_SEL_SHIFT 12
#define IO_MUX_MCU_SEL_MASK (7UL << IO_MUX_MCU_SEL_SHIFT)

static inline volatile unsigned long *reg32(unsigned long addr) {
    return (volatile unsigned long *)addr;
}

static unsigned long io_mux_addr(unsigned int pin) {
    switch (pin) {
    case 0: return IO_MUX_BASE + 0x44UL;
    case 1: return IO_MUX_BASE + 0x88UL;
    case 2: return IO_MUX_BASE + 0x40UL;
    case 3: return IO_MUX_BASE + 0x84UL;
    case 4: return IO_MUX_BASE + 0x48UL;
    case 5: return IO_MUX_BASE + 0x6cUL;
    case 6: return IO_MUX_BASE + 0x54UL;
    case 7: return IO_MUX_BASE + 0x58UL;
    case 8: return IO_MUX_BASE + 0x5cUL;
    case 9: return IO_MUX_BASE + 0x60UL;
    case 10: return IO_MUX_BASE + 0x64UL;
    case 11: return IO_MUX_BASE + 0x68UL;
    case 12: return IO_MUX_BASE + 0x34UL;
    case 13: return IO_MUX_BASE + 0x38UL;
    case 14: return IO_MUX_BASE + 0x3cUL;
    case 15: return IO_MUX_BASE + 0x18UL;
    case 16: return IO_MUX_BASE + 0x4cUL;
    case 17: return IO_MUX_BASE + 0x50UL;
    case 18: return IO_MUX_BASE + 0x70UL;
    case 19: return IO_MUX_BASE + 0x74UL;
    case 20: return IO_MUX_BASE + 0x78UL;
    case 21: return IO_MUX_BASE + 0x7cUL;
    case 22: return IO_MUX_BASE + 0x80UL;
    case 23: return IO_MUX_BASE + 0x8cUL;
    case 24: return IO_MUX_BASE + 0x90UL;
    case 25: return IO_MUX_BASE + 0x24UL;
    case 26: return IO_MUX_BASE + 0x28UL;
    case 27: return IO_MUX_BASE + 0x2cUL;
    case 32: return IO_MUX_BASE + 0x1cUL;
    case 33: return IO_MUX_BASE + 0x20UL;
    case 34: return IO_MUX_BASE + 0x14UL;
    case 35: return IO_MUX_BASE + 0x18UL;
    case 36: return IO_MUX_BASE + 0x04UL;
    case 37: return IO_MUX_BASE + 0x08UL;
    case 38: return IO_MUX_BASE + 0x0cUL;
    case 39: return IO_MUX_BASE + 0x10UL;
    default: return 0;
    }
}

static int pin_valid(unsigned int pin) {
    return pin <= 39U;
}

static void output_enable(unsigned int pin, int enable) {
    if (pin < 32U) {
        *reg32(enable ? GPIO_ENABLE_W1TS_REG : GPIO_ENABLE_W1TC_REG) =
            1UL << pin;
    } else {
        *reg32(enable ? GPIO_ENABLE1_W1TS_REG : GPIO_ENABLE1_W1TC_REG) =
            1UL << (pin - 32U);
    }
}

void gpio_config(unsigned int gpio, unsigned int pin, unsigned int val) {
    (void)gpio;
    unsigned long addr = io_mux_addr(pin);
    if (!pin_valid(pin) || !addr) {
        return;
    }
    volatile unsigned long *mux = reg32(addr);
    unsigned long v = *mux;
    /* Pins 34-39 are input-only and have fixed GPIO function. */
    if (pin < 34U) {
        unsigned long sel = 2UL;
        if (val <= GPIO_FUNC_ALTF7) {
            sel = (unsigned long)val;
        } else if (val == GPIO_FUNC_INPUT || val == GPIO_FUNC_OUTPUT) {
            sel = 2UL;
        } else {
            sel = 0UL;
        }
        v = (v & ~IO_MUX_MCU_SEL_MASK) | (sel << IO_MUX_MCU_SEL_SHIFT);
    }
    if (val == GPIO_FUNC_INPUT) {
        v |= IO_MUX_FUN_IE;
        if (pin < 34U) {
            output_enable(pin, 0);
        }
    } else if (val == GPIO_FUNC_OUTPUT) {
        v &= ~IO_MUX_FUN_IE;
        if (pin < 34U) {
            output_enable(pin, 1);
        }
    } else if (val == GPIO_FUNC_NONE) {
        v &= ~IO_MUX_FUN_IE;
        if (pin < 34U) {
            output_enable(pin, 0);
        }
    } else if (val <= GPIO_FUNC_ALTF7) {
        v |= IO_MUX_FUN_IE;
    }
    *mux = v;
}

void gpio_pull(unsigned int gpio, unsigned int pin, unsigned int val) {
    (void)gpio;
    unsigned long addr = io_mux_addr(pin);
    if (!pin_valid(pin) || !addr) {
        return;
    }
    volatile unsigned long *mux = reg32(addr);
    unsigned long v = *mux & ~(IO_MUX_FUN_PU | IO_MUX_FUN_PD);
    if (val == GPIO_PULL_UP) {
        v |= IO_MUX_FUN_PU;
    } else if (val == GPIO_PULL_DOWN) {
        v |= IO_MUX_FUN_PD;
    }
    *mux = v;
}

void gpio_output(unsigned int gpio, unsigned int pin, unsigned int val) {
    (void)gpio;
    if (!pin_valid(pin) || pin >= 34U) {
        return;
    }
    if (pin < 32U) {
        *reg32(val ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG) = 1UL << pin;
    } else {
        *reg32(val ? GPIO_OUT1_W1TS_REG : GPIO_OUT1_W1TC_REG) =
            1UL << (pin - 32U);
    }
}

unsigned int gpio_input(unsigned int gpio, unsigned int pin) {
    (void)gpio;
    if (!pin_valid(pin)) {
        return 0;
    }
    if (pin < 32U) {
        return (unsigned int)((*reg32(GPIO_IN_REG) >> pin) & 1UL);
    }
    return (unsigned int)((*reg32(GPIO_IN1_REG) >> (pin - 32U)) & 1UL);
}

int gpio_matrix_in(unsigned int pin, unsigned int signal,
                   unsigned int invert) {
    if (!pin_valid(pin) || signal >= 256U) {
        return -22;
    }
    volatile unsigned long *cfg = (volatile unsigned long *)(GPIO_BASE +
        0x130UL + (unsigned long)signal * 4UL);
    *cfg = ((unsigned long)pin & 0x3fUL) |
           ((invert ? 1UL : 0UL) << 6);
    return 0;
}

int gpio_matrix_out(unsigned int pin, unsigned int signal,
                    unsigned int invert) {
    if (!pin_valid(pin) || signal >= 256U) {
        return -22;
    }
    volatile unsigned long *cfg = (volatile unsigned long *)(GPIO_BASE +
        0x530UL + (unsigned long)pin * 4UL);
    *cfg = ((unsigned long)signal & 0x1ffUL) |
           ((invert ? 1UL : 0UL) << 9);
    return 0;
}
