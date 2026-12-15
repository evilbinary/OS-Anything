# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-14
#
# Generic B' binding generator.
#
# Implemented bindings: direct, ipc, syscall.
# Reserved bindings: rpc, wasm, message-passing, vm, wasm-import.
# Implemented languages/toolchains: C.  Rust and other languages are reserved.
#
# Artifacts:
#   --kind client    full client functions for a binding
#   --kind dispatch  server opcode -> handler table (ipc)
#   --kind codec     wire helpers + request encoders/decoders (ipc)

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

from . import util

SUPPORTED_BINDINGS = ("direct", "ipc", "syscall")
RESERVED_BINDINGS = ("rpc", "wasm", "message-passing", "vm", "wasm-import")
SUPPORTED_LANGUAGES = ("c",)
RESERVED_LANGUAGES = ("rust", "c++", "cpp", "python", "zig")
SUPPORTED_TOOLCHAINS = ("c", "default")
RESERVED_TOOLCHAINS = ("rust", "cargo")

MSG_WORDS = 6
WORD_BYTES = 8

SCALAR_TYPES = (
    "i32",
    "i64",
    "long",
    "i",
    "u32",
    "u64",
    "unsigned",
    "u",
    "ulong",
    "ptr",
    "pointer",
    "void *",
)
STRING_TYPES = ("string", "str")
BUFFER_TYPES = ("bytes",)
CAP_TYPES = ("cap",)
ALL_TYPES = SCALAR_TYPES + STRING_TYPES + BUFFER_TYPES + CAP_TYPES

IDENTIFIER = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


class BindingError(ValueError):
    pass


def _identifier(value, what: str) -> str:
    name = str(value)
    if not IDENTIFIER.match(name):
        raise BindingError(f"{what} must be a C identifier: {name}")
    return name


def _word(value, what: str) -> int:
    try:
        word = int(value)
    except (TypeError, ValueError) as exc:
        raise BindingError(f"{what} word must be an integer") from exc
    if word < 0 or word >= MSG_WORDS:
        raise BindingError(f"{what} word {word} outside 0..{MSG_WORDS - 1}")
    return word


def _word_capacity(word: int) -> int:
    return (MSG_WORDS - word) * WORD_BYTES


def _prefix(doc: dict) -> str:
    if doc.get("prefix"):
        return _identifier(doc["prefix"], "prefix")
    return _identifier(
        re.sub(r"[^0-9A-Za-z_]", "_", str(doc.get("id") or "binding")), "id"
    )


def _scalar(expr: str, type_name: str) -> str:
    if type_name in ("i32", "i64", "long", "i"):
        return f"(unsigned long)(long)({expr})"
    if type_name in ("u32", "u64", "unsigned", "u", "ulong"):
        return f"(unsigned long)({expr})"
    if type_name in ("ptr", "pointer", "void *") or type_name in STRING_TYPES:
        return f"(unsigned long)({expr})"
    raise BindingError(f"unsupported scalar type: {type_name}")


def _c_type(arg: dict) -> str:
    if arg.get("c_type"):
        return str(arg["c_type"])
    kind = arg.get("type")
    if kind in STRING_TYPES:
        return "const char *"
    if kind in BUFFER_TYPES:
        return "const void *"
    if kind in ("ptr", "pointer", "void *"):
        return "void *"
    return "long"


def _decl(ctype: str, name: str) -> str:
    return f"{ctype}{'' if ctype.endswith('*') else ' '}{name}"


def _arg_params(op: dict) -> list[str]:
    params = []
    for arg in op.get("args") or []:
        kind = arg["type"]
        if kind in STRING_TYPES:
            params.append(f"const char *{arg['name']}")
        elif kind in BUFFER_TYPES:
            params.append(f"const void *{arg['name']}")
        else:
            params.append(_decl(_c_type(arg), arg["name"]))
    return params


def _result_out_params(result: dict) -> list[str]:
    kind = result.get("type")
    if kind in STRING_TYPES:
        return ["char *out", "unsigned long out_max"]
    if kind in BUFFER_TYPES:
        return ["void *out", "unsigned long out_max"]
    return []


