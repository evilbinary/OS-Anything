# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-28
#
# Host-native simulated OS builder.  Used by the sim family when a profile
# explicitly selects build.user_backend=host.  Low-level *-sim components,
# the reused kernel-posix/process/posix/vfs/loader-elf stack and boot-sim
# are linked into one native executable; user applications are compiled as
# host-architecture ELF images and stored in a real OAFS2 image filesystem.

from __future__ import annotations

import hashlib
import json
import os
import platform
import shlex
import shutil
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path

from .. import (
    assembly,
    builder,
    compile_pool,
    image_config,
    oafs2_image,
    spec,
    util,
)

EXTRA_BIN_DIRS = [
    Path(r"E:\soft\msys2\ucrt64\bin"),
    Path(r"C:\msys64\ucrt64\bin"),
    Path(r"E:\soft\msys2\mingw64\bin"),
    Path(r"C:\msys64\mingw64\bin"),
    Path(r"E:\soft\msys2\clangarm64\bin"),
    Path(r"C:\msys64\clangarm64\bin"),
    Path(r"E:\soft\msys2\usr\bin"),
    Path(r"C:\msys64\usr\bin"),
]

ARM64_BIN_DIRS = [
    Path(r"E:\soft\msys2\clangarm64\bin"),
    Path(r"C:\msys64\clangarm64\bin"),
]

BOOT_SCRIPT = (
    "echo shell-sim ok\n"
    "mkdir /tmp/demo\n"
    "echo from-shell > /tmp/demo/note\n"
    "cat /tmp/demo/note\n"
    "args one two\n"
    "echo pipe-args | cat\n"
    "ls /tmp\n"
    "pwd\n"
    "help\n"
    "echo shell-smoke done\n"
    "poweroff\n"
)


FINGERPRINT_SUFFIXES = {
    ".c", ".h", ".m", ".mm", ".S", ".s", ".ld", ".rs", ".toml", ".yml",
    ".yaml", ".py", ".csv", ".bin", ".img", ".patch", ".inc",
}


def _write_bytes_if_changed(path: Path, data: bytes) -> bool:
    try:
        if path.is_file() and path.read_bytes() == data:
            return False
    except OSError:
        pass
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return True


def _write_image_if_changed(path: Path, files: list[tuple[str, bytes]]) -> None:
    tmp = path.with_name(path.name + ".tmp")
    if tmp.exists():
        tmp.unlink()
    oafs2_image.format_disk(tmp, files)
    try:
        data = tmp.read_bytes()
        _write_bytes_if_changed(path, data)
    finally:
        if tmp.exists():
            tmp.unlink()


def _tool_identity(tool: str | None) -> bytes:
    if not tool:
        return b""
    try:
        path = Path(tool).resolve()
        stat = path.stat()
        return f"{path}:{stat.st_size}:{stat.st_mtime_ns}".encode("utf-8")
    except OSError:
        return str(tool).encode("utf-8")


def _build_fingerprint(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    implementation_name: str,
    host_cc: str,
    module_tools: dict,
) -> str:
    digest = hashlib.sha256()

    def add(label: str, data: bytes) -> None:
        digest.update(label.encode("utf-8"))
        digest.update(b"\0")
        digest.update(data)
        digest.update(b"\0")

    meta = {
        "family": family,
        "system": system,
        "plan": plan,
        "toolchain": toolchain,
        "implementation": implementation_name,
    }
    add(
        "meta",
        json.dumps(meta, sort_keys=True, ensure_ascii=False, default=str).encode(
            "utf-8"
        ),
    )
    add("host", f"{os.name}:{sys.platform}:{platform.machine()}".encode("utf-8"))
    add("tool:host_cc", _tool_identity(host_cc))
    add("tool:module_cc", _tool_identity(module_tools.get("cc")))
    add("tool:module_ld", _tool_identity(module_tools.get("ld")))
    for base_name in ("components", "harness/osa"):
        base = root / base_name
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            if not path.is_file() or path.suffix not in FINGERPRINT_SUFFIXES:
                continue
            rel_parts = path.relative_to(base).parts
            if any(
                part.startswith(".") or part == "__pycache__" for part in rel_parts
            ):
                continue
            add(path.relative_to(root).as_posix(), path.read_bytes())
    return digest.hexdigest()


def _command_signature(command: list[str], tool: str | None = None) -> str:
    digest = hashlib.sha256()
    for arg in command:
        digest.update(str(arg).encode("utf-8"))
        digest.update(b"\0")
    if tool:
        digest.update(_tool_identity(tool))
    return digest.hexdigest()


def _link_cache_hit(
    output: Path,
    marker: Path,
    signature: str,
    inputs: list[Path],
) -> bool:
    try:
        if not output.is_file() or output.stat().st_size == 0:
            return False
        if marker.read_text(encoding="utf-8").strip() != signature:
            return False
        output_mtime = output.stat().st_mtime_ns
        for path in inputs:
            if path.stat().st_mtime_ns > output_mtime:
                return False
        return True
    except OSError:
        return False


def _host_arch() -> str:
    machine = platform.machine().lower()
    if machine in ("amd64", "x86_64", "x64"):
        return "x86_64"
    if machine in ("arm64", "aarch64"):
        return "arm64"
    return machine


