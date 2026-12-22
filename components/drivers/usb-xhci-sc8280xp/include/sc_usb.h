/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP / MateBook E Go DWC3 xHCI host + USB device core.
 *
 * Ported from YiYiYa duck/modules/usb (sc8280xp.c, usb.c, hub.c, hid.c):
 * the controller register/TRB sequences, hub enumeration and BOT/SCSI mass
 * storage path are preserved, replacing the EwokOS kernel allocator/page
 * mapping/device registry with EL0 mk_dma_alloc()/mk_map_device() and static
 * pools.
 */

#ifndef OA_SC_USB_H
#define OA_SC_USB_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char i8;
typedef unsigned long long u64;

#define SC_USB_MAX_DEVICES 16
#define SC_USB_MAX_ENDPOINTS 16
#define SC_USB_MAX_INTERFACES 8
#define SC_USB_MAX_STORAGE 2

#define SC_USB_HC0_BASE 0x0A600000ULL
#define SC_USB_HC1_BASE 0x0A800000ULL
#define SC_USB_HC2_BASE 0x0A400000ULL

#define SC_USB_HC0_BIT (1u << 0)
#define SC_USB_HC1_BIT (1u << 1)
#define SC_USB_HC2_BIT (1u << 2)

#define SC_USB_SPEED_LOW 0u
#define SC_USB_SPEED_FULL 1u
#define SC_USB_SPEED_HIGH 2u

#define SC_USB_EP_CONTROL 0u
#define SC_USB_EP_BULK 2u
#define SC_USB_EP_INTERRUPT 3u

typedef struct sc_usb_endpoint {
    u8 length;
    u8 type;
    u8 address;
    u8 attributes;
    u16 max_packet_size;
    u8 interval;
    u8 refresh;
    u8 synch_address;
} sc_usb_endpoint_t;

typedef struct sc_usb_interface {
    u8 number;
    u8 interface_class;
    u8 interface_subclass;
    u8 interface_protocol;
    u8 ep_in;
    u16 ep_in_mps;
} sc_usb_interface_t;

typedef struct sc_usb_device {
    u8 address;
    u8 speed;
    u8 port;
    u8 used;
    struct sc_usb_device *parent;
    u16 vendor;
    u16 product;
    u8 class;
    u8 subclass;
    u8 protocol;
    u8 maxchild;
    u8 config;
    u8 num_endpoints;
    u8 ep0_mps;
    sc_usb_endpoint_t ep[SC_USB_MAX_ENDPOINTS];
    u8 num_interfaces;
    sc_usb_interface_t intf[SC_USB_MAX_INTERFACES];
    struct sc_usb_device *next;
    void *hc;
} sc_usb_device_t;

typedef struct sc_usb_hid_interface {
    sc_usb_device_t *dev;
    u8 interface;
    u8 subclass;
    u8 protocol;
    u8 ep_in;
    u16 ep_in_mps;
} sc_usb_hid_interface_t;

typedef struct sc_usb_hid_report_info {
    u8 report_id;
    u16 report_size;
    u8 usage_page;
    u8 usage;
} sc_usb_hid_report_info_t;

typedef struct sc_usb_input_event {
    u32 type; /* 1 key, 2 mouse, 3 touch */
    u32 code;
    int value;
    int x;
    int y;
    int wheel;
} sc_usb_input_event_t;

#define SC_INPUT_EVENT_KEY 1u
#define SC_INPUT_EVENT_MOUSE 2u
#define SC_INPUT_EVENT_TOUCH 3u

/* controller_mask: SC_USB_HC0_BIT / SC_USB_HC1_BIT / SC_USB_HC2_BIT */
int sc_usb_init(unsigned int controller_mask);
int sc_usb_ready(void);
void sc_usb_poll(void);

/* Transfer helpers used by the HID/touch input layer. */
int sc_usb_control(u8 addr, u8 request_type, u8 request, u16 value,
                   u16 index, void *data, u16 len);
int sc_usb_interrupt(sc_usb_device_t *dev, u8 endpoint, void *data, u16 len);
int sc_usb_get_report_descriptor(sc_usb_device_t *dev, u8 interface,
                                 u8 *buf, u16 len);
int sc_usb_parse_report_descriptor(const u8 *desc, u32 len,
                                   sc_usb_hid_report_info_t *out);
int sc_usb_hid_set_idle(sc_usb_device_t *dev, u8 interface, u8 duration);
int sc_usb_hid_set_protocol(sc_usb_device_t *dev, u8 interface, u8 protocol);

sc_usb_device_t *sc_usb_find_device(u8 addr);
void *sc_alloc(unsigned long size);
void *sc_memset(void *dst, int c, unsigned long n);
void *sc_memcpy(void *dst, const void *src, unsigned long n);
void sc_log(const char *fmt, ...);

/* Mass-storage block API (BOT/SCSI, 512-byte sectors). */
int sc_usb_storage_count(void);
unsigned long long sc_usb_storage_capacity(int index);
int sc_usb_storage_read(int index, unsigned long long lba, unsigned int count,
                        unsigned char *buf);
int sc_usb_storage_write(int index, unsigned long long lba,
                         unsigned int count, const unsigned char *buf);
int sc_usb_storage_flush(int index);

/* HID polling/event queue (used by the combined USB service). */
void sc_usb_hid_poll(void);
int sc_usb_hid_read_event(sc_usb_input_event_t *out);
int sc_usb_input_push_event(u32 type, u32 code, int value, int x, int y,
                            int wheel);
int sc_usb_hid_pending(void);
int sc_usb_hid_keyboard_ready(void);
int sc_usb_hid_mouse_ready(void);
int sc_usb_hid_poll_ready(void);
void sc_usb_hid_attach(const sc_usb_hid_interface_t *info);

#endif /* OA_SC_USB_H */
