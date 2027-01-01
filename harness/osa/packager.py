# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16
#
# Source package builder.
#
# Produces a minimal OS-Anything source tree containing the profile's
# system.yml, the selected components and their relative-path/interface
# dependencies, plus the family, platform, toolchain, contracts and shared
# interface metadata needed by `osa build --system` / `osa run --system`.
# The package intentionally has no package.yml; profiles/<...>/system.yml is
# the manifest used for rebuilding.

from __future__ import annotations

import fnmatch
import gzip
import hashlib
import json
import platform
import shutil
import tarfile
import tempfile
import zipfile
from pathlib import Path

from . import compose, screenshot as screenshot_mod, spec, util

IGNORE_DIRS = {
    ".git",
    ".osa",
    ".cache",
    "__pycache__",
    "build",
    "runs",
    "target",
}
IGNORE_FILES = ("*.o", "*.obj", "*.exe", "*.pyc", "*.pyo")


def _ignore(_directory: str, names: list[str]) -> set[str]:
    skipped: set[str] = set()
    for name in names:
        if name in IGNORE_DIRS:
            skipped.add(name)
            continue
        if any(fnmatch.fnmatchcase(name, pattern) for pattern in IGNORE_FILES):
            skipped.add(name)
    return skipped


def _copy_path(src: Path, dst: Path) -> None:
    if src.is_dir():
        shutil.copytree(src, dst, dirs_exist_ok=True, ignore=_ignore)
    elif src.is_file():
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dst)


def _iter_strings(value):
    if isinstance(value, str):
        yield value
    elif isinstance(value, dict):
        for item in value.values():
            yield from _iter_strings(item)
    elif isinstance(value, list):
        for item in value:
            yield from _iter_strings(item)


def _collect_components(
    root: Path,
    system: dict,
    plan: dict,
    family: dict,
    platform: dict | None,
) -> tuple[dict[str, Path], set[str]]:
    root = Path(root).resolve()
    assembly_plan = plan.get("assembly") or {}
    selected: dict[str, Path] = {}
    extras: set[str] = set()
    queue: list[Path] = []

    def add_component_dir(component_dir: Path) -> None:
        try:
            rel = component_dir.resolve().relative_to(root).as_posix()
        except ValueError:
            return
        if rel in selected:
            return
        if not (component_dir / "component.yml").is_file():
            return
        selected[rel] = component_dir.resolve()
        queue.append(component_dir.resolve())

    def add_component_ref(ref: object, required: bool = True) -> None:
        if not ref:
            if required:
                raise RuntimeError("empty component reference in profile plan")
            return
        component_id = str(ref).split("@", 1)[0]
        try:
            component_dir = spec.component_dir(root, component_id)
        except Exception:
            if required:
                raise
            return
        add_component_dir(component_dir)

    def add_source(source: object) -> None:
        if not source:
            return
        path = (root / str(source)).resolve()
        if (path / "component.yml").is_file():
            add_component_dir(path)

    # 1. Every component instance selected by the resolved assembly plan.
    for instance in (assembly_plan.get("instances") or {}).values():
        if instance.get("source"):
            add_source(instance.get("source"))
        elif instance.get("component_id"):
            add_component_ref(instance.get("component_id"))
    for info in (plan.get("components") or {}).values():
        add_source(info.get("source"))

    # 2. Family runtime, user libraries and boot component.
    build = family.get("build") or {}
    add_component_ref(build.get("runtime") or "runtime-c", required=False)
    for lib in build.get("user_libs") or []:
        add_component_ref(lib, required=False)

    system_build = system.get("build") or {}
    app_entries = (
        system_build.get("user_apps")
        or system.get("apps")
        or []
    )
    for entry in app_entries:
        if isinstance(entry, str):
            add_component_ref(entry, required=False)
        elif isinstance(entry, dict):
            add_component_ref(
                entry.get("component") or entry.get("id"), required=False
            )

    has_process_domain = any(
        isinstance(domain, dict) and domain.get("kind") == "process"
        for domain in (assembly_plan.get("domains") or {}).values()
    )
    if has_process_domain or app_entries:
        add_component_ref("libuser", required=False)

    for boot_ref in (
        build.get("boot"),
        family.get("boot"),
        (platform or {}).get("boot"),
    ):
        if boot_ref:
            add_component_ref(boot_ref, required=False)

    # 3. Relative paths referenced from component.yml (shared includes/sources
    #    may point into sibling components or support directories).
    scanned: set[str] = set()
    while queue:
        component_dir = queue.pop(0)
        key = component_dir.as_posix()
        if key in scanned:
            continue
        scanned.add(key)
        try:
            doc = util.load_yaml(component_dir / "component.yml")
        except Exception:
            continue
        for value in _iter_strings(doc):
            normalized = value.replace("\\", "/")
            if ".." not in normalized.split("/"):
                continue
            try:
                target = (component_dir / value).resolve()
            except OSError:
                continue
            try:
                rel = target.relative_to(root)
            except ValueError:
                continue
            parts = rel.parts
            if len(parts) >= 3 and parts[0] == "components":
                candidate = root / parts[0] / parts[1] / parts[2]
                if (candidate / "component.yml").is_file():
                    add_component_dir(candidate)
                    continue
            if target.exists():
                extras.add(rel.as_posix())

    # 4. Support directories (shared includes/templates outside component.yml
    #    entries, e.g. boot/common and components/common).
    common = root / "components" / "common"
    if common.is_dir():
        extras.add(common.relative_to(root).as_posix())
    for component_dir in list(selected.values()):
        category = component_dir.parent
        if category.parent == root / "components":
            category_common = category / "common"
            if category_common.is_dir():
                extras.add(category_common.relative_to(root).as_posix())

    # 5. Optional profile build paths outside components/.
    for key in ("user_crt0", "user_ld", "template", "user_app", "user_init"):
        value = system_build.get(key)
        if value:
            target = (root / str(value)).resolve()
            if target.exists():
                try:
                    extras.add(target.relative_to(root).as_posix())
                except ValueError:
                    pass
    for value in system_build.get("user_include") or []:
        target = (root / str(value)).resolve()
        if target.exists():
            try:
                extras.add(target.relative_to(root).as_posix())
            except ValueError:
                pass

    def under_selected(rel: str) -> bool:
        target = (root / rel).resolve()
        for component_dir in selected.values():
            try:
                target.relative_to(component_dir)
                return True
            except ValueError:
                continue
        return False

    extras = {rel for rel in extras if not under_selected(rel)}
    return selected, extras


