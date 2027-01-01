/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 */

#ifndef OA_INPUT_WASM_H
#define OA_INPUT_WASM_H

#include "input.h"

#define INPUT_WASM_POINTER_DOWN 0
#define INPUT_WASM_POINTER_UP 1
#define INPUT_WASM_POINTER_MOVE 2

/* Browser pointer / touch events enter through the wasm host export and are
 * queued here as absolute touch events (x, y in framebuffer pixels). */
int input_wasm_push(unsigned int type, unsigned int code, int value,
                    int x, int y, int wheel);
int input_wasm_pop(input_event_t *out);
int input_wasm_pending(void);

#endif /* OA_INPUT_WASM_H */
