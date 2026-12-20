/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * ARMv7-A cache maintenance helpers used when enabling caches:
 *   - mmu_cache_clean_invalidate_all: clean+invalidate every data/unified
 *     cache level by set/way (adapted from U-Boot cache_v7_asm.S);
 *   - mmu_icache_invalidate_all: inner-shareable I-cache/branch-predictor
 *     invalidation so every CPU drops stale instructions after code load.
 */

    .section .text, "ax"
    .arm
    .align 2

    .global mmu_cache_clean_invalidate_all
    .type mmu_cache_clean_invalidate_all, %function
mmu_cache_clean_invalidate_all:
    push {r4-r11, lr}
    dmb
    mrc p15, 1, r0, c0, c0, 1       @ CLIDR
    mov r3, r0, lsr #23             @ LoC field
    ands r3, r3, #14
    beq 8f
    mov r10, #0
1:
    add r2, r10, r10, lsr #1        @ 3 * level
    mov r1, r0, lsr r2
    and r1, r1, #7
    cmp r1, #2                      @ skip no-cache / I-cache-only levels
    blt 6f
    mcr p15, 2, r10, c0, c0, 0      @ CSSELR = current level
    isb
    mrc p15, 1, r1, c0, c0, 0       @ CCSIDR
    and r2, r1, #7
    add r2, r2, #4                  @ line-size shift
    movw r4, #0x3ff
    and r4, r4, r1, lsr #3          @ max way
    clz r5, r4
    movw r7, #0x7fff
    and r7, r7, r1, lsr #13         @ max set index
2:
    mov r9, r7
3:
    orr r11, r10, r4, lsl r5
    orr r11, r11, r9, lsl r2
    mcr p15, 0, r11, c7, c14, 2     @ DCCISW: clean+invalidate by set/way
    subs r9, r9, #1
    bge 3b
    subs r4, r4, #1
    bge 2b
6:
    add r10, r10, #2
    cmp r3, r10
    bgt 1b
8:
    mov r10, #0
    mcr p15, 2, r10, c0, c0, 0      @ restore CSSELR=0
    dsb
    isb
    pop {r4-r11, pc}
    .size mmu_cache_clean_invalidate_all, .-mmu_cache_clean_invalidate_all

    .global mmu_icache_invalidate_all
    .type mmu_icache_invalidate_all, %function
mmu_icache_invalidate_all:
    mov r0, #0
    mcr p15, 0, r0, c7, c1, 0       @ ICIALLUIS (inner shareable)
    mcr p15, 0, r0, c7, c1, 6       @ BPIALLUIS (inner shareable)
    dsb
    isb
    bx lr
    .size mmu_icache_invalidate_all, .-mmu_icache_invalidate_all