def _find_program(env: dict, names: list[str], extra_dirs: list[Path] | None = None) -> str | None:
    explicit = env.get("CC") if names and names[0] == "gcc" else None
    if explicit and explicit in names:
        return explicit
    path = env.get("PATH", "")
    for name in names:
        found = shutil.which(name, path=path)
        if found:
            return found
    dirs: list[Path] = []
    if _host_arch() == "arm64":
        dirs.extend(ARM64_BIN_DIRS)
    dirs.extend(EXTRA_BIN_DIRS)
    if extra_dirs:
        dirs.extend(extra_dirs)
    for directory in dirs:
        for name in names:
            for candidate in (directory / name, directory / f"{name}.exe"):
                if candidate.is_file():
                    return str(candidate)
    return None


def _host_component_sources(
    comp_dir: Path,
    doc: dict,
    implementation_name: str,
    arch: str,
) -> tuple[list[Path], list[Path]]:
    def resolve(rel: object) -> Path:
        text = spec.expand_path_variables(rel, arch=arch)
        return (comp_dir / text).resolve()

    impls = doc.get("implementations") or {}
    name = implementation_name
    if name == "default" and "host" in impls:
        name = "host"
    impl = impls.get(name) or impls.get("default") or {}
    arch_impl = impl.get(arch) if isinstance(impl.get(arch), dict) else {}
    sources: list[Path] = []
    main_source = arch_impl.get("source") or impl.get("source")
    if main_source:
        sources.append(resolve(main_source))
    source_list = arch_impl.get("sources")
    if source_list is None:
        source_list = impl.get("sources") or []
    source_list = list(source_list)
    platform_sources = impl.get("platform_sources") or {}
    arch_platform_sources = arch_impl.get("platform_sources") or {}
    if isinstance(platform_sources, dict):
        if sys.platform == "darwin":
            platform_key = "darwin"
        elif os.name == "nt":
            platform_key = "win32"
        else:
            platform_key = "linux"
        source_list.extend(platform_sources.get(platform_key) or [])
        if isinstance(arch_platform_sources, dict):
            source_list.extend(arch_platform_sources.get(platform_key) or [])
    for rel in source_list:
        sources.append(resolve(rel))
    includes: list[Path] = []
    default_include = comp_dir / "include"
    if default_include.is_dir():
        includes.append(default_include.resolve())
    for rel in [
        *(impl.get("include") or []),
        *(arch_impl.get("include") or []),
    ]:
        inc = resolve(rel)
        if inc.is_dir():
            includes.append(inc)
    return sources, includes


def _host_ident(text: str) -> str:
    return "".join(ch if ch.isalnum() or ch == "_" else "_" for ch in str(text))


def _parse_metrics(stdout: str):
    import json

    for line in reversed(stdout.splitlines()):
        line = line.strip()
        if not line:
            continue
        try:
            return json.loads(line)
        except json.JSONDecodeError:
            continue
    return None


def _blob_section() -> str:
    if os.name == "nt":
        return '.section .rdata,"dr"'
    if sys.platform == "darwin":
        return ".section __TEXT,__const"
    return ".section .rodata"


def _blob_labels(asm_name: str, c_symbol: str) -> str:
    # Mach-O C symbols carry a leading underscore; the asm labels must match.
    prefix = "_" if sys.platform == "darwin" else ""
    symbol = f"{prefix}{c_symbol}"
    end_symbol = f"{symbol}_end"
    return (
        f"{_blob_section()}\n"
        f".globl {symbol}\n"
        f"{symbol}:\n"
        f'.incbin "{asm_name}"\n'
        f".globl {end_symbol}\n"
        f"{end_symbol}:\n"
        ".text\n"
    )


def _darwin_lld_dirs() -> list[Path]:
    dirs = [
        Path("/opt/homebrew/opt/llvm/bin"),
        Path("/usr/local/opt/llvm/bin"),
        Path("/opt/local/libexec/llvm/bin"),
    ]
    rustup = Path.home() / ".rustup" / "toolchains"
    if rustup.is_dir():
        for gcc_ld in sorted(rustup.glob("*/lib/rustlib/*/bin/gcc-ld")):
            dirs.append(gcc_ld)
    return dirs


def _elf_module_tools(env: dict) -> dict:
    clang = _find_program(env, ["clang"])
    lld = _find_program(
        env,
        ["ld.lld", "lld"],
        _darwin_lld_dirs() if sys.platform == "darwin" else None,
    )
    arch = _host_arch()
    flags = [
        "-ffreestanding",
        "-fno-stack-protector",
        "-fno-asynchronous-unwind-tables",
        "-fno-unwind-tables",
        "-fno-pic",
        "-fno-pie",
        "-O2",
        "-fno-strict-aliasing",
        "-D_POSIX_C_SOURCE=200809L",
        "-D_XOPEN_SOURCE=700",
    ]
    if os.name == "nt":
        if not clang or not lld:
            raise RuntimeError("host ELF module build needs clang and ld.lld")
        compile_flags = list(flags)
        if arch == "arm64":
            elf_target = "aarch64-pc-windows-elf"
            lld_machine = "aarch64elf"
        else:
            elf_target = "x86_64-pc-windows-elf"
            lld_machine = "elf_x86_64"
            compile_flags.append("-mno-stack-arg-probe")
        return {
            "mode": "lld",
            "cc": clang,
            "ld": lld,
            "compile": [f"--target={elf_target}", *compile_flags],
            "link": [lld, "-m", lld_machine, "--strip-all"],
        }
    if sys.platform == "darwin":
        if clang and lld:
            triple = "aarch64-unknown-none-elf" if arch == "arm64" else "x86_64-unknown-none-elf"
            return {
                "mode": "lld",
                "cc": clang,
                "ld": lld,
                "compile": [f"--target={triple}", *flags],
                "link": [lld, "--strip-all"],
            }
        raise RuntimeError("host ELF module build on macOS needs clang and ld.lld")
    # Linux / other POSIX hosts: prefer clang + ld.lld, fall back to gcc ELF.
    if clang and lld:
        return {
            "mode": "lld",
            "cc": clang,
            "ld": lld,
            "compile": flags,
            "link": [lld, "--strip-all"],
        }
    cc = _find_program(env, ["gcc", "clang", "cc"])
    if not cc:
        raise RuntimeError("no C compiler found for host ELF modules")
    return {
        "mode": "cc",
        "cc": cc,
        "ld": cc,
        "compile": flags,
        "link": [cc, "-nostdlib", "-no-pie"],
    }


