/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 */

#include "cap.h"

#define OA_CAP_CNODES 32

typedef struct {
    int used;
    int pid;
    int slots[OA_CAP_SLOTS]; /* node index + 1, 0 = free */
} oa_cnode_t;

static oa_cap_t g_caps[OA_CAP_MAX];
static oa_cnode_t g_cnodes[OA_CAP_CNODES];
static unsigned int g_cap_next = 1;

void cap_table_init(void) {
    for (int i = 0; i < OA_CAP_MAX; i++) {
        g_caps[i].used = 0;
        g_caps[i].revoked = 0;
    }
    for (int i = 0; i < OA_CAP_CNODES; i++) {
        g_cnodes[i].used = 0;
        g_cnodes[i].pid = 0;
        for (int s = 0; s < OA_CAP_SLOTS; s++) {
            g_cnodes[i].slots[s] = 0;
        }
    }
    g_cap_next = 1;
}

static oa_cnode_t *cnode_find(int pid) {
    if (pid <= 0) {
        return 0;
    }
    for (int i = 0; i < OA_CAP_CNODES; i++) {
        if (g_cnodes[i].used && g_cnodes[i].pid == pid) {
            return &g_cnodes[i];
        }
    }
    return 0;
}

static oa_cnode_t *cnode_get(int pid, int create) {
    oa_cnode_t *cnode = cnode_find(pid);
    if (cnode || !create) {
        return cnode;
    }
    for (int i = 0; i < OA_CAP_CNODES; i++) {
        if (!g_cnodes[i].used) {
            g_cnodes[i].used = 1;
            g_cnodes[i].pid = pid;
            for (int s = 0; s < OA_CAP_SLOTS; s++) {
                g_cnodes[i].slots[s] = 0;
            }
            return &g_cnodes[i];
        }
    }
    return 0;
}

static oa_cap_t *cap_find_slot(int pid, unsigned int slot) {
    if (pid <= 0 || slot == 0 || slot >= OA_CAP_SLOTS) {
        return 0;
    }
    oa_cnode_t *cnode = cnode_find(pid);
    if (!cnode) {
        return 0;
    }
    int index = cnode->slots[slot] - 1;
    if (index < 0 || index >= OA_CAP_MAX) {
        return 0;
    }
    oa_cap_t *node = &g_caps[index];
    if (!node->used || node->revoked || node->pid != pid ||
        node->slot != slot) {
        return 0;
    }
    return node;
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

static void cap_free_node(oa_cap_t *node) {
    if (!node || !node->used) {
        return;
    }
    int index = (int)(node - g_caps);
    oa_cnode_t *cnode = cnode_find(node->pid);
    if (cnode && node->slot > 0 && node->slot < OA_CAP_SLOTS &&
        cnode->slots[node->slot] == index + 1) {
        cnode->slots[node->slot] = 0;
    }
    node->revoked = 1;
    node->used = 0;
}

static void cap_revoke_children(unsigned int parent) {
    for (int i = 0; i < OA_CAP_MAX; i++) {
        oa_cap_t *node = &g_caps[i];
        if (node->used && node->parent == parent) {
            node->revoked = 1;
            cap_revoke_children(node->token);
            cap_free_node(node);
        }
    }
}

static int cap_alloc(int pid, unsigned int kind, unsigned int object,
                     unsigned int rights, unsigned int parent, int base,
                     unsigned int perms) {
    if (pid <= 0 || kind == 0 || rights == 0) {
        return -22;
    }
    oa_cnode_t *cnode = cnode_get(pid, 1);
    if (!cnode) {
        return -12;
    }
    unsigned int slot = 0;
    for (unsigned int s = 1; s < OA_CAP_SLOTS; s++) {
        if (cnode->slots[s] == 0) {
            slot = s;
            break;
        }
    }
    if (slot == 0) {
        return -12;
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
        node->slot = slot;
        node->pid = pid;
        node->kind = kind;
        node->object = object;
        node->rights = rights;
        node->perms = perms;
        node->parent = parent;
        node->revoked = 0;
        node->base = base;
        cnode->slots[slot] = i + 1;
        return (int)slot;
    }
    return -12;
}

int cap_grant(int pid, unsigned int kind, unsigned int object,
              unsigned int rights, unsigned int parent) {
    return cap_alloc(pid, kind, object, rights, parent, 0,
                     OA_CAP_PERM_GRANT | OA_CAP_PERM_REVOKE);
}

int cap_grant_base(int pid, unsigned int kind, unsigned int object,
                   unsigned int rights) {
    return cap_alloc(pid, kind, object, rights, 0, 1,
                     OA_CAP_PERM_GRANT | OA_CAP_PERM_REVOKE);
}

int cap_derive(int pid, unsigned int parent, unsigned int rights) {
    oa_cap_t *node = cap_find_slot(pid, parent);
    if (!node || rights == 0 || (node->rights & rights) != rights) {
        return -1;
    }
    return cap_alloc(pid, node->kind, node->object, rights, node->token, 0,
                     node->perms & OA_CAP_PERM_REVOKE);
}

int cap_transfer(int from_pid, int to_pid, unsigned int token,
                 unsigned int rights) {
    if (from_pid <= 0 || to_pid <= 0 || token == 0) {
        return -22;
    }
    oa_cap_t *node = cap_find_slot(from_pid, token);
    if (!node || node->revoked) {
        return -22;
    }
    if ((node->perms & OA_CAP_PERM_GRANT) == 0) {
        return -1;
    }
    unsigned int value = rights ? rights : node->rights;
    if (value == 0 || (value & ~node->rights) != 0) {
        return -1;
    }
    return cap_alloc(to_pid, node->kind, node->object, value, node->token, 0,
                     OA_CAP_PERM_REVOKE);
}

int cap_inspect(int pid, unsigned int token, unsigned int *kind,
                unsigned int *object, unsigned int *rights) {
    oa_cap_t *node = cap_find_slot(pid, token);
    if (!node) {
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
    oa_cap_t *node = cap_find_slot(pid, token);
    if (!node) {
        return -22;
    }
    if ((node->perms & OA_CAP_PERM_REVOKE) == 0) {
        return -1;
    }
    node->revoked = 1;
    cap_revoke_children(node->token);
    cap_free_node(node);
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
            cap_free_node(node);
        }
    }
    oa_cnode_t *cnode = cnode_find(pid);
    if (cnode) {
        int any = 0;
        for (int s = 1; s < OA_CAP_SLOTS; s++) {
            if (cnode->slots[s] != 0) {
                any = 1;
                break;
            }
        }
        if (!any) {
            cnode->used = 0;
            cnode->pid = 0;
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
            cap_free_node(node);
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
            cap_free_node(node);
        }
    }
    oa_cnode_t *cnode = cnode_find(pid);
    if (cnode) {
        cnode->used = 0;
        cnode->pid = 0;
        for (int s = 0; s < OA_CAP_SLOTS; s++) {
            cnode->slots[s] = 0;
        }
    }
    return 0;
}

