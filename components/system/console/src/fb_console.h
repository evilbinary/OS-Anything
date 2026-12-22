/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Minimal EL0 framebuffer text console for SC8280XP bring-up diagnostics.
 * The tablet has no accessible UART RX/log screen; when fb_debug is enabled
 * this maps the GOP linear framebuffer and renders log output directly.
 */

#ifndef OA_CONSOLE_FB_CONSOLE_H
#define OA_CONSOLE_FB_CONSOLE_H

int fb_console_init(int enable);
void fb_console_write(const char *text, unsigned long len);

#endif /* OA_CONSOLE_FB_CONSOLE_H */
