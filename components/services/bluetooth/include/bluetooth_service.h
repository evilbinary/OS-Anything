/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * EL0 Bluetooth service core interface.  The process main under system/bt
 * owns the generated endpoint and request loop; this library manages
 * per-client SHM sessions and bluetooth.v1 request dispatch.
 */

#ifndef OA_BLUETOOTH_SERVICE_H
#define OA_BLUETOOTH_SERVICE_H

int bluetooth_service_init(void);
int bluetooth_service_handle(void *msg);

#endif /* OA_BLUETOOTH_SERVICE_H */
