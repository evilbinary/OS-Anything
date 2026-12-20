# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
#
# Extensible flash subsystem.  Built-in backends live in
# harness/osa/flash/backends/<name>.py and register themselves through
# register_backend().  Extra out-of-tree backends can be loaded from
# OSA_FLASH_PLUGINS=module1,module2.

from __future__ import annotations

import importlib
import os
import pkgutil
from pathlib import Path
from typing import Callable

from .base import (
    FlashBackend,
    FlashContext,
    FlashError,
    get_backend,
    list_backends,
    register_backend,
)
from .. import util

_LOADED: set[str] = set()
_DISCOVERED = False


def load_backends() -> None:
    global _DISCOVERED
    if _DISCOVERED:
        return
    _DISCOVERED = True
    from . import backends as backends_pkg

    for info in sorted(
        pkgutil.iter_modules(backends_pkg.__path__), key=lambda item: item.name
    ):
        if info.name.startswith("_"):
            continue
        module = f"{__name__}.backends.{info.name}"
        if module not in _LOADED:
            importlib.import_module(module)
            _LOADED.add(module)
    for module in os.environ.get("OSA_FLASH_PLUGINS", "").split(","):
        module = module.strip()
        if module and module not in _LOADED:
            importlib.import_module(module)
            _LOADED.add(module)


def doctor_tools() -> list[tuple[str, bool, str | None]]:
    load_backends()
    tools: list[tuple[str, bool, str | None]] = []
    seen: set[str] = set()
    for backend in _unique_backends():
        for item in backend.doctor() or []:
            name = str(item.get("name") or "")
            if not name or name in seen:
                continue
            seen.add(name)
            tools.append(
                (name, bool(item.get("required", False)), item.get("path"))
            )
    return tools


def _unique_backends() -> list[FlashBackend]:
    from .base import _BACKENDS

    unique: list[FlashBackend] = []
    seen: set[int] = set()
    for backend in _BACKENDS.values():
        if id(backend) in seen:
            continue
        seen.add(id(backend))
        unique.append(backend)
    return unique


def _resolve_image(
    root: Path,
    system: dict,
    options: dict,
    image: Path | None,
) -> tuple[Path, str, str, str]:
    meta = system.get("metadata") or {}
    name = str(meta.get("name") or "")
    version = str(meta.get("version") or "0.1.0")
    target = str(system.get("target") or "metal")
    if image is not None:
        path = Path(image)
        if not path.is_file():
            raise FlashError(f"image not found: {path}")
        return path, name, version, target

    image_dir = root / "out" / name / version / target / "image"
    configured = options.get("image")
    if configured:
        candidate = Path(str(configured))
        if not candidate.is_absolute():
            for base in (image_dir, root):
                path = base / candidate
                if path.is_file():
                    return path, name, version, target
        elif candidate.is_file():
            return candidate, name, version, target
        raise FlashError(
            f"flash image not found: {configured}; run `osa build --system {name}` first"
        )

    for filename in ("sdcard.img", "firmware.bin"):
        path = image_dir / filename
        if path.is_file():
            return path, name, version, target
    raise FlashError(
        f"flash image not found in {image_dir}; configure flash.image or run "
        f"`osa build --system {name}` first"
    )


def flash_system(
    root: Path,
    system_path: Path,
    *,
    image: Path | None = None,
    loader: Path | None = None,
    verify: bool = True,
    reset: bool = True,
    timeout: float = 10.0,
    method: str | None = None,
    options: dict | None = None,
    progress: Callable[[str], None] | None = None,
) -> dict:
    load_backends()
    system_path = Path(system_path)
    system = util.load_yaml(system_path)
    meta = system.get("metadata") or {}
    name = str(meta.get("name") or system_path.parent.name)
    version = str(meta.get("version") or "0.1.0")
    target = str(system.get("target") or "metal")
    platform_id = str(system.get("platform") or "")
    platform_path = root / "system" / "platforms" / platform_id / "platform.yml"
    if not platform_path.is_file():
        raise FlashError(f"platform contract not found: {platform_path}")
    platform = util.load_yaml(platform_path)

    config: dict = {}
    platform_flash = platform.get("flash")
    if isinstance(platform_flash, dict):
        config.update(platform_flash)
    profile_flash = system.get("flash")
    if isinstance(profile_flash, dict):
        config.update(profile_flash)
    if options:
        config.update(options)
    if method:
        config["method"] = method
    if loader is not None:
        config["loader"] = str(loader)
    config["verify"] = bool(verify)
    config["reset"] = bool(reset)
    config["timeout"] = float(timeout)

    methods = list_backends()
    selected = config.get("method")
    if not selected:
        raise FlashError(
            "flash method is not configured; add `flash: { method: ... }` to "
            f"system/platforms/{platform_id}/platform.yml (available: "
            + (", ".join(methods) if methods else "none")
            + ") or pass --method"
        )
    backend = get_backend(str(selected))
    image_path, name, version, target = _resolve_image(
        root, system, config, image
    )
    ctx = FlashContext(
        root=root,
        profile_path=system_path,
        image_path=image_path,
        system=system,
        platform=platform,
        options=config,
        progress=progress,
    )
    data = backend.flash(ctx) or {}
    data.update(
        {
            "system": name,
            "version": version,
            "target": target,
            "image": str(image_path),
            "method": backend.method,
        }
    )
    if "summary" not in data:
        data["summary"] = (
            f"flash ok: {image_path} via {backend.method} "
            f"({len(image_path.read_bytes())} B)"
            + (", verified" if data.get("verified") else "")
            + (", reset" if data.get("reset") else "")
        )
    return util.envelope(True, "flash", data=data)


load_backends()
