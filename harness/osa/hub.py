# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16
#
# Local OSHub package listing and component installation.  Hub packages are
# source bundles; system packages are identified by profiles/*/system.yml,
# component packages by components/*/*/component.yml.  No package.yml is
# required: the bundled profile or component manifest is the source of truth.

from __future__ import annotations

import re
import shutil
import tarfile
import tempfile
import zipfile
from pathlib import Path

import yaml

from . import spec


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
    return {
        "package": _package_name(path, hub_dir),
        "path": str(path),
        "format": meta.get("format"),
        "kind": "Component",
        "id": name,
        "component": name,
        "name": name,
        "version": str(doc.get("version") or "0.0.0"),
        "description": doc.get("description") or "",
        "author": doc.get("author") or "",
        "license": doc.get("license") or "",
        "language": doc.get("language") or "",
        "role": doc.get("role") or "",
        "targets": targets,
        "target": ",".join(targets),
        "provides": [str(item) for item in doc.get("provides") or []],
        "requires": [str(item) for item in doc.get("requires") or []],
        "component_path": Path(meta["rel"]).parent.as_posix(),
        "component_yml": member_name,
        "size": size,
        "ok": True,
    }


def list_packages(root: Path) -> list[dict]:
    root = Path(root).resolve()
    hub_dir = root / "hub"
    if not hub_dir.is_dir():
        return []
    items: list[dict] = []
    for entry in sorted(hub_dir.iterdir()):
        if entry.name.startswith(".") or entry.name.lower() == "readme.md":
            continue
        if entry.is_file() and _archive_kind(entry) is None:
            continue
        item = describe_package(entry, hub_dir)
        if item is not None:
            items.append(item)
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


def list_hub(root: Path) -> dict:
    root = Path(root).resolve()
    items = list_packages(root)
    return {
        "summary": summary_text(items),
        "hub": str(root / "hub"),
        "packages": items,
        "count": len(items),
    }


def _version_key(version: str) -> tuple:
    return tuple(
        int(part) if part.isdigit() else part
        for part in re.split(r"[.\-+]", version or "")
    )


def _find_component_package(
    root: Path, component: str, version: str | None
) -> dict:
    packages = [
        item
        for item in list_packages(root)
        if item.get("ok")
        and item.get("kind") == "Component"
        and item.get("component") == component
        and (version is None or item.get("version") == version)
    ]
    if not packages:
        suffix = f"@{version}" if version else ""
        raise RuntimeError(
            f"component package not found in hub/: {component}{suffix}"
        )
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
                target = dest.joinpath(*_parts(rel))
                if any(part == ".." for part in _parts(rel)):
                    raise RuntimeError(f"unsafe package member: {name}")
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(archive.read(name))
        return
    raise RuntimeError(f"unsupported package format: {kind}")


def install_component(
    root: Path,
    component_ref: str,
    version: str | None = None,
    force: bool = False,
) -> dict:
    root = Path(root).resolve()
    requested = str(component_ref).strip()
    if "@" in requested:
        requested, ref_version = requested.split("@", 1)
        if version is None:
            version = ref_version
    if not requested:
        raise RuntimeError("install requires a component id")

    package = _find_component_package(root, requested, version)
    package_path = Path(package["path"])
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
            f"(from {package['package']})"
        ),
        "component": requested,
        "version": installed_version,
        "path": target_path,
        "package": package["package"],
        "source": str(package_path),
        "installed": True,
    }
