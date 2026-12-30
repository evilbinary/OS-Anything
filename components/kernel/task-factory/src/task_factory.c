/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 *
 * Privileged task-factory.v1 implementation.  This component owns embedded
 * image spawn and task teardown; syscall-mk only adapts the syscall table to
 * it.  Per-app endpoint, capability grants and boot MMIO come from the
 * generated app descriptor, not from app names in this component.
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
#include "stdio.h"
#include "string.h"

#define OA_USER_STACK_TOP 0x48400000UL
#define OA_MK_IPI 1
#define TASK_MAX_PENDING_GRANTS 64

typedef oa_kernel_app_t mk_image_t;

typedef struct {
    int used;
    int pid;
    int ep;
} pending_grant_t;

extern void oa_kernel_wake(int pid);
extern void shm_release(int pid) __attribute__((weak));

static pending_grant_t g_pending[TASK_MAX_PENDING_GRANTS];
static unsigned long g_boot_uart_pa;

/* Serialize kernel diagnostics through the EL0 console endpoint when it is
 * available; direct UART writes from another CPU can split concurrent user
 * console output like late task-exit logs used to do. */
static void kdiag_write(const char *text, unsigned long len) {
    if (!text || len == 0) {
        return;
    }
    if (ipc_kernel_post_async(OA_EP_CONSOLE, OA_IPC_OP_CONSOLE_WRITE_ASYNC,
                              text, len) != 0) {
        serial_write(text, len);
    }
}

static unsigned long g_boot_uart_va;
static unsigned long g_boot_uart_size;
static unsigned int g_boot_uart_irq;

void task_factory_set_boot_uart(unsigned long pa, unsigned long va,
                                unsigned long size, unsigned int irq) {
    g_boot_uart_pa = pa;
    g_boot_uart_va = va;
    g_boot_uart_size = size;
    g_boot_uart_irq = irq;
}

static void flush_pending_grants(int ep) {
    if (ep <= 0) {
        return;
    }
    for (int i = 0; i < TASK_MAX_PENDING_GRANTS; i++) {
        pending_grant_t *entry = &g_pending[i];
        if (!entry->used || entry->ep != ep) {
            continue;
        }
        (void)ipc_grant(entry->pid, (unsigned int)ep);
        entry->used = 0;
        entry->pid = 0;
        entry->ep = 0;
    }
}

static void queue_grant(int pid, int ep) {
    if (pid <= 0 || ep <= 0) {
        return;
    }
    if (ipc_endpoint_owner((unsigned int)ep) > 0) {
        (void)ipc_grant(pid, (unsigned int)ep);
        return;
    }
    for (int i = 0; i < TASK_MAX_PENDING_GRANTS; i++) {
        pending_grant_t *entry = &g_pending[i];
        if (entry->used && entry->pid == pid && entry->ep == ep) {
            return;
        }
    }
    for (int i = 0; i < TASK_MAX_PENDING_GRANTS; i++) {
        pending_grant_t *entry = &g_pending[i];
        if (!entry->used) {
            entry->used = 1;
            entry->pid = pid;
            entry->ep = ep;
            return;
        }
    }
}

static void drop_pending_grants(int pid) {
    if (pid <= 0) {
        return;
    }
    for (int i = 0; i < TASK_MAX_PENDING_GRANTS; i++) {
        pending_grant_t *entry = &g_pending[i];
        if (entry->used && entry->pid == pid) {
            entry->used = 0;
            entry->pid = 0;
            entry->ep = 0;
        }
    }
}

