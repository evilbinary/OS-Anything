#!/usr/bin/env python3
# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-30
#
# Generic ymake launcher for third-party component projects.
#
# Two project styles are supported:
#
# 1. Native OS-Anything projects (for example Mesa) keep their own
#    project()/thirdparty_toolchain.init() scaffolding in <component>/ya.py
#    and are invoked directly in the component directory.
# 2. YiYiYa-eggs compatible target scripts (target()/set_kind()/add_files()/
#    add_packages()/add_deps() only) are wrapped automatically.  The source
#    tree is fetched from the component's third_party manifest, a project
#    wrapper is generated in the source root, and the component ya.py is
#    copied verbatim as osa_targets.py so standard relative paths keep working.
#
# Usage:
#   python3 components/thirdparty/ymake_build.py <component-dir> [ymake args...]
from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
THIRDPARTY = Path(__file__).resolve().parent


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


def _native_project(ya_text: str) -> bool:
    return (
        re.search(r"^project\s*\(", ya_text, re.M) is not None
        or "thirdparty_toolchain" in ya_text
    )


def _target_name(ya_text: str, fallback: str) -> str:
    match = re.search(r"""^\s*target\s*\(\s*["']([^"']+)["']""", ya_text, re.M)
    return match.group(1) if match else fallback


def _call_bodies(text: str, name: str):
    pattern = re.compile(rf"\b{re.escape(name)}\s*\(")
    for match in pattern.finditer(text):
        index = match.end()
        depth = 1
        quote: str | None = None
        escaped = False
        start = index
        while index < len(text) and depth:
            char = text[index]
            if quote is not None:
                if escaped:
                    escaped = False
                elif char == "\\":
                    escaped = True
                elif char == quote:
                    quote = None
            elif char in ("'", '"'):
                quote = char
            elif char == "(":
                depth += 1
            elif char == ")":
                depth -= 1
                if depth == 0:
                    yield text[start:index]
            index += 1


def _dependency_names(ya_text: str) -> list[str]:
    names: list[str] = []
    for call in ("add_deps", "add_packages"):
        for body in _call_bodies(ya_text, call):
            body = re.sub(r"get_config\s*\([^)]*\)", "", body)
            for name in re.findall(r"""["']([^"']+)["']""", body):
                if name not in names:
                    names.append(name)
    return names


def _find_dep_file(name: str) -> Path | None:
    """Resolve a ymake target name to a component's deps.py.

    Component directories are named after the component id (for example
    libpng, libfreetype), while YiYiYa eggs target scripts use short target
    names (png, freetype).  Prefer a same-named directory, then scan deps.py
    files for the target declaration.
    """
    direct = THIRDPARTY / name / "deps.py"
    if direct.is_file():
        return direct
    target_re = re.compile(
        rf"""^\s*target\s*\(\s*["']{re.escape(name)}["']""", re.M
    )
    for candidate in sorted(THIRDPARTY.glob("*/deps.py")):
        try:
            if target_re.search(candidate.read_text(encoding="utf-8")):
                return candidate
        except OSError:
            continue
    return None


def _target_declares(text: str, name: str) -> bool:
    return (
        re.search(
            rf"""^\s*target\s*\(\s*["']{re.escape(name)}["']""", text, re.M
        )
        is not None
    )


def _find_target_component(name: str) -> tuple[Path, str] | None:
    """Find a sibling component whose ya.py defines the given target.

    Falls back to a regular component directory (for example libgui for
    add_deps("gui")) that exposes headers through component.yml without a
    ymake build target.
    """
    for ya_path in sorted(THIRDPARTY.glob("*/ya.py")):
        try:
            text = ya_path.read_text(encoding="utf-8")
        except OSError:
            continue
        if _target_declares(text, name):
            return ya_path.parent, text
    for candidate in (THIRDPARTY / f"lib{name}", THIRDPARTY / name):
        if (candidate / "component.yml").is_file():
            return candidate, ""
    return None


