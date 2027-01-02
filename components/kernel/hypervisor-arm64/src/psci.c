/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-01
 *
 * Minimal PSCI 0.2 handler for a single-vCPU Linux guest.
 */

#include "hyp.h"

#define PSCI_VERSION 0x84000000UL
#define PSCI_CPU_OFF 0x84000002UL
#define PSCI_CPU_ON_32 0x84000003UL
#define PSCI_CPU_ON_64 0xC4000003UL
#define PSCI_AFFINITY_INFO 0x84000004UL
#define PSCI_MIGRATE_INFO_TYPE 0x84000006UL
#define PSCI_SYSTEM_OFF 0x84000008UL
#define PSCI_SYSTEM_RESET 0x84000009UL
#define PSCI_FEATURES 0x8400000AUL

#define PSCI_RET_SUCCESS 0UL
#define PSCI_RET_NOT_SUPPORTED (~0UL)
#define PSCI_RET_INVALID_PARAMS (~1UL)

static int g_version_logged;

u64 hyp_psci_handle(u64 fn, u64 a1, u64 a2, u64 a3) {
    (void)a2;
    (void)a3;

    switch (fn) {
    case PSCI_VERSION:
        if (!g_version_logged) {
            g_version_logged = 1;
            console_puts("[hyp] psci version 0.2\n");
        }
        return 0x00000002UL;
    case PSCI_MIGRATE_INFO_TYPE:
        return 2UL; /* trusted OS not present */
    case PSCI_AFFINITY_INFO:
        return (a1 == 0UL) ? 0UL : 1UL;
    case PSCI_FEATURES:
        if (a1 == PSCI_VERSION || a1 == PSCI_CPU_OFF ||
            a1 == PSCI_AFFINITY_INFO || a1 == PSCI_MIGRATE_INFO_TYPE ||
            a1 == PSCI_SYSTEM_OFF || a1 == PSCI_SYSTEM_RESET ||
            a1 == PSCI_FEATURES) {
            return PSCI_RET_SUCCESS;
        }
        return PSCI_RET_NOT_SUPPORTED;
    case PSCI_CPU_ON_32:
    case PSCI_CPU_ON_64:
        console_puts("[hyp] psci cpu_on unsupported\n");
        return PSCI_RET_NOT_SUPPORTED;
    case PSCI_CPU_OFF:
        console_puts("[hyp] psci cpu_off\n");
        hyp_halt();
        return PSCI_RET_SUCCESS;
    case PSCI_SYSTEM_OFF:
        console_puts("[hyp] psci system_off\n");
        hyp_qemu_exit();
        return PSCI_RET_SUCCESS;
    case PSCI_SYSTEM_RESET:
        console_puts("[hyp] psci system_reset\n");
        hyp_qemu_exit();
        return PSCI_RET_SUCCESS;
    default:
        console_puts("[hyp] psci unsupported fn=");
        console_puthex(fn);
        console_putc('\n');
        return PSCI_RET_NOT_SUPPORTED;
    }
}
