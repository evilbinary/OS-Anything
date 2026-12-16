/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * net.v1 public handle ABI.
 *
 * Consumers open an Ethernet device by its profile instance name and use the
 * returned process-local handle id for raw frame I/O and link queries.  The
 * binding behind the handle (direct driver or IPC service) is invisible.
 */

#ifndef OA_NET_H
#define OA_NET_H

#define OA_NET_FRAME_MAX 2048U

int net_open(const char *name);
int net_close(int dev);
int net_mac(int dev, unsigned char *buf);
int net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex);
int net_info(int dev, unsigned int *info, unsigned int count);
int net_read(int dev, unsigned char *buf, unsigned int len);
int net_write(int dev, const unsigned char *buf, unsigned int len);
int net_stats(int dev, unsigned int *stats, unsigned int count);

#endif /* OA_NET_H */
