/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Kernel log helper.  One call formats one complete line and writes it with a
 * single serial_puts(), so logs from different CPUs do not interleave.
 *
 * Example:
 *   klog_info("mmc capacity=%llu", block_capacity(dev));
 *   klog_warn("cpu%u timeout", cpu);
 *   klog_error("init failed: %d", rc);
 */

#ifndef OA_KLOG_H
#define OA_KLOG_H

#define KLOG_LEVEL_DEBUG 0
#define KLOG_LEVEL_INFO 1
#define KLOG_LEVEL_WARN 2
#define KLOG_LEVEL_ERROR 3

void klog_log(int level, const char *fmt, ...);

#define klog_debug(...) klog_log(KLOG_LEVEL_DEBUG, __VA_ARGS__)
#define klog_info(...) klog_log(KLOG_LEVEL_INFO, __VA_ARGS__)
#define klog_warn(...) klog_log(KLOG_LEVEL_WARN, __VA_ARGS__)
#define klog_error(...) klog_log(KLOG_LEVEL_ERROR, __VA_ARGS__)

#endif /* OA_KLOG_H */
