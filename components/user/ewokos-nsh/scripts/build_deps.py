#!/usr/bin/env python3
# Rebuild cached NSH runtime / OS-Anything helper Rust static libraries.
# Invoked by `osa build` through the ewokos-nsh component prebuild hook.
from __future__ import annotations

import filecmp
import hashlib
import json
import os
import shutil
import stat
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
CACHE_ROOT = ROOT / ".cache" / "third_party"
OUT_DIR = CACHE_ROOT / "ewokos-nsh" / "osa-libs"
TARGET = "aarch64-unknown-linux-musl"
RUNTIME_ARCH = OUT_DIR / "libnsh_ewokos_runtime.a"
HELPER_ARCH = OUT_DIR / "libnsh_osa_helper.a"
RUSTFLAGS = (
    "-C linker-flavor=ld.lld "
    "-C link-arg=--unresolved-symbols=ignore-all "
    "-C link-arg=--allow-shlib-undefined "
    "-C target-feature=-crt-static "
    "-C panic=abort "
    "-C relocation-model=pic "
    "--cfg rustix_use_libc"
)
CFLAGS = (
    "-march=armv8-a -mno-outline-atomics -O2 -D_GNU_SOURCE "
    "-D_POSIX_THREADS=1 -D_POSIX_MONOTONIC_CLOCK=1 -D_POSIX_TIMERS=1"
)


def _info(message: str) -> None:
    print(f"[osa] {message}", file=sys.stderr, flush=True)


def _find_tool(names: tuple[str, ...], env_key: str | None = None) -> str | None:
    if env_key:
        value = os.environ.get(env_key)
        if value:
            return value
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    tool_dirs = [
        Path(os.environ.get("OSA_TOOLCHAIN_DIR", "")) if os.environ.get(
            "OSA_TOOLCHAIN_DIR") else None,
        Path(r"E:\soft\msys2\ucrt64\bin"),
        Path(r"C:\msys64\ucrt64\bin"),
        Path(r"E:\soft\msys2\mingw64\bin"),
        Path(r"C:\msys64\mingw64\bin"),
    ]
    for directory in tool_dirs:
        if not directory or not directory.is_dir():
            continue
        for name in names:
            for suffix in ("", ".exe", ".EXE"):
                candidate = directory / f"{name}{suffix}"
                if candidate.is_file():
                    return str(candidate)
    return None


def _tool(name: str, env_key: str | None = None) -> str:
    found = _find_tool((name,), env_key)
    if not found:
        raise RuntimeError(f"required tool not found: {name}")
    return found


def _cargo_args() -> list[str]:
    args = ["--offline"]
    rsproxy = Path.home() / ".cargo" / "registry" / "src" / "rsproxy.cn-e3de039b2554c837"
    if rsproxy.is_dir():
        args += [
            "--config",
            'source.crates-io.replace-with="rsproxy"',
            "--config",
            'source.rsproxy.registry="sparse+https://rsproxy.cn/index/"',
        ]
    return args


def _run(command: list[str], *, cwd: Path, env: dict[str, str] | None = None) -> None:
    result = subprocess.run(command, cwd=cwd, env=env)
    if result.returncode != 0:
        raise RuntimeError(
            f"command failed ({result.returncode}): {' '.join(command)}"
        )


def _copy_if_changed(source: Path, target: Path) -> None:
    if target.is_file() and filecmp.cmp(source, target, shallow=False):
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, target)
    _info(f"updated {target.relative_to(ROOT)}")


def _state_hash(extra: list[Path], roots: list[Path]) -> str:
    digest = hashlib.sha256()
    digest.update(CFLAGS.encode("utf-8"))
    digest.update(b"\0")
    digest.update(RUSTFLAGS.encode("utf-8"))
    digest.update(b"\0")
    seen: set[Path] = set()
    files: list[Path] = []
    for raw_root in [Path(__file__), *extra, *roots]:
        root = raw_root.resolve()
        if root.is_file():
            candidates = [root]
        elif root.is_dir():
            candidates = [
                path
                for path in sorted(root.rglob("*"))
                if path.is_file()
                and not any(
                    part in {"target", ".git", "__pycache__", ".DS_Store"}
                    for part in path.relative_to(root).parts
                )
            ]
        else:
            continue
        for path in candidates:
            if path in seen:
                continue
            seen.add(path)
            files.append(path)
    for path in files:
        try:
            rel = path.relative_to(ROOT).as_posix()
        except ValueError:
            rel = str(path)
        digest.update(rel.encode("utf-8"))
        digest.update(b"\0")
        with path.open("rb") as handle:
            for chunk in iter(lambda: handle.read(1024 * 1024), b""):
                digest.update(chunk)
        digest.update(b"\0")
    return digest.hexdigest()


