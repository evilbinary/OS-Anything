/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly exception-handling bridge.  The wasm port runs a child
 * process as a nested call from the parent's blocking syscall; when the
 * child exits (reason 0) or execs (reason 1) the wasm stack must unwind to
 * the boundary that started that process.  A full quit (reason 2) unwinds
 * through every boundary up to boot-wasm.
 */

extern "C" void oa_wasm_record_console_wait(void);

extern "C" int oa_wasm_call_protected(void *entry, int argc, char **argv,
                                      char **envp) {
    try {
        typedef void (*entry_fn_t)(int, char **, char **);
        entry_fn_t fn = reinterpret_cast<entry_fn_t>(entry);
        if (fn) {
            fn(argc, argv, envp);
        }
        return 0;
    } catch (int reason) {
        if (reason == 2) {
            throw;
        }
        if (reason == 3) {
            oa_wasm_record_console_wait();
            throw;
        }
        return reason;
    }
}

extern "C" void oa_wasm_unwind(int reason) {
    throw reason;
}

extern "C" void oa_wasm_quit(void) {
    throw 2;
}

extern "C" int oa_wasm_boot_guard(void (*fn)(void *), void *arg) {
    try {
        if (fn) {
            fn(arg);
        }
        return 0;
    } catch (int reason) {
        return reason;
    }
}
