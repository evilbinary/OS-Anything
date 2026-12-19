/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_WATCH_TIME_H
#define OA_WATCH_TIME_H

#include <stdint.h>

void watch_time_init(void);
void watch_time_advance(uint32_t elapsed_ms);
void watch_time_format(char *date, unsigned long date_size,
                       char *clock, unsigned long clock_size);

#endif /* OA_WATCH_TIME_H */
