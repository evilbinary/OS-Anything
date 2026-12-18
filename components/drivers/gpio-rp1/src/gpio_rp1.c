/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Raspberry Pi 5 / RP1 GPIO driver (EL0 user implementation).
 *
 * Reference: YiYiYa duck/modules/gpio/rp1.c and Linux pinctrl-rp1.c.
 *
 * RP1 has no BCM283x FSEL/SET/CLR/LEV block; instead it exposes:
 *   IO_BANK  +0xD0000  two words per pin (STATUS + CTRL: funcsel/outover/oeover)
 *   SYS_RIO  +0xE0000  out/oe/in bitmaps per bank, 0x4000 stride
 *   PADS_BANK +0xF0000 one word per pin (pull/drive/in_enable/out_disable)
 * Banks: 0 = GPIO0-27, 1 = GPIO28-33, 2 = GPIO34-53.
 * The RP1 register window (0x1f00000000..0x1f00110000) is mapped at
 * 0x48600000 by the app MMIO resource in the profile.
 */

#include "gpio_ops.h"

#if defined(OA_USER_MODE)
#define GPIO_RP1_BASE 0x48600000UL
#else
#define GPIO_RP1_BASE 0x1F00000000UL
#endif

typedef unsigned int u32;

#define RP1_IO_BANK_OFF 0xD0000U
#define RP1_SYS_RIO_OFF 0xE0000U
#define RP1_PADS_BANK_OFF 0xF0000U
#define RP1_BANK_STRIDE 0x4000U
#define RP1_NUM_GPIOS 54U

#define RP1_RW_OFFSET 0x0000U
#define RP1_SET_OFFSET 0x2000U
#define RP1_CLR_OFFSET 0x3000U

#define RP1_GPIO_CTRL 0x04U
#define RP1_GPIO_PIN_STRIDE 0x08U
#define RP1_CTRL_FUNCSEL_MASK 0x1FU
#define RP1_CTRL_OUTOVER_MASK 0x3000U
#define RP1_CTRL_OEOVER_MASK 0xC000U
#define RP1_CTRL_OUTOVER_LSB 12U
#define RP1_CTRL_OEOVER_LSB 14U
#define RP1_OUTOVER_PERI 0U
#define RP1_OEOVER_PERI 0U
#define RP1_OEOVER_DISABLE 2U

#define RP1_RIO_OUT 0x00U
#define RP1_RIO_OE 0x04U
#define RP1_RIO_IN 0x08U

#define RP1_PADS_PIN0 0x04U
#define RP1_PAD_PIN_STRIDE 0x04U
#define RP1_PAD_PULL_LSB 2U
#define RP1_PAD_PULL_MASK 0x0CU
#define RP1_PAD_IN_ENABLE 0x40U
#define RP1_PAD_OUT_DISABLE 0x80U

#define GPIO_DIR_FLAG 0x10U
#define GPIO_DIR_OUT 0x20U
#define GPIO_FSEL_RIO 5U

static inline u32 rp1_rd(u32 off) {
    return *(volatile u32 *)(unsigned long)(GPIO_RP1_BASE + off);
}

