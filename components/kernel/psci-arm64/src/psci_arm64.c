/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * PSCI 0.2 protocol handler. Power actions are delegated to a registered
 * callback so the caller (hypervisor) owns halt/exit/scheduling policy.
 */

#include "psci.h"
#include "serial.h"

#define PSCI_VERSION 0x84000000UL
#define PSCI_CPU_OFF 0x84000002UL
#define PSCI_CPU_ON_32 0x84000003UL
#define PSCI_CPU_ON_64 0xC4000003UL
#define PSCI_AFFINITY_INFO 0x84000004UL
#define PSCI_MIGRATE_INFO_TYPE 0x84000006UL
#define PSCI_SYSTEM_OFF 0x84000008UL
#define PSCI_SYSTEM_RESET 0x84000009UL
#define PSCI_FEATURES 0x8400000AUL

static psci_power_action_t g_power_action;
static int g_version_logged;

static void psci_log_hex(unsigned long value) {
    serial_puts("0x");
    serial_puthex(value);
}

int psci_init(psci_power_action_t handler) {
    g_power_action = handler;
    return 0;
}

unsigned long psci_handle(unsigned long fn, unsigned long a1, unsigned long a2,
                          unsigned long a3) {
    (void)a2;
    (void)a3;

    switch (fn) {
    case PSCI_VERSION:
        if (!g_version_logged) {
            g_version_logged = 1;
            serial_puts("[hyp] psci version 0.2\n");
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
        serial_puts("[hyp] psci cpu_on unsupported\n");
        return PSCI_RET_NOT_SUPPORTED;
    case PSCI_CPU_OFF:
        serial_puts("[hyp] psci cpu_off\n");
        if (g_power_action) {
            g_power_action(PSCI_ACTION_CPU_OFF);
        }
        return PSCI_RET_SUCCESS;
    case PSCI_SYSTEM_OFF:
        serial_puts("[hyp] psci system_off\n");
        if (g_power_action) {
            g_power_action(PSCI_ACTION_SYSTEM_OFF);
        }
        return PSCI_RET_SUCCESS;
    case PSCI_SYSTEM_RESET:
        serial_puts("[hyp] psci system_reset\n");
        if (g_power_action) {
            g_power_action(PSCI_ACTION_SYSTEM_RESET);
        }
        return PSCI_RET_SUCCESS;
    default:
        serial_puts("[hyp] psci unsupported fn=");
        psci_log_hex(fn);
        serial_putc('\n');
        return PSCI_RET_NOT_SUPPORTED;
    }
}
