/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * gpio.v1 public handle-free API.
 *
 * Ported from YiYiYa duck/modules/gpio/gpio.h semantics: pin is the global
 * GPIO number (RP1: 0-53); single-controller platforms ignore the gpio
 * argument.  val for gpio_config is GPIO_FUNC_INPUT/OUTPUT, GPIO_FUNC_ALTF0..7
 * or GPIO_FUNC_NONE; gpio_pull uses GPIO_PULL_NONE/DOWN/UP.
 */

#ifndef OA_GPIO_H
#define OA_GPIO_H

#define GPIO_FUNC_INPUT 0x15U
#define GPIO_FUNC_OUTPUT 0x35U
#define GPIO_FUNC_ALTF0 0U
#define GPIO_FUNC_ALTF1 1U
#define GPIO_FUNC_ALTF2 2U
#define GPIO_FUNC_ALTF3 3U
#define GPIO_FUNC_ALTF4 4U
#define GPIO_FUNC_ALTF5 5U
#define GPIO_FUNC_ALTF6 6U
#define GPIO_FUNC_ALTF7 7U
#define GPIO_FUNC_NONE 9U

#define GPIO_PULL_NONE 0U
#define GPIO_PULL_DOWN 1U
#define GPIO_PULL_UP 2U

void gpio_config(unsigned int gpio, unsigned int pin, unsigned int val);
void gpio_pull(unsigned int gpio, unsigned int pin, unsigned int val);
void gpio_output(unsigned int gpio, unsigned int pin, unsigned int val);
unsigned int gpio_input(unsigned int gpio, unsigned int pin);

#endif /* OA_GPIO_H */
