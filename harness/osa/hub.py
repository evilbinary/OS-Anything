# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16
#
# Local OSHub package listing, verification and component installation.
# System packages are identified by profiles/*/system.yml; component packages
# by components/*/*/component.yml.  No package.yml is required.

from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import tarfile
import tempfile
import zipfile
from pathlib import Path

import yaml

from . import spec

DEFAULT_HUB_REPO = "https://github.com/evilbinary/osa-hub.git"
HUB_REPO_ENV = "OSA_HUB_REPO"
DEFAULT_SOURCE_REPO = "https://github.com/evilbinary/OS-Anything.git"
SOURCE_REPO_ENV = "OSA_SOURCE_REPO"

PREVIEW_FILENAMES = (
    "preview.png",
    "preview.jpg",
    "preview.jpeg",
    "preview.webp",
    "cover.png",
    "cover.jpg",
    "cover.jpeg",
    "cover.webp",
)
PREVIEW_EXTS = (".png", ".jpg", ".jpeg", ".webp")


def resolve_hub_repo(repo: str | None = None) -> str:
    value = repo or os.environ.get(HUB_REPO_ENV) or DEFAULT_HUB_REPO
    return str(value).strip().rstrip("/")


def resolve_source_repo(repo: str | None = None) -> str:
    value = repo or os.environ.get(SOURCE_REPO_ENV) or DEFAULT_SOURCE_REPO
    return str(value).strip().rstrip("/")


def _normalize(name: str) -> str:
    return name.replace("\\", "/")


def _parts(name: str) -> list[str]:
    return [part for part in _normalize(name).split("/") if part not in ("", ".")]


def _member_for(names: list[str], marker: str, filename: str) -> str | None:
    candidates: list[tuple[int, str]] = []
    for name in names:
        parts = _parts(name)
        if parts and parts[-1] == filename and marker in parts:
            candidates.append((parts.index(marker), name))
    if not candidates:
        return None
    candidates.sort(key=lambda item: (item[0], item[1]))
    return candidates[0][1]


def _split_member(name: str, marker: str) -> tuple[str, str]:
    parts = _parts(name)
    if marker not in parts:
        raise RuntimeError(f"archive member has no {marker}/ segment: {name}")
    index = parts.index(marker)
    prefix = "/".join(parts[:index])
    rel = "/".join(parts[index:])
    return (prefix + "/" if prefix else ""), rel


def _archive_kind(path: Path) -> str | None:
    name = path.name.lower()
    if name.endswith(".tar.gz"):
        return "tar.gz"
    if name.endswith(".tgz"):
        return "tgz"
    if name.endswith(".tar"):
        return "tar"
    if name.endswith(".zip"):
        return "zip"
    return None


def _read_archive_metadata(path: Path, kind: str) -> dict | None:
    if kind in ("tar.gz", "tgz", "tar"):
        mode = "r:gz" if kind in ("tar.gz", "tgz") else "r"
        try:
            with tarfile.open(path, mode) as archive:
                names = [m.name for m in archive.getmembers() if m.isfile()]
                profile = _member_for(names, "profiles", "system.yml")
                component = _member_for(names, "components", "component.yml")
                chosen = profile or component
                if not chosen:
                    return None
                marker = "profiles" if profile else "components"
                prefix, rel = _split_member(chosen, marker)
                stream = archive.extractfile(chosen)
                if stream is None:
                    return None
                return {
                    "kind": "System" if profile else "Component",
                    "member": chosen,
                    "rel": rel,
                    "prefix": prefix,
                    "raw": stream.read(),
                }
        except Exception:
            return None
    if kind == "zip":
        try:
            with zipfile.ZipFile(path, "r") as archive:
                names = [name for name in archive.namelist()]
                profile = _member_for(names, "profiles", "system.yml")
                component = _member_for(names, "components", "component.yml")
                chosen = profile or component
                if not chosen:
                    return None
                marker = "profiles" if profile else "components"
                prefix, rel = _split_member(chosen, marker)
                return {
                    "kind": "System" if profile else "Component",
                    "member": chosen,
                    "rel": rel,
                    "prefix": prefix,
                    "raw": archive.read(chosen),
                }
        except Exception:
            return None
    return None


def _read_directory_metadata(path: Path) -> dict | None:
    profiles = sorted(path.glob("profiles/*/system.yml"))
    if profiles:
        chosen = profiles[0]
        try:
            return {
                "kind": "System",
                "member": chosen.relative_to(path).as_posix(),
                "rel": chosen.relative_to(path).as_posix(),
                "prefix": "",
                "raw": chosen.read_bytes(),
            }
        except OSError:
            return None
    components: list[Path] = []
    seen: set[Path] = set()
    for pattern in ("components/*/component.yml", "components/*/*/component.yml"):
        for candidate in sorted(path.glob(pattern)):
            resolved = candidate.resolve()
            if resolved in seen:
                continue
            seen.add(resolved)
            components.append(candidate)
    if not components:
        return None
    chosen = components[0]
    try:
        rel = chosen.relative_to(path).as_posix()
        return {
            "kind": "Component",
            "member": rel,
            "rel": rel,
            "prefix": "",
            "raw": chosen.read_bytes(),
        }
    except OSError:
        return None


def inspect_package(path: Path) -> dict | None:
    path = Path(path)
    if path.is_file():
        kind = _archive_kind(path)
        if not kind:
            return None
        meta = _read_archive_metadata(path, kind)
        if meta:
            meta["format"] = kind
        return meta
    if path.is_dir():
        meta = _read_directory_metadata(path)
        if meta:
            meta["format"] = "directory"
        return meta
    return None


def _package_name(path: Path, hub_dir: Path | None) -> str:
    if hub_dir is not None:
        try:
            return path.relative_to(hub_dir).as_posix()
        except ValueError:
            pass
    return path.name


