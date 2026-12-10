from __future__ import annotations

from pathlib import Path

from .stub import not_implemented


def build(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str = "default",
) -> dict:
    return not_implemented("cluster-bundle", family)
