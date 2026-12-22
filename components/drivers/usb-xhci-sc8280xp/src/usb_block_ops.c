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
