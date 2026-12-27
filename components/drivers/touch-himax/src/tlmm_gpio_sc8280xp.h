/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * SC8280XP TLMM GPIO operations used by the touch and SPI6 drivers.
 * Maps TLMM (0x00F100000, 1 MiB) with mk_map_device().
 */

#ifndef OA_TLMM_GPIO_SC8280XP_H
#define OA_TLMM_GPIO_SC8280XP_H

#define TLMM_GPIO_FUNC_INPUT 0x15u
#define TLMM_GPIO_FUNC_OUTPUT 0x35u
#define TLMM_GPIO_FUNC_ALTF0 0u
#define TLMM_GPIO_FUNC_ALTF1 1u

#define TLMM_GPIO_PULL_NONE 0u
#define TLMM_GPIO_PULL_DOWN 1u
#define TLMM_GPIO_PULL_UP 3u

int tlmm_gpio_sc8280xp_init(void);
void tlmm_gpio_sc8280xp_config(unsigned int pin, unsigned int func);
void tlmm_gpio_sc8280xp_pull(unsigned int pin, unsigned int pull);
void tlmm_gpio_sc8280xp_output(unsigned int pin, unsigned int value);
unsigned int tlmm_gpio_sc8280xp_input(unsigned int pin);
void tlmm_gpio_sc8280xp_irq_falling(unsigned int pin);
int tlmm_gpio_sc8280xp_irq_take(unsigned int pin);

#endif /* OA_TLMM_GPIO_SC8280XP_H */