def _component_public_includes(component_dir: Path) -> list[str]:
    """Resolve a dependency component's public header directories."""
    import yaml

    manifest = component_dir / "component.yml"
    if not manifest.is_file():
        return []
    doc = yaml.safe_load(manifest.read_text(encoding="utf-8")) or {}
    if not isinstance(doc, dict):
        return []
    sys.path.insert(0, str(ROOT / "harness"))
    from osa import spec, thirdparty

    implementations = doc.get("implementations") or {}
    impl = implementations.get("default")
    if not isinstance(impl, dict):
        impl = next(
            (v for v in implementations.values() if isinstance(v, dict)), {}
        )
    user = impl.get("user") if isinstance(impl.get("user"), dict) else {}
    values = user.get("include") or impl.get("include") or []
    includes: list[str] = []
    for value in values:
        text = str(value)
        if text == "$third_party" or text.startswith("$third_party/"):
            base = thirdparty.ensure_component_source(
                ROOT, doc, component_dir
            )
            suffix = text[len("$third_party"):].lstrip("/")
            path = base / suffix if suffix else base
        elif text.startswith("$cache/"):
            path = ROOT / ".cache" / text[len("$cache/"):]
        else:
            path = component_dir / text
        if path.is_dir():
            resolved = str(path.resolve())
            if resolved not in includes:
                includes.append(resolved)
    return includes


def _resolve_dependencies(
    component_id: str, target_name: str, ya_text: str
) -> tuple[list[tuple[str, Path]], list[tuple[str, list[str], list[str]]]]:
    """Resolve transitive dependencies for a YiYiYa-style target script.

    Existing hand-written deps.py targets are reused.  For simple header
    dependencies (for example freetype's add_deps("png")), a header-only
    target is generated from the sibling component's public include paths so
    no per-library deps.py has to duplicate its build or source list.
    """
    queue = ["musl", *_dependency_names(ya_text)]
    resolved: list[tuple[str, Path]] = []
    auto: list[tuple[str, list[str], list[str]]] = []
    seen: set[str] = set()
    skip = {component_id, target_name}
    while queue:
        name = queue.pop(0)
        if name in seen:
            continue
        seen.add(name)
        dep_file = _find_dep_file(name)
        if dep_file is not None:
            resolved.append((name, dep_file))
            try:
                dep_text = dep_file.read_text(encoding="utf-8")
            except OSError:
                continue
            for nested in _dependency_names(dep_text):
                if nested not in seen:
                    queue.append(nested)
            continue
        if name in skip:
            continue
        found = _find_target_component(name)
        if found is None:
            continue
        dep_dir, dep_text = found
        nested = _dependency_names(dep_text)
        auto.append((name, _component_public_includes(dep_dir), nested))
        for child in nested:
            if child not in seen:
                queue.append(child)
    return resolved, auto


def _ensure_source(component_id: str, component_dir: Path) -> Path:
    sys.path.insert(0, str(ROOT / "harness"))
    sys.path.insert(0, str(THIRDPARTY))
    import yaml

    manifest = component_dir / "component.yml"
    if not manifest.is_file():
        return component_dir
    component = yaml.safe_load(manifest.read_text(encoding="utf-8")) or {}
    if not isinstance(component.get("third_party"), dict):
        return component_dir
    sys.path.insert(0, str(ROOT / "harness"))
    from osa import thirdparty

    return thirdparty.ensure_component_source(ROOT, component, component_dir)


def _write_if_changed(path: Path, text: str) -> None:
    if path.is_file() and path.read_text(encoding="utf-8") == text:
        return
    path.write_text(text, encoding="utf-8")


def _component_id(component_dir: Path) -> str:
    component_id = component_dir.name
    manifest = component_dir / "component.yml"
    if manifest.is_file():
        try:
            import yaml

            doc = yaml.safe_load(manifest.read_text(encoding="utf-8")) or {}
            if isinstance(doc, dict) and doc.get("id"):
                component_id = str(doc["id"])
        except Exception:
            pass
    return component_id


