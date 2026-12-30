# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import os
import shutil
import subprocess
import time
from collections.abc import Callable
from pathlib import Path

from . import spec, util

MSYS_CANDIDATES = [
    Path(r"E:\soft\msys2\mingw64\bin"),
    Path(r"C:\msys64\mingw64\bin"),
    Path(r"E:\soft\msys2\clangarm64\bin"),
    Path(r"C:\msys64\clangarm64\bin"),
]


def _compiler_parent(env: dict) -> Path | None:
    value = str(env.get("CC") or "").strip()
    if not value:
        return None
    resolved = value if os.path.isfile(value) else shutil.which(
        value, path=env.get("PATH", "")
    )
    if not resolved:
        return None
    candidate = Path(resolved)
    return candidate.parent if candidate.is_file() else None


def build_env(project: Path) -> dict:
    env = os.environ.copy()
    path = env.get("PATH", "")
    compiler_parent = _compiler_parent(env)
    if compiler_parent is not None:
        # Honor an explicit CC (e.g. MSYS2 ucrt64 clang): put its tool directory
        # first so clang/lld and the right toolchain helpers win over any
        # fallback GCC/ymake copies elsewhere in PATH.
        env["PATH"] = str(compiler_parent) + os.pathsep + path
    elif shutil.which("gcc", path=path) is None:
        chosen = None
        for cand in MSYS_CANDIDATES:
            if (cand / "gcc.exe").exists():
                chosen = cand
                break
        if chosen is None and shutil.which("clang", path=path) is None:
            for cand in MSYS_CANDIDATES:
                if (cand / "clang.exe").exists():
                    chosen = cand
                    break
        if chosen is not None:
            env["PATH"] = str(chosen) + os.pathsep + path

    # MSYS2 make clears TMP/TEMP; give the compiler a writable temp dir.
    tmp = Path(project) / ".osa" / "tmp"
    tmp.mkdir(parents=True, exist_ok=True)
    env["TMPDIR"] = str(tmp)
    env["TMP"] = str(tmp)
    env["TEMP"] = str(tmp)
    return env


def build(
    project: Path,
    progress: Callable[[int, str], None] | None = None,
) -> dict:
    project = Path(project)
    meta = util.project_meta(project)
    root = Path(meta["root"])
    component_id = meta.get("component") or meta["seed"]
    component = spec.load_component(root, component_id)
    toolchain = spec.load_toolchain(root, meta["toolchain"])

    target = component["id"]
    command = toolchain["build"]["command"].replace("{target}", target)

    def report(percent: int, label: str) -> None:
        if progress:
            progress(percent, label)

    report(0, f"准备 {target}")
    log_dir = project / ".osa" / "logs"
    log_dir.mkdir(parents=True, exist_ok=True)
    log_path = log_dir / "build.log"

    report(5, f"构建 {target}")
    start = time.monotonic()
    expected = 8.0 if "cargo" not in command else 20.0
    with log_path.open("w", encoding="utf-8") as log:
        proc = subprocess.Popen(
            command,
            cwd=project,
            shell=True,
            stdout=log,
            stderr=subprocess.STDOUT,
            text=True,
            env=build_env(project),
        )
        while proc.poll() is None:
            if progress:
                elapsed = time.monotonic() - start
                percent = min(90, 10 + int(80.0 * elapsed / expected))
                report(percent, f"构建 {target}")
            time.sleep(0.1)
        code = proc.returncode

    report(95, f"检查 {target} 产物")
    if code != 0:
        report(100, "构建失败")
        return util.fail(
            "build",
            "OA_BUILD_FAILED",
            f"build command failed ({code}): {command}",
            f"see {log_path}; run `osa doctor` if the toolchain is missing",
        )

    binary = util.find_binary(project, target)
    if binary is None:
        report(100, "构建失败")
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
    report(100, "完成")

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
