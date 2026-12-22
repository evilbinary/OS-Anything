/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP / MateBook E Go (gaokun3) Himax HX83121A touchscreen driver.
 *
 * Ported from YiYiYa duck/modules/touch/sc8280xp.c + spi/sc8280xp.c +
 * gpio/sc8280xp.c.  Runs in the EL0 USB/input service process: the TLMM,
 * QUPv3 SE6 (SPI6) and GCC register windows are mapped with mk_map_device()
 * and touch samples are pushed into the shared input event queue.
 */

#ifndef OA_TOUCH_HIMAX_H
#define OA_TOUCH_HIMAX_H

/* Returns 0 when the raw-mode touch pipeline is ready. */
int touch_himax_init(void);
int touch_himax_ready(void);
void touch_himax_poll(void);

#endif /* OA_TOUCH_HIMAX_H */
