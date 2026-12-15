/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 */

#include "cap.h"

static oa_cap_t g_caps[OA_CAP_MAX];
static unsigned int g_cap_next = 1;

void cap_table_init(void) {
    for (int i = 0; i < OA_CAP_MAX; i++) {
        g_caps[i].used = 0;
        g_caps[i].revoked = 0;
    }
    g_cap_next = 1;
}

static oa_cap_t *cap_find(int pid, unsigned int token) {
    if (pid <= 0 || token == 0) {
        return 0;
    }
    for (int i = 0; i < OA_CAP_MAX; i++) {
        oa_cap_t *node = &g_caps[i];
        if (node->used && node->token == token && node->pid == pid) {
            return node;
        }
    }
    return 0;
}

static oa_cap_t *cap_find_root(int pid, unsigned int kind,
                                 unsigned int object) {
    if (pid <= 0) {
        return 0;
    }
    for (int i = 0; i < OA_CAP_MAX; i++) {
        oa_cap_t *node = &g_caps[i];
        if (node->used && !node->revoked && node->base &&
            node->pid == pid && node->kind == kind &&
            node->object == object) {
            return node;
        }
    }
    return 0;
}

static void cap_revoke_children(unsigned int parent) {
    for (int i = 0; i < OA_CAP_MAX; i++) {
        oa_cap_t *node = &g_caps[i];
        if (node->used && node->parent == parent) {
            node->revoked = 1;
            cap_revoke_children(node->token);
            node->used = 0;
        }
    }
}

static int cap_alloc(int pid, unsigned int kind, unsigned int object,
                      unsigned int rights, unsigned int parent, int base) {
    if (pid <= 0 || kind == 0 || rights == 0) {
        return -22;
    }
    for (int i = 0; i < OA_CAP_MAX; i++) {
        oa_cap_t *node = &g_caps[i];
        if (node->used) {
            continue;
        }
        if (g_cap_next == 0) {
            g_cap_next = 1;
        }
        node->used = 1;
        node->token = g_cap_next++;
        node->pid = pid;
        node->kind = kind;
        node->object = object;
        node->rights = rights;
        node->parent = parent;
        node->revoked = 0;
        node->base = base;
        return (int)node->token;
    }
    return -12;
}

int cap_grant(int pid, unsigned int kind, unsigned int object,
               unsigned int rights, unsigned int parent) {
    return cap_alloc(pid, kind, object, rights, parent, 0);
}

int cap_grant_base(int pid, unsigned int kind, unsigned int object,
                    unsigned int rights) {
    return cap_alloc(pid, kind, object, rights, 0, 1);
}

int cap_derive(int pid, unsigned int parent, unsigned int rights) {
    oa_cap_t *node = cap_find(pid, parent);
    if (!node || node->revoked || rights == 0 ||
        (node->rights & rights) != rights) {
        return -1;
    }
    return cap_alloc(pid, node->kind, node->object, rights, parent, 0);
}

int cap_transfer(int from_pid, int to_pid, unsigned int token,
                 unsigned int rights) {
    if (from_pid <= 0 || to_pid <= 0 || token == 0) {
        return -22;
    }
    oa_cap_t *node = cap_find(from_pid, token);
    if (!node || node->revoked) {
        return -22;
    }
    unsigned int value = rights ? rights : node->rights;
    if (value == 0 || (value & ~node->rights) != 0) {
        return -1;
    }
    return cap_alloc(to_pid, node->kind, node->object, value, token, 0);
}

int cap_inspect(int pid, unsigned int token, unsigned int *kind,
                unsigned int *object, unsigned int *rights) {
    oa_cap_t *node = cap_find(pid, token);
    if (!node || node->revoked) {
        return -22;
    }
    if (kind) {
        *kind = node->kind;
    }
    if (object) {
        *object = node->object;
    }
    if (rights) {
        *rights = node->rights;
    }
    return 0;
}

int cap_revoke_token(int pid, unsigned int token) {
    oa_cap_t *node = cap_find(pid, token);
    if (!node) {
        return -22;
    }
    node->revoked = 1;
    cap_revoke_children(node->token);
    node->used = 0;
    return 0;
}

int cap_revoke(int pid, unsigned int kind, unsigned int object) {
    if (pid <= 0) {
        return -22;
    }
    for (int i = 0; i < OA_CAP_MAX; i++) {
        oa_cap_t *node = &g_caps[i];
        if (node->used && node->pid == pid && node->kind == kind &&
            node->object == object) {
            node->revoked = 1;
            cap_revoke_children(node->token);
            node->used = 0;
        }
    }
    return 0;
}

int cap_revoke_object(unsigned int kind, unsigned int object) {
    for (int i = 0; i < OA_CAP_MAX; i++) {
        oa_cap_t *node = &g_caps[i];
        if (node->used && node->kind == kind && node->object == object) {
            node->revoked = 1;
            cap_revoke_children(node->token);
            node->used = 0;
        }
    }
    return 0;
}

int cap_release(int pid) {
    if (pid <= 0) {
        return -22;
    }
    for (int i = 0; i < OA_CAP_MAX; i++) {
        oa_cap_t *node = &g_caps[i];
        if (node->used && node->pid == pid) {
            node->revoked = 1;
            cap_revoke_children(node->token);
            node->used = 0;
        }
    }
    return 0;
}

int cap_lookup(int pid, unsigned int kind, unsigned int object,
                unsigned int token, unsigned int *rights) {
    oa_cap_t *node = token == 0 ? cap_find_root(pid, kind, object)
                                 : cap_find(pid, token);
    if (!node || node->revoked || node->kind != kind ||
        node->object != object) {
        return -22;
    }
    if (rights) {
        *rights = node->rights;
    }
    return 0;
}

int cap_lookup_root(int pid, unsigned int kind, unsigned int object,
                     unsigned int *rights) {
    return cap_lookup(pid, kind, object, 0, rights);
}

unsigned int cap_root_token(int pid, unsigned int kind,
                             unsigned int object) {
    oa_cap_t *node = cap_find_root(pid, kind, object);
    return node ? node->token : 0;
}

unsigned int cap_rights_any(int pid, unsigned int kind,
                             unsigned int object) {
    unsigned int rights = 0;
    if (pid <= 0) {
        return 0;
    }
    for (int i = 0; i < OA_CAP_MAX; i++) {
        oa_cap_t *node = &g_caps[i];
        if (node->used && !node->revoked && node->pid == pid &&
            node->kind == kind && node->object == object) {
            rights |= node->rights;
        }
    }
    return rights;
}

unsigned int cap_token_any(int pid, unsigned int kind,
                            unsigned int object) {
    if (pid <= 0) {
        return 0;
    }
    for (int i = 0; i < OA_CAP_MAX; i++) {
        oa_cap_t *node = &g_caps[i];
        if (node->used && !node->revoked && node->pid == pid &&
            node->kind == kind && node->object == object) {
            return node->token;
        }
    }
    return 0;
}

int cap_has(int pid, unsigned int kind, unsigned int object) {
    return cap_lookup_root(pid, kind, object, 0) == 0;
}
