/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-29
 *
 * Shared host/user ABI for display-sim.  The host-side presenter maps the
 * framebuffer at this fixed address; the user-mode display.v1 driver writes
 * pixels directly into it.
 */

#ifndef OA_DISPLAY_SIM_ABI_H
#define OA_DISPLAY_SIM_ABI_H

#define DISPLAY_SIM_FB_BASE 0x60000000UL
#define DISPLAY_SIM_MAP_SIZE 0x00100000UL
#define DISPLAY_SIM_MAX_WIDTH 320U
#define DISPLAY_SIM_MAX_HEIGHT 180U
#define DISPLAY_SIM_BPP 32U
#define DISPLAY_SIM_FB_SIZE \
    (DISPLAY_SIM_MAX_WIDTH * DISPLAY_SIM_MAX_HEIGHT * 4U)

#endif /* OA_DISPLAY_SIM_ABI_H */
