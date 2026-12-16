/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * EL0 block service core interface.  The process main under system/block
 * owns the generated endpoint and request loop; this library handles device
 * initialization, per-client SHM sessions and the request/attach protocol.
 */

#ifndef OA_BLOCK_SERVICE_H
#define OA_BLOCK_SERVICE_H

int block_service_init(void);
int block_service_device_count(void);
unsigned long long block_service_capacity_at(int device_id);
unsigned long long block_service_capacity(void);
int block_service_handle(void *msg);

#endif
