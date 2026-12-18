/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Early bring-up backend for ESP32 / ESP32-C3.  The timer tick core and
 * generic kernel loop are wired; actual TIMG/Interrupt-Matrix routing is
 * intentionally left for the full interrupt-controller stage.
 */

#include "timer.h"
#include "irq.h"

int timer_init_with_irq(unsigned int irq) {
    (void)irq;
    return timer_backend_init();
}

int timer_backend_init(void) {
    if (timer_freq() == 0) {
        return -22;
    }
    return 0;
}
