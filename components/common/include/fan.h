/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * fan.v1 public handle ABI.
 *
 * Level 0 disables the PWM channel and 10 is full duty; intermediate levels
 * are scaled linearly by the hardware driver.  fan_get_temp returns the CPU
 * temperature reported by the BCM2712 firmware mailbox in milli-degrees C.
 */

#ifndef OA_FAN_H
#define OA_FAN_H

#define FAN_LEVEL_MAX 10U
#define FAN_LEVEL_DEFAULT 5U

int fan_open(const char *name);
int fan_close(int dev);
int fan_set_level(int dev, unsigned int level);
int fan_get_level(int dev, unsigned int *level);
int fan_get_temp(int dev, int *milli_celsius);

#endif /* OA_FAN_H */
