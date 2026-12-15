/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * EL0 block service core interface.  The process main under system/block
 * owns MK_EP_BLOCK and the request loop; this library handles device
 * initialization and request/attach parsing.
 */

#ifndef OA_BLOCK_SERVICE_H
#define OA_BLOCK_SERVICE_H

int block_service_init(void);
unsigned long long block_service_capacity(void);
int block_service_handle(void *msg);

#endif
