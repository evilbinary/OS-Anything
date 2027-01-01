# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2027-01-01

from __future__ import annotations

import copy
import os
import shutil
import struct
import subprocess
from pathlib import Path

from . import firmware_image

FDT_MAGIC = 0xD00DFEED
FDT_BEGIN_NODE = 1
FDT_END_NODE = 2
FDT_PROP = 3
FDT_NOP = 4
FDT_END = 9

GUEST_MEM_BASE = 0x40200000
GUEST_MEM_SIZE = 0x3FE00000
GUEST_INITRD_ADDR = 0x44000000
DEFAULT_BOOTARGS = (
    "console=ttyAMA0 earlycon=pl011,0x09000000 rdinit=/init loglevel=7"
)


def _align4(value: int) -> int:
    return (value + 3) & ~3


def _parse_fdt(data: bytes) -> tuple[list[int], dict, list[tuple[int, int]]]:
    header = list(struct.unpack_from(">10I", data, 0))
    if header[0] != FDT_MAGIC:
        raise ValueError("invalid FDT magic")
    totalsize = header[1]
    off_struct = header[2]
    off_strings = header[3]
    off_rsvmap = header[4]
    size_strings = header[8]
    size_struct = header[9]
    if totalsize > len(data):
        raise ValueError("truncated FDT")

    def read_string(offset: int) -> str:
        start = off_strings + offset
        end = data.find(b"\0", start)
        if end < 0:
            end = off_strings + size_strings
        return data[start:end].decode("utf-8", errors="replace")

    rsvmap: list[tuple[int, int]] = []
    pos = off_rsvmap
    while pos + 16 <= len(data):
        addr, size = struct.unpack_from(">QQ", data, pos)
        pos += 16
        if addr == 0 and size == 0:
            break
        rsvmap.append((addr, size))

    root = None
    stack: list[dict] = []
    pos = off_struct
    end = off_struct + size_struct
    while pos + 4 <= end:
        token = struct.unpack_from(">I", data, pos)[0]
        pos += 4
        if token == FDT_BEGIN_NODE:
            nul = data.find(b"\0", pos)
            if nul < 0:
                raise ValueError("bad FDT node name")
            name = data[pos:nul].decode("utf-8", errors="replace")
            pos += _align4(nul - pos + 1)
            node = {"name": name, "props": [], "children": []}
            if stack:
                stack[-1]["children"].append(node)
            else:
                root = node
            stack.append(node)
        elif token == FDT_END_NODE:
            if stack:
                stack.pop()
        elif token == FDT_PROP:
            if pos + 8 > end:
                break
            length, nameoff = struct.unpack_from(">II", data, pos)
            pos += 8
            name = read_string(nameoff)
            value = data[pos:pos + length]
            pos += _align4(length)
            stack[-1]["props"].append([name, value])
        elif token == FDT_NOP:
            continue
        elif token == FDT_END:
            break
        else:
            break
    if root is None:
        raise ValueError("empty FDT")
    return header, root, rsvmap


def _serialize_fdt(header: list[int], root: dict, rsvmap: list[tuple[int, int]]) -> bytes:
    strings: list[str] = []
    string_offsets: dict[str, int] = {}

    def string_offset(name: str) -> int:
        if name not in string_offsets:
            string_offsets[name] = sum(len(s) + 1 for s in strings)
            strings.append(name)
        return string_offsets[name]

    blob = bytearray()

    def emit(node: dict) -> None:
        blob.extend(struct.pack(">I", FDT_BEGIN_NODE))
        name_b = node["name"].encode() + b"\0"
        blob.extend(name_b)
        blob.extend(b"\0" * ((4 - len(blob) % 4) % 4))
        for name, value in node["props"]:
            blob.extend(struct.pack(">III", FDT_PROP, len(value), string_offset(name)))
            blob.extend(value)
            blob.extend(b"\0" * ((4 - len(blob) % 4) % 4))
        for child in node["children"]:
            emit(child)
        blob.extend(struct.pack(">I", FDT_END_NODE))

    emit(root)
    blob.extend(struct.pack(">I", FDT_END))
    strings_blob = b"".join(s.encode() + b"\0" for s in strings)

    off_rsvmap = 40
    rsv_blob = b"".join(struct.pack(">QQ", a, s) for a, s in rsvmap) + struct.pack(">QQ", 0, 0)
    off_struct = _align4(off_rsvmap + len(rsv_blob))
    pad = b"\0" * (off_struct - (off_rsvmap + len(rsv_blob)))
    off_strings = off_struct + len(blob)
    total = off_strings + len(strings_blob)
    new_header = struct.pack(
        ">10I",
        FDT_MAGIC,
        total,
        off_struct,
        off_strings,
        off_rsvmap,
        header[5],
        header[6],
        header[7],
        len(strings_blob),
        len(blob),
    )
    return new_header + rsv_blob + pad + bytes(blob) + strings_blob