def _validate_operation(doc: dict, op: dict) -> None:
    binding = doc["binding"]
    op_name = _identifier(op.get("name"), "operation name")
    if op.get("op") is None:
        raise BindingError(f"operation {op_name} missing op")
    handler = op.get("handler")
    if handler:
        _identifier(handler, f"operation {op_name} handler")

    args = op.get("args") or []
    if not isinstance(args, list):
        raise BindingError(f"operation {op_name} args must be a list")
    if binding == "syscall" and len(args) > 5:
        raise BindingError(f"syscall operation {op_name} has more than 5 args")

    seen_words: set[int] = set()
    arg_names: set[str] = set()
    arg_words: dict[str, int] = {}
    for arg in args:
        if not isinstance(arg, dict):
            raise BindingError(f"operation {op_name} has malformed arg")
        name = _identifier(arg.get("name"), f"operation {op_name} arg name")
        kind = arg.get("type")
        if kind not in ALL_TYPES:
            raise BindingError(f"operation {op_name} arg {name} has type {kind}")
        if name in arg_names:
            raise BindingError(f"operation {op_name} duplicate arg {name}")
        arg_names.add(name)
        if kind in CAP_TYPES:
            if binding != "ipc":
                raise BindingError(
                    f"{binding} operation {op_name} arg {name}: cap is reserved"
                )
            if "word" in arg:
                raise BindingError(
                    f"operation {op_name} arg {name}: cap does not use a word"
                )
            continue
        word = _word(arg.get("word"), f"operation {op_name} arg {name}")
        if word in seen_words:
            raise BindingError(
                f"operation {op_name} has two args in word {word}"
            )
        seen_words.add(word)
        arg_words[name] = word
        if kind in STRING_TYPES or kind in BUFFER_TYPES:
            if "max" not in arg:
                raise BindingError(
                    f"operation {op_name} arg {name} needs max"
                )
            maximum = int(arg["max"])
            if maximum <= 0 or maximum > _word_capacity(word):
                raise BindingError(
                    f"operation {op_name} arg {name} max {maximum} "
                    f"does not fit word {word}"
                )
        if binding == "syscall" and kind in BUFFER_TYPES:
            raise BindingError(
                f"syscall operation {op_name} arg {name}: bytes is reserved"
            )
        if kind in BUFFER_TYPES and not arg.get("len_arg"):
            raise BindingError(
                f"operation {op_name} arg {name}: bytes needs len_arg"
            )
    for arg in args:
        if arg["type"] in BUFFER_TYPES and arg.get("len_arg"):
            length_name = _identifier(
                arg["len_arg"], f"operation {op_name} arg {arg['name']} len_arg"
            )
            if length_name not in arg_names:
                raise BindingError(
                    f"operation {op_name} arg {arg['name']} len_arg "
                    f"{length_name} is not an argument"
                )

    result = op.get("result")
    if result is not None:
        if not isinstance(result, dict):
            raise BindingError(f"operation {op_name} result must be a mapping")
        kind = result.get("type", "i32")
        if kind in CAP_TYPES:
            raise BindingError(
                f"operation {op_name} result has type {kind}"
            )
        if kind != "void" and kind not in ALL_TYPES:
            raise BindingError(
                f"operation {op_name} result has type {kind}"
            )
        _word(result.get("word", 0), f"operation {op_name} result")
        if kind in STRING_TYPES or kind in BUFFER_TYPES:
            if "max" not in result:
                raise BindingError(
                    f"operation {op_name} result needs max"
                )
            maximum = int(result["max"])
            if maximum <= 0 or maximum > _word_capacity(
                _word(result.get("word", 0), f"operation {op_name} result")
            ):
                raise BindingError(
                    f"operation {op_name} result max {maximum} does not fit"
                )
        if kind in BUFFER_TYPES:
            if result.get("len_word") is None:
                raise BindingError(
                    f"operation {op_name} bytes result needs len_word"
                )
            _word(
                result["len_word"],
                f"operation {op_name} result len_word",
            )
        if binding in ("direct", "syscall") and kind in STRING_TYPES + BUFFER_TYPES:
            raise BindingError(
                f"{binding} operation {op_name}: non-scalar result is reserved"
            )
    if "client" in op:
        _validate_client(doc, op)


