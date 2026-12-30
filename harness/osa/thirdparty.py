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
#         strip: 1   # optional per-URL override of the top-level strip
#     sha256: <optional default archive sha256>
#     strip: 1       # default strip for URLs without their own strip
#
# Sources are downloaded (trying each URL in order), verified when a sha256
# is supplied, safely extracted under <repo>/.cache/third_party/, and cached
# by manifest identity.  An entry may also be a local directory path or
# file:// directory URI; local directories are copied directly instead of
# downloaded, and are used as already-stripped source roots.  Component
# implementation paths refer to the extracted tree with the "$third_party/"
# prefix.

from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import tarfile
import tempfile
import urllib.parse
import urllib.request
import zipfile
from collections.abc import Callable
from pathlib import Path

THIRD_PARTY_PREFIX = "$third_party/"
CACHE_DIR = Path(".cache") / "third_party"
DEFAULT_TIMEOUT = 180


def has_third_party(component: dict | None) -> bool:
    if not isinstance(component, dict):
        return False
    return isinstance(component.get("third_party"), dict)


def _url_entries(component: dict) -> list[dict]:
    doc = component.get("third_party") or {}
    default_sha = doc.get("sha256")
    if isinstance(default_sha, str):
        default_sha = default_sha.strip().lower() or None
    else:
        default_sha = None
    default_strip = doc.get("strip", 0)
    if isinstance(default_strip, bool):
        default_strip = 0
    default_strip = int(default_strip or 0)
    entries: list[dict] = []
    for item in doc.get("urls") or []:
        if isinstance(item, str):
            url = item.strip()
            sha = None
            strip = default_strip
        elif isinstance(item, dict):
            url = str(item.get("url") or "").strip()
            sha = item.get("sha256")
            if isinstance(sha, str):
                sha = sha.strip().lower() or None
            else:
                sha = None
            item_strip = item.get("strip")
            if isinstance(item_strip, bool) or item_strip is None:
                strip = default_strip
            else:
                strip = int(item_strip)
        else:
            continue
        if not url:
            continue
        entries.append({
            "url": url,
            "sha256": sha or default_sha,
            "strip": strip,
        })
    if not entries:
        raise RuntimeError("third_party.urls has no usable download URL")
    return entries


def _patch_paths(component_dir: Path, component: dict) -> list[Path]:
    doc = component.get("third_party") or {}
    paths: list[Path] = []
    for rel in doc.get("patches") or []:
        path = (Path(component_dir) / str(rel)).resolve()
        if not path.is_file():
            raise RuntimeError(f"third_party patch not found: {rel}")
        paths.append(path)
    return paths


def _overlay_dirs(component_dir: Path, component: dict) -> list[Path]:
    doc = component.get("third_party") or {}
    paths: list[Path] = []
    for rel in doc.get("overlay") or []:
        path = (Path(component_dir) / str(rel)).resolve()
        if not path.is_dir():
            raise RuntimeError(f"third_party overlay directory not found: {rel}")
        paths.append(path)
    return paths


def _overlay_fingerprint(component_dir: Path, component: dict) -> list[dict]:
    result: list[dict] = []
    component_root = Path(component_dir).resolve()
    for directory in _overlay_dirs(component_dir, component):
        files = []
        for path in sorted(directory.rglob("*")):
            if not path.is_file():
                continue
            files.append({
                "path": path.relative_to(directory).as_posix(),
                "sha256": _sha256_file(path),
            })
        result.append({
            "path": directory.relative_to(component_root).as_posix(),
            "files": files,
        })
    return result


