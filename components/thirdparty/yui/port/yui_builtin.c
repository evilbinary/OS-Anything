/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Registers the upstream YUI components supported by the OS-Anything EL0 port.
 */

#include "component_registry.h"
#include "button_component.h"
#include "label_component.h"
#include "progress_component.h"

void yui_components_register_builtin(void) {
    yui_component_registry_init();
    static const struct {
        int type_id;
        const char *name;
        YuiComponentCreateFn create;
        uint32_t flags;
    } items[] = {
        {VIEW, "View", NULL, YUI_COMP_NATIVE_RENDER},
        {LABEL, "Label", (YuiComponentCreateFn)label_component_create_from_json,
         YUI_COMP_NATIVE_RENDER},
        {BUTTON, "Button",
         (YuiComponentCreateFn)button_component_create_from_json,
         YUI_COMP_NATIVE_RENDER | YUI_COMP_FOCUSABLE},
        {PROGRESS, "Progress",
         (YuiComponentCreateFn)progress_component_create_from_json,
         YUI_COMP_NATIVE_RENDER},
    };
    for (unsigned long i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        YuiComponentOps ops;
        ops.create = items[i].create;
        ops.destroy = NULL;
        ops.on_layout = NULL;
        ops.handle_pointer = NULL;
        ops.handle_key = NULL;
        ops.after_create = NULL;
        ops.flags = items[i].flags;
        ops.backend_mask = YUI_BACKEND_ALL;
        yui_component_register_builtin(items[i].type_id, items[i].name, &ops);
    }
}