def _up_to_date(archive: Path, stamp: Path, expected: str) -> bool:
    if not archive.is_file() or not stamp.is_file():
        return False
    try:
        data = json.loads(stamp.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return False
    return (
        data.get("hash") == expected
        and data.get("size") == archive.stat().st_size
    )


def _write_stamp(stamp: Path, archive: Path, expected: str) -> None:
    stamp.write_text(
        json.dumps({"hash": expected, "size": archive.stat().st_size}, sort_keys=True)
        + "\n",
        encoding="utf-8",
    )


def _musl_include_dirs() -> list[Path]:
    harness = str(ROOT / "harness")
    if harness not in sys.path:
        sys.path.insert(0, harness)
    from osa import spec, thirdparty

    component = spec.load_component(ROOT, "musl")
    component_dir = spec.component_dir(ROOT, "musl")
    source = thirdparty.ensure_component_source(ROOT, component, component_dir)
    port = component_dir / "port"
    return [
        port / "include" / "aarch64",
        source / "arch" / "aarch64",
        source / "arch" / "generic",
        source / "include",
    ]


def _find_runtime_root() -> Path | None:
    candidates = [
        path
        for path in sorted(CACHE_ROOT.glob("ewokos-desktop-*"))
        if (path / "nsh" / "runtime" / "Cargo.toml").is_file()
        and (path / "nsh" / "runtime" / "ewok_abi" / "ewok_compat.h").is_file()
    ]
    if not candidates:
        return None
    candidates.sort(key=lambda path: path.stat().st_mtime, reverse=True)
    return candidates[0]


def _patch_file(path: Path, anchor: str, addition: str, marker: str) -> None:
    text = path.read_bytes().decode("utf-8")
    if marker in text:
        return
    if anchor not in text:
        raise RuntimeError(f"cannot patch {path}: expected anchor not found")
    text = text.replace(anchor, anchor + addition, 1)
    path.write_bytes(text.encode("utf-8"))


def _patch_runtime(runtime_root: Path) -> None:
    _patch_file(
        runtime_root / "nsh" / "runtime" / "src" / "desk_ffi.rs",
        "    /// Negotiated server Desk Protocol version `(major << 16) | minor`.\n"
        "    pub server_version: u32,\n",
        "    /// Live compositor frame rate (frames presented in the last second).\n"
        "    pub compositor_fps: u32,\n",
        "pub compositor_fps: u32",
    )
    _patch_file(
        runtime_root / "nsh" / "runtime" / "src" / "services.rs",
        '            "activeSubsurfaces": g.active_subsurfaces,\n',
        '            "fps": g.compositor_fps,\n',
        '"fps": g.compositor_fps',
    )


def _linker_wrapper(python: str, linker_py: Path) -> Path:
    tools_dir = CACHE_ROOT / "ewokos-nsh" / "tools"
    tools_dir.mkdir(parents=True, exist_ok=True)
    if os.name == "nt":
        wrapper = tools_dir / "rust-lld-linker.cmd"
        content = f'@echo off\r\n"{python}" "{linker_py}" %*\r\n'
        wrapper.write_bytes(content.encode("utf-8"))
        return wrapper
    wrapper = tools_dir / "rust-lld-linker"
    content = f'#!/bin/sh\nexec "{python}" "{linker_py}" "$@"\n'
    wrapper.write_bytes(content.encode("utf-8"))
    wrapper.chmod(wrapper.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    return wrapper


def _build_runtime() -> None:
    runtime_root = _find_runtime_root()
    if runtime_root is None:
        if RUNTIME_ARCH.is_file():
            _info(f"nsh runtime source not found; keeping {RUNTIME_ARCH.relative_to(ROOT)}")
            return
        raise RuntimeError(
            f"nsh runtime source and prebuilt {RUNTIME_ARCH.relative_to(ROOT)} not found"
        )

    _patch_runtime(runtime_root)

    linker_script = ROOT / "components" / "user" / "ewokos-nsh" / "scripts" / "rust_lld_linker.py"
    musl_includes = _musl_include_dirs()
    runtime_inputs = [
        runtime_root / "Cargo.toml",
        runtime_root / "Cargo.lock",
        runtime_root / ".cargo",
        runtime_root / "rust-toolchain.toml",
        runtime_root / "nsh" / "runtime",
        runtime_root / "nsh" / "platform",
        CACHE_ROOT / "ewokos-nsh" / "crates",
    ]
    runtime_state = _state_hash([linker_script, *musl_includes], runtime_inputs)
    runtime_stamp = OUT_DIR / ".libnsh_ewokos_runtime.stamp"
    if _up_to_date(RUNTIME_ARCH, runtime_stamp, runtime_state):
        _info(f"{RUNTIME_ARCH.relative_to(ROOT)} is up to date; skipping cargo")
        return

    cc_override = os.environ.get("CC_aarch64_unknown_linux_musl")
    if cc_override:
        cc = cc_override
    else:
        cc = _find_tool((
            "aarch64-none-elf-gcc",
            "aarch64-linux-gnu-gcc",
            "aarch64-linux-musl-gcc",
            "clang",
        ))
        if not cc:
            raise RuntimeError(
                "required tool not found: aarch64-none-elf-gcc or clang"
            )
    ar_override = os.environ.get("AR_aarch64_unknown_linux_musl")
    if ar_override:
        ar = ar_override
    else:
        ar = _find_tool(("aarch64-none-elf-ar", "llvm-ar", "ar"))
        if not ar:
            raise RuntimeError(
                "required tool not found: aarch64-none-elf-ar or llvm-ar"
            )
    cargo = _tool("cargo")
    cc_is_clang = "clang" in Path(cc).name.lower()
    cc_cmd = [cc]
    if cc_is_clang:
        cc_cmd.append("--target=aarch64-unknown-linux-musl")
    if cc_is_clang:
        sysroot = ""
    else:
        sysroot = subprocess.check_output(
            [cc, "-print-sysroot"], text=True, encoding="utf-8"
        ).strip()
    gcc_include = subprocess.check_output(
        [*cc_cmd, "-print-file-name=include"],
        text=True, encoding="utf-8"
    ).strip()
    include_dirs = list(musl_includes)
    if gcc_include:
        include_dirs.append(Path(gcc_include))

    def include_flag(path: Path) -> str:
        text = str(path)
        return f'-I"{text}"' if " " in text else f"-I{text}"

    def clang_include(path: Path) -> str:
        return f'-isystem "{path}"' if " " in str(path) else f"-isystem {path}"

    bindgen_args = ["--target=aarch64-unknown-linux-musl"]
    bindgen_args += [clang_include(path) for path in include_dirs]

    env = os.environ.copy()
    env["CC_aarch64_unknown_linux_musl"] = cc
    env["AR_aarch64_unknown_linux_musl"] = ar
    cflags = CFLAGS + " " + " ".join(include_flag(path) for path in musl_includes)
    if cc_is_clang:
        cflags += " --target=aarch64-unknown-linux-musl"
    env["CFLAGS_aarch64_unknown_linux_musl"] = cflags
    env["BINDGEN_EXTRA_CLANG_ARGS"] = " ".join(bindgen_args)
    env["CARGO_TARGET_AARCH64_UNKNOWN_LINUX_MUSL_LINKER"] = str(
        _linker_wrapper(sys.executable, linker_script)
    )
    env["RUSTFLAGS"] = RUSTFLAGS

    _run(
        [
            cargo,
            "build",
            *_cargo_args(),
            "--release",
            "--target",
            TARGET,
            "-p",
            "nsh-ewokos-runtime",
            "--lib",
            "--no-default-features",
            "--features",
            "tsx",
        ],
        cwd=runtime_root,
        env=env,
    )
    built = runtime_root / "target" / TARGET / "release" / "libnsh_ewokos_runtime.a"
    if not built.is_file():
        raise RuntimeError(f"runtime build did not produce {built}")
    _copy_if_changed(built, RUNTIME_ARCH)
    _write_stamp(runtime_stamp, RUNTIME_ARCH, runtime_state)


def _build_helper() -> None:
    helper_dir = ROOT / "components" / "thirdparty" / "ewokos-desktop" / "port" / "nsh_osa_helper"
    manifest = helper_dir / "Cargo.toml"
    if not manifest.is_file():
        return
    helper_state = _state_hash([], [helper_dir])
    helper_stamp = OUT_DIR / ".libnsh_osa_helper.stamp"
    if _up_to_date(HELPER_ARCH, helper_stamp, helper_state):
        _info(f"{HELPER_ARCH.relative_to(ROOT)} is up to date; skipping cargo")
        return

    cargo = _tool("cargo")
    target_dir = CACHE_ROOT / "ewokos-nsh" / "osa-helper-target"
    env = os.environ.copy()
    env["CARGO_TARGET_DIR"] = str(target_dir)
    lock_file = helper_dir / "Cargo.lock"
    had_lock = lock_file.is_file()
    try:
        _run(
            [
                cargo,
                "build",
                *_cargo_args(),
                "--release",
                "--target",
                TARGET,
                "--manifest-path",
                str(manifest),
            ],
            cwd=ROOT,
            env=env,
        )
    finally:
        if not had_lock and lock_file.is_file():
            lock_file.unlink()
    built = target_dir / TARGET / "release" / "libnsh_osa_helper.a"
    if not built.is_file():
        raise RuntimeError(f"helper build did not produce {built}")
    _copy_if_changed(built, HELPER_ARCH)
    _write_stamp(helper_stamp, HELPER_ARCH, helper_state)


def main() -> int:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    _build_runtime()
    _build_helper()
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        print(f"error: {exc}", file=sys.stderr)
        raise SystemExit(1)