def _profile_layout(
    root: Path, system_path: Path, system: dict
) -> tuple[Path, Path]:
    meta = system.get("metadata") or {}
    name = str(meta.get("name") or system_path.parent.name)
    try:
        rel_dir = system_path.parent.resolve().relative_to(root)
    except ValueError:
        rel_dir = Path("profiles") / name
    if not rel_dir.parts or rel_dir.parts[0] != "profiles":
        rel_dir = Path("profiles") / name
    return rel_dir, rel_dir / system_path.name


def _archive_kind(output: Path) -> str | None:
    name = output.name.lower()
    if name.endswith(".tar.gz") or name.endswith(".tgz"):
        return "tar.gz"
    if name.endswith(".tar"):
        return "tar"
    if name.endswith(".zip"):
        return "zip"
    return None


def _tar_add_files(archive: tarfile.TarFile, staging: Path,
                   files: list[Path], arcroot: str,
                   executable: set[Path] | None = None) -> None:
    for path in files:
        arcname = f"{arcroot}/{path.relative_to(staging).as_posix()}"
        info = archive.gettarinfo(str(path), arcname=arcname)
        info.mtime = 0
        info.mode = 0o755 if executable and path in executable else 0o644
        info.uid = 0
        info.gid = 0
        info.uname = ""
        info.gname = ""
        info.pax_headers = {}
        with path.open("rb") as handle:
            archive.addfile(info, handle)


