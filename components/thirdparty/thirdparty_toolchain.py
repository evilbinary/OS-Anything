# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-27
#
# Shared ymake toolchain for OS-Anything third-party components.
#
# Mirrors the ymake toolchain registration pattern (see ymake/toolchain.py and
# ymake/automake.py): a component's ya.py calls init(...) to register the
# toolchain, then uses the normal ymake DSL (target/add_files/...).
from __future__ import annotations

import os
import shutil
import subprocess
from dataclasses import dataclass
from pathlib import Path


def _env_tool(name: str):
    value = os.environ.get(name)
    if value:
        path = Path(value)
        if path.is_file():
            return str(path)
        found = shutil.which(value)
        if found:
            return found
    return None


def _resolve_tools():
    cc = _env_tool("CC") or shutil.which("clang") or "/usr/bin/clang"
    cxx = _env_tool("CXX")
    if not cxx:
        sibling = Path(cc).with_name("clang++" + Path(cc).suffix)
        cxx = str(sibling) if sibling.is_file() else cc
    ar = _env_tool("AR")
    if not ar:
        sibling = Path(cc).with_name("llvm-ar" + Path(cc).suffix)
        ar = str(sibling) if sibling.is_file() else (
            shutil.which("llvm-ar")
            or shutil.which("aarch64-none-elf-ar")
            or shutil.which("ar")
            or "ar"
        )
    return cc, cxx, ar


def _resolve_lld():
    ld = _env_tool("LD")
    if ld:
        return ld
    cc = _env_tool("CC") or shutil.which("clang") or "/usr/bin/clang"
    cc_path = Path(cc)
    for name in ("ld.lld" + cc_path.suffix, "ld.lld", "ld.lld.exe"):
        candidate = cc_path.with_name(name)
        if candidate.is_file():
            return str(candidate)
    return shutil.which("ld.lld") or shutil.which("ld.lld.exe")


CC, CXX, AR = _resolve_tools()
LLD = _resolve_lld()
DEFAULT_TOOLCHAIN = "osa-clang"


def _ar_supports_response_file(ar: str) -> bool:
    """Return whether ar accepts @file response arguments.

    GNU ar and llvm-ar support them; BSD/Apple ar does not and treats the
    argument as a missing input file.
    """
    try:
        proc = subprocess.run(
            [ar, "--version"], capture_output=True, text=True, timeout=5
        )
    except (OSError, subprocess.SubprocessError):
        return False
    text = ((proc.stdout or "") + (proc.stderr or "")).lower()
    return proc.returncode == 0 and ("gnu ar" in text or "llvm" in text)
ARCH_CFLAGS = [
    "--target=aarch64-none-elf",
    "-march=armv8-a",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-asynchronous-unwind-tables",
    "-O2",
    "-D_GNU_SOURCE",
]


@dataclass
class ThirdPartyPaths:
    """Uniform third-party component build layout.

    All ymake-based thirdparty components put their extracted sources under
    .cache/third_party/<hash>, generated headers under
    .cache/thirdparty/<id>/osa-build/include, ymake scratch files under
    .cache/thirdparty/<id>/osa-build/ymake and archives under
    .cache/thirdparty/<id>/osa-libs/lib<target>.a.
    """

    component_id: str
    component_dir: Path
    root: Path
    target: str
    cache_dir: Path
    out_dir: Path
    include_dir: Path
    ymake_dir: Path
    obj_dir: Path
    ymake_cache_dir: Path
    lib_dir: Path

    @property
    def archive(self) -> Path:
        return self.lib_dir / f"lib{self.target}.a"

    def ensure_layout(self) -> None:
        for directory in (
            self.include_dir,
            self.ymake_dir,
            self.obj_dir,
            self.ymake_cache_dir,
            self.lib_dir,
        ):
            directory.mkdir(parents=True, exist_ok=True)

    def layout(self, cwd: Path | str | None = None) -> dict:
        """Return the build-dir/build-obj-dir/cache-dir mapping for ymake.

        Paths are relative to the ymake project working directory (the
        extracted third_party source root for generic builds).
        """
        base = Path(cwd) if cwd is not None else self.component_dir
        builder_rel = os.path.relpath(self.lib_dir, base)
        obj_rel = os.path.relpath(self.obj_dir, base)
        cache_rel = os.path.relpath(self.ymake_cache_dir, base)
        depth = len(Path(os.path.relpath(self.root, base)).parts)
        obj_pad = os.path.join(*[f"_pad{i}" for i in range(depth)])
        return {
            "build-dir": builder_rel,
            "build-obj-dir": os.path.join(obj_rel, obj_pad),
            "cache-dir": cache_rel,
        }

    def source(self, component_id: str | None = None) -> Path:
        """Fetch and return the pinned third_party source root for a component."""
        from osa import spec, thirdparty

        cid = component_id or self.component_id
        component = spec.load_component(self.root, cid)
        component_dir = spec.component_dir(self.root, cid)
        return thirdparty.ensure_component_source(
            self.root, component, component_dir
        )