def load_binding(path: Path) -> dict:
    doc = util.load_yaml(path)
    if not isinstance(doc, dict):
        raise BindingError("binding must be a mapping")
    operations = doc.get("operations") or []
    if not operations:
        raise BindingError("binding has no operations")

    binding = doc.get("binding")
    if binding is None:
        raise BindingError("binding missing")
    if binding in RESERVED_BINDINGS:
        raise BindingError(f"binding {binding} is reserved")
    if binding not in SUPPORTED_BINDINGS:
        raise BindingError(f"unsupported binding: {binding}")

    language = doc.get("language", "c")
    if language in RESERVED_LANGUAGES:
        raise BindingError(f"language {language} is reserved (C only)")
    if language not in SUPPORTED_LANGUAGES:
        raise BindingError(f"unsupported language: {language}")

    toolchain = doc.get("toolchain", "c")
    if toolchain in RESERVED_TOOLCHAINS:
        raise BindingError(f"toolchain {toolchain} is reserved (C only)")
    if toolchain not in SUPPORTED_TOOLCHAINS:
        raise BindingError(f"unsupported toolchain: {toolchain}")

    seen_ops: set[str] = set()
    seen_handlers: set[str] = set()
    for item in operations:
        if not isinstance(item, dict):
            raise BindingError("operation must be a mapping")
        _validate_operation(doc, item)
        op = str(item["op"])
        if op in seen_ops:
            raise BindingError(f"duplicate op {op}")
        seen_ops.add(op)
        handler = item.get("handler")
        if handler:
            if handler in seen_handlers:
                raise BindingError(f"duplicate handler {handler}")
            seen_handlers.add(handler)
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


def _wire_helpers(doc: dict) -> list[str]:
    prefix = _prefix(doc)
    put_string_pad = " " * len(f"static inline void {prefix}_put_string(")
    get_string_pad = " " * len(f"static inline int {prefix}_get_string(")
    put_bytes_pad = " " * len(f"static inline void {prefix}_put_bytes(")
    get_bytes_pad = " " * len(f"static inline unsigned long {prefix}_get_bytes(")
    return [
        f"static inline void {prefix}_put_string(mk_msg_t *msg, unsigned int word,",
        f"{put_string_pad}const char *text, unsigned long max) {{",
        "    unsigned char *dst = (unsigned char *)&msg->words[word];",
        "    unsigned long cap =",
        "        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);",
        "    if (max < cap) {",
        "        cap = max;",
        "    }",
        "    unsigned long i = 0;",
        "    if (text) {",
        "        while (text[i] && i + 1 < cap) {",
        "            dst[i] = (unsigned char)text[i];",
        "            i++;",
        "        }",
        "    }",
        "    dst[i] = 0;",
        "}",
        "",
        f"static inline int {prefix}_get_string(const mk_msg_t *msg,",
        f"{get_string_pad}unsigned int word, char *out,",
        f"{get_string_pad}unsigned long max) {{",
        "    const unsigned char *src =",
        "        (const unsigned char *)&msg->words[word];",
        "    unsigned long cap =",
        "        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);",
        "    unsigned long i = 0;",
        "    if (!out || max == 0) {",
        "        return -1;",
        "    }",
        "    while (i + 1 < cap && i + 1 < max && src[i]) {",
        "        out[i] = (char)src[i];",
        "        i++;",
        "    }",
        "    out[i] = 0;",
        "    return (int)i;",
        "}",
        "",
        f"static inline void {prefix}_put_bytes(mk_msg_t *msg, unsigned int word,",
        f"{put_bytes_pad}const void *data, unsigned long len,",
        f"{put_bytes_pad}unsigned long max) {{",
        "    unsigned char *dst = (unsigned char *)&msg->words[word];",
        "    unsigned long cap =",
        "        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);",
        "    const unsigned char *src = (const unsigned char *)data;",
        "    if (!src) {",
        "        return;",
        "    }",
        "    if (max < cap) {",
        "        cap = max;",
        "    }",
        "    if (len > cap) {",
        "        len = cap;",
        "    }",
        "    for (unsigned long i = 0; i < len; i++) {",
        "        dst[i] = src[i];",
        "    }",
        "}",
        "",
        f"static inline unsigned long {prefix}_get_bytes(const mk_msg_t *msg,",
        f"{get_bytes_pad}unsigned int word, void *out,",
        f"{get_bytes_pad}unsigned long len, unsigned long max) {{",
        "    const unsigned char *src =",
        "        (const unsigned char *)&msg->words[word];",
        "    unsigned long cap =",
        "        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);",
        "    unsigned char *dst = (unsigned char *)out;",
        "    if (!dst) {",
        "        return 0;",
        "    }",
        "    if (max < cap) {",
        "        cap = max;",
        "    }",
        "    if (len > cap) {",
        "        len = cap;",
        "    }",
        "    for (unsigned long i = 0; i < len; i++) {",
        "        dst[i] = src[i];",
        "    }",
        "    return len;",
        "}",
        "",
    ]