static void queue_app_grants(int pid, const mk_image_t *image) {
    if (!image) {
        queue_grant(pid, MK_EP_CONSOLE);
        queue_grant(pid, MK_EP_VFS);
        queue_grant(pid, MK_EP_SERVICE);
        return;
    }
    for (unsigned int i = 0; i < image->grant_count; i++) {
        queue_grant(pid, image->grants[i]);
    }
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

static int build_user_args(int argc, const char *const *argv,
                           unsigned long *sp_out,
                           unsigned long *argv_out,
                           unsigned long *envp_out) {
    if (argc < 0 || (argc > 0 && !argv)) {
        return -22;
    }
    unsigned long top = OA_USER_STACK_TOP;
    unsigned long ptr_bytes =
        (unsigned long)(argc + 1 + 1) * sizeof(unsigned long);
    unsigned long str_bytes = 0;
    for (int i = 0; i < argc; i++) {
        str_bytes += strlen(argv[i]) + 1UL;
    }
    unsigned long total = ptr_bytes + str_bytes;
    if (total + 64UL > OA_USER_REGION_SIZE) {
        return -7;
    }
    unsigned long sp = (top - total) & ~15UL;
    unsigned long *ptrs = (unsigned long *)sp;
    unsigned long addr = sp + ptr_bytes;
    for (int i = 0; i < argc; i++) {
        unsigned long len = strlen(argv[i]) + 1UL;
        ptrs[i] = addr;
        memcpy((void *)addr, argv[i], len);
        addr += len;
    }
    ptrs[argc] = 0;
    unsigned long *envs =
        (unsigned long *)(sp +
                          (unsigned long)(argc + 1) * sizeof(unsigned long));
    envs[0] = 0;
    *sp_out = sp;
    *argv_out = sp;
    *envp_out = (unsigned long)envs;
    return 0;
}

static int start_image(const unsigned char *elf, unsigned long size,
                       const char *name, unsigned long device_pa,
                       unsigned long device_va, unsigned long device_size,
                       const char *const *argv, int argc) {
    oa_aspace_t previous = aspace_current();
    oa_aspace_t space = aspace_create();
    if (!space) {
        serial_puts("[oa] microkernel: aspace_create failed\n");
        return -12;
    }
    if (aspace_switch(space) != 0) {
        serial_puts("[oa] microkernel: aspace_switch failed\n");
        if (previous) {
            aspace_switch(previous);
        }
        aspace_destroy(space);
        return -5;
    }
    if (device_pa &&
        aspace_map_device(space, device_va, device_pa, device_size) != 0) {
        serial_puts("[oa] microkernel: device map failed\n");
        if (previous) {
            aspace_switch(previous);
        }
        aspace_destroy(space);
        return -22;
    }
    oa_loaded_image_t image;
    if (loader_load(elf, size, &image) != 0) {
        serial_puts("[oa] microkernel: loader failed for ");
        serial_puts(name);
        serial_putc('\n');
        if (previous) {
            aspace_switch(previous);
        }
        aspace_destroy(space);
        return -22;
    }
    /* Clean the freshly written code/data to PoC before I-cache invalidation
     * so it is visible to instruction fetch on every CPU with caches on.
     * Walk only mapped pages: the ELF span between code and data regions
     * contains unmapped holes, and cache maintenance by MVA to an unmapped
     * user VA faults on real ARMv7 hardware. */
    if (image.base && image.size) {
        unsigned long end = image.base + image.size;
        for (unsigned long va = image.base; va < end; va += 4096UL) {
            if (aspace_translate(space, va) != 0) {
                cpu_cache_clean_range(va, va + 4096UL);
            }
        }
        cpu_barrier();
    }
    (void)aspace_protect_code(space);
#if defined(__aarch64__)
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
#else
    cpu_barrier();
    cpu_icache_invalidate();
#endif
    unsigned long sp = OA_USER_STACK_TOP;
    unsigned long argv_va = 0;
    unsigned long envp_va = 0;
    if (argc > 0 &&
        build_user_args(argc, argv, &sp, &argv_va, &envp_va) != 0) {
        if (previous) {
            aspace_switch(previous);
        }
        aspace_destroy(space);
        return -7;
    }
    if (previous) {
        aspace_switch(previous);
    }
    int pid = process_create_user((void (*)(void *))image.entry,
                                  0,
                                  (void *)sp,
                                  space);
    if (pid <= 0) {
        serial_puts("[oa] microkernel: process_create failed\n");
        aspace_destroy(space);
        return -12;
    }
    process_set_name(pid, name);
    if (argc > 0) {
        (void)process_set_user_args((oa_pid_t)pid, (unsigned long)argc,
                                    argv_va, envp_va);
    }
    if (device_pa &&
        cap_grant_base(pid, OA_CAP_OBJ_DEVICE, 0, 0xFFFFFFFFu) < 0) {
        serial_puts("[oa] microkernel: device cap failed\n");
    }
    {
        char line[96];
        int n = snprintf(line, sizeof(line),
                         "[oa] microkernel: task %s pid=%d\n", name, pid);
        if (n > 0) {
            if ((unsigned long)n > sizeof(line) - 1) {
                n = (int)(sizeof(line) - 1);
            }
            kdiag_write(line, (unsigned long)n);
        }
    }
    return pid;
}

static int start_entry_image(const mk_image_t *image) {
    if (!image) {
        serial_puts("[oa] microkernel: missing image\n");
        cpu_halt();
    }
    return start_image(image->elf, *image->size, image->name,
                       image->mmio_pa, image->mmio_va, image->mmio_size,
                       0, 0);
}

int task_spawn_elf(const unsigned char *elf, unsigned long size,
                   const char *name, const char *const *argv, int argc) {
    if (!elf || size == 0 || !name || !name[0]) {
        return -22;
    }
    const mk_image_t *entry = find_app_entry(name);
    int pid = start_image(elf, size, name,
                          entry ? entry->mmio_pa : 0,
                          entry ? entry->mmio_va : 0,
                          entry ? entry->mmio_size : 0,
                          argv, argc);
    if (pid > 0) {
        process_set_parent(pid, 0);
        if (entry && entry->endpoint > 0) {
            (void)ipc_create((unsigned int)entry->endpoint, pid);
            ipc_grant(pid, (unsigned int)entry->endpoint);
            flush_pending_grants(entry->endpoint);
        }
        queue_app_grants(pid, entry);
        oa_kernel_wake(pid);
    }
    return pid;
}

int task_image_lookup(const char *name, const unsigned char **elf,
                      unsigned long *size) {
    if (!name || !elf || !size) {
        return -22;
    }
    const mk_image_t *image = find_image(name);
    if (!image) {
        return -22;
    }
    *elf = image->elf;
    *size = *image->size;
    return 0;
}

int task_spawn_image_uid(const char *name, int uid) {
    if (uid < 0 || uid > 65534) {
        return -22;
    }
    const mk_image_t *image = find_image(name);
    if (!image) {
        return -22;
    }
    int use_boot_uart = image->boot_uart && g_boot_uart_pa != 0;
    int pid = use_boot_uart
                  ? start_image(image->elf, *image->size, image->name,
                                g_boot_uart_pa, g_boot_uart_va,
                                g_boot_uart_size, 0, 0)
                  : start_entry_image(image);
    if (pid > 0) {
        process_set_parent(pid, 0);
        /* Set the target uid before the task is woken or granted caps.  The
         * launcher must already have authenticated the user (root-only
         * syscall); endpoint grants below become the user's minimal cap set. */
        if (process_set_uid((oa_pid_t)pid, uid) != 0) {
            (void)task_kill(pid);
            return -22;
        }
        if (image->endpoint > 0) {
            (void)ipc_create((unsigned int)image->endpoint, pid);
            ipc_grant(pid, (unsigned int)image->endpoint);
            flush_pending_grants(image->endpoint);
        }
        if (image->boot_uart && g_boot_uart_irq &&
            irq_cap_grant(pid, g_boot_uart_irq) != 0) {
            serial_puts("[oa] microkernel: uart irq cap failed\n");
        }
        queue_app_grants(pid, image);
        oa_kernel_wake(pid);
    }
    return pid;
}

int task_spawn_image(const char *name) {
    return task_spawn_image_uid(name, 0);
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
    drop_pending_grants(pid);
    int running_cpu = process_running_cpu(pid);
    if (info.state == 1 && running_cpu >= 0) {
        if (running_cpu == (int)cpu_id()) {
            return process_mark_kill(pid);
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
