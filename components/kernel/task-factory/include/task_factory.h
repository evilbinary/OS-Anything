/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 *
 * task-factory.v1 provider interface.
 */

#ifndef OA_TASK_FACTORY_H
#define OA_TASK_FACTORY_H

int task_spawn_image(const char *name);
int task_spawn_image_uid(const char *name, int uid);
int task_spawn_elf(const unsigned char *elf, unsigned long size,
                   const char *name, const char *const *argv, int argc);
int task_image_lookup(const char *name, const unsigned char **elf,
                      unsigned long *size);
int task_kill(int pid);
void task_factory_set_boot_uart(unsigned long pa, unsigned long va,
                                unsigned long size, unsigned int irq);

#endif
