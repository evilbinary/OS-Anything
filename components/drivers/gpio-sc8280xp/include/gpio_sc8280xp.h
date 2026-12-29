/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_GPIO_SC8280XP_H
#define OA_GPIO_SC8280XP_H

/* SC8280XP-specific TLMM helpers not expressible through gpio.v1. */
void gpio_sc8280xp_config_mux(unsigned int pin, unsigned int func,
                              unsigned int pull, unsigned int drive,
                              int output_enable);
void gpio_sc8280xp_set_drive(unsigned int pin, unsigned int drive);
int gpio_sc8280xp_output_level(unsigned int pin);
void gpio_sc8280xp_irq_falling(unsigned int pin);
int gpio_sc8280xp_irq_take(unsigned int pin);

#endif /* OA_GPIO_SC8280XP_H */