def _result_meta(path: Path, hub_dir: Path | None = None) -> dict | None:
    result_path = Path(str(path) + ".result.json")
    if not result_path.is_file():
        return None
    try:
        doc = json.loads(result_path.read_text(encoding="utf-8"))
        if not isinstance(doc, dict):
            raise ValueError("result sidecar is not a mapping")
    except Exception as exc:
        return {
            "ok": False,
            "status": "invalid",
            "summary": f"invalid result sidecar: {exc}",
            "generated_at": "",
            "checks": [],
            "log": None,
        }
    log_path = Path(str(path) + ".result.log")
    log_rel = _package_name(log_path, hub_dir) if log_path.is_file() else None
    return {
        "ok": bool(doc.get("ok")),
        "status": str(
            doc.get("status") or ("passed" if doc.get("ok") else "failed")
        ),
        "summary": str(doc.get("summary") or ""),
        "generated_at": str(doc.get("generated_at") or ""),
        "checks": doc.get("checks") or [],
        "log": log_rel,
    }


def describe_package(path: Path, hub_dir: Path | None = None) -> dict | None:
    path = Path(path)
    meta = inspect_package(path)
    if not meta:
        return None
    member_name = meta["rel"]
    size = path.stat().st_size if path.is_file() else 0
    try:
        doc = yaml.safe_load(meta["raw"].decode("utf-8"))
        if not isinstance(doc, dict):
            raise ValueError("manifest is not a mapping")
    except Exception as exc:
        return {
            "package": _package_name(path, hub_dir),
            "path": str(path),
            "format": meta.get("format"),
            "kind": meta["kind"],
            "id": path.stem,
            "version": "",
            "description": f"invalid package: {exc}",
            "preview": "",
            "previews": [],
            "result": None,
            "target": "",
            "size": size,
            "ok": False,
            "error": str(exc),
        }

    if meta["kind"] == "System":
        system_meta = doc.get("metadata") or {}
        if not isinstance(system_meta, dict):
            system_meta = {}
        name = str(system_meta.get("name") or path.stem)
        previews = _metadata_previews(system_meta)
        return {
            "package": _package_name(path, hub_dir),
            "path": str(path),
            "format": meta.get("format"),
            "kind": "System",
            "id": name,
            "system": name,
            "name": name,
            "version": str(system_meta.get("version") or "0.0.0"),
            "description": system_meta.get("description") or "",
            "preview": previews[0] if previews else "",
            "previews": previews,
            "result": _result_meta(path, hub_dir),
            "author": system_meta.get("author") or "",
            "license": system_meta.get("license") or "",
            "target": doc.get("target") or "",
            "family": doc.get("family") or "",
            "platform": doc.get("platform") or "",
            "toolchain": doc.get("toolchain") or "",
            "profile": member_name,
            "size": size,
            "ok": True,
        }

    name = str(doc.get("id") or path.stem)
    targets = [str(item) for item in doc.get("targets") or []]
    component_yml_parts = Path(meta["rel"]).parts
    if component_yml_parts and component_yml_parts[0] == "components":
        component_ref = "/".join(component_yml_parts[1:-1])
    else:
        component_ref = name
    previews = _metadata_previews(doc)
    return {
        "package": _package_name(path, hub_dir),
        "path": str(path),
        "format": meta.get("format"),
        "kind": "Component",
        "id": name,
        "component": name,
        "component_ref": component_ref,
        "name": name,
        "version": str(doc.get("version") or "0.0.0"),
        "description": doc.get("description") or "",
        "preview": previews[0] if previews else "",
        "previews": previews,
        "result": _result_meta(path, hub_dir),
        "author": doc.get("author") or "",
        "license": doc.get("license") or "",
        "language": doc.get("language") or "",
        "role": doc.get("role") or "",
        "targets": targets,
        "target": ",".join(targets),
        "provides": [str(item) for item in doc.get("provides") or []],
        "requires": [str(item) for item in doc.get("requires") or []],
        "compatibility": spec.normalize_compatibility(doc),
        "component_path": Path(meta["rel"]).parent.as_posix(),
        "component_yml": member_name,
        "size": size,
        "ok": True,
    }


def _match_query(item: dict, query: str) -> bool:
    needle = query.lower()
    fields = [
        item.get("name"),
        item.get("id"),
        item.get("component"),
        item.get("component_ref"),
        item.get("description"),
        item.get("language"),
        item.get("family"),
        item.get("target"),
        item.get("profile"),
    ]
    fields.extend(item.get("targets") or [])
    fields.extend(item.get("provides") or [])
    fields.extend(item.get("requires") or [])
    compatibility = item.get("compatibility") or {}
    if isinstance(compatibility, dict):
        fields.extend(compatibility.get("families") or [])
        fields.extend(compatibility.get("domain") or [])
        fields.extend(compatibility.get("isa") or [])
    return any(needle in str(value).lower() for value in fields if value)


def _filter_items(
    items: list[dict], query: str | None = None, kind: str | None = None
) -> list[dict]:
    out = list(items)
    if kind:
        wanted = {
            "system": "System",
            "systems": "System",
            "component": "Component",
            "components": "Component",
        }.get(kind.lower())
        if not wanted:
            raise RuntimeError(f"unknown hub kind: {kind} (use system or component)")
        out = [item for item in out if item.get("kind") == wanted]
    if query:
        out = [item for item in out if _match_query(item, query)]
    return out


def list_packages(root: Path, hub_dir: Path | None = None) -> list[dict]:
    root = Path(root).resolve()
    hub_dir = Path(hub_dir).resolve() if hub_dir is not None else root / "hub"
    if not hub_dir.is_dir():
        return []
    items: list[dict] = []
    for entry in sorted(hub_dir.iterdir()):
        if entry.name.startswith(".") or entry.name.lower() in (
            "readme.md",
            "previews",
            "binaries",
        ):
            continue
        if entry.is_file() and _archive_kind(entry) is None:
            continue
        item = describe_package(entry, hub_dir)
        if item is not None:
            items.append(item)
    for path, meta in _binary_sources(hub_dir):
        is_file = path.is_file()
        items.append({
            "package": _package_name(path, hub_dir),
            "path": str(path),
            "format": _archive_kind(path) or "directory",
            "kind": "System",
            "id": meta.get("system") or meta.get("name"),
            "system": meta.get("system") or meta.get("name"),
            "name": meta.get("name") or meta.get("system"),
            "version": meta.get("version") or "0.0.0",
            "description": meta.get("description") or "",
            "preview": "",
            "previews": [],
            "result": _result_meta(path, hub_dir),
            "author": meta.get("author") or "",
            "license": meta.get("license") or "",
            "target": meta.get("target") or "",
            "family": meta.get("family") or "",
            "platform": meta.get("platform") or "",
            "toolchain": meta.get("toolchain") or "",
            "profile": meta.get("profile") or "",
            "source_path": meta.get("source_path") or "",
            "arch": meta.get("arch") or "",
            "artifact": meta.get("artifact") or "",
            "entrypoint": meta.get("entrypoint") or "",
            "online": meta.get("online") or "",
            "size": path.stat().st_size if is_file else sum(
                p.stat().st_size for p in path.rglob("*") if p.is_file()
            ),
            "binary_only": True,
            "ok": True,
        })
    return items


