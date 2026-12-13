/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Capability/interface handle ABI.
 *
 * An oa_iface_t is the local, callable form of a capability.  It does not
 * describe a security slot: security capabilities remain distinct (oa_cap_t
 * in the microkernel design).  A provider fills ops/ctx for either a direct
 * implementation or a local client stub; consumers only call ops.
 */

#ifndef OA_CAP_H
#define OA_CAP_H

#include "oa_types.h"

#define OA_CAP_KIND_RUNTIME 1
#define OA_CAP_KIND_SERVICE 2
#define OA_CAP_KIND_DEVICE 3
#define OA_CAP_KIND_SECURITY 4

#define OA_BINDING_DIRECT 1
#define OA_BINDING_IPC 2
#define OA_BINDING_SYSCALL 3
#define OA_BINDING_RPC 4
#define OA_BINDING_WASM 5

#define OA_RIGHT_READ (1ULL << 0)
#define OA_RIGHT_WRITE (1ULL << 1)
#define OA_RIGHT_EXEC (1ULL << 2)
#define OA_RIGHT_CREATE (1ULL << 3)
#define OA_RIGHT_DELETE (1ULL << 4)
#define OA_RIGHT_MAP (1ULL << 5)
#define OA_RIGHT_SEND (1ULL << 6)
#define OA_RIGHT_RECV (1ULL << 7)
#define OA_RIGHT_GRANT (1ULL << 8)
#define OA_RIGHT_REVOKE (1ULL << 9)
#define OA_RIGHT_CONTROL (1ULL << 10)

typedef struct oa_iface {
    oa_u32_t id;
    oa_u32_t version;
    oa_u32_t kind;
    oa_u32_t binding;
    const void *ops;
    void *ctx;
    oa_u64_t rights;
} oa_iface_t;

oa_status_t cap_init(oa_iface_t *cap, oa_u32_t id, oa_u32_t version,
                     oa_u32_t kind, oa_u32_t binding, const void *ops,
                     void *ctx, oa_u64_t rights);
int cap_valid(const oa_iface_t *cap);
oa_status_t cap_check_rights(const oa_iface_t *cap, oa_u64_t rights);
oa_status_t cap_derive(const oa_iface_t *parent, oa_u64_t rights,
                       oa_iface_t *out);
void cap_drop(oa_iface_t *cap);

#endif
