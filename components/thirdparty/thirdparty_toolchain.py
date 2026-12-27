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

CC = shutil.which("clang") or "/usr/bin/clang"
CXX = CC
AR = shutil.which("llvm-ar") or shutil.which("ar") or "ar"
DEFAULT_TOOLCHAIN = "osa-clang"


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

    # Keep include order stable (get_target_include() deduplicates via set()).
    includedirs = function.get_include(target)
    cxx_includedirs = [
        f"-I{path}" for path in (tool.get("cxx-includedirs") or [])
    ] + includedirs
    cflags = builder.get_target_cflags(target)
    cxxflags = builder.get_target_cxxflags(target)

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
        builder.cmd(
            tool.get("ar"),
            ["rcs", build_target, *[item.get("obj") for item in file_objs]],
        )
    elif kind == "shared":
        ldflags = builder.get_target_ldflags(target)
        builder.cmd(
            tool.get("ld"),
            [
                *[item.get("obj") for item in file_objs],
                "-o",
                build_target,
                "-shared",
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