def summary_text(items: list[dict]) -> str:
    if not items:
        return "hub: no packaged systems or components"
    lines = [
        f"{'PACKAGE':38} {'KIND':9} {'NAME':24} {'TARGET':12} {'SIZE':>9}  DESCRIPTION"
    ]
    for item in items:
        name = f"{item.get('name') or item.get('id') or ''}@{item.get('version', '')}"
        size = item.get("size") or 0
        lines.append(
            f"{item.get('package', ''):38} {item.get('kind', ''):9} {name:24} "
            f"{item.get('target', ''):12} {size:9d}  "
            f"{item.get('description', '')}"
        )
    return "\n".join(lines)


def list_hub(
    root: Path,
    query: str | None = None,
    kind: str | None = None,
    hub_dir: Path | None = None,
) -> dict:
    root = Path(root).resolve()
    hub_dir = Path(hub_dir).resolve() if hub_dir is not None else root / "hub"
    items = _filter_items(
        list_packages(root, hub_dir=hub_dir), query=query, kind=kind
    )
    return {
        "summary": summary_text(items),
        "hub": str(hub_dir),
        "repository": resolve_hub_repo(),
        "packages": items,
        "count": len(items),
    }


def _index_entry(item: dict, check: dict) -> dict:
    package = str(item.get("package") or "")
    is_file = bool(item.get("format") != "directory" and package)
    entry = {
        "package": package,
        "download": package if is_file else None,
        "checksum": f"{package}.sha256" if is_file else None,
        "format": item.get("format") or "",
        "kind": item.get("kind") or "",
        "id": item.get("id") or "",
        "name": item.get("name") or item.get("id") or "",
        "version": item.get("version") or "",
        "description": item.get("description") or "",
        "author": item.get("author") or "",
        "license": item.get("license") or "",
        "size": int(item.get("size") or 0),
        "sha256": check.get("actual") or check.get("expected"),
        "checksum_ok": bool(check.get("ok")),
        "preview": None,
        "previews": [],
        "result": item.get("result"),
        "binaries": [],
        "ok": bool(item.get("ok")),
    }
    if item.get("kind") == "System":
        profile = str(item.get("profile") or "")
        entry.update(
            {
                "system": item.get("system") or entry["name"],
                "target": item.get("target") or "",
                "family": item.get("family") or "",
                "platform": item.get("platform") or "",
                "toolchain": item.get("toolchain") or "",
                "profile": profile,
                "source_path": Path(profile).parent.as_posix()
                if profile
                else "",
            }
        )
    else:
        component = str(item.get("component") or entry["name"])
        ref = str(item.get("component_ref") or component)
        version = entry["version"]
        entry.update(
            {
                "component": component,
                "component_ref": ref,
                "component_path": item.get("component_path") or "",
                "source_path": item.get("component_path") or "",
                "role": item.get("role") or "",
                "language": item.get("language") or "",
                "targets": item.get("targets") or [],
                "target": item.get("target") or "",
                "provides": item.get("provides") or [],
                "requires": item.get("requires") or [],
                "compatibility": item.get("compatibility")
                or {"families": [], "domain": [], "isa": []},
                "install_command": f"osa install {component}@{version}"
                if version
                else f"osa install {component}",
            }
        )
    return entry


def _member_key(name: str) -> str:
    return "/".join(_parts(name))


def _preview_values(value) -> list[str]:
    if isinstance(value, str):
        text = value.strip()
        return [text] if text else []
    if isinstance(value, (list, tuple)):
        out: list[str] = []
        for entry in value:
            if not isinstance(entry, str):
                continue
            text = entry.strip()
            if text:
                out.append(text)
        return out
    return []


def _dedupe(values: list[str]) -> list[str]:
    seen: set[str] = set()
    out: list[str] = []
    for value in values:
        if value not in seen:
            seen.add(value)
            out.append(value)
    return out


def _metadata_previews(meta: dict) -> list[str]:
    return _dedupe(
        _preview_values(meta.get("preview"))
        + _preview_values(meta.get("previews"))
    )


def _is_external_preview(value: str) -> bool:
    return value.lower().startswith(("http://", "https://"))


def _local_preview_name(value: str) -> str | None:
    rel = Path(value.replace("\\", "/"))
    if rel.is_absolute() or ".." in rel.parts:
        return None
    name = rel.as_posix()
    if name in ("", ".") or Path(name).suffix.lower() not in PREVIEW_EXTS:
        return None
    return name


def _natural_key(value: str) -> tuple:
    parts = re.split(r"(\d+)", value.lower())
    return tuple(
        (1, int(part)) if part.isdigit() else (0, part)
        for part in parts
        if part
    )


def _auto_preview_sort_key(rel: str):
    norm = _normalize(rel)
    parts = norm.split("/")
    in_subdir = 0 if len(parts) == 1 else 1
    name = parts[-1].lower()
    if name.startswith("preview"):
        prefix_rank = 0
    elif name.startswith("cover"):
        prefix_rank = 1
    elif name.startswith("screenshot"):
        prefix_rank = 2
    else:
        prefix_rank = 3
    exact = 0 if name in PREVIEW_FILENAMES else 1
    return (in_subdir, prefix_rank, exact, _natural_key(norm))


def _is_auto_preview_name(name: str) -> bool:
    lower = name.lower()
    if Path(lower).suffix.lower() not in PREVIEW_EXTS:
        return False
    stem = Path(lower).stem
    return stem.startswith(("preview", "cover", "screenshot"))