def _write_archive(staging: Path, output: Path, arcroot: str, kind: str,
                   executable: set[Path] | None = None) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    if output.exists():
        output.unlink()
    files = sorted(
        p for p in staging.rglob("*") if p.is_file()
    )
    if kind == "tar.gz":
        with output.open("wb") as raw:
            with gzip.GzipFile(
                filename="", mode="wb", fileobj=raw, mtime=0, compresslevel=9
            ) as gz:
                with tarfile.open(
                    fileobj=gz, mode="w", format=tarfile.GNU_FORMAT
                ) as archive:
                    _tar_add_files(
                        archive, staging, files, arcroot, executable
                    )
        return
    if kind == "tar":
        with tarfile.open(output, "w", format=tarfile.GNU_FORMAT) as archive:
            _tar_add_files(archive, staging, files, arcroot, executable)
        return
    if kind == "zip":
        with zipfile.ZipFile(
            output, "w", zipfile.ZIP_DEFLATED, compresslevel=9
        ) as archive:
            for path in files:
                arcname = f"{arcroot}/{path.relative_to(staging).as_posix()}"
                info = zipfile.ZipInfo(arcname, date_time=(1980, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.create_system = 3
                mode = 0o100755 if executable and path in executable else 0o100644
                info.external_attr = mode << 16
                archive.writestr(info, path.read_bytes())
        return
    raise RuntimeError(f"unsupported package archive format: {kind}")


def _sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with Path(path).open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _write_checksum(path: Path) -> tuple[str, Path]:
    digest = _sha256_file(path)
    checksum_path = Path(str(path) + ".sha256")
    checksum_path.write_text(
        f"{digest}  {Path(path).name}\n", encoding="utf-8", newline="\n"
    )
    return digest, checksum_path


def _write_result_sidecar(output: Path, record: dict) -> dict:
    json_path = Path(str(output) + ".result.json")
    log_path = Path(str(output) + ".result.log")
    log_text = str(record.get("log") or "")
    doc = {
        key: value
        for key, value in record.items()
        if key != "log" and not key.startswith("_")
    }
    json_path.write_text(
        json.dumps(doc, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    log_path.write_text(log_text, encoding="utf-8", newline="\n")
    return {
        "json": str(json_path),
        "log": str(log_path),
        "ok": bool(record.get("ok")),
        "status": str(record.get("status") or ""),
        "summary": str(record.get("summary") or ""),
        "generated_at": str(record.get("generated_at") or ""),
        "checks": record.get("checks") or [],
        "preview_generated": bool(record.get("preview_generated")),
    }


def _maybe_generate_system_preview(
    system_path: Path,
    system: dict,
    verify_record: dict | None,
    *,
    force: bool = False,
) -> bool:
    if not verify_record or not screenshot_mod.previewable_system(system):
        return False
    verify_data = verify_record.get("_verify_data")
    if not isinstance(verify_data, dict) or not verify_data:
        return False
    profile_dir = Path(system_path).parent
    if not force and screenshot_mod.existing_profile_preview(profile_dir, system):
        return False
    target = screenshot_mod.capture_system_preview(
        Path(system_path),
        system,
        verify_data,
        verify_ok=bool(verify_record.get("ok")),
        force=force,
    )
    current_log = str(verify_record.get("log") or "").rstrip()
    if target is not None:
        verify_record["log"] = current_log + f"\nscreenshot: {target.name}\n"
        return True
    verify_record["log"] = (
        current_log + "\nscreenshot: skipped (Pillow not available)\n"
    )
    return False


def _verify_system_package(
    root: Path, system_path: Path, system: dict
) -> dict:
    from . import pipeline

    meta = system.get("metadata") or {}
    name = str(meta.get("name") or system_path.parent.name)
    version = str(meta.get("version") or "0.0.0")
    progress_lines: list[str] = []

    def progress(message: str) -> None:
        progress_lines.append(str(message))

    try:
        result = pipeline.run_profile(
            root,
            system_path,
            do_build=True,
            do_verify=True,
            progress=progress,
        )
    except Exception as exc:
        return {
            "schema": 1,
            "kind": "System",
            "name": name,
            "version": version,
            "ok": False,
            "status": "failed",
            "summary": str(exc),
            "generated_at": util.now_iso(),
            "checks": [],
            "log": "\n".join(progress_lines + [f"verify error: {exc}"]) + "\n",
            "_verify_data": {},
        }

    data = result.get("data") or {}
    stages = data.get("stages") or {}
    verify_env = stages.get("verify") or {}
    verify_data = verify_env.get("data") or {}
    error = result.get("error") or {}
    ok = bool(result.get("ok"))
    summary = (
        str(verify_data.get("summary") or "")
        or str(data.get("summary") or "")
        or str(error.get("message") or "")
    )
    checks = [
        {
            "id": str(check.get("id") or ""),
            "ok": bool(check.get("ok")),
            "message": str(check.get("message") or ""),
        }
        for check in (data.get("checks") or [])
        if isinstance(check, dict)
    ]
    log_lines = list(progress_lines)
    if summary:
        log_lines.append(summary)
    log_file = verify_data.get("log")
    if log_file and Path(str(log_file)).is_file():
        try:
            log_lines.append(Path(str(log_file)).read_text(encoding="utf-8"))
        except OSError:
            pass
    elif verify_data:
        for key in ("missing", "suites", "components"):
            if verify_data.get(key):
                log_lines.append(
                    f"{key}: "
                    + json.dumps(verify_data[key], ensure_ascii=False, indent=2)
                )
    if error.get("message"):
        log_lines.append("error: " + str(error["message"]))
    if not log_lines:
        log_lines.append("verify status: " + ("passed" if ok else "failed"))
    return {
        "schema": 1,
        "kind": "System",
        "name": name,
        "version": version,
        "ok": ok,
        "status": "passed" if ok else "failed",
        "summary": summary,
        "generated_at": util.now_iso(),
        "checks": checks,
        "log": "\n".join(log_lines).rstrip() + "\n",
        "_verify_data": verify_data,
    }


def _verify_component_package(
    root: Path, component_id: str, doc: dict
) -> dict:
    from . import host_tests

    name = str(doc.get("id") or component_id)
    version = str(doc.get("version") or "0.0.0")
    try:
        results = host_tests.run(root, name)
    except Exception as exc:
        return {
            "schema": 1,
            "kind": "Component",
            "name": name,
            "version": version,
            "ok": False,
            "status": "failed",
            "summary": str(exc),
            "generated_at": util.now_iso(),
            "checks": [],
            "log": f"test error: {exc}\n",
        }
    if not results:
        return {
            "schema": 1,
            "kind": "Component",
            "name": name,
            "version": version,
            "ok": True,
            "status": "skipped",
            "summary": "no host tests",
            "generated_at": util.now_iso(),
            "checks": [],
            "log": "no host tests declared in component.yml\n",
        }
    ok = all(bool(item.get("ok")) for item in results)
    passed = sum(1 for item in results if item.get("ok"))
    summary = f"host tests: {passed}/{len(results)}"
    checks = []
    log_lines = []
    for item in results:
        state = "ok" if item.get("ok") else "FAIL"
        test_id = str(item.get("id") or "")
        seconds = item.get("seconds", 0)
        checks.append(
            {
                "id": test_id,
                "ok": bool(item.get("ok")),
                "message": f"{state} {seconds}s",
            }
        )
        log_lines.append(
            f"{item.get('component')}/{test_id} {state} {seconds}s"
        )
        for key in ("error", "stdout", "stderr"):
            value = item.get(key)
            if value:
                log_lines.append(str(value).rstrip())
    return {
        "schema": 1,
        "kind": "Component",
        "name": name,
        "version": version,
        "ok": ok,
        "status": "passed" if ok else "failed",
        "summary": summary,
        "generated_at": util.now_iso(),
        "checks": checks,
        "log": "\n".join(log_lines).rstrip() + "\n",
    }


def default_output_path(root: Path, system_path: Path) -> Path:
    root = Path(root).resolve()
    system = util.load_yaml(Path(system_path))
    meta = system.get("metadata") or {}
    name = str(meta.get("name") or Path(system_path).parent.name)
    version = str(meta.get("version") or "0.0.0")
    return root / "hub" / f"{name}-{version}-src.tar.gz"


def _system_arch(root: Path, system: dict, plan: dict | None = None) -> str:
    platform_obj = (plan or {}).get("platform") or {}
    if not platform_obj and system.get("platform"):
        try:
            platform_obj = spec.load_platform(root, str(system["platform"]))
        except Exception:
            platform_obj = {}
    arch = str(platform_obj.get("arch") or "").strip()
    if arch:
        return arch
    family_ref = str(system.get("family") or "")
    if family_ref.split("@", 1)[0] == "wasm":
        return "wasm32"
    machine = platform.machine().lower()
    return {
        "amd64": "x86_64",
        "x64": "x86_64",
        "x86_64": "x86_64",
        "aarch64": "arm64",
        "arm64": "arm64",
        "armv7l": "arm",
        "i386": "x86",
        "i686": "x86",
    }.get(machine, machine or "unknown")


def default_binary_output_path(root: Path, system_path: Path) -> Path:
    root = Path(root).resolve()
    system = util.load_yaml(Path(system_path))
    meta = system.get("metadata") or {}
    name = str(meta.get("name") or Path(system_path).parent.name)
    version = str(meta.get("version") or "0.0.0")
    target = str(system.get("target") or "unknown")
    arch = _system_arch(root, system)
    return (
        root
        / "hub"
        / "binaries"
        / f"{name}-{version}-{target}-{arch}-bin.tar.gz"
    )


_BINARY_IGNORE_DIRS = {
    ".git",
    ".cache",
    "__pycache__",
    "build",
    "runs",
    "glue",
    "verify",
}
_BINARY_IGNORE_SUFFIXES = (
    ".log",
    ".tmp",
    ".pyc",
    ".o",
    ".obj",
    ".c",
    ".h",
)
_BINARY_IGNORE_NAMES = {
    "verify.json",
    "verify-image.json",
    "verify-system.json",
    "build.log",
}


def _binary_file_ignored(rel: Path) -> bool:
    parts = [part.lower() for part in rel.parts]
    if any(part in _BINARY_IGNORE_DIRS for part in parts[:-1]):
        return True
    name = parts[-1]
    if name in _BINARY_IGNORE_NAMES:
        return True
    if name.endswith((".result.json", ".result.log")):
        return True
    if name.endswith((".pyc", ".o", ".obj", ".tmp")):
        return True
    if any(name.endswith(suffix) for suffix in _BINARY_IGNORE_SUFFIXES):
        return True
    if name.endswith("-preview.png") or name.endswith("-preview.ppm"):
        return True
    return False


def _binary_executable(rel: Path) -> bool:
    name = rel.name.lower()
    return name in ("sim", "sim.exe") or rel.suffix.lower() in (".exe", ".sh")


def _copy_binary_artifact(
    artifact_kind: str,
    artifact_dir: Path,
    bundle_root: Path,
    manifest: dict,
) -> tuple[list[str], set[Path], str]:
    copied: list[str] = []
    executable: set[Path] = set()
    for src in sorted(artifact_dir.rglob("*")):
        if not src.is_file():
            continue
        try:
            rel = src.relative_to(artifact_dir)
        except ValueError:
            continue
        if _binary_file_ignored(rel):
            continue
        dest = bundle_root / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dest)
        copied.append(rel.as_posix())
        if _binary_executable(rel):
            executable.add(dest)
    if "manifest.yml" not in copied:
        manifest_src = artifact_dir / "manifest.yml"
        if manifest_src.is_file():
            shutil.copy2(manifest_src, bundle_root / "manifest.yml")
            copied.append("manifest.yml")
    entrypoint = ""
    if artifact_kind == "web":
        launcher = manifest.get("launcher") or {}
        entrypoint = str(
            launcher.get("entry")
            or launcher.get("path")
            or manifest.get("entrypoint")
            or "index.html"
        )
    elif artifact_kind == "sim":
        launcher = manifest.get("launcher") or {}
        entrypoint = str(launcher.get("binary") or launcher.get("path") or "")
        if not entrypoint:
            for entry in (manifest.get("components") or {}).values():
                if isinstance(entry, dict) and entry.get("binary"):
                    entrypoint = str(entry["binary"])
                    break
        if not entrypoint:
            for rel in copied:
                if Path(rel).name.lower() in ("sim", "sim.exe"):
                    entrypoint = rel
                    break
    else:
        entrypoint = str(
            manifest.get("run")
            or manifest.get("image")
            or manifest.get("binary")
            or "manifest.yml"
        )
    return sorted(copied), executable, entrypoint


def _split_component_ref(component_ref: str) -> tuple[str, str | None]:
    text = str(component_ref).strip()
    if "@" in text:
        component_id, version = text.split("@", 1)
        return component_id, version or None
    return text, None


def default_component_output_path(root: Path, component_ref: str) -> Path:
    root = Path(root).resolve()
    component_id, requested_version = _split_component_ref(component_ref)
    doc = spec.load_component(root, component_id)
    version = str(doc.get("version") or "0.0.0")
    if requested_version and version != requested_version:
        raise RuntimeError(
            f"component version mismatch: {doc.get('id')}@{requested_version}, "
            f"available {version}"
        )
    name = (
        component_id.replace("/", "-")
        if "/" in component_id
        else str(doc.get("id") or component_id)
    )
    return root / "hub" / f"{name}-{version}-src.tar.gz"


def package_component(
    root: Path,
    component_ref: str,
    output: Path,
    verify_run: bool = False,
) -> dict:
    root = Path(root).resolve()
    component_id, requested_version = _split_component_ref(component_ref)
    doc = spec.load_component(root, component_id)
    version = str(doc.get("version") or "0.0.0")
    if requested_version and version != requested_version:
        raise RuntimeError(
            f"component version mismatch: {doc.get('id')}@{requested_version}, "
            f"available {version}"
        )
    component_dir = spec.component_dir(root, component_id).resolve()
    try:
        component_rel = component_dir.relative_to(root)
    except ValueError as exc:
        raise RuntimeError(f"component is outside repository root: {component_dir}") from exc
    if (
        len(component_rel.parts) < 3
        or component_rel.parts[0] != "components"
        or not (component_dir / "component.yml").is_file()
    ):
        raise RuntimeError(f"invalid component directory: {component_dir}")

    output = Path(output)
    kind = _archive_kind(output)
    staging_parent: tempfile.TemporaryDirectory | None = None
    if kind:
        staging_parent = tempfile.TemporaryDirectory(prefix="osa-package-")
        arcroot = output.name
        for suffix in (".tar.gz", ".tgz", ".tar", ".zip"):
            if arcroot.lower().endswith(suffix):
                arcroot = arcroot[: -len(suffix)]
                break
        bundle_root = Path(staging_parent.name) / arcroot
        bundle_root.mkdir(parents=True, exist_ok=True)
    else:
        output = output.resolve()
        if output.exists():
            if not output.is_dir():
                raise RuntimeError(f"package output exists and is not a directory: {output}")
            if any(output.iterdir()):
                raise RuntimeError(f"package output directory is not empty: {output}")
        else:
            output.mkdir(parents=True, exist_ok=True)
        bundle_root = output

    digest = ""
    checksum_path = None
    try:
        _copy_path(component_dir, bundle_root / component_rel)
        file_count = sum(1 for p in bundle_root.rglob("*") if p.is_file())
        if kind:
            _write_archive(bundle_root, output, arcroot, kind)
            digest, checksum_path = _write_checksum(output)
        package_path = output.resolve()
    except Exception:
        if kind and output.exists():
            try:
                output.unlink()
            except OSError:
                pass
        raise
    finally:
        if staging_parent is not None:
            staging_parent.cleanup()

    cid = str(doc.get("id") or component_dir.name)
    targets = [str(item) for item in doc.get("targets") or []]
    fmt = kind or "directory"
    component_posix = component_rel.as_posix()
    rebuild = (
        f"osa install {cid}@{version} (with {output.name} in hub/)"
        if kind
        else f"install by copying {component_posix} or packaging it into hub/"
    )
    verify_meta = None
    if verify_run:
        verify_record = _verify_component_package(root, component_id, doc)
        verify_meta = _write_result_sidecar(package_path, verify_record)
    return {
        "summary": (
            f"packaged component {cid}@{version} -> {package_path} "
            f"({file_count} files)\nrebuild: {rebuild}"
        ),
        "package": str(package_path),
        "format": fmt,
        "kind": "Component",
        "component": cid,
        "id": cid,
        "version": version,
        "description": doc.get("description") or "",
        "language": doc.get("language") or "",
        "role": doc.get("role") or "",
        "component_ref": component_id,
        "targets": targets,
        "provides": [str(item) for item in doc.get("provides") or []],
        "requires": [str(item) for item in doc.get("requires") or []],
        "component_path": component_posix,
        "file_count": file_count,
        "sha256": digest or None,
        "checksum_file": str(checksum_path) if checksum_path else None,
        "rebuild": rebuild,
        "verify": verify_meta,
    }


def _package_system_binary(
    root: Path,
    system_path: Path,
    output: Path,
    verify_run: bool = False,
    screenshot: bool = False,
) -> dict:
    root = Path(root).resolve()
    system_path = Path(system_path).resolve()
    output = Path(output)
    if not system_path.is_file():
        raise RuntimeError(f"system profile not found: {system_path}")
    system = util.load_yaml(system_path)
    meta = system.get("metadata") or {}
    name = str(meta.get("name") or system_path.parent.name)
    version = str(meta.get("version") or "0.0.0")
    target = str(system.get("target") or "unknown")

    result = compose.compose(
        root, system_path, do_build=True, persist=True
    )
    if not result.get("ok"):
        error = result.get("error") or {}
        raise RuntimeError(
            "cannot build binary package: "
            + str(error.get("message") or "compose/build failed")
        )
    data = result.get("data") or {}
    plan = data.get("plan") or {}
    build = data.get("build") or {}
    if not isinstance(build, dict) or not build.get("ok"):
        raise RuntimeError("cannot build binary package: build failed")
    if build.get("image_dir"):
        artifact_dir = Path(str(build["image_dir"])).resolve()
        artifact_kind = "image"
    elif build.get("sim_dir"):
        artifact_dir = Path(str(build["sim_dir"])).resolve()
        artifact_kind = "sim"
    else:
        raise RuntimeError("build produced no image or sim artifact")
    if not artifact_dir.is_dir():
        raise RuntimeError(f"build artifact directory not found: {artifact_dir}")

    manifest_path = artifact_dir / "manifest.yml"
    artifact_manifest = (
        util.load_yaml(manifest_path) if manifest_path.is_file() else {}
    )
    launcher = artifact_manifest.get("launcher") or {}
    if (
        artifact_manifest.get("kind") == "WasmBundle"
        or launcher.get("kind") == "wasm-web"
    ):
        artifact_kind = "web"
    family_id = str(plan.get("family") or system.get("family") or "").split("@", 1)[0]
    toolchain_id = str(
        plan.get("toolchain") or system.get("toolchain") or ""
    ).split("@", 1)[0]
    platform_obj = plan.get("platform") or {}
    platform_id = str(
        system.get("platform")
        or platform_obj.get("id")
        or artifact_manifest.get("platform")
        or ""
    )
    arch = str(
        platform_obj.get("arch")
        or artifact_manifest.get("arch")
        or _system_arch(root, system, plan)
    )
    profile_rel, _ = _profile_layout(root, system_path, system)
    profile_posix = profile_rel.as_posix()

    verify_record = None
    preview_generated = False
    if verify_run:
        verify_record = _verify_system_package(root, system_path, system)
        preview_generated = _maybe_generate_system_preview(
            system_path, system, verify_record, force=screenshot
        )
        verify_record["preview_generated"] = preview_generated

    kind = _archive_kind(output)
    staging_parent: tempfile.TemporaryDirectory | None = None
    if kind:
        staging_parent = tempfile.TemporaryDirectory(prefix="osa-binary-")
        arcroot = output.name
        for suffix in (".tar.gz", ".tgz", ".tar", ".zip"):
            if arcroot.lower().endswith(suffix):
                arcroot = arcroot[: -len(suffix)]
                break
        bundle_root = Path(staging_parent.name) / arcroot
        bundle_root.mkdir(parents=True, exist_ok=True)
    else:
        output = output.resolve()
        if output.exists():
            if not output.is_dir():
                raise RuntimeError(
                    f"package output exists and is not a directory: {output}"
                )
            if any(output.iterdir()):
                raise RuntimeError(
                    f"package output directory is not empty: {output}"
                )
        else:
            output.mkdir(parents=True, exist_ok=True)
        bundle_root = output

    online_dir: Path | None = None
    if artifact_kind == "web":
        resolved_output = Path(output).resolve()
        if resolved_output.parent.name == "binaries":
            hub_root = resolved_output.parent.parent
            online_dir = hub_root / "online" / f"{name}-{version}"

    digest = ""
    checksum_path = None
    try:
        payload_files, executable, entrypoint = _copy_binary_artifact(
            artifact_kind, artifact_dir, bundle_root, artifact_manifest
        )
        online_rel = ""
        if online_dir is not None:
            online_rel = f"online/{name}-{version}/{entrypoint or 'index.html'}"
        if artifact_kind == "sim":
            run_hint = (
                f"{entrypoint} --interactive" if entrypoint else "./sim --interactive"
            )
        elif artifact_kind == "web":
            runner = str(launcher.get("runner") or "run.cjs")
            run_hint = (
                f"serve this directory over HTTP and open {entrypoint or 'index.html'}"
                f" (CLI verify: node {runner})"
            )
        else:
            run_hint = entrypoint or "manifest.yml"
        binary_doc = {
            "apiVersion": "osa/v0",
            "kind": "BinaryPackage",
            "system": name,
            "version": version,
            "description": meta.get("description") or "",
            "author": meta.get("author") or "",
            "license": meta.get("license") or "",
            "target": target,
            "arch": arch,
            "platform": platform_id,
            "family": family_id,
            "toolchain": toolchain_id,
            "artifact": artifact_kind,
            "entrypoint": entrypoint,
            "run": run_hint,
            "online": online_rel,
            "manifest": "manifest.yml",
            "profile": profile_posix,
            "source_path": (
                Path(profile_posix).parent.as_posix()
                if profile_posix
                else ""
            ),
            "files": payload_files,
        }
        util.save_yaml(bundle_root / "binary.yml", binary_doc)
        all_files = sorted([*payload_files, "binary.yml"])
        file_count = len(all_files)
        if kind:
            _write_archive(
                bundle_root, output, arcroot, kind, executable=executable
            )
            digest, checksum_path = _write_checksum(output)
            package_size = output.stat().st_size
        else:
            package_size = sum(
                p.stat().st_size
                for p in bundle_root.rglob("*")
                if p.is_file()
            )
        if online_dir is not None:
            if online_dir.exists():
                shutil.rmtree(online_dir)
            online_dir.parent.mkdir(parents=True, exist_ok=True)
            shutil.copytree(bundle_root, online_dir)
        package_path = output.resolve()
    except Exception:
        if kind and output.exists():
            try:
                output.unlink()
            except OSError:
                pass
        raise
    finally:
        if staging_parent is not None:
            staging_parent.cleanup()

    verify_meta = None
    if verify_run and verify_record is not None:
        verify_meta = _write_result_sidecar(package_path, verify_record)
    fmt = kind or "directory"
    return {
        "summary": (
            f"packaged binary {name}@{version} ({target}/{arch}) -> {package_path} "
            f"({file_count} files)\nrun: {run_hint}"
        ),
        "package": str(package_path),
        "binary": True,
        "format": fmt,
        "kind": "System",
        "system": name,
        "version": version,
        "target": target,
        "arch": arch,
        "platform": platform_id,
        "family": family_id,
        "toolchain": toolchain_id,
        "artifact": artifact_kind,
        "entrypoint": entrypoint,
        "run": run_hint,
        "online": online_rel,
        "profile": profile_posix,
        "source_path": (
            Path(profile_posix).parent.as_posix() if profile_posix else ""
        ),
        "files": all_files,
        "file_count": file_count,
        "size": package_size,
        "sha256": digest or None,
        "checksum_file": str(checksum_path) if checksum_path else None,
        "verify": verify_meta,
    }


def package_system(
    root: Path,
    system_path: Path,
    output: Path | None = None,
    verify_run: bool = False,
    screenshot: bool = False,
    binary: bool = False,
) -> dict:
    root = Path(root).resolve()
    system_path = Path(system_path).resolve()
    if binary:
        if output is None:
            output = default_binary_output_path(root, system_path)
        return _package_system_binary(
            root,
            system_path,
            Path(output),
            verify_run=verify_run,
            screenshot=screenshot,
        )
    if output is None:
        output = default_output_path(root, system_path)
    output = Path(output)
    if not system_path.is_file():
        raise RuntimeError(f"system profile not found: {system_path}")

    system = util.load_yaml(system_path)
    meta = system.get("metadata") or {}
    name = str(meta.get("name") or system_path.parent.name)
    version = str(meta.get("version") or "0.0.0")

    result = compose.compose(root, system_path, do_build=False, persist=False)
    if not result.get("ok"):
        error = result.get("error") or {}
        raise RuntimeError(
            "cannot package unresolved system: "
            + str(error.get("message") or "compose failed")
        )
    plan = (result.get("data") or {}).get("plan") or {}
    family_id = str(plan.get("family") or system.get("family") or "").split("@", 1)[0]
    toolchain_id = str(plan.get("toolchain") or system.get("toolchain") or "").split("@", 1)[0]
    family = spec.load_family(root, family_id)
    toolchain = spec.load_toolchain(root, toolchain_id)
    platform_id = system.get("platform") or (plan.get("platform") or {}).get("id")
    platform = spec.load_platform(root, str(platform_id)) if platform_id else None

    selected, extras = _collect_components(
        root, system, plan, family, platform
    )
    profile_dir_rel, profile_rel = _profile_layout(root, system_path, system)

    verify_record = None
    preview_generated = False
    if verify_run:
        verify_record = _verify_system_package(root, system_path, system)
        preview_generated = _maybe_generate_system_preview(
            system_path, system, verify_record, force=screenshot
        )
        verify_record["preview_generated"] = preview_generated

    kind = _archive_kind(output)
    staging_parent: tempfile.TemporaryDirectory | None = None
    if kind:
        staging_parent = tempfile.TemporaryDirectory(prefix="osa-package-")
        arcroot = output.name
        for suffix in (".tar.gz", ".tgz", ".tar", ".zip"):
            if arcroot.lower().endswith(suffix):
                arcroot = arcroot[: -len(suffix)]
                break
        bundle_root = Path(staging_parent.name) / arcroot
        bundle_root.mkdir(parents=True, exist_ok=True)
    else:
        output = output.resolve()
        if output.exists():
            if not output.is_dir():
                raise RuntimeError(f"package output exists and is not a directory: {output}")
            if any(output.iterdir()):
                raise RuntimeError(f"package output directory is not empty: {output}")
        else:
            output.mkdir(parents=True, exist_ok=True)
        bundle_root = output

    digest = ""
    checksum_path = None
    try:
        # Profile: copy the profile directory so relative files (README, etc.)
        # travel with system.yml.
        source_profile_dir = system_path.parent
        dest_profile_dir = bundle_root / profile_dir_rel
        dest_profile_dir.mkdir(parents=True, exist_ok=True)
        _copy_path(source_profile_dir, dest_profile_dir)
        if not (bundle_root / profile_rel).is_file():
            _copy_path(system_path, bundle_root / profile_rel)

        for rel in sorted(selected):
            _copy_path(root / rel, bundle_root / rel)
        for rel in sorted(extras):
            _copy_path(root / rel, bundle_root / rel)

        # Contracts and metadata required by compose/planners/builders.
        for rel in ("contracts", "system/shared"):
            src = root / rel
            if src.is_dir():
                _copy_path(src, bundle_root / rel)
        family_rel = Path("system/families") / family_id
        if (root / family_rel).is_dir():
            _copy_path(root / family_rel, bundle_root / family_rel)
        if platform_id:
            platform_rel = Path("system/platforms") / str(platform_id)
            if (root / platform_rel).is_dir():
                _copy_path(root / platform_rel, bundle_root / platform_rel)
        toolchain_rel = Path("toolchains") / toolchain_id
        if (root / toolchain_rel).is_dir():
            _copy_path(root / toolchain_rel, bundle_root / toolchain_rel)

        file_count = sum(1 for p in bundle_root.rglob("*") if p.is_file())
        if kind:
            _write_archive(bundle_root, output, arcroot, kind)
            digest, checksum_path = _write_checksum(output)
        package_path = output.resolve()
    except Exception:
        if kind and output.exists():
            try:
                output.unlink()
            except OSError:
                pass
        raise
    finally:
        if staging_parent is not None:
            staging_parent.cleanup()

    component_ids = []
    for rel in sorted(selected):
        parts = Path(rel).parts
        component_ids.append("/".join(parts[1:]) if parts and parts[0] == "components"
                              else rel)

    fmt = kind or "directory"
    profile_posix = profile_rel.as_posix()
    if kind:
        rebuild = f"extract {package_path} then: osa build --system {profile_posix}"
    else:
        rebuild = f"osa build --system {profile_posix} (run inside {package_path})"
    verify_meta = None
    if verify_run and verify_record is not None:
        verify_meta = _write_result_sidecar(package_path, verify_record)
    return {
        "summary": (
            f"packaged {name}@{version} -> {package_path} "
            f"({len(component_ids)} components, {file_count} files)\n"
            f"rebuild: {rebuild}"
        ),
        "package": str(package_path),
        "format": fmt,
        "system": name,
        "version": version,
        "target": system.get("target"),
        "family": family_id,
        "toolchain": toolchain_id,
        "platform": platform_id,
        "profile": profile_posix,
        "components": sorted(component_ids),
        "component_count": len(component_ids),
        "file_count": file_count,
        "sha256": digest or None,
        "checksum_file": str(checksum_path) if checksum_path else None,
        "rebuild": rebuild,
        "verify": verify_meta,
    }


def package_all(
    root: Path,
    kind: str = "all",
    output_dir: Path | None = None,
    verify_run: bool = False,
    screenshot: bool = False,
    binary: bool = False,
) -> dict:
    root = Path(root).resolve()
    hub_dir = Path(output_dir).resolve() if output_dir else root / "hub"
    if kind not in ("all", "system", "component"):
        raise RuntimeError("package --kind must be system, component, or all")
    if binary and kind == "component":
        raise RuntimeError("--binary is only supported for system packages")
    results: list[dict] = []
    errors: list[dict] = []
    verify_failed: list[dict] = []
    binary_dir = hub_dir / "binaries"
    if kind in ("all", "system"):
        for system_path in sorted((root / "profiles").glob("*/system.yml")):
            try:
                if binary:
                    output = (
                        binary_dir
                        / default_binary_output_path(root, system_path).name
                    )
                else:
                    output = hub_dir / default_output_path(root, system_path).name
                item = package_system(
                    root,
                    system_path,
                    output,
                    verify_run=verify_run,
                    screenshot=screenshot,
                    binary=binary,
                )
                item["kind"] = "System"
                results.append(item)
                verify = item.get("verify")
                if (
                    verify
                    and not verify.get("ok")
                    and verify.get("status") != "skipped"
                ):
                    verify_failed.append({
                        "kind": "System",
                        "path": str(system_path),
                        "summary": verify.get("summary") or "",
                    })
            except Exception as exc:
                errors.append({
                    "kind": "System",
                    "path": str(system_path),
                    "error": str(exc),
                })
    if kind in ("all", "component") and not binary:
        base = root / "components"
        for component_dir in spec.component_dirs(root):
            try:
                rel = component_dir.relative_to(base).as_posix()
                output = hub_dir / default_component_output_path(root, rel).name
                item = package_component(root, rel, output, verify_run=verify_run)
                results.append(item)
                verify = item.get("verify")
                if (
                    verify
                    and not verify.get("ok")
                    and verify.get("status") != "skipped"
                ):
                    verify_failed.append({
                        "kind": "Component",
                        "path": str(component_dir),
                        "summary": verify.get("summary") or "",
                    })
            except Exception as exc:
                errors.append({
                    "kind": "Component",
                    "path": str(component_dir),
                    "error": str(exc),
                })
    what = "binary package(s)" if binary else "package(s)"
    summary = f"packaged {len(results)} {what}"
    summary += f" into {binary_dir}" if binary else f" into {hub_dir}"
    if errors:
        summary += f", {len(errors)} failed"
    if verify_run:
        summary += (
            f", verify failed {len(verify_failed)}"
            if verify_failed
            else ", verify ok"
        )
    return {
        "summary": summary,
        "kind": kind,
        "binary": binary,
        "packages": results,
        "count": len(results),
        "errors": errors,
        "verify_failed": verify_failed,
        "ok": not errors and not verify_failed,
    }