def _encode_args(doc: dict, op: dict, indent: str = "    ") -> list[str]:
    prefix = _prefix(doc)
    lines = []
    for arg in op.get("args") or []:
        kind = arg["type"]
        name = arg["name"]
        if kind in CAP_TYPES:
            lines.append(f"{indent}msg->cap = (unsigned int)({name});")
            continue
        word = int(arg["word"])
        if kind in STRING_TYPES:
            lines.append(
                f"{indent}{prefix}_put_string(msg, {word}, {name}, "
                f"{int(arg['max'])}UL);"
            )
        elif kind in BUFFER_TYPES:
            length_name = arg.get("len_arg") or f"{name}_len"
            lines.append(
                f"{indent}{prefix}_put_bytes(msg, {word}, {name}, "
                f"(unsigned long)({length_name}), {int(arg['max'])}UL);"
            )
        else:
            lines.append(
                f"{indent}msg->words[{word}] = {_scalar(name, kind)};"
            )
    return lines


CLIENT_RESULT_KINDS = ("word", "status", "fields", "read", "write", "dirent")


def _extra_params(cfg: dict) -> dict:
    extras: dict[str, dict] = {}
    for item in cfg.get("extra_params") or []:
        if not isinstance(item, dict):
            raise BindingError("client extra_params must be mappings")
        name = _identifier(item.get("name"), "client extra param")
        if not item.get("c_type"):
            raise BindingError(f"client extra param {name} needs c_type")
        if name in extras:
            raise BindingError(f"duplicate client extra param {name}")
        extras[name] = item
    return extras


