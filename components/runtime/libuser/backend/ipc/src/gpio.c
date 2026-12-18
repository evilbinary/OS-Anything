/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * gpio.v1 user-space client.  The per-process generated device table
 * (oa_gpio_app.generated.h) selects either a direct oa_gpio_ops_t
 * implementation or the gpio service IPC endpoint.  The public GPIO API
 * stays handle-free local function calls either way.
 */

#include "gpio.h"
#include "gpio_ops.h"
#include "gpio_ipc.h"
#include "mk.h"
#include "oa_gpio_app.generated.h"

#define OA_GPIO_WEAK __attribute__((weak))

static int g_gpio_call_ep;

static long gpio_call(mk_msg_t *msg) {
    if (!msg || g_gpio_call_ep <= 0) {
        return GPIO_IPC_INVALID;
    }
    return mk_ipc_call(g_gpio_call_ep, msg);
}

#include "gpio_ipc_client.generated.h"

static const oa_gpio_device_t *gpio_first_device(void) {
    const oa_gpio_app_config_t *cfg = &g_oa_gpio_app_config;
    if (!cfg->devices || cfg->device_count == 0) {
        return 0;
    }
    return &cfg->devices[0];
}

static int gpio_device_endpoint(const oa_gpio_device_t *device) {
    if (!device) {
        return GPIO_IPC_INVALID;
    }
    if (device->endpoint > 0) {
        return device->endpoint;
    }
    if (device->service) {
        service_cap_handle_t cap;
        int rc = oa_service_cap_request(device->service, 1, 0, &cap);
        if (rc == 0 && cap.binding == SERVICE_BINDING_IPC &&
            cap.endpoint > 0 && cap.cap != 0) {
            return cap.endpoint;
        }
    }
    return GPIO_IPC_INVALID;
}

OA_GPIO_WEAK void gpio_config(unsigned int gpio, unsigned int pin,
                              unsigned int val) {
    const oa_gpio_device_t *device = gpio_first_device();
    if (!device) {
        return;
    }
    if (device->binding == OA_GPIO_BINDING_DIRECT) {
        if (device->ops && device->ops->config) {
            device->ops->config(device->instance, gpio, pin, val);
        }
        return;
    }
    g_gpio_call_ep = gpio_device_endpoint(device);
    if (g_gpio_call_ep > 0) {
        (void)gpio_ipc_config(gpio, pin, val);
    }
}

OA_GPIO_WEAK void gpio_pull(unsigned int gpio, unsigned int pin,
                            unsigned int val) {
    const oa_gpio_device_t *device = gpio_first_device();
    if (!device) {
        return;
    }
    if (device->binding == OA_GPIO_BINDING_DIRECT) {
        if (device->ops && device->ops->pull) {
            device->ops->pull(device->instance, gpio, pin, val);
        }
        return;
    }
    g_gpio_call_ep = gpio_device_endpoint(device);
    if (g_gpio_call_ep > 0) {
        (void)gpio_ipc_pull(gpio, pin, val);
    }
}

OA_GPIO_WEAK void gpio_output(unsigned int gpio, unsigned int pin,
                              unsigned int val) {
    const oa_gpio_device_t *device = gpio_first_device();
    if (!device) {
        return;
    }
    if (device->binding == OA_GPIO_BINDING_DIRECT) {
        if (device->ops && device->ops->output) {
            device->ops->output(device->instance, gpio, pin, val);
        }
        return;
    }
    g_gpio_call_ep = gpio_device_endpoint(device);
    if (g_gpio_call_ep > 0) {
        (void)gpio_ipc_output(gpio, pin, val);
    }
}

OA_GPIO_WEAK unsigned int gpio_input(unsigned int gpio, unsigned int pin) {
    const oa_gpio_device_t *device = gpio_first_device();
    if (!device) {
        return 0U;
    }
    if (device->binding == OA_GPIO_BINDING_DIRECT) {
        return device->ops && device->ops->input
                   ? device->ops->input(device->instance, gpio, pin)
                   : 0U;
    }
    g_gpio_call_ep = gpio_device_endpoint(device);
    if (g_gpio_call_ep <= 0) {
        return 0U;
    }
    long rc = gpio_ipc_input(gpio, pin);
    return rc < 0 ? 0U : (unsigned int)rc;
}
