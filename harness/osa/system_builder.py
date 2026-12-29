# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

from collections.abc import Callable
from pathlib import Path

from .families import get_builder


def cached_build_system(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str = "default",
) -> dict | None:
    kind = (family.get("build") or {}).get("kind")
    if not kind:
        return None
    try:
        adapter = get_builder(kind)
    except Exception:
        return None
    probe = getattr(adapter, "get_cached_build_result", None)
    if probe is None:
        return None
    return probe(
        Path(root),
        family,
        system,
        plan,
        toolchain,
        Path(out_dir),
        implementation_name=implementation_name,
    )


def build_system(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str = "default",
    progress: Callable[[int, str], None] | None = None,
    jobs: int | None = None,
) -> dict:
    kind = (family.get("build") or {}).get("kind")
    if not kind:
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [f"family {family.get('id')} has no build.kind"],
            "manifest": {},
            "manifest_path": None,
            "sim_dir": None,
            "launcher": None,
        }

    try:
        adapter = get_builder(kind)
    except Exception as exc:
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [str(exc)],
            "manifest": {},
            "manifest_path": None,
            "sim_dir": None,
            "launcher": None,
        }

    return adapter.build(
        Path(root),
        family,
        system,
        plan,
        toolchain,
        Path(out_dir),
        implementation_name=implementation_name,
        progress=progress,
        jobs=jobs,
    )