def _cache_dir(root: Path, component_dir: Path, component: dict) -> Path:
    doc = component.get("third_party") or {}
    normalized = {
        "urls": _url_entries(component),
        "strip": int(doc.get("strip") or 0),
        "patches": [
            {
                "path": path.relative_to(Path(component_dir).resolve()).as_posix(),
                "sha256": _sha256_file(path),
            }
            for path in _patch_paths(component_dir, component)
        ],
        "overlay": _overlay_fingerprint(component_dir, component),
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


def _local_path(url: str) -> Path | None:
    parsed = urllib.parse.urlparse(url)
    if parsed.scheme == "file":
        if parsed.netloc not in ("", "localhost"):
            return None
        return Path(urllib.request.url2pathname(parsed.path))
    if not parsed.scheme or (len(parsed.scheme) == 1 and url[1:2] == ":"):
        return Path(url).expanduser()
    return None


def _local_directory(url: str) -> Path | None:
    path = _local_path(url)
    if path is not None and path.is_dir():
        return path
    return None


def _rooted_local_url(url: str, root: Path) -> str:
    if urllib.parse.urlparse(url).scheme == "file":
        return url
    path = _local_path(url)
    if path is not None and not path.is_absolute():
        return str(Path(root) / path)
    return url


_LOCAL_DIRECTORY_IGNORE = frozenset(
    {
        ".git",
        ".hg",
        ".svn",
        ".cache",
        ".DS_Store",
        "__pycache__",
        "build",
    }
)


def _copy_local_directory(source: Path, dest: Path) -> None:
    def ignore(_directory: str, names: list[str]) -> list[str]:
        return [name for name in names if name in _LOCAL_DIRECTORY_IGNORE]

    shutil.copytree(source, dest, symlinks=True, ignore=ignore)


def _notify(
    progress: Callable[[str], None] | None, message: str
) -> None:
    if progress is not None:
        progress(message)


def _format_bytes(size: int) -> str:
    if size < 1024:
        return f"{size} B"
    if size < 1024 * 1024:
        return f"{size / 1024:.1f} KiB"
    return f"{size / (1024 * 1024):.1f} MiB"


def _url_filename(url: str) -> str:
    parsed = urllib.parse.urlparse(url)
    name = Path(urllib.request.url2pathname(parsed.path)).name
    return name or url


def _download(
    url: str,
    dest: Path,
    timeout: float,
    progress: Callable[[int, int | None], None] | None = None,
) -> None:
    local = _local_path(url)
    if local is not None:
        if not local.is_file():
            raise RuntimeError(f"local archive not found: {local}")
        shutil.copyfile(local, dest)
        return
    request = urllib.request.Request(
        url,
        headers={"User-Agent": "OS-Anything-osa/third-party"},
    )
    with urllib.request.urlopen(request, timeout=timeout) as response, \
            Path(dest).open("wb") as out:
        total: int | None = None
        raw_length = response.headers.get("Content-Length")
        if raw_length and raw_length.strip().isdigit():
            total = int(raw_length.strip())
        received = 0
        last_percent = -1
        last_bytes = 0
        while True:
            chunk = response.read(64 * 1024)
            if not chunk:
                break
            out.write(chunk)
            received += len(chunk)
            if progress is None:
                continue
            if total and total > 0:
                percent = min(100, received * 100 // total)
                if percent >= 100 or percent - last_percent >= 5:
                    progress(received, total)
                    last_percent = percent
            elif received - last_bytes >= 512 * 1024:
                progress(received, None)
                last_bytes = received
        if progress is not None and total and total > 0 and last_percent < 100:
            progress(received, total)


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
                # Ignore symlinks/special entries (some upstream release
                # archives ship documentation symlinks such as RELEASE-NOTES)
                # while only ever extracting regular files and directories.
                if not info.isfile() and not info.isdir():
                    continue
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


def _apply_unified_patch(patch_path: Path, base_dir: Path) -> None:
    lines = patch_path.read_text(encoding="utf-8").splitlines()
    index = 0
    target_file: Path | None = None
    target_lines: list[str] | None = None
    delta = 0
    def flush() -> None:
        if target_file is not None and target_lines is not None:
            target_file.write_text(
                "\n".join(target_lines) + "\n", encoding="utf-8"
            )

    while index < len(lines):
        line = lines[index]
        if line.startswith("--- "):
            if index + 1 >= len(lines) or not lines[index + 1].startswith("+++ "):
                raise RuntimeError(f"invalid patch header in {patch_path.name}")
            flush()
            header = lines[index + 1][4:].split("\t", 1)[0].strip()
            for prefix in ("b/", "a/"):
                if header.startswith(prefix):
                    header = header[len(prefix):]
                    break
            target_file = (base_dir / header).resolve()
            try:
                target_file.relative_to(base_dir.resolve())
            except ValueError as exc:
                raise RuntimeError(
                    f"patch escapes third_party tree: {header}"
                ) from exc
            if not target_file.is_file():
                raise RuntimeError(f"patch target not found: {header}")
            original = target_file.read_text(encoding="utf-8")
            target_lines = original.splitlines()
            delta = 0
            index += 2
            continue
        match = re.match(r"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@", line)
        if match:
            if target_file is None or target_lines is None:
                raise RuntimeError(f"patch hunk without file: {patch_path.name}")
            old_start = int(match.group(1)) - 1
            old_count = int(match.group(2) or "1")
            new_count = int(match.group(4) or "1")
            pos = old_start + delta
            old_seen = 0
            new_seen = 0
            index += 1
            while index < len(lines) and (old_seen < old_count or new_seen < new_count):
                raw = lines[index]
                if raw.startswith("\\ No newline"):
                    index += 1
                    continue
                if not raw:
                    prefix, content = " ", ""
                else:
                    prefix, content = raw[0], raw[1:]
                if prefix == " ":
                    if pos >= len(target_lines) or target_lines[pos] != content:
                        raise RuntimeError(
                            f"patch context mismatch in {target_file.name}:{old_start + old_seen + 1}"
                        )
                    pos += 1
                    old_seen += 1
                    new_seen += 1
                elif prefix == "-":
                    if pos >= len(target_lines) or target_lines[pos] != content:
                        raise RuntimeError(
                            f"patch delete mismatch in {target_file.name}:{old_start + old_seen + 1}"
                        )
                    del target_lines[pos]
                    delta -= 1
                    old_seen += 1
                elif prefix == "+":
                    target_lines.insert(pos, content)
                    pos += 1
                    delta += 1
                    new_seen += 1
                else:
                    raise RuntimeError(f"invalid patch line in {patch_path.name}")
                index += 1
            continue
        index += 1
    flush()


def ensure_component_source(
    root: Path,
    component: dict,
    component_dir: Path,
    progress: Callable[[str], None] | None = None,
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
    timeout = float(os.environ.get("OSA_HTTP_TIMEOUT") or DEFAULT_TIMEOUT)
    cache_base = final_dir.parent
    cache_base.mkdir(parents=True, exist_ok=True)
    label = str(component.get("id") or component_dir.name)

    tmp_root = Path(tempfile.mkdtemp(prefix=".tmp-", dir=cache_base))
    errors: list[str] = []
    try:
        entries = _url_entries(component)
        for index, entry in enumerate(entries):
            url = entry["url"]
            source_url = _rooted_local_url(url, root)
            expected_sha = entry["sha256"]
            strip = entry["strip"]
            archive = tmp_root / f"archive-{index}"
            # Extract directly into the final cache directory: renaming a
            # freshly extracted directory can fail with EACCES on Windows
            # (Defender/indexer holds a transient handle on large trees).
            # The marker file is written last, so an interrupted extraction is
            # never treated as a cache hit and is cleaned up on failure.
            extract_dir = final_dir
            if final_dir.exists():
                shutil.rmtree(final_dir, ignore_errors=True)
            local_dir = _local_directory(source_url)
            try:
                actual_sha: str | None = None
                if local_dir is not None:
                    if expected_sha:
                        raise RuntimeError(
                            "sha256 verification is not supported for local "
                            "directory sources; omit sha256 or use an archive"
                        )
                    _copy_local_directory(local_dir, extract_dir)
                else:
                    filename = _url_filename(source_url)
                    remote = _local_path(source_url) is None
                    if remote:
                        _notify(progress, f"正在下载 {label}: {filename}")

                        def _download_progress(
                            done: int, total: int | None
                        ) -> None:
                            if total and total > 0:
                                percent = min(100, done * 100 // total)
                                _notify(
                                    progress,
                                    f"正在下载 {label}: {filename} {percent}%",
                                )
                            else:
                                _notify(
                                    progress,
                                    f"正在下载 {label}: {filename} "
                                    f"{_format_bytes(done)}",
                                )

                        _download(source_url, archive, timeout, _download_progress)
                        _notify(progress, f"正在解压 {label}: {filename}")
                    else:
                        _download(source_url, archive, timeout)
                    actual_sha = _sha256_file(archive)
                    if expected_sha and actual_sha.lower() != expected_sha:
                        raise RuntimeError(
                            f"sha256 mismatch (expected {expected_sha}, "
                            f"got {actual_sha})"
                        )
                    _extract_archive(archive, extract_dir, strip)
                for patch_path in _patch_paths(component_dir, component):
                    _apply_unified_patch(patch_path, extract_dir)
                for overlay_dir in _overlay_dirs(component_dir, component):
                    for source in sorted(overlay_dir.rglob("*")):
                        if not source.is_file():
                            continue
                        target = extract_dir / source.relative_to(overlay_dir)
                        target.parent.mkdir(parents=True, exist_ok=True)
                        shutil.copyfile(source, target)
                record = {
                    "url": url,
                    "sha256": actual_sha,
                    "strip": strip,
                }
                if local_dir is not None:
                    record["local_dir"] = str(local_dir.resolve())
                (extract_dir / ".osa_third_party.json").write_text(
                    json.dumps(record, ensure_ascii=False, indent=2) + "\n",
                    encoding="utf-8",
                )
                if local_dir is None and _local_path(source_url) is None:
                    _notify(progress, f"已下载 {label}")
                return final_dir
            except Exception as exc:  # try the next mirror
                shutil.rmtree(final_dir, ignore_errors=True)
                errors.append(f"{url}: {exc}")
        raise RuntimeError(
            f"third_party fetch failed for component "
            f"{component.get('id')}: " + "; ".join(errors)
        )
    finally:
        shutil.rmtree(tmp_root, ignore_errors=True)
