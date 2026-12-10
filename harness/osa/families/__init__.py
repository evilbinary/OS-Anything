from __future__ import annotations

from . import boot_image, sim

BUILDERS = {
    "sim-bundle": sim,
    "boot-image": boot_image,
}


def get_builder(kind: str):
    builder = BUILDERS.get(kind)
    if builder is None:
        raise RuntimeError(
            f"no family builder for build.kind={kind!r}; known: {', '.join(BUILDERS)}"
        )
    return builder
