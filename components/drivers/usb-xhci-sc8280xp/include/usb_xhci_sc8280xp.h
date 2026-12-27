/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP / MateBook E Go DWC3 xHCI host + USB core (hub, HID, BOT/SCSI)
 * public interface.
 *
 * Ported from YiYiYa duck/modules/usb (sc8280xp.c, usb.c, hub.c, hid.c):
 * the controller register/TRB sequences, hub enumeration, HID report parsing
 * and BOT/SCSI mass storage path are preserved, replacing the EwokOS kernel
 * allocator/page mapping/device registry with EL0 mk_dma_alloc() /
 * mk_map_device() and static pools.  HID events are delivered through an
 * event sink registered by the usb process.
 */

#ifndef OA_USB_XHCI_SC8280XP_H
#define OA_USB_XHCI_SC8280XP_H

#include "input.h"

#define USB_XHCI_MAX_DEVICES 16
#define USB_XHCI_MAX_ENDPOINTS 16
#define USB_XHCI_MAX_INTERFACES 8
#define USB_XHCI_MAX_STORAGE 2

#define USB_XHCI_HC0_BASE 0x0A600000UL
#define USB_XHCI_HC1_BASE 0x0A800000UL
#define USB_XHCI_HC2_BASE 0x0A400000UL

#define USB_XHCI_HC0_BIT (1u << 0)
#define USB_XHCI_HC1_BIT (1u << 1)
#define USB_XHCI_HC2_BIT (1u << 2)

#define USB_XHCI_SPEED_LOW 0u
#define USB_XHCI_SPEED_FULL 1u
#define USB_XHCI_SPEED_HIGH 2u

#define USB_XHCI_EP_CONTROL 0u
#define USB_XHCI_EP_BULK 2u
#define USB_XHCI_EP_INTERRUPT 3u

typedef struct usb_xhci_endpoint {
    unsigned char length;
    unsigned char type;
    unsigned char address;
    unsigned char attributes;
    unsigned short max_packet_size;
    unsigned char interval;
    unsigned char refresh;
    unsigned char synch_address;
} usb_xhci_endpoint_t;

typedef struct usb_xhci_interface {
    unsigned char number;
    unsigned char interface_class;
    unsigned char interface_subclass;
    unsigned char interface_protocol;
    unsigned char ep_in;
    unsigned short ep_in_mps;
} usb_xhci_interface_t;

typedef struct usb_xhci_device {
    unsigned char address;
    unsigned char speed;
    unsigned char port;
    unsigned char used;
    struct usb_xhci_device *parent;
    unsigned short vendor;
    unsigned short product;
    unsigned char class;
    unsigned char subclass;
    unsigned char protocol;
    unsigned char maxchild;
    unsigned char config;
    unsigned char num_endpoints;
    unsigned char ep0_mps;
    usb_xhci_endpoint_t ep[USB_XHCI_MAX_ENDPOINTS];
    unsigned char num_interfaces;
    usb_xhci_interface_t intf[USB_XHCI_MAX_INTERFACES];
    struct usb_xhci_device *next;
    void *hc;
} usb_xhci_device_t;

typedef struct usb_xhci_hid_interface {
    usb_xhci_device_t *dev;
    unsigned char interface;
    unsigned char subclass;
    unsigned char protocol;
    unsigned char ep_in;
    unsigned short ep_in_mps;
} usb_xhci_hid_interface_t;

typedef struct usb_xhci_hid_report_info {
    unsigned char report_id;
    unsigned short report_size;
    unsigned char usage_page;
    unsigned char usage;
} usb_xhci_hid_report_info_t;

/* controller_mask: USB_XHCI_HC0_BIT / HC1 / HC2 */
int usb_xhci_init(unsigned int controller_mask);
int usb_xhci_ready(void);
void usb_xhci_poll(void);
/* Boot enumeration logs synchronous until the block service is online; then
 * switch to non-blocking console output to avoid console<->block IPC cycles. */
void usb_xhci_set_log_async(int on);

/* Control/interrupt transfer helpers used by the HID class driver. */
int usb_xhci_control(unsigned char addr, unsigned char request_type,
                     unsigned char request, unsigned short value,
                     unsigned short index, void *data, unsigned short len);
int usb_xhci_interrupt(usb_xhci_device_t *dev, unsigned char endpoint,
                       void *data, unsigned short len);
int usb_xhci_get_report_descriptor(usb_xhci_device_t *dev,
                                   unsigned char interface, unsigned char *buf,
                                   unsigned short len);
int usb_xhci_parse_report_descriptor(const unsigned char *desc,
                                     unsigned int len,
                                     usb_xhci_hid_report_info_t *out);
int usb_xhci_hid_set_idle(usb_xhci_device_t *dev, unsigned char interface,
                          unsigned char duration);
int usb_xhci_hid_set_protocol(usb_xhci_device_t *dev,
                              unsigned char interface, unsigned char protocol);

usb_xhci_device_t *usb_xhci_find_device(unsigned char addr);

/* Mass-storage block API (BOT/SCSI, 512-byte sectors). */
int usb_xhci_storage_count(void);
unsigned long long usb_xhci_storage_capacity(int index);
int usb_xhci_storage_read(int index, unsigned long long lba,
                          unsigned int count, unsigned char *buf);
int usb_xhci_storage_write(int index, unsigned long long lba,
                           unsigned int count, const unsigned char *buf);
int usb_xhci_storage_flush(int index);

/* HID class polling; events are delivered to the registered sink. */
void usb_xhci_hid_set_event_sink(oa_input_emit_fn sink, void *ctx);
void usb_xhci_hid_poll(void);
int usb_xhci_hid_keyboard_ready(void);
int usb_xhci_hid_mouse_ready(void);
void usb_xhci_hid_get_stats(unsigned long *polls, unsigned long *mouse_reports,
                            unsigned long *mouse_events,
                            unsigned long *keyboard_reports,
                            unsigned long *int_recovers);
void usb_xhci_hid_mouse_debug(unsigned long *ep, unsigned long *flags,
                              unsigned long *edeq, unsigned long *trb,
                              unsigned long *ctx);

#endif /* OA_USB_XHCI_SC8280XP_H */
