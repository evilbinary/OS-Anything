# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16
#
# Static interface conformance checker.
#
# Reads an Interface YAML and checks every active component that declares
# `provides: [<interface-id>]`: implementation source files must define each
# interface method with a matching function-call signature in the component's
# implementation language.  The checker is language-aware (C/C++ and Rust now)
# and follows interface.compatibility.languages.

from __future__ import annotations

import re
from pathlib import Path

from . import spec, util

_CONTROL_KEYWORDS = {
    "if",
    "else",
    "for",
    "while",
    "switch",
    "return",
    "sizeof",
    "case",
    "default",
    "do",
    "goto",
    "typeof",
    "inline",
    "extern",
}

_C_TYPE_WORDS = {
    "const",
    "volatile",
    "restrict",
    "register",
    "auto",
    "static",
    "extern",
    "inline",
    "unsigned",
    "signed",
    "char",
    "short",
    "int",
    "long",
    "void",
    "float",
    "double",
    "struct",
    "union",
    "enum",
    "_Bool",
}

_C_BASE_MAP = {
    "unsigned char": "u8",
    "signed char": "i8",
    "char": "char",
    "short": "i16",
    "short int": "i16",
    "signed short": "i16",
    "unsigned short": "u16",
    "unsigned short int": "u16",
    "int": "i32",
    "signed": "i32",
    "signed int": "i32",
    "unsigned": "u32",
    "unsigned int": "u32",
    "long": "i64",
    "long int": "i64",
    "signed long": "i64",
    "long long": "i64",
    "long long int": "i64",
    "signed long long": "i64",
    "unsigned long": "u64",
    "unsigned long int": "u64",
    "unsigned long long": "u64",
    "unsigned long long int": "u64",
    "void": "void",
    "bool": "bool",
    "_Bool": "bool",
}


