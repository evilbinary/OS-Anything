/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * power.v1 public ABI for battery/AC status drivers.
 */

#ifndef OA_POWER_H
#define OA_POWER_H

#define POWER_CHARGE_UNKNOWN 0u
#define POWER_CHARGE_DISCHARGING 1u
#define POWER_CHARGE_CHARGING 2u
#define POWER_CHARGE_FULL 3u
#define POWER_CHARGE_NOT_CHARGING 4u

typedef struct power_status {
    unsigned int ready;
    unsigned int battery_present;
    unsigned int ac_online;
    unsigned int charging;
    unsigned int charge_state;
    unsigned int capacity_percent;
    unsigned int voltage_mv;
    int current_ma;
    unsigned int sys_status;
    unsigned int charge_status_raw;
    unsigned int polls;
    unsigned int failures;
    int error;
    char state_name[16];
    char last_error[48];
} power_status_t;

int power_init(void);
int power_poll(void);
int power_get_status(power_status_t *out);

#endif /* OA_POWER_H */
