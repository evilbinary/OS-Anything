/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * SC8280XP / MateBook E Go (gaokun3) Himax HX83121A touchscreen driver
 * interface (touch.v1).
 */

#ifndef OA_TOUCH_HIMAX_H
#define OA_TOUCH_HIMAX_H

#include "input.h"

/* Returns 0 when the raw-mode touch pipeline is ready. */
int touch_init(void);
int touch_ready(void);
int touch_poll(void);
typedef void (*touch_yield_fn)(void);
void touch_himax_set_yield(touch_yield_fn fn);
void touch_himax_yield(void);
void touch_himax_set_event_sink(oa_input_emit_fn sink, void *ctx);
void touch_get_stats(unsigned long *polls, unsigned long *frames,
                     unsigned long *events, unsigned int *int_level);
void touch_get_debug_stats(unsigned long *edges, unsigned long *reads,
                           unsigned long *fails, unsigned long *fallbacks);

#endif /* OA_TOUCH_HIMAX_H */
