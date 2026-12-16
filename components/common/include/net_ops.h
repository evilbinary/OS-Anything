/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Internal net driver ops adapter.  This is a C-level implementation detail,
 * not a public YAML interface.
 */

#ifndef OA_NET_OPS_H
#define OA_NET_OPS_H

#include "net.h"

typedef struct oa_net_ops {
    int (*init)(int instance);
    int (*mac)(int instance, unsigned char *buf);
    int (*link)(int instance, unsigned int *speed_mbps,
                unsigned int *duplex);
    int (*read)(int instance, unsigned char *buf, unsigned int len);
    int (*write)(int instance, const unsigned char *buf, unsigned int len);
    int (*info)(int instance, unsigned int *info, unsigned int count);
    int (*stats)(int instance, unsigned int *stats, unsigned int count);
} oa_net_ops_t;

#endif /* OA_NET_OPS_H */
