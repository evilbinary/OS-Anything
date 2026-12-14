# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-14
#
# Generic B' binding generator (C first; Rust reserved).
#
# Supported bindings: direct, ipc, syscall.
# Reserved: rpc, wasm, message-passing, vm, wasm-import.
# Supported language/toolchain: c.  Rust is reserved.

from __future__ import annotations

import argparse
import sys
from pathlib import Path

from . import util

SUPPORTED_BINDINGS = ("direct", "ipc", "syscall")
RESERVED_BINDINGS = ("rpc", "wasm", "message-passing", "vm", "wasm-import")
SUPPORTED_LANGUAGES = ("c",)
SUPPORTED_TOOLCHAINS = ("c", "default")


class BindingError(ValueError):
    pass


def _scalar(expr: str, type_name: str) -> str:
    if type_name in ("i32", "i64", "long", "i"):
        return f"(long)({expr})"
    if type_name in ("u32", "u64", "unsigned", "u", "ulong"):
        return f"(unsigned long)({expr})"
    if type_name in ("string", "str", "ptr", "void *"):
        return f"(unsigned long)({expr})"
    raise BindingError(f"unsupported scalar type: {type_name}")


def load_binding(path: Path) -> dict:
    doc = util.load_yaml(path)
    if not isinstance(doc, dict):
        raise BindingError("binding must be a mapping")
    operations = doc.get("operations") or []
    if not operations:
        raise BindingError("binding has no operations")
    seen_ops: set[str] = set()
    seen_handlers: set[str] = set()
    for item in operations:
        if not isinstance(item, dict):
            raise BindingError("operation must be a mapping")
        if not item.get("name"):
            raise BindingError("operation missing name")
        if item.get("op") is None:
            raise BindingError("operation missing op")
        op = str(item["op"])
        if op in seen_ops:
            raise BindingError(f"duplicate op {op}")
        seen_ops.add(op)
        handler = item.get("handler")
        if handler:
            if handler in seen_handlers:
                raise BindingError(f"duplicate handler {handler}")
            seen_handlers.add(handler)

    binding = doc.get("binding")
    if binding is None:
        raise BindingError("binding missing")
    if binding in RESERVED_BINDINGS:
        raise BindingError(f"binding {binding} is reserved")
    if binding not in SUPPORTED_BINDINGS:
        raise BindingError(f"unsupported binding: {binding}")

    language = doc.get("language", "c")
    toolchain = doc.get("toolchain", "c")
    if language != "c":
        raise BindingError(f"language {language} is reserved (C only)")
    if toolchain not in SUPPORTED_TOOLCHAINS:
        raise BindingError(f"toolchain {toolchain} is reserved (C only)")
    return doc


def _preamble(doc: dict) -> list[str]:
    lines = [
        "/*",
        " * OS-Anything",
        " * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>",
        " * SPDX-License-Identifier: Apache-2.0",
        " * Date: 2026-12-14",
        " *",
        f" * Generated from {doc.get('id', 'binding')}; do not edit.",
        " */",
        "",
    ]
    for inc in doc.get("include") or []:
        name = str(inc)
        if not name.startswith(("<", '"')):
            name = f'"{name}"'
        lines.append(f"#include {name}")
    if doc.get("include"):
        lines.append("")
    return lines


def _operation_args(op: dict) -> list[dict]:
    args = op.get("args") or []
    for arg in args:
        if "name" not in arg or "type" not in arg or "word" not in arg:
            raise BindingError(f"operation {op.get('name')} has malformed arg")
    return args