def _archive_base_prefix(meta: dict) -> str:
    base_dir = Path(str(meta.get("rel") or "")).parent.as_posix()
    prefix = _normalize(str(meta.get("prefix") or ""))
    if prefix and not prefix.endswith("/"):
        prefix += "/"
    if base_dir in ("", "."):
        return prefix
    return f"{prefix}{base_dir}/"


def _dir_package_base(path: Path, meta: dict) -> Path | None:
    root = path.resolve()
    base_dir = Path(str(meta.get("rel") or "")).parent
    base = (root / base_dir).resolve()
    try:
        base.relative_to(root)
    except ValueError:
        return None
    return base


def _archive_member_names(path: Path, kind: str | None) -> list[str]:
    if kind in ("tar.gz", "tgz", "tar"):
        mode = "r:gz" if kind in ("tar.gz", "tgz") else "r"
        try:
            with tarfile.open(path, mode) as archive:
                return [m.name for m in archive.getmembers() if m.isfile()]
        except Exception:
            return []
    if kind == "zip":
        try:
            with zipfile.ZipFile(path, "r") as archive:
                return list(archive.namelist())
        except Exception:
            return []
    return []


def _read_archive_member(path: Path, kind: str, filename: str) -> bytes | None:
    if kind in ("tar.gz", "tgz", "tar"):
        mode = "r:gz" if kind in ("tar.gz", "tgz") else "r"
        try:
            with tarfile.open(path, mode) as archive:
                candidates = [
                    (len(_parts(m.name)), m.name)
                    for m in archive.getmembers()
                    if m.isfile() and _parts(m.name) and _parts(m.name)[-1] == filename
                ]
                candidates.sort()
                if not candidates:
                    return None
                stream = archive.extractfile(candidates[0][1])
                return stream.read() if stream is not None else None
        except Exception:
            return None
    if kind == "zip":
        try:
            with zipfile.ZipFile(path, "r") as archive:
                candidates = sorted(
                    (len(_parts(name)), name)
                    for name in archive.namelist()
                    if _parts(name) and _parts(name)[-1] == filename
                )
                if not candidates:
                    return None
                return archive.read(candidates[0][1])
        except Exception:
            return None
    return None


def _read_binary_doc(path: Path) -> dict | None:
    path = Path(path)
    raw: bytes | None = None
    if path.is_dir():
        candidates = [path / "binary.yml", path / "manifest.yml"]
        candidates.extend(sorted(path.glob("*/binary.yml")))
        candidates.extend(sorted(path.glob("*/manifest.yml")))
        for candidate in candidates:
            if candidate.is_file():
                try:
                    raw = candidate.read_bytes()
                    break
                except OSError:
                    continue
    else:
        kind = _archive_kind(path)
        if not kind:
            return None
        for filename in ("binary.yml", "manifest.yml"):
            raw = _read_archive_member(path, kind, filename)
            if raw is not None:
                break
    if raw is None:
        return None
    try:
        doc = yaml.safe_load(raw.decode("utf-8"))
    except Exception:
        return None
    if not isinstance(doc, dict):
        return None
    system = str(doc.get("system") or doc.get("name") or "").strip()
    version = str(doc.get("version") or "").strip()
    if not system and doc.get("kind") in ("SimBundle", "FirmwareImage"):
        system = str(doc.get("system") or "").strip()
    if not system:
        return None
    if not version:
        version = "0.0.0"
    is_binary_manifest = doc.get("kind") in ("BinaryPackage", "SimBundle", "FirmwareImage")
    if not is_binary_manifest and not doc.get("artifact"):
        return None
    if doc.get("kind") == "FirmwareImage":
        artifact = "image"
        launcher = ""
        entrypoint = str(
            doc.get("run") or doc.get("image") or doc.get("binary") or ""
        )
    elif doc.get("kind") == "SimBundle":
        artifact = "sim"
        launcher = doc.get("launcher") or {}
        if not isinstance(launcher, dict):
            launcher = {}
        entrypoint = str(
            doc.get("entrypoint")
            or launcher.get("binary")
            or launcher.get("path")
            or ""
        )
        if not entrypoint:
            for entry in (doc.get("components") or {}).values():
                if isinstance(entry, dict) and entry.get("binary"):
                    entrypoint = str(entry["binary"])
                    break
    else:
        artifact = str(doc.get("artifact") or "")
        entrypoint = str(doc.get("entrypoint") or doc.get("run") or "")
    return {
        "system": system,
        "name": system,
        "version": version,
        "description": str(doc.get("description") or ""),
        "author": str(doc.get("author") or ""),
        "license": str(doc.get("license") or ""),
        "target": str(doc.get("target") or ""),
        "arch": str(doc.get("arch") or ""),
        "platform": str(doc.get("platform") or ""),
        "family": str(doc.get("family") or "").split("@", 1)[0],
        "toolchain": str(doc.get("toolchain") or "").split("@", 1)[0],
        "artifact": artifact,
        "entrypoint": entrypoint,
        "run": str(doc.get("run") or entrypoint),
        "online": str(doc.get("online") or ""),
        "profile": str(doc.get("profile") or ""),
        "source_path": str(doc.get("source_path") or ""),
    }


def _binary_sources(hub_dir: Path) -> list[tuple[Path, dict]]:
    binaries_dir = Path(hub_dir) / "binaries"
    if not binaries_dir.is_dir():
        return []
    out: list[tuple[Path, dict]] = []
    for entry in sorted(binaries_dir.iterdir()):
        if entry.name.startswith("."):
            continue
        if entry.is_file() and _archive_kind(entry) is None:
            continue
        meta = _read_binary_doc(entry)
        if meta:
            out.append((entry, meta))
    return out


def _binary_online_url(hub_dir: Path, meta: dict) -> str:
    online = str(meta.get("online") or "").strip()
    if online:
        return online
    if str(meta.get("artifact") or "") != "web":
        return ""
    system = str(meta.get("system") or meta.get("name") or "").strip()
    version = str(meta.get("version") or "0.0.0").strip()
    entrypoint = str(meta.get("entrypoint") or "index.html").strip() or "index.html"
    if not system:
        return ""
    candidate = Path(hub_dir) / "online" / f"{system}-{version}" / entrypoint
    if candidate.is_file():
        return f"online/{system}-{version}/{entrypoint}"
    return ""


