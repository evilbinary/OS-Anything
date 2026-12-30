/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    printf("[dynlib-test] start\n");

    void *handle = dlopen("/bin/libdynsample.so", RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        char *err = dlerror();
        printf("[dynlib-test] dlopen fail: %s\n", err ? err : "?");
        return 1;
    }
    printf("[dynlib-test] dlopen ok\n");

    typedef int (*compute_fn_t)(int, int, int);
    typedef int (*strlen_fn_t)(const char *);
    typedef int (*ctor_fn_t)(void);
    compute_fn_t compute = (compute_fn_t)dlsym(handle, "dyn_compute");
    strlen_fn_t dyn_strlen = (strlen_fn_t)dlsym(handle, "dyn_strlen");
    ctor_fn_t ctor_ok = (ctor_fn_t)dlsym(handle, "dyn_ctor_ok");
    int *dyn_global = (int *)dlsym(handle, "dyn_global");
    ctor_fn_t need_dep = (ctor_fn_t)dlsym(handle, "dyn_need_dep");
    ctor_fn_t use_tls = (ctor_fn_t)dlsym(handle, "dyn_use_tls");
    if (!compute || !dyn_strlen || !ctor_ok || !dyn_global ||
        !need_dep || !use_tls) {
        char *err = dlerror();
        printf("[dynlib-test] dlsym fail: %s\n", err ? err : "?");
        dlclose(handle);
        return 1;
    }
    int compute_ok = compute(0, 20, 22) == 82 && compute(1, 6, 7) == 82;
    int external_ok = dyn_strlen("dynamic") == 7;
    int ctor_state = ctor_ok();
    int global_ok = *dyn_global == 40;
    int dep_ok = need_dep() == 100;
    int tls_ok = use_tls() == 1 && use_tls() == 1;
    printf("[dynlib-test] compute %s\n", compute_ok ? "ok" : "fail");
    printf("[dynlib-test] external %s\n", external_ok ? "ok" : "fail");
    printf("[dynlib-test] ctor %s\n", ctor_state == 1 ? "ok" : "fail");
    printf("[dynlib-test] data %s\n", global_ok ? "ok" : "fail");
    printf("[dynlib-test] dep %s\n", dep_ok ? "ok" : "fail");
    printf("[dynlib-test] tls %s\n", tls_ok ? "ok" : "fail");

    void *missing = dlsym(handle, "no_such_symbol");
    char *err = dlerror();
    printf("[dynlib-test] dlerror %s\n",
           (!missing && err && strstr(err, "no_such_symbol")) ? "ok" : "fail");

    void *bad = dlopen("/bin/no-such-lib.so", RTLD_NOW);
    char *bad_err = dlerror();
    printf("[dynlib-test] badopen %s\n",
           (!bad && bad_err) ? "ok" : "fail");

    int close_ok = dlclose(handle) == 0;
    printf("[dynlib-test] close %s\n", close_ok ? "ok" : "fail");

    int all = compute_ok && external_ok && ctor_state == 1 && global_ok &&
              dep_ok && tls_ok && close_ok && !missing && err && !bad &&
              bad_err;
    printf("[dynlib-test] %s\n", all ? "ok" : "fail");
    return all ? 0 : 1;
}