def _strip_comments(text: str) -> str:
    # Preserve newlines so reported line numbers stay meaningful.
    def block_repl(match: re.Match[str]) -> str:
        return "\n" * match.group(0).count("\n")

    text = re.sub(r"/\*.*?\*/", block_repl, text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def _split_top_level(text: str) -> list[str]:
    parts: list[str] = []
    current: list[str] = []
    depth = 0
    for ch in text:
        if ch in "([":
            depth += 1
        elif ch in ")]":
            depth = max(0, depth - 1)
        if ch == "," and depth == 0:
            parts.append("".join(current))
            current = []
        else:
            current.append(ch)
    if "".join(current).strip():
        parts.append("".join(current))
    return parts


def _canonical_type(raw: str, aliases: dict[str, str], seen: set[str] | None = None) -> str:
    text = re.sub(r"\s+", " ", str(raw).strip())
    text = re.sub(r"\b(?:register|auto|static|extern|inline)\b", " ", text)
    text = text.replace("*", " * ")
    tokens = [tok for tok in text.split() if tok]
    const = False
    words: list[str] = []
    pointers = 0
    for tok in tokens:
        if tok == "const":
            const = True
        elif tok == "volatile":
            continue
        elif tok == "*":
            pointers += 1
        else:
            words.append(tok)
    base = " ".join(words)
    seen = seen or set()
    if base in aliases and base not in seen:
        return _canonical_type(aliases[base], aliases, seen | {base})
    base = _C_BASE_MAP.get(base, base)
    prefix = "const " if const else ""
    return f"{prefix}{base}{'*' * pointers}"


def _c_param_type(param: str, aliases: dict[str, str]) -> str:
    text = param.strip()
    text = re.sub(r"\[[^\]]*\]\s*$", "", text).strip()
    if not text or text == "void":
        return "void"
    tokens = text.replace("*", " * ").split()
    if len(tokens) >= 2:
        last = tokens[-1]
        if re.match(r"^[A-Za-z_]\w*$", last) and last not in _C_TYPE_WORDS:
            tokens = tokens[:-1]
    return _canonical_type(" ".join(tokens), aliases)


def _c_param_list(params: str, aliases: dict[str, str]) -> list[str]:
    raw = params.strip()
    if not raw or raw == "void":
        return []
    out: list[str] = []
    for item in _split_top_level(raw):
        item = item.strip()
        if not item:
            continue
        out.append(_c_param_type(item, aliases))
    return out


def _c_parse_definitions(
    text: str, method_names: set[str], aliases: dict[str, str]
) -> list[dict]:
    code = _strip_comments(text)
    found: list[dict] = []
    for name in sorted(method_names):
        pattern = re.compile(
            r"(?m)^[ \t]*(?P<prefix>[^\n;{}()=]+?)\b"
            + re.escape(name)
            + r"\s*\((?P<params>[^;{}()]*)\)\s*(?P<term>[{;])"
        )
        for match in pattern.finditer(code):
            if match.group("term") != "{":
                continue
            prefix = match.group("prefix").strip()
            if not prefix:
                continue
            first_word = prefix.split()[0]
            if first_word in _CONTROL_KEYWORDS:
                continue
            # Ignore leading uppercase macros/attributes such as OA_BLOCK_WEAK.
            prefix = re.sub(
                r"^(?:[A-Z][A-Z0-9_]*[ \t]+)+", "", prefix
            ).strip()
            is_static = bool(re.search(r"\bstatic\b", prefix))
            line = code[: match.start()].count("\n") + 1
            found.append(
                {
                    "name": name,
                    "line": line,
                    "return": _canonical_type(prefix, aliases),
                    "params": _c_param_list(match.group("params"), aliases),
                    "static": is_static,
                }
            )
    return found


def _rust_parse_definitions(
    text: str, method_names: set[str], aliases: dict[str, str]
) -> list[dict]:
    code = _strip_comments(text)
    found: list[dict] = []
    for name in sorted(method_names):
        pattern = re.compile(
            r"(?m)^[ \t]*(?:pub(?:\s*\([^)]*\))?\s+)?"
            r"(?P<kind>(?:unsafe\s+)?(?:extern\s+\"C\"\s+)?)fn\s+"
            + re.escape(name)
            + r"\s*\((?P<params>[^;{}()]*)\)\s*"
            r"(?:->\s*(?P<ret>[^{};]+?))?\s*\{"
        )
        for match in pattern.finditer(code):
            params: list[str] = []
            for item in _split_top_level(match.group("params")):
                part = item.strip()
                if not part or part in ("self", "&self", "&mut self"):
                    continue
                if ":" not in part:
                    params.append(_canonical_type(part, aliases))
                    continue
                _arg, type_text = part.split(":", 1)
                type_text = type_text.strip()
                # Strip Rust references/mut markers for simple scalar ABI types.
                type_text = re.sub(r"\*mut\s+", "const ", type_text)
                type_text = re.sub(r"\*const\s+", "const ", type_text)
                type_text = type_text.replace("&mut ", "").replace("&", "")
                params.append(_canonical_type(type_text, aliases))
            ret = _canonical_type(match.group("ret") or "void", aliases)
            line = code[: match.start()].count("\n") + 1
            found.append(
                {
                    "name": name,
                    "line": line,
                    "return": ret,
                    "params": params,
                    "static": False,
                }
            )
    return found


def _sources_for_component(component_dir: Path, doc: dict) -> list[Path]:
    found: list[Path] = []

    def add(value) -> None:
        if not isinstance(value, str):
            return
        path = (component_dir / value).resolve()
        if path.is_file() and path.suffix.lower() not in (".h", ".hpp", ".hh", ".inc"):
            if path not in found:
                found.append(path)

    def walk(node) -> None:
        if isinstance(node, dict):
            for key, value in node.items():
                if key == "source":
                    add(value)
                elif key == "sources" and isinstance(value, list):
                    for item in value:
                        add(item)
                elif isinstance(value, (dict, list)):
                    walk(value)
        elif isinstance(node, list):
            for item in node:
                walk(item)

    for impl in (doc.get("implementations") or {}).values():
        if isinstance(impl, dict):
            walk(
                {
                    key: value
                    for key, value in impl.items()
                    if key
                    in (
                        "source",
                        "sources",
                        "arm64",
                        "riscv64",
                        "x86_64",
                        "x86",
                        "arm",
                        "user",
                        "runtime",
                        "unikernel",
                    )
                }
            )
    return sorted(found)


def _language_of_source(path: Path) -> str | None:
    suffix = path.suffix.lower()
    if suffix == ".c":
        return "c"
    if suffix == ".rs":
        return "rust"
    if suffix in (".cpp", ".cc", ".cxx", ".c++"):
        return "cpp"
    if suffix == ".zig":
        return "zig"
    return None


def _parse_source(
    path: Path, language: str, method_names: set[str], aliases: dict[str, str]
) -> list[dict]:
    text = path.read_text(encoding="utf-8")
    if language in ("c", "cpp"):
        return _c_parse_definitions(text, method_names, aliases)
    if language == "rust":
        return _rust_parse_definitions(text, method_names, aliases)
    raise RuntimeError(f"interface verifier does not support language: {language}")


def _expected_signature(iface: dict) -> dict[str, dict]:
    aliases = {
        name: str(info.get("of") or "")
        for name, info in (iface.get("types") or {}).items()
        if isinstance(info, dict) and info.get("kind") == "alias"
    }
    expected: dict[str, dict] = {}
    for method in iface.get("methods") or []:
        name = str(method.get("name") or "")
        params = [
            _canonical_type(str(arg.get("type") or ""), aliases)
            for arg in method.get("inputs") or []
        ]
        expected[name] = {
            "return": _canonical_type(str(method.get("output") or ""), aliases),
            "params": params,
        }
    return expected


def verify_interface(
    root: Path,
    interface_id: str,
    component_id: str | None = None,
) -> dict:
    root = Path(root).resolve()
    try:
        iface = spec.load_interface(root, interface_id)
    except Exception as exc:
        return util.fail(
            "verify-interface",
            "OA_NOT_FOUND",
            f"interface {interface_id}: {exc}",
            "check system/shared/abi or system/shared/drivers",
        )

    aliases = {
        name: str(info.get("of") or "")
        for name, info in (iface.get("types") or {}).items()
        if isinstance(info, dict) and info.get("kind") == "alias"
    }
    expected = _expected_signature(iface)
    languages = [
        str(item)
        for item in ((iface.get("compatibility") or {}).get("languages") or [])
    ]
    method_names = set(expected)
    planned: list[str] = []
    provider_reports: list[dict] = []

    for component_dir in spec.component_dirs(root):
        manifest = component_dir / "component.yml"
        try:
            doc = util.load_yaml(manifest)
        except Exception:
            continue
        if not isinstance(doc, dict):
            continue
        if interface_id not in (doc.get("provides") or []):
            continue
        cid = str(doc.get("id") or component_dir.name)
        if component_id and cid != component_id:
            continue
        if not component_id and doc.get("status") == "planned":
            planned.append(cid)
            continue
        comp_language = str(doc.get("language") or "")
        entry = {
            "component": cid,
            "path": component_dir.relative_to(root).as_posix(),
            "language": comp_language,
            "ok": True,
            "methods": {},
            "errors": [],
        }
        if languages and comp_language not in languages:
            entry["ok"] = False
            entry["errors"].append(
                f"component language {comp_language!r} not declared in "
                f"interface compatibility.languages {languages}"
            )

        for source in _sources_for_component(component_dir, doc):
            lang = _language_of_source(source)
            if lang is None:
                continue
            if comp_language and lang != comp_language:
                entry["ok"] = False
                entry["errors"].append(
                    f"implementation source {source.relative_to(root).as_posix()} "
                    f"is {lang}, component language is {comp_language}"
                )
            try:
                definitions = _parse_source(source, lang, method_names, aliases)
            except Exception as exc:
                entry["ok"] = False
                entry["errors"].append(str(exc))
                continue
            for definition in definitions:
                entry["methods"].setdefault(definition["name"], []).append(
                    {
                        **definition,
                        "file": source.relative_to(root).as_posix(),
                    }
                )

        for method_name, signature in expected.items():
            defs = entry["methods"].get(method_name) or []
            if not defs:
                entry["ok"] = False
                entry["errors"].append(
                    f"missing function definition: {method_name}"
                )
                continue
            for definition in defs:
                problems = []
                if definition.get("static"):
                    problems.append("function must not be static")
                if definition["return"] != signature["return"]:
                    problems.append(
                        f"return type {definition['return']} != {signature['return']}"
                    )
                if definition["params"] != signature["params"]:
                    problems.append(
                        f"params ({', '.join(definition['params'])}) != "
                        f"({', '.join(signature['params'])})"
                    )
                definition["expected"] = signature
                definition["ok"] = not problems
                if problems:
                    definition["problems"] = problems
                    entry["ok"] = False
                    entry["errors"].append(
                        f"{method_name} at {definition['file']}:{definition['line']}: "
                        + "; ".join(problems)
                    )

        provider_reports.append(entry)

    if component_id and not provider_reports:
        return util.fail(
            "verify-interface",
            "OA_NOT_FOUND",
            f"component {component_id} does not provide {interface_id}",
        )
    if not provider_reports:
        return util.fail(
            "verify-interface",
            "OA_NOT_FOUND",
            f"no active component provides {interface_id}",
            "add provides: [<interface-id>] to an implementation component",
        )

    providers_ok = sum(1 for item in provider_reports if item["ok"])
    ok = all(item["ok"] for item in provider_reports)
    passed_methods = 0
    for method_name in expected:
        if all(
            bool(item["methods"].get(method_name))
            and all(d.get("ok") for d in item["methods"][method_name])
            for item in provider_reports
        ):
            passed_methods += 1
    summary = (
        f"verify-interface {interface_id}: "
        f"{passed_methods}/{len(expected)} methods, "
        f"{providers_ok}/{len(provider_reports)} providers"
    )
    if planned:
        summary += f" (skipped planned: {', '.join(planned)})"
    data = {
        "summary": summary,
        "ok": ok,
        "interface": interface_id,
        "version": iface.get("version"),
        "languages": languages,
        "methods": list(expected),
        "providers": provider_reports,
        "planned": planned,
    }
    if ok:
        return util.envelope(True, "verify-interface", data=data)
    return util.envelope(
        False,
        "verify-interface",
        data=data,
        error={
            "code": "OA_VERIFY_FAILED",
            "message": summary,
            "fix": "fix implementation function definitions/signatures or component provides",
        },
    )