def _binary_index_entry(path: Path, hub_dir: Path, meta: dict) -> dict:
    package = _package_name(path, hub_dir)
    is_file = path.is_file()
    check = verify_package_checksum(path)
    size = path.stat().st_size if is_file else sum(
        p.stat().st_size for p in path.rglob("*") if p.is_file()
    )
    return {
        "package": package,
        "file": path.name,
        "download": package if is_file else None,
        "checksum": f"{package}.sha256" if is_file else None,
        "format": _archive_kind(path) or "directory",
        "kind": "Binary",
        "id": meta.get("system") or meta.get("name") or path.stem,
        "name": meta.get("name") or meta.get("system") or path.stem,
        "system": meta.get("system") or meta.get("name") or path.stem,
        "version": meta.get("version") or "0.0.0",
        "description": meta.get("description") or "",
        "author": meta.get("author") or "",
        "license": meta.get("license") or "",
        "target": meta.get("target") or "",
        "arch": meta.get("arch") or "",
        "platform": meta.get("platform") or "",
        "family": meta.get("family") or "",
        "toolchain": meta.get("toolchain") or "",
        "artifact": meta.get("artifact") or "",
        "entrypoint": meta.get("entrypoint") or "",
        "run": meta.get("run") or meta.get("entrypoint") or "",
        "online": _binary_online_url(hub_dir, meta),
        "profile": meta.get("profile") or "",
        "source_path": meta.get("source_path") or "",
        "size": size,
        "sha256": check.get("actual") or check.get("expected"),
        "checksum_ok": bool(check.get("ok")),
        "result": _result_meta(path, hub_dir),
    }


def _auto_preview_names_in_relative(rel_names: list[str]) -> list[str]:
    found: list[str] = []
    for rel in rel_names:
        parts = rel.split("/")
        if len(parts) == 1 and _is_auto_preview_name(parts[0]):
            found.append(parts[0])
        elif (
            len(parts) == 2
            and parts[0].lower() == "previews"
            and Path(parts[1]).suffix.lower() in PREVIEW_EXTS
        ):
            found.append(f"{parts[0]}/{parts[1]}")
    return sorted(_dedupe(found), key=_auto_preview_sort_key)


def _discover_preview_names(path: Path, meta: dict) -> list[str]:
    if path.is_dir():
        base = _dir_package_base(path, meta)
        if base is None or not base.is_dir():
            return []
        rel_names: list[str] = []
        for child in base.iterdir():
            if child.is_file() and _is_auto_preview_name(child.name):
                rel_names.append(child.name)
        previews_dir = base / "previews"
        if previews_dir.is_dir():
            for child in previews_dir.iterdir():
                if (
                    child.is_file()
                    and child.suffix.lower() in PREVIEW_EXTS
                ):
                    rel_names.append(f"previews/{child.name}")
        return _auto_preview_names_in_relative(rel_names)
    kind = meta.get("format")
    prefix = _member_key(_archive_base_prefix(meta))
    prefix_with_slash = f"{prefix}/" if prefix else ""
    rel_names = []
    for name in _archive_member_names(path, kind):
        key = _member_key(name)
        if prefix_with_slash:
            if not key.startswith(prefix_with_slash):
                continue
            rel = key[len(prefix_with_slash):]
        else:
            rel = key
        if rel:
            rel_names.append(rel)
    return _auto_preview_names_in_relative(rel_names)


def _read_preview_files(
    path: Path, meta: dict, names: list[str]
) -> list[tuple[str, bytes, str]]:
    if not names:
        return []
    if path.is_dir():
        root = path.resolve()
        base = _dir_package_base(path, meta)
        if base is None:
            return []
        out: list[tuple[str, bytes, str]] = []
        for name in names:
            candidate = (base / name).resolve()
            try:
                candidate.relative_to(root)
            except ValueError:
                continue
            ext = candidate.suffix.lower()
            if not candidate.is_file() or ext not in PREVIEW_EXTS:
                continue
            try:
                out.append((name, candidate.read_bytes(), ext))
            except OSError:
                continue
        return out

    kind = meta.get("format")
    base_prefix = _archive_base_prefix(meta)
    wanted: dict[str, tuple[str, str]] = {}
    for name in names:
        key = _member_key(f"{base_prefix}{name}")
        wanted[key] = (name, Path(name).suffix.lower())
    found: dict[str, tuple[str, bytes, str]] = {}
    if kind in ("tar.gz", "tgz", "tar"):
        mode = "r:gz" if kind in ("tar.gz", "tgz") else "r"
        try:
            with tarfile.open(path, mode) as archive:
                members = {
                    _member_key(member.name): member
                    for member in archive.getmembers()
                    if member.isfile()
                }
                for key, (name, ext) in wanted.items():
                    member = members.get(key)
                    if member is None:
                        continue
                    stream = archive.extractfile(member)
                    if stream is not None:
                        found[name] = (name, stream.read(), ext)
        except Exception:
            return []
    elif kind == "zip":
        try:
            with zipfile.ZipFile(path, "r") as archive:
                actual = {
                    _member_key(name): name for name in archive.namelist()
                }
                for key, (name, ext) in wanted.items():
                    real = actual.get(key)
                    if real is None:
                        continue
                    try:
                        found[name] = (name, archive.read(real), ext)
                    except Exception:
                        continue
        except Exception:
            return []
    return [found[name] for name in names if name in found]


def _safe_preview_name(value: str) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9._-]+", "_", value).strip("._")
    return cleaned or "preview"


def _store_preview(
    hub_dir: Path,
    item: dict,
    check: dict,
    data: bytes,
    ext: str,
    index: int = 0,
) -> str:
    package = str(item.get("package") or item.get("name") or "package")
    base = re.sub(r"\.(tar\.gz|tgz|tar|zip)$", "", package, flags=re.I)
    base = _safe_preview_name(base.replace("/", "-"))
    sha = str(check.get("actual") or check.get("expected") or "")
    suffix = f"-{sha[:8]}" if sha else ""
    order = f"-{index + 1}" if index > 0 else ""
    filename = f"{base}{suffix}{order}{ext}"
    previews_dir = hub_dir / "previews"
    previews_dir.mkdir(parents=True, exist_ok=True)
    target = previews_dir / filename
    if not target.is_file() or target.read_bytes() != data:
        target.write_bytes(data)
    return f"previews/{filename}"


