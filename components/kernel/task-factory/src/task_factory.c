/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 *
 * Privileged task-factory.v1 implementation.  This component owns embedded
 * image spawn and task teardown; syscall-mk only adapts the syscall table to
 * it.
 */

#include "task_factory.h"

#include "aspace.h"
#include "cap.h"
#include "cpu.h"
#include "intc.h"
#include "ipc.h"
#include "irq.h"
#include "loader.h"
#include "mk_syscall.h"
#include "notify.h"
#include "oa_kernel_apps.generated.h"
#include "process.h"
#include "serial.h"
#include "string.h"

#define OA_USER_STACK_TOP 0x48400000UL
#define OA_MK_IPI 1

typedef oa_kernel_app_t mk_image_t;

extern void oa_kernel_wake(int pid);
extern void shm_release(int pid) __attribute__((weak));

static int g_init_pid;
static int g_service_pid;
static int g_console_pid;
static int g_clock_pid;
static unsigned long g_console_pa;
static unsigned long g_console_va;
static unsigned long g_console_size;
static unsigned int g_console_irq;

void task_factory_set_init(int pid) {
    g_init_pid = pid;
}

void task_factory_set_console(unsigned long pa, unsigned long va,
                              unsigned long size, unsigned int irq) {
    g_console_pa = pa;
    g_console_va = va;
    g_console_size = size;
    g_console_irq = irq;
}

static const mk_image_t *find_app_entry(const char *name) {
    for (unsigned long i = 0; i < OA_KERNEL_APP_COUNT; i++) {
        if (strcmp(g_oa_kernel_apps[i].name, name) == 0) {
            return &g_oa_kernel_apps[i];
        }
    }
    return 0;
}

static const mk_image_t *find_image(const char *name) {
    const mk_image_t *image = find_app_entry(name);
    if (!image || !image->elf || !image->size || *image->size == 0) {
        return 0;
    }
    return image;
}

static void grant_app_grants(int pid, const mk_image_t *app) {
    if (pid <= 0 || !app || !app->grants) {
        return;
    }
    for (unsigned int i = 0; i < app->grant_count; i++) {
        int ep = app->grants[i];
        if (ep > 0) {
            (void)ipc_grant(pid, (unsigned int)ep);
        }
    }
}

static int start_image(const unsigned char *elf, unsigned long size,
                       const char *name, unsigned long device_pa,
                       unsigned long device_va, unsigned long device_size) {
    oa_aspace_t previous = aspace_current();
    oa_aspace_t space = aspace_create();
    if (!space) {
        serial_puts("[oa] microkernel: aspace_create failed\n");
        cpu_halt();
    }
    if (aspace_switch(space) != 0) {
        serial_puts("[oa] microkernel: aspace_switch failed\n");
        cpu_halt();
    }
    if (device_pa &&
        aspace_map_device(space, device_va, device_pa, device_size) != 0) {
        serial_puts("[oa] microkernel: device map failed\n");
        cpu_halt();
    }
    oa_loaded_image_t image;
    if (loader_load(elf, size, &image) != 0) {
        serial_puts("[oa] microkernel: loader failed for ");
        serial_puts(name);
        serial_putc('\n');
        cpu_halt();
    }
    aspace_protect_code(space);
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
    if (previous) {
        aspace_switch(previous);
    }
    int pid = process_create_user((void (*)(void *))image.entry,
                                  0,
                                  (void *)OA_USER_STACK_TOP,
                                  space);
    if (pid <= 0) {
        serial_puts("[oa] microkernel: process_create failed\n");
        cpu_halt();
    }
    process_set_name(pid, name);
    serial_puts("[oa] microkernel: task ");
    serial_puts(name);
    serial_puts(" pid=");
    serial_putu((unsigned long long)pid);
    serial_putc('\n');
    return pid;
}

static int start_entry_image(const mk_image_t *image) {
    if (!image) {
        serial_puts("[oa] microkernel: missing image\n");
        cpu_halt();
    }
    return start_image(image->elf, *image->size, image->name,
                       image->mmio_pa, image->mmio_va, image->mmio_size);
}

int task_spawn_elf(const unsigned char *elf, unsigned long size,
                   const char *name) {
    if (!elf || size == 0 || !name || !name[0]) {
        return -22;
    }
    const mk_image_t *entry = find_app_entry(name);
    int pid = start_image(elf, size, name,
                          entry ? entry->mmio_pa : 0,
                          entry ? entry->mmio_va : 0,
                          entry ? entry->mmio_size : 0);
    if (pid > 0) {
        process_set_parent(pid, 0);
        ipc_grant(pid, MK_EP_CONSOLE);
        ipc_grant(pid, MK_EP_VFS);
        ipc_grant(pid, MK_EP_SERVICE);
        grant_app_grants(pid, entry);
        oa_kernel_wake(pid);
    }
    return pid;
}

static int console_endpoint_ready(void) {
    return g_console_pid > 0;
}

