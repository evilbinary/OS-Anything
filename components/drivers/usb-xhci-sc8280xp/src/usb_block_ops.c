/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * block.v1 ops adapter for the SC8280XP xHCI USB stack.  The USB service
 * owns all three DWC3 controllers and exposes the card-reader FAT32 volume
 * as block device 0.
 */

#include "block_ops.h"
#include "usb_xhci_sc8280xp.h"

static int usb_xhci_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    return usb_xhci_init(USB_XHCI_HC0_BIT | USB_XHCI_HC1_BIT | USB_XHCI_HC2_BIT);
}

static unsigned long long usb_xhci_capacity_instance(int instance) {
    if (instance != 0) {
        return 0;
    }
    return usb_xhci_storage_capacity(0);
}

static int usb_xhci_read_instance(int instance, unsigned long long lba,
                                  unsigned int count, unsigned char *buf) {
    if (instance != 0) {
        return -22;
    }
    return usb_xhci_storage_read(0, lba, count, buf);
}

static int usb_xhci_write_instance(int instance, unsigned long long lba,
                                   unsigned int count,
                                   const unsigned char *buf) {
    if (instance != 0) {
        return -22;
    }
    return usb_xhci_storage_write(0, lba, count, buf);
}

static int usb_xhci_flush_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    return usb_xhci_storage_flush(0);
}

const oa_block_ops_t usb_xhci_sc8280xp_ops = {
    .init = usb_xhci_init_instance,
    .capacity = usb_xhci_capacity_instance,
    .read = usb_xhci_read_instance,
    .write = usb_xhci_write_instance,
    .flush = usb_xhci_flush_instance,
};

#ifndef OA_BLOCK_OPS_ONLY
#define USB_BLOCK_HANDLES 2

static int g_usb_block_handles[USB_BLOCK_HANDLES];

static int usb_block_handle_valid(int dev) {
    return dev >= 0 && dev < USB_BLOCK_HANDLES && g_usb_block_handles[dev];
}

int block_open(const char *name) {
    (void)name;
    if (usb_xhci_sc8280xp_ops.init(0) != 0) {
        return -2;
    }
    for (int i = 0; i < USB_BLOCK_HANDLES; i++) {
        if (!g_usb_block_handles[i]) {
            g_usb_block_handles[i] = 1;
            return i;
        }
    }
    return -12;
}

int block_close(int dev) {
    if (!usb_block_handle_valid(dev)) {
        return -22;
    }
    g_usb_block_handles[dev] = 0;
    return 0;
}

unsigned long long block_capacity(int dev) {
    return usb_block_handle_valid(dev)
               ? usb_xhci_sc8280xp_ops.capacity(0)
               : 0;
}

int block_read(int dev, unsigned long long lba,
               unsigned int count, unsigned char *buf) {
    if (!usb_block_handle_valid(dev)) {
        return -22;
    }
    return usb_xhci_sc8280xp_ops.read(0, lba, count, buf);
}

int block_write(int dev, unsigned long long lba,
                unsigned int count, const unsigned char *buf) {
    if (!usb_block_handle_valid(dev)) {
        return -22;
    }
    return usb_xhci_sc8280xp_ops.write(0, lba, count, buf);
}

int block_flush(int dev) {
    if (!usb_block_handle_valid(dev)) {
        return -22;
    }
    return usb_xhci_sc8280xp_ops.flush(0);
}
#endif /* OA_BLOCK_OPS_ONLY */
