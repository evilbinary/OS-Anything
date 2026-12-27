/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * service.v1 wire protocol.
 *
 * Matches the existing microkernel libuser protocol: a register carries
 * endpoint/version/name, a lookup carries min_version/name.  The reply carries
 * only handles and metadata, never provider function pointers.
 */

#ifndef OA_SERVICE_WIRE_H
#define OA_SERVICE_WIRE_H

#include "service_registry.h"

#define SERVICE_OP_REPLY 0
#define SERVICE_OP_REGISTER 1
#define SERVICE_OP_CAP_REQUEST 2
#define SERVICE_OP_LOOKUP SERVICE_OP_CAP_REQUEST
#define SERVICE_OP_UNREGISTER 3
#define SERVICE_OP_LIST 4
#define SERVICE_OP_CAP_REVOKE 5
#define SERVICE_OP_STOP 6
#define SERVICE_OP_START 7
#define SERVICE_OP_RESTART 8

/*
 * REGISTER:
 *   words[0] = endpoint (low 16) | rights (bits 16-31, 0 = all)
 *   words[1] = version
 *   words[2..5] = interface_id
 *
 * CAP_REQUEST (LOOKUP):
 *   words[0] = min_version
 *   words[1] = requested rights (0 = provider max)
 *   words[2..5] = interface_id
 *   reply: words[0] = endpoint
 *           words[1] = version
 *           words[2] = rights
 *           words[3] = binding
 *           words[4] = state
 *
 * UNREGISTER:
 *   words[0..5] = interface_id
 *
 * CAP_REVOKE:
 *   words[0..5] = interface_id
 *   caller must be the provider owner
 *
 * LIST:
 *   words[0] = index
 *   reply: words[0] = endpoint (low 16) | owner (high 16)
 *           words[1] = version (low 16) | binding (bits 16-23) |
 *                      state (bits 24-31)
 *           words[2] = rights
 *           words[3..5] = interface_id
 */

#endif
