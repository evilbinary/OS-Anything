/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Internal RTC driver ops adapter.  This is a C-level implementation detail,
 * not a public YAML interface.
 */

#ifndef OA_RTC_OPS_H
#define OA_RTC_OPS_H

#include "rtc.h"

typedef struct oa_rtc_ops {
    int (*init)(int instance);
    int (*get_time)(int instance, rtc_time_t *out);
    int (*set_time)(int instance, const rtc_time_t *time);
} oa_rtc_ops_t;

#endif /* OA_RTC_OPS_H */
