#!/usr/bin/env python3
# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-27
#
# Generic ymake launcher for third-party component projects.
#
# Each component keeps its build definition in `<component>/ya.py` (normal
# ymake directory layout). This launcher only selects the project directory
# and invokes ymake; extra arguments are forwarded to ymake.
#
# Usage:
#   python3 components/thirdparty/ymake_build.py <project-dir> [ymake args...]
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path


def _has_option(args: list[str], *names: str) -> bool:
    for arg in args:
        for name in names:
            if arg == name or arg.startswith(name + "="):
                return True
    return False


def _clean_lines(output: str) -> list[str]:
    lines: list[str] = []
    for raw in output.splitlines():
        line = raw.strip()
        if not line or line.startswith("debug:"):
            continue
        if line.startswith("[") and "%]:compile" in line:
            continue
        lines.append(line[:500])
    return lines


def main(argv: list[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    project_dir = Path.cwd()
    if args and not args[0].startswith("-"):
        project_dir = (project_dir / args.pop(0)).resolve()
    if not (project_dir / "ya.py").is_file():
        print(f"[ymake] missing {project_dir / 'ya.py'}", file=sys.stderr)
        return 2
    ymake = shutil.which("ymake")
    if not ymake:
        print("[ymake] ymake not found in PATH", file=sys.stderr)
        return 1
    ymake_args = list(args)
    if not _has_option(ymake_args, "-j"):
        jobs = os.environ.get("OSA_JOBS") or str(min(8, os.cpu_count() or 4))
        ymake_args += ["-j", jobs]

    def run(extra: list[str]):
        return subprocess.run(
            [ymake, *extra, *ymake_args],
            cwd=project_dir,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )

    proc = run([])
    output = (proc.stdout or "") + "\n" + (proc.stderr or "")
    if proc.returncode != 0 and not _has_option(ymake_args, "-v"):
        # Verbose debug is expensive on success; only pay for it to surface
        # swallowed build exceptions when the quiet run fails.
        debug = run(["-v", "D"])
        output = (debug.stdout or "") + "\n" + (debug.stderr or "")
    lines = _clean_lines(output)
    if proc.returncode != 0:
        for line in lines[-80:]:
            print(line, file=sys.stderr)
        print(f"[ymake] build failed in {project_dir} (rc={proc.returncode})", file=sys.stderr)
        return proc.returncode
    for line in lines[-5:]:
        print(line)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