def _resolve_previews(
    item: dict,
    path: Path,
    meta: dict,
    check: dict,
    hub_dir: Path,
    referenced_previews: set[str],
) -> list[str]:
    explicit = list(item.get("previews") or [])
    if explicit:
        local_names: list[str] = []
        for value in explicit:
            if _is_external_preview(value):
                continue
            name = _local_preview_name(value)
            if name and name not in local_names:
                local_names.append(name)
        files = _read_preview_files(path, meta, local_names)
        by_name = {
            name: (data, ext) for name, data, ext in files
        }
        resolved: list[str] = []
        stored = 0
        for value in explicit:
            if _is_external_preview(value):
                resolved.append(value)
                continue
            name = _local_preview_name(value)
            if not name or name not in by_name:
                continue
            data, ext = by_name[name]
            rel = _store_preview(
                hub_dir, item, check, data, ext, stored
            )
            stored += 1
            resolved.append(rel)
            referenced_previews.add(Path(rel).name)
        return resolved

    auto_names = _discover_preview_names(path, meta)
    files = _read_preview_files(path, meta, auto_names)
    resolved = []
    for index, (_name, data, ext) in enumerate(files):
        rel = _store_preview(hub_dir, item, check, data, ext, index)
        resolved.append(rel)
        referenced_previews.add(Path(rel).name)
    return resolved


def build_index(
    root: Path,
    hub_dir: Path | None = None,
    repo: str | None = None,
    source_repo: str | None = None,
) -> dict:
    root = Path(root).resolve()
    hub_dir = Path(hub_dir).resolve() if hub_dir is not None else root / "hub"
    packages = []
    referenced_previews: set[str] = set()
    for item in list_packages(root, hub_dir=hub_dir):
        if item.get("binary_only"):
            continue
        path = Path(str(item.get("path") or ""))
        check = verify_package_checksum(path)
        entry = _index_entry(item, check)
        if item.get("ok"):
            meta = inspect_package(path)
            previews = _resolve_previews(
                item,
                path,
                meta or {},
                check,
                hub_dir,
                referenced_previews,
            )
            entry["previews"] = previews
            entry["preview"] = previews[0] if previews else None
        packages.append(entry)
    binary_entries: list[dict] = []
    for path, meta in _binary_sources(hub_dir):
        binary_entries.append(_binary_index_entry(path, hub_dir, meta))
    matched: set[str] = set()
    for entry in packages:
        if entry.get("kind") != "System":
            continue
        matches = []
        for binary in binary_entries:
            if (
                binary.get("system") == entry.get("name")
                and binary.get("version") == entry.get("version")
            ):
                matches.append(binary)
                matched.add(str(binary.get("package") or ""))
        matches.sort(key=lambda item: str(item.get("package") or ""))
        entry["binaries"] = matches
        online = next(
            (str(b.get("online") or "") for b in matches if b.get("online")),
            "",
        )
        if online:
            entry["online"] = online
    for binary in binary_entries:
        if str(binary.get("package") or "") in matched:
            continue
        packages.append({
            "package": binary.get("package"),
            "download": binary.get("download"),
            "checksum": binary.get("checksum"),
            "format": binary.get("format"),
            "kind": "System",
            "id": binary.get("id"),
            "name": binary.get("name"),
            "system": binary.get("system"),
            "version": binary.get("version"),
            "description": binary.get("description") or "",
            "author": binary.get("author") or "",
            "license": binary.get("license") or "",
            "size": binary.get("size") or 0,
            "sha256": binary.get("sha256"),
            "checksum_ok": bool(binary.get("checksum_ok")),
            "preview": None,
            "previews": [],
            "result": binary.get("result"),
            "binaries": [binary],
            "online": binary.get("online") or "",
            "binary_only": True,
            "ok": bool(binary.get("checksum_ok")),
            "target": binary.get("target") or "",
            "family": binary.get("family") or "",
            "platform": binary.get("platform") or "",
            "toolchain": binary.get("toolchain") or "",
            "profile": binary.get("profile") or "",
            "source_path": binary.get("source_path") or "",
        })
    previews_dir = hub_dir / "previews"
    if previews_dir.is_dir():
        for child in previews_dir.iterdir():
            if child.is_file() and child.name not in referenced_previews:
                try:
                    child.unlink()
                except OSError:
                    pass
    packages.sort(key=lambda item: (item["package"], item["kind"], item["name"]))
    systems = [item for item in packages if item["kind"] == "System"]
    components = [item for item in packages if item["kind"] == "Component"]
    return {
        "schema": 1,
        "generator": "osa-hub-index",
        "repository": resolve_hub_repo(repo),
        "source_repository": resolve_source_repo(source_repo),
        "counts": {
            "total": len(packages),
            "system": len(systems),
            "component": len(components),
        },
        "packages": packages,
    }


