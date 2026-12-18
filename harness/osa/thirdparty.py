# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-18
#
# Third-party source fetching for component manifests.
#
# A component may declare:
#
#   third_party:
#     urls:
#       - https://primary.example/lwip-2.2.1.zip
#       - url: https://mirror.example/lwip-2.2.1.tar.gz
#         sha256: <archive sha256>
#     sha256: <optional default archive sha256>
#     strip: 1
#
# Sources are downloaded (trying each URL in order), verified when a sha256
# is supplied, safely extracted under <repo>/.cache/third_party/, and cached
# by manifest identity.  Component implementation paths refer to the
# extracted tree with the "$third_party/" prefix.

from __future__ import annotations

import hashlib
import json
import os
import shutil
import tarfile
import tempfile
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path

THIRD_PARTY_PREFIX = "$third_party/"
CACHE_DIR = Path(".cache") / "third_party"
DEFAULT_TIMEOUT = 180


def has_third_party(component: dict | None) -> bool:
    if not isinstance(component, dict):
        return False
    return isinstance(component.get("third_party"), dict)


def _url_entries(component: dict) -> list[tuple[str, str | None]]:
    doc = component.get("third_party") or {}
    default_sha = doc.get("sha256")
    if isinstance(default_sha, str):
        default_sha = default_sha.strip().lower() or None
    else:
        default_sha = None
    entries: list[tuple[str, str | None]] = []
    for item in doc.get("urls") or []:
        if isinstance(item, str):
            url = item.strip()
            sha = None
        elif isinstance(item, dict):
            url = str(item.get("url") or "").strip()
            sha = item.get("sha256")
            if isinstance(sha, str):
                sha = sha.strip().lower() or None
            else:
                sha = None
        else:
            continue
        if not url:
            continue
        entries.append((url, sha or default_sha))
    if not entries:
        raise RuntimeError("third_party.urls has no usable download URL")
    return entries


def _cache_dir(root: Path, component_dir: Path, component: dict) -> Path:
    doc = component.get("third_party") or {}
    normalized = {
        "urls": [
            {"url": url, "sha256": sha} for url, sha in _url_entries(component)
        ],
        "strip": int(doc.get("strip") or 0),
    }
    digest = hashlib.sha256(
        json.dumps(normalized, sort_keys=True).encode("utf-8")
    ).hexdigest()[:16]
    key = f"{component_dir.name}-{digest}"
    return Path(root) / CACHE_DIR / key


def _sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with Path(path).open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _download(url: str, dest: Path, timeout: float) -> None:
    parsed = urllib.parse.urlparse(url)
    if parsed.scheme == "file":
        src = Path(urllib.request.url2pathname(parsed.path))
        if not src.is_file():
            raise RuntimeError(f"local archive not found: {src}")
        shutil.copyfile(src, dest)
        return
    request = urllib.request.Request(
        url,
        headers={"User-Agent": "OS-Anything-osa/third-party"},
    )
    with urllib.request.urlopen(request, timeout=timeout) as response, \
            Path(dest).open("wb") as out:
        shutil.copyfileobj(response, out, length=64 * 1024)


def _archive_members(path: Path) -> tuple[str, list[tuple[str, bool]]]:
    """Return (kind, [(name, is_dir), ...]) for zip or tar archives."""
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path, "r") as archive:
            members = [
                (info.filename, info.is_dir())
                for info in archive.infolist()
            ]
        return "zip", members
    if tarfile.is_tarfile(path):
        with tarfile.open(path, "r:*") as archive:
            members = []
            for info in archive.getmembers():
                if not info.isfile() and not info.isdir():
                    raise RuntimeError(
                        f"unsupported archive member type: {info.name}"
                    )
                members.append((info.name, info.isdir()))
        return "tar", members
    raise RuntimeError("downloaded file is not a zip or tar archive")