def _validate_client(doc: dict, op: dict) -> None:
    cfg = op.get("client")
    if not isinstance(cfg, dict):
        raise BindingError(f"operation {op['name']} client must be a mapping")
    _identifier(cfg.get("name"), f"operation {op['name']} client name")
    policy = doc.get("policy")
    if not isinstance(policy, dict):
        raise BindingError(f"operation {op['name']} client needs policy")
    for key in ("transport", "invalid"):
        if not policy.get(key):
            raise BindingError(f"policy missing {key}")
    wire = {arg["name"]: arg for arg in op.get("args") or []}
    extras = _extra_params(cfg)
    params = cfg.get("params")
    if params:
        names = [_identifier(name, "client param") for name in params]
        for name in wire:
            if name not in names:
                raise BindingError(
                    f"operation {op['name']} client params missing {name}"
                )
        for name in names:
            if name not in wire and name not in extras:
                raise BindingError(
                    f"operation {op['name']} client param {name} unknown"
                )
    path = cfg.get("path")
    if path:
        if path.get("arg") not in wire:
            raise BindingError(
                f"operation {op['name']} client path arg unknown"
            )
        if not policy.get("normalize"):
            raise BindingError(
                f"operation {op['name']} client path needs policy normalize"
            )
        if path.get("fits", True) and not policy.get("fits"):
            raise BindingError(
                f"operation {op['name']} client path needs policy fits"
            )
    result = cfg.get("result") or {}
    kind = result.get("kind")
    if kind not in CLIENT_RESULT_KINDS:
        raise BindingError(
            f"operation {op['name']} client result kind {kind}"
        )
    if kind == "word":
        _word(result.get("word", 0), f"operation {op['name']} client result")
    elif kind == "fields":
        out = result.get("out")
        if out not in extras:
            raise BindingError(
                f"operation {op['name']} client fields out unknown"
            )
        fields = result.get("fields") or []
        if not fields:
            raise BindingError(
                f"operation {op['name']} client fields empty"
            )
        for field in fields:
            _identifier(field.get("name"), "client field")
            _word(field.get("word"), "client field")
            if not field.get("c_type"):
                raise BindingError("client field needs c_type")
    elif kind == "dirent":
        if result.get("out") not in extras:
            raise BindingError(
                f"operation {op['name']} client dirent out unknown"
            )
        for key in ("type_word", "len_word", "name_word"):
            _word(result.get(key), f"operation {op['name']} client {key}")
        if not result.get("name_max"):
            raise BindingError("client dirent needs name_max")
    elif kind == "read":
        if result.get("buffer") not in extras:
            raise BindingError("client read buffer unknown")
        if result.get("length") not in wire:
            raise BindingError("client read length unknown")
        if int(result.get("chunk", 0)) <= 0:
            raise BindingError("client read chunk must be positive")
        _word(result.get("reply_len_word"), "client read reply_len_word")
        _word(result.get("reply_data_word"), "client read reply_data_word")
    elif kind == "write":
        data = wire.get(result.get("data"))
        if not data or data["type"] not in BUFFER_TYPES:
            raise BindingError("client write data must be a bytes arg")
        if result.get("length") not in wire:
            raise BindingError("client write length unknown")
        if int(result.get("chunk", 0)) <= 0:
            raise BindingError("client write chunk must be positive")
        _word(result.get("reply_len_word"), "client write reply_len_word")


def _client_params(doc: dict, op: dict) -> tuple[list[str], dict]:
    cfg = op["client"]
    wire = {arg["name"]: arg for arg in op.get("args") or []}
    extras = _extra_params(cfg)
    names = list(cfg.get("params") or [])
    if not names:
        for arg in op.get("args") or []:
            names.append(arg["name"])
            for extra in extras.values():
                if extra.get("after") == arg["name"]:
                    names.append(extra["name"])
        names += [name for name in extras if name not in names]
    parts = []
    for name in names:
        if name in wire:
            parts.append(_decl(_c_type(wire[name]), name))
        else:
            parts.append(_decl(extras[name]["c_type"], name))
    return parts, extras


def _encode_call(doc: dict, op: dict, overrides: dict[str, str]) -> str:
    prefix = _prefix(doc)
    args = [
        overrides.get(arg["name"], arg["name"])
        for arg in op.get("args") or []
    ]
    extra = "".join(f", {arg}" for arg in args)
    return f"{prefix}_encode_{op['name']}(&msg{extra})"


def _emit_result(doc: dict, op: dict, result: dict) -> list[str]:
    kind = result.get("kind")
    lines: list[str] = []
    if kind == "status":
        lines.append("    return (long)msg.code;")
        return lines
    lines.append("    if (msg.code < 0) {")
    lines.append("        return (long)msg.code;")
    lines.append("    }")
    if kind == "word":
        lines.append(f"    return (long)msg.words[{int(result.get('word', 0))}];")
    elif kind == "fields":
        out = result["out"]
        for field in result["fields"]:
            lines.append(
                f"    {out}->{field['name']} = "
                f"({field['c_type']})msg.words[{int(field['word'])}];"
            )
        lines.append("    return 0;")
    elif kind == "dirent":
        out = result["out"]
        lines.append(
            f"    {out}->type = (int)msg.words[{int(result['type_word'])}];"
        )
        lines.append(f"    if ({out}->type == 0) {{")
        lines.append("        return 0;")
        lines.append("    }")
        lines.append(
            f"    unsigned long n = msg.words[{int(result['len_word'])}];"
        )
        lines.append(f"    if (n > {result['name_max']}) {{")
        lines.append(f"        n = {result['name_max']};")
        lines.append("    }")
        lines.append(
            f"    memcpy({out}->name, &msg.words[{int(result['name_word'])}], n);"
        )
        lines.append(f"    {out}->name[n] = 0;")
        lines.append("    return 1;")
    return lines