def generate_client(doc: dict) -> str:
    binding = doc["binding"]
    lines = _preamble(doc)
    if binding == "direct":
        ops_type = doc.get("ops_type")
        if not ops_type:
            raise BindingError("direct binding requires ops_type")
        for op in doc["operations"]:
            args = _operation_args(op)
            params = ["void *ctx"]
            for arg in args:
                ctype = arg.get("c_type") or "long"
                params.append(f"{ctype} {arg['name']}")
            result = (op.get("result") or {}).get("type", "i32")
            ret = "void" if result == "void" else "long"
            lines.append(f"static inline {ret} {op['name']}({', '.join(params)}) {{")
            lines.append(f"    const {ops_type} *ops = (const {ops_type} *)ctx;")
            call = ", ".join(["ctx"] + [arg["name"] for arg in args])
            if ret == "void":
                lines.append(f"    ops->{op['name']}({call});")
            else:
                lines.append(f"    return ops->{op['name']}({call});")
            lines.append("}")
            lines.append("")
    elif binding == "ipc":
        endpoint = doc.get("endpoint")
        if not endpoint:
            raise BindingError("ipc binding requires endpoint")
        for op in doc["operations"]:
            args = _operation_args(op)
            params = []
            for arg in args:
                ctype = arg.get("c_type") or "long"
                params.append(f"{ctype} {arg['name']}")
            result = op.get("result") or {}
            ret = "void" if result.get("type") == "void" else "long"
            lines.append(f"{ret} {op['name']}({', '.join(params) if params else 'void'}) {{")
            lines.append("    mk_msg_t msg;")
            lines.append("    memset(&msg, 0, sizeof(msg));")
            lines.append(f"    msg.label = {op['op']};")
            for arg in args:
                lines.append(
                    f"    msg.words[{arg['word']}] = {_scalar(arg['name'], arg['type'])};"
                )
            lines.append(f"    long rc = mk_ipc_call({endpoint}, &msg);")
            lines.append("    if (rc < 0) {")
            lines.append("        return rc;")
            lines.append("    }")
            if ret == "void":
                lines.append("    (void)msg;")
            else:
                word = result.get("word", 0)
                lines.append(f"    return (long)msg.words[{word}];")
            lines.append("}")
            lines.append("")
    elif binding == "syscall":
        for op in doc["operations"]:
            args = _operation_args(op)
            params = []
            for arg in args:
                ctype = arg.get("c_type") or "long"
                params.append(f"{ctype} {arg['name']}")
            nr = op.get("syscall")
            if nr is None:
                raise BindingError(f"syscall operation {op['name']} missing syscall")
            result = op.get("result") or {}
            ret = "void" if result.get("type") == "void" else "long"
            lines.append(f"{ret} {op['name']}({', '.join(params) if params else 'void'}) {{")
            call_args = [arg["name"] for arg in args]
            while len(call_args) < 5:
                call_args.append("0")
            call = ", ".join([f"(long)({nr})"] + [f"(long)({a})" for a in call_args[:5]])
            lines.append(f"    return oa_syscall6({call});")
            lines.append("}")
            lines.append("")
    return "\n".join(lines)


def generate_dispatch(doc: dict, source: str = "") -> str:
    if doc.get("binding") != "ipc":
        raise BindingError("dispatch generation requires binding: ipc")
    binding_id = doc.get("id") or "binding"
    origin = source or binding_id
    lines = [
        "/*",
        " * OS-Anything",
        " * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>",
        " * SPDX-License-Identifier: Apache-2.0",
        " * Date: 2026-12-14",
        " *",
        f" * Generated from {origin}; do not edit.",
        " */",
        "",
        "#ifndef OA_FS_IPC_DISPATCH_GENERATED_H",
        "#define OA_FS_IPC_DISPATCH_GENERATED_H",
        "",
        "static const fs_ipc_op_t g_fs_ipc_dispatch[] = {",
    ]
    for item in doc["operations"]:
        if not item.get("handler"):
            raise BindingError(f"operation {item['name']} missing handler")
        lines.append(f"    {{{item['op']}, {item['handler']}}},")
    lines += [
        "};",
        "",
        "#define FS_IPC_DISPATCH_COUNT \\",
        "    (sizeof(g_fs_ipc_dispatch) / sizeof(g_fs_ipc_dispatch[0]))",
        "",
        "#endif",
        "",
    ]
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="generate a B' binding")
    parser.add_argument("binding", type=Path)
    parser.add_argument("--kind", choices=["client", "dispatch"], default="client")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--check", type=Path)
    args = parser.parse_args(argv)
    try:
        doc = load_binding(args.binding)
        if args.kind == "dispatch":
            text = generate_dispatch(doc)
        else:
            text = generate_client(doc)
    except BindingError as exc:
        print(f"binding error: {exc}", file=sys.stderr)
        return 2
    if args.check:
        current = args.check.read_text(encoding="utf-8") if args.check.is_file() else ""
        if current != text:
            print(f"out of date: {args.check}", file=sys.stderr)
            return 1
        print(f"ok: {args.check}")
        return 0
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(text, encoding="utf-8", newline="\n")
        print(args.output)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
