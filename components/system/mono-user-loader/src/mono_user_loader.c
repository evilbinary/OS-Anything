/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Monolithic EL0 user image launcher.  Invoked through kernel-pro's weak
 * oa_app_start() hook before the scheduler starts.
 */

#include "loader.h"
#include "aspace.h"
#include "process_mt.h"
#include "serial.h"

extern const unsigned char oa_init_elf[];
extern const unsigned long oa_init_elf_size;

#define MONO_USER_STACK_TOP (OA_USER_STACK_BASE + OA_USER_REGION_SIZE)

int oa_app_start(void) {
    oa_aspace_t space = aspace_create();
    if (!space) {
        serial_puts("[mono-user] aspace failed\n");
        return -1;
    }
    if (aspace_switch(space) != 0) {
        serial_puts("[mono-user] aspace switch failed\n");
        return -1;
    }
    oa_loaded_image_t image;
    if (loader_load(oa_init_elf, oa_init_elf_size, &image) != 0) {
        serial_puts("[mono-user] load failed\n");
        return -1;
    }
    if (aspace_protect_code(space) != 0) {
        serial_puts("[mono-user] protect failed\n");
        return -1;
    }
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
    process_mt_pid_t pid = process_mt_create_user(
        (process_mt_entry_t)image.entry, 0,
        (void *)MONO_USER_STACK_TOP, space);
    if (pid <= 0) {
        serial_puts("[mono-user] create failed\n");
        return -1;
    }
    (void)process_mt_set_name(pid, "init");
    serial_puts("[mono-user] load ok entry=");
    serial_putu((unsigned long long)image.entry);
    serial_puts(" segments=");
    serial_putu((unsigned long long)image.segments);
    serial_putc('\n');
    return 0;
}
