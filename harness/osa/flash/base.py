# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
#
# Generic flash backend API.  A backend is selected by the `flash.method`
# field in a platform/profile contract (or `osa flash --method ...`), so
# adding a new SoC/programmer only requires a new backend module.

from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable


class FlashError(RuntimeError):
    pass


@dataclass
class FlashContext:
    root: Path
    profile_path: Path
    image_path: Path
    system: dict
    platform: dict
    options: dict
    progress: Callable[[str], None] | None = None

    def log(self, message: str) -> None:
        if self.progress:
            self.progress(message)

    def option(self, key: str, default=None):
        return self.options.get(key, default)

    def resolve_path(self, value: str | Path) -> Path:
        path = Path(value)
        if not path.is_absolute():
            path = self.root / path
        return path


class FlashBackend:
    method: str = ""
    aliases: tuple[str, ...] = ()
    description: str = ""

    def flash(self, ctx: FlashContext) -> dict:
        raise NotImplementedError

    def doctor(self) -> list[dict]:
        return []


_BACKENDS: dict[str, FlashBackend] = {}


def register_backend(backend: FlashBackend) -> None:
    if not backend.method:
        raise ValueError("flash backend requires a method name")
    for name in (backend.method, *backend.aliases):
        _BACKENDS[name.lower()] = backend


def get_backend(method: str) -> FlashBackend:
    key = method.strip().lower()
    backend = _BACKENDS.get(key)
    if backend is None:
        available = ", ".join(sorted(list_backends()))
        raise FlashError(
            f"unknown flash method '{method}'"
            + (f"; available: {available}" if available else "; no backends loaded")
        )
    return backend


def list_backends() -> list[str]:
    return sorted({backend.method for backend in _BACKENDS.values()})