def write_index(
    root: Path,
    output: Path | None = None,
    hub_dir: Path | None = None,
    repo: str | None = None,
    source_repo: str | None = None,
) -> dict:
    root = Path(root).resolve()
    hub_dir = Path(hub_dir).resolve() if hub_dir is not None else root / "hub"
    index = build_index(
        root, hub_dir=hub_dir, repo=repo, source_repo=source_repo
    )
    target = Path(output) if output is not None else hub_dir / "index.json"
    if not target.is_absolute():
        target = (Path.cwd() / target).resolve()
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(
        json.dumps(index, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )
    counts = index["counts"]
    return {
        "summary": (
            f"wrote hub index with {counts['total']} package(s) "
            f"({counts['system']} system, {counts['component']} component) "
            f"-> {target}"
        ),
        "output": str(target),
        "hub": str(hub_dir),
        "repository": index["repository"],
        "source_repository": index["source_repository"],
        "counts": counts,
        "packages": index["packages"],
    }


def _version_key(version: str) -> tuple:
    return tuple(
        int(part) if part.isdigit() else part
        for part in re.split(r"[.\-+]", version or "")
    )


def _info_text(item: dict) -> str:
    label = item.get("kind", "Package")
    name = item.get("name") or item.get("id") or ""
    lines = [
        f"{label}: {name}@{item.get('version', '')}",
        f"package: {item.get('package', '')}",
        f"format: {item.get('format', '')}",
        f"size: {item.get('size', 0)} bytes",
        f"description: {item.get('description', '')}",
    ]
    if label == "System":
        lines.extend([
            f"target: {item.get('target', '')}",
            f"family: {item.get('family', '')}",
            f"platform: {item.get('platform', '')}",
            f"toolchain: {item.get('toolchain', '')}",
            f"profile: {item.get('profile', '')}",
        ])
    else:
        lines.extend([
            f"component_ref: {item.get('component_ref', '')}",
            f"role: {item.get('role', '')}",
            f"language: {item.get('language', '')}",
            f"targets: {', '.join(item.get('targets') or [])}",
            f"provides: {', '.join(item.get('provides') or [])}",
            f"requires: {', '.join(item.get('requires') or [])}",
            f"compatibility.families: "
            f"{', '.join((item.get('compatibility') or {}).get('families') or [])}",
            f"compatibility.domain: "
            f"{', '.join((item.get('compatibility') or {}).get('domain') or [])}",
            f"compatibility.isa: "
            f"{', '.join((item.get('compatibility') or {}).get('isa') or [])}",
            f"component_path: {item.get('component_path', '')}",
        ])
    checksum_file = Path(str(item.get("path")) + ".sha256")
    lines.append(f"checksum: {'present' if checksum_file.is_file() else 'missing'}")
    result = item.get("result")
    if isinstance(result, dict):
        lines.append(
            f"result: {result.get('status', '')} ({result.get('summary', '')})"
        )
    else:
        lines.append("result: missing")
    return "\n".join(lines)


def find_package(root: Path, package: str) -> dict:
    items = list_packages(root)
    exact = [
        item
        for item in items
        if item.get("package") == package
        or Path(str(item.get("package") or "")).name == package
        or item.get("path") == package
    ]
    candidates = exact or [
        item
        for item in items
        if item.get("id") == package or item.get("name") == package
    ]
    if not candidates:
        raise RuntimeError(f"package not found in hub/: {package}")
    candidates.sort(key=lambda item: _version_key(str(item.get("version") or "")))
    if len(candidates) > 1 and not exact:
        ids = {item.get("id") for item in candidates}
        if len(ids) > 1:
            raise RuntimeError(
                f"ambiguous package name in hub/: {package} "
                "(use the full package filename)"
            )
    return candidates[-1]


def package_info(root: Path, package: str) -> dict:
    item = find_package(root, package)
    return {
        "summary": _info_text(item),
        "package": item,
        "checksum": verify_package_checksum(Path(item["path"])),
    }


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with Path(path).open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def verify_package_checksum(path: Path) -> dict:
    path = Path(path)
    if path.is_dir():
        return {
            "ok": True,
            "skipped": "directory package has no archive checksum",
            "path": str(path),
        }
    checksum_path = Path(str(path) + ".sha256")
    if not checksum_path.is_file():
        return {
            "ok": False,
            "path": str(path),
            "checksum_file": str(checksum_path),
            "error": "missing checksum file",
        }
    try:
        line = checksum_path.read_text(encoding="utf-8").strip().splitlines()[0]
        expected = line.split()[0].lower()
    except Exception as exc:
        return {
            "ok": False,
            "path": str(path),
            "checksum_file": str(checksum_path),
            "error": f"invalid checksum file: {exc}",
        }
    actual = sha256_file(path)
    return {
        "ok": actual == expected,
        "path": str(path),
        "checksum_file": str(checksum_path),
        "expected": expected,
        "actual": actual,
        "error": None if actual == expected else "sha256 mismatch",
    }


def verify_hub(
    root: Path, query: str | None = None, kind: str | None = None
) -> dict:
    root = Path(root).resolve()
    items = _filter_items(list_packages(root), query=query, kind=kind)
    results = []
    for item in items:
        check = verify_package_checksum(Path(item["path"]))
        results.append({
            "package": item.get("package"),
            "kind": item.get("kind"),
            "name": item.get("name"),
            "version": item.get("version"),
            "ok": bool(check.get("ok")),
            "sha256": check.get("actual") or check.get("expected"),
            "expected": check.get("expected"),
            "checksum_file": check.get("checksum_file"),
            "error": check.get("error"),
        })
    failed = [item for item in results if not item["ok"]]
    lines = []
    if not results:
        lines.append("hub: no packages to verify")
    for item in results:
        state = "ok" if item["ok"] else f"FAILED ({item.get('error')})"
        lines.append(
            f"{'OK' if item['ok'] else 'FAIL':4} {str(item.get('package')):40} "
            f"{item.get('kind', ''):9} {item.get('name')}@{item.get('version')} {state}"
        )
    return {
        "summary": "\n".join(lines),
        "packages": results,
        "count": len(results),
        "failed": len(failed),
        "ok": not failed,
    }


def _component_package_matches(
    item: dict, requested: str | None, version: str | None
) -> bool:
    if not item.get("ok") or item.get("kind") != "Component":
        return False
    if version is not None and str(item.get("version")) != version:
        return False
    if requested is None:
        return True
    return (
        requested == item.get("component")
        or requested == item.get("component_ref")
        or requested == item.get("component_path")
    )


def _find_component_package(
    root: Path, component: str | None, version: str | None
) -> dict:
    packages = [
        item
        for item in list_packages(root)
        if _component_package_matches(item, component, version)
    ]
    if not packages:
        suffix = f"@{version}" if version else ""
        label = component or "component"
        raise RuntimeError(f"component package not found in hub/: {label}{suffix}")
    packages.sort(key=lambda item: _version_key(str(item.get("version") or "")))
    return packages[-1]


def _extract_component_tree(
    package_path: Path, meta: dict, dest: Path
) -> None:
    component_rel = Path(meta["rel"]).parent.as_posix()
    kind = meta.get("format")
    if package_path.is_dir():
        src = package_path / component_rel
        if not src.is_dir():
            raise RuntimeError(f"component directory not found in package: {src}")
        shutil.copytree(src, dest, dirs_exist_ok=True)
        return
    prefix = meta.get("prefix") or ""
    wanted = f"{prefix}{component_rel}/"
    if kind in ("tar.gz", "tgz", "tar"):
        mode = "r:gz" if kind in ("tar.gz", "tgz") else "r"
        with tarfile.open(package_path, mode) as archive:
            for member in archive.getmembers():
                if not member.isfile():
                    continue
                normalized = _normalize(member.name)
                if not normalized.startswith(wanted):
                    continue
                rel = normalized[len(wanted):]
                if not rel:
                    continue
                rel_parts = _parts(rel)
                if any(part == ".." for part in rel_parts):
                    raise RuntimeError(f"unsafe package member: {member.name}")
                target = dest.joinpath(*rel_parts)
                target.parent.mkdir(parents=True, exist_ok=True)
                stream = archive.extractfile(member)
                if stream is not None:
                    target.write_bytes(stream.read())
        return
    if kind == "zip":
        with zipfile.ZipFile(package_path, "r") as archive:
            for name in archive.namelist():
                normalized = _normalize(name)
                if not normalized.startswith(wanted) or normalized.endswith("/"):
                    continue
                rel = normalized[len(wanted):]
                if not rel:
                    continue
                rel_parts = _parts(rel)
                if any(part == ".." for part in rel_parts):
                    raise RuntimeError(f"unsafe package member: {name}")
                target = dest.joinpath(*rel_parts)
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(archive.read(name))
        return
    raise RuntimeError(f"unsupported package format: {kind}")


def install_component(
    root: Path,
    component_ref: str | None,
    version: str | None = None,
    force: bool = False,
    source_package: Path | None = None,
    verify: bool = True,
) -> dict:
    root = Path(root).resolve()
    requested = str(component_ref).strip() if component_ref else ""
    if "@" in requested:
        requested, ref_version = requested.split("@", 1)
        if version is None:
            version = ref_version

    package_path: Path
    package_item: dict
    if source_package is not None:
        package_path = Path(source_package).resolve()
        item = describe_package(package_path)
        if not item or item.get("kind") != "Component" or not item.get("ok"):
            raise RuntimeError(f"not a valid component source package: {package_path}")
        if not requested:
            requested = str(item.get("component") or "")
        if not _component_package_matches(item, requested, version):
            raise RuntimeError(
                f"package does not contain requested component: "
                f"{requested}{('@' + version) if version else ''}"
            )
        package_item = item
    else:
        if not requested:
            raise RuntimeError("install requires a component id or --from <package>")
        package_item = _find_component_package(root, requested or None, version)
        package_path = Path(package_item["path"])
        requested = str(package_item.get("component") or requested)

    digest = None
    if verify:
        check = verify_package_checksum(package_path)
        if not check.get("ok"):
            raise RuntimeError(
                f"package checksum verification failed for {package_path}: "
                f"{check.get('error')}"
            )
        digest = check.get("actual")

    meta = inspect_package(package_path)
    if not meta or meta.get("kind") != "Component":
        raise RuntimeError(f"not a component source package: {package_path}")
    component_rel = Path(meta["rel"]).parent
    if component_rel.parts[:1] != ("components",) or len(component_rel.parts) < 3:
        raise RuntimeError(f"invalid component path in package: {component_rel}")
    dest = root / component_rel
    if dest.exists() and not force:
        raise RuntimeError(
            f"component already installed: {component_rel.as_posix()} "
            "(use --force to replace)"
        )

    with tempfile.TemporaryDirectory(prefix="osa-install-") as raw:
        staging = Path(raw) / "component"
        staging.mkdir(parents=True, exist_ok=True)
        _extract_component_tree(package_path, meta, staging)
        manifest = staging / "component.yml"
        if not manifest.is_file():
            raise RuntimeError("component package has no component.yml")
        doc = yaml.safe_load(manifest.read_text(encoding="utf-8"))
        if not isinstance(doc, dict):
            raise RuntimeError("installed component.yml is not a mapping")
        spec.validate_doc(root, doc)
        if str(doc.get("id") or "") != requested:
            raise RuntimeError(
                f"package component id mismatch: expected {requested}, "
                f"got {doc.get('id')}"
            )
        if version is not None and str(doc.get("version") or "") != version:
            raise RuntimeError(
                f"package component version mismatch: expected {version}, "
                f"got {doc.get('version')}"
            )

        if dest.exists():
            shutil.rmtree(dest)
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copytree(staging, dest)

    installed_version = str(doc.get("version") or "0.0.0")
    target_path = component_rel.as_posix()
    return {
        "summary": (
            f"installed component {requested}@{installed_version} -> {target_path} "
            f"(from {package_item.get('package')})"
        ),
        "component": requested,
        "version": installed_version,
        "path": target_path,
        "package": package_item.get("package"),
        "source": str(package_path),
        "sha256": digest,
        "installed": True,
    }


def uninstall_component(root: Path, component_ref: str) -> dict:
    root = Path(root).resolve()
    requested = str(component_ref).strip()
    if "@" in requested:
        requested = requested.split("@", 1)[0]
    if not requested:
        raise RuntimeError("uninstall requires a component id")
    component_dir = spec.component_dir(root, requested).resolve()
    components_root = (root / "components").resolve()
    try:
        rel = component_dir.relative_to(components_root)
    except ValueError as exc:
        raise RuntimeError(f"component is outside components/: {component_dir}") from exc
    if len(rel.parts) < 2 or rel.parts[0] in ("_base",):
        raise RuntimeError(f"refusing to uninstall component: {rel.as_posix()}")
    if not (component_dir / "component.yml").is_file():
        raise RuntimeError(f"component not installed: {requested}")
    shutil.rmtree(component_dir)
    return {
        "summary": f"uninstalled component {requested} from components/{rel.as_posix()}",
        "component": requested,
        "path": f"components/{rel.as_posix()}",
        "removed": True,
    }
