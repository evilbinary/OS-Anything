/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * Unified kernel capability table.  Object-specific components keep only
 * object state; rights, derivation and recursive revocation live here.
 * Each process has a small CNode slot table; public handles are slot numbers.
 */

#ifndef OA_CAP_H
#define OA_CAP_H

#define OA_CAP_OBJ_ENDPOINT 1U
#define OA_CAP_OBJ_IRQ 2U
#define OA_CAP_OBJ_SHM 3U
#define OA_CAP_OBJ_DEVICE 4U
#define OA_CAP_OBJ_NOTIFY 5U
#define OA_CAP_MAX 128
#define OA_CAP_SLOTS 32

#define OA_CAP_PERM_GRANT (1U << 0)
#define OA_CAP_PERM_REVOKE (1U << 1)

typedef struct oa_cap {
    int used;
    unsigned int token;   /* internal unique node id */
    unsigned int slot;    /* public slot in owner's CNode */
    int pid;
    unsigned int kind;
    unsigned int object;
    unsigned int rights;
    unsigned int perms;
    unsigned int parent;  /* parent node internal token */
    int revoked;
    int base;
} oa_cap_t;

void cap_table_init(void);
int cap_grant(int pid, unsigned int kind, unsigned int object,
               unsigned int rights, unsigned int parent);
int cap_grant_base(int pid, unsigned int kind, unsigned int object,
                    unsigned int rights);
int cap_derive(int pid, unsigned int parent, unsigned int rights);
int cap_transfer(int from_pid, int to_pid, unsigned int token, unsigned int rights);
int cap_inspect(int pid, unsigned int token, unsigned int *kind, unsigned int *object, unsigned int *rights);
int cap_revoke_token(int pid, unsigned int token);
int cap_revoke(int pid, unsigned int kind, unsigned int object);
int cap_revoke_object(unsigned int kind, unsigned int object);
int cap_release(int pid);
int cap_inherit(int parent_pid, int child_pid);
int cap_lookup(int pid, unsigned int kind, unsigned int object,
                unsigned int token, unsigned int *rights);
int cap_lookup_root(int pid, unsigned int kind, unsigned int object,
                     unsigned int *rights);
unsigned int cap_root_token(int pid, unsigned int kind, unsigned int object);
unsigned int cap_rights_any(int pid, unsigned int kind, unsigned int object);
unsigned int cap_token_any(int pid, unsigned int kind, unsigned int object);
int cap_has(int pid, unsigned int kind, unsigned int object);

#endif
