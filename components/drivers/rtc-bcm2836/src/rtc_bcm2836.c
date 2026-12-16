/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Raspberry Pi / BCM2836-style software RTC.
 *
 * The Pi firmware exposes rpi-rtc through a mailbox node, not as a directly
 * mapped register block, so YiYiYa's duck/modules/rtc/bcm2836.c derives
 * calendar time from the system tick counter starting at the Unix epoch.
 * This driver keeps the same rtc_time_t semantics and converts monotonic
 * timer ticks to a Gregorian date/time for rtc.v1.
 */

#include "rtc_ops.h"
#include "timer.h"

static int g_rtc_ready;

static int rtc_is_leap(unsigned int year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static void rtc_seconds_to_time(unsigned long long seconds, rtc_time_t *out) {
    static const unsigned char days_per_month[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };

    out->second = (unsigned int)(seconds % 60ULL);
    seconds /= 60ULL;
    out->minute = (unsigned int)(seconds % 60ULL);
    seconds /= 60ULL;
    out->hour = (unsigned int)(seconds % 24ULL);
    seconds /= 24ULL;

    unsigned int year = 1970;
    for (;;) {
        unsigned int days = rtc_is_leap(year) ? 366U : 365U;
        if (seconds < days) {
            break;
        }
        seconds -= days;
        year++;
    }
    out->year = year;

    unsigned int month = 1;
    for (unsigned int i = 0; i < 12; i++) {
        unsigned int days = days_per_month[i];
        if (i == 1 && rtc_is_leap(year)) {
            days = 29;
        }
        if (seconds < days) {
            month = i + 1;
            break;
        }
        seconds -= days;
    }
    out->month = month;
    out->day = (unsigned int)seconds + 1U;
}

static int rtc_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    g_rtc_ready = 1;
    return 0;
}

static int rtc_get_time_instance(int instance, rtc_time_t *out) {
    if (instance != 0 || !g_rtc_ready || !out) {
        return -22;
    }
    unsigned int freq = timer_freq();
    unsigned long long seconds = 0;
    if (freq != 0) {
        seconds = timer_ticks() / (unsigned long long)freq;
    }
    rtc_seconds_to_time(seconds, out);
    return 0;
}

static int rtc_set_time_instance(int instance, const rtc_time_t *time) {
    if (instance != 0 || !g_rtc_ready || !time) {
        return -22;
    }
    /* Tick-derived RTC has no writable hardware epoch; like YiYiYa's
     * bcm2836.c rtc_write_time() this is a no-op. */
    return 0;
}

const oa_rtc_ops_t rtc_bcm2836_ops = {
    .init = rtc_init_instance,
    .get_time = rtc_get_time_instance,
    .set_time = rtc_set_time_instance,
};

int rtc_init(void) {
    return rtc_bcm2836_ops.init(0);
}

int rtc_get_time(rtc_time_t *out) {
    return rtc_bcm2836_ops.get_time(0, out);
}

int rtc_set_time(const rtc_time_t *time) {
    return rtc_bcm2836_ops.set_time(0, time);
}
