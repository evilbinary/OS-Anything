# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import json
import os
import random
import shutil
import string
from datetime import datetime, timezone
from pathlib import Path

import yaml

try:
    from yaml import CSafeDumper as _YamlDumper, CSafeLoader as _YamlLoader
except ImportError:  # PyYAML built without libyaml
    from yaml import SafeDumper as _YamlDumper, SafeLoader as _YamlLoader


def now_iso() -> str:
    return datetime.now(timezone.utc).replace(microsecond=0).isoformat()


def new_run_id() -> str:
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    suffix = "".join(random.choices(string.hexdigits.lower(), k=6))
    return f"run_{stamp}_{suffix}"


def load_yaml(path: Path):
    with Path(path).open("r", encoding="utf-8") as f:
        return yaml.load(f, Loader=_YamlLoader)


def save_yaml(path: Path, data) -> None:
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="\n") as f:
        yaml.dump(
            data,
            f,
            Dumper=_YamlDumper,
            sort_keys=False,
            allow_unicode=True,
        )


def find_project(start: Path | None = None) -> Path | None:
    p = Path(start or os.getcwd()).resolve()
    for parent in [p, *p.parents]:
        if (parent / ".osa" / "project.yml").exists():
            return parent
    return None


def project_meta(project: Path):
    return load_yaml(Path(project) / ".osa" / "project.yml")


def repo_root(start: Path | None = None) -> Path:
    env = os.environ.get("OA_ROOT")
    if env:
        return Path(env).resolve()

    proj = find_project(start)
    if proj:
        meta = project_meta(proj)
        if meta.get("root"):
            return Path(meta["root"]).resolve()

    p = Path(start or os.getcwd()).resolve()
    for parent in [p, *p.parents]:
        if (parent / "components").is_dir() and (parent / "toolchains").is_dir():
            return parent
    return p


def require_project(start: Path | None = None) -> Path:
    proj = find_project(start)
    if proj is None:
        raise RuntimeError(
            "not an OS-Anything project (no .osa/project.yml). Run `osa init <seed>` first."
        )
    return proj


def load_state(project: Path) -> dict:
    path = Path(project) / ".osa" / "state.yml"
    if path.exists():
        return load_yaml(path) or {}
    return {}


def save_state(project: Path, state: dict) -> None:
    save_yaml(Path(project) / ".osa" / "state.yml", state)


def append_event(project: Path, event: dict) -> None:
    path = Path(project) / ".osa" / "events.jsonl"
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a", encoding="utf-8", newline="\n") as f:
        f.write(json.dumps(event, ensure_ascii=False) + "\n")


def envelope(
    ok: bool,
    command: str,
    *,
    data=None,
    error=None,
    next=None,
    run_id=None,
    seed=None,
    target=None,
) -> dict:
    return {
        "ok": ok,
        "command": command,
        "run_id": run_id,
        "seed": seed,
        "target": target,
        "data": data if data is not None else {},
        "error": error,
        "next": next,
    }


def emit(env: dict, as_json: bool) -> None:
    if as_json:
        print(json.dumps(env, ensure_ascii=False, indent=2))
        return

    if not env["ok"]:
        err = env.get("error") or {}
        print(f"error: {err.get('code', 'OA_ERROR')}: {err.get('message', '')}")
        if (env.get("data") or {}).get("summary"):
            print(env["data"]["summary"])
        if err.get("fix"):
            print(f"fix: {err['fix']}")
        return

    data = env.get("data") or {}
    summary = data.get("summary")
    if summary:
        print(summary)
    else:
        print(json.dumps(data, ensure_ascii=False, indent=2))

    if env.get("next"):
        print(f"\nnext: {env['next']}")


def fail(command: str, code: str, message: str, fix: str | None = None) -> dict:
    return envelope(
        False,
        command,
        error={"code": code, "message": message, "fix": fix},
    )


def copy_tree(src: Path, dst: Path, force: bool = False) -> None:
    src = Path(src)
    dst = Path(dst)
    if dst.exists():
        if any(dst.iterdir()):
            if not force:
                raise RuntimeError(f"target directory is not empty: {dst}")
            shutil.rmtree(dst)
        else:
            dst.rmdir()

    ignore = shutil.ignore_patterns(
        ".osa", "build", "runs", "__pycache__", ".cache", "*.o", "*.obj", "*.exe"
    )
    shutil.copytree(src, dst, ignore=ignore)


def copy_into(src: Path, dst: Path) -> None:
    src = Path(src)
    dst = Path(dst)
    ignore = shutil.ignore_patterns(
        ".osa", "build", "runs", "__pycache__", ".cache", "*.o", "*.obj", "*.exe"
    )
    shutil.copytree(src, dst, dirs_exist_ok=True, ignore=ignore)


def find_binary(project: Path, target: str) -> Path | None:
    project = Path(project)
    target_name = Path(target).name
    names = [target_name, f"{target_name}.exe"]
    bases = [project / "build", project / "target" / "release"]

    for base in bases:
        for name in names:
            candidate = base / name
            if candidate.is_file():
                return candidate

    found = []
    for base in bases:
        if base.is_dir():
            for name in names:
                found.extend(base.rglob(name))
    found = [p for p in found if p.is_file()]
    if found:
        found.sort(key=lambda p: p.stat().st_mtime, reverse=True)
        return found[0]
    return None


def write_text_if_changed(path: Path, text: str, encoding: str = "utf-8") -> bool:
    """Write *text* only when it differs from the existing file contents."""
    path = Path(path)
    try:
        if path.is_file() and path.read_text(encoding=encoding) == text:
            return False
    except OSError:
        pass
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding=encoding)
    return True
