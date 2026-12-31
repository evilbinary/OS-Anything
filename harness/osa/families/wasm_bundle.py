# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-31
#
# wasm-bundle builder: mirrors host_os.py by collecting the profile's kernel
# components (reused kernel-posix/process/posix/vfs/oafs + low-level *-wasm
# drivers), linking them with libuser/real musl/sh/musl-test/ping-musl/lwIP
# into a single WebAssembly system module, embedding a small OAFS2 image with
# the boot script and app manifests, and staging a browser/Node web bundle.

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
from collections.abc import Callable
from pathlib import Path

from .. import assembly, builder, compile_pool, image_config, oafs2_image, spec, util

WASM_ARCH = "wasm32"
WASM_TARGET = "wasm32-unknown-unknown"
WASM_GLOBAL_BASE = 0x48400010
WASM_STACK_SIZE = 0x200000
WASM_STACK_TOP = 0x48200000
WASM_INITIAL_MEMORY = 0x48800000
WASM_MAX_MEMORY = 0x48800000
WASM_EXEC_BUF_SIZE = 16384


def _exe(name: str) -> str:
    return name + (".exe" if os.name == "nt" else "")


def _find_node(root: Path | None = None) -> str | None:
    env = os.environ
    explicit = env.get("OSA_NODE")
    if explicit:
        candidate = Path(explicit)
        if candidate.is_file():
            return str(candidate)
        found = shutil.which(explicit)
        if found:
            return found
    if root is not None:
        for base in _emscripten_root_candidates(root):
            node_root = base / "node"
            if not node_root.is_dir():
                continue
            for version_dir in sorted(node_root.iterdir(), reverse=True):
                candidate = version_dir / "bin" / _exe("node")
                if candidate.is_file():
                    return str(candidate)
    for name in ("node", "node.exe"):
        found = shutil.which(name)
        if found:
            return found
    for base in (Path(r"E:\soft\nodejs"), Path(r"C:\Program Files\nodejs")):
        candidate = base / _exe("node")
        if candidate.is_file():
            return str(candidate)
    return None


def _node_command(node: str) -> list[str]:
    """Return the Node command line, enabling legacy wasm EH if required."""
    try:
        probe = subprocess.run(
            [node, "--experimental-wasm-eh", "-e", ""],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            timeout=10,
        )
        if probe.returncode == 0:
            return [node, "--experimental-wasm-eh"]
    except (OSError, subprocess.SubprocessError):
        pass
    return [node]


def _emscripten_root_candidates(root: Path) -> list[Path]:
    candidates: list[Path] = []
    env = os.environ
    if env.get("EMSDK"):
        candidates.append(Path(env["EMSDK"]))
    emcc = shutil.which("emcc") or shutil.which("emcc.bat")
    if emcc:
        emcc_path = Path(emcc)
        parent = emcc_path.parent
        if parent.name == "emscripten" and parent.parent.name == "upstream":
            candidates.append(parent.parent.parent)
        else:
            candidates.append(parent)
    candidates.extend(
        [
            Path.home() / "emsdk",
            root.parent / "emsdk",
            Path(r"E:\workspace\emsdk"),
            Path(r"C:\emsdk"),
            Path("/opt/emsdk"),
            Path("/usr/local/emsdk"),
        ]
    )
    return candidates


def _find_eh_libs(root: Path, upstream: Path | None) -> list[str]:
    dirs: list[Path] = []
    if upstream:
        dirs.append(
            upstream
            / "emscripten"
            / "cache"
            / "sysroot"
            / "lib"
            / "wasm32-emscripten"
        )
        clang_lib = upstream / "lib" / "clang"
        if clang_lib.is_dir():
            for ver in sorted(clang_lib.iterdir()):
                dirs.append(ver / "lib" / "wasm32-emscripten")
    for base in _emscripten_root_candidates(root):
        up = base / "upstream" if (base / "upstream").is_dir() else base
        dirs.append(
            up / "emscripten" / "cache" / "sysroot" / "lib" / "wasm32-emscripten"
        )
        clang_lib = up / "lib" / "clang"
        if clang_lib.is_dir():
            for ver in sorted(clang_lib.iterdir()):
                dirs.append(ver / "lib" / "wasm32-emscripten")
    # Legacy EH encodes try/catch/throw in the format supported by current
    # browsers; the *-wasmexcept libraries use exnref opcodes that require
    # special runtime flags.
    for directory in dirs:
        abi = directory / "libc++abi-legacyexcept.a"
        unwind = directory / "libunwind-legacyexcept.a"
        if abi.is_file() and unwind.is_file():
            return [str(abi.resolve()), str(unwind.resolve())]
    for base in _emscripten_root_candidates(root):
        up = base / "upstream" if (base / "upstream").is_dir() else base
        if not up.is_dir():
            continue
        for abi in up.rglob("libc++abi-legacyexcept.a"):
            unwind = abi.parent / "libunwind-legacyexcept.a"
            if unwind.is_file():
                return [str(abi.resolve()), str(unwind.resolve())]
    return []


