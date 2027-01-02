/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 */

#ifndef OA_PSCI_H
#define OA_PSCI_H

#define PSCI_ACTION_CPU_OFF 1U
#define PSCI_ACTION_SYSTEM_OFF 2U
#define PSCI_ACTION_SYSTEM_RESET 3U

#define PSCI_RET_SUCCESS 0UL
#define PSCI_RET_NOT_SUPPORTED (~0UL)
#define PSCI_RET_INVALID_PARAMS (~1UL)

typedef void (*psci_power_action_t)(unsigned int action);

int psci_init(psci_power_action_t handler);
unsigned long psci_handle(unsigned long fn, unsigned long a1, unsigned long a2,
                          unsigned long a3);

#endif
