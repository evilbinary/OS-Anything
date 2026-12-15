/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * RPC binding transport abstraction + in-process loopback transport.
 *
 * Generated RPC client/server stubs only depend on oa_rpc_transport_ops_t;
 * transport selection (tcp/unix/loopback/...) belongs to the profile/plan.
 */

#ifndef OA_RPC_H
#define OA_RPC_H

#define OA_RPC_OK 0
#define OA_RPC_ENODEV (-19)
#define OA_RPC_EINVAL (-22)
#define OA_RPC_EPIPE (-32)
#define OA_RPC_EMSGSIZE (-90)
#define OA_RPC_ETIMEDOUT (-110)

typedef struct oa_rpc_transport_ops {
    int (*connect)(const char *address, void **conn);
    int (*call)(void *conn, unsigned int endpoint, unsigned int op,
                const void *req, unsigned long req_len,
                void *resp, unsigned long resp_max,
                unsigned int timeout_ms);
    int (*close)(void *conn);
} oa_rpc_transport_ops_t;

typedef int (*oa_rpc_loopback_dispatch_t)(
    void *ctx, unsigned int endpoint, unsigned int op,
    const void *req, unsigned long req_len,
    void *resp, unsigned long resp_max, unsigned long *resp_len);

typedef struct oa_rpc_loopback {
    oa_rpc_transport_ops_t ops;
    oa_rpc_loopback_dispatch_t dispatch;
    void *ctx;
    unsigned int timeout_ms;
    int fail_code;
    int connected;
    int call_count;
    unsigned int last_endpoint;
    unsigned int last_op;
} oa_rpc_loopback_t;

static inline int oa_rpc_loopback_connect(const char *address, void **conn) {
    (void)address;
    (void)conn;
    return OA_RPC_OK;
}

static inline int oa_rpc_loopback_call(
    void *conn, unsigned int endpoint, unsigned int op,
    const void *req, unsigned long req_len,
    void *resp, unsigned long resp_max,
    unsigned int timeout_ms) {
    oa_rpc_loopback_t *lb = (oa_rpc_loopback_t *)conn;
    if (!lb || !lb->dispatch || !lb->connected) {
        return OA_RPC_ENODEV;
    }
    lb->call_count++;
    lb->last_endpoint = endpoint;
    lb->last_op = op;
    if (lb->fail_code != 0) {
        int code = lb->fail_code;
        lb->fail_code = 0;
        return code;
    }
    if (timeout_ms == 0 || (lb->timeout_ms != 0 && timeout_ms > lb->timeout_ms)) {
        return OA_RPC_ETIMEDOUT;
    }
    unsigned long out_len = 0;
    int rc = lb->dispatch(lb->ctx, endpoint, op, req, req_len,
                          resp, resp_max, &out_len);
    if (rc != OA_RPC_OK) {
        return rc;
    }
    if (out_len > resp_max) {
        return OA_RPC_EMSGSIZE;
    }
    return (int)out_len;
}

static inline int oa_rpc_loopback_close(void *conn) {
    oa_rpc_loopback_t *lb = (oa_rpc_loopback_t *)conn;
    if (lb) {
        lb->connected = 0;
    }
    return OA_RPC_OK;
}

static inline void oa_rpc_loopback_init(
    oa_rpc_loopback_t *lb, oa_rpc_loopback_dispatch_t dispatch, void *ctx,
    unsigned int timeout_ms) {
    if (!lb) {
        return;
    }
    lb->ops.connect = oa_rpc_loopback_connect;
    lb->ops.call = oa_rpc_loopback_call;
    lb->ops.close = oa_rpc_loopback_close;
    lb->dispatch = dispatch;
    lb->ctx = ctx;
    lb->timeout_ms = timeout_ms;
    lb->fail_code = 0;
    lb->connected = 1;
    lb->call_count = 0;
    lb->last_endpoint = 0;
    lb->last_op = 0;
}

#endif /* OA_RPC_H */
