/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * bluetooth.v1 public ABI for HCI controllers.
 */

#ifndef OA_BLUETOOTH_H
#define OA_BLUETOOTH_H

#define BT_BDADDR_LEN 6
#define BT_EVENT_MAX 257

typedef struct bt_status {
    unsigned int ready;
    unsigned int board;
    unsigned int product;
    unsigned int soc;
    unsigned int rom;
    unsigned int patch;
    unsigned int commands;
    unsigned int events;
    unsigned char address[BT_BDADDR_LEN];
    char firmware[32];
    char nvm[32];
    char last_error[48];
} bt_status_t;

/* Open the transport, load UART firmware/NVM and finish with HCI Reset.
 * Returns 0 when the controller is ready. */
int bt_init(void);

/* Snapshot driver and controller identification. */
int bt_get_status(bt_status_t *out);

/* Send one raw HCI command and wait for Command Complete (3 s timeout).
 * On success returns the event byte count copied to event (0 if caller
 * buffer is too small) and stores the full Command Complete event there. */
int bt_command(unsigned short opcode, const unsigned char *params,
               unsigned int length, unsigned char *event, unsigned int cap);

/* Read a command/ACL event generator output without blocking.  Returns the
 * event length, 0 when no event is pending, or a negative error. */
int bt_read_event(unsigned char *event, unsigned int cap);

/* Toggle BT_EN only (never the shared radio rail). */
int bt_reset(unsigned int enable);

#endif /* OA_BLUETOOTH_H */
