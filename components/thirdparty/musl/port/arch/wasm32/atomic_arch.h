/*
 * OS-Anything
 * SPDX-License-Identifier: Apache-2.0
 *
 * Single-threaded WebAssembly atomic fallback backed by compiler atomics.
 */

#ifndef OA_MUSL_WASM32_ATOMIC_ARCH_H
#define OA_MUSL_WASM32_ATOMIC_ARCH_H

#define a_cas a_cas
static inline int a_cas(volatile int *p, int t, int s) {
    int expected = t;
    if (__atomic_compare_exchange_n((int *)p, &expected, s, 0,
                                    __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
        return t;
    }
    return expected;
}

#define a_barrier a_barrier
static inline void a_barrier(void) {
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
}

#endif /* OA_MUSL_WASM32_ATOMIC_ARCH_H */
