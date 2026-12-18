# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-13

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

from . import builder, spec, thirdparty


def collect(root: Path, component_id: str | None = None) -> list[dict]:
    root = Path(root)
    items: list[dict] = []
    base = root / "components"
    for component_path in spec.component_dirs(root):
        try:
            rel = component_path.relative_to(base).as_posix()
            doc = spec.load_component(root, rel)
        except Exception:
            try:
                doc = spec.load_component(root, component_path.name)
            except Exception:
                continue
        if component_id and doc.get("id") != component_id:
            continue
        for index, test in enumerate(doc.get("tests") or []):
            if not isinstance(test, dict):
                continue
            items.append(
                {
                    "component": doc.get("id"),
                    "component_dir": component_path,
                    "component_doc": doc,
                    "id": test.get("id") or f"test-{index}",
                    "spec": test,
                }
            )
    return items


def _compiler(env: dict | None = None) -> str | None:
    source = env or os.environ
    explicit = source.get("CC")
    if explicit:
        return explicit
    path = source.get("PATH")
    return (
        shutil.which("gcc", path=path)
        or shutil.which("clang", path=path)
        or shutil.which("cc", path=path)
    )


def run_one(root: Path, item: dict) -> dict:
    root = Path(root)
    component_dir = Path(item["component_dir"])
    test = item["spec"]
    name = f"{item['component']}-{item['id']}"
    out_dir = root / "out" / "tests" / name
    out_dir.mkdir(parents=True, exist_ok=True)
    binary = out_dir / ("test.exe" if os.name == "nt" else "test")

    env = builder.build_env(root)
    compiler = _compiler(env)
    if not compiler:
        return {
            "id": item["id"],
            "component": item["component"],
            "ok": False,
            "error": "no C compiler found (gcc/clang/cc)",
        }

    third_party_root: Path | None = None
    component_doc = item.get("component_doc") or {}

    def resolve_rel(rel) -> Path:
        text = str(rel)
        if text.startswith(thirdparty.THIRD_PARTY_PREFIX):
            nonlocal third_party_root
            if third_party_root is None:
                third_party_root = thirdparty.ensure_component_source(
                    root, component_doc, component_dir
                )
            suffix = text[len(thirdparty.THIRD_PARTY_PREFIX) :]
            return (third_party_root / suffix).resolve()
        return (component_dir / text).resolve()

    sources = []
    for rel in [test.get("source"), *(test.get("sources") or [])]:
        if not rel:
            continue
        path = resolve_rel(rel)
        if not path.is_file():
            return {
                "id": item["id"],
                "component": item["component"],
                "ok": False,
                "error": f"source not found: {path}",
            }
        sources.append(path)
    if not sources:
        return {
            "id": item["id"],
            "component": item["component"],
            "ok": False,
            "error": "test has no source",
        }

    command = [compiler, "-std=c11", "-Wall", "-Wextra"]
    for inc in test.get("include") or []:
        text = str(inc)
        if text.startswith(thirdparty.THIRD_PARTY_PREFIX):
            if third_party_root is None:
                third_party_root = thirdparty.ensure_component_source(
                    root, component_doc, component_dir
                )
            suffix = text[len(thirdparty.THIRD_PARTY_PREFIX) :]
            include_path = (third_party_root / suffix).resolve()
        else:
            include_path = (component_dir / text).resolve()
        command += ["-I", str(include_path)]
    for define in test.get("defines") or []:
        command += [f"-D{define}"]
    command += [str(path) for path in sources]
    command += ["-o", str(binary)]

    started = time.monotonic()
    proc = subprocess.run(command, capture_output=True, text=True, cwd=root, env=env)
    if proc.returncode != 0:
        return {
            "id": item["id"],
            "component": item["component"],
            "ok": False,
            "error": "compile failed",
            "command": command,
            "stdout": proc.stdout,
            "stderr": proc.stderr,
        }

    timeout = int(test.get("timeout") or 30)
    try:
        run = subprocess.run(
            [str(binary)], capture_output=True, text=True, cwd=root,
            timeout=timeout, env=env
        )
    except subprocess.TimeoutExpired as exc:
        return {
            "id": item["id"],
            "component": item["component"],
            "ok": False,
            "error": f"timeout after {timeout}s",
            "command": command,
            "stdout": exc.stdout or "",
            "stderr": exc.stderr or "",
        }

    elapsed = time.monotonic() - started
    return {
        "id": item["id"],
        "component": item["component"],
        "ok": run.returncode == 0,
        "command": command,
        "returncode": run.returncode,
        "seconds": round(elapsed, 3),
        "stdout": run.stdout,
        "stderr": run.stderr,
    }


def run_python(root: Path) -> dict:
    tests_dir = Path(root) / "harness" / "tests"
    if not tests_dir.is_dir():
        return {}
    env = dict(os.environ)
    env["PYTHONPATH"] = str(Path(root) / "harness") + os.pathsep + env.get("PYTHONPATH", "")
    command = [
        sys.executable,
        "-m",
        "unittest",
        "discover",
        "-s",
        str(tests_dir),
        "-p",
        "test_*.py",
    ]
    started = time.monotonic()
    try:
        proc = subprocess.run(
            command,
            capture_output=True,
            text=True,
            cwd=root,
            env=env,
            timeout=300,
        )
    except subprocess.TimeoutExpired as exc:
        return {
            "id": "unit",
            "component": "harness",
            "ok": False,
            "error": "timeout after 300s",
            "stdout": exc.stdout or "",
            "stderr": exc.stderr or "",
        }
    return {
        "id": "unit",
        "component": "harness",
        "ok": proc.returncode == 0,
        "command": command,
        "returncode": proc.returncode,
        "seconds": round(time.monotonic() - started, 3),
        "stdout": proc.stdout,
        "stderr": proc.stderr,
    }


def run(root: Path, component_id: str | None = None) -> list[dict]:
    results = [run_one(root, item) for item in collect(root, component_id)]
    if component_id is None:
        python_result = run_python(root)
        if python_result:
            results.append(python_result)
    return results
