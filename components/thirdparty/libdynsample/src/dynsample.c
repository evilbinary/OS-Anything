/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Shared-object test fixture: has RELATIVE relocations (function pointer
 * table and init_array), an imported libc symbol (strlen) resolved through
 * the main executable's .dynsym, exported data/functions and a constructor.
 */

extern unsigned long strlen(const char *s);
extern int dyn_dep_value(void);
extern int dyn_tls_bump(void);
extern int dyn_tls_get(void);

int dyn_global = 40;

typedef int (*dyn_op_t)(int, int);

static int dyn_op_add(int a, int b) {
    return a + b;
}

static int dyn_op_mul(int a, int b) {
    return a * b;
}

static dyn_op_t const dyn_ops[2] = {
    dyn_op_add,
    dyn_op_mul,
};

static int dyn_ctor_state;

static void dyn_ctor(void) {
    dyn_ctor_state = 1;
}

__attribute__((section(".init_array"), used))
static void (*const dyn_ctor_entry)(void) = dyn_ctor;

int dyn_compute(int op, int a, int b) {
    if (op < 0 || op > 1) {
        return -1;
    }
    return dyn_ops[op](a, b) + dyn_global;
}

int dyn_strlen(const char *s) {
    return (int)strlen(s);
}

int dyn_ctor_ok(void) {
    return dyn_ctor_state;
}

int dyn_need_dep(void) {
    return dyn_dep_value();
}

int dyn_use_tls(void) {
    int next = dyn_tls_bump();
    int now = dyn_tls_get();
    return next == now ? 1 : 0;
}