def paths(
    component_id: str,
    component_dir: Path | str | None = None,
    target: str | None = None,
    root: Path | str | None = None,
) -> ThirdPartyPaths:
    """Initialise standard third-party build paths for one component."""
    root_path = Path(root) if root is not None else Path(__file__).resolve().parents[2]
    comp_dir = (
        Path(component_dir)
        if component_dir is not None
        else Path(__file__).resolve().parent / component_id
    )
    target_name = target or component_id
    cache = root_path / ".cache" / "thirdparty" / component_id
    out_dir = cache / "osa-build"
    return ThirdPartyPaths(
        component_id=component_id,
        component_dir=comp_dir,
        root=root_path,
        target=target_name,
        cache_dir=cache,
        out_dir=out_dir,
        include_dir=out_dir / "include",
        ymake_dir=out_dir / "ymake",
        obj_dir=out_dir / "ymake" / "obj",
        ymake_cache_dir=out_dir / "ymake" / "cache",
        lib_dir=cache / "osa-libs",
    )


def _object_name(path: str) -> str:
    base, ext = os.path.splitext(path)
    if ext in (".c", ".cc", ".cxx", ".cpp", ".s", ".S"):
        return base + ".o"
    return path


def build_prepare(tool, target, opt=None) -> None:
    import builder
    import node

    builder.rule_build(target)
    builder.call_hook_event(target, "on_load")
    builder.call_hook_event(target, "on_config")

    files = node.get_list_args(target.get("files") or [])
    existing = target.get("file-objs") or []
    if existing and len(existing) >= len(files):
        return

    dir_name = target.get("file-path") or "."
    formatted = [node.format_target_var(target, item) for item in files]
    matched = builder.file_match(formatted, dir_name)
    if not matched:
        matched = builder.file_match(formatted)

    build_obj_dir = builder.node_get_formated(target, "build-obj-dir")
    obj_files = []
    for path in matched:
        rel_src = path.replace("\\", "/")
        if os.path.isabs(rel_src):
            try:
                rel_src = os.path.relpath(rel_src, os.getcwd()).replace("\\", "/")
            except ValueError:
                rel_src = os.path.basename(rel_src)
        obj_files.append(
            {
                "obj": os.path.join(build_obj_dir, _object_name(rel_src)),
                "src": path,
            }
        )
    target["file-objs"].extend(obj_files)


