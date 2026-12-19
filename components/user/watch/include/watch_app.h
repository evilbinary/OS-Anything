/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_WATCH_APP_H
#define OA_WATCH_APP_H

#include <stdint.h>

int watch_app_init(void);
void watch_app_tick(uint32_t elapsed_ms);
void watch_app_poll(void);

#endif /* OA_WATCH_APP_H */