def _member_parts(name: str) -> list[str]:
    normalized = name.replace("\\", "/")
    if normalized.startswith("/"):
        raise RuntimeError(f"unsafe absolute archive member: {name}")
    parts = [part for part in normalized.split("/") if part not in ("", ".")]
    if any(part == ".." for part in parts):
        raise RuntimeError(f"unsafe archive member path: {name}")
    return parts


def _extract_archive(archive_path: Path, dest: Path, strip: int) -> None:
    kind, members = _archive_members(archive_path)
    prepared: list[tuple[str, list[str]]] = []
    for name, _is_dir in members:
        parts = _member_parts(name)
        if len(parts) <= strip:
            continue
        rel = parts[strip:]
        if not rel:
            continue
        prepared.append((name, rel))
    if not prepared:
        raise RuntimeError("archive contains no files after strip")

    dest.mkdir(parents=True, exist_ok=True)
    if kind == "zip":
        with zipfile.ZipFile(archive_path, "r") as archive:
            by_name = {info.filename: info for info in archive.infolist()}
            for name, rel in prepared:
                info = by_name[name]
                target = dest.joinpath(*rel)
                if info.is_dir():
                    target.mkdir(parents=True, exist_ok=True)
                    continue
                target.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(info, "r") as src, target.open("wb") as out:
                    shutil.copyfileobj(src, out, length=64 * 1024)
                mode = (info.external_attr >> 16) & 0o777
                if mode & 0o111:
                    os.chmod(target, 0o755)
        return

    with tarfile.open(archive_path, "r:*") as archive:
        by_name = {info.name: info for info in archive.getmembers()}
        for name, rel in prepared:
            info = by_name[name]
            target = dest.joinpath(*rel)
            if info.isdir():
                target.mkdir(parents=True, exist_ok=True)
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            stream = archive.extractfile(info)
            if stream is None:
                continue
            with stream, target.open("wb") as out:
                shutil.copyfileobj(stream, out, length=64 * 1024)
            if info.mode & 0o111:
                os.chmod(target, 0o755)


def ensure_component_source(
    root: Path, component: dict, component_dir: Path
) -> Path:
    root = Path(root)
    component_dir = Path(component_dir)
    if not has_third_party(component):
        raise RuntimeError(
            f"component {component.get('id')} has no third_party.urls"
        )
    final_dir = _cache_dir(root, component_dir, component)
    marker = final_dir / ".osa_third_party.json"
    if final_dir.is_dir() and marker.is_file():
        return final_dir

    doc = component.get("third_party") or {}
    strip = int(doc.get("strip") or 0)
    timeout = float(os.environ.get("OSA_HTTP_TIMEOUT") or DEFAULT_TIMEOUT)
    cache_base = final_dir.parent
    cache_base.mkdir(parents=True, exist_ok=True)

    tmp_root = Path(tempfile.mkdtemp(prefix=".tmp-", dir=cache_base))
    errors: list[str] = []
    try:
        entries = _url_entries(component)
        for index, (url, expected_sha) in enumerate(entries):
            archive = tmp_root / f"archive-{index}"
            extract_dir = tmp_root / f"extract-{index}"
            try:
                _download(url, archive, timeout)
                actual_sha = _sha256_file(archive)
                if expected_sha and actual_sha.lower() != expected_sha:
                    raise RuntimeError(
                        f"sha256 mismatch (expected {expected_sha}, "
                        f"got {actual_sha})"
                    )
                _extract_archive(archive, extract_dir, strip)
                record = {
                    "url": url,
                    "sha256": actual_sha,
                    "strip": strip,
                }
                (extract_dir / ".osa_third_party.json").write_text(
                    json.dumps(record, ensure_ascii=False, indent=2) + "\n",
                    encoding="utf-8",
                )
                if final_dir.exists():
                    shutil.rmtree(final_dir)
                os.replace(extract_dir, final_dir)
                return final_dir
            except Exception as exc:  # try the next mirror
                errors.append(f"{url}: {exc}")
        raise RuntimeError(
            f"third_party fetch failed for component "
            f"{component.get('id')}: " + "; ".join(errors)
        )
    finally:
        shutil.rmtree(tmp_root, ignore_errors=True)
