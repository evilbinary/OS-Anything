# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import copy
import re
from collections.abc import Callable
from pathlib import Path

from jsonschema import Draft202012Validator

from . import util

SCHEMAS = {
    "Component": "component.schema.yml",
    "SystemFamily": "family.schema.yml",
    "System": "system.schema.yml",
    "Platform": "platform.schema.yml",
    "Toolchain": "toolchain.schema.yml",
    "Interface": "interface.schema.yml",
    "Binding": "binding.schema.yml",
    "Library": "library.schema.yml",
    "HubEntry": "hub.schema.yml",
}


_SCHEMA_CACHE: dict[tuple[str, str], dict] = {}
_VALIDATOR_CACHE: dict[tuple[str, str], Draft202012Validator] = {}
_DOC_CACHE: dict[tuple[str, str, int, int], dict] = {}


def _schema_name(kind: str) -> str:
    name = SCHEMAS.get(kind)
    if not name:
        raise RuntimeError(f"no schema for kind={kind!r}; known: {sorted(SCHEMAS)}")
    return name


def load_schema(root: Path, kind: str) -> dict:
    root_key = str(Path(root).resolve())
    cache_key = (root_key, kind)
    schema = _SCHEMA_CACHE.get(cache_key)
    if schema is not None:
        return schema
    path = Path(root_key) / "contracts" / _schema_name(kind)
    schema = util.load_yaml(path)
    _SCHEMA_CACHE[cache_key] = schema
    return schema


def _validator(root: Path, kind: str) -> Draft202012Validator:
    cache_key = (str(Path(root).resolve()), kind)
    validator = _VALIDATOR_CACHE.get(cache_key)
    if validator is None:
        validator = Draft202012Validator(load_schema(root, kind))
        _VALIDATOR_CACHE[cache_key] = validator
    return validator


def validate_doc(root: Path, doc: dict) -> None:
    kind = doc.get("kind")
    validator = _validator(root, kind)
    errors = sorted(validator.iter_errors(doc), key=lambda e: list(e.path))
    if errors:
        lines = []
        for e in errors:
            where = ".".join(str(x) for x in e.path) or "<root>"
            lines.append(f"{where}: {e.message}")
        raise RuntimeError("schema validation failed:\n" + "\n".join(lines))


def _load_validated_doc(root: Path, path: Path) -> dict:
    root = Path(root).resolve()
    path = Path(path).resolve()
    stat = path.stat()
    cache_key = (str(root), str(path), stat.st_mtime_ns, stat.st_size)
    doc = _DOC_CACHE.get(cache_key)
    if doc is None:
        doc = util.load_yaml(path)
        validate_doc(root, doc)
        _DOC_CACHE[cache_key] = doc
    return copy.deepcopy(doc)


def component_dirs(root: Path) -> list[Path]:
    """All component directories, flat (legacy) or one category deep."""
    base = Path(root) / "components"
    dirs = []
    for manifest in sorted(base.glob("*/component.yml")):
        if manifest.parent.name != "_base":
            dirs.append(manifest.parent)
    for manifest in sorted(base.glob("*/*/component.yml")):
        dirs.append(manifest.parent)
    return dirs


def component_id_from_source(source) -> str:
    parts = Path(source).parts
    if "components" in parts:
        index = parts.index("components")
        tail = parts[index + 1 :]
        if len(tail) >= 2:
            return f"{tail[0]}/{tail[1]}"
    return Path(source).name


def component_dir(root: Path, component_id: str) -> Path:
    base = Path(root) / "components"
    if "/" in component_id:
        category, cid = component_id.split("/", 1)
        path = base / category / cid
        if (path / "component.yml").is_file():
            return path
        raise RuntimeError(f"component not found: {component_id} (under {base})")

    candidates = [base / component_id, *sorted(base.glob(f"*/{component_id}"))]
    matches = [path for path in candidates if (path / "component.yml").is_file()]
    if len(matches) == 1:
        return matches[0]
    if len(matches) > 1:
        names = ", ".join(
            f"{p.parent.name}/{p.name}" if p.parent != base else p.name
            for p in matches
        )
        raise RuntimeError(
            f"component id is ambiguous: {component_id} ({names}); "
            f"use <category>/<id>"
        )
    raise RuntimeError(f"component not found: {component_id} (under {base})")


