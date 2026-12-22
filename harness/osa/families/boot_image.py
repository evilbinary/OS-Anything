# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path

from .. import assembly, builder, compile_pool, spec, util
from .firmware_image import _build_cflags, _write_build_info_header
from .stub import not_implemented

CFLAGS = [
    "-ffreestanding",
    "-fno-stack-protector",
    "-mno-red-zone",
    "-fno-pic",
    "-fno-builtin",
    "-mno-stack-arg-probe",
    "-fno-asynchronous-unwind-tables",
    "-O2",
]


def _split_ref(ref: str) -> str:
    return ref.split("@", 1)[0]


def _find_rust_lld(env: dict) -> str | None:
    found = shutil.which("rust-lld", path=env.get("PATH", ""))
    if found:
        return found
    home = Path.home()
    for pattern in (
        ".rustup/toolchains/*/lib/rustlib/*/bin/rust-lld",
        ".rustup/toolchains/*/lib/rustlib/*/bin/rust-lld.exe",
    ):
        for candidate in home.glob(pattern):
            if candidate.is_file():
                return str(candidate)
    return None


def _ovmf_paths(qemu: str):
    share = Path(qemu).resolve().parent.parent / "share" / "qemu"
    return share / "edk2-x86_64-code.fd", share / "edk2-i386-vars.fd"


