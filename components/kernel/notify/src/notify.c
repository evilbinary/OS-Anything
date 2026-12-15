/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 */

#include "notify.h"
#include "cap.h"
#include "process.h"
#include "string.h"

#define OA_NOTIFY_MAX 16
#define OA_NOTIFY_WAITERS 32

typedef struct {
    int used;
    int owner;
    unsigned long bits;
} notify_obj_t;

typedef struct {
    int used;
    int pid;
    int id;
    unsigned long mask;
} notify_waiter_t;

static notify_obj_t g_notifies[OA_NOTIFY_MAX];
static notify_waiter_t g_waiters[OA_NOTIFY_WAITERS];
static void (*g_wake_hook)(int pid);

void notify_init(void) {
    memset(g_notifies, 0, sizeof(g_notifies));
    memset(g_waiters, 0, sizeof(g_waiters));
    g_wake_hook = 0;
}

void notify_set_wake_hook(void (*fn)(int pid)) {
    g_wake_hook = fn;
}

static notify_obj_t *notify_lookup(long id) {
    if (id <= 0 || id > OA_NOTIFY_MAX) {
        return 0;
    }
    notify_obj_t *obj = &g_notifies[id - 1];
    return obj->used ? obj : 0;
}

static unsigned int notify_rights(int pid, long id) {
    return cap_rights_any(pid, OA_CAP_OBJ_NOTIFY, (unsigned int)id);
}

static void notify_wake_pid(int pid, unsigned long value) {
    unsigned long *frame = (unsigned long *)process_frame(pid);
    if (frame) {
        frame[0] = value;
    }
    if (process_is_blocked(pid)) {
        process_wake(pid);
        if (g_wake_hook) {
            g_wake_hook(pid);
        }
    }
}

static void notify_wake_all(long id, unsigned long value) {
    for (int i = 0; i < OA_NOTIFY_WAITERS; i++) {
        notify_waiter_t *w = &g_waiters[i];
        if (w->used && w->id == (int)id) {
            int pid = w->pid;
            w->used = 0;
            notify_wake_pid(pid, value);
        }
    }
}

int notify_create(int pid, unsigned int rights) {
    if (pid <= 0) {
        return -22;
    }
    unsigned int value = rights ? rights : OA_NOTIFY_RIGHTS;
    if ((value & ~OA_NOTIFY_RIGHTS) != 0 || value == 0) {
        return -22;
    }
    for (int i = 0; i < OA_NOTIFY_MAX; i++) {
        notify_obj_t *obj = &g_notifies[i];
        if (obj->used) {
            continue;
        }
        int token = cap_grant_base(pid, OA_CAP_OBJ_NOTIFY,
                                   (unsigned int)(i + 1), value);
        if (token < 0) {
            return token;
        }
        memset(obj, 0, sizeof(*obj));
        obj->used = 1;
        obj->owner = pid;
        return i + 1;
    }
    return -12;
}

int notify_grant(int pid, int target, long id, unsigned int rights) {
    notify_obj_t *obj = notify_lookup(id);
    if (pid <= 0 || target <= 0 || !obj) {
        return -22;
    }
    unsigned int have = notify_rights(pid, id);
    unsigned int value = rights ? rights : have;
    if (have == 0 || (value & ~have) != 0 || (value & ~OA_NOTIFY_RIGHTS) != 0 ||
        value == 0) {
        return -1;
    }
    unsigned int slot = cap_token_any(pid, OA_CAP_OBJ_NOTIFY,
                                      (unsigned int)id);
    if (slot == 0) {
        return -1;
    }
    int token = cap_transfer(pid, target, slot, value);
    return token < 0 ? token : 0;
}