def build(tool, target, opt=None) -> None:
    import builder

    opt = opt or {}
    builder.call_hook_event(target, "before_build")
    builder.tool_build(target)
    builder.configfile_build(target)

    file_objs = target.get("file-objs") or []
    if not file_objs:
        if target.get("on_build"):
            builder.build_hook_target(tool, target, opt)
            return
        builder.log.warn(
            "build target {} not found file {}".format(
                target.get("name"), target.get("files")
            )
        )
        return

    build_dir = builder.node_get_formated(target, "build-dir")
    build_obj_dir = builder.node_get_formated(target, "build-obj-dir")
    jobnum = builder.node_get_parent(target, "jobnum") or min(
        8, os.cpu_count() or 4
    )
    os.makedirs(build_dir, exist_ok=True)
    os.makedirs(build_obj_dir, exist_ok=True)

    build_target = builder.get_build_target(target)
    modify_objs = []
    for item in file_objs:
        if tool.get("is_modify")(item.get("src"), item.get("obj")):
            modify_objs.append(item)

    is_modify_target = not os.path.exists(build_target)
    if not modify_objs and not is_modify_target:
        builder.call_hook_event(target, "after_link")
        builder.call_hook_event(target, "after_build")
        return

    import function

    # ymake's get_target_include() deduplicates via set(), which can put a
    # source-tree header ahead of a component's port/include override.  Put
    # the target's own include directories back in declaration order first.
    raw_includes = builder.get_target_include(target)

    def _include_key(flag: str) -> str:
        path = flag[2:] if flag.startswith("-I") else flag
        return os.path.normcase(os.path.abspath(path))

    # Preserve declaration order for the target's own include dirs and drop
    # duplicate paths that differ only in spelling (often target-relative vs
    # project-relative).  Duplicate -I entries break libc++'s #include_next
    # wrappers from reaching the libc headers behind them.
    includedirs = []
    _seen_includes: set[str] = set()
    for item in target.get("file-includedirs") or []:
        flag = "-I" + str(item)
        key = _include_key(flag)
        if key not in _seen_includes:
            _seen_includes.add(key)
            includedirs.append(flag)
    for item in raw_includes:
        key = _include_key(item)
        if key not in _seen_includes:
            _seen_includes.add(key)
            includedirs.append(item)
    cxx_includedirs = [
        f"-I{path}" for path in (tool.get("cxx-includedirs") or [])
    ] + includedirs
    cflags = builder.get_target_cflags(target)
    cxxflags = builder.get_target_cxxflags(target)
    target_kind = target.get("kind")
    if target_kind == "shared":
        # ARCH_CFLAGS carries -fno-pic for freestanding static libraries;
        # shared objects must override it after the project flags.
        cflags = [*cflags, "-fPIC"]
        cxxflags = [*cxxflags, "-fPIC"]

    build_commands = []
    for item in modify_objs:
        src = item.get("src")
        obj = item.get("obj")
        obj_dir = os.path.dirname(obj)
        if obj_dir:
            os.makedirs(obj_dir, exist_ok=True)
        if src.endswith((".c", ".s", ".S")):
            build_commands.append(
                [
                    obj,
                    tool.get("cc"),
                    [src, *cflags, *includedirs, "-c", "-o", obj],
                ]
            )
        elif src.endswith((".cc", ".cpp", ".cxx")):
            build_commands.append(
                [
                    obj,
                    tool.get("cxx"),
                    [src, *cxxflags, *cxx_includedirs, "-c", "-o", obj],
                ]
            )
        elif src.endswith(".o"):
            continue
        else:
            raise Exception(f"{target.get('name')} not support build {src} {obj}")

    builder.call_hook_event(target, "on_build")
    progress_info = {
        "progress": 0,
        "total_nodes": len(build_commands) + 1,
        "opt": opt,
    }
    if build_commands:
        builder.process_build(build_commands, progress_info, jobnum)

    kind = target.get("kind")
    if kind == "static":
        if os.path.exists(build_target):
            os.remove(build_target)
        objs = [item.get("obj") for item in file_objs]
        args = ["rcs", build_target]
        ar_tool = tool.get("ar")
        if (
            sum(len(str(item)) + 1 for item in objs) > 24000
            and _ar_supports_response_file(ar_tool)
        ):
            rsp_path = build_target + ".rsp"
            os.makedirs(os.path.dirname(rsp_path) or ".", exist_ok=True)
            with open(rsp_path, "w", encoding="utf-8") as rsp:
                for item in objs:
                    rsp.write(str(item) + "\n")
            args.append("@" + os.path.abspath(rsp_path))
        else:
            args.extend(objs)
        builder.cmd(ar_tool, args)
    elif kind == "shared":
        ldflags = builder.get_target_ldflags(target)
        objs = [item.get("obj") for item in file_objs]
        if LLD:
            # Drive ld.lld directly: the bare-metal clang driver drops
            # -shared for aarch64-none-elf.
            builder.cmd(
                LLD,
                [
                    "-m",
                    "aarch64elf",
                    "-EL",
                    "-shared",
                    "-z",
                    "max-page-size=4096",
                    "-z",
                    "undefs",
                    *objs,
                    "-o",
                    build_target,
                    *ldflags,
                ],
            )
        else:
            builder.cmd(
                tool.get("ld"),
                [
                    "--target=aarch64-none-elf",
                    "-nostdlib",
                    "-fuse-ld=lld",
                    "-shared",
                    "-Wl,-z,max-page-size=4096",
                    "-Wl,-z,undefs",
                    *objs,
                    "-o",
                    build_target,
                    *ldflags,
                ],
            )
    elif kind == "binary":
        ldflags = builder.get_target_ldflags(target)
        builder.cmd(
            tool.get("ld"),
            [
                *[item.get("obj") for item in file_objs],
                "-o",
                build_target,
                *ldflags,
            ],
        )
    else:
        raise Exception(f"unsupported target kind: {kind}")

    builder.call_hook_event(target, "after_link")
    builder.call_hook_event(target, "after_build")


def init(
    name: str = DEFAULT_TOOLCHAIN,
    cc: str | None = None,
    cxx: str | None = None,
    ar: str | None = None,
    cxx_includedirs=(),
) -> None:
    """Register the third-party clang toolchain in ymake."""
    import builder
    import function

    cc = cc or CC
    cxx = cxx or CXX
    ar = ar or AR
    function.toolchain(
        name,
        cc=cc,
        cxx=cxx,
        ld=cc,
        ar=ar,
        objcopy="llvm-objcopy",
        sh=cc,
        ranlib=ar,
        **{
            "as": cc,
            "cxx-includedirs": [str(path) for path in cxx_includedirs],
        },
        is_modify=builder.is_file_modified,
        build=build,
        build_prepare=build_prepare,
        clean=builder.gcc_clean,
    )
    function.toolchain_end()