def _find_wasm_tools(root: Path) -> dict:
    env = os.environ
    explicit_cc = env.get("OSA_WASM_CC") or env.get("OSA_WASM_CLANG")
    explicit_ld = env.get("OSA_WASM_LD") or env.get("OSA_WASM_WASM_LD")
    explicit_rt = env.get("OSA_WASM_RT") or env.get("OSA_WASM_COMPILER_RT")

    def pack(cc_path: Path, ld_path: Path, rt: str | None,
             upstream: Path | None) -> dict:
        cxx_name = _exe("clang++")
        cxx = cc_path.parent / cxx_name
        return {
            "cc": str(cc_path.resolve()),
            "cxx": str((cxx if cxx.is_file() else cc_path).resolve()),
            # Keep the symlink name: wasm-ld is often a symlink to lld and
            # lld selects its flavor from argv[0], so resolving it breaks.
            "ld": os.path.abspath(str(ld_path)),
            "rt": rt if rt and Path(rt).is_file() else None,
            "eh_libs": _find_eh_libs(root, upstream),
        }

    if explicit_cc and explicit_ld:
        cc = explicit_cc if Path(explicit_cc).is_file() else shutil.which(explicit_cc)
        ld = explicit_ld if Path(explicit_ld).is_file() else shutil.which(explicit_ld)
        rt = None
        if explicit_rt:
            rt_path = Path(explicit_rt)
            rt = str(rt_path if rt_path.is_file() else rt_path)
        if cc and ld:
            return pack(Path(cc), Path(ld), rt, Path(cc).resolve().parent.parent)
    for base in _emscripten_root_candidates(root):
        upstream = base / "upstream" if (base / "upstream").is_dir() else base
        bin_dir = upstream / "bin"
        clang = bin_dir / _exe("clang")
        wasm_ld = bin_dir / _exe("wasm-ld")
        if not (clang.is_file() and wasm_ld.is_file()):
            continue
        rt_candidates = []
        if explicit_rt:
            rt_candidates.append(Path(explicit_rt))
        emscripten_dir = upstream / "emscripten"
        rt_candidates.extend(
            [
                emscripten_dir
                / "cache"
                / "sysroot"
                / "lib"
                / "wasm32-emscripten"
                / "libcompiler_rt.a",
                upstream
                / "lib"
                / "clang"
                / "23"
                / "lib"
                / "wasm32-emscripten"
                / "libcompiler_rt.a",
            ]
        )
        rt = next((str(p) for p in rt_candidates if p.is_file()), None)
        return pack(clang, wasm_ld, rt, upstream)
    clang = shutil.which("clang") or shutil.which("clang.exe")
    wasm_ld = shutil.which("wasm-ld") or shutil.which("wasm-ld.exe")
    if clang and wasm_ld:
        rt = None
        if explicit_rt and Path(explicit_rt).is_file():
            rt = explicit_rt
        return pack(Path(clang), Path(wasm_ld), rt, Path(clang).resolve().parent.parent)
    raise RuntimeError(
        "no WebAssembly toolchain found (need clang + wasm-ld from Emscripten/LLVM); "
        "set EMSDK or OSA_WASM_CC/OSA_WASM_LD"
    )


def _resolve(
    root: Path,
    comp_dir: Path,
    doc: dict,
    value: object,
    progress: Callable[[str], None] | None = None,
) -> Path:
    return spec.resolve_component_path(
        root,
        comp_dir,
        doc,
        value,
        progress=progress,
        arch=WASM_ARCH,
    ).resolve()


def _main_param_count(path: Path) -> int:
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return 3
    match = re.search(r"\bint\s+main\s*\(([^)]*)\)", text)
    if not match:
        return 3
    body = match.group(1).strip()
    if not body or body == "void":
        return 0
    return body.count(",") + 1


def _write_response_file(path: Path, args: list[str]) -> None:
    lines: list[str] = []
    for arg in args:
        text = str(arg).replace("\\", "/")
        if any(ch.isspace() for ch in text) or '"' in text:
            text = '"' + text.replace('"', '\\"') + '"'
        lines.append(text)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def _entry_source(app_ident: str, param_count: int) -> str:
    if param_count == 0:
        proto = f"extern int oa_app_{app_ident}_main(void);"
        call = f"oa_app_{app_ident}_main()"
    elif param_count == 2:
        proto = f"extern int oa_app_{app_ident}_main(int, char **);"
        call = f"oa_app_{app_ident}_main(argc, argv)"
    else:
        proto = f"extern int oa_app_{app_ident}_main(int, char **, char **);"
        call = f"oa_app_{app_ident}_main(argc, argv, envp)"
    return f"""#include "libuser.h"
{proto}
extern void __oa_musl_init(long, char **, char **) __attribute__((__weak__));
void oa_app_{app_ident}_entry(int argc, char **argv, char **envp) {{
    if (__oa_musl_init) __oa_musl_init(argc, argv, envp);
    int rc = {call};
    oa_exit(rc);
}}
"""


