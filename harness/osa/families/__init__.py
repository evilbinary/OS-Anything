# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

from . import boot_image, cluster_bundle, firmware_image, sim, vm_image, wasm_bundle

BUILDERS = {
    "sim-bundle": sim,
    "boot-image": boot_image,
    "firmware-image": firmware_image,
    "vm-image": vm_image,
    "wasm-bundle": wasm_bundle,
    "cluster-bundle": cluster_bundle,
}


def get_builder(kind: str):
    builder = BUILDERS.get(kind)
    if builder is None:
        raise RuntimeError(
            f"no family builder for build.kind={kind!r}; known: {', '.join(BUILDERS)}"
        )
    return builder