def _string_list(value) -> list[str]:
    if value is None:
        return []
    if isinstance(value, str):
        return [value] if value else []
    if isinstance(value, (list, tuple)):
        out: list[str] = []
        for item in value:
            text = str(item or "")
            if text and text not in out:
                out.append(text)
        return out
    return []


def normalize_compatibility(doc: dict) -> dict:
    """Normalize compatibility.families / domain to lists.

    Both fields accept a scalar string or a list in component.yml.
    """
    compat = doc.get("compatibility") if isinstance(doc, dict) else None
    if not isinstance(compat, dict):
        return {"families": [], "domain": [], "isa": []}
    return {
        "families": _string_list(compat.get("families")),
        "domain": _string_list(compat.get("domain")),
        "isa": _string_list(compat.get("isa")),
    }


def compatibility_matches(patterns: list[str], value: str) -> bool:
    """Match a family/domain value against exact, wildcard or re: patterns."""
    prepared: list[tuple[str, re.Pattern | None]] = []
    for pattern in patterns or []:
        text = str(pattern or "")
        if text == "*" or not text.startswith("re:"):
            prepared.append((text, None))
            continue
        try:
            prepared.append((text, re.compile(text[3:])))
        except re.error as exc:
            raise ValueError(
                f"invalid compatibility regex {text!r}: {exc}"
            ) from exc
    if not prepared:
        return True
    for pattern, regex in prepared:
        if pattern == "*" or pattern == value:
            return True
        if regex is not None and regex.search(value):
            return True
    return False


def load_component(root: Path, component_id: str) -> dict:
    path = component_dir(root, component_id) / "component.yml"
    return _load_validated_doc(root, path)


def load_teaching(root: Path, component_id: str) -> tuple[dict, dict]:
    component = load_component(root, component_id)
    teaching = component.get("teaching")
    if not teaching:
        raise RuntimeError(f"component {component_id} has no teaching section")
    return component, teaching


def list_components(root: Path) -> list[dict]:
    items = []
    base = Path(root) / "components"
    for path in component_dirs(root):
        manifest = path / "component.yml"
        try:
            doc = util.load_yaml(manifest)
            validate_doc(root, doc)
            if path.parent != base:
                doc["category"] = path.parent.name
            items.append(doc)
        except Exception as exc:
            items.append({"id": path.name, "error": str(exc)})
    return items


def list_teachables(root: Path) -> list[dict]:
    return [c for c in list_components(root) if c.get("teaching")]


def load_toolchain(root: Path, toolchain_id: str) -> dict:
    path = Path(root) / "toolchains" / toolchain_id / "toolchain.yml"
    if not path.exists():
        raise RuntimeError(f"toolchain not found: {toolchain_id} ({path})")
    return _load_validated_doc(root, path)


def resolve_user_backend(family: dict) -> str:
    """Resolve the userlib backend from explicit config or family shape.

    Explicit build.user_backend wins (useful for firmware-image families
    such as baremetal).  Otherwise derive from build.kind + interfaces:
      firmware-image + posix  -> syscall
      firmware-image + ipc    -> ipc
      boot-image              -> direct (message-passing -> ipc)
      sim-bundle              -> none
      cluster-bundle          -> rpc
      wasm-bundle             -> wasm
      vm-image                -> none
    """
    build = family.get("build") or {}
    explicit = build.get("user_backend")
    if explicit:
        return str(explicit)
    kind = build.get("kind")
    interfaces = family.get("interfaces") or {}
    binding = build.get("binding")
    if kind == "firmware-image":
        if "posix" in interfaces:
            return "syscall"
        if "ipc" in interfaces:
            return "ipc"
        return "direct" if binding == "direct" else "none"
    if kind == "boot-image":
        return "ipc" if binding == "message-passing" else "direct"
    if kind == "cluster-bundle":
        return "rpc"
    if kind == "wasm-bundle":
        return "wasm"
    if kind in ("sim-bundle", "vm-image"):
        return "none"
    return "none"


