# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

from pathlib import Path


def not_implemented(kind: str, family: dict) -> dict:
    return {
        "ok": False,
        "built": 0,
        "skipped": 0,
        "errors": [
            f"build.kind={kind} is not implemented for family {family.get('id')}"
        ],
        "manifest": {},
        "manifest_path": None,
        "sim_dir": None,
        "launcher": None,
    }
