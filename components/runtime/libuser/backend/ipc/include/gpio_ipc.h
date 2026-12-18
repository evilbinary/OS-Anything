/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * gpio.v1 IPC wire constants.  Callers use the function-call API in gpio.h;
 * gpio.c dispatches either to a direct driver ops table or to these IPC ops.
 */

#ifndef OA_GPIO_IPC_H
#define OA_GPIO_IPC_H

#define GPIO_IPC_OP_CONFIG 1
#define GPIO_IPC_OP_PULL 2
#define GPIO_IPC_OP_OUTPUT 3
#define GPIO_IPC_OP_INPUT 4

#define GPIO_IPC_INVALID (-22)

#endif /* OA_GPIO_IPC_H */