def _write_response_file(path: Path, args: list[str]) -> None:
    lines: list[str] = []
    for arg in args:
        text = str(arg).replace("\\", "/")
        if any(ch.isspace() for ch in text) or '"' in text:
            text = '"' + text.replace('"', '\\"') + '"'
        lines.append(text)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def _write_linker_script(path: Path, base: int) -> None:
    text = f"""ENTRY(oa_sim_entry)
sim_syscall_trap = 0x50FF0000;
SECTIONS {{
  . = 0x{base:08X};
  .text : {{ *(.text*) }}
  .rodata : {{ *(.rodata*) *(.srodata*) }}
  .data : {{ *(.data*) *(.sdata*) }}
  .bss : {{ *(.bss*) *(.sbss*) *(COMMON) }}
  /DISCARD/ : {{ *(.comment) *(.note*) *(.eh_frame*) *(.pdata*) *(.xdata*) *(.llvm_addrsig) }}
}}
"""
    util.write_text_if_changed(path, text)


def build(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str = "default",
    progress: Callable[[int, str], None] | None = None,
    jobs: int | None = None,
) -> dict:
    root = Path(root)
    out_dir = Path(out_dir)
    name = system["metadata"]["name"]
    version = system["metadata"]["version"]
    sim_dir = out_dir / (
        "sim" if implementation_name == "default" else f"sim-{implementation_name}"
    )
    build_dir = out_dir / "build" / "host-os"
    build_dir.mkdir(parents=True, exist_ok=True)
    modules_dir = build_dir / "modules"
    modules_dir.mkdir(parents=True, exist_ok=True)
    sim_dir.mkdir(parents=True, exist_ok=True)

    def report(percent: int, label: str) -> None:
        if progress:
            progress(max(0, min(100, percent)), label)

    env = builder.build_env(build_dir)
    host_cc = _find_program(env, ["gcc", "clang", "cc"])
    log: list[str] = []
    log_path = build_dir / "build.log"

    def finish_error(message: str) -> dict:
        log.append(message)
        log_path.write_text("\n".join(log), encoding="utf-8")
        manifest = {
            "apiVersion": "osa/v0",
            "kind": "SimBundle",
            "system": name,
            "version": version,
            "target": system.get("target"),
            "family": plan.get("family"),
            "toolchain": plan.get("toolchain"),
            "implementation": implementation_name,
            "components": {},
            "built": 0,
            "skipped": 0,
            "ok": False,
            "launcher": {"ok": False, "error": message},
        }
        manifest_path = sim_dir / "manifest.yml"
        util.save_yaml(manifest_path, manifest)
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [message],
            "manifest": manifest,
            "manifest_path": str(manifest_path),
            "sim_dir": str(sim_dir),
            "launcher": manifest["launcher"],
        }

    if not host_cc:
        return finish_error("no host C compiler found (gcc/clang/cc)")
    try:
        workers = compile_pool.resolve_jobs(jobs)
    except ValueError as exc:
        return finish_error(str(exc))
    try:
        module_tools = _elf_module_tools(env)
    except Exception as exc:
        return finish_error(str(exc))
    module_cc = module_tools["cc"]

    arch = _host_arch()
    common_include = (root / "components" / "common" / "include").resolve()

    fingerprint = _build_fingerprint(
        root,
        family,
        system,
        plan,
        toolchain,
        implementation_name,
        host_cc,
        module_tools,
    )
    fingerprint_path = build_dir / "fingerprint.txt"
    binary_name = "sim.exe" if os.name == "nt" else "sim"
    binary = sim_dir / binary_name
    manifest_path = sim_dir / "manifest.yml"
    if (
        fingerprint_path.is_file()
        and manifest_path.is_file()
        and binary.is_file()
    ):
        try:
            cached_fingerprint = fingerprint_path.read_text(
                encoding="utf-8"
            ).strip()
            manifest = util.load_yaml(manifest_path)
        except Exception:
            cached_fingerprint = ""
            manifest = None
        if (
            cached_fingerprint == fingerprint
            and isinstance(manifest, dict)
            and manifest.get("ok") is True
            and (manifest.get("launcher") or {}).get("binary") == binary_name
        ):
            report(100, "缓存命中")
            return {
                "ok": True,
                "built": int(manifest.get("built") or 1),
                "skipped": 0,
                "cached": True,
                "errors": [],
                "manifest": manifest,
                "manifest_path": str(manifest_path),
                "sim_dir": str(sim_dir),
                "launcher": manifest.get("launcher"),
            }

    # Boot banner metadata (same generated header consumed by board boots).
    host_platform = plan.get("platform") or {
        "id": "host-sim",
        "firmware": "host-sim",
        "board": {
            "model": "Host native",
            "soc": f"{platform.system()} {arch}",
        },
        "cpu": {
            "model": arch if arch == "x86_64" else "aarch64",
            "cores": 4,
        },
    }
    info_header = build_dir / "oa_build_info.h"
    image_config.write_build_info_header(info_header, system, host_platform)

    verify_markers = [
        str(item)
        for item in ((system.get("verify") or {}).get("expect") or [])
        if str(item)
    ]
    verify_header = build_dir / "oa_sim_verify.h"
    if verify_markers:
        marker_list = ", ".join(
            image_config.c_string(item) for item in verify_markers
        )
        util.write_text_if_changed(
            verify_header,
            "/* Generated host-sim verify markers from the profile. */\n"
            "#ifndef OA_SIM_VERIFY_H\n"
            "#define OA_SIM_VERIFY_H\n"
            f"#define OA_SIM_VERIFY_MARKERS {{ {marker_list} }}\n"
            f"#define OA_SIM_VERIFY_MARKER_COUNT {len(verify_markers)}\n"
            "#endif\n",
        )
    elif verify_header.exists():
        verify_header.unlink()
    build_cfg = dict(family.get("build") or {})
    build_cfg.update(system.get("build") or {})
    boot_script = str(build_cfg.get("boot_script") or BOOT_SCRIPT)

    # The simulated OAFS2 image is mounted at /ext2 by the reused VFS.
    config_header = build_dir / "oa_app_config.generated.h"
    util.write_text_if_changed(
        config_header,
        "/* Generated for the host-sim system. */\n"
        "#ifndef OA_APP_CONFIG_GENERATED_H\n"
        "#define OA_APP_CONFIG_GENERATED_H\n"
        f'#define OA_APP_NAME "{name}"\n'
        "#define OA_APP_ENDPOINT 0\n"
        '#define OA_APP_ROOT_DEVICE ""\n'
        '#define OA_APP_ROOT_FS "oafs2"\n'
        '#define OA_APP_ROOT_PATH "/ext2"\n'
        "#endif\n",
    )

    # ------------------------------------------------------------------
    # Build host-architecture ELF user images.
    # ------------------------------------------------------------------
    report(3, "构建用户 ELF 镜像")

    libuser_dir = spec.component_dir(root, "libuser")
    libuser_doc = spec.load_component(root, "libuser")
    lib_impl = (libuser_doc.get("implementations") or {}).get("host") or {}
    if not lib_impl:
        return finish_error("libuser has no host backend implementation")
    lib_sources: list[Path] = []
    if lib_impl.get("source"):
        lib_sources.append((libuser_dir / lib_impl["source"]).resolve())
    for rel in lib_impl.get("sources") or []:
        lib_sources.append((libuser_dir / rel).resolve())
    module_includes: list[Path] = [
        common_include,
        (libuser_dir / "include").resolve(),
        (libuser_dir / "backend" / "host" / "include").resolve(),
        (root / "components" / "runtime" / "runtime-c" / "include").resolve(),
    ]
    lib_user = lib_impl.get("user") or {}
    for rel in [
        *(lib_user.get("include") or []),
        *(lib_impl.get("include") or []),
    ]:
        module_includes.append((libuser_dir / rel).resolve())
    runtime_c_dir = (root / "components" / "runtime" / "runtime-c").resolve()
    if "musl" not in [
        str(lib_id) for lib_id in spec.resolve_user_libs(build_cfg)
    ]:
        lib_sources += [
            (runtime_c_dir / "src" / "memory.c").resolve(),
            (runtime_c_dir / "src" / "string.c").resolve(),
        ]
    module_includes = list(dict.fromkeys(module_includes))

    def make_compile_job(
        src: Path,
        obj: Path,
        extra: list[str],
        cflags: list[str],
        includes: list[Path],
        label: str,
        error: str,
    ) -> compile_pool.CompileJob:
        command = [module_cc, *cflags]
        for inc in includes:
            if inc.is_dir():
                command += ["-I", str(inc)]
        command += [*extra, "-c", str(src), "-o", str(obj)]
        return compile_pool.CompileJob(command, label, error)

    def execute_compiles(
        jobs_list: list[compile_pool.CompileJob],
        label: str,
        base_percent: int,
        span_percent: int,
    ) -> list[compile_pool.CompileResult]:
        if not jobs_list:
            return []
        for job in jobs_list:
            log.append("$ " + " ".join(shlex.quote(part) for part in job.command))

        def on_complete(
            result: compile_pool.CompileResult, completed: int
        ) -> None:
            if result.output:
                log.append(result.output.rstrip())
            report(
                base_percent + int(span_percent * completed / len(jobs_list)),
                f"{label} {result.job.label}",
            )

        results = compile_pool.run_compiles(
            jobs_list,
            workers=workers,
            cwd=build_dir,
            env=env,
            on_complete=on_complete,
        )
        log_path.write_text("\n".join(log), encoding="utf-8")
        return results

    module_jobs: list[compile_pool.CompileJob] = []
    common_objs: list[Path] = []
    for idx, src in enumerate(lib_sources):
        if not src.is_file():
            return finish_error(f"module source not found: {src}")
        obj = modules_dir / f"common-{idx:03d}-{src.stem}.o"
        common_objs.append(obj)
        module_jobs.append(
            make_compile_job(
                src,
                obj,
                [],
                module_tools["compile"],
                module_includes,
                src.name,
                f"user ELF common compile failed: {src.name}",
            )
        )

    def resolve_download(message: str) -> None:
        log.append(message)
        report(3, message)

    user_lib_objs: list[Path] = []
    for lib_id in spec.resolve_user_libs(build_cfg):
        lib_id = str(lib_id)
        if lib_id == "libuser":
            continue
        lib_dir = spec.component_dir(root, lib_id)
        lib_doc = spec.load_component(root, lib_id)
        lib_impls = lib_doc.get("implementations") or {}
        lib_impl_name = implementation_name
        if lib_impl_name == "default" and "host" in lib_impls:
            lib_impl_name = "host"
        lib_impl = (
            lib_impls.get(lib_impl_name)
            or lib_impls.get("default")
            or {}
        )
        if not lib_impl:
            return finish_error(f"user lib {lib_id} has no implementation")
        lib_user = lib_impl.get("user") or {}
        lib_rel_sources: list[str] = []
        lib_main = lib_user.get("source") or lib_impl.get("source")
        if lib_main:
            lib_rel_sources.append(str(lib_main))
        lib_rel_sources.extend(
            str(item)
            for item in (lib_impl.get("sources") or lib_user.get("sources") or [])
        )
        lib_rel_sources = list(dict.fromkeys(lib_rel_sources))
        if not lib_rel_sources:
            return finish_error(f"user lib {lib_id} has no source")
        public_includes: list[Path] = []
        for rel in lib_user.get("include") or []:
            public_includes.append(
                spec.resolve_component_path(
                    root,
                    lib_dir,
                    lib_doc,
                    rel,
                    progress=resolve_download,
                    arch=arch).resolve()
            )
        if (lib_dir / "include").is_dir():
            public_includes.append((lib_dir / "include").resolve())
        private_includes: list[Path] = []
        for rel in lib_impl.get("include") or []:
            private_includes.append(
                spec.resolve_component_path(
                    root,
                    lib_dir,
                    lib_doc,
                    rel,
                    progress=resolve_download,
                    arch=arch).resolve()
            )
        if lib_user.get("include_first"):
            for inc in reversed(public_includes):
                if inc not in module_includes:
                    module_includes.insert(0, inc)
        else:
            for inc in public_includes:
                if inc not in module_includes:
                    module_includes.append(inc)
        lib_compile_includes = list(
            dict.fromkeys([*private_includes, *module_includes])
        )
        lib_ident = _host_ident(lib_id)
        for idx, rel in enumerate(lib_rel_sources):
            src = spec.resolve_component_path(
                root,
                lib_dir,
                lib_doc,
                rel,
                progress=resolve_download,
                arch=arch).resolve()
            if not src.is_file():
                return finish_error(f"user lib {lib_id}: source not found: {src}")
            obj = modules_dir / f"lib-{lib_ident}-{idx:03d}-{src.stem}.o"
            user_lib_objs.append(obj)
            module_jobs.append(
                make_compile_job(
                    src,
                    obj,
                    [],
                    module_tools["compile"],
                    lib_compile_includes,
                    f"{lib_id}:{src.name}",
                    f"user lib {lib_id} compile failed: {src.name}",
                )
            )

    module_includes = list(dict.fromkeys(module_includes))

    def collect_provider_assets(
        provider_id: str,
        providers: dict[str, str],
        seen: set[str],
        sources: list[Path],
        includes: list[Path],
    ) -> None:
        if provider_id in seen:
            return
        seen.add(provider_id)
        try:
            provider_doc = spec.load_component(root, provider_id)
        except Exception:
            return
        impl = (provider_doc.get("implementations") or {}).get("default") or {}
        if not impl:
            return
        provider_dir = spec.component_dir(root, provider_id)
        arch_impl = impl.get(arch) if isinstance(impl.get(arch), dict) else {}
        user_impl = impl.get("user") or {}
        if user_impl:
            role = str(provider_doc.get("role") or "")
            if role in ("service", "driver"):
                rels = [
                    user_impl.get("source"),
                    *(user_impl.get("sources") or []),
                ]
                for rel in rels:
                    if not rel:
                        continue
                    path = spec.resolve_component_path(
                        root,
                        provider_dir,
                        provider_doc,
                        rel,
                        progress=resolve_download,
                        arch=arch,
                    ).resolve()
                    if path not in sources:
                        sources.append(path)
            for rel in [
                *(user_impl.get("include") or []),
                *(arch_impl.get("include") or []),
            ]:
                inc = spec.resolve_component_path(
                    root,
                    provider_dir,
                    provider_doc,
                    rel,
                    progress=resolve_download,
                    arch=arch,
                ).resolve()
                if inc.is_dir() and inc not in includes:
                    includes.append(inc)
            default_inc = provider_dir / "include"
            if default_inc.is_dir():
                default_inc = default_inc.resolve()
                if default_inc not in includes:
                    includes.append(default_inc)
        for interface_id in provider_doc.get("requires") or []:
            next_id = providers.get(str(interface_id))
            if next_id:
                collect_provider_assets(
                    next_id, providers, seen, sources, includes
                )

    apps = assembly.user_apps(plan.get("assembly") or {})
    if not apps:
        return finish_error("host-os profile has no user apps")

    app_entries: list[dict] = []
    for app_index, app in enumerate(apps):
        app_id = str(app["id"])
        ident = _host_ident(app_id)
        comp_id = str(app["component"])
        comp_dir = spec.component_dir(root, comp_id)
        doc = spec.load_component(root, comp_id)
        impls = doc.get("implementations") or {}
        impl = impls.get(implementation_name) or impls.get("default") or {}
        user_impl = impl.get("user") or {}
        app_main = user_impl.get("source") or impl.get("source")
        app_sources = [app_main] if app_main else []
        app_sources += list(user_impl.get("sources") or impl.get("sources") or [])
        if not app_sources:
            return finish_error(f"user app {app_id} has no source")
        app_objs: list[Path] = []
        app_includes = list(module_includes)
        for rel in [
            *(impl.get("include") or []),
            *(user_impl.get("include") or []),
        ]:
            inc = spec.resolve_component_path(
                root, comp_dir, doc, rel, arch=arch
            ).resolve()
            if inc.is_dir():
                app_includes.append(inc)
        if (comp_dir / "include").is_dir():
            app_includes.append((comp_dir / "include").resolve())
        provider_sources: list[Path] = []
        provider_includes: list[Path] = []
        providers = assembly.providers_for(
            plan.get("assembly") or {}, app_id
        )
        seen_providers: set[str] = set()
        for interface_id in doc.get("requires") or []:
            provider_id = providers.get(str(interface_id))
            if provider_id:
                collect_provider_assets(
                    provider_id,
                    providers,
                    seen_providers,
                    provider_sources,
                    provider_includes,
                )
        for inc in provider_includes:
            if inc not in app_includes:
                app_includes.append(inc)
        for rel in app_sources:
            src = spec.resolve_component_path(
                root, comp_dir, doc, rel, arch=arch
            ).resolve()
            if not src.is_file():
                return finish_error(f"user app {app_id}: source not found: {src}")
            obj = modules_dir / f"app-{ident}-{src.stem}.o"
            app_objs.append(obj)
            module_jobs.append(
                make_compile_job(
                    src,
                    obj,
                    [f"-Dmain=oa_app_{ident}_main"],
                    module_tools["compile"],
                    app_includes,
                    f"{app_id}:{src.name}",
                    f"user app {app_id} compile failed: {src.name}",
                )
            )
        provider_objs: list[Path] = []
        for idx, src in enumerate(provider_sources):
            if not src.is_file():
                return finish_error(
                    f"user app {app_id}: provider source not found: {src}"
                )
            obj = modules_dir / f"prov-{ident}-{idx:03d}-{src.stem}.o"
            provider_objs.append(obj)
            module_jobs.append(
                make_compile_job(
                    src,
                    obj,
                    [],
                    module_tools["compile"],
                    app_includes,
                    f"{app_id}:provider:{src.name}",
                    f"user app {app_id} provider compile failed: {src.name}",
                )
            )

        entry_c = modules_dir / f"{ident}_entry.c"
        util.write_text_if_changed(
            entry_c,
            "/* Generated user ELF entry. */\n"
            '#include "libuser.h"\n'
            f"extern int oa_app_{ident}_main(int, char **, char **);\n"
            "extern void __oa_musl_init(long, char **, char **)\n"
            "    __attribute__((__weak__));\n"
            "void oa_sim_entry(int argc, char **argv, char **envp) {\n"
            "    if (__oa_musl_init) {\n"
            "        __oa_musl_init(argc, argv, envp);\n"
            "    }\n"
            f"    int rc = oa_app_{ident}_main(argc, argv, envp);\n"
            "    oa_exit(rc);\n"
            "}\n",
        )
        entry_obj = modules_dir / f"{ident}_entry.o"
        module_jobs.append(
            make_compile_job(
                entry_c,
                entry_obj,
                [],
                module_tools["compile"],
                app_includes,
                f"{ident}_entry.c",
                f"user app {app_id} entry compile failed",
            )
        )

        base = 0x51400000 + app_index * 0x400000
        if base + 0x400000 > 0x54000000:
            return finish_error("too many user apps for ELF slot window")
        script = modules_dir / f"{ident}.ld"
        _write_linker_script(script, base)
        elf_path = modules_dir / f"{ident}.elf"
        app_entries.append(
            {
                "id": app_id,
                "base": base,
                "script": script,
                "elf_path": elf_path,
                "app_objs": app_objs,
                "provider_objs": provider_objs,
                "entry_obj": entry_obj,
            }
        )

    module_results = execute_compiles(module_jobs, "编译用户程序", 3, 14)
    for result in module_results:
        if result.returncode != 0:
            return finish_error(f"{result.job.error}: {result.output[-1200:]}")

    report(18, "链接用户 ELF")
    modules: list[dict] = []
    link_tool = module_tools.get("ld") or module_cc
    for info in app_entries:
        app_id = info["id"]
        script = info["script"]
        elf_path = info["elf_path"]
        link_cmd = [*module_tools["link"]]
        if module_tools["mode"] == "lld":
            link_cmd += ["-T", str(script), "-o", str(elf_path)]
        else:
            link_cmd += [f"-Wl,-T,{script}", "-o", str(elf_path)]
        link_objects = [
            *common_objs,
            *user_lib_objs,
            *info["provider_objs"],
            *info["app_objs"],
            info["entry_obj"],
        ]
        link_inputs = [*link_objects, script]
        link_cmd += [str(path) for path in link_objects]
        signature = _command_signature(link_cmd, link_tool)
        marker = elf_path.with_suffix(".link.cmd")
        if not _link_cache_hit(elf_path, marker, signature, link_inputs):
            if elf_path.exists():
                elf_path.unlink()
            rsp_path = elf_path.with_suffix(".rsp")
            _write_response_file(rsp_path, [str(path) for path in link_objects])
            run_cmd = [*module_tools["link"]]
            if module_tools["mode"] == "lld":
                run_cmd += ["-T", str(script), "-o", str(elf_path)]
            else:
                run_cmd += [f"-Wl,-T,{script}", "-o", str(elf_path)]
            run_cmd.append(f"@{rsp_path}")
            log.append(
                "$ " + " ".join(shlex.quote(part) for part in run_cmd)
                + f"  # {len(link_objects)} objects via response file"
            )
            proc = subprocess.run(
                run_cmd,
                cwd=build_dir,
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if proc.stdout:
                log.append(proc.stdout.rstrip())
            if proc.stderr:
                log.append(proc.stderr.rstrip())
            log_path.write_text("\n".join(log), encoding="utf-8")
            if proc.returncode != 0 or not elf_path.is_file():
                tail = (proc.stdout or "") + (proc.stderr or "")
                return finish_error(
                    f"user ELF link failed for {app_id}: {tail[-1200:]}"
                )
            marker.write_text(signature + "\n", encoding="utf-8")
        elf_bytes = elf_path.read_bytes()
        if len(elf_bytes) > 2 * 1024 * 1024:
            return finish_error(
                f"user ELF {app_id} too large ({len(elf_bytes)} bytes, limit 2 MiB)"
            )
        modules.append(
            {
                "id": app_id,
                "base": info["base"],
                "bytes": elf_bytes,
                "path": elf_path,
            }
        )

    # ------------------------------------------------------------------
    # Build real OAFS2 image filesystems (workload and interactive).
    # ------------------------------------------------------------------
    report(20, "生成镜像文件系统")
    app_files = [(m["id"], m["bytes"]) for m in modules]
    work_img = build_dir / "sim_disk_work.img"
    inter_img = build_dir / "sim_disk_interactive.img"
    try:
        _write_image_if_changed(
            work_img,
            [*app_files, ("boot.sh", boot_script.encode("utf-8"))],
        )
        _write_image_if_changed(
            inter_img,
            [*app_files, ("interactive", b"host\n")],
        )
    except Exception as exc:
        return finish_error(f"OAFS2 image build failed: {exc}")
    for img in (work_img, inter_img):
        if img.stat().st_size > 4 * 1024 * 1024:
            return finish_error(f"OAFS2 image too large: {img.name}")

    # ------------------------------------------------------------------
    # Generate embedded init ELF and image blobs.
    # ------------------------------------------------------------------
    sh_module = next((m for m in modules if m["id"] == "sh"), modules[0])
    init_bin = build_dir / "oa_init_elf.bin"
    _write_bytes_if_changed(init_bin, sh_module["bytes"])
    util.write_text_if_changed(
        build_dir / "sim_init_size.c",
        f"const unsigned long oa_init_elf_size = {len(sh_module['bytes'])}UL;\n",
    )
    blob_asm = build_dir / "sim_blobs.S"
    util.write_text_if_changed(
        blob_asm,
        _blob_labels("oa_init_elf.bin", "oa_init_elf")
        + _blob_labels("sim_disk_work.img", "sim_disk_work_image")
        + _blob_labels("sim_disk_interactive.img", "sim_disk_interactive_image"),
    )

    # ------------------------------------------------------------------
    # Build the native simulator executable from reused + sim components.
    # ------------------------------------------------------------------
    report(45, "收集模拟器组件")
    include_dirs: list[Path] = [build_dir, common_include]
    objects: list[Path] = []
    source_jobs: list[tuple[Path, Path, list[str]]] = []

    def add_include(path: Path) -> None:
        resolved = path.resolve()
        if resolved not in include_dirs:
            include_dirs.append(resolved)

    components = plan.get("components") or {}
    entry_key = (
        ((plan.get("assembly") or {}).get("domains") or {})
        .get("host", {})
        .get("entry")
    )
    entry_doc = None
    for key, info in components.items():
        comp_path = (root / str(info["source"])).resolve()
        comp_id = spec.component_id_from_source(info["source"])
        doc = spec.load_component(root, comp_id)
        impl_name = info.get("implementation") or implementation_name or "default"
        sources, includes = _host_component_sources(comp_path, doc, impl_name, arch)
        for inc in includes:
            add_include(inc)
        for src in sources:
            if not src.is_file():
                return finish_error(f"{comp_id}: source not found: {src}")
            index = len(source_jobs)
            obj = modules_dir / f"k{index:03d}-{src.stem}.o"
            source_jobs.append((src, obj, []))
        if key == entry_key:
            entry_doc = doc
    if entry_doc is None:
        return finish_error("host-os profile has no host domain entry component")

    source_jobs.append((blob_asm, modules_dir / "sim_blobs.o", []))
    source_jobs.append(
        (build_dir / "sim_init_size.c", modules_dir / "sim_init_size.o", [])
    )

    include_dirs = list(dict.fromkeys(include_dirs))
    main_cflags = [
        "-std=gnu11",
        "-O2",
        "-fno-strict-aliasing",
        "-DOA_EXEC_BUF_SIZE=(2UL*1024UL*1024UL)",
        "-DOA_HOST_SIM=1",
        "-include",
        str(info_header),
    ]
    if os.name != "nt":
        main_cflags.append("-pthread")
    compile_cmd_base = [host_cc, *main_cflags]
    for inc in include_dirs:
        compile_cmd_base += ["-I", str(inc)]

    sim_jobs: list[compile_pool.CompileJob] = []
    for src, obj, extra in source_jobs:
        command = [*compile_cmd_base, *extra, "-c", str(src), "-o", str(obj)]
        sim_jobs.append(
            compile_pool.CompileJob(
                command,
                src.name,
                f"host-os compile failed: {src.name}",
            )
        )
        objects.append(obj)

    sim_results = execute_compiles(sim_jobs, "编译", 45, 40)
    for result in sim_results:
        if result.returncode != 0:
            return finish_error(
                f"{result.job.error}: {result.output[-1500:]}"
            )

    report(88, "链接模拟 OS")
    link_cmd = [host_cc, *[str(obj) for obj in objects], "-o", str(binary)]
    if os.name == "nt":
        link_cmd += [
            "-Wl,--image-base,0x50000000",
            "-Wl,--disable-dynamicbase",
            "-Wl,--disable-high-entropy-va",
            "-lgdi32",
            "-luser32",
            "-lws2_32",
            "-liphlpapi",
        ]
    else:
        link_cmd += ["-pthread"]
        if sys.platform == "darwin":
            # Keep the host image below the simulator's fixed user windows.
            # macOS places dyld just above a non-PIE main image; putting the
            # image at 0x10000000 moves dyld ASLR away from the fixed
            # 0x48000000 / 0x50000000+ mappings so MAP_FIXED cannot clobber
            # dyld (which otherwise crashes later lazy binding randomly).
            # Shrink __PAGEZERO so MAP_FIXED can map the user windows.
            link_cmd += [
                "-Wl,-no_pie",
                "-Wl,-pagezero_size,0x4000",
                "-Wl,-image_base,0x10000000",
                "-framework",
                "AppKit",
                "-framework",
                "Foundation",
                "-lobjc",
            ]
            # ELF linkers resolve undefined weak net.v1 hooks to NULL; Mach-O
            # ld needs each optional hook marked as an allowed weak import.
            for symbol in (
                "net_open",
                "net_close",
                "net_mac",
                "net_link",
                "net_info",
                "net_read",
                "net_write",
                "net_stats",
                "display_sim_host_run",
            ):
                link_cmd += [f"-Wl,-U,_{symbol}"]
        else:
            link_cmd += ["-no-pie", "-Wl,-Ttext-segment=0x50000000"]
            if sys.platform.startswith("linux"):
                link_cmd += ["-ldl"]
    link_signature = _command_signature(link_cmd, host_cc)
    link_marker = build_dir / "sim.link.cmd"
    if not _link_cache_hit(binary, link_marker, link_signature, objects):
        if binary.exists():
            binary.unlink()
        if len(" ".join(link_cmd)) > 16000:
            rsp_path = build_dir / "sim-link.rsp"
            _write_response_file(rsp_path, [str(obj) for obj in objects])
            run_cmd = [
                host_cc,
                f"@{rsp_path}",
                *link_cmd[1 + len(objects):],
            ]
            log.append("$ " + " ".join(shlex.quote(part) for part in run_cmd))
        else:
            run_cmd = link_cmd
            log.append("$ " + " ".join(shlex.quote(part) for part in run_cmd))
        proc = subprocess.run(
            run_cmd,
            cwd=build_dir,
            env=env,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        if proc.stdout:
            log.append(proc.stdout.rstrip())
        if proc.stderr:
            log.append(proc.stderr.rstrip())
        log_path.write_text("\n".join(log), encoding="utf-8")
        if proc.returncode != 0:
            tail = (proc.stdout or "") + (proc.stderr or "")
            return finish_error(f"host-os link failed: {tail[-2000:]}")
        link_marker.write_text(link_signature + "\n", encoding="utf-8")

    report(94, "运行模拟 OS smoke")
    teaching = entry_doc.get("teaching") or {}
    verify_cfg = teaching.get("verify") or {}
    suites = verify_cfg.get("suites") or []
    smoke: dict = {"ok": True, "skipped": "no teaching.verify"}
    if suites:
        suite = suites[0]
        seed = (verify_cfg.get("seeds") or [1])[0]
        smoke_proc = subprocess.run(
            [
                str(binary),
                "--workload",
                str(suite["workload"]),
                "--seed",
                str(seed),
                "--json",
            ],
            cwd=sim_dir,
            env=builder.build_env(sim_dir),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
        )
        metrics = _parse_metrics(smoke_proc.stdout or "")
        ok = (
            smoke_proc.returncode == 0
            and metrics is not None
            and metrics.get("ok") is True
            and metrics.get("completed") == metrics.get("tasks")
        )
        smoke = {
            "ok": ok,
            "workload": suite["workload"],
            "metrics": metrics,
            "stdout": (smoke_proc.stdout or "")[-1200:],
        }
        if smoke_proc.stderr:
            smoke["stderr"] = (smoke_proc.stderr or "")[-400:]

    manifest = {
        "apiVersion": "osa/v0",
        "kind": "SimBundle",
        "system": name,
        "version": version,
        "target": system.get("target"),
        "family": plan.get("family"),
        "toolchain": plan.get("toolchain"),
        "implementation": implementation_name,
        "components": {
            entry_key: {
                "component": entry_doc.get("id"),
                "ok": bool(smoke.get("ok")),
                "implementation": implementation_name,
                "source": entry_doc.get("implementations", {})
                .get("default", {})
                .get("source"),
                "binary": binary.name,
                "smoke": smoke,
            }
        },
        "built": 1 if smoke.get("ok") else 0,
        "skipped": 0,
        "launcher": {
            "ok": bool(smoke.get("ok")),
            "kind": "host-os",
            "binary": binary.name,
        },
    }
    manifest["ok"] = bool(smoke.get("ok"))
    manifest_path = sim_dir / "manifest.yml"
    util.save_yaml(manifest_path, manifest)
    if manifest["ok"]:
        util.write_text_if_changed(fingerprint_path, fingerprint + "\n")
    report(100, "完成")
    return {
        "ok": manifest["ok"],
        "built": manifest["built"],
        "skipped": 0,
        "cached": False,
        "errors": [] if smoke.get("ok") else ["host-os smoke test failed"],
        "manifest": manifest,
        "manifest_path": str(manifest_path),
        "sim_dir": str(sim_dir),
        "launcher": manifest["launcher"],
    }
