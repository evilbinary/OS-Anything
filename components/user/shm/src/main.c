/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 */

#include "mk.h"

#define SHM_PAGES 2
#define SHM_MAGIC 0x53484D31UL
#define SHM_PEER 0x50454552UL
#define SHM_PAGE2 0x50414732UL

int main(void) {
    long nid = mk_notify_create(MK_NOTIFY_RIGHT_SIGNAL | MK_NOTIFY_RIGHT_WAIT);
    if (nid <= 0) {
        mk_console_puts("[shm] notify create failed\n");
        mk_exit(1);
        return 1;
    }
    long id = mk_shm_create(SHM_PAGES * 4096, MK_SHM_READ | MK_SHM_WRITE);
    if (id <= 0) {
        mk_console_puts("[shm] create failed\n");
        mk_exit(1);
        return 1;
    }
    long mapped = mk_shm_map(id, 0, MK_SHM_READ | MK_SHM_WRITE);
    if (mapped <= 0) {
        mk_console_puts("[shm] map failed\n");
        mk_exit(1);
        return 1;
    }
    unsigned long shm_va = (unsigned long)mapped;
    volatile unsigned long *page =
        (volatile unsigned long *)(unsigned long)shm_va;
    page[0] = SHM_MAGIC;
    page[1] = 0;
    page[2] = 0;
    page[512] = 0;

    long pid = mk_spawn("shm-peer");
    if (pid <= 0) {
        mk_console_puts("[shm] spawn failed\n");
        (void)mk_shm_unmap(id, shm_va);
        (void)mk_shm_destroy(id);
        (void)mk_notify_destroy(nid);
        mk_exit(1);
        return 1;
    }
    if (mk_shm_grant((int)pid, id, MK_SHM_READ | MK_SHM_WRITE) < 0) {
        mk_console_puts("[shm] grant failed\n");
        (void)mk_shm_unmap(id, shm_va);
        (void)mk_shm_destroy(id);
        (void)mk_notify_destroy(nid);
        mk_exit(1);
        return 1;
    }
    if (mk_notify_grant((int)pid, nid, MK_NOTIFY_RIGHT_SIGNAL) < 0) {
        mk_console_puts("[shm] notify grant failed\n");
        (void)mk_shm_unmap(id, shm_va);
        (void)mk_shm_destroy(id);
        (void)mk_notify_destroy(nid);
        mk_exit(1);
        return 1;
    }

    long bits = mk_notify_wait(nid, 1UL);
    if (bits != 1L) {
        mk_console_puts("[shm] notify failed\n");
    } else {
        mk_console_puts("[shm] notify ok\n");
    }
    if (page[1] == SHM_PEER && page[512] == SHM_PAGE2) {
        mk_console_puts("[shm] peer ok cpu=");
        mk_print_u(page[2]);
        mk_console_puts("\n");
        mk_console_puts("[shm] page2 ok\n");
    } else {
        mk_console_puts("[shm] peer bad\n");
    }

    long rc = mk_shm_revoke(id);
    mk_console_puts(rc == 0 ? "[shm] revoke ok\n"
                            : "[shm] revoke failed\n");
    rc = mk_shm_map(id, 0, MK_SHM_READ | MK_SHM_WRITE);
    mk_console_puts(rc < 0 ? "[shm] remap denied\n"
                           : "[shm] remap allowed\n");
    (void)mk_shm_destroy(id);
    (void)mk_notify_destroy(nid);
    mk_exit(0);
    return 0;
}