def resolve_user_libs(build_cfg: dict) -> list[str]:
    libs = list(build_cfg.get("user_libs") or [])
    if build_cfg.get("user_apps") and "libuser" not in libs:
        libs.insert(0, "libuser")
    return libs


def load_family(root: Path, family_id: str) -> dict:
    path = Path(root) / "system" / "families" / family_id / "family.yml"
    if not path.exists():
        raise RuntimeError(f"family not found: {family_id} ({path})")
    return _load_validated_doc(root, path)


def _interface_candidates(root: Path, interface_id: str) -> list[Path]:
    shared = Path(root) / "system" / "shared"
    candidates = [
        shared / "abi" / f"{interface_id}.yml",
        shared / "drivers" / f"{interface_id}.yml",
    ]
    candidates.extend(sorted(shared.glob(f"drivers/*/{interface_id}.yml")))
    return candidates


def load_interface(root: Path, interface_id: str) -> dict:
    candidates = _interface_candidates(root, interface_id)
    path = next((candidate for candidate in candidates if candidate.exists()), None)
    if path is None:
        raise RuntimeError(
            f"interface not found: {interface_id} "
            f"({', '.join(str(candidate) for candidate in candidates)})"
        )
    return _load_validated_doc(root, path)


def load_platform(root: Path, platform_id: str) -> dict:
    path = Path(root) / "system" / "platforms" / platform_id / "platform.yml"
    if not path.exists():
        raise RuntimeError(f"platform not found: {platform_id} ({path})")
    return _load_validated_doc(root, path)


def list_interfaces(root: Path) -> list[dict]:
    shared = Path(root) / "system" / "shared"
    paths = list((shared / "abi").glob("*.yml"))
    paths += list((shared / "drivers").glob("*.yml"))
    paths += list((shared / "drivers").glob("*/*.yml"))
    items = []
    seen: set[Path] = set()
    for path in sorted(paths, key=lambda p: str(p)):
        if path in seen:
            continue
        seen.add(path)
        try:
            doc = util.load_yaml(path)
            validate_doc(root, doc)
            items.append(doc)
        except Exception as exc:
            items.append({"id": path.stem, "error": str(exc)})
    return items


def load_system(path: Path) -> dict:
    return util.load_yaml(Path(path))


THIRD_PARTY_PREFIX = "$third_party/"


_ARCH_DIR_ALIASES = {
    "arm64": "aarch64",
    "aarch64": "aarch64",
    "arm": "arm",
    "armv7a": "arm",
    "amd64": "x86_64",
    "x86_64": "x86_64",
    "x86": "i386",
    "i386": "i386",
    "riscv64": "riscv64",
    "riscv32": "riscv32",
    "xtensa": "xtensa",
}

_PATH_VARIABLE_RE = re.compile(
    r"\$\{([A-Za-z_][A-Za-z0-9_]*)\}|\$([A-Za-z_][A-Za-z0-9_]*)"
)
# These two are resolved by resolve_component_path itself, not as variables.
_RESERVED_PATH_PREFIXES = frozenset({"third_party", "cache"})


def arch_dir_name(arch: object) -> str:
    """Map a profile/toolchain arch name to its source-tree directory name."""
    text = str(arch or "").strip().lower()
    if not text:
        return ""
    return _ARCH_DIR_ALIASES.get(text, text)


def expand_path_variables(
    value: object,
    *,
    arch: object | None = None,
    variables: dict[str, object] | None = None,
) -> str:
    """Expand ``$name`` / ``${name}`` placeholders in a component path.

    ``variables`` accepts arbitrary caller-provided names; ``arch`` is a
    convenience shorthand that is normalized to the source-tree directory
    name (for example ``arm64`` -> ``aarch64``).  The ``$third_party`` and
    ``$cache`` prefixes are left intact for resolve_component_path().
    """
    tokens: dict[str, str] = {}
    if variables:
        for key, item in variables.items():
            if item is None:
                continue
            name = str(key)
            tokens[name] = (
                arch_dir_name(item) if name == "arch" else str(item)
            )
    if arch is not None and "arch" not in tokens:
        token = arch_dir_name(arch)
        if not token:
            raise RuntimeError(
                f"path {value!r} uses $arch but no architecture was provided"
            )
        tokens["arch"] = token

    def replace(match: re.Match[str]) -> str:
        name = match.group(1) or match.group(2)
        if name in _RESERVED_PATH_PREFIXES:
            return match.group(0)
        if name not in tokens:
            raise RuntimeError(
                f"unresolved path variable ${name} in component path {value!r}"
            )
        return tokens[name]

    return _PATH_VARIABLE_RE.sub(replace, str(value))


