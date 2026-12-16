/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * rtc.v1 public ABI.
 *
 * rtc_time_t follows the BCM2836/YiYiYa RTC time layout: calendar fields
 * with month 1..12 and full year (for example 1970).
 */

#ifndef OA_RTC_H
#define OA_RTC_H

typedef struct rtc_time {
    unsigned int second;
    unsigned int minute;
    unsigned int hour;
    unsigned int day;
    unsigned int month;
    unsigned int year;
} rtc_time_t;

int rtc_init(void);
int rtc_get_time(rtc_time_t *out);
int rtc_set_time(const rtc_time_t *time);

#endif /* OA_RTC_H */