static inline void rp1_wr(u32 off, u32 value) {
    *(volatile u32 *)(unsigned long)(GPIO_RP1_BASE + off) = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline u32 gpio_bank(u32 pin) {
    if (pin < 28U) {
        return 0U;
    }
    if (pin < 34U) {
        return 1U;
    }
    return 2U;
}

static inline u32 gpio_bank_pin(u32 pin) {
    if (pin < 28U) {
        return pin;
    }
    if (pin < 34U) {
        return pin - 28U;
    }
    return pin - 34U;
}

static inline u32 gpio_ctrl_off(u32 pin) {
    return RP1_IO_BANK_OFF + gpio_bank(pin) * RP1_BANK_STRIDE +
           gpio_bank_pin(pin) * RP1_GPIO_PIN_STRIDE + RP1_GPIO_CTRL;
}

static inline u32 gpio_rio_off(u32 pin, u32 reg, u32 alias) {
    return RP1_SYS_RIO_OFF + gpio_bank(pin) * RP1_BANK_STRIDE + reg + alias;
}

static inline u32 gpio_pad_off(u32 pin) {
    return RP1_PADS_BANK_OFF + gpio_bank(pin) * RP1_BANK_STRIDE +
           RP1_PADS_PIN0 + gpio_bank_pin(pin) * RP1_PAD_PIN_STRIDE;
}

static void gpio_hw_config(u32 gpio, u32 pin, u32 val) {
    (void)gpio;
    if (pin >= RP1_NUM_GPIOS) {
        return;
    }
    u32 fsel = val & RP1_CTRL_FUNCSEL_MASK;

    /* Direction must be programmed before alternate function selection;
     * otherwise the pad briefly follows the stale SYS_RIO OE bit. */
    if ((val & GPIO_DIR_FLAG) != 0) {
        u32 alias = (val & GPIO_DIR_OUT) != 0 ? RP1_SET_OFFSET
                                              : RP1_CLR_OFFSET;
        rp1_wr(gpio_rio_off(pin, RP1_RIO_OE, alias),
               1U << gpio_bank_pin(pin));
        fsel = GPIO_FSEL_RIO;
    }

    /* Pad bidirectional enable: clear OUT_DISABLE, set IN_ENABLE. */
    u32 pad = rp1_rd(gpio_pad_off(pin));
    pad &= ~RP1_PAD_OUT_DISABLE;
    pad |= RP1_PAD_IN_ENABLE;
    rp1_wr(gpio_pad_off(pin), pad);

    u32 ctrl = rp1_rd(gpio_ctrl_off(pin));
    ctrl &= ~(RP1_CTRL_FUNCSEL_MASK | RP1_CTRL_OUTOVER_MASK |
              RP1_CTRL_OEOVER_MASK);
    if (fsel == GPIO_FUNC_NONE) {
        ctrl |= RP1_OEOVER_DISABLE << RP1_CTRL_OEOVER_LSB;
        ctrl |= RP1_CTRL_FUNCSEL_MASK; /* FSEL_NONE_HW == 0x1f */
    } else {
        ctrl |= RP1_OUTOVER_PERI << RP1_CTRL_OUTOVER_LSB;
        ctrl |= RP1_OEOVER_PERI << RP1_CTRL_OEOVER_LSB;
        ctrl |= fsel;
    }
    rp1_wr(gpio_ctrl_off(pin), ctrl);
}

static void gpio_hw_pull(u32 gpio, u32 pin, u32 val) {
    (void)gpio;
    if (pin >= RP1_NUM_GPIOS) {
        return;
    }
    u32 pad = rp1_rd(gpio_pad_off(pin));
    pad &= ~RP1_PAD_PULL_MASK;
    pad |= (val << RP1_PAD_PULL_LSB) & RP1_PAD_PULL_MASK;
    rp1_wr(gpio_pad_off(pin), pad);
}

static void gpio_hw_output(u32 gpio, u32 pin, u32 val) {
    (void)gpio;
    if (pin >= RP1_NUM_GPIOS) {
        return;
    }
    u32 alias = val != 0 ? RP1_SET_OFFSET : RP1_CLR_OFFSET;
    rp1_wr(gpio_rio_off(pin, RP1_RIO_OUT, alias), 1U << gpio_bank_pin(pin));
}

static u32 gpio_hw_input(u32 gpio, u32 pin) {
    (void)gpio;
    if (pin >= RP1_NUM_GPIOS) {
        return 0U;
    }
    return (rp1_rd(gpio_rio_off(pin, RP1_RIO_IN, RP1_RW_OFFSET)) &
            (1U << gpio_bank_pin(pin))) != 0
               ? 1U
               : 0U;
}

static int gpio_rp1_init_instance(int instance) {
    return instance == 0 ? 0 : -22;
}

static void gpio_rp1_config_instance(int instance, unsigned int gpio,
                                     unsigned int pin, unsigned int val) {
    if (instance != 0) {
        return;
    }
    gpio_hw_config(gpio, pin, val);
}

static void gpio_rp1_pull_instance(int instance, unsigned int gpio,
                                   unsigned int pin, unsigned int val) {
    if (instance != 0) {
        return;
    }
    gpio_hw_pull(gpio, pin, val);
}

static void gpio_rp1_output_instance(int instance, unsigned int gpio,
                                     unsigned int pin, unsigned int val) {
    if (instance != 0) {
        return;
    }
    gpio_hw_output(gpio, pin, val);
}

static unsigned int gpio_rp1_input_instance(int instance, unsigned int gpio,
                                            unsigned int pin) {
    if (instance != 0) {
        return 0U;
    }
    return gpio_hw_input(gpio, pin);
}

const oa_gpio_ops_t gpio_rp1_ops = {
    .init = gpio_rp1_init_instance,
    .config = gpio_rp1_config_instance,
    .pull = gpio_rp1_pull_instance,
    .output = gpio_rp1_output_instance,
    .input = gpio_rp1_input_instance,
};

#ifndef OA_GPIO_OPS_ONLY
void gpio_config(unsigned int gpio, unsigned int pin, unsigned int val) {
    gpio_rp1_ops.config(0, gpio, pin, val);
}

void gpio_pull(unsigned int gpio, unsigned int pin, unsigned int val) {
    gpio_rp1_ops.pull(0, gpio, pin, val);
}

void gpio_output(unsigned int gpio, unsigned int pin, unsigned int val) {
    gpio_rp1_ops.output(0, gpio, pin, val);
}

unsigned int gpio_input(unsigned int gpio, unsigned int pin) {
    return gpio_rp1_ops.input(0, gpio, pin);
}
#endif /* OA_GPIO_OPS_ONLY */
