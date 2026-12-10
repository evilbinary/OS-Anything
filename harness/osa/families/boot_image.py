from __future__ import annotations

from pathlib import Path


def build(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str = "default",
) -> dict:
    return {
        "ok": False,
        "built": 0,
        "skipped": 0,
        "errors": [
            f"build.kind=boot-image is not implemented for family {family.get('id')}"
        ],
        "manifest": {},
        "manifest_path": None,
        "sim_dir": None,
        "launcher": None,
    }