def _prepare_compatible_project(
    component_dir: Path, ya_text: str
) -> tuple[Path, str, Path]:
    component_id = _component_id(component_dir)
    source_dir = _ensure_source(component_id, component_dir)
    target_name = _target_name(ya_text, component_id)
    deps, auto_deps = _resolve_dependencies(component_id, target_name, ya_text)
    extra_includes = [
        str(path.resolve())
        for path in (component_dir / "port", component_dir / "include")
        if path.is_dir()
    ]

    wrapper = f'''# Generated by components/thirdparty/ymake_build.py; do not edit.
import sys
from pathlib import Path

ROOT = Path({str(ROOT)!r})
COMPONENT_DIR = Path({str(component_dir)!r})
TARGET_NAME = {target_name!r}
EXTRA_INCLUDES = {extra_includes!r}
sys.path.insert(0, str(ROOT / "harness"))
sys.path.insert(0, str(ROOT / "components" / "thirdparty"))
import function as ymake_function
from node import nodes
import thirdparty_toolchain

build = thirdparty_toolchain.paths({component_id!r}, COMPONENT_DIR, TARGET_NAME, ROOT)
build.ensure_layout()
cflags = list(thirdparty_toolchain.ARCH_CFLAGS) + ["-DHAVE_UNISTD_H=1"]
thirdparty_toolchain.init("osa-clang")
project("osa-{component_id}", version="0.1.0", targets=[TARGET_NAME],
        cflags=cflags, **build.layout({str(source_dir)!r}))
set_toolchains("osa-clang")
set_config("default_libc", "musl")
'''
    for _name, dep_file in deps:
        wrapper += f'includes({str(dep_file)!r})\n'
    for _name, _includes, _nested in auto_deps:
        wrapper += f"target({_name!r})\n"
        wrapper += 'set_kind("static")\n'
        wrapper += 'add_packages("musl")\n'
        if _nested:
            args = ", ".join(repr(item) for item in _nested)
            wrapper += f"add_deps({args})\n"
        if _includes:
            args = ", ".join(repr(item) for item in _includes)
            wrapper += f"add_includedirs({args})\n"
        wrapper += "ymake_function.target_end()\n"
    wrapper += '''_before_targets = {n.get("name") for n in nodes if n.get("type") == "target"}
includes(str(Path(__file__).resolve().parent / "osa_targets.py"))
for _node in nodes:
    if _node.get("type") != "target" or _node.get("name") in _before_targets:
        continue
    for _key in ("file-includedirs", "includedirs"):
        _dirs = _node.setdefault(_key, [])
        for _dir in reversed(EXTRA_INCLUDES):
            if _dir not in _dirs:
                _dirs.insert(0, _dir)
ymake_function.project_end()
'''

    _write_if_changed(source_dir / "osa_targets.py", ya_text)
    _write_if_changed(source_dir / "ya.py", wrapper)
    archive = (
        ROOT / ".cache" / "thirdparty" / component_id / "osa-libs"
        / f"lib{target_name}.a"
    )
    return source_dir, target_name, archive


def main(argv: list[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    project_dir = Path.cwd()
    if args and not args[0].startswith("-"):
        project_dir = (project_dir / args.pop(0)).resolve()
    ya_path = project_dir / "ya.py"
    if not ya_path.is_file():
        print(f"[ymake] missing {ya_path}", file=sys.stderr)
        return 2
    ya_text = ya_path.read_text(encoding="utf-8")
    ymake = shutil.which("ymake")
    if not ymake:
        print("[ymake] ymake not found in PATH", file=sys.stderr)
        return 1
    ymake_args = list(args)
    if not _has_option(ymake_args, "-j"):
        jobs = os.environ.get("OSA_JOBS") or str(min(8, os.cpu_count() or 4))
        ymake_args += ["-j", jobs]

    build_dir = project_dir
    expected_archive: Path | None = None
    if not _native_project(ya_text):
        try:
            build_dir, target_name, expected_archive = _prepare_compatible_project(
                project_dir, ya_text
            )
            if not _has_option(ymake_args, "-b", "-build"):
                ymake_args = ["-b", target_name, *ymake_args]
        except Exception as exc:
            print(f"[ymake] prepare failed: {exc}", file=sys.stderr)
            return 1

    def run(extra: list[str]):
        return subprocess.run(
            [ymake, *extra, *ymake_args],
            cwd=build_dir,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )

    proc = run([])
    output = (proc.stdout or "") + "\n" + (proc.stderr or "")
    failed = proc.returncode != 0 or bool(re.search(r"(?m)^.*\berror:", output))
    if (
        not failed
        and expected_archive is not None
        and not expected_archive.is_file()
    ):
        failed = True
    if failed and not _has_option(ymake_args, "-v"):
        # Verbose debug is expensive on success; only pay for it to surface
        # swallowed build exceptions when the quiet run fails or a target
        # archive was not produced.
        debug = run(["-v", "D"])
        output = (debug.stdout or "") + "\n" + (debug.stderr or "")
    lines = _clean_lines(output)
    if failed:
        for line in lines[-80:]:
            print(line, file=sys.stderr)
        if proc.returncode != 0:
            print(
                f"[ymake] build failed in {build_dir} (rc={proc.returncode})",
                file=sys.stderr,
            )
        else:
            print(
                f"[ymake] build failed in {build_dir}: expected archive "
                f"{expected_archive} was not produced",
                file=sys.stderr,
            )
        return proc.returncode or 1
    for line in lines[-5:]:
        print(line)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
