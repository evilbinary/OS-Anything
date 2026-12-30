/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * EL0 power service core interface.  The process main under system/power owns
 * the generated endpoint and request loop; this library manages per-client
 * SHM sessions and power.v1 request dispatch.
 */

#ifndef OA_POWER_SERVICE_H
#define OA_POWER_SERVICE_H

int power_service_init(void);
int power_service_poll(void);
int power_service_handle(void *msg);

#endif /* OA_POWER_SERVICE_H */
