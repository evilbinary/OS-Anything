/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Shared clock helpers for libc runtimes.  EL0 images have no RTC, so the
 * realtime clock pairs the monotonic backend tick source with the build
 * timestamp (refreshed whenever this file is compiled).  Adjustments made
 * through clock_settime/settimeofday/adjtimex are kept here so libuser
 * anonymous timerfds and the musl port agree.
 */

#include "libuser.h"

static long long clock_days_from_civil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy =
        (153 * (m + (m > 2 ? (unsigned)-3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (long long)era * 146097 + (long long)doe - 719468;
}

static long long clock_realtime_base_sec(void) {
    static long long cached = -1;
    if (cached >= 0) {
        return cached;
    }
    const char *mon = __DATE__;
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int month = 1;
    for (int i = 0; i < 12; i++) {
        if (mon[0] == months[i * 3] && mon[1] == months[i * 3 + 1] &&
            mon[2] == months[i * 3 + 2]) {
            month = i + 1;
            break;
        }
    }
    int day = (mon[4] == ' ' ? 0 : mon[4] - '0') * 10 + (mon[5] - '0');
    int year = (mon[7] - '0') * 1000 + (mon[8] - '0') * 100 +
               (mon[9] - '0') * 10 + (mon[10] - '0');
    const char *tm = __TIME__;
    int hour = (tm[0] - '0') * 10 + (tm[1] - '0');
    int minute = (tm[3] - '0') * 10 + (tm[4] - '0');
    int second = (tm[6] - '0') * 10 + (tm[7] - '0');
    cached = clock_days_from_civil(year, (unsigned)month, (unsigned)day) *
                 86400LL +
             hour * 3600LL + minute * 60LL + second;
    return cached;
}

static int clock_is_realtime(int clk) {
    if (clk == 0) { /* CLOCK_REALTIME */
        return 1;
    }
#ifdef CLOCK_REALTIME_COARSE
    if (clk == CLOCK_REALTIME_COARSE) {
        return 1;
    }
#endif
    return 0;
}

static long long g_clock_realtime_offset_ms;

__attribute__((weak)) long long oa_clock_offset_get(void) {
    return g_clock_realtime_offset_ms;
}

__attribute__((weak)) void oa_clock_offset_add(long long delta_ms) {
    g_clock_realtime_offset_ms += delta_ms;
}

long long oa_clock_ms_for(int clk) {
    long ms = oa_clock_ms();
    if (ms < 0) {
        return (long long)ms;
    }
    long long total = (long long)ms;
    if (clock_is_realtime(clk)) {
        total += clock_realtime_base_sec() * 1000LL +
                 oa_clock_offset_get();
    }
    return total;
}

void oa_clock_adjust_realtime_ms(long long delta_ms) {
    oa_clock_offset_add(delta_ms);
}
