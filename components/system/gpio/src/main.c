/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * EL0 gpio service.  It links the gpio.v1 user driver (gpio-rp1) directly,
 * owns the gpio endpoint and answers IPC requests for pin configuration,
 * pull, output and input.  No gpio-specific syscalls are used: the RP1
 * register window comes from the app MMIO resource mapping.
 */

#include "gpio.h"
#include "gpio_ipc.h"
#include "libuser.h"
#include "mk.h"
#include "gpio_ipc_wire.generated.h"

static void op_config(mk_msg_t *msg) {
    gpio_config((unsigned int)msg->words[0], (unsigned int)msg->words[1],
                (unsigned int)msg->words[2]);
    msg->code = 0;
}

static void op_pull(mk_msg_t *msg) {
    gpio_pull((unsigned int)msg->words[0], (unsigned int)msg->words[1],
              (unsigned int)msg->words[2]);
    msg->code = 0;
}

static void op_output(mk_msg_t *msg) {
    gpio_output((unsigned int)msg->words[0], (unsigned int)msg->words[1],
                (unsigned int)msg->words[2]);
    msg->code = 0;
}

static void op_input(mk_msg_t *msg) {
    msg->words[0] = gpio_input((unsigned int)msg->words[0],
                               (unsigned int)msg->words[1]);
    msg->code = 0;
}

typedef struct {
    unsigned int op;
    void (*fn)(mk_msg_t *msg);
} gpio_ipc_op_t;

#include "gpio_ipc_dispatch.generated.h"

static void handle_request(mk_msg_t *msg) {
    msg->code = 0;
    for (unsigned int i = 0; i < GPIO_IPC_DISPATCH_COUNT; i++) {
        if (g_gpio_ipc_dispatch[i].op == (unsigned int)msg->label) {
            g_gpio_ipc_dispatch[i].fn(msg);
            return;
        }
    }
    msg->code = GPIO_IPC_INVALID;
}

int main(void) {
    char line[96];
    unsigned int pin14 = gpio_input(0, 14);
    unsigned int pin15 = gpio_input(0, 15);
    oa_snprintf(line, sizeof(line),
                "[gpio] rp1 online pins 0-53 (gpio14=%u gpio15=%u)\n", pin14,
                pin15);
    mk_console_puts(line);
    if (mk_service_register("gpio", 1, MK_EP_GPIO) != 0) {
        mk_console_puts("[gpio] service register failed\n");
    }
    for (;;) {
        mk_msg_t msg;
        if (mk_ipc_recv(MK_EP_GPIO, &msg) < 0) {
            break;
        }
        handle_request(&msg);
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