def _set_prop(node: dict, name: str, value: bytes) -> None:
    for prop in node["props"]:
        if prop[0] == name:
            prop[1] = value
            return
    node["props"].append([name, value])


def _patch_guest_dtb(raw: bytes, initrd_size: int, bootargs: str) -> bytes:
    header, root, rsvmap = _parse_fdt(raw)
    kept_children = []
    for child in root["children"]:
        name = child["name"]
        if name == "memory" or name.startswith("memory@"):
            child["name"] = "memory@%x" % GUEST_MEM_BASE
            reg = struct.pack(">QQ", GUEST_MEM_BASE, GUEST_MEM_SIZE)
            _set_prop(child, "reg", reg)
        elif name == "chosen":
            _set_prop(child, "bootargs", bootargs.encode() + b"\0")
            _set_prop(
                child,
                "linux,initrd-start",
                struct.pack(">Q", GUEST_INITRD_ADDR),
            )
            _set_prop(
                child,
                "linux,initrd-end",
                struct.pack(">Q", GUEST_INITRD_ADDR + initrd_size),
            )
        elif name == "psci":
            _set_prop(child, "method", b"hvc\0")
        elif name.startswith("pcie") or name.startswith("pci@"):
            # Stage-2 currently maps only the low 1 GiB MMIO window; skip
            # the virt PCIe host whose ECAM lives at 0x4010000000.
            continue
        kept_children.append(child)
    root["children"] = kept_children
    return _serialize_fdt(header, root, rsvmap)


def _guest_candidates(root: Path, system: dict, name: str) -> list[Path]:
    candidates: list[Path] = []
    env_name = "OSA_HYPERVISOR_LINUX_IMAGE" if name == "Image" else "OSA_HYPERVISOR_INITRD"
    env_value = os.environ.get(env_name)
    if env_value:
        candidates.append(Path(env_value))
    profile_dir = root / "profiles" / str(
        (system.get("metadata") or {}).get("name") or ""
    )
    candidates.append(profile_dir / "guest" / name)
    candidates.append(root / ".cache" / "guests" / "arm64" / name)
    return candidates


def _find_guest(root: Path, system: dict, name: str) -> Path | None:
    for candidate in _guest_candidates(root, system, name):
        path = candidate if candidate.is_absolute() else root / candidate
        if path.is_file():
            return path.resolve()
    return None


def _rewrite_dir_placeholder(path: Path, replacement: str) -> None:
    if not path.is_file():
        return
    text = path.read_text(encoding="utf-8")
    if "@DIR@" not in text:
        return
    path.write_text(text.replace("@DIR@", replacement), encoding="utf-8")


def _quote_script_args(path: Path, args: list[str], shell: bool) -> None:
    if not path.is_file():
        return
    text = path.read_text(encoding="utf-8")
    for arg in args:
        if " " not in arg or arg not in text:
            continue
        if shell:
            quoted = "'" + arg.replace("'", "'\\''") + "'"
        else:
            quoted = '"' + arg.replace('"', '""') + '"'
        text = text.replace(arg, quoted)
    path.write_text(text, encoding="utf-8")


def _generate_guest_dtb(
    qemu: str, guest_dir: Path, initrd_size: int, bootargs: str, cpu: str
) -> None:
    raw_path = guest_dir / "guest.dtb.raw"
    if raw_path.exists():
        raw_path.unlink()
    cmd = [
        qemu,
        "-M",
        "virt,virtualization=on,gic-version=3,dumpdtb=" + str(raw_path),
        "-cpu",
        cpu,
        "-m",
        "1G",
        "-smp",
        "1",
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=30)
    if proc.returncode != 0 or not raw_path.is_file():
        raise RuntimeError(
            "failed to dump guest DTB: " + (proc.stderr or proc.stdout).strip()
        )
    raw = raw_path.read_bytes()
    raw_path.unlink(missing_ok=True)
    total = struct.unpack_from(">I", raw, 4)[0]
    dtb = _patch_guest_dtb(raw[:total], initrd_size, bootargs)
    (guest_dir / "guest.dtb").write_bytes(dtb)


