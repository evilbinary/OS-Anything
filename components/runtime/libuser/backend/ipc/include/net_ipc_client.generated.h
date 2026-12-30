/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from net.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "net_ipc.h"

#include "net_ipc_wire.generated.h"

long net_ipc_open(const char *name) {
    oa_ipc_msg_t msg;
    net_ipc_encode_open(&msg, name);
    long rc = net_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long net_ipc_close(int dev) {
    oa_ipc_msg_t msg;
    net_ipc_encode_close(&msg, dev);
    long rc = net_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long net_ipc_attach(unsigned long magic, unsigned long version, unsigned int cap) {
    oa_ipc_msg_t msg;
    net_ipc_encode_attach(&msg, magic, version, cap);
    long rc = net_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long net_ipc_mac(int dev) {
    oa_ipc_msg_t msg;
    net_ipc_encode_mac(&msg, dev);
    long rc = net_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long net_ipc_link_status(int dev) {
    oa_ipc_msg_t msg;
    net_ipc_encode_link(&msg, dev);
    long rc = net_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long net_ipc_info_status(int dev, unsigned long count) {
    oa_ipc_msg_t msg;
    net_ipc_encode_info(&msg, dev, count);
    long rc = net_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long net_ipc_stats_status(int dev, unsigned long count) {
    oa_ipc_msg_t msg;
    net_ipc_encode_stats(&msg, dev, count);
    long rc = net_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long net_ipc_read_status(int dev, unsigned long len) {
    oa_ipc_msg_t msg;
    net_ipc_encode_read(&msg, dev, len);
    long rc = net_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long net_ipc_write_status(int dev, unsigned long len) {
    oa_ipc_msg_t msg;
    net_ipc_encode_write(&msg, dev, len);
    long rc = net_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}
