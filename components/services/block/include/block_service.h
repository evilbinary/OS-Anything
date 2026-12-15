/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * EL0 block service core interface.  The process main under system/block
 * owns the endpoint and request loop; this library owns the multi-device
 * table, attach state and request dispatch.
 */

#ifndef OA_BLOCK_SERVICE_H
#define OA_BLOCK_SERVICE_H

int block_service_init(void);
int block_service_device_count(void);
unsigned long long block_service_capacity(int device_id);
const char *block_service_device_name(int device_id);
int block_service_handle(void *msg);

#endif
