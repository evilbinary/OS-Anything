/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * posix.net.v1 kernel-side raw net syscall handlers.  Arguments are the raw
 * syscall argument registers (six longs); user pointers are validated/copied
 * with usercopy by the implementation.
 */

#ifndef OA_POSIX_NET_H
#define OA_POSIX_NET_H

long posix_net_open(long name_ptr, long a1, long a2, long a3, long a4,
                    long a5);
long posix_net_close(long dev, long a1, long a2, long a3, long a4, long a5);
long posix_net_mac(long dev, long buf, long a2, long a3, long a4, long a5);
long posix_net_link(long dev, long speed_ptr, long duplex_ptr, long a3,
                    long a4, long a5);
long posix_net_info(long dev, long info_ptr, long count, long a3, long a4,
                    long a5);
long posix_net_read(long dev, long buf, long len, long a3, long a4, long a5);
long posix_net_write(long dev, long buf, long len, long a3, long a4,
                     long a5);
long posix_net_stats(long dev, long stats_ptr, long count, long a3, long a4,
                     long a5);

#endif /* OA_POSIX_NET_H */
