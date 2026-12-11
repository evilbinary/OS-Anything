# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import os
import shutil
import subprocess
from pathlib import Path

from . import spec, util

MSYS_CANDIDATES = [
    Path(r"E:\soft\msys2\mingw64\bin"),
    Path(r"C:\msys64\mingw64\bin"),
]


def build_env(project: Path) -> dict:
    env = os.environ.copy()
    path = env.get("PATH", "")
    if shutil.which("gcc", path=path) is None:
        for cand in MSYS_CANDIDATES:
            if (cand / "gcc.exe").exists():
                env["PATH"] = str(cand) + os.pathsep + path
                break

    # MSYS2 make clears TMP/TEMP; give the compiler a writable temp dir.
    tmp = Path(project) / ".osa" / "tmp"
    tmp.mkdir(parents=True, exist_ok=True)
    env["TMPDIR"] = str(tmp)
    env["TMP"] = str(tmp)
    env["TEMP"] = str(tmp)
    return env


def build(project: Path) -> dict:
    project = Path(project)
    meta = util.project_meta(project)
    root = Path(meta["root"])
    component_id = meta.get("component") or meta["seed"]
    component = spec.load_component(root, component_id)
    toolchain = spec.load_toolchain(root, meta["toolchain"])

    target = component["id"]
    command = toolchain["build"]["command"].replace("{target}", target)

    log_dir = project / ".osa" / "logs"
    log_dir.mkdir(parents=True, exist_ok=True)
    log_path = log_dir / "build.log"

    proc = subprocess.run(
        command,
        cwd=project,
        shell=True,
        capture_output=True,
        text=True,
        env=build_env(project),
    )
    log_path.write_text((proc.stdout or "") + (proc.stderr or ""), encoding="utf-8")

    if proc.returncode != 0:
        return util.fail(
            "build",
            "OA_BUILD_FAILED",
            f"build command failed ({proc.returncode}): {command}",
            f"see {log_path}; run `osa doctor` if the toolchain is missing",
        )

    binary = util.find_binary(project, target)
    if binary is None:
        return util.fail(
            "build",
            "OA_BINARY_NOT_FOUND",
            f"build succeeded but no binary named {target!r} was found under build/",
            "check the seed's ya.py / Makefile output name",
        )

    state = util.load_state(project)
    state["binary"] = str(binary)
    state["status"] = "built"
    util.save_state(project, state)
    util.append_event(
        project,
        {"ts": util.now_iso(), "event": "build", "ok": True, "binary": str(binary)},
    )

    return util.envelope(
        True,
        "build",
        data={
            "summary": f"built {target} -> {binary}",
            "binary": str(binary),
            "log": str(log_path),
            "toolchain": toolchain["id"],
        },
        next="run",
    )