def _emit_transfer(doc: dict, op: dict, result: dict,
                   overrides: dict[str, str]) -> list[str]:
    policy = doc["policy"]
    transport = policy["transport"]
    kind = result["kind"]
    length = result["length"]
    chunk = int(result["chunk"])
    len_word = int(result["reply_len_word"])
    lines = [
        "    unsigned long total = 0;",
        f"    while (total < {length}) {{",
        f"        unsigned long want = {length} - total;",
        f"        if (want > {chunk}) {{",
        f"            want = {chunk};",
        "        }",
        "        mk_msg_t msg;",
    ]
    call_overrides = dict(overrides)
    call_overrides[length] = "want"
    if kind == "write":
        call_overrides[result["data"]] = (
            f"(const unsigned char *){result['data']} + total"
        )
    lines.append(f"        {_encode_call(doc, op, call_overrides)};")
    lines.append(f"        long rc = {transport}(&msg);")
    lines.append("        if (rc < 0) {")
    lines.append("            return total ? (long)total : rc;")
    lines.append("        }")
    lines.append("        if (msg.code < 0) {")
    lines.append("            return total ? (long)total : (long)msg.code;")
    lines.append("        }")
    lines.append(f"        unsigned long n = msg.words[{len_word}];")
    lines.append("        if (n == 0) {")
    lines.append("            break;")
    lines.append("        }")
    lines.append("        if (n > want) {")
    lines.append("            n = want;")
    lines.append("        }")
    if kind == "read":
        lines.append(
            f"        memcpy((unsigned char *){result['buffer']} + total,"
        )
        lines.append(
            f"               &msg.words[{int(result['reply_data_word'])}], n);"
        )
    lines.append("        total += n;")
    lines.append("        if (n < want) {")
    lines.append("            break;")
    lines.append("        }")
    lines.append("    }")
    lines.append("    return (long)total;")
    return lines


def _emit_client_function(doc: dict, op: dict) -> list[str]:
    cfg = op["client"]
    policy = doc["policy"]
    params, extras = _client_params(doc, op)
    lines = [
        f"long {cfg['name']}({', '.join(params) if params else 'void'}) {{"
    ]
    for extra in extras.values():
        if extra.get("check"):
            lines.append(f"    if (!{extra['name']}) {{")
            lines.append(f"        return {policy['invalid']};")
            lines.append("    }")
    overrides: dict[str, str] = {}
    path = cfg.get("path")
    if path:
        wire = {arg["name"]: arg for arg in op.get("args") or []}
        word = int(wire[path["arg"]]["word"])
        fits = ""
        if path.get("fits", True):
            fits = f" || !{policy['fits']}(abs, {word})"
        lines.append(f"    char abs[{policy.get('path_size', 'FS_PATH_MAX')}];")
        lines.append(
            f"    if ({policy['normalize']}({path['arg']}, abs, sizeof(abs))"
            f" != 0{fits}) {{"
        )
        lines.append(f"        return {policy['invalid']};")
        lines.append("    }")
        overrides[path["arg"]] = "abs"
    result = cfg.get("result") or {}
    if result.get("kind") in ("read", "write"):
        lines += _emit_transfer(doc, op, result, overrides)
        lines.append("}")
        lines.append("")
        return lines
    lines.append("    mk_msg_t msg;")
    lines.append(f"    {_encode_call(doc, op, overrides)};")
    lines.append(f"    long rc = {policy['transport']}(&msg);")
    lines.append("    if (rc < 0) {")
    lines.append("        return rc;")
    lines.append("    }")
    lines += _emit_result(doc, op, result)
    lines.append("}")
    lines.append("")
    return lines