def _prepare_guest(
    root: Path, system: dict, image_dir: Path, qemu: str | None
) -> tuple[bool, str]:
    image = _find_guest(root, system, "Image")
    initrd = _find_guest(root, system, "initramfs.cpio.gz")
    if image is None or initrd is None:
        missing = []
        if image is None:
            missing.append("Linux Image")
        if initrd is None:
            missing.append("initramfs.cpio.gz")
        return False, (
            "missing guest asset(s): "
            + ", ".join(missing)
            + "; set OSA_HYPERVISOR_LINUX_IMAGE / OSA_HYPERVISOR_INITRD "
            "or place them under profiles/<system>/guest/ "
            "or .cache/guests/arm64/"
        )
    if not qemu:
        return False, "QEMU executable path is missing from build manifest"

    guest_dir = image_dir / "guest"
    guest_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(image, guest_dir / "Image")
    shutil.copyfile(initrd, guest_dir / "initramfs.cpio.gz")
    initrd_size = (guest_dir / "initramfs.cpio.gz").stat().st_size
    bootargs = DEFAULT_BOOTARGS
    run_cfg = system.get("run") or {}
    if run_cfg.get("bootargs"):
        bootargs = str(run_cfg["bootargs"])
    cpu = str(run_cfg.get("cpu") or "max")
    try:
        _generate_guest_dtb(qemu, guest_dir, initrd_size, bootargs, cpu)
    except Exception as exc:  # noqa: BLE001
        return False, f"failed to prepare guest DTB: {exc}"
    return True, ""


def build(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str = "default",
    progress=None,
    jobs: int | None = None,
) -> dict:
    """Hypervisor VM image adapter.

    Reuses firmware-image for compilation/linking/QEMU script generation, then
    stages the external Linux guest assets, generates the guest DTB, and
    resolves @DIR@ placeholders.
    """
    root = Path(root)
    out_dir = Path(out_dir)
    family_for_build = copy.deepcopy(family)
    build_cfg = family_for_build.setdefault("build", {})
    boot_id = str(build_cfg.get("boot") or family_for_build.get("boot") or "boot-hypervisor-arm64")
    build_cfg["kind"] = "firmware-image"
    build_cfg["boot"] = boot_id
    build_cfg["topology"] = "combined"
    build_cfg["binding"] = "direct"
    build_cfg["delivery"] = "firmware"
    family_for_build["boot"] = boot_id

    result = firmware_image.build(
        root,
        family_for_build,
        system,
        plan,
        toolchain,
        out_dir,
        implementation_name=implementation_name,
        progress=progress,
        jobs=jobs,
    )
    if not result.get("ok"):
        return result

    manifest = result.get("manifest") or {}
    image_dir = Path(result.get("image_dir") or (out_dir / "image"))
    ok, message = _prepare_guest(root, system, image_dir, manifest.get("qemu"))
    if not ok:
        return {
            "ok": False,
            "built": result.get("built", 0),
            "skipped": result.get("skipped", 0),
            "errors": [message],
            "manifest": manifest,
            "manifest_path": result.get("manifest_path"),
            "image_dir": str(image_dir),
            "launcher": None,
        }

    abs_dir = image_dir.resolve().as_posix().rstrip("/") + "/"
    for key in ("run_config",):
        cfg = manifest.get(key)
        if isinstance(cfg, dict):
            extra = cfg.get("extra_args") or []
            cfg["extra_args"] = [
                str(item).replace("@DIR@", abs_dir) for item in extra
            ]
    run_configs = manifest.get("run_configs")
    if isinstance(run_configs, dict):
        for cfg in run_configs.values():
            if not isinstance(cfg, dict):
                continue
            extra = cfg.get("extra_args") or []
            cfg["extra_args"] = [
                str(item).replace("@DIR@", abs_dir) for item in extra
            ]
    manifest_path = Path(result.get("manifest_path") or (image_dir / "manifest.yml"))
    if manifest:
        from .. import util

        util.save_yaml(manifest_path, manifest)
        result["manifest"] = manifest

    raw_extra_args = [
        str(item)
        for item in ((system.get("run") or {}).get("extra_args") or [])
    ]
    for script in image_dir.glob("run-qemu*.sh"):
        _quote_script_args(script, raw_extra_args, shell=True)
        _rewrite_dir_placeholder(script, "$DIR")
    for script in image_dir.glob("run-qemu*.cmd"):
        _quote_script_args(script, raw_extra_args, shell=False)
        _rewrite_dir_placeholder(script, "%~dp0")
    return result
