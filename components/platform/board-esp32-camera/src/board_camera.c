/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * AI-Thinker ESP32-CAM board init: only board hardware bring-up.
 */

#include "camera.h"
#include "kernel.h"
#include "serial.h"

int oa_board_init(void) {
    serial_puts("[camera] boot OS-Anything esp32-camera\n");
    if (camera_ov2640_init() != 0) {
        serial_puts("[camera] camera not ready, continuing without camera\n");
    } else {
        serial_puts("[camera] camera ready\n");
    }
    return 0;
}