def generate_policy_client(doc: dict) -> str:
    if doc.get("binding") != "ipc":
        raise BindingError("policy client generation requires binding: ipc")
    if not isinstance(doc.get("policy"), dict):
        raise BindingError("policy client generation requires policy")
    lines = _preamble(doc)
    wire_header = doc["policy"].get("wire_header")
    if wire_header:
        lines.append(f'#include "{wire_header}"')
        lines.append("")
    for op in doc["operations"]:
        if "client" not in op:
            raise BindingError(
                f"operation {op['name']} missing client block"
            )
        lines += _emit_client_function(doc, op)
    return "\n".join(lines)


def _decode_arg_name(doc: dict, op: dict, arg: dict) -> str:
    return f"{_prefix(doc)}_decode_{op['name']}_{arg['name']}"


def generate_codec(doc: dict) -> str:
    if doc.get("binding") != "ipc":
        raise BindingError("codec generation requires binding: ipc")
    prefix = _prefix(doc)
    guard = f"OA_{prefix.upper()}_WIRE_GENERATED_H"
    lines = _preamble(doc)
    lines += [
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
    ]
    lines += _wire_helpers(doc)
    for op in doc["operations"]:
        params = _arg_params(op)
        signature = ", ".join(["mk_msg_t *msg"] + params)
        lines.append(
            f"static inline void {prefix}_encode_{op['name']}({signature}) {{"
        )
        lines.append("    memset(msg, 0, sizeof(*msg));")
        lines.append(f"    msg->label = {op['op']};")
        lines += _encode_args(doc, op)
        lines.append("}")
        lines.append("")
        for arg in op.get("args") or []:
            if arg["type"] not in STRING_TYPES + BUFFER_TYPES:
                continue
            name = _decode_arg_name(doc, op, arg)
            if arg["type"] in STRING_TYPES:
                lines.append(
                    f"static inline int {name}(const mk_msg_t *msg, "
                    f"char *out, unsigned long max) {{"
                )
                lines.append(
                    f"    return {prefix}_get_string(msg, "
                    f"{int(arg['word'])}, out, max);"
                )
            else:
                length_name = arg.get("len_arg") or f"{arg['name']}_len"
                length_word = None
                for other in op.get("args") or []:
                    if other["name"] == length_name:
                        length_word = int(other["word"])
                        break
                if length_word is None:
                    raise BindingError(
                        f"operation {op['name']} bytes arg {arg['name']} "
                        f"needs len_arg"
                    )
                lines.append(
                    f"static inline unsigned long {name}(const mk_msg_t *msg, "
                    f"void *out, unsigned long max) {{"
                )
                lines.append(
                    f"    return {prefix}_get_bytes(msg, "
                    f"{int(arg['word'])}, out, "
                    f"(unsigned long)msg->words[{length_word}], max);"
                )
            lines.append("}")
            lines.append("")
    lines += [f"#endif /* {guard} */", ""]
    return "\n".join(lines)