int cap_inherit(int parent_pid, int child_pid) {
    if (parent_pid <= 0 || child_pid <= 0 || parent_pid == child_pid) {
        return -22;
    }
    oa_cnode_t *parent = cnode_find(parent_pid);
    if (!parent) {
        return 0;
    }
    for (int s = 1; s < OA_CAP_SLOTS; s++) {
        int index = parent->slots[s] - 1;
        if (index < 0 || index >= OA_CAP_MAX) {
            continue;
        }
        oa_cap_t *source = &g_caps[index];
        if (!source->used || source->revoked || source->pid != parent_pid) {
            continue;
        }
        oa_cnode_t *child = cnode_get(child_pid, 1);
        if (!child) {
            return -12;
        }
        int slot = -1;
        for (int i = 0; i < OA_CAP_MAX; i++) {
            if (!g_caps[i].used) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            return -12;
        }
        if (g_cap_next == 0) {
            g_cap_next = 1;
        }
        oa_cap_t *copy = &g_caps[slot];
        copy->used = 1;
        copy->token = g_cap_next++;
        copy->slot = (unsigned int)s;
        copy->pid = child_pid;
        copy->kind = source->kind;
        copy->object = source->object;
        copy->rights = source->rights;
        copy->perms = source->perms;
        copy->parent = source->token;
        copy->revoked = 0;
        copy->base = source->base;
        child->slots[s] = slot + 1;
    }
    return 0;
}

int cap_lookup(int pid, unsigned int kind, unsigned int object,
               unsigned int token, unsigned int *rights) {
    oa_cap_t *node = token == 0 ? cap_find_root(pid, kind, object)
                                : cap_find_slot(pid, token);
    if (!node || node->kind != kind || node->object != object) {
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

unsigned int cap_root_token(int pid, unsigned int kind, unsigned int object) {
    oa_cap_t *node = cap_find_root(pid, kind, object);
    return node ? node->slot : 0;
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
            return node->slot;
        }
    }
    return 0;
}

int cap_has(int pid, unsigned int kind, unsigned int object) {
    return cap_lookup_root(pid, kind, object, 0) == 0;
}
