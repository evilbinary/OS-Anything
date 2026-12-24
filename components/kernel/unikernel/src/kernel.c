/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "sched_sim.h"
#include "paging_sim.h"
#include "serial.h"
#include "string.h"
#include "kernel.h"
#include "runtime.h"

extern void cpu_poweroff(void) __attribute__((weak));

#ifdef OA_HAS_USER_APP
extern int oa_app_entry(int argc, char **argv, char **envp);
#endif

#define OA_UNIKERNEL_RUNTIME_ARENA (64UL * 1024UL)

static unsigned char g_runtime_arena[OA_UNIKERNEL_RUNTIME_ARENA]
    __attribute__((aligned(4096)));
static oa_u64_t g_runtime_used;

static oa_status_t unikernel_mem_alloc(void *ctx, oa_u64_t size,
                                       oa_u64_t align, oa_u32_t flags,
                                       void **out) {
    (void)ctx;
    if (!out || size == 0) {
        return OA_EINVAL;
    }
    if (align == 0) {
        align = 8;
    }
    if ((align & (align - 1)) != 0) {
        return OA_EINVAL;
    }
    oa_u64_t start = (g_runtime_used + align - 1) & ~(align - 1);
    if (start > OA_UNIKERNEL_RUNTIME_ARENA ||
        size > OA_UNIKERNEL_RUNTIME_ARENA - start) {
        return OA_ENOMEM;
    }
    void *ptr = &g_runtime_arena[start];
    g_runtime_used = start + size;
    if ((flags & OA_ALLOC_ZERO) != 0) {
        memset(ptr, 0, (unsigned long)size);
    }
    *out = ptr;
    return OA_OK;
}

static void unikernel_mem_free(void *ctx, void *ptr) {
    (void)ctx;
    (void)ptr;
}

static void unikernel_mem_retain(void *ctx, void *ptr) {
    (void)ctx;
    (void)ptr;
}

static void unikernel_mem_release(void *ctx, void *ptr) {
    (void)ctx;
    (void)ptr;
}

static const oa_mem_ops_t g_runtime_mem_ops = {
    .size = sizeof(oa_mem_ops_t),
    .alloc = unikernel_mem_alloc,
    .free = unikernel_mem_free,
    .retain = unikernel_mem_retain,
    .release = unikernel_mem_release,
};

static oa_runtime_t g_runtime;
static oa_runtime_table_t g_runtime_caps;

static int runtime_boot(void) {
    if (runtime_init(&g_runtime, &g_runtime_caps) != OA_OK) {
        return -1;
    }
    runtime_register_default(&g_runtime);

    oa_iface_t mem;
    memset(&mem, 0, sizeof(mem));
    mem.id = OA_IFACE_MEM;
    mem.version = 1;
    mem.kind = OA_IFACE_KIND_RUNTIME;
    mem.binding = OA_BINDING_DIRECT;
    mem.ops = &g_runtime_mem_ops;
    mem.rights = OA_RIGHT_READ | OA_RIGHT_WRITE;
    if (runtime_add_iface(&g_runtime, &mem) != OA_OK) {
        return -1;
    }
    return 0;
}

static void print_sched(const char *workload, oa_metrics_t *m) {
    oa_serial_puts("{\"component\":\"sched\",\"workload\":\"");
    oa_serial_puts(workload);
    oa_serial_puts("\",\"ok\":");
    oa_serial_puts(m->completed == m->n ? "true" : "false");
    oa_serial_puts(",\"tasks\":");
    oa_serial_putu((unsigned long long)m->n);
    oa_serial_puts(",\"completed\":");
    oa_serial_putu((unsigned long long)m->completed);
    oa_serial_puts(",\"makespan\":");
    oa_serial_putu((unsigned long long)m->makespan);
    oa_serial_puts(",\"throughput\":");
    oa_serial_putf(m->throughput, 3);
    oa_serial_puts(",\"avg_latency_ms\":");
    oa_serial_putf(m->avg_latency, 3);
    oa_serial_puts(",\"p99_latency_ms\":");
    oa_serial_putf(m->p99_latency, 3);
    oa_serial_puts(",\"max_wait_ms\":");
    oa_serial_putf(m->max_wait, 3);
    oa_serial_puts(",\"max_wait_short_ms\":");
    oa_serial_putf(m->max_wait_short, 3);
    oa_serial_puts(",\"fairness\":");
    oa_serial_putf(m->fairness, 4);
    oa_serial_puts("}\n");
}

static void print_paging(const char *workload, oa_paging_metrics_t *m) {
    oa_serial_puts("{\"component\":\"paging\",\"workload\":\"");
    oa_serial_puts(workload);
    oa_serial_puts("\",\"ok\":true,\"pages\":");
    oa_serial_putu((unsigned long long)m->pages);
    oa_serial_puts(",\"frames\":");
    oa_serial_putu((unsigned long long)m->frames);
    oa_serial_puts(",\"accesses\":");
    oa_serial_putu((unsigned long long)m->accesses);
    oa_serial_puts(",\"hits\":");
    oa_serial_putu((unsigned long long)m->hits);
    oa_serial_puts(",\"faults\":");
    oa_serial_putu((unsigned long long)m->faults);
    oa_serial_puts(",\"fault_rate\":");
    oa_serial_putf(m->fault_rate, 4);
    oa_serial_puts("}\n");
}

void kernel_main(const oa_boot_info_t *boot) {
    (void)boot;
    oa_serial_puts("[oa] unikernel: sched + paging\n");
    if (runtime_boot() != 0) {
        oa_serial_puts("[oa] runtime init failed\n");
    } else {
        oa_serial_puts("[oa] runtime mem ok\n");
    }

    oa_metrics_t sm;
    if (sched_sim("bursty", 1, &sm) == 0) {
        print_sched("bursty", &sm);
    } else {
        oa_serial_puts("[oa] sched: failed\n");
    }

    oa_paging_metrics_t pm;
    if (paging_sim("hot-cold", 1, &pm) == 0) {
        print_paging("hot-cold", &pm);
    } else {
        oa_serial_puts("[oa] paging: failed\n");
    }

    oa_serial_puts("[oa] metrics done\n");

#ifdef OA_HAS_USER_APP
    oa_serial_puts("[oa] unikernel: app start\n");
    int app_rc = oa_app_entry(0, 0, 0);
    oa_serial_puts("[oa] unikernel: app exit ");
    oa_serial_putu((unsigned long long)app_rc);
    oa_serial_puts("\n");
#endif

    oa_serial_puts("[oa] halt\n");
    if (cpu_poweroff) {
        cpu_poweroff();
    }
    for (;;) {
        __asm__ volatile("hlt");
    }
}
