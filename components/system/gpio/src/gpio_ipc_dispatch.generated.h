/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from gpio.ipc; do not edit.
 */

#ifndef OA_GPIO_IPC_DISPATCH_GENERATED_H
#define OA_GPIO_IPC_DISPATCH_GENERATED_H

static const gpio_ipc_op_t g_gpio_ipc_dispatch[] = {
    {GPIO_IPC_OP_CONFIG, op_config},
    {GPIO_IPC_OP_PULL, op_pull},
    {GPIO_IPC_OP_OUTPUT, op_output},
    {GPIO_IPC_OP_INPUT, op_input},
};

#define GPIO_IPC_DISPATCH_COUNT \
    (sizeof(g_gpio_ipc_dispatch) / sizeof(g_gpio_ipc_dispatch[0]))

#endif /* OA_GPIO_IPC_DISPATCH_GENERATED_H */