int notify_signal_mode(int pid, long id, unsigned long bits,
                       unsigned int mode) {
    notify_obj_t *obj = notify_lookup(id);
    if (pid <= 0 || !obj || bits == 0 ||
        (mode != OA_NOTIFY_SIGNAL_WAKE_ALL &&
         mode != OA_NOTIFY_SIGNAL_WAKE_ONE)) {
        return -22;
    }
    if ((notify_rights(pid, id) & OA_NOTIFY_RIGHT_SIGNAL) == 0) {
        return -1;
    }
    obj->bits |= bits;
    if (mode == OA_NOTIFY_SIGNAL_WAKE_ONE) {
        for (int i = 0; i < OA_NOTIFY_WAITERS; i++) {
            notify_waiter_t *w = &g_waiters[i];
            if (!w->used || w->id != (int)id) {
                continue;
            }
            unsigned long ready = obj->bits & w->mask;
            if (ready == 0) {
                continue;
            }
            obj->bits &= ~ready;
            int wpid = w->pid;
            w->used = 0;
            notify_wake_pid(wpid, ready);
            return 0;
        }
        return 0;
    }
    unsigned long consumed = 0;
    int woke = 0;
    for (int i = 0; i < OA_NOTIFY_WAITERS; i++) {
        notify_waiter_t *w = &g_waiters[i];
        if (!w->used || w->id != (int)id) {
            continue;
        }
        unsigned long ready = obj->bits & w->mask;
        if (ready == 0) {
            continue;
        }
        consumed |= ready;
        int wpid = w->pid;
        w->used = 0;
        notify_wake_pid(wpid, ready);
        woke = 1;
    }
    if (woke) {
        obj->bits &= ~consumed;
    }
    return 0;
}

int notify_signal(int pid, long id, unsigned long bits) {
    return notify_signal_mode(pid, id, bits, OA_NOTIFY_SIGNAL_WAKE_ALL);
}

long notify_wait_try(int pid, long id, unsigned long mask) {
    notify_obj_t *obj = notify_lookup(id);
    if (pid <= 0 || !obj || mask == 0) {
        return -22;
    }
    if ((notify_rights(pid, id) & OA_NOTIFY_RIGHT_WAIT) == 0) {
        return -1;
    }
    unsigned long ready = obj->bits & mask;
    if (ready == 0) {
        return -11;
    }
    obj->bits &= ~ready;
    return (long)ready;
}

int notify_wait_register(int pid, long id, unsigned long mask) {
    notify_obj_t *obj = notify_lookup(id);
    if (pid <= 0 || !obj || mask == 0) {
        return -22;
    }
    if ((notify_rights(pid, id) & OA_NOTIFY_RIGHT_WAIT) == 0) {
        return -1;
    }
    for (int i = 0; i < OA_NOTIFY_WAITERS; i++) {
        notify_waiter_t *w = &g_waiters[i];
        if (w->used && w->pid == pid && w->id == (int)id) {
            w->mask = mask;
            return 0;
        }
    }
    for (int i = 0; i < OA_NOTIFY_WAITERS; i++) {
        notify_waiter_t *w = &g_waiters[i];
        if (!w->used) {
            w->used = 1;
            w->pid = pid;
            w->id = (int)id;
            w->mask = mask;
            return 0;
        }
    }
    return -12;
}

int notify_revoke(int pid, long id) {
    notify_obj_t *obj = notify_lookup(id);
    if (pid <= 0 || !obj) {
        return -22;
    }
    if (obj->owner != pid) {
        return -1;
    }
    int rc = cap_revoke_object(OA_CAP_OBJ_NOTIFY, (unsigned int)id);
    notify_wake_all(id, (unsigned long)-32);
    return rc;
}

int notify_destroy(int pid, long id) {
    notify_obj_t *obj = notify_lookup(id);
    if (pid <= 0 || !obj) {
        return -22;
    }
    if (obj->owner != pid) {
        return -1;
    }
    (void)cap_revoke_object(OA_CAP_OBJ_NOTIFY, (unsigned int)id);
    notify_wake_all(id, (unsigned long)-32);
    memset(obj, 0, sizeof(*obj));
    return 0;
}

void notify_release(int pid) {
    if (pid <= 0) {
        return;
    }
    for (int i = 0; i < OA_NOTIFY_WAITERS; i++) {
        notify_waiter_t *w = &g_waiters[i];
        if (w->used && w->pid == pid) {
            w->used = 0;
        }
    }
    for (int i = 0; i < OA_NOTIFY_MAX; i++) {
        notify_obj_t *obj = &g_notifies[i];
        if (!obj->used) {
            continue;
        }
        if (obj->owner == pid) {
            int id = i + 1;
            (void)cap_revoke_object(OA_CAP_OBJ_NOTIFY, (unsigned int)id);
            notify_wake_all(id, (unsigned long)-32);
            memset(obj, 0, sizeof(*obj));
        }
    }
}