def _write_run_scripts(image_dir: Path, qemu: str, code: Path, vars_path: Path) -> str:
    qemu_s = str(qemu).replace("\\", "/")
    code_s = str(code).replace("\\", "/")

    sh = image_dir / "run-qemu.sh"
    sh.write_text(
        "#!/usr/bin/env sh\n"
        'DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"\n'
        'if command -v cygpath >/dev/null 2>&1; then\n'
        '  DIR_WIN="$(cygpath -w "$DIR")"\n'
        "else\n"
        '  DIR_WIN="$DIR"\n'
        "fi\n"
        f'"{qemu_s}" \\\n'
        f'  -drive if=pflash,format=raw,readonly=on,file="{code_s}" \\\n'
        '  -drive if=pflash,format=raw,file="$DIR_WIN/OVMF_VARS.fd" \\\n'
        '  -drive file=fat:rw:"$DIR_WIN",format=raw,if=ide \\\n'
        '  -serial stdio -display none -no-reboot\n',
        encoding="utf-8",
    )

    cmd = image_dir / "run-qemu.cmd"
    cmd.write_text(
        "@echo off\r\n"
        f'"{qemu}" '
        f'-drive if=pflash,format=raw,readonly=on,file="{code}" '
        '-drive if=pflash,format=raw,file="%~dp0OVMF_VARS.fd" '
        '-drive file=fat:rw:%~dp0,format=raw,if=ide '
        "-serial stdio -display none -no-reboot\r\n",
        encoding="utf-8",
    )
    return "run-qemu.cmd" if os.name == "nt" else "run-qemu.sh"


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
    try:
        workers = compile_pool.resolve_jobs(jobs)
    except ValueError as exc:
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [str(exc)],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }

    def report(percent: int, label: str) -> None:
        if progress:
            progress(max(0, min(100, percent)), label)

    report(0, "准备镜像")

    boot_ref = (family.get("build") or {}).get("boot") or family.get("boot")
    if not boot_ref:
        return not_implemented("boot-image", family)

    boot_id = _split_ref(boot_ref)
    try:
        boot = spec.load_component(root, boot_id)
    except Exception as exc:
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [str(exc)],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }

    if boot.get("role") != "boot":
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [f"component {boot_id} has role={boot.get('role')}, expected boot"],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }

    topology = (family.get("build") or {}).get("topology")
    if topology and topology not in (boot.get("topologies") or []):
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [
                f"boot component {boot_id} does not support topology={topology}; "
                f"supported: {', '.join(boot.get('topologies') or [])}"
            ],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }

    platform = plan.get("platform") or {}
    arch = platform.get("arch")
    if arch and arch != "x86_64":
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [
                f"boot-image build currently supports x86_64 only; "
                f"platform {platform.get('id')} is {arch}"
            ],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }

    if boot_id != "boot-uefi" or topology != "combined":
        return not_implemented("boot-image", family)

    components = plan.get("components") or {}
    component_ids = {Path(info["source"]).name for info in components.values()}
    if not {"sched", "paging"}.issubset(component_ids):
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [
                "the current unikernel runtime template expects sched + paging; "
                f"got: {', '.join(sorted(component_ids))}"
            ],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }

    boot_dir = spec.component_dir(root, boot_id)
    sources = [boot_dir / "src" / "boot.c"]
    includes = [boot_dir / "include", boot_dir.parent / "common" / "include"]
    source_flags: dict[Path, list[str]] = {}

    runtime_id = (family.get("build") or {}).get("runtime") or "runtime-c"
    try:
        runtime = spec.load_component(root, runtime_id)
    except Exception as exc:
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [str(exc)],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }
    if runtime.get("role") != "runtime":
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [f"component {runtime_id} has role={runtime.get('role')}, expected runtime"],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }
    runtime_dir = spec.component_dir(root, runtime_id)
    runtime_impl = (runtime.get("implementations") or {}).get(implementation_name)
    if not runtime_impl:
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [f"component {runtime_id} has no implementation={implementation_name}"],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }
    runtime_build = runtime_impl.get("runtime") or {}
    sources.append(runtime_dir / runtime_build.get("source", runtime_impl["source"]))
    for source in runtime_build.get("sources") or []:
        sources.append(runtime_dir / source)
    for inc in runtime_build.get("include") or []:
        includes.append(runtime_dir / inc)
    includes.append(runtime_dir / "include")

    built = 0
    total_components = max(1, len(components))
    for index, (key, info) in enumerate(components.items()):
        component_id = spec.component_id_from_source(info["source"])
        report(5 + int(80 * index / total_components), f"编译 {component_id}")
        component_path = root / info["source"]
        if not (component_path / "component.yml").is_file():
            component_path = spec.component_dir(root, component_id)
        component = spec.load_component(root, component_id)
        if component.get("language") != "c":
            return {
                "ok": False,
                "built": 0,
                "skipped": 0,
                "errors": [f"unikernel build currently supports C components only: {component_id}"],
                "manifest": {},
                "manifest_path": None,
                "image_dir": None,
            }

        implementations = component.get("implementations") or {}
        if implementation_name not in implementations:
            return {
                "ok": False,
                "built": 0,
                "skipped": 0,
                "errors": [
                    f"component {component_id} has no implementation={implementation_name}"
                ],
                "manifest": {},
                "manifest_path": None,
                "image_dir": None,
            }

        impl = implementations[implementation_name]
        if "unikernel" not in impl:
            return {
                "ok": False,
                "built": 0,
                "skipped": 0,
                "errors": [
                    f"component {component_id} has no implementations.{implementation_name}.unikernel metadata"
                ],
                "manifest": {},
                "manifest_path": None,
                "image_dir": None,
            }
        unikernel = impl.get("unikernel") or {}
        arch_build = impl.get(arch or "x86_64") or {}
        main_source = arch_build.get("source") or impl.get("source")
        if not main_source:
            return {
                "ok": False,
                "built": 0,
                "skipped": 0,
                "errors": [
                    f"component {component_id} has no source for arch={arch or 'x86_64'}"
                ],
                "manifest": {},
                "manifest_path": None,
                "image_dir": None,
            }

        for source in unikernel.get("sources") or []:
            sources.append(component_path / source)
        sources.append(component_path / main_source)
        for inc in unikernel.get("include") or []:
            includes.append(component_path / inc)
        include_dir = component_path / "include"
        if include_dir.is_dir():
            includes.append(include_dir)
        built += 1

    build_cfg = dict(family.get("build") or {})
    build_cfg.update(system.get("build") or {})
    assembly_plan = plan.get("assembly")
    user_apps = []
    if assembly_plan:
        try:
            user_apps = assembly.user_apps(assembly_plan)
        except Exception as exc:
            return {
                "ok": False,
                "built": 0,
                "skipped": 0,
                "errors": [str(exc)],
                "manifest": {},
                "manifest_path": None,
                "image_dir": None,
            }
    if not user_apps:
        user_apps = build_cfg.get("user_apps") or []
    user_backend = spec.resolve_user_backend(family)
    cflags = list(CFLAGS)
    try:
        cflags = _build_cflags(build_cfg, cflags)
    except ValueError as exc:
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [str(exc)],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }
    info_dir = out_dir / "build"
    info_dir.mkdir(parents=True, exist_ok=True)
    info_header = info_dir / "oa_build_info.h"
    _write_build_info_header(
        info_header, system, plan.get("platform") or {}
    )
    cflags += ["-include", str(info_header)]
    if user_apps:
        if user_backend != "direct":
            return {
                "ok": False,
                "built": 0,
                "skipped": 0,
                "errors": [
                    f"boot-image user apps require user_backend=direct, got {user_backend}"
                ],
                "manifest": {},
                "manifest_path": None,
                "image_dir": None,
            }
        lib = spec.load_component(root, "libuser")
        lib_dir = spec.component_dir(root, "libuser")
        impls = lib.get("implementations") or {}
        lib_impl = impls.get(user_backend)
        if not lib_impl:
            return {
                "ok": False,
                "built": 0,
                "skipped": 0,
                "errors": [f"libuser has no implementation={user_backend}"],
                "manifest": {},
                "manifest_path": None,
                "image_dir": None,
            }
        lib_user = lib_impl.get("user") or {}
        includes.extend(lib_dir / inc for inc in lib_user.get("include") or [])
        lib_include = lib_dir / "include"
        if lib_include.is_dir():
            includes.append(lib_include)
        sources.append(lib_dir / lib_impl["source"])
        for src in lib_impl.get("sources") or []:
            sources.append(lib_dir / src)

        app_decls: list[str] = []
        app_calls: list[str] = []
        for app_index, entry in enumerate(user_apps):
            if isinstance(entry, str):
                app_id = entry
                app_args = [entry]
                app_env: list[str] = []
            else:
                app_id = entry.get("component") or entry.get("id")
                app_args = entry.get("args") or [str(app_id)]
                app_env = entry.get("env") or []
            app = spec.load_component(root, str(app_id))
            app_dir = spec.component_dir(root, str(app_id))
            app_impl = (app.get("implementations") or {}).get("default")
            if not app_impl:
                return {
                    "ok": False,
                    "built": 0,
                    "skipped": 0,
                    "errors": [f"user app {app_id} has no default implementation"],
                    "manifest": {},
                    "manifest_path": None,
                    "image_dir": None,
                }
            app_user = app_impl.get("user") or {}
            app_source = app_user.get("source") or app_impl.get("source")
            app_source_path = app_dir / app_source
            sources.append(app_source_path)
            source_flags[app_source_path] = [f"-Dmain=oa_app_{app_index}_main"]
            includes.extend(
                app_dir / inc
                for inc in (app_user.get("include") or app_impl.get("include") or [])
            )
            app_include = app_dir / "include"
            if app_include.is_dir():
                includes.append(app_include)

            sym = f"oa_app_{app_index}_main"
            argv_name = f"oa_app_{app_index}_argv"
            env_name = f"oa_app_{app_index}_envp"
            argv_lits = ", ".join(
                [json.dumps(str(x)) for x in app_args] + ["0"]
            )
            env_lits = ", ".join(
                [json.dumps(str(x)) for x in app_env] + ["0"]
            )
            app_decls.append(f"extern int {sym}(int, char **, char **);")
            app_decls.append(f"static char *{argv_name}[] = {{ {argv_lits} }};")
            app_decls.append(f"static char *{env_name}[] = {{ {env_lits} }};")
            app_calls.append(
                f"    rc |= {sym}({len(app_args)}, {argv_name}, {env_name});"
            )

        app_entry = out_dir / "build" / "app_entry.c"
        app_entry.parent.mkdir(parents=True, exist_ok=True)
        app_entry.write_text(
            "\n".join(
                app_decls
                + [
                    "int oa_app_entry(int argc, char **argv, char **envp) {",
                    "    (void)argc; (void)argv; (void)envp;",
                    "    int rc = 0;",
                    *app_calls,
                    "    return rc;",
                    "}",
                    "",
                ]
            ),
            encoding="utf-8",
        )
        sources.append(app_entry)
        cflags.append("-DOA_HAS_USER_APP")
        built += len(user_apps)

    env = builder.build_env(out_dir)
    if sys.platform == "darwin":
        gcc = shutil.which("clang", path=env.get("PATH"))
    else:
        gcc = shutil.which("gcc", path=env.get("PATH")) or shutil.which(
            "cc", path=env.get("PATH")
        )
    if not gcc:
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": ["no C compiler (clang/gcc/cc) found for boot-image build"],
            "manifest": {},
            "manifest_path": None,
            "image_dir": None,
        }

    image_dir = out_dir / "image"
    efi_dir = image_dir / "EFI" / "BOOT"
    efi_dir.mkdir(parents=True, exist_ok=True)
    image_path = efi_dir / "BOOTX64.EFI"

    report(90, "链接 UEFI 镜像")
    log_path = out_dir / "image" / "build.log"
    log_lines: list[str] = []

    def run_logged(command: list[str]) -> int:
        proc = subprocess.run(command, cwd=out_dir, capture_output=True, text=True, env=env)
        log_lines.append("$ " + " ".join(command))
        log_lines.append((proc.stdout or "") + (proc.stderr or ""))
        return proc.returncode

    if sys.platform == "darwin":
        # Apple ld cannot emit PE/COFF.  Compile COFF objects with clang's
        # Windows target and link BOOTX64.EFI with rust-lld's link flavor.
        rust_lld = _find_rust_lld(env)
        if not rust_lld:
            log_path.write_text(
                "clang is available but rust-lld (COFF) was not found\n",
                encoding="utf-8",
            )
            report(100, "链接失败")
            return {
                "ok": False,
                "built": 0,
                "skipped": 0,
                "errors": ["rust-lld not found for UEFI PE/COFF link"],
                "manifest": {},
                "manifest_path": None,
                "image_dir": str(image_dir),
                "log": str(log_path),
            }
        obj_dir = out_dir / "build" / "uefi"
        obj_dir.mkdir(parents=True, exist_ok=True)
        objects: list[str] = []
        compile_jobs: list[compile_pool.CompileJob] = []
        for index, source in enumerate(sources):
            obj = obj_dir / f"{index:02d}-{source.stem}.obj"
            command = [gcc, "--target=x86_64-pc-win32", *cflags,
                       *source_flags.get(source, [])]
            for inc in includes:
                command += ["-I", str(inc)]
            command += ["-c", str(source), "-o", str(obj)]
            compile_jobs.append(
                compile_pool.CompileJob(
                    command=command,
                    label=f"编译 {source.name}",
                    error="UEFI COFF compile failed",
                )
            )
            objects.append(str(obj))
        results = compile_pool.run_compiles(
            compile_jobs, workers=workers, cwd=out_dir, env=env
        )
        for result in results:
            log_lines.append("$ " + " ".join(result.job.command))
            log_lines.append(result.output)
        failure_index = next(
            (i for i, result in enumerate(results) if result.returncode != 0),
            None,
        )
        if failure_index is not None:
            failure = results[failure_index]
            source = sources[failure_index]
            log_path.write_text("\n".join(log_lines), encoding="utf-8")
            report(100, "编译失败")
            return {
                "ok": False,
                "built": 0,
                "skipped": 0,
                "errors": [
                    f"UEFI COFF compile failed ({failure.returncode}): {source.name}"
                ],
                "manifest": {},
                "manifest_path": None,
                "image_dir": str(image_dir),
                "log": str(log_path),
            }
        command = [
            rust_lld,
            "-flavor",
            "link",
            "/subsystem:efi_application",
            "/entry:efi_main",
            "/nodefaultlib",
            f"/out:{image_path}",
            *objects,
        ]
        code = run_logged(command)
    else:
        obj_dir = out_dir / "build" / "uefi-obj"
        obj_dir.mkdir(parents=True, exist_ok=True)
        objects: list[str] = []
        compile_jobs: list[compile_pool.CompileJob] = []
        for index, source in enumerate(sources):
            obj = obj_dir / f"{index:02d}-{source.stem}.o"
            command = [gcc, *cflags, *source_flags.get(source, [])]
            for inc in includes:
                command += ["-I", str(inc)]
            command += ["-c", str(source), "-o", str(obj)]
            compile_jobs.append(
                compile_pool.CompileJob(
                    command=command,
                    label=f"编译 {source.name}",
                    error="UEFI compile failed",
                )
            )
            objects.append(str(obj))
        results = compile_pool.run_compiles(
            compile_jobs, workers=workers, cwd=out_dir, env=env
        )
        for result in results:
            log_lines.append("$ " + " ".join(result.job.command))
            log_lines.append(result.output)
        failure_index = next(
            (i for i, result in enumerate(results) if result.returncode != 0),
            None,
        )
        if failure_index is not None:
            failure = results[failure_index]
            source = sources[failure_index]
            log_path.write_text("\n".join(log_lines), encoding="utf-8")
            report(100, "编译失败")
            return {
                "ok": False,
                "built": 0,
                "skipped": 0,
                "errors": [
                    f"UEFI compile failed ({failure.returncode}): {source.name}"
                ],
                "manifest": {},
                "manifest_path": None,
                "image_dir": str(image_dir),
                "log": str(log_path),
            }
        command = [gcc, *objects]
        command += [
            "-nostdlib",
            "-Wl,--subsystem,10",
            "-Wl,-e,efi_main",
            "-Wl,--no-insert-timestamp",
            "-o",
            str(image_path),
        ]
        code = run_logged(command)

    log_path.write_text("\n".join(log_lines), encoding="utf-8")
    if code != 0:
        report(100, "链接失败")
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [f"UEFI link failed ({code})"],
            "manifest": {},
            "manifest_path": None,
            "image_dir": str(image_dir),
            "log": str(log_path),
        }

    qemu = shutil.which("qemu-system-x86_64", path=env.get("PATH"))
    run_script = None
    if qemu:
        code, vars_src = _ovmf_paths(qemu)
        if code.is_file() and vars_src.is_file():
            shutil.copyfile(vars_src, image_dir / "OVMF_VARS.fd")
            run_script = _write_run_scripts(image_dir, qemu, code, vars_src)

    manifest = {
        "apiVersion": "osa/v0",
        "kind": "BootImage",
        "system": system["metadata"]["name"],
        "version": system["metadata"]["version"],
        "target": system["target"],
        "family": plan["family"],
        "toolchain": plan["toolchain"],
        "boot": boot_id,
        "topology": topology,
        "image": "EFI/BOOT/BOOTX64.EFI",
        "run": run_script,
        "built": built,
    }
    manifest_path = image_dir / "manifest.yml"
    util.save_yaml(manifest_path, manifest)
    report(100, "完成")

    return {
        "ok": True,
        "built": built,
        "skipped": 0,
        "errors": [],
        "manifest": manifest,
        "manifest_path": str(manifest_path),
        "image_dir": str(image_dir),
        "launcher": None,
    }