int task_spawn_image(const char *name) {
    const mk_image_t *image = find_image(name);
    if (!image) {
        return -22;
    }
    int is_console = strcmp(name, "console") == 0;
    int pid;
    if (is_console && g_console_pa) {
        pid = start_image(image->elf, *image->size, image->name,
                          g_console_pa, g_console_va, g_console_size);
    } else {
        pid = start_entry_image(image);
    }
    if (pid > 0) {
        process_set_parent(pid, 0);
        if (strcmp(name, "init") == 0) {
            g_init_pid = pid;
        } else if (strcmp(name, "service") == 0) {
            g_service_pid = pid;
            (void)ipc_create(MK_EP_SERVICE, pid);
            ipc_grant(pid, MK_EP_SERVICE);
            if (console_endpoint_ready()) {
                ipc_grant(pid, MK_EP_CONSOLE);
            }
            if (g_init_pid > 0 && g_init_pid != pid) {
                ipc_grant(g_init_pid, MK_EP_SERVICE);
            }
        } else if (strcmp(name, "console") == 0) {
            g_console_pid = pid;
            (void)ipc_create(MK_EP_CONSOLE, pid);
            ipc_grant(pid, MK_EP_CONSOLE);
            if (g_service_pid > 0) {
                ipc_grant(pid, MK_EP_SERVICE);
                ipc_grant(g_service_pid, MK_EP_CONSOLE);
            }
            if (g_clock_pid > 0) {
                ipc_grant(g_clock_pid, MK_EP_CONSOLE);
            }
            if (g_init_pid > 0 && g_init_pid != pid) {
                ipc_grant(g_init_pid, MK_EP_CONSOLE);
            }
            if (g_console_irq &&
                irq_cap_grant(pid, g_console_irq) != 0) {
                serial_puts("[oa] microkernel: uart irq cap failed\n");
            }
        } else if (strcmp(name, "clock") == 0) {
            g_clock_pid = pid;
            (void)ipc_create(MK_EP_CLOCK, pid);
            ipc_grant(pid, MK_EP_CLOCK);
            if (console_endpoint_ready()) {
                ipc_grant(pid, MK_EP_CONSOLE);
            }
            if (g_service_pid > 0) {
                ipc_grant(pid, MK_EP_SERVICE);
            }
            if (g_init_pid > 0 && g_init_pid != pid) {
                ipc_grant(g_init_pid, MK_EP_CLOCK);
            }
        } else if (image->device_service) {
            int ep = image->endpoint;
            if (ep <= 0 && strcmp(name, "block") == 0) {
                ep = MK_EP_BLOCK;
            }
            if (ep > 0) {
                (void)ipc_create((unsigned int)ep, pid);
                ipc_grant(pid, (unsigned int)ep);
            }
            if (console_endpoint_ready()) {
                ipc_grant(pid, MK_EP_CONSOLE);
            }
            if (g_service_pid > 0) {
                ipc_grant(pid, MK_EP_SERVICE);
            }
        } else if (strcmp(name, "vfs") == 0) {
            (void)ipc_create(MK_EP_VFS, pid);
            ipc_grant(pid, MK_EP_VFS);
            if (console_endpoint_ready()) {
                ipc_grant(pid, MK_EP_CONSOLE);
            }
            if (g_clock_pid > 0) {
                ipc_grant(pid, MK_EP_CLOCK);
            }
            if (g_service_pid > 0) {
                ipc_grant(pid, MK_EP_SERVICE);
            }
        } else if (strcmp(name, "shell") == 0) {
            (void)ipc_create(MK_EP_SHELL, pid);
            ipc_grant(pid, MK_EP_SHELL);
            if (console_endpoint_ready()) {
                ipc_grant(pid, MK_EP_CONSOLE);
            }
            ipc_grant(pid, MK_EP_VFS);
            if (g_service_pid > 0) {
                ipc_grant(pid, MK_EP_SERVICE);
            }
            if (g_init_pid > 0 && g_init_pid != pid) {
                ipc_grant(g_init_pid, MK_EP_SHELL);
            }
        } else if (strcmp(name, "captest") == 0) {
            (void)ipc_create(MK_EP_TEST, pid);
            ipc_grant(pid, MK_EP_TEST);
            if (console_endpoint_ready()) {
                ipc_grant(pid, MK_EP_CONSOLE);
            }
        } else {
            if (console_endpoint_ready()) {
                ipc_grant(pid, MK_EP_CONSOLE);
            }
            ipc_grant(pid, MK_EP_VFS);
            if (g_service_pid > 0) {
                ipc_grant(pid, MK_EP_SERVICE);
            }
        }
        grant_app_grants(pid, image);
        oa_kernel_wake(pid);
    }
    return pid;
}

static void release_shm(int pid) {
    if (shm_release) {
        shm_release(pid);
    }
}

int task_kill(int pid) {
    if (pid <= 0 || pid == process_current()) {
        return -22;
    }
    oa_process_info_t info;
    if (process_info(pid, &info) != 0) {
        return -22;
    }
    int running_cpu = process_running_cpu(pid);
    if (info.state == 1 && running_cpu >= 0) {
        if (running_cpu == (int)cpu_id()) {
            return -16;
        }
        ipc_release(pid);
        irq_release(pid);
        notify_release(pid);
        release_shm(pid);
        if (process_mark_kill(pid) != 0) {
            return -22;
        }
        intc_send_ipi((unsigned int)running_cpu, OA_MK_IPI);
        return 0;
    }
    oa_aspace_t space = process_aspace(pid);
    ipc_release(pid);
    irq_release(pid);
    notify_release(pid);
    release_shm(pid);
    process_exit(pid, -9);
    if (space) {
        aspace_destroy(space);
    }
    process_reap_orphans();
    return 0;
}