def generate_client(doc: dict) -> str:
    binding = doc["binding"]
    if any("client" in op for op in doc["operations"]):
        return generate_policy_client(doc)
    prefix = _prefix(doc)
    lines = _preamble(doc)
    if binding == "ipc":
        lines += _wire_helpers(doc)
    if binding == "direct":
        ops_type = doc.get("ops_type")
        if not ops_type:
            raise BindingError("direct binding requires ops_type")
        for op in doc["operations"]:
            params = ["void *ctx"] + _arg_params(op)
            result = op.get("result") or {}
            ret = "void" if result.get("type") == "void" else "long"
            lines.append(
                f"static inline {ret} {op['name']}({', '.join(params)}) {{"
            )
            lines.append(
                f"    const {ops_type} *ops = (const {ops_type} *)ctx;"
            )
            call = ", ".join(["ctx"] + [arg["name"] for arg in op.get("args") or []])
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
            params = _arg_params(op)
            result = op.get("result") or {}
            params += _result_out_params(result)
            kind = result.get("type")
            ret = "void" if kind == "void" else "long"
            lines.append(
                f"{ret} {op['name']}({', '.join(params) if params else 'void'}) {{"
            )
            lines.append("    mk_msg_t msg;")
            lines.append("    memset(&msg, 0, sizeof(msg));")
            lines.append(f"    msg.label = {op['op']};")
            lines += _encode_args(doc, op)
            if kind == "void":
                lines.append(f"    (void)mk_ipc_call({endpoint}, &msg);")
                lines.append("}")
                lines.append("")
                continue
            lines.append(f"    long rc = mk_ipc_call({endpoint}, &msg);")
            lines.append("    if (rc < 0) {")
            lines.append("        return rc;")
            lines.append("    }")
            if kind in STRING_TYPES:
                lines.append(
                    f"    return {prefix}_get_string(&msg, "
                    f"{int(result.get('word', 0))}, out, out_max);"
                )
            elif kind in BUFFER_TYPES:
                lines.append(
                    f"    return (long){prefix}_get_bytes(&msg, "
                    f"{int(result.get('word', 0))}, out, "
                    f"(unsigned long)msg.words[{int(result['len_word'])}], "
                    f"out_max);"
                )
            elif kind == "void":
                lines.append("    (void)msg;")
            else:
                lines.append(
                    f"    return (long)msg.words[{int(result.get('word', 0))}];"
                )
            lines.append("}")
            lines.append("")
    elif binding == "syscall":
        for op in doc["operations"]:
            params = _arg_params(op)
            nr = op.get("syscall")
            if nr is None:
                raise BindingError(f"syscall operation {op['name']} missing syscall")
            result = op.get("result") or {}
            ret = "void" if result.get("type") == "void" else "long"
            lines.append(
                f"{ret} {op['name']}({', '.join(params) if params else 'void'}) {{"
            )
            call_args = [
                _scalar(arg["name"], arg["type"]) for arg in op.get("args") or []
            ]
            while len(call_args) < 5:
                call_args.append("0")
            call = ", ".join([f"(long)({nr})"] + call_args[:5])
            lines.append(f"    return oa_syscall6({call});")
            lines.append("}")
            lines.append("")
    return "\n".join(lines)


def generate_dispatch(doc: dict, source: str = "") -> str:
    if doc.get("binding") != "ipc":
        raise BindingError("dispatch generation requires binding: ipc")
    prefix = _prefix(doc)
    binding_id = doc.get("id") or "binding"
    origin = source or binding_id
    dispatch_type = doc.get("dispatch_type") or f"{prefix}_op_t"
    dispatch_symbol = doc.get("dispatch_symbol") or f"g_{prefix}_dispatch"
    count_macro = doc.get("dispatch_count") or f"{prefix.upper()}_DISPATCH_COUNT"
    guard = f"OA_{prefix.upper()}_DISPATCH_GENERATED_H"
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
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        f"static const {dispatch_type} {dispatch_symbol}[] = {{",
    ]
    for item in doc["operations"]:
        if not item.get("handler"):
            raise BindingError(f"operation {item['name']} missing handler")
        lines.append(f"    {{{item['op']}, {item['handler']}}},")
    lines += [
        "};",
        "",
        f"#define {count_macro} \\",
        f"    (sizeof({dispatch_symbol}) / sizeof({dispatch_symbol}[0]))",
        "",
        f"#endif /* {guard} */",
        "",
    ]
    return "\n".join(lines)


def _list_modes() -> str:
    return "\n".join(
        [
            "bindings: " + ", ".join(SUPPORTED_BINDINGS),
            "reserved bindings: " + ", ".join(RESERVED_BINDINGS),
            "languages: " + ", ".join(SUPPORTED_LANGUAGES),
            "reserved languages: " + ", ".join(RESERVED_LANGUAGES),
            "toolchains: " + ", ".join(SUPPORTED_TOOLCHAINS),
            "reserved toolchains: " + ", ".join(RESERVED_TOOLCHAINS),
        ]
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="generate a B' binding")
    parser.add_argument("binding", nargs="?", type=Path)
    parser.add_argument("--kind", choices=["client", "dispatch", "codec"], default="client")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--check", type=Path)
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args(argv)
    if args.list:
        print(_list_modes())
        return 0
    if args.binding is None:
        parser.error("binding is required unless --list is used")
    try:
        doc = load_binding(args.binding)
        if args.kind == "dispatch":
            text = generate_dispatch(doc)
        elif args.kind == "codec":
            text = generate_codec(doc)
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
