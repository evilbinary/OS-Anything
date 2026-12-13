/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "sched_sim.h"
#include "paging_sim.h"
#include "serial.h"
#include "kernel.h"

#ifdef OA_HAS_USER_APP
extern int oa_app_entry(int argc, char **argv, char **envp);
#endif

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
    for (;;) {
        __asm__ volatile("hlt");
    }
}
