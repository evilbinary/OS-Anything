/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * Shared boot banner for board boot components.  String values come from the
 * generated oa_build_info.h (system/platform metadata); the defaults keep
 * standalone component builds working.
 */

#ifndef OA_BOOT_BANNER_H
#define OA_BOOT_BANNER_H

#if !defined(OA_BANNER_PUTS) && !defined(OA_BANNER_PUTU)
#include "serial.h"
#endif
#ifndef OA_BANNER_PUTS
#define OA_BANNER_PUTS serial_puts
#endif
#ifndef OA_BANNER_PUTU
#define OA_BANNER_PUTU serial_putu
#endif

#ifndef OA_SYSTEM_NAME
#define OA_SYSTEM_NAME "OS-Anything"
#endif
#ifndef OA_SYSTEM_VERSION
#define OA_SYSTEM_VERSION "0.1.0"
#endif
#ifndef OA_PROJECT_URL
#define OA_PROJECT_URL "https://github.com/evilbinary/OS-Anything"
#endif
#ifndef OA_PROJECT_AUTHOR
#define OA_PROJECT_AUTHOR "evilbinary <rootntsd@gmail.com>"
#endif
#ifndef OA_BOARD_SUMMARY
#define OA_BOARD_SUMMARY "unknown board"
#endif
#ifndef OA_FIRMWARE_NAME
#define OA_FIRMWARE_NAME "baremetal"
#endif
#ifndef OA_CPU_SUMMARY
#define OA_CPU_SUMMARY "unknown cpu"
#endif
#ifndef OA_PLATFORM_ID
#define OA_PLATFORM_ID "unknown"
#endif

#define OA_BOOT_LOGO \
    "   ____  _____     _    \n" \
    "  / __ \\/ ____|   / \\   \n" \
    " | |  | | (___   / _ \\  \n" \
    " | |__| |\\___ \\ / ___ \\ \n" \
    "  \\____/|_____//_/   \\_\\\n"

static inline void oa_boot_banner(unsigned long ram_size,
                                  unsigned long timer_hz) {
    OA_BANNER_PUTS("\n");
    OA_BANNER_PUTS(OA_BOOT_LOGO);
    OA_BANNER_PUTS("\n");
    OA_BANNER_PUTS("OS-Anything " OA_SYSTEM_VERSION "\n");
    OA_BANNER_PUTS("system   " OA_SYSTEM_NAME "\n");
    OA_BANNER_PUTS("project  " OA_PROJECT_URL "\n");
    OA_BANNER_PUTS("author   " OA_PROJECT_AUTHOR "\n");
    OA_BANNER_PUTS("board    " OA_BOARD_SUMMARY "\n");
    OA_BANNER_PUTS("firmware " OA_FIRMWARE_NAME "\n");
    OA_BANNER_PUTS("cpu      " OA_CPU_SUMMARY "\n");
    if (ram_size != 0) {
        OA_BANNER_PUTS("memory   ");
        if (ram_size >= 1024UL * 1024UL) {
            OA_BANNER_PUTU((unsigned long long)(ram_size / (1024UL * 1024UL)));
            OA_BANNER_PUTS(" MiB usable\n");
        } else {
            OA_BANNER_PUTU((unsigned long long)(ram_size / 1024UL));
            OA_BANNER_PUTS(" KiB usable\n");
        }
    }
    if (timer_hz != 0) {
        OA_BANNER_PUTS("timer    ");
        OA_BANNER_PUTU((unsigned long long)(timer_hz / 1000000UL));
        OA_BANNER_PUTS(" MHz\n");
    }
    OA_BANNER_PUTS("platform " OA_PLATFORM_ID "\n");
    OA_BANNER_PUTS("\n");
}

#endif
