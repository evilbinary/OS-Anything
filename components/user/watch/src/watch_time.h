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
void watch_time_parts(int *year, unsigned *month, unsigned *day,
                      unsigned *hour, unsigned *minute, unsigned *second,
                      unsigned *wday);
const char *watch_time_month_name(unsigned month);
const char *watch_time_weekday_name(unsigned wday);
unsigned watch_time_day_of_year(unsigned year, unsigned month, unsigned day);

#endif /* OA_WATCH_TIME_H */
