/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * gpio-matrix.v1 public API: route SoC peripheral signals to/from pins.
 * Only provided by SoCs with a GPIO signal matrix (e.g. classic ESP32).
 */

#ifndef OA_GPIO_MATRIX_H
#define OA_GPIO_MATRIX_H

int gpio_matrix_in(unsigned int pin, unsigned int signal, unsigned int invert);
int gpio_matrix_out(unsigned int pin, unsigned int signal, unsigned int invert);

#endif /* OA_GPIO_MATRIX_H */
