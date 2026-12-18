/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Internal GPIO driver ops adapter.  This is a C-level implementation
 * detail, not a public YAML interface.
 */

#ifndef OA_GPIO_OPS_H
#define OA_GPIO_OPS_H

#include "gpio.h"

typedef struct oa_gpio_ops {
    int (*init)(int instance);
    void (*config)(int instance, unsigned int gpio, unsigned int pin,
                   unsigned int val);
    void (*pull)(int instance, unsigned int gpio, unsigned int pin,
                 unsigned int val);
    void (*output)(int instance, unsigned int gpio, unsigned int pin,
                   unsigned int val);
    unsigned int (*input)(int instance, unsigned int gpio, unsigned int pin);
} oa_gpio_ops_t;

#endif /* OA_GPIO_OPS_H */
