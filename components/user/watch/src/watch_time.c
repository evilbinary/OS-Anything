/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Tiny freestanding wall clock: starts at build date/time and advances with
 * the board tick.  The WiFi/SNTP driver will replace the base epoch later.
 */

#include "watch_time.h"

static long s_epoch_seconds;
static uint32_t s_ms_accum;

static long days_from_civil(int y, unsigned m, unsigned d) {
    y -= m <= 2U;
    long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153U * (m + (m > 2U ? (unsigned)-3 : 9U)) + 2U) / 5U + d - 1U;
    unsigned doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
    return era * 146097L + (long)doe - 719468L;
}

static void civil_from_days(long z, int *y, unsigned *m, unsigned *d) {
    z += 719468L;
    long era = (z >= 0 ? z : z - 146096L) / 146097L;
    unsigned doe = (unsigned)(z - era * 146097L);
    unsigned yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    int yy = (int)yoe + (int)(era * 400L);
    unsigned doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    unsigned mp = (5U * doy + 2U) / 153U;
    *d = doy - (153U * mp + 2U) / 5U + 1U;
    *m = mp + (mp < 10U ? 3U : (unsigned)-9);
    *y = yy + (*m <= 2U);
}

static int parse_month(const char *s) {
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    for (int i = 0; i < 12; i++) {
        if (s[0] == months[i * 3] && s[1] == months[i * 3 + 1] &&
            s[2] == months[i * 3 + 2]) {
            return i + 1;
        }
    }
    return 1;
}

static int parse_num(const char *s, int *pos, int digits) {
    int value = 0;
    for (int i = 0; i < digits; i++) {
        char c = s[*pos];
        if (c < '0' || c > '9') {
            return -1;
        }
        value = value * 10 + (c - '0');
        (*pos)++;
    }
    return value;
}

static void parse_build_time(void) {
    const char *date = __DATE__;
    const char *clock = __TIME__;
    int month = parse_month(date);
    int pos = 4;
    while (date[pos] == ' ') {
        pos++;
    }
    int day = parse_num(date, &pos, date[pos + 1] >= '0' && date[pos + 1] <= '9' ? 2 : 1);
    if (day < 0) {
        day = 1;
    }
    pos++;
    int year = parse_num(date, &pos, 4);
    if (year < 0) {
        year = 2026;
    }
    int cpos = 0;
    int hour = parse_num(clock, &cpos, 2);
    cpos++;
    int minute = parse_num(clock, &cpos, 2);
    cpos++;
    int second = parse_num(clock, &cpos, 2);
    if (hour < 0 || minute < 0 || second < 0) {
        hour = minute = second = 0;
    }
    long days = days_from_civil(year, (unsigned)month, (unsigned)day);
    s_epoch_seconds = days * 86400L + (long)hour * 3600L +
                      (long)minute * 60L + (long)second;
}

void watch_time_init(void) {
    parse_build_time();
    s_ms_accum = 0;
}

void watch_time_advance(uint32_t elapsed_ms) {
    s_ms_accum += elapsed_ms;
    while (s_ms_accum >= 1000U) {
        s_ms_accum -= 1000U;
        s_epoch_seconds++;
    }
}

static void put_digits(char *out, unsigned long size, unsigned long *pos,
                       unsigned int value, int digits) {
    char tmp[16];
    for (int i = 0; i < digits; i++) {
        tmp[digits - 1 - i] = (char)('0' + (value % 10U));
        value /= 10U;
    }
    for (int i = 0; i < digits; i++) {
        if (*pos + 1UL < size) {
            out[(*pos)++] = tmp[i];
        }
    }
    out[*pos < size ? *pos : size - 1UL] = '\0';
}

void watch_time_parts(int *year, unsigned *month, unsigned *day,
                      unsigned *hour, unsigned *minute, unsigned *second,
                      unsigned *wday) {
    long seconds = s_epoch_seconds;
    long days = seconds / 86400L;
    long rem = seconds % 86400L;
    if (rem < 0) {
        rem += 86400L;
        days--;
    }
    int y = 0;
    unsigned m = 1;
    unsigned d = 1;
    civil_from_days(days, &y, &m, &d);
    if (year) {
        *year = y;
    }
    if (month) {
        *month = m;
    }
    if (day) {
        *day = d;
    }
    if (hour) {
        *hour = (unsigned)(rem / 3600L);
    }
    if (minute) {
        *minute = (unsigned)((rem % 3600L) / 60L);
    }
    if (second) {
        *second = (unsigned)(rem % 60L);
    }
    if (wday) {
        long wd = (days + 4L) % 7L;
        if (wd < 0) {
            wd += 7L;
        }
        *wday = (unsigned)wd;
    }
}

const char *watch_time_month_name(unsigned month) {
    static const char *names[12] = {
        "January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December",
    };
    return month >= 1U && month <= 12U ? names[month - 1U] : "---";
}

const char *watch_time_weekday_name(unsigned wday) {
    static const char *names[7] = {
        "Sunday", "Monday", "Tuesday", "Wednesday",
        "Thursday", "Friday", "Saturday",
    };
    return wday < 7U ? names[wday] : "---";
}

unsigned watch_time_day_of_year(unsigned year, unsigned month, unsigned day) {
    static const unsigned char days_in_month[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31,
    };
    if (month < 1U || month > 12U || day < 1U) {
        return 1U;
    }
    int leap = (year % 4U == 0U && (year % 100U != 0U || year % 400U == 0U));
    unsigned total = day;
    for (unsigned i = 0; i + 1U < month; i++) {
        total += days_in_month[i];
        if (i == 1U && leap) {
            total++;
        }
    }
    return total;
}

void watch_time_format(char *date, unsigned long date_size,
                       char *clock, unsigned long clock_size) {
    long seconds = s_epoch_seconds;
    long days = seconds / 86400L;
    long rem = seconds % 86400L;
    if (rem < 0) {
        rem += 86400L;
        days--;
    }
    int year;
    unsigned month;
    unsigned day;
    civil_from_days(days, &year, &month, &day);
    unsigned hour = (unsigned)(rem / 3600L);
    unsigned minute = (unsigned)((rem % 3600L) / 60L);
    unsigned second = (unsigned)(rem % 60L);

    if (date && date_size > 0) {
        unsigned long pos = 0;
        put_digits(date, date_size, &pos, (unsigned)year, 4);
        date[pos++] = '-';
        date[pos] = '\0';
        put_digits(date, date_size, &pos, month, 2);
        date[pos++] = '-';
        date[pos] = '\0';
        put_digits(date, date_size, &pos, day, 2);
    }
    if (clock && clock_size > 0) {
        unsigned long pos = 0;
        put_digits(clock, clock_size, &pos, hour, 2);
        clock[pos++] = ':';
        clock[pos] = '\0';
        put_digits(clock, clock_size, &pos, minute, 2);
        clock[pos++] = ':';
        clock[pos] = '\0';
        put_digits(clock, clock_size, &pos, second, 2);
    }
}