def resolve_component_path(
    root: Path,
    component_dir: Path,
    component: dict,
    value: object,
    progress: Callable[[str], None] | None = None,
    arch: object | None = None,
    variables: dict[str, object] | None = None,
) -> Path:
    """Resolve an implementation path, fetching third_party sources lazily.

    Paths may use ``$name`` / ``${name}`` placeholders supplied through
    ``variables`` (for example ``$target`` or ``$profile``), plus the built-in
    ``$arch`` which selects the architecture directory name, e.g.
    ``$third_party/src/setjmp/$arch/setjmp.s``.
    """
    text = expand_path_variables(value, arch=arch, variables=variables)
    if text.startswith(THIRD_PARTY_PREFIX):
        from . import thirdparty

        base = thirdparty.ensure_component_source(
            Path(root),
            component,
            Path(component_dir),
            progress=progress,
        )
        return base / text[len(THIRD_PARTY_PREFIX):]
    if text.startswith("$cache/"):
        return Path(root) / ".cache" / text[len("$cache/"):]
    return Path(component_dir) / text


INTERFACE_ID_RE = re.compile(r"^[a-z][a-z0-9.-]*\.v[0-9]+$")


def _validate_interface_convention(path: Path, doc: dict) -> None:
    interface_id = str(doc.get("id") or "")
    if not INTERFACE_ID_RE.match(interface_id):
        raise RuntimeError(
            f"interface id must end with .vN: {interface_id!r}"
        )
    if path.stem != interface_id:
        raise RuntimeError(
            f"interface file {path.name} must be named {interface_id}.yml "
            f"(id={interface_id})"
        )


def _validate_binding_convention(root: Path, path: Path, doc: dict) -> None:
    from . import bindings as bindings_mod

    try:
        bindings_mod.load_binding(path)
    except Exception as exc:
        raise RuntimeError(f"binding spec invalid: {exc}") from exc

    binding_id = str(doc.get("id") or "")
    if path.stem != binding_id:
        raise RuntimeError(
            f"binding file {path.name} must match id {binding_id!r}"
        )

    interface_id = str(doc.get("interface") or "")
    if not INTERFACE_ID_RE.match(interface_id):
        raise RuntimeError(
            f"binding {binding_id}: interface must be an Interface id ending "
            f"with .vN, got {interface_id!r}"
        )

    match = re.match(r"^(.*)\.v[0-9]+$", interface_id)
    base = match.group(1) if match else interface_id
    if not binding_id.startswith(f"{base}."):
        raise RuntimeError(
            f"binding id {binding_id!r} must start with interface base "
            f"{base!r} plus '.'"
        )
    tokens = binding_id[len(base) + 1 :].split(".")
    binding_type = str(doc.get("binding") or "")
    if binding_type not in tokens:
        raise RuntimeError(
            f"binding id {binding_id!r} must contain binding type "
            f"{binding_type!r} as a dot segment"
        )

    try:
        load_interface(root, interface_id)
    except Exception as exc:
        raise RuntimeError(
            f"binding {path.name} references unknown interface "
            f"{interface_id}: {exc}"
        ) from exc


def validate_file(root: Path, path: Path) -> dict:
    root = Path(root)
    path = Path(path)
    doc = util.load_yaml(path)
    validate_doc(root, doc)
    kind = doc.get("kind")
    if kind == "Interface":
        _validate_interface_convention(path, doc)
    elif kind == "Binding":
        _validate_binding_convention(root, path, doc)
    return doc