def _c_bytes(name: str, data: bytes) -> str:
    if not data:
        return f"const unsigned char {name}[] = {{0}};\n"
    lines = [f"const unsigned char {name}[] = {{"]
    for i in range(0, len(data), 20):
        chunk = data[i : i + 20]
        lines.append("  " + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
    lines.append("};")
    return "\n".join(lines) + "\n"


def _collect_component(
    comp_dir: Path,
    doc: dict,
    implementation_name: str,
) -> tuple[list[str], list[str], list[str], list[str]] | None:
    impls = doc.get("implementations") or {}
    name = implementation_name
    if name == "default" and "wasm" in impls:
        name = "wasm"
    impl = impls.get(name) or impls.get("default") or {}
    if not impl:
        return None
    arch_impl = impl.get(WASM_ARCH) if isinstance(impl.get(WASM_ARCH), dict) else {}
    sources: list[str] = []
    main_source = arch_impl.get("source") or impl.get("source")
    if main_source:
        sources.append(str(main_source))
    rel_sources = arch_impl.get("sources")
    if rel_sources is None:
        rel_sources = impl.get("sources") or []
    cxx_sources: list[str] = []
    cxx_flags = ["-fwasm-exceptions", "-mllvm", "-wasm-use-legacy-eh"]
    for item in rel_sources:
        rel = str(item)
        if rel.lower().endswith((".cpp", ".cc", ".cxx")):
            cxx_sources.append(rel)
        else:
            sources.append(rel)
    eh = impl.get("wasm_eh") or {}
    if isinstance(eh, dict):
        cxx_sources.extend(str(item) for item in (eh.get("sources") or []))
        if eh.get("flags"):
            cxx_flags = [str(flag) for flag in eh["flags"]]
    includes: list[str] = []
    for rel in [*(impl.get("include") or []), *(arch_impl.get("include") or [])]:
        includes.append(str(rel))
    return sources, cxx_sources, includes, cxx_flags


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
    name = str(system["metadata"]["name"])
    version = str(system["metadata"]["version"])
    web_dir = out_dir / "web"
    web_dir.mkdir(parents=True, exist_ok=True)
    stale_apps = web_dir / "apps"
    if stale_apps.is_dir():
        shutil.rmtree(stale_apps)
    stale_verify = web_dir / "verify"
    if stale_verify.is_dir():
        shutil.rmtree(stale_verify)
    stale_verify_json = web_dir / "verify.json"
    if stale_verify_json.is_file():
        stale_verify_json.unlink()
    for stale_wasm in web_dir.glob("*.wasm"):
        stale_wasm.unlink()
    build_dir = out_dir / "build" / "wasm-web"
    modules_dir = build_dir / "modules"
    modules_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = web_dir / "manifest.yml"
    log: list[str] = []
    log_path = build_dir / "build.log"

    def report(percent: int, label: str) -> None:
        if progress:
            progress(max(0, min(100, percent)), label)

    def finish_error(message: str) -> dict:
        log.append(message)
        log_path.write_text("\n".join(log), encoding="utf-8")
        manifest = {
            "apiVersion": "osa/v0",
            "kind": "WasmBundle",
            "system": name,
            "version": version,
            "target": system.get("target"),
            "family": plan.get("family"),
            "toolchain": plan.get("toolchain"),
            "implementation": implementation_name,
            "arch": WASM_ARCH,
            "components": {},
            "built": 0,
            "skipped": 0,
            "ok": False,
            "launcher": {"ok": False, "kind": "wasm-web", "error": message},
        }
        util.save_yaml(manifest_path, manifest)
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [message],
            "manifest": manifest,
            "manifest_path": str(manifest_path),
            "sim_dir": str(web_dir),
            "web_dir": str(web_dir),
            "launcher": manifest["launcher"],
        }

    try:
        workers = compile_pool.resolve_jobs(jobs)
    except ValueError as exc:
        return finish_error(str(exc))
    try:
        tools = _find_wasm_tools(root)
    except Exception as exc:
        return finish_error(str(exc))
    node = _find_node(root)
    if not node:
        return finish_error("node not found (required to verify wasm-bundle boot script)")
    cc = tools["cc"]
    cxx = tools["cxx"]
    wasm_ld = tools["ld"]
    compiler_rt = tools["rt"]
    eh_libs = tools.get("eh_libs") or []
    if not eh_libs:
        return finish_error(
            "libc++abi-legacyexcept.a/libunwind-legacyexcept.a not found; "
            "cannot build the wasm exception-handling scheduler bridge"
        )

    env = builder.build_env(build_dir)
    build_cfg = dict(family.get("build") or {})
    build_cfg.update(system.get("build") or {})
    opt_raw = build_cfg.get("opt_level", 2)
    opt = str(opt_raw) if opt_raw in (0, 1, 2, 3, "0", "1", "2", "3") else "2"
    extra_cflags = [str(flag) for flag in (build_cfg.get("cflags") or [])]
    flags = [
        f"--target={WASM_TARGET}",
        "-ffreestanding",
        "-fno-stack-protector",
        "-fno-asynchronous-unwind-tables",
        "-fno-unwind-tables",
        "-fno-strict-aliasing",
        f"-O{opt}",
        "-D_POSIX_C_SOURCE=200809L",
        "-D_XOPEN_SOURCE=700",
        *extra_cflags,
    ]
    cxx_base_flags = [
        f"--target={WASM_TARGET}",
        "-ffreestanding",
        "-fno-stack-protector",
        "-fno-strict-aliasing",
        f"-O{opt}",
        "-D_POSIX_C_SOURCE=200809L",
        "-D_XOPEN_SOURCE=700",
        *extra_cflags,
    ]

    def resolve_download(message: str) -> None:
        log.append(message)
        report(1, message)

    common_include = (root / "components" / "common" / "include").resolve()
    libuser_dir = spec.component_dir(root, "libuser")
    libuser_doc = spec.load_component(root, "libuser")
    lib_impl = (libuser_doc.get("implementations") or {}).get("wasm")
    if not lib_impl:
        return finish_error("libuser has no wasm backend implementation")
    libuser_include = (libuser_dir / "include").resolve()
    runtime_c_dir = (root / "components" / "runtime" / "runtime-c").resolve()
    runtime_c_include = runtime_c_dir / "include"

    module_includes: list[Path] = [
        common_include,
        libuser_include,
        runtime_c_include,
    ]
    lib_sources: list[Path] = []
    if lib_impl.get("source"):
        lib_sources.append(_resolve(root, libuser_dir, libuser_doc, lib_impl["source"], resolve_download))
    for rel in lib_impl.get("sources") or []:
        lib_sources.append(_resolve(root, libuser_dir, libuser_doc, rel, resolve_download))
    lib_user_cfg = lib_impl.get("user") or {}
    for rel in [
        *(lib_user_cfg.get("include") or []),
        *(lib_impl.get("include") or []),
    ]:
        inc = _resolve(root, libuser_dir, libuser_doc, rel, resolve_download)
        if inc.is_dir() and inc not in module_includes:
            module_includes.append(inc)

    user_lib_ids = [str(item) for item in spec.resolve_user_libs(build_cfg)]
    if "musl" not in user_lib_ids:
        lib_sources.extend(
            [
                (runtime_c_dir / "src" / "memory.c").resolve(),
                (runtime_c_dir / "src" / "string.c").resolve(),
            ]
        )

    planned_libs: list[tuple[str, list[Path], list[Path]]] = []
    for lib_id in user_lib_ids:
        lib_id = str(lib_id)
        if lib_id == "libuser":
            continue
        lib_dir = spec.component_dir(root, lib_id)
        lib_doc = spec.load_component(root, lib_id)
        lib_impls = lib_doc.get("implementations") or {}
        impl_name = implementation_name
        if impl_name == "default" and "wasm" in lib_impls:
            impl_name = "wasm"
        impl = lib_impls.get(impl_name) or lib_impls.get("default") or {}
        if not impl:
            return finish_error(f"user lib {lib_id} has no implementation")
        lib_user = impl.get("user") or {}
        rel_sources: list[str] = []
        main_source = lib_user.get("source") or impl.get("source")
        if main_source:
            rel_sources.append(str(main_source))
        rel_sources.extend(
            str(item)
            for item in (impl.get("sources") or lib_user.get("sources") or [])
        )
        rel_sources = list(dict.fromkeys(rel_sources))
        if not rel_sources:
            return finish_error(f"user lib {lib_id} has no source")
        public_includes: list[Path] = []
        for rel in lib_user.get("include") or []:
            public_includes.append(
                _resolve(root, lib_dir, lib_doc, rel, resolve_download)
            )
        if (lib_dir / "include").is_dir():
            default_inc = (lib_dir / "include").resolve()
            if default_inc not in public_includes:
                public_includes.append(default_inc)
        private_includes: list[Path] = []
        for rel in impl.get("include") or []:
            private_includes.append(
                _resolve(root, lib_dir, lib_doc, rel, resolve_download)
            )
        if lib_user.get("include_first"):
            for inc in reversed(public_includes):
                if inc not in module_includes:
                    module_includes.insert(0, inc)
        else:
            for inc in public_includes:
                if inc not in module_includes:
                    module_includes.append(inc)
        lib_includes = list(dict.fromkeys([*private_includes, *module_includes]))
        lib_ident = re.sub(r"[^0-9A-Za-z_]", "_", lib_id)
        resolved_sources: list[Path] = []
        for rel in rel_sources:
            src = _resolve(root, lib_dir, lib_doc, rel, resolve_download)
            if not src.is_file():
                if src.suffix.lower() in (".s", ".asm"):
                    log.append(f"skip missing asm source: {rel}")
                    continue
                return finish_error(f"user lib {lib_id}: source not found: {src}")
            resolved_sources.append(src)
        if lib_id == "musl":
            for extra in ("port/wasm32/syscall_cp.c", "port/wasm32/setjmp.c"):
                extra_path = (lib_dir / extra).resolve()
                if extra_path.is_file():
                    resolved_sources.append(extra_path)
        planned_libs.append((lib_ident, lib_includes, resolved_sources))

    def compile_job(
        src: Path,
        obj: Path,
        includes: list[Path],
        extra: list[str],
        label: str,
        error: str,
    ) -> compile_pool.CompileJob:
        command = [cc, *flags, *extra]
        for inc in includes:
            if inc.is_dir():
                command += ["-I", str(inc)]
        command += ["-c", str(src), "-o", str(obj)]
        return compile_pool.CompileJob(command, label, error)

    def compile_cxx_job(
        src: Path,
        obj: Path,
        includes: list[Path],
        cxx_flags: list[str],
        extra: list[str],
        label: str,
        error: str,
    ) -> compile_pool.CompileJob:
        command = [cxx, *cxx_base_flags, *cxx_flags, *extra]
        for inc in includes:
            if inc.is_dir():
                command += ["-I", str(inc)]
        command += ["-c", str(src), "-o", str(obj)]
        return compile_pool.CompileJob(command, label, error)

    def run_jobs(
        jobs_list: list[compile_pool.CompileJob],
        label: str,
        base: int,
        span: int,
    ) -> list[compile_pool.CompileResult]:
        if not jobs_list:
            return []
        for job in jobs_list:
            log.append("$ " + " ".join(job.command))

        def on_complete(result: compile_pool.CompileResult, completed: int) -> None:
            if result.output:
                log.append(result.output.rstrip())
            report(base + int(span * completed / len(jobs_list)), f"{label} {result.job.label}")

        results = compile_pool.run_compiles(
            jobs_list,
            workers=workers,
            cwd=build_dir,
            env=env,
            on_complete=on_complete,
        )
        log_path.write_text("\n".join(log), encoding="utf-8")
        return results

    # ------------------------------------------------------------------
    # Compile libuser + user libs (real musl wasm32 port) once.
    # ------------------------------------------------------------------
    report(3, "编译 libuser/musl (wasm32)")
    common_jobs: list[compile_pool.CompileJob] = []
    common_objs: list[Path] = []
    for idx, src in enumerate(lib_sources):
        if not src.is_file():
            return finish_error(f"module source not found: {src}")
        obj = modules_dir / f"lu-{idx:03d}-{src.stem}.o"
        common_objs.append(obj)
        common_jobs.append(
            compile_job(src, obj, module_includes, [], src.name,
                        f"libuser compile failed: {src.name}")
        )
    for lib_ident, lib_includes, lib_sources_list in planned_libs:
        for idx, src in enumerate(lib_sources_list):
            obj = modules_dir / f"{lib_ident}-{idx:03d}-{src.stem}.o"
            common_objs.append(obj)
            common_jobs.append(
                compile_job(src, obj, lib_includes, [],
                            f"{lib_ident}:{src.name}",
                            f"user lib {lib_ident} compile failed: {src.name}")
            )
    results = run_jobs(common_jobs, "编译", 3, 35)
    for result in results:
        if result.returncode != 0:
            return finish_error(f"{result.job.error}: {result.output[-1600:]}")

    # ------------------------------------------------------------------
    # Collect user apps and their providers (lwIP for ping-musl).
    # ------------------------------------------------------------------
    assembly_plan = plan.get("assembly") or {}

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
        arch_impl = impl.get(WASM_ARCH) if isinstance(impl.get(WASM_ARCH), dict) else {}
        user_impl = impl.get("user") or {}
        if user_impl:
            role = str(provider_doc.get("role") or "")
            if role in ("service", "driver"):
                rels = [user_impl.get("source"), *(user_impl.get("sources") or [])]
                for rel in rels:
                    if not rel:
                        continue
                    path = _resolve(root, provider_dir, provider_doc, rel, resolve_download)
                    if path.is_file() and path not in sources:
                        sources.append(path)
            for rel in [*(user_impl.get("include") or []), *(arch_impl.get("include") or [])]:
                inc = _resolve(root, provider_dir, provider_doc, rel, resolve_download)
                if inc.is_dir() and inc not in includes:
                    includes.append(inc)
            default_inc = provider_dir / "include"
            if default_inc.is_dir():
                resolved_inc = default_inc.resolve()
                if resolved_inc not in includes:
                    includes.append(resolved_inc)
        for interface_id in provider_doc.get("requires") or []:
            next_id = providers.get(str(interface_id))
            if next_id:
                collect_provider_assets(next_id, providers, seen, sources, includes)

    apps = assembly.user_apps(assembly_plan)
    if not apps:
        return finish_error("wasm-bundle profile has no user apps")

    app_specs: list[dict] = []
    for app in apps:
        app_id = str(app["id"])
        comp_id = str(app["component"])
        ident = re.sub(r"[^0-9A-Za-z_]", "_", app_id)
        comp_dir = spec.component_dir(root, comp_id)
        doc = spec.load_component(root, comp_id)
        impls = doc.get("implementations") or {}
        impl = impls.get(implementation_name) or impls.get("default") or {}
        user_impl = impl.get("user") or {}
        app_main = user_impl.get("source") or impl.get("source")
        app_rel_sources: list[Path] = []
        if app_main:
            app_rel_sources.append(_resolve(root, comp_dir, doc, app_main, resolve_download))
        for rel in (user_impl.get("sources") or impl.get("sources") or []):
            app_rel_sources.append(_resolve(root, comp_dir, doc, rel, resolve_download))
        if not app_rel_sources:
            return finish_error(f"user app {app_id} has no source")
        app_includes = list(module_includes)
        for rel in [*(impl.get("include") or []), *(user_impl.get("include") or [])]:
            inc = _resolve(root, comp_dir, doc, rel, resolve_download)
            if inc.is_dir():
                app_includes.append(inc)
        if (comp_dir / "include").is_dir():
            app_includes.append((comp_dir / "include").resolve())
        provider_sources: list[Path] = []
        provider_includes: list[Path] = []
        providers = assembly.providers_for(assembly_plan, app_id)
        seen_providers: set[str] = set()
        for interface_id in doc.get("requires") or []:
            provider_id = providers.get(str(interface_id))
            if provider_id:
                collect_provider_assets(
                    provider_id, providers, seen_providers,
                    provider_sources, provider_includes,
                )
        for inc in provider_includes:
            if inc not in app_includes:
                app_includes.append(inc)
        app_specs.append(
            {
                "id": app_id,
                "component": comp_id,
                "ident": ident,
                "sources": app_rel_sources,
                "provider_sources": provider_sources,
                "includes": app_includes,
            }
        )

    # ------------------------------------------------------------------
    # Build the OAFS2 work image (boot.sh + tiny WASMAPP manifests).
    # ------------------------------------------------------------------
    report(40, "生成 OAFS2 镜像与入口表")
    boot_script = str(build_cfg.get("boot_script") or "")
    if not boot_script.strip():
        boot_script = "\n".join(str(spec_item["id"]) for spec_item in app_specs)
    image_files = []
    for spec_item in app_specs:
        app_id = spec_item["id"]
        image_files.append((app_id, f"WASMAPP:{app_id}\n".encode()))
    boot_text = boot_script if boot_script.endswith("\n") else boot_script + "\n"
    image_files.append(("boot.sh", boot_text.encode()))
    for entry in build_cfg.get("user_files") or []:
        if not isinstance(entry, dict):
            continue
        raw_path = str(entry.get("path") or "").replace("\\", "/").strip("/")
        if not raw_path or "/" in raw_path:
            return finish_error(
                f"wasm-bundle user_files must use flat root paths: {raw_path!r}"
            )
        if entry.get("source") is not None:
            source = Path(str(entry["source"]))
            if not source.is_absolute():
                source = root / source
            if not source.is_file():
                return finish_error(f"wasm-bundle user_files source not found: {source}")
            data = source.read_bytes()
        elif entry.get("text") is not None:
            data = str(entry["text"]).encode("utf-8")
        else:
            continue
        image_files.append((raw_path, data))
    image_path = build_dir / "sim_disk_work.img"
    if image_path.exists():
        image_path.unlink()
    oafs2_image.format_disk(image_path, files=image_files)
    image_bytes = image_path.read_bytes()
    first_nonzero = 0
    while first_nonzero < len(image_bytes) and image_bytes[first_nonzero] == 0:
        first_nonzero += 1
    image_tail = image_bytes[first_nonzero:]
    init_id = "sh" if any(s["id"] == "sh" for s in app_specs) else app_specs[0]["id"]
    init_manifest = f"WASMAPP:{init_id}\n".encode()

    # Generated headers shared by kernel components.
    platform = plan.get("platform") or {
        "id": "wasm32-web",
        "firmware": "wasm-bundle",
        "board": {"model": "WebAssembly", "soc": "wasm32"},
        "cpu": {"model": "wasm32"},
    }
    info_header = build_dir / "oa_build_info.h"
    image_config.write_build_info_header(info_header, system, platform)
    app_config_header = build_dir / "oa_app_config.generated.h"
    util.write_text_if_changed(
        app_config_header,
        "/* Generated for the wasm-bundle system. */\n"
        "#ifndef OA_APP_CONFIG_GENERATED_H\n"
        "#define OA_APP_CONFIG_GENERATED_H\n"
        f'#define OA_APP_NAME "{name}"\n'
        "#define OA_APP_ENDPOINT 0\n"
        '#define OA_APP_ROOT_DEVICE ""\n'
        '#define OA_APP_ROOT_FS "oafs2"\n'
        '#define OA_APP_ROOT_PATH "/ext2"\n'
        "#endif\n",
    )

    # Generated app entry table for loader-wasm.
    app_table_c = build_dir / "oa_wasm_apps_generated.c"
    table_lines = [
        '#include "oa_wasm_apps.h"',
        "",
    ]
    for spec_item in app_specs:
        table_lines.append(
            f"extern void oa_app_{spec_item['ident']}_entry(int, char **, char **);"
        )
    table_lines.append("")
    table_lines.append("const oa_wasm_app_t oa_wasm_apps[] = {")
    for spec_item in app_specs:
        table_lines.append(
            f'    {{"{spec_item["id"]}", oa_app_{spec_item["ident"]}_entry}},'
        )
    table_lines.append("};")
    table_lines.append(
        "const unsigned long oa_wasm_apps_count = "
        "sizeof(oa_wasm_apps) / sizeof(oa_wasm_apps[0]);"
    )
    util.write_text_if_changed(app_table_c, "\n".join(table_lines) + "\n")

    blobs_c = build_dir / "oa_wasm_blobs_generated.c"
    util.write_text_if_changed(
        blobs_c,
        _c_bytes("oa_init_elf", init_manifest)
        + f"const unsigned long oa_init_elf_size = {len(init_manifest)}UL;\n"
        + _c_bytes("sim_disk_work_image", image_tail)
        + f"const unsigned long sim_disk_work_image_offset = {first_nonzero}UL;\n"
        + f"const unsigned long sim_disk_work_image_size = {len(image_tail)}UL;\n",
    )

    # ------------------------------------------------------------------
    # Compile kernel/host-domain components (reused + *-wasm low layers).
    # ------------------------------------------------------------------
    report(42, "编译内核组件 (wasm32)")
    kernel_includes: list[Path] = [
        build_dir.resolve(),
        common_include,
        runtime_c_include,
    ]
    kernel_c_sources: list[Path] = []
    kernel_source_flags: dict[Path, list[str]] = {}
    kernel_cxx_sources: list[Path] = []
    kernel_cxx_flags: list[str] = []
    net_renames = [
        f"-D{sym}=net_wasm_{sym[4:]}"
        for sym in (
            "net_open", "net_close", "net_mac", "net_link",
            "net_info", "net_read", "net_write", "net_stats",
        )
    ]
    components = plan.get("components") or {}
    for key, info in components.items():
        src_ref = info.get("source")
        if not src_ref:
            continue
        comp_dir = (root / str(src_ref)).resolve()
        comp_id = spec.component_id_from_source(src_ref)
        try:
            doc = spec.load_component(root, comp_id)
        except Exception:
            continue
        impl_name = str(info.get("implementation") or implementation_name)
        collected = _collect_component(comp_dir, doc, impl_name)
        if not collected:
            continue
        rel_sources, rel_cxx, rel_includes, cxx_flags = collected
        for rel in rel_includes:
            inc = _resolve(root, comp_dir, doc, rel, resolve_download)
            if inc.is_dir() and inc not in kernel_includes:
                kernel_includes.append(inc)
        default_inc = comp_dir / "include"
        if default_inc.is_dir():
            resolved_inc = default_inc.resolve()
            if resolved_inc not in kernel_includes:
                kernel_includes.append(resolved_inc)
        for rel in rel_sources:
            src = _resolve(root, comp_dir, doc, rel, resolve_download)
            if src.is_file():
                if src not in kernel_c_sources:
                    kernel_c_sources.append(src)
                if comp_id.rsplit("/", 1)[-1] in ("net-wasm", "posix-net"):
                    src_flags = kernel_source_flags.setdefault(src, [])
                    for flag in net_renames:
                        if flag not in src_flags:
                            src_flags.append(flag)
            elif src.suffix.lower() not in (".s", ".asm"):
                return finish_error(f"component {key}: source not found: {src}")
        for rel in rel_cxx:
            src = _resolve(root, comp_dir, doc, rel, resolve_download)
            if src.is_file() and src not in kernel_cxx_sources:
                kernel_cxx_sources.append(src)
                for flag in cxx_flags:
                    if flag not in kernel_cxx_flags:
                        kernel_cxx_flags.append(flag)

    kernel_extra = [
        f"-DOA_EXEC_BUF_SIZE={WASM_EXEC_BUF_SIZE}",
        "-include",
        str(info_header),
    ]
    kernel_jobs: list[compile_pool.CompileJob] = []
    kernel_objs: list[Path] = []
    for idx, src in enumerate(kernel_c_sources):
        obj = modules_dir / f"k-{idx:03d}-{src.stem}.o"
        kernel_objs.append(obj)
        kernel_jobs.append(
            compile_job(src, obj, kernel_includes,
                        [*kernel_extra, *kernel_source_flags.get(src, [])],
                        f"kernel:{src.name}",
                        f"kernel component compile failed: {src.name}")
        )
    for idx, src in enumerate(kernel_cxx_sources):
        obj = modules_dir / f"kcxx-{idx:03d}-{src.stem}.o"
        kernel_objs.append(obj)
        kernel_jobs.append(
            compile_cxx_job(src, obj, kernel_includes, kernel_cxx_flags,
                            kernel_extra, f"kernel-cxx:{src.name}",
                            f"kernel cxx compile failed: {src.name}")
        )
    for gen_src, gen_name in ((app_table_c, "app_table"), (blobs_c, "blobs")):
        obj = modules_dir / f"gen-{gen_name}.o"
        kernel_objs.append(obj)
        kernel_jobs.append(
            compile_job(gen_src, obj, kernel_includes, kernel_extra,
                        f"gen:{gen_name}", f"generated {gen_name} compile failed")
        )
    results = run_jobs(kernel_jobs, "编译内核", 42, 28)
    for result in results:
        if result.returncode != 0:
            return finish_error(f"{result.job.error}: {result.output[-1600:]}")

    # ------------------------------------------------------------------
    # Compile user apps + providers + entries.
    # ------------------------------------------------------------------
    report(70, "编译用户应用 (wasm32)")
    user_jobs: list[compile_pool.CompileJob] = []
    user_objs: list[Path] = []
    provider_cache: dict[Path, Path] = {}
    for spec_item in app_specs:
        app_id = spec_item["id"]
        ident = spec_item["ident"]
        app_dir = modules_dir / "apps" / ident
        app_dir.mkdir(parents=True, exist_ok=True)
        for idx, src in enumerate(spec_item["sources"]):
            if not src.is_file():
                return finish_error(f"user app {app_id}: source not found: {src}")
            obj = app_dir / f"app-{idx:03d}-{src.stem}.o"
            user_objs.append(obj)
            user_jobs.append(
                compile_job(src, obj, spec_item["includes"],
                            [f"-Dmain=oa_app_{ident}_main"],
                            f"{app_id}:{src.name}",
                            f"user app {app_id} compile failed: {src.name}")
            )
        for idx, src in enumerate(spec_item["provider_sources"]):
            if not src.is_file():
                return finish_error(f"user app {app_id}: provider source not found: {src}")
            if src in provider_cache:
                continue
            obj = app_dir / f"prov-{idx:03d}-{src.stem}.o"
            provider_cache[src] = obj
            user_objs.append(obj)
            user_jobs.append(
                compile_job(src, obj, spec_item["includes"], [],
                            f"{app_id}:provider:{src.name}",
                            f"user app {app_id} provider compile failed: {src.name}")
            )
        param_count = _main_param_count(spec_item["sources"][0])
        entry_c = app_dir / f"{ident}_entry.c"
        util.write_text_if_changed(entry_c, _entry_source(ident, param_count))
        entry_obj = app_dir / f"{ident}_entry.o"
        user_objs.append(entry_obj)
        user_jobs.append(
            compile_job(entry_c, entry_obj, spec_item["includes"], [],
                        f"{ident}_entry.c",
                        f"user app {app_id} entry compile failed")
        )
    results = run_jobs(user_jobs, "编译应用", 70, 12)
    for result in results:
        if result.returncode != 0:
            return finish_error(f"{result.job.error}: {result.output[-1600:]}")

    # ------------------------------------------------------------------
    # Link the single wasm system module.
    # ------------------------------------------------------------------
    report(84, "链接系统 wasm 模块")
    out_wasm = web_dir / "os.wasm"
    if out_wasm.exists():
        out_wasm.unlink()
    all_objs = [*common_objs, *kernel_objs, *user_objs]
    rsp = build_dir / "system.rsp"
    _write_response_file(rsp, [str(path) for path in all_objs])
    link_cmd = [
        wasm_ld,
        "--no-entry",
        "--export=oa_wasm_main",
        "--export=oa_wasm_resume_input",
        "--export=__stack_pointer",
        "--export-memory",
        f"--initial-memory={WASM_INITIAL_MEMORY}",
        f"--max-memory={WASM_MAX_MEMORY}",
        f"--global-base={WASM_GLOBAL_BASE}",
        "--stack-first",
        "-z",
        f"stack-size={WASM_STACK_SIZE}",
        "--allow-undefined",
        "--strip-debug",
        "-o",
        str(out_wasm),
        "@" + str(rsp),
    ]
    if "input-wasm" in user_lib_ids:
        link_cmd.insert(4, "--export=oa_wasm_pointer_event")
    if compiler_rt:
        link_cmd.append(compiler_rt)
    link_cmd.extend(eh_libs)
    log.append("$ " + " ".join(link_cmd))
    proc = subprocess.run(
        link_cmd,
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
    if proc.returncode != 0 or not out_wasm.is_file():
        tail = (proc.stdout or "") + (proc.stderr or "")
        return finish_error(f"wasm system link failed: {tail[-2000:]}")

    # ------------------------------------------------------------------
    # Stage the browser/Node bundle.
    # ------------------------------------------------------------------
    report(88, "生成 Web 运行时")
    runtime_dir = Path(__file__).resolve().parents[1] / "web_runtime"
    for filename in ("runtime.js", "run.cjs", "index.html"):
        source = runtime_dir / filename
        if not source.is_file():
            return finish_error(f"web runtime asset missing: {source}")
        shutil.copy2(source, web_dir / filename)
    for filename in ("nsh_host.js",):
        source = runtime_dir / filename
        if source.is_file():
            shutil.copy2(source, web_dir / filename)
    nsh_runtime_src = runtime_dir / "nsh"
    if build_cfg.get("nsh_desktop") and nsh_runtime_src.is_dir():
        nsh_runtime_dst = web_dir / "nsh"
        if nsh_runtime_dst.exists():
            shutil.rmtree(nsh_runtime_dst)
        shutil.copytree(nsh_runtime_src, nsh_runtime_dst)
        nsh_assets = nsh_runtime_dst / "assets"
        nsh_assets.mkdir(parents=True, exist_ok=True)
        staged_user_files: list[str] = []
        for entry in build_cfg.get("user_files") or []:
            if not isinstance(entry, dict):
                continue
            raw_path = str(entry.get("path") or "").replace("\\", "/").strip("/")
            if not raw_path or "/" in raw_path:
                continue
            if entry.get("source") is not None:
                source = Path(str(entry["source"]))
                if not source.is_absolute():
                    source = root / source
                data = source.read_bytes()
            elif entry.get("text") is not None:
                data = str(entry["text"]).encode("utf-8")
            else:
                continue
            (nsh_assets / raw_path).write_bytes(data)
            staged_user_files.append(raw_path)
        (nsh_assets / "user_files.json").write_text(
            json.dumps(staged_user_files, ensure_ascii=False) + "\n",
            encoding="utf-8",
        )
    index_path = web_dir / "index.html"
    index_text = index_path.read_text(encoding="utf-8")
    index_path.write_text(
        index_text.replace("musl-sim web", f"{name} web"), encoding="utf-8"
    )

    expect = [
        str(item)
        for item in ((system.get("verify") or {}).get("expect") or [])
        if str(item)
    ]
    app_entries: dict[str, dict] = {}
    for spec_item in app_specs:
        app_entries[spec_item["id"]] = {
            "component": spec_item["component"],
            "ok": True,
            "implementation": implementation_name,
            "manifest": f"WASMAPP:{spec_item['id']}",
        }
    bundle_config = {
        "name": name,
        "version": version,
        "system": name,
        "arch": WASM_ARCH,
        "target": system.get("target"),
        "family": plan.get("family"),
        "wasm": "os.wasm",
        "entry": "oa_wasm_main",
        "stack_top": WASM_STACK_TOP,
        "boot_script": boot_script,
        "expect": expect,
        "apps": app_entries,
        "nsh_desktop": bool(build_cfg.get("nsh_desktop")),
    }
    config_json = json.dumps(bundle_config, indent=2, ensure_ascii=False)
    (web_dir / "bundle.json").write_text(config_json + "\n", encoding="utf-8")
    (web_dir / "config.js").write_text(
        "globalThis.OSA_WEB_CONFIG = " + config_json + ";\n", encoding="utf-8"
    )

    # ------------------------------------------------------------------
    # Smoke test the system boot with Node.
    # ------------------------------------------------------------------
    report(92, "运行 Web smoke")
    smoke_proc = subprocess.run(
        [*_node_command(str(node)), "run.cjs"],
        cwd=web_dir,
        env=env,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=180,
    )
    smoke_stdout = smoke_proc.stdout or ""
    smoke_stderr = smoke_proc.stderr or ""
    missing = [marker for marker in expect if marker not in smoke_stdout]
    smoke_ok = smoke_proc.returncode == 0 and not missing
    if smoke_stdout:
        log.append(smoke_stdout.rstrip())
    if smoke_stderr:
        log.append(smoke_stderr.rstrip())
    log_path.write_text("\n".join(log), encoding="utf-8")

    manifest = {
        "apiVersion": "osa/v0",
        "kind": "WasmBundle",
        "system": name,
        "version": version,
        "target": system.get("target"),
        "family": plan.get("family"),
        "toolchain": plan.get("toolchain"),
        "implementation": implementation_name,
        "arch": WASM_ARCH,
        "wasm": "os.wasm",
        "entry": "oa_wasm_main",
        "components": app_entries,
        "built": len(app_entries) if smoke_ok else 0,
        "skipped": 0,
        "launcher": {
            "ok": bool(smoke_ok),
            "kind": "wasm-web",
            "entry": "index.html",
            "runtime": "runtime.js",
            "bundle": "bundle.json",
            "runner": "run.cjs",
        },
        "boot_script": boot_script,
        "expect": expect,
        "smoke": {
            "ok": bool(smoke_ok),
            "returncode": smoke_proc.returncode,
            "missing": missing,
            "stdout": smoke_stdout[-2000:],
            "stderr": smoke_stderr[-1000:],
        },
    }
    manifest["ok"] = bool(smoke_ok)
    util.save_yaml(manifest_path, manifest)
    report(100, "完成")
    errors: list[str] = []
    if not smoke_ok:
        if missing:
            errors.append("wasm smoke missing expectations: " + ", ".join(missing))
        if smoke_proc.returncode != 0:
            errors.append(
                f"wasm smoke exited with {smoke_proc.returncode}: "
                f"{(smoke_stderr or smoke_stdout)[-1000:]}"
            )
    return {
        "ok": manifest["ok"],
        "built": manifest["built"],
        "skipped": 0,
        "cached": False,
        "errors": errors,
        "manifest": manifest,
        "manifest_path": str(manifest_path),
        "sim_dir": str(web_dir),
        "web_dir": str(web_dir),
        "launcher": manifest["launcher"],
    }
