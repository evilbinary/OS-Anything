# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import hashlib
import json
import os
import shutil
import struct
import subprocess
import zlib
from collections.abc import Callable
from pathlib import Path

from .. import assembly, binding_plan, builder, codegen_c, compile_pool, image_config, run_config as run_config_mod, spec, util
from ..uboot_script import make_script_image
from ..ext2_image import (
    BLOCK_SIZE as EXT2_BLOCK_SIZE,
    BLOCKS as EXT2_BLOCKS,
    format_disk as format_ext2,
    install_file as install_ext2_file,
    is_formatted as ext2_is_formatted,
)
from ..fat32_image import (
    SECTOR as FAT32_SECTOR,
    TOTAL_SECTORS as FAT32_TOTAL_SECTORS,
    format_disk as format_fat32,
    install_file as install_fat32_file,
    is_formatted as fat32_is_formatted,
)
from ..oafs2_image import (
    BASE_LBA as OAFS2_BASE_LBA,
    DATA_START_LBA as OAFS2_DATA_START_LBA,
    ROOT_DIR_BLOCKS as OAFS2_ROOT_DIR_BLOCKS,
    format_disk as format_oafs2,
    format_disk_sources as format_oafs2_sources,
    is_formatted as oafs2_is_formatted,
)
from .stub import not_implemented

USER_CFLAGS = [
    "-D_POSIX_C_SOURCE=200809L",
    "-D_XOPEN_SOURCE=700",
    "-DVIRTIO_MMIO_BASE=0x48600000UL",
    "-DOA_BLOCK_OPS_ONLY",
    "-DOA_DISPLAY_OPS_ONLY",
    "-DOA_GPIO_OPS_ONLY",
    "-DOA_FAN_OPS_ONLY",
    "-DOA_GPU_OPS_ONLY",
    "-DOA_AUDIO_OPS_ONLY",
    "-DOA_BLUETOOTH_OPS_ONLY",
    "-DOA_CAMERA_OPS_ONLY",
    "-DOA_POWER_OPS_ONLY",
    "-DOA_USER_MODE",
]

USER_CXXFLAGS = [
    "-std=c++17",
    "-fno-exceptions",
    "-fno-rtti",
    "-fno-use-cxa-atexit",
    "-fno-threadsafe-statics",
    "-D_LIBCPP_HAS_MUSL_LIBC",
    "-D_LIBCPP_HAS_NO_LIBRARY_ALIGNED_ALLOCATION",
    "-D_LIBCPP_HAS_NO_THREADS",
    "-D_LIBCPP_HAS_NO_MONOTONIC_CLOCK",
    "-D_LIBCXXABI_HAS_NO_THREADS",
    "-D_LIBCPP_HAS_NO_VENDOR_AVAILABILITY_ANNOTATIONS",
]

CFLAGS = [
    "--target=aarch64-none-elf",
    "-march=armv8-a",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-mgeneral-regs-only",
    "-fno-asynchronous-unwind-tables",
    "-O2",
]

CFLAGS_ARM = [
    "--target=arm-none-eabi",
    "-march=armv5te",
    "-marm",
    "-mfloat-abi=soft",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-asynchronous-unwind-tables",
    "-mno-unaligned-access",
    "-O2",
]

CFLAGS_ARM_V7A = [
    "--target=arm-none-eabi",
    "-march=armv7-a",
    "-marm",
    "-mfloat-abi=soft",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-asynchronous-unwind-tables",
    "-mno-unaligned-access",
    "-O2",
]

CFLAGS_RISCV64 = [
    "--target=riscv64-none-elf",
    "-march=rv64gc",
    "-mabi=lp64",
    "-mcmodel=medany",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-asynchronous-unwind-tables",
    "-O2",
]

CFLAGS_X86_64 = [
    "--target=x86_64-none-elf",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-mno-red-zone",
    "-mno-stack-arg-probe",
    "-fno-asynchronous-unwind-tables",
    "-O2",
]

CFLAGS_X86 = [
    "--target=i386-none-elf",
    "-march=i686",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-asynchronous-unwind-tables",
    "-mno-sse",
    "-mno-mmx",
    "-mno-80387",
    "-O2",
]

# Espressif GCC cross toolchains (ESP32 Xtensa / ESP32-C3 RV32IMC).
CFLAGS_XTENSA = [
    "-mabi=call0",
    "-mlongcalls",
    "-mtext-section-literals",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-asynchronous-unwind-tables",
    "-O2",
]

CFLAGS_RISCV32 = [
    "-march=rv32imc_zicsr_zifencei",
    "-mabi=ilp32",
    "-mcmodel=medany",
    "-msmall-data-limit=0",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-asynchronous-unwind-tables",
    "-O2",
]

CFLAGS_USER = CFLAGS + USER_CFLAGS

OPT_LEVELS = ("0", "1", "2", "3")


EXTRA_BIN = [
    Path(r"E:\soft\msys2\ucrt64\bin"),
    Path(r"C:\msys64\ucrt64\bin"),
    Path(r"E:\soft\msys2\mingw64\bin"),
    Path(r"C:\msys64\mingw64\bin"),
]

_ESPRESSIF_BIN_CACHE: list[Path] | None = None


def _espressif_bin_dirs() -> list[Path]:
    """Discover Espressif IDF toolchain/QEMU bin directories."""
    global _ESPRESSIF_BIN_CACHE
    if _ESPRESSIF_BIN_CACHE is not None:
        return _ESPRESSIF_BIN_CACHE
    roots: list[Path] = []
    env_root = os.environ.get("IDF_TOOLS_PATH")
    if env_root:
        roots.append(Path(env_root) / "tools")
        roots.append(Path(env_root))
    base = Path(r"D:\soft\.espressif")
    roots.append(base / "tools")
    roots.append(base)
    if base.is_dir():
        for nested in sorted(base.glob("*/tools")) + sorted(base.glob("*/*/tools")):
            roots.append(nested)
    roots.append(Path.home() / ".espressif" / "tools")
    seen: set[Path] = set()
    dirs: list[Path] = []
    for root in roots:
        if not root.is_dir():
            continue
        try:
            candidates = (
                list(root.glob("*/*/*/bin"))
                + list(root.glob("*/*/bin"))
                + list(root.glob("tools/*/*/*/bin"))
                + list(root.glob("tools/*/*/bin"))
            )
        except OSError:
            candidates = []
        for candidate in sorted(candidates):
            resolved = candidate.resolve()
            if resolved in seen or not candidate.is_dir():
                continue
            seen.add(resolved)
            dirs.append(candidate)
    _ESPRESSIF_BIN_CACHE = dirs
    return dirs


def _tool_search_dirs() -> list[Path]:
    dirs = list(EXTRA_BIN)
    dirs.extend(_espressif_bin_dirs())
    return dirs


def _split_ref(ref: str) -> str:
    return ref.split("@", 1)[0].rstrip("/").rsplit("/", 1)[-1]


def _symbol_name(text: str) -> str:
    return "".join(ch if ch.isalnum() else "_" for ch in text)


def _which(env: dict, name: str, dirs: list[Path] | None = None) -> str | None:
    if dirs is not None:
        for directory in dirs:
            for candidate in (directory / name, directory / f"{name}.exe"):
                if candidate.is_file():
                    return str(candidate)
        return shutil.which(name, path=env.get("PATH", ""))
    found = shutil.which(name, path=env.get("PATH", ""))
    if found:
        return found
    for directory in _tool_search_dirs():
        for candidate in (directory / name, directory / f"{name}.exe"):
            if candidate.is_file():
                return str(candidate)
    return None


def _find_cross_gcc(env: dict, arch: str) -> str | None:
    names = {
        "xtensa": ("xtensa-esp32-elf-gcc", "xtensa-esp-elf-gcc"),
        "riscv32": ("riscv32-esp-elf-gcc", "riscv32-esp32c3-elf-gcc"),
    }.get(arch, ())
    for name in names:
        found = _which(env, name, _espressif_bin_dirs())
        if found:
            return found
    for name in names:
        found = _which(env, name)
        if found:
            return found
    return None


def _gcc_prefix(compiler: str) -> str:
    name = Path(compiler).name
    if name.lower().endswith(".exe"):
        name = name[:-4]
    if name.endswith("gcc"):
        return name[:-3]
    return name + "-"


def _with_response_file(command: list[str], rsp_path: Path) -> list[str]:
    if sum(len(str(arg)) + 1 for arg in command) <= 20000:
        return command
    prefix = 1
    if len(command) > 2 and command[1] == "-flavor":
        prefix = 3
    lines = []
    for arg in command[prefix:]:
        text = str(arg)
        lines.append('"' + text.replace('"', '\\"') + '"' if " " in text else text)
    util.write_text_if_changed(rsp_path, "\n".join(lines) + "\n")
    return [*command[:prefix], "@" + str(rsp_path)]


def _find_arm_libgcc(env: dict) -> str | None:
    """Locate ARM EABI compiler helpers (__aeabi_uldivmod, ...)."""
    gcc = _which(env, "arm-none-eabi-gcc")
    if not gcc:
        return None
    try:
        proc = subprocess.run(
            [gcc, "-print-libgcc-file-name"],
            cwd=Path.cwd(),
            capture_output=True,
            text=True,
            env=env,
        )
    except OSError:
        return None
    candidate = proc.stdout.strip()
    if proc.returncode == 0 and candidate and Path(candidate).is_file():
        return candidate
    return None


def _find_clang_builtins(env: dict, clang: str | None,
                         arch: str) -> str | None:
    """Locate compiler-rt builtins when no cross libgcc is installed.

    Clang desktop installations often carry only the host builtins, while
    Android NDK ships bare-metal/Android archives that are also usable as
    pure compiler helper libraries (division/modulo, atomics, ...).
    """
    if not clang:
        return None
    if arch == "arm64":
        arch = "aarch64"
    targets = {
        "arm": "arm-none-eabi",
        "aarch64": "aarch64-none-elf",
        "x86": "i386-none-elf",
        "x86_64": "x86_64-none-elf",
        "riscv64": "riscv64-none-elf",
        "riscv32": "riscv32-none-elf",
    }
    target = targets.get(arch)
    if not target:
        return None
    try:
        proc = subprocess.run(
            [clang, f"--target={target}", "--rtlib=compiler-rt",
             "--print-libgcc-file-name"],
            cwd=Path.cwd(),
            capture_output=True,
            text=True,
            env=env,
        )
        candidate = proc.stdout.strip()
        if proc.returncode == 0 and candidate and Path(candidate).is_file():
            return candidate
    except OSError:
        pass

    patterns = {
        "arm": (
            "linux/libclang_rt.builtins-arm-android.a",
            "arm-unknown-linux-musleabihf/libclang_rt.builtins.a",
        ),
        "aarch64": (
            "linux/libclang_rt.builtins-aarch64-android.a",
            "aarch64-unknown-linux-musl/libclang_rt.builtins.a",
        ),
        "x86": (
            "linux/libclang_rt.builtins-i686-android.a",
            "i686-unknown-linux-musl/libclang_rt.builtins.a",
        ),
        "x86_64": (
            "linux/libclang_rt.builtins-x86_64-android.a",
            "x86_64-unknown-linux-gnu/libclang_rt.builtins.a",
        ),
        "riscv64": (
            "linux/libclang_rt.builtins-riscv64-android.a",
        ),
    }.get(arch, ())
    roots: list[Path] = []
    for key in ("OSA_COMPILER_RT", "ANDROID_NDK_HOME", "ANDROID_NDK_ROOT",
                "ANDROID_SDK_ROOT", "ANDROID_HOME"):
        value = env.get(key) or os.environ.get(key)
        if value:
            roots.append(Path(value))
    home = Path.home()
    candidates_roots = [
        home / "AppData/Local/Android/Sdk/ndk",
        home / "Android/Sdk/ndk",
        Path(r"E:\soft\Android\Sdk\ndk"),
        Path(r"D:\soft\Android\Sdk\ndk"),
        Path(r"C:\Android\Sdk\ndk"),
    ]
    ndk_dirs: list[Path] = []
    for root in roots:
        if not root.is_dir():
            continue
        if (root / "toolchains").is_dir():
            ndk_dirs.append(root)
        elif root.name == "ndk":
            ndk_dirs.extend(p for p in sorted(root.iterdir()) if p.is_dir())
        else:
            ndk_dirs.append(root)
            sdk_ndk = root / "ndk"
            if sdk_ndk.is_dir():
                ndk_dirs.extend(p for p in sorted(sdk_ndk.iterdir())
                                if p.is_dir())
    for root in candidates_roots:
        if root.is_dir():
            ndk_dirs.extend(p for p in sorted(root.iterdir()) if p.is_dir())
    seen: set[Path] = set()
    for ndk in ndk_dirs:
        if not ndk.is_dir():
            continue
        for prebuilt in ndk.glob("toolchains/llvm/prebuilt/*"):
            lib_root = prebuilt / "lib" / "clang"
            if not lib_root.is_dir():
                continue
            for version in sorted(lib_root.iterdir(), reverse=True):
                lib_dir = version / "lib"
                if not lib_dir.is_dir():
                    continue
                for pattern in patterns:
                    candidate = lib_dir / pattern
                    if candidate.is_file():
                        resolved = candidate.resolve()
                        if resolved not in seen:
                            seen.add(resolved)
                            return str(candidate)
    return None


def _find_cross_gcc_libgcc(env: dict, gcc_name: str) -> str | None:
    gcc = _which(env, gcc_name)
    if not gcc:
        return None
    try:
        proc = subprocess.run(
            [gcc, "-print-libgcc-file-name"],
            cwd=Path.cwd(),
            capture_output=True,
            text=True,
            env=env,
        )
    except OSError:
        return None
    candidate = proc.stdout.strip()
    if proc.returncode == 0 and candidate and Path(candidate).is_file():
        return candidate
    return None


def _find_compiler_builtins(env: dict, clang: str | None,
                            arch: str) -> str | None:
    if arch == "arm":
        found = _find_arm_libgcc(env)
        if found:
            return found
    found = _find_clang_builtins(env, clang, arch)
    if found:
        return found
    if arch in ("arm64", "aarch64"):
        return _find_cross_gcc_libgcc(env, "aarch64-none-elf-gcc")
    return None


def _find_rust_lld(env: dict) -> str | None:
    found = shutil.which("rust-lld", path=env.get("PATH", ""))
    if found:
        return found
    home = Path.home()
    for pattern in (
        ".rustup/toolchains/*/lib/rustlib/*/bin/rust-lld.exe",
        ".rustup/toolchains/*/lib/rustlib/*/bin/rust-lld",
    ):
        for candidate in home.glob(pattern):
            if candidate.is_file():
                return str(candidate)
    return None


def _add_bin_paths(env: dict) -> dict:
    env = dict(env)
    parts = [str(p) for p in EXTRA_BIN if p.is_dir()]
    parts.extend(str(p) for p in _espressif_bin_dirs())
    parts.append(env.get("PATH", ""))
    env["PATH"] = os.pathsep.join(parts)
    return env


_RESOLVED_PATHS: dict[str, Path] = {}


def _resolve_path(path: Path) -> Path:
    text = str(path)
    resolved = _RESOLVED_PATHS.get(text)
    if resolved is None:
        resolved = path.resolve()
        _RESOLVED_PATHS[text] = resolved
    return resolved


def _unique(paths: list[Path]) -> list[Path]:
    seen = set()
    out = []
    for path in paths:
        key = _resolve_path(path)
        if key in seen:
            continue
        seen.add(key)
        out.append(path)
    return out


def _default_include(path: Path) -> list[Path]:
    """Every component's conventional header directory is include/."""
    include = Path(path) / "include"
    return [include] if include.is_dir() else []


def _report(
    progress: Callable[[int, str], None] | None, percent: int, label: str
) -> None:
    if progress:
        progress(max(0, min(100, percent)), label)


def _append_compile_log(
    log: list[str], results: list[compile_pool.CompileResult]
) -> None:
    for result in results:
        log.append("$ " + " ".join(result.job.command))
        log.append(result.output)


def _first_compile_failure(
    results: list[compile_pool.CompileResult],
) -> compile_pool.CompileResult | None:
    for result in results:
        if result.returncode != 0:
            return result
    return None


def _parse_size(text: str) -> int:
    text = str(text).strip().lower()
    if not text:
        return 0
    units = {"k": 1024, "m": 1024 * 1024, "g": 1024 * 1024 * 1024}
    scale = 1
    if text[-1] in units:
        scale = units[text[-1]]
        text = text[:-1]
    try:
        return int(text) * scale
    except ValueError:
        return 0


def _disk_size(disk: dict) -> int:
    """Size a formatted disk from its filesystem layout, not disk.size.

    A profile's ``size`` is a raw-disk fallback.  For formatted disks the
    required end is the maximum of each format's LBA + filesystem footprint;
    rounding happens in 16 MiB steps to keep capacities predictable.
    """
    formats = disk.get("formats") or []
    required = 0
    for fmt in formats:
        kind = fmt.get("type")
        lba = int(fmt.get("lba", 0))
        if kind == "ext2":
            length = EXT2_BLOCKS * EXT2_BLOCK_SIZE
        elif kind == "fat32":
            length = FAT32_TOTAL_SECTORS * FAT32_SECTOR
        elif kind == "oafs2":
            length = (OAFS2_DATA_START_LBA - OAFS2_BASE_LBA + OAFS2_ROOT_DIR_BLOCKS) * 512
        else:
            continue
        required = max(required, lba * 512 + length)
    if required == 0:
        return _parse_size(disk.get("size", "0"))
    required += 1024 * 1024
    granularity = 16 * 1024 * 1024
    size = (required + granularity - 1) // granularity * granularity
    if str(disk.get("interface") or "virtio") == "sd" and size & (size - 1):
        # QEMU's SD card model requires a power-of-two capacity.
        size = 1 << (size - 1).bit_length()
    return size


LUCKFOX_ENV_SIZE = 32 * 1024
LUCKFOX_IDBLOCK_OFFSET = 32 * 1024
LUCKFOX_IDBLOCK_SIZE = 512 * 1024
LUCKFOX_UBOOT_OFFSET = 544 * 1024
LUCKFOX_UBOOT_SIZE = 480 * 1024
LUCKFOX_ENV_PARTS = (
    "blkdevparts=mmcblk1:32K(env),512K@32K(idblock),480K(uboot),"
    "7M(oafs),48M(fat),32M(ext2)"
)


def _luckfox_env_image(parts: str = LUCKFOX_ENV_PARTS) -> bytes:
    """Build the Rockchip U-Boot env partition (CRC32 + NUL-separated env)."""
    body = (parts + "\0").encode("utf-8")
    payload_size = LUCKFOX_ENV_SIZE - 4
    if len(body) > payload_size:
        raise ValueError("Luckfox env image is too small for blkdevparts")
    body = body.ljust(payload_size, b"\0")
    crc = zlib.crc32(body) & 0xFFFFFFFF
    return struct.pack("<I", crc) + body


def _build_luckfox_sd_image(
    boot_dir: Path,
    image_dir: Path,
    run_cfg: dict,
    load_cfg: dict,
) -> str:
    """Write firmware.bin into the FAT32 root and assemble sdcard.img.

    Partition layout (also recorded in the U-Boot env blkdevparts):
      env 32K @ 0, idblock 512K @ 32K, uboot 480K @ 544K,
      oafs 7M @ 1M, fat32 48M @ 8M, ext2 32M @ 56M.
    """
    disk_name = None
    fat_lba = 16384
    for disk in run_cfg.get("disks") or []:
        if not disk.get("file"):
            continue
        for fmt in disk.get("formats") or []:
            if fmt.get("type") == "fat32":
                disk_name = str(disk["file"])
                fat_lba = int(fmt.get("lba", fat_lba))
                break
        if disk_name:
            break
    if not disk_name:
        raise ValueError("luckfox-sd load requires a FAT32 disk in run.disks")
    disk_path = image_dir / disk_name
    firmware_name = str(load_cfg.get("file") or "firmware.bin")
    firmware_path = image_dir / firmware_name
    if not disk_path.is_file():
        raise ValueError(f"disk image not found: {disk_name}")
    if not firmware_path.is_file():
        raise ValueError(f"firmware binary not found: {firmware_name}")

    assets = boot_dir / "assets"
    idblock_path = assets / "idblock.img"
    uboot_path = assets / "uboot.img"
    if not idblock_path.is_file():
        raise ValueError(f"Luckfox idblock asset not found: {idblock_path}")
    if not uboot_path.is_file():
        raise ValueError(f"Luckfox U-Boot FIT asset not found: {uboot_path}")
    idblock = idblock_path.read_bytes()
    uboot = uboot_path.read_bytes()
    if len(idblock) > LUCKFOX_IDBLOCK_SIZE:
        raise ValueError("idblock.img exceeds the 512 KiB idblock partition")
    if len(uboot) > LUCKFOX_UBOOT_SIZE:
        raise ValueError("uboot.img exceeds the 480 KiB uboot partition")

    install_fat32_file(disk_path, firmware_name,
                       firmware_path.read_bytes(), fat_lba)
    sd_name = "sdcard.img"
    sd_path = image_dir / sd_name
    shutil.copyfile(disk_path, sd_path)
    env = _luckfox_env_image()
    with sd_path.open("r+b") as handle:
        handle.seek(0)
        handle.write(b"\0" * LUCKFOX_UBOOT_OFFSET)
        handle.seek(0)
        handle.write(env)
        handle.seek(LUCKFOX_IDBLOCK_OFFSET)
        handle.write(idblock)
        handle.seek(LUCKFOX_UBOOT_OFFSET)
        handle.write(uboot)
    return sd_name


T113_UBOOT_OFFSET = 8 * 1024
T113_DEFAULT_FAT_LBA = 16384
T113_DEFAULT_OAFS_LBA = 2048
T113_DEFAULT_EXT2_LBA = 114688


def _mbr_chs(lba: int) -> tuple[int, int, int]:
    """Encode an LBA as legacy MBR (head, sector|cyl_hi, cyl_lo)."""
    if lba >= 1024 * 255 * 63:
        return 0xFE, 0xFF, 0xFF
    cylinder = lba // (255 * 63)
    head = (lba // 63) % 255
    sector = lba % 63 + 1
    return head, sector | ((cylinder >> 2) & 0xC0), cylinder & 0xFF


def _mbr_entry(
    *,
    bootable: bool,
    part_type: int,
    start_lba: int,
    sectors: int,
) -> bytes:
    entry = bytearray(16)
    entry[0] = 0x80 if bootable else 0x00
    sh, ss, sc = _mbr_chs(start_lba)
    eh, es, ec = _mbr_chs(start_lba + sectors - 1)
    entry[1:4] = bytes((sh, ss, sc))
    entry[4] = part_type & 0xFF
    entry[5:8] = bytes((eh, es, ec))
    struct.pack_into("<II", entry, 8, start_lba, sectors)
    return bytes(entry)


def _t113_mbr_image(
    *,
    fat_lba: int,
    fat_sectors: int,
    ext2_lba: int,
    ext2_sectors: int,
    oafs_lba: int,
    oafs_sectors: int,
) -> bytes:
    """Build a DOS MBR for the T113 SD layout.

    p1 is the bootable FAT32 partition (U-Boot distro boot scans it for
    boot.scr); p2 is ext2; p3 is the OAFS2 area.  OS-Anything VFS services
    still address the filesystems by their fixed LBAs.
    """
    mbr = bytearray(512)
    struct.pack_into("<I", mbr, 440, 0x4F415431)  # "OAT1" disk signature
    entries = [
        _mbr_entry(
            bootable=True,
            part_type=0x0C,  # FAT32 LBA
            start_lba=fat_lba,
            sectors=fat_sectors,
        ),
        _mbr_entry(
            bootable=False,
            part_type=0x83,  # Linux ext2
            start_lba=ext2_lba,
            sectors=ext2_sectors,
        ),
        _mbr_entry(
            bootable=False,
            part_type=0xDA,  # non-FS data (OAFS2)
            start_lba=oafs_lba,
            sectors=oafs_sectors,
        ),
    ]
    for index, entry in enumerate(entries):
        mbr[446 + index * 16 : 462 + index * 16] = entry
    mbr[510:512] = b"\x55\xAA"
    return bytes(mbr)


def _build_t113_sd_image(
    boot_dir: Path,
    image_dir: Path,
    run_cfg: dict,
    load_cfg: dict,
) -> str:
    """Install firmware.bin + boot.scr in FAT32 and build sdcard.img.

    Layout (same fixed LBAs consumed by the VFS disk services):
      MBR @ LBA 0, U-Boot SPL+image @ 8 KiB (LBA 16),
      OAFS2 7 MiB @ LBA 2048, FAT32 48 MiB @ LBA 16384,
      ext2 32 MiB @ LBA 114688.
    """
    disk_name = None
    fat_lba = T113_DEFAULT_FAT_LBA
    oafs_lba = T113_DEFAULT_OAFS_LBA
    ext2_lba = T113_DEFAULT_EXT2_LBA
    for disk in run_cfg.get("disks") or []:
        if not disk.get("file"):
            continue
        formats = disk.get("formats") or []
        found_fat = False
        for fmt in formats:
            kind = fmt.get("type")
            if kind == "fat32":
                disk_name = str(disk["file"])
                fat_lba = int(fmt.get("lba", fat_lba))
                found_fat = True
            elif kind == "oafs2":
                oafs_lba = int(fmt.get("lba", oafs_lba))
            elif kind == "ext2":
                ext2_lba = int(fmt.get("lba", ext2_lba))
        if found_fat:
            break
    if not disk_name:
        raise ValueError("t113-sd load requires a FAT32 disk in run.disks")
    disk_path = image_dir / disk_name
    firmware_name = str(load_cfg.get("file") or "firmware.bin")
    firmware_path = image_dir / firmware_name
    if not disk_path.is_file():
        raise ValueError(f"disk image not found: {disk_name}")
    if not firmware_path.is_file():
        raise ValueError(f"firmware binary not found: {firmware_name}")

    assets = boot_dir / "assets"
    uboot_path = assets / "u-boot-sunxi-with-spl.bin"
    if not uboot_path.is_file():
        raise ValueError(f"T113 U-Boot asset not found: {uboot_path}")
    uboot = uboot_path.read_bytes()
    if not uboot.startswith(b"\x16\x00\x00\xea"):
        # eGON SPL branch instruction, still check the magic below for clarity.
        pass
    if len(uboot) < 32 or uboot[4:12] != b"eGON.BT0":
        raise ValueError("T113 U-Boot asset is missing the eGON.BT0 header")
    max_uboot = oafs_lba * 512 - T113_UBOOT_OFFSET
    if max_uboot <= 0 or len(uboot) > max_uboot:
        raise ValueError("T113 U-Boot asset overlaps the OAFS2 partition")

    address = str(load_cfg.get("address") or "0x41000000")
    script_text = (
        "echo Loading OS-Anything firmware...\n"
        f"fatload mmc 0:1 {address} {firmware_name}\n"
        f"go {address}\n"
    )
    boot_scr = make_script_image(script_text, name="OS-Anything boot")
    install_fat32_file(
        disk_path, firmware_name, firmware_path.read_bytes(), fat_lba
    )
    install_fat32_file(disk_path, "boot.scr", boot_scr, fat_lba)

    fat_sectors = FAT32_TOTAL_SECTORS
    ext2_sectors = (EXT2_BLOCKS * EXT2_BLOCK_SIZE) // 512
    oafs_sectors = fat_lba - oafs_lba
    if oafs_sectors <= 0 or fat_lba <= oafs_lba or ext2_lba <= fat_lba:
        raise ValueError("T113 SD filesystem LBAs are not in ascending order")
    mbr = _t113_mbr_image(
        fat_lba=fat_lba,
        fat_sectors=fat_sectors,
        ext2_lba=ext2_lba,
        ext2_sectors=ext2_sectors,
        oafs_lba=oafs_lba,
        oafs_sectors=oafs_sectors,
    )

    sd_name = "sdcard.img"
    sd_path = image_dir / sd_name
    shutil.copyfile(disk_path, sd_path)
    with sd_path.open("r+b") as handle:
        handle.seek(0)
        handle.write(mbr)
        handle.seek(T113_UBOOT_OFFSET)
        handle.write(uboot)
    return sd_name


def _create_disks(image_dir: Path, run_cfg: dict,
                  min_sizes: dict[str, int] | None = None) -> None:
    for disk in run_cfg.get("disks") or []:
        name = disk.get("file")
        size = _disk_size(disk)
        if name and min_sizes and name in min_sizes:
            needed = int(min_sizes[name])
            if needed > size:
                size = needed
                if str(disk.get("interface") or "virtio") == "sd" and size & (size - 1):
                    size = 1 << (size - 1).bit_length()
        if not name or size <= 0:
            continue
        path = image_dir / name
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists():
            with path.open("wb") as handle:
                handle.truncate(size)
        elif path.stat().st_size != size:
            with path.open("r+b") as handle:
                handle.truncate(size)
        formats = disk.get("formats") or []
        if formats:
            for fmt in formats:
                kind = fmt.get("type")
                lba = int(fmt.get("lba", 0))
                if kind == "oafs2":
                    if not oafs2_is_formatted(path):
                        format_oafs2(path)
                elif kind == "fat32":
                    if not fat32_is_formatted(path, lba):
                        format_fat32(path, lba)
                elif kind == "ext2":
                    if not ext2_is_formatted(path, lba):
                        format_ext2(path, lba)
        elif disk.get("format") == "oafs2" and not oafs2_is_formatted(path):
            format_oafs2(path)


def _expand_source_dir(source_root: Path, raw_path: str) -> list[tuple[str, bytes]]:
    out: list[tuple[str, bytes]] = []
    for path in sorted(source_root.rglob("*")):
        if not path.is_file():
            continue
        rel = path.relative_to(source_root).as_posix()
        dst = f"{raw_path}/{rel}" if raw_path else rel
        out.append((dst, path.read_bytes()))
    return out


def _expand_user_files(
    root: Path,
    user_images: dict[str, bytes],
    files: list[dict],
) -> list[tuple[str, bytes]]:
    out: list[tuple[str, bytes]] = []
    for entry in files:
        if not isinstance(entry, dict):
            continue
        raw_path = str(entry.get("path") or "").replace("\\", "/").strip("/")
        if entry.get("source") is not None:
            if not raw_path:
                raise RuntimeError("user_files source entry requires path")
            source_path = Path(str(entry["source"]))
            if not source_path.is_absolute():
                source_path = root / source_path
            if source_path.is_dir():
                out.extend(_expand_source_dir(source_path, raw_path))
            elif source_path.is_file():
                out.append((raw_path, source_path.read_bytes()))
            else:
                raise RuntimeError(f"user_files source not found: {source_path}")
            continue
        if entry.get("source_dir") is not None:
            source_root = Path(str(entry["source_dir"]))
            if not source_root.is_absolute():
                source_root = root / source_root
            if not source_root.is_dir():
                raise RuntimeError(
                    f"user_files source_dir not found: {source_root}"
                )
            out.extend(_expand_source_dir(source_root, raw_path))
            continue
        if not raw_path:
            continue
        data = entry.get("text")
        if data is None and entry.get("app"):
            data = user_images.get(str(entry["app"]))
        if data is None:
            data = entry.get("data")
        if data is None:
            continue
        if isinstance(data, str):
            data = data.encode("utf-8")
        out.append((raw_path, bytes(data)))
    return out


def _install_user_files(
    image_dir: Path,
    run_cfg: dict,
    user_images: dict[str, bytes],
    files: list[dict],
    root: Path | None = None,
) -> None:
    if not files:
        return
    expanded = _expand_user_files(Path(root or Path.cwd()), user_images, files)
    for disk in run_cfg.get("disks") or []:
        name = disk.get("file")
        if not name:
            continue
        disk_path = image_dir / name
        if not disk_path.is_file():
            continue
        for fmt in disk.get("formats") or []:
            if fmt.get("type") != "ext2":
                continue
            base_lba = int(fmt.get("lba", 114688))
            for path, data in expanded:
                mode = (0o100600 if (
                    path.endswith("/users.json") or path == "users.json" or
                    path.endswith("/users.seed.json") or path == "users.seed.json" or
                    path.endswith("/login.conf") or path == "login.conf"
                ) else None)
                install_ext2_file(disk_path, path, data, base_lba, mode=mode)
            return


def _resolve_providers(root: Path, system: dict) -> dict[str, str]:
    """Map interface ids to the components selected by the system profile."""
    providers: dict[str, str] = {}
    for ref in (system.get("components") or {}).values():
        component_id = str(ref).split("@", 1)[0]
        try:
            component = spec.load_component(root, component_id)
        except Exception:
            continue
        for interface_id in component.get("provides") or []:
            providers.setdefault(str(interface_id), component_id)
    return providers


def _provider_deps(
    root: Path,
    provider_id: str,
    providers: dict[str, str],
    arch: str | None,
    sources: list[Path],
    includes: list[Path],
    seen: set[str],
    progress: Callable[[str], None] | None = None,
) -> None:
    """Append a selected provider's user sources/includes and recurse."""
    if provider_id in seen:
        return
    seen.add(provider_id)

    provider = spec.load_component(root, provider_id)
    impl = (provider.get("implementations") or {}).get("default")
    if not impl:
        return
    provider_dir = spec.component_dir(root, provider_id)
    arch_impl = (impl.get(arch) or {}) if arch else {}
    user_impl = impl.get("user") or {}
    if not user_impl:
        return

    role = str(provider.get("role") or "")
    if role in ("service", "driver"):
        source = user_impl.get("source")
        if source:
            sources.append(
                spec.resolve_component_path(
                    root, provider_dir, provider, source, progress=progress,
                    arch=arch)
            )
        sources.extend(
            spec.resolve_component_path(
                root, provider_dir, provider, src, progress=progress,
                arch=arch)
            for src in user_impl.get("sources") or []
        )

    for inc in (user_impl.get("include") or []):
        includes.append(
            spec.resolve_component_path(
                root, provider_dir, provider, inc, progress=progress,
                arch=arch)
        )
    for inc in (arch_impl.get("include") or []):
        includes.append(
            spec.resolve_component_path(
                root, provider_dir, provider, inc, progress=progress,
                arch=arch)
        )
    includes.extend(_default_include(provider_dir))

    for interface_id in provider.get("requires") or []:
        next_id = providers.get(str(interface_id))
        if next_id:
            _provider_deps(
                root, next_id, providers, arch, sources, includes, seen,
                progress=progress,
            )


def _resolve_user_app(
    root: Path,
    entry,
    providers: dict[str, str] | None = None,
    arch: str | None = None,
    progress: Callable[[str], None] | None = None,
) -> dict:
    """Resolve a user app from a component id or a legacy source path.

    Preferred form is a component id (or {"id": alias, "component": id}).
    The C source then comes from the component manifest, not from the profile.
    Required providers are resolved from the system profile and their user
    sources/includes are appended recursively.
    """
    if isinstance(entry, str):
        app_id = entry
        component_id = entry
        source = None
        embed = False
    else:
        app_id = entry.get("id")
        component_id = entry.get("component")
        source = entry.get("source")
        embed = bool(entry.get("embed", False))

    if source:
        source_path = Path(source)
        if not source_path.is_absolute():
            source_path = root / source_path
        sources = [source_path]
        if app_id is None:
            app_id = source_path.stem
    else:
        component_id = component_id or app_id
        if not component_id:
            raise RuntimeError("user app needs id, component or source")
        component = spec.load_component(root, str(component_id))
        impl = (component.get("implementations") or {}).get("default")
        if not impl:
            raise RuntimeError(f"user app {component_id} has no default implementation")
        user_impl = impl.get("user") or {}
        app_source = user_impl.get("source") or impl.get("source")
        if not app_source:
            raise RuntimeError(f"user app {component_id} has no source")
        component_dir = spec.component_dir(root, str(component_id))
        sources = [
            spec.resolve_component_path(
                root, component_dir, component, app_source, progress=progress,
                arch=arch)
        ]
        sources.extend(
            spec.resolve_component_path(
                root, component_dir, component, src, progress=progress,
                arch=arch)
            for src in user_impl.get("sources") or []
        )
        includes = [
            spec.resolve_component_path(
                root, component_dir, component, inc, progress=progress,
                arch=arch)
            for inc in (user_impl.get("include") or impl.get("include") or [])
        ]
        seen: set[str] = set()
        for interface_id in component.get("requires") or []:
            provider_id = (providers or {}).get(str(interface_id))
            if provider_id:
                _provider_deps(
                    root, provider_id, providers or {}, arch,
                    sources, includes, seen, progress=progress,
                )
        for ref in user_impl.get("include_from") or []:
            ref_id = str(ref).split("@", 1)[0]
            ref_component = spec.load_component(root, ref_id)
            ref_dir = spec.component_dir(root, ref_id)
            ref_impl = (ref_component.get("implementations") or {}).get("default") or {}
            ref_user = ref_impl.get("user") or {}
            for inc in ref_user.get("include") or ref_impl.get("include") or []:
                includes.append(spec.resolve_component_path(
                    root, ref_dir, ref_component, inc, progress=progress,
                    arch=arch))
        sources = _unique(sources)
        includes = _unique(includes)
        if app_id is None:
            app_id = component_id
    if source:
        includes = []

    app_linker = None
    app_archives: list[str] = []
    export_dynamic = False
    export_symbols: list[str] = []
    if not source:
        export_symbols = [
            str(item)
            for item in (
                user_impl.get("export_symbols")
                or impl.get("export_symbols")
                or []
            )
        ]
        export_dynamic = bool(
            user_impl.get("export_dynamic")
            or impl.get("export_dynamic")
            or export_symbols
        )
        linker_value = user_impl.get("linker") or impl.get("linker")
        if linker_value:
            app_linker = spec.resolve_component_path(
                root, component_dir, component, linker_value,
                progress=progress,
                arch=arch)
        for archive in user_impl.get("archives") or []:
            app_archives.append(str(spec.resolve_component_path(
                root, component_dir, component, archive, progress=progress,
                arch=arch)))

    for source_path in sources:
        if not source_path.is_file():
            raise RuntimeError(f"user app source not found: {source_path}")
    return {
        "id": str(app_id),
        "source": str(sources[0]),
        "sources": [str(path) for path in sources],
        "include": [str(path) for path in includes],
        "include_first": bool(
            user_impl.get("include_first") or impl.get("include_first")
        ),
        "embed": embed,
        "linker": str(app_linker) if app_linker else None,
        "archives": app_archives,
        "export_dynamic": export_dynamic,
        "export_symbols": export_symbols,
    }


def _embedded_app_symbol(
    name: str, embed_all: bool, embedded: set[str]
) -> str | None:
    if embed_all:
        return f"oa_user_{_symbol_name(name)}_elf"
    if name not in embedded:
        return None
    if name == "init" or len(embedded) == 1:
        return "oa_init_elf"
    return f"oa_user_{_symbol_name(name)}_elf"


def _write_kernel_apps_header(
    path: Path,
    apps: list[dict],
    embed_all: bool,
    embedded: set[str],
    app_configs: dict[str, dict] | None = None,
) -> None:
    lines = [
        "/* Generated from AssemblyPlan process apps; do not edit. */",
        "#ifndef OA_KERNEL_APPS_GENERATED_H",
        "#define OA_KERNEL_APPS_GENERATED_H",
        "",
        "typedef struct {",
        "    const char *name;",
        "    const unsigned char *elf;",
        "    const unsigned long *size;",
        "    int endpoint;",
        "    int boot_uart;",
        "    unsigned long mmio_pa;",
        "    unsigned long mmio_va;",
        "    unsigned long mmio_size;",
        "    const int *grants;",
        "    unsigned int grant_count;",
        "} oa_kernel_app_t;",
        "",
    ]

    if apps:
        symbols: list[str] = []
        for app in apps:
            symbol = _embedded_app_symbol(app["id"], embed_all, embedded)
            if symbol and symbol not in symbols:
                symbols.append(symbol)
        for symbol in symbols:
            lines.append(f"extern const unsigned char {symbol}[];")
            lines.append(f"extern const unsigned long {symbol}_size;")
        if symbols:
            lines.append("")
        grant_symbols: dict[str, str] = {}
        for app in apps:
            info = (app_configs or {}).get(app["id"]) or {}
            grants = [int(item) for item in info.get("grants") or []]
            if not grants:
                continue
            symbol = f"g_oa_app_{_symbol_name(app['id'])}_grants"
            grant_symbols[app["id"]] = symbol
            lines.append(
                "static const int " + symbol + "[] = {"
                + ", ".join(str(item) for item in grants)
                + "};"
            )
        if grant_symbols:
            lines.append("")
        lines.append("static const oa_kernel_app_t g_oa_kernel_apps[] = {")
        for app in apps:
            name = app["id"]
            info = (app_configs or {}).get(name) or {}
            symbol = _embedded_app_symbol(name, embed_all, embedded)
            if symbol:
                elf_expr = symbol
                size_expr = f"&{symbol}_size"
            else:
                elf_expr = "0"
                size_expr = "0"
            endpoint = int(info.get("endpoint") or 0)
            boot_uart = 1 if info.get("boot_uart") else 0
            if info.get("needs_mmio"):
                mmio_pa = int(info.get("mmio_pa") or 0)
                mmio_size = int(info.get("mmio_size") or 0)
                if mmio_pa <= 0:
                    mmio_pa = 0x0A000000
                    if mmio_size <= 0:
                        mmio_size = 0x4000
                elif mmio_size <= 0:
                    mmio_size = 0x1000
                mmio = (
                    f"0x{mmio_pa:08X}UL",
                    "0x48600000UL",
                    f"0x{mmio_size:X}UL",
                )
            else:
                mmio = ("0", "0", "0")
            grants = [int(item) for item in info.get("grants") or []]
            grant_expr = grant_symbols.get(name, "0")
            lines.append(
                "    {"
                + ", ".join(
                    [
                        image_config.c_string(name),
                        elf_expr,
                        size_expr,
                        str(endpoint),
                        str(boot_uart),
                        *mmio,
                        grant_expr,
                        str(len(grants)),
                    ]
                )
                + "},"
            )
        lines.append("};")
        lines.append(f"#define OA_KERNEL_APP_COUNT {len(apps)}")
    else:
        lines.append(
            "static const oa_kernel_app_t g_oa_kernel_apps[] = "
            "{{0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};"
        )
        lines.append("#define OA_KERNEL_APP_COUNT 0")
    lines += ["", "#endif /* OA_KERNEL_APPS_GENERATED_H */", ""]
    util.write_text_if_changed(path, "\n".join(lines))


def _write_user_elf_c(path: Path, symbol: str, data: bytes) -> None:
    digest = hashlib.sha256()
    digest.update(symbol.encode("utf-8"))
    digest.update(b"\0")
    digest.update(data)
    signature = f"{symbol} {len(data)} {digest.hexdigest()}\n"
    stamp = Path(str(path) + ".sha256")
    if path.is_file():
        try:
            if stamp.read_text(encoding="utf-8") == signature:
                return
        except OSError:
            pass
    lines = [f"const unsigned char {symbol}[] = {{"]
    for offset in range(0, len(data), 16):
        chunk = data[offset:offset + 16]
        lines.append("    " + ", ".join(f"0x{byte:02x}" for byte in chunk) + ",")
    lines.append("};")
    lines.append(f"const unsigned long {symbol}_size = {len(data)};")
    util.write_text_if_changed(path, "\n".join(lines) + "\n")
    try:
        stamp.write_text(signature, encoding="utf-8")
    except OSError:
        pass


def _disk_args(run_cfg: dict, prefix: str) -> str:
    args = []
    for disk in run_cfg.get("disks") or []:
        interface = str(disk.get("interface") or "virtio")
        disk_id = disk.get("id") or "blk"
        name = disk.get("file")
        if not name:
            continue
        if interface == "sd":
            args.append(
                f'-drive "if=sd,id={disk_id},file={prefix}{name},format=raw"'
            )
            continue
        if interface == "ram":
            addr = str(disk.get("addr") or "0x14000000")
            args.append(
                f'-device "loader,file={prefix}{name},addr={addr},force-raw=on"'
            )
            continue
        if interface != "virtio":
            continue
        cache = disk.get("cache") or "writethrough"
        args.append(
            f'-drive "file={prefix}{name},if=none,format=raw,id={disk_id},cache={cache}"'
        )
        args.append(f"-device virtio-blk-device,drive={disk_id}")
    return " ".join(args)


UEFI_ARM64_CFLAGS = [
    "--target=aarch64-unknown-windows",
    "-std=gnu11",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-asynchronous-unwind-tables",
    "-O2",
]


def _find_edk2_aarch64(qemu: str) -> str | None:
    override = os.environ.get("OSA_EDK2_AARCH64")
    if override and Path(override).is_file():
        return override
    candidates = []
    try:
        candidates.append(
            Path(qemu).resolve().parent.parent / "share" / "qemu" / "edk2-aarch64-code.fd"
        )
    except OSError:
        pass
    candidates.extend(
        [
            Path("/usr/local/share/qemu/edk2-aarch64-code.fd"),
            Path("/opt/homebrew/share/qemu/edk2-aarch64-code.fd"),
            Path("/usr/share/AAVMF/AAVMF_CODE.fd"),
            Path("/usr/share/edk2/aarch64/QEMU_EFI.fd"),
        ]
    )
    for candidate in candidates:
        if candidate.is_file():
            return str(candidate)
    return None


def _check_arm64_pe(path: Path) -> bool:
    try:
        data = path.read_bytes()
    except OSError:
        return False
    if len(data) < 64 or data[:2] != b"MZ":
        return False
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if pe + 24 > len(data) or data[pe : pe + 4] != b"PE\0\0":
        return False
    machine = struct.unpack_from("<H", data, pe + 4)[0]
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    subsystem = struct.unpack_from("<H", data, opt + 68)[0]
    return machine == 0xAA64 and magic == 0x20B and subsystem == 10


def _build_arm64_uefi_loader(
    root: Path,
    boot_dir: Path,
    boot: dict,
    loader_cfg: dict,
    env: dict,
    out_dir: Path,
    image_dir: Path,
    log: list[str],
    workers: int,
    report_download: Callable[[str], None],
) -> tuple[Path | None, str | None]:
    arch = "arm64"
    clang = _which(env, "clang")
    rust_lld = _find_rust_lld(env)
    if not clang:
        return None, "clang not found for ARM64 UEFI loader build"
    if not rust_lld:
        return None, "rust-lld (COFF link flavor) not found for ARM64 UEFI loader build"

    raw_sources = [loader_cfg.get("source")] + list(loader_cfg.get("sources") or [])
    sources = [
        spec.resolve_component_path(root, boot_dir, boot, src, progress=report_download, arch=arch)
        for src in raw_sources
        if src
    ]
    sources = _unique([src for src in sources if src.is_file()])
    if not sources:
        return None, "boot uefi_loader has no readable source files"
    includes = [
        spec.resolve_component_path(root, boot_dir, boot, inc, progress=report_download, arch=arch)
        for inc in (loader_cfg.get("include") or [])
    ]
    includes.extend(_default_include(boot_dir))
    includes.extend(Path(src).parent for src in sources)
    includes = _unique([inc for inc in includes if inc.is_dir()])

    obj_dir = out_dir / "build" / "uefi-loader"
    obj_dir.mkdir(parents=True, exist_ok=True)
    efi_dir = image_dir / "EFI" / "BOOT"
    efi_dir.mkdir(parents=True, exist_ok=True)
    loader_path = efi_dir / "BOOTAA64.EFI"

    jobs: list[compile_pool.CompileJob] = []
    objects: list[Path] = []
    for index, source in enumerate(sources):
        obj = obj_dir / f"{index:02d}-{source.stem}.obj"
        command = [clang, *UEFI_ARM64_CFLAGS]
        for inc in includes:
            command += ["-I", str(inc)]
        command += ["-c", str(source), "-o", str(obj)]
        jobs.append(
            compile_pool.CompileJob(
                command=command,
                label=f"编译 UEFI loader {source.name}",
                error=f"ARM64 UEFI loader compile failed: {source.name}",
            )
        )
        objects.append(obj)

    results = compile_pool.run_compiles(
        jobs, workers=workers, cwd=out_dir, env=env
    )
    for result in results:
        log.append("$ " + " ".join(result.job.command))
        log.append(result.output)
    failure = _first_compile_failure(results)
    if failure is not None:
        return None, failure.job.error

    link = [
        rust_lld,
        "-flavor",
        "link",
        "/subsystem:efi_application",
        "/entry:efi_main",
        "/nodefaultlib",
        f"/out:{loader_path}",
        *[str(obj) for obj in objects],
    ]
    log.append("$ " + " ".join(link))
    proc = subprocess.run(link, cwd=out_dir, capture_output=True, text=True, env=env)
    log.append((proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode != 0:
        return None, f"ARM64 UEFI loader link failed ({proc.returncode})"
    if not _check_arm64_pe(loader_path):
        return None, "ARM64 UEFI loader is not a PE32+ AArch64 EFI application"
    return loader_path, None


def _write_run_scripts(
    image_dir: Path,
    qemu: str,
    run_cfg: dict,
    arch: str | None = None,
    load_cfg: dict | None = None,
    edk2_aarch64: str | None = None,
) -> tuple[str, dict[str, str], dict[str, dict]]:
    configs = run_config_mod.resolve_run_configs(run_cfg)
    script_names: dict[str, str] = {}
    default_script = ""
    qemu_s = qemu.replace("\\", "/")
    uefi_boot = str((load_cfg or {}).get("kind") or "") == "uefi"

    for name, cfg in configs.items():
        machine = cfg.get("machine", "virt")
        cpu = cfg.get("cpu")
        memory = cfg.get("memory")
        kernel = cfg.get("kernel", "firmware.elf")
        serial = cfg.get("serial", "stdio")
        # mon:stdio keeps QEMU's Ctrl-A escape (Ctrl-A x to quit) available
        # for interactive sessions; automated verification does not send it.
        serial_arg = "mon:stdio" if serial == "stdio" else serial
        display = cfg.get("display", "none")
        extra_list = [str(item) for item in (cfg.get("extra_args") or [])]
        extra = " ".join(extra_list)
        sh_disks = _disk_args(cfg, "$DIR/")
        cmd_disks = _disk_args(cfg, "%~dp0")
        edk2_s = (edk2_aarch64 or "").replace("\\", "/")

        def common(prefix_kernel: str, prefix_dir: str, disks: str) -> str:
            args = [f"-M {machine}"]
            use_cpu = cpu
            if use_cpu is None and arch not in ("xtensa", "riscv32"):
                use_cpu = "cortex-a53"
            if use_cpu:
                args.append(f"-cpu {use_cpu}")
            use_memory = memory
            if use_memory is None and arch not in ("xtensa", "riscv32"):
                use_memory = "1G"
            if use_memory:
                args.append(f"-m {use_memory}")
            if uefi_boot:
                args.append(f'-bios "{edk2_s}"')
            else:
                args.append(f"-kernel {prefix_kernel}")
            if disks:
                args.append(disks)
            if uefi_boot:
                # Attach the ESP after user disks so virtio-blk instance 0 is
                # the profile's data disk; EDK2 still boots the ESP device.
                args.append(f'-drive "file=fat:rw:{prefix_dir},format=raw,if=virtio"')
            if arch in ("xtensa", "riscv32"):
                if arch == "riscv32" and not any(
                    str(item).startswith("-icount") for item in extra_list
                ):
                    args.append("-icount 3")
                if extra:
                    args.append(extra)
                args.append("-nographic")
            else:
                args.append(f"-serial {serial_arg}")
                args.append(f"-display {display}")
                args.append("-no-reboot")
                if extra:
                    args.append(extra)
            return " ".join(item for item in args if item)

        sh_args = common(f'"$DIR/{kernel}"', '$DIR', sh_disks)
        cmd_args = common(f'"%~dp0{kernel}"', '%~dp0', cmd_disks)
        suffix = "" if name == "default" else f"-{name}"
        sh_name = f"run-qemu{suffix}.sh"
        cmd_name = f"run-qemu{suffix}.cmd"
        sh = image_dir / sh_name
        sh.write_text(
            "#!/usr/bin/env sh\n"
            'DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"\n'
            'if command -v cygpath >/dev/null 2>&1; then\n'
            '  DIR="$(cygpath -w "$DIR")"\n'
            "fi\n"
            f'exec "{qemu_s}" {sh_args}\n',
            encoding="utf-8",
        )
        cmd = image_dir / cmd_name
        cmd.write_text(
            "@echo off\r\n"
            f'"{qemu}" {cmd_args}\r\n',
            encoding="utf-8",
        )
        selected = cmd_name if os.name == "nt" else sh_name
        script_names[name] = selected
        if name == "default":
            default_script = selected
    return default_script, script_names, configs

FINGERPRINT_SUFFIXES = {
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp",
    ".S", ".s", ".ld", ".rs", ".toml", ".yml", ".yaml", ".py",
    ".csv", ".bin", ".img", ".patch",
}


def _find_esptool() -> str | None:
    found = shutil.which("esptool.py")
    if found:
        return found
    root = Path.home() / ".espressif" / "python_env"
    if root.is_dir():
        for candidate in sorted(root.glob("*/bin/esptool.py")):
            if candidate.is_file():
                return str(candidate)
    return None


def _parse_int(value: str) -> int:
    return int(value.strip(), 0)


def _write_partition_table(csv_path: Path, out_path: Path) -> None:
    type_map = {"app": 0x00, "data": 0x01}
    subtype_map = {
        "factory": 0x00,
        "test": 0x20,
        "ota_0": 0x10,
        "ota_1": 0x11,
        "nvs": 0x02,
        "phy": 0x01,
        "coredump": 0x03,
        "nvs_keys": 0x04,
        "fat": 0x81,
        "spiffs": 0x82,
        "littlefs": 0x83,
    }
    entries = b""
    for raw in csv_path.read_text(encoding="utf-8").splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        fields = [field.strip() for field in line.split(",")]
        if len(fields) < 5:
            raise RuntimeError(f"invalid partition line: {raw}")
        name, ptype, subtype, offset, size = fields[:5]
        type_value = type_map.get(ptype, None)
        if type_value is None:
            type_value = _parse_int(ptype)
        subtype_value = subtype_map.get(subtype, None)
        if subtype_value is None:
            subtype_value = _parse_int(subtype)
        name_bytes = name.encode("ascii")[:16]
        entries += struct.pack(
            "<2sBBII16sI",
            b"\xaa\x50",
            type_value,
            subtype_value,
            _parse_int(offset),
            _parse_int(size),
            name_bytes.ljust(16, b"\x00"),
            0,
        )
    if not entries:
        raise RuntimeError(f"partition table is empty: {csv_path}")
    digest = hashlib.md5(entries).digest()
    table = entries + (b"\xeb\xeb" + b"\xff" * 14) + digest
    table = table.ljust(0xC00, b"\xff")
    out_path.write_bytes(table)


def _build_esp32c3_image(
    boot_dir: Path,
    elf: Path,
    image_dir: Path,
    log: list[str],
    env: dict,
    out_dir: Path,
    port: str = "/dev/cu.usbmodem141201",
    baud: int = 460800,
) -> tuple[str | None, dict | None]:
    esptool = _find_esptool()
    if not esptool:
        return "esptool.py not found; install esptool in PATH or ESP-IDF python env", None
    bootloader_src = boot_dir / "assets" / "bootloader.bin"
    partitions_src = boot_dir / "partitions.csv"
    if not bootloader_src.is_file():
        return f"ESP32-C3 bootloader asset not found: {bootloader_src}", None
    if not partitions_src.is_file():
        return f"ESP32-C3 partition table CSV not found: {partitions_src}", None

    bootloader_dst = image_dir / "bootloader.bin"
    partition_bin = image_dir / "partition-table.bin"
    app_bin = image_dir / "app.bin"
    merged_bin = image_dir / "firmware.bin"
    try:
        shutil.copyfile(bootloader_src, bootloader_dst)
        _write_partition_table(partitions_src, partition_bin)
    except Exception as exc:
        return f"ESP32-C3 flash assets failed: {exc}", None

    commands = [
        [
            esptool, "--chip", "esp32c3", "elf2image",
            "--version", "3", "--min-rev", "1",
            "--flash_freq", "80m", "--flash_mode", "dio",
            "--flash_size", "4MB", "--output", str(app_bin), str(elf),
        ],
        [
            esptool, "--chip", "esp32c3", "merge_bin",
            "--output", str(merged_bin),
            "--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "4MB",
            "0x0", str(bootloader_dst),
            "0x8000", str(partition_bin),
            "0x10000", str(app_bin),
        ],
    ]
    for command in commands:
        proc = subprocess.run(
            command, cwd=out_dir, capture_output=True, text=True, env=env
        )
        log.append("$ " + " ".join(command))
        log.append((proc.stdout or "") + (proc.stderr or ""))
        if proc.returncode != 0:
            return "ESP32-C3 image generation failed", None
    if not merged_bin.is_file() or not app_bin.is_file():
        return "ESP32-C3 image artifacts missing", None
    return None, {"port": port, "baud": baud, "chip": "esp32c3"}


def _build_esp32_image(
    boot_dir: Path,
    elf: Path,
    image_dir: Path,
    log: list[str],
    env: dict,
    out_dir: Path,
    port: str = "/dev/cu.wchusbserial141200",
    baud: int = 115200,
) -> tuple[str | None, dict | None]:
    esptool = _find_esptool()
    if not esptool:
        return "esptool.py not found; install esptool in PATH or ESP-IDF python env", None
    bootloader_src = boot_dir / "assets" / "bootloader.bin"
    partition_src = boot_dir / "assets" / "partition-table.bin"
    if not bootloader_src.is_file():
        return f"ESP32 bootloader asset not found: {bootloader_src}", None
    if not partition_src.is_file():
        return f"ESP32 partition table asset not found: {partition_src}", None

    bootloader_dst = image_dir / "bootloader.bin"
    partition_bin = image_dir / "partition-table.bin"
    app_bin = image_dir / "app.bin"
    merged_bin = image_dir / "firmware.bin"
    try:
        shutil.copyfile(bootloader_src, bootloader_dst)
        shutil.copyfile(partition_src, partition_bin)
    except Exception as exc:
        return f"ESP32 flash assets failed: {exc}", None

    commands = [
        [
            esptool, "--chip", "esp32", "elf2image",
            "--flash_freq", "80m", "--flash_mode", "dio",
            "--flash_size", "4MB", "--output", str(app_bin), str(elf),
        ],
        [
            esptool, "--chip", "esp32", "merge_bin",
            "--output", str(merged_bin),
            "--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "4MB",
            "0x1000", str(bootloader_dst),
            "0x10000", str(partition_bin),
            "0x20000", str(app_bin),
        ],
    ]
    for command in commands:
        proc = subprocess.run(
            command, cwd=out_dir, capture_output=True, text=True, env=env
        )
        log.append("$ " + " ".join(command))
        log.append((proc.stdout or "") + (proc.stderr or ""))
        if proc.returncode != 0:
            return "ESP32 image generation failed", None
    if not merged_bin.is_file() or not app_bin.is_file():
        return "ESP32 image artifacts missing", None
    return None, {"port": port, "baud": baud, "chip": "esp32"}


def _build_fingerprint(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    implementation_name: str,
) -> str:
    arch = (plan.get("platform") or {}).get("arch")
    digest = hashlib.sha256()

    def add(tag: str, data: bytes) -> None:
        digest.update(tag.encode("utf-8"))
        digest.update(b"\0")
        digest.update(str(len(data)).encode("ascii"))
        digest.update(b"\0")
        digest.update(data)

    meta = {
        "family": family,
        "system": system,
        "plan": plan,
        "toolchain": toolchain,
        "implementation": implementation_name,
    }
    add(
        "meta",
        json.dumps(meta, sort_keys=True, ensure_ascii=False, default=str).encode("utf-8"),
    )
    for base_name in ("components", "system", "toolchains", "harness/osa"):
        base = root / base_name
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            if not path.is_file() or path.suffix not in FINGERPRINT_SUFFIXES:
                continue
            rel_parts = path.relative_to(base).parts
            if any(part.startswith(".") or part == "__pycache__" for part in rel_parts):
                continue
            add(path.relative_to(root).as_posix(), path.read_bytes())
    build_cfg = system.get("build") or {}
    for entry in build_cfg.get("user_files") or []:
        if not isinstance(entry, dict):
            continue
        source = entry.get("source")
        if source:
            source_path = Path(str(source))
            if not source_path.is_absolute():
                source_path = root / source_path
            if source_path.is_dir():
                for path in sorted(source_path.rglob("*")):
                    if not path.is_file():
                        continue
                    rel = path.relative_to(source_path).as_posix()
                    add(
                        f"user_dir:{str(entry.get('path') or '')}/{rel}",
                        path.read_bytes(),
                    )
            elif source_path.is_file():
                add(f"user_file:{source_path.relative_to(root).as_posix()}",
                    source_path.read_bytes())
        source_dir = entry.get("source_dir")
        if source_dir:
            source_root = Path(str(source_dir))
            if not source_root.is_absolute():
                source_root = root / source_root
            if source_root.is_dir():
                for path in sorted(source_root.rglob("*")):
                    if not path.is_file():
                        continue
                    rel = path.relative_to(source_root).as_posix()
                    add(f"user_dir:{str(entry.get('path') or '')}/{rel}",
                        path.read_bytes())

    # Prebuilt archives are produced by component prebuild hooks outside the
    # repository tree; track their metadata so refreshed libs relink the image.
    instances = (plan.get("assembly") or {}).get("instances") or {}
    seen_components: set[str] = set()
    archive_paths: set[Path] = set()

    def collect_archives(node) -> None:
        if isinstance(node, dict):
            archives = node.get("archives")
            if isinstance(archives, list):
                for value in archives:
                    path = spec.resolve_component_path(
                        root, component_dir, component, value, arch=arch
                    )
                    archive_paths.add(Path(path).resolve())
            for child in node.values():
                collect_archives(child)
        elif isinstance(node, list):
            for child in node:
                collect_archives(child)

    for name in sorted(instances):
        instance = instances[name]
        component_id = instance.get("component_id")
        if not component_id or component_id in seen_components:
            continue
        seen_components.add(str(component_id))
        try:
            component = spec.load_component(root, str(component_id))
        except Exception:
            continue
        impl_name = instance.get("implementation") or implementation_name
        impl = (component.get("implementations") or {}).get(str(impl_name))
        if not isinstance(impl, dict):
            continue
        component_dir = spec.component_dir(root, str(component_id))
        collect_archives(impl)
    fingerprint_build = dict(family.get("build") or {})
    fingerprint_build.update(system.get("build") or {})
    for lib_id in spec.resolve_user_libs(fingerprint_build):
        if lib_id in seen_components:
            continue
        seen_components.add(str(lib_id))
        try:
            component = spec.load_component(root, str(lib_id))
        except Exception:
            continue
        impl_name = implementation_name
        impl = (component.get("implementations") or {}).get(str(impl_name)) or (
            (component.get("implementations") or {}).get("default")
        )
        if not isinstance(impl, dict):
            continue
        component_dir = spec.component_dir(root, str(lib_id))
        collect_archives(impl)
    for archive in sorted(archive_paths):
        rel = archive.relative_to(root).as_posix() if archive.is_relative_to(root) else str(archive)
        if archive.is_file():
            stat = archive.stat()
            add(f"archive:{rel}", f"{stat.st_size}:{stat.st_mtime_ns}".encode())
        else:
            add(f"archive-missing:{rel}", b"missing")
    return digest.hexdigest()


def _probe_build_cache(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str,
) -> tuple[str, dict | None]:
    fingerprint = _build_fingerprint(
        root, family, system, plan, toolchain, implementation_name
    )
    image_dir = out_dir / "image"
    manifest_path = image_dir / "manifest.yml"
    fingerprint_path = out_dir / "build" / "fingerprint.txt"
    if not fingerprint_path.is_file() or not manifest_path.is_file():
        return fingerprint, None
    try:
        if fingerprint_path.read_text(encoding="utf-8").strip() != fingerprint:
            return fingerprint, None
    except OSError:
        return fingerprint, None
    try:
        manifest = util.load_yaml(manifest_path)
    except Exception:
        manifest = None
    if not isinstance(manifest, dict):
        return fingerprint, None
    image_name = manifest.get("image")
    binary_name = manifest.get("binary")
    load_name = (manifest.get("load") or {}).get("binary")
    required = [
        image_dir / str(name)
        for name in (
            image_name,
            binary_name,
            load_name,
            manifest.get("loader"),
            manifest.get("kernel"),
        )
        if name
    ]
    if manifest.get("run"):
        required.append(image_dir / str(manifest["run"]))
    for disk in (manifest.get("run_config") or {}).get("disks") or []:
        if disk.get("file"):
            required.append(image_dir / str(disk["file"]))
    if not required or not all(path.is_file() for path in required):
        return fingerprint, None
    return fingerprint, {
        "ok": True,
        "built": int(manifest.get("built") or 0),
        "skipped": 0,
        "cached": True,
        "errors": [],
        "manifest": manifest,
        "manifest_path": str(manifest_path),
        "image_dir": str(image_dir),
        "launcher": None,
    }


def get_cached_build_result(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str = "default",
) -> dict | None:
    _, cached = _probe_build_cache(
        Path(root),
        family,
        system,
        plan,
        toolchain,
        Path(out_dir),
        implementation_name,
    )
    return cached


def build(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str = "default",
    progress: Callable[[int, str], None] | None = None,
    jobs: int | None = None,
) -> dict:
    root = Path(root)
    out_dir = Path(out_dir)
    stage_percent = 0

    def report(percent: int, label: str) -> None:
        nonlocal stage_percent
        stage_percent = percent
        _report(progress, percent, label)

    def report_download(message: str) -> None:
        _report(progress, stage_percent, message)

    try:
        workers = compile_pool.resolve_jobs(jobs)
    except ValueError as exc:
        return _error(str(exc))

    report(0, "准备镜像")
    platform = plan.get("platform") or {}
    arch = platform.get("arch")
    if arch not in (
        "arm64", "arm", "riscv64", "riscv32", "xtensa", "x86", "x86_64"
    ):
        return _error(
            "firmware-image currently builds arm64/arm/riscv32/riscv64/"
            "xtensa/x86/x86_64 QEMU images only; "
            f"platform {platform.get('id')} is {arch}"
        )
    gcc_mode = arch in ("xtensa", "riscv32")
    if arch == "arm":
        arm_model = str((platform.get("cpu") or {}).get("model") or "").lower()
        cflags = CFLAGS_ARM_V7A if arm_model.startswith("cortex-a") else CFLAGS_ARM
    elif arch == "riscv64":
        cflags = CFLAGS_RISCV64
    elif arch == "riscv32":
        cflags = CFLAGS_RISCV32
    elif arch == "xtensa":
        cflags = CFLAGS_XTENSA
    elif arch == "x86_64":
        cflags = CFLAGS_X86_64
    elif arch == "x86":
        cflags = CFLAGS_X86
    else:
        cflags = CFLAGS
    try:
        flag_build_cfg = dict(family.get("build") or {})
        flag_build_cfg.update(system.get("build") or {})
        cflags = image_config.build_cflags(flag_build_cfg, cflags)
    except ValueError as exc:
        return _error(str(exc))

    user_base_cflags = [
        flag for flag in cflags if flag != "-mgeneral-regs-only"
    ]
    user_base_cflags.append("-D_POSIX_C_SOURCE=200809L")
    user_base_cflags.append("-D_XOPEN_SOURCE=700")
    user_cflags = user_base_cflags + USER_CFLAGS
    user_gc_cflags = user_base_cflags + [
        "-ffunction-sections",
        "-fdata-sections",
    ]

    fingerprint, cached_result = _probe_build_cache(
        root, family, system, plan, toolchain, out_dir, implementation_name
    )
    if cached_result is not None:
        report(100, "缓存命中")
        return cached_result

    boot_ref = (
        (family.get("build") or {}).get("boot")
        or family.get("boot")
        or platform.get("boot")
    )
    if not boot_ref:
        return not_implemented("firmware-image", family)
    boot_id = _split_ref(boot_ref)

    try:
        boot = spec.load_component(root, boot_id)
    except Exception as exc:
        return _error(str(exc))

    if boot.get("role") != "boot":
        return _error(f"component {boot_id} has role={boot.get('role')}, expected boot")

    boot_impl = (boot.get("implementations") or {}).get(implementation_name)
    if not boot_impl:
        return _error(f"component {boot_id} has no implementation={implementation_name}")
    boot_arch = boot_impl.get(arch)
    if not boot_arch:
        return not_implemented("firmware-image", family)

    boot_dir = spec.component_dir(root, boot_id)
    linker_name = boot_arch.get("linker", "linker.ld")
    linker_override = (system.get("build") or {}).get("boot_linker")
    if linker_override:
        linker_name = str(linker_override)
    linker = boot_dir / linker_name
    if not linker.is_file():
        return _error(f"boot linker script not found: {linker}")

    template_path = None
    if not boot_arch.get("no_template"):
        template = (system.get("build") or {}).get("template")
        if template:
            template_path = root / template
        else:
            template_path = (
                root / "system" / "families" / family["id"] / "templates" / "main.c"
            )
        if not template_path.is_file():
            return _error(f"firmware template not found: {template_path}")

    sources: list[Path] = [template_path] if template_path else []
    includes: list[Path] = []

    boot_source = boot_arch.get("source") or boot_impl.get("source")
    if not boot_source:
        return _error(f"component {boot_id} has no source for arch={arch}")
    sources.append(
        spec.resolve_component_path(root, boot_dir, boot, boot_source, progress=report_download, arch=arch)
    )
    sources.extend(
        spec.resolve_component_path(root, boot_dir, boot, src, progress=report_download, arch=arch)
        for src in (boot_arch.get("sources") or boot_impl.get("sources") or [])
    )
    includes.extend(
        spec.resolve_component_path(root, boot_dir, boot, inc, progress=report_download, arch=arch)
        for inc in (boot_arch.get("include") or boot_impl.get("include") or [])
    )
    includes.extend(_default_include(boot_dir))

    built = 0
    kernel_exclude = {
        str(item)
        for item in ((system.get("build") or {}).get("kernel_exclude") or [])
    }
    assembly_plan = plan.get("assembly")
    app_entries: list[dict] = []
    if assembly_plan:
        try:
            app_entries = assembly.user_apps(assembly_plan)
        except Exception as exc:
            return _error(str(exc))
    app_layout: dict = {"interfaces": {}, "apps": {}}
    if assembly_plan:
        try:
            app_layout = binding_plan.collect_layout(root, assembly_plan)
        except Exception as exc:
            return _error(str(exc))
    kernel_components = plan.get("components") or {}
    if assembly_plan:
        assembly_domains = assembly_plan.get("domains") or {}
        assembly_instances = assembly_plan.get("instances") or {}
        kernel_names = [
            name
            for name, instance in assembly_instances.items()
            if assembly_domains.get(instance.get("domain"), {}).get("kind") == "kernel"
        ]
        kernel_components = {
            name: kernel_components[name]
            for name in kernel_names
            if name in kernel_components
        }
    for key, info in kernel_components.items():
        component_id = spec.component_id_from_source(info["source"])
        if key in kernel_exclude or component_id in kernel_exclude:
            continue
        component_path = root / info["source"]
        if not (component_path / "component.yml").is_file():
            component_path = spec.component_dir(root, component_id)
        component = spec.load_component(root, component_id)

        if component.get("language") != "c":
            return _error(f"firmware-image supports C components only: {component_id}")

        implementations = component.get("implementations") or {}
        impl = implementations.get(implementation_name)
        if not impl:
            return _error(
                f"component {component_id} has no implementation={implementation_name}"
            )

        arch_build = impl.get(arch) or {}
        main_source = arch_build.get("source") or impl.get("source")
        if not main_source:
            return _error(
                f"component {component_id} has no source for arch={arch}"
            )
        sources.append(
            spec.resolve_component_path(
                root, component_path, component, main_source,
                progress=report_download,
                arch=arch)
        )
        sources.extend(
            spec.resolve_component_path(root, component_path, component, src, progress=report_download, arch=arch)
            for src in (arch_build.get("sources") or impl.get("sources") or [])
        )
        includes.extend(
            spec.resolve_component_path(root, component_path, component, inc, progress=report_download, arch=arch)
            for inc in (arch_build.get("include") or impl.get("include") or [])
        )
        includes.extend(_default_include(component_path))
        built += 1

    runtime_id = (family.get("build") or {}).get("runtime") or "runtime-c"
    runtime = spec.load_component(root, runtime_id)
    runtime_impl = (runtime.get("implementations") or {}).get(implementation_name)
    if not runtime_impl:
        return _error(f"component {runtime_id} has no implementation={implementation_name}")
    runtime_dir = spec.component_dir(root, runtime_id)
    runtime_build = runtime_impl.get("runtime") or {}
    sources.append(
        spec.resolve_component_path(
            root,
            runtime_dir,
            runtime,
            runtime_build.get("source", runtime_impl["source"]),
            progress=report_download,
            arch=arch)
    )
    sources.extend(
        spec.resolve_component_path(root, runtime_dir, runtime, src, progress=report_download, arch=arch)
        for src in runtime_build.get("sources") or []
    )
    includes.extend(
        spec.resolve_component_path(root, runtime_dir, runtime, inc, progress=report_download, arch=arch)
        for inc in runtime_build.get("include") or []
    )
    includes.extend(_default_include(runtime_dir))

    sources = _unique([s for s in sources if s.is_file()])
    includes = _unique([i for i in includes if i.is_dir()])

    env = _add_bin_paths(builder.build_env(out_dir))
    clang = _which(env, "clang")
    lld = _which(env, "ld.lld")
    rust_lld = _find_rust_lld(env)
    builtins = (None if gcc_mode
                else _find_compiler_builtins(env, clang, arch))
    gcc = None
    if gcc_mode:
        gcc = _find_cross_gcc(env, arch)
        if not gcc:
            return _error(
                f"Espressif GCC toolchain not found for arch={arch}; "
                "install xtensa-esp-elf / riscv32-esp-elf under "
                r"D:\soft\.espressif or add it to PATH"
            )
    compiler = gcc if gcc_mode else clang
    objcopy = None
    if gcc_mode:
        prefix = _gcc_prefix(gcc)
        objcopy = _which(env, f"{prefix}objcopy")
    if not objcopy:
        objcopy = (
            _which(env, "llvm-objcopy")
            or _which(env, "aarch64-none-elf-objcopy")
            or _which(env, "arm-none-eabi-objcopy")
            or _which(env, "objcopy")
        )
    if gcc_mode:
        if not compiler or not objcopy:
            return _error(
                f"Espressif GCC/binutils not found for arch={arch}"
            )
    elif not clang or (not rust_lld and not lld):
        return _error(
            "clang + an ELF-capable lld not found; install LLVM and rust-lld"
        )

    build_dir = out_dir / "build"
    build_dir.mkdir(parents=True, exist_ok=True)
    info_header = build_dir / "oa_build_info.h"
    image_config.write_build_info_header(
        info_header, system, plan.get("platform") or {}
    )
    if assembly_plan:
        image_config.write_assembly_header(build_dir / "oa_assembly.generated.h", assembly_plan)
    codegen_c.write_common_headers(build_dir, app_layout)
    info_flags = ["-include", str(info_header)]
    image_dir = out_dir / "image"
    image_dir.mkdir(parents=True, exist_ok=True)
    elf = image_dir / "firmware.elf"
    bin_path = image_dir / "firmware.bin"
    log_path = image_dir / "build.log"

    log: list[str] = []
    objects: list[Path] = []

    build_cfg = dict(family.get("build") or {})
    build_cfg.update(system.get("build") or {})
    user_images: dict[str, bytes] = {}
    user_includes: list[Path] = [
        root / inc for inc in build_cfg.get("user_include") or []
    ]
    user_includes.insert(0, build_dir)
    runtime_id = (family.get("build") or {}).get("runtime") or "runtime-c"
    try:
        runtime = spec.load_component(root, runtime_id)
        runtime_impl = (runtime.get("implementations") or {}).get(
            implementation_name)
        runtime_dir = spec.component_dir(root, runtime_id)
        runtime_user = (runtime_impl or {}).get("runtime") or {}
        for inc in (runtime_user.get("include")
                    or (runtime_impl or {}).get("include") or []):
            user_includes.append(
                spec.resolve_component_path(root, runtime_dir, runtime, inc, progress=report_download, arch=arch)
            )
        user_includes.extend(_default_include(runtime_dir))
    except Exception:
        pass
    user_crt0_path: Path | None = None
    user_ld_path: Path | None = None
    if build_cfg.get("user_crt0"):
        user_crt0_path = root / build_cfg["user_crt0"]
    if build_cfg.get("user_ld"):
        user_ld_path = root / build_cfg["user_ld"]
    lib_objects: list[Path] = []
    lib_pic_objects: list[Path] = []
    lib_archives: list[Path] = []
    lib_jobs: list[compile_pool.CompileJob] = []
    user_specs: list[dict] = []
    if assembly_plan:
        try:
            user_specs = [
                _resolve_user_app(
                    root,
                    entry,
                    assembly.providers_for(
                        assembly_plan, str(entry.get("id") or "")
                    ),
                    arch,
                    progress=report_download,
                )
                for entry in app_entries
            ]
        except Exception as exc:
            return _error(str(exc))
    raw_apps = build_cfg.get("user_apps")
    if not assembly_plan and raw_apps:
        try:
            providers = _resolve_providers(root, system)
            user_specs = [_resolve_user_app(root, entry, providers, arch, progress=report_download)
                          for entry in raw_apps]
        except Exception as exc:
            return _error(str(exc))
    elif not user_specs and not (assembly_plan and assembly_plan.get("source") == "declared"):
        if build_cfg.get("user_app"):
            user_specs.append(
                {"id": "hello", "source": build_cfg["user_app"], "embed": False}
            )
        if build_cfg.get("user_init"):
            user_specs.append(
                {"id": "init", "source": build_cfg["user_init"], "embed": True}
            )
    need_pic_libs = any(
        bool(app.get("export_dynamic")) for app in user_specs
    )
    report(2, "编译用户态库")
    user_libs = spec.resolve_user_libs(build_cfg)
    if app_entries and "libuser" not in user_libs:
        user_libs.insert(0, "libuser")
    user_backend = spec.resolve_user_backend(family)
    for lib_id in user_libs:
        lib = spec.load_component(root, str(lib_id))
        lib_dir = spec.component_dir(root, str(lib_id))
        implementations = lib.get("implementations") or {}
        backend = user_backend
        impl_name = implementation_name
        if backend and backend in implementations:
            impl_name = backend
        impl = implementations.get(impl_name) or implementations.get("default")
        if not impl:
            return _error(f"user lib {lib_id} has no default implementation")
        if lib_id == "libuser" and backend and backend not in implementations:
            return _error(f"user lib {lib_id} has no backend={backend}")
        lib_user = impl.get("user") or {}
        for archive in lib_user.get("archives") or impl.get("archives") or []:
            lib_archives.append(Path(spec.resolve_component_path(
                root, lib_dir, lib, archive, progress=report_download,
                arch=arch)))
        if user_crt0_path is None and lib_user.get("crt0"):
            user_crt0_path = lib_dir / lib_user["crt0"]
        if user_ld_path is None and lib_user.get("linker"):
            user_ld_path = lib_dir / lib_user["linker"]
        public_includes = [
            spec.resolve_component_path(root, lib_dir, lib, inc, progress=report_download, arch=arch)
            for inc in lib_user.get("include") or []
        ]
        public_includes.extend(_default_include(lib_dir))
        private_includes = [
            spec.resolve_component_path(root, lib_dir, lib, inc, progress=report_download, arch=arch)
            for inc in impl.get("include") or []
        ]
        lib_includes = private_includes + public_includes
        if lib_user.get("include_first"):
            insert_at = 1 if user_includes else 0
            for inc in reversed(public_includes):
                if inc not in user_includes:
                    user_includes.insert(insert_at, inc)
        else:
            user_includes.extend(public_includes)
        lib_sources = [
            spec.resolve_component_path(
                root, lib_dir, lib, impl["source"],
                progress=report_download,
                arch=arch)
        ]
        lib_sources.extend(
            spec.resolve_component_path(root, lib_dir, lib, src, progress=report_download, arch=arch)
            for src in (impl.get("sources") or lib_user.get("sources") or [])
        )
        lib_command_includes = _unique(lib_includes + user_includes)
        for lib_source_index, lib_src in enumerate(lib_sources):
            suffix = "" if len(lib_sources) == 1 else f"-{lib_source_index}"
            lib_obj = build_dir / f"libuser-{lib_id}{suffix}.o"
            command = [compiler, *user_gc_cflags, *info_flags]
            for include in lib_command_includes:
                command += ["-I", str(include)]
            command += ["-c", str(lib_src), "-o", str(lib_obj)]
            lib_jobs.append(
                compile_pool.CompileJob(
                    command=command,
                    label=f"编译 {lib_id}",
                    error=f"user lib compile failed: {lib_id}",
                )
            )
            lib_objects.append(lib_obj)
            if need_pic_libs:
                pic_obj = build_dir / f"libuser-{lib_id}-pic{suffix}.o"
                pic_command = [compiler, *user_gc_cflags, "-fPIC", *info_flags]
                for include in lib_command_includes:
                    pic_command += ["-I", str(include)]
                pic_command += ["-c", str(lib_src), "-o", str(pic_obj)]
                lib_jobs.append(
                    compile_pool.CompileJob(
                        command=pic_command,
                        label=f"编译 {lib_id} (PIC)",
                        error=f"user lib PIC compile failed: {lib_id}",
                    )
                )
                lib_pic_objects.append(pic_obj)

    def _lib_progress(result: compile_pool.CompileResult, completed: int) -> None:
        report(
            2 + int(3 * completed / max(1, len(lib_jobs))),
            result.job.label,
        )

    lib_results = compile_pool.run_compiles(
        lib_jobs,
        workers=workers,
        cwd=out_dir,
        env=env,
        on_complete=_lib_progress,
    )
    _append_compile_log(log, lib_results)
    lib_failure = _first_compile_failure(lib_results)
    if lib_failure is not None:
        log_path.write_text("\n".join(log), encoding="utf-8")
        return _error(lib_failure.job.error, log_path=str(log_path))
    user_includes = _unique(user_includes)

    codegen_c.write_startup_header(
        build_dir,
        app_layout,
        [str(spec["id"]) for spec in user_specs],
    )
    embed_all = bool(build_cfg.get("embed_all_users"))
    embedded: set[str] = set()
    if not embed_all:
        embedded = {
            spec["id"] for spec in user_specs if spec.get("embed")
        }
        if not embedded and user_specs:
            embedded.add(
                "init"
                if any(spec["id"] == "init" for spec in user_specs)
                else user_specs[0]["id"]
            )

    crt0_obj = None
    crt0_pic_obj = None
    app_jobs: list[compile_pool.CompileJob] = []
    app_builds: list[dict] = []
    if user_crt0_path is not None:
        crt0_src = user_crt0_path
        if not crt0_src.is_file():
            return _error(f"user crt0 not found: {crt0_src}")
        crt0_obj = build_dir / "user-crt0.o"
        command = [compiler, *user_gc_cflags, *info_flags, "-c", str(crt0_src),
                   "-o", str(crt0_obj)]
        app_jobs.append(
            compile_pool.CompileJob(
                command=command,
                label="编译用户态 crt0",
                error="user crt0 compile failed",
            )
        )
        if need_pic_libs:
            crt0_pic_obj = build_dir / "user-crt0-pic.o"
            pic_command = [compiler, *user_gc_cflags, "-fPIC", *info_flags,
                           "-c", str(crt0_src), "-o", str(crt0_pic_obj)]
            app_jobs.append(
                compile_pool.CompileJob(
                    command=pic_command,
                    label="编译用户态 crt0 (PIC)",
                    error="user crt0 PIC compile failed",
                )
            )

    for app in user_specs:
        name = app["id"]
        app_generated = codegen_c.write_app(build_dir, name, app_layout)
        app_sources = app.get("sources") or [app["source"]]
        app_includes = [app_generated["include_dir"]]
        app_extra_includes = [
            Path(inc) for inc in app.get("include") or []
        ]
        if app.get("include_first"):
            app_includes.extend(app_extra_includes)
            app_includes.extend(user_includes)
        else:
            app_includes.extend(user_includes)
            app_includes.extend(app_extra_includes)
        user_objs: list[Path] = []
        pic_objs: list[Path] = []
        app_export_dynamic = bool(app.get("export_dynamic"))
        for source_index, user_app in enumerate(app_sources):
            user_src = Path(user_app)
            if not user_src.is_absolute():
                user_src = root / user_src
            if not user_src.is_file():
                return _error(f"user app not found: {user_src}")

            suffix = "" if len(app_sources) == 1 else f"-{source_index}"
            user_obj = build_dir / f"user-{name}{suffix}.o"
            is_cxx = user_src.suffix.lower() in (".cpp", ".cc", ".cxx")
            lang_flags = [
                *(USER_CXXFLAGS if is_cxx else []),
                *USER_CFLAGS,
            ]
            command = [compiler, *user_gc_cflags, *lang_flags, *info_flags]
            for include in app_includes:
                command += ["-I", str(include)]
            command += ["-c", str(user_src), "-o", str(user_obj)]
            app_jobs.append(
                compile_pool.CompileJob(
                    command=command,
                    label=f"编译用户态 {name}",
                    error=f"user app compile failed: {name}",
                )
            )
            user_objs.append(user_obj)
            if app_export_dynamic:
                pic_obj = build_dir / f"user-{name}-pic{suffix}.o"
                pic_command = [compiler, *user_gc_cflags, "-fPIC",
                               *lang_flags, *info_flags]
                for include in app_includes:
                    pic_command += ["-I", str(include)]
                pic_command += ["-c", str(user_src), "-o", str(pic_obj)]
                app_jobs.append(
                    compile_pool.CompileJob(
                        command=pic_command,
                        label=f"编译用户态 {name} (PIC)",
                        error=f"user app PIC compile failed: {name}",
                    )
                )
                pic_objs.append(pic_obj)

        for cfg_index, cfg_source in enumerate(app_generated.get("sources") or []):
            cfg_obj = build_dir / f"user-{name}-config-{cfg_index}.o"
            command = [compiler, *user_gc_cflags, *USER_CFLAGS, *info_flags]
            for include in app_includes:
                command += ["-I", str(include)]
            command += ["-c", str(cfg_source), "-o", str(cfg_obj)]
            app_jobs.append(
                compile_pool.CompileJob(
                    command=command,
                    label=f"编译用户态 {name}",
                    error=f"user app binding config compile failed: {name}",
                )
            )
            user_objs.append(cfg_obj)
            if app_export_dynamic:
                pic_obj = build_dir / f"user-{name}-config-{cfg_index}-pic.o"
                pic_command = [compiler, *user_gc_cflags, "-fPIC",
                               *USER_CFLAGS, *info_flags]
                for include in app_includes:
                    pic_command += ["-I", str(include)]
                pic_command += ["-c", str(cfg_source), "-o", str(pic_obj)]
                app_jobs.append(
                    compile_pool.CompileJob(
                        command=pic_command,
                        label=f"编译用户态 {name} (PIC)",
                        error=f"user app binding config PIC compile failed: {name}",
                    )
                )
                pic_objs.append(pic_obj)
        app_builds.append({
            "id": name,
            "objects": user_objs,
            "pic_objects": pic_objs,
            "export_dynamic": app_export_dynamic,
            "export_symbols": app.get("export_symbols") or [],
            "linker": app.get("linker"),
            "archives": app.get("archives") or [],
        })

    def _app_progress(result: compile_pool.CompileResult, completed: int) -> None:
        report(
            5 + int(5 * completed / max(1, len(app_jobs))),
            result.job.label,
        )

    app_results = compile_pool.run_compiles(
        app_jobs,
        workers=workers,
        cwd=out_dir,
        env=env,
        on_complete=_app_progress,
    )
    _append_compile_log(log, app_results)
    app_failure = _first_compile_failure(app_results)
    if app_failure is not None:
        log_path.write_text("\n".join(log), encoding="utf-8")
        return _error(app_failure.job.error, log_path=str(log_path))

    for app_build in app_builds:
        name = app_build["id"]
        export_dynamic = bool(app_build.get("export_dynamic"))
        export_symbols = app_build.get("export_symbols") or []
        user_objs = (
            app_build.get("pic_objects") if export_dynamic
            else app_build["objects"]
        )
        link_lib_objects = lib_pic_objects if export_dynamic else lib_objects
        link_crt0 = crt0_pic_obj if export_dynamic else crt0_obj
        user_elf = build_dir / f"user-{name}.elf"
        if gcc_mode:
            user_link = [compiler, *cflags, "-nostdlib", "-Wl,--gc-sections"]
            if export_dynamic:
                user_link += ["-pie"]
                if export_symbols:
                    user_link += [
                        f"-Wl,--export-dynamic-symbol={sym}"
                        for sym in export_symbols
                    ]
                else:
                    user_link += ["-Wl,--export-dynamic"]
        elif rust_lld:
            user_link = [rust_lld, "-flavor", "gnu"]
        else:
            user_link = [lld]
        if not gcc_mode:
            user_link += ["--gc-sections", "--strip-all"]
            if export_dynamic:
                user_link += ["-pie"]
                if export_symbols:
                    user_link += [
                        f"--export-dynamic-symbol={sym}"
                        for sym in export_symbols
                    ]
                else:
                    user_link += ["--export-dynamic"]
        app_linker = app_build.get("linker")
        chosen_ld = Path(app_linker) if app_linker else user_ld_path
        if app_linker and not chosen_ld.is_file():
            return _error(f"user app linker not found: {chosen_ld}")
        if chosen_ld is not None:
            user_link += ["-z", "max-page-size=4096", "-T", str(chosen_ld)]
        else:
            user_link += ["-Ttext=0x48000000", "-e", "_start"]
        if link_crt0:
            user_link.append(str(link_crt0))
        user_link += [str(obj) for obj in link_lib_objects]
        user_link += [str(obj) for obj in user_objs]
        for archive in app_build.get("archives") or []:
            archive_path = Path(archive)
            if not archive_path.is_file():
                return _error(f"user app archive not found: {archive_path}")
            user_link.append(str(archive_path))
        for archive_path in lib_archives:
            if not archive_path.is_file():
                return _error(f"user library archive not found: {archive_path}")
            user_link.append(str(archive_path))
        if builtins:
            user_link.append(builtins)
        user_link += ["-o", str(user_elf)]
        log.append("$ " + " ".join(user_link))
        user_link = _with_response_file(
            user_link, build_dir / f"user-{name}.rsp")
        proc = subprocess.run(user_link, cwd=out_dir, capture_output=True, text=True, env=env)
        log.append((proc.stdout or "") + (proc.stderr or ""))
        if proc.returncode != 0:
            log_path.write_text("\n".join(log), encoding="utf-8")
            return _error(f"user app link failed: {name}", log_path=str(log_path))

        data = user_elf.read_bytes()
        user_images[name] = data
        symbol = _embedded_app_symbol(name, embed_all, embedded)
        if symbol:
            user_c = build_dir / f"user-{name}_elf.c"
            _write_user_elf_c(user_c, symbol, data)
            sources.append(user_c)

    _write_kernel_apps_header(
        build_dir / "oa_kernel_apps.generated.h",
        user_specs,
        embed_all,
        embedded,
        app_layout.get("apps") or {},
    )
    if build_dir not in includes:
        includes.append(build_dir)

    report(10, "编译内核组件")
    kernel_jobs: list[compile_pool.CompileJob] = []
    for index, source in enumerate(sources):
        obj = build_dir / f"{index:02d}-{source.stem}.o"
        source_cflags = cflags
        if source.suffix.lower() == ".s":
            source_cflags = [
                flag for flag in cflags if flag != "-mgeneral-regs-only"
            ]
        command = [compiler, *source_cflags, *info_flags]
        for include in includes:
            command += ["-I", str(include)]
        command += ["-c", str(source), "-o", str(obj)]
        kernel_jobs.append(
            compile_pool.CompileJob(
                command=command,
                label=f"编译 {source.name}",
                error=f"{arch} compile failed: {source.name}",
            )
        )
        objects.append(obj)

    def _kernel_progress(result: compile_pool.CompileResult, completed: int) -> None:
        report(
            10 + int(80 * completed / max(1, len(kernel_jobs))),
            result.job.label,
        )

    kernel_results = compile_pool.run_compiles(
        kernel_jobs,
        workers=workers,
        cwd=out_dir,
        env=env,
        on_complete=_kernel_progress,
    )
    _append_compile_log(log, kernel_results)
    kernel_failure = _first_compile_failure(kernel_results)
    if kernel_failure is not None:
        log_path.write_text("\n".join(log), encoding="utf-8")
        return _error(kernel_failure.job.error, log_path=str(log_path))

    report(92, "链接内核")
    if gcc_mode:
        link_command = [
            compiler,
            *cflags,
            "-nostdlib",
            "-Wl,--gc-sections",
            "-T",
            str(linker),
            "-o",
            str(elf),
            *[str(o) for o in objects],
            "-lgcc",
        ]
    elif rust_lld:
        link_command = [
            rust_lld,
            "-flavor",
            "gnu",
            "-T",
            str(linker),
            "-o",
            str(elf),
            *[str(o) for o in objects],
        ]
        if builtins:
            link_command.append(builtins)
    else:
        link_command = [lld, "-T", str(linker), "-o", str(elf), *[str(o) for o in objects]]
        if builtins:
            link_command.append(builtins)
    log.append("$ " + " ".join(link_command))
    link_command = _with_response_file(
        link_command, build_dir / "kernel-link.rsp")
    proc = subprocess.run(link_command, cwd=out_dir, capture_output=True, text=True, env=env)
    log.append((proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode != 0:
        log_path.write_text("\n".join(log), encoding="utf-8")
        return _error(f"{arch} link failed", log_path=str(log_path))

    loader_cfg = boot_arch.get("uefi_loader") if isinstance(boot_arch, dict) else None
    load_kind = str((system.get("load") or {}).get("kind") or "")
    loader_path = None
    if loader_cfg or load_kind == "uefi":
        if not loader_cfg:
            log_path.write_text("\n".join(log), encoding="utf-8")
            return _error(
                "load.kind=uefi requires boot arm64 uefi_loader metadata",
                log_path=str(log_path),
            )
        report(94, "构建 ARM64 UEFI loader")
        loader_path, loader_error = _build_arm64_uefi_loader(
            root,
            boot_dir,
            boot,
            loader_cfg,
            env,
            out_dir,
            image_dir,
            log,
            workers,
            report_download,
        )
        if loader_error or loader_path is None:
            log_path.write_text("\n".join(log), encoding="utf-8")
            return _error(
                loader_error or "ARM64 UEFI loader build failed",
                log_path=str(log_path),
            )
        log.append(f"UEFI loader: {loader_path}")

    report(96, "生成镜像文件")
    esp32c3_flash = None
    esp32_flash = None
    flash_image_kind = str(build_cfg.get("flash_image") or "")
    if flash_image_kind == "esp32-c3":
        flash_error, esp32c3_flash = _build_esp32c3_image(
            boot_dir, elf, image_dir, log, env, out_dir
        )
        log_path.write_text("\n".join(log), encoding="utf-8")
        if flash_error:
            return _error(flash_error, log_path=str(log_path))
    elif flash_image_kind == "esp32":
        flash_error, esp32_flash = _build_esp32_image(
            boot_dir, elf, image_dir, log, env, out_dir
        )
        log_path.write_text("\n".join(log), encoding="utf-8")
        if flash_error:
            return _error(flash_error, log_path=str(log_path))
    elif objcopy:
        proc = subprocess.run(
            [objcopy, "-O", "binary", str(elf), str(bin_path)],
            cwd=out_dir,
            capture_output=True,
            text=True,
            env=env,
        )
        log.append("$ " + " ".join([objcopy, "-O", "binary", str(elf), str(bin_path)]))
        log.append((proc.stdout or "") + (proc.stderr or ""))
    log_path.write_text("\n".join(log), encoding="utf-8")

    qemu_name = {
        "arm": "qemu-system-arm",
        "riscv64": "qemu-system-riscv64",
        "riscv32": "qemu-system-riscv32",
        "xtensa": "qemu-system-xtensa",
        "x86": "qemu-system-i386",
        "x86_64": "qemu-system-x86_64",
    }.get(arch, "qemu-system-aarch64")
    if arch in ("xtensa", "riscv32"):
        qemu = (
            _which(env, qemu_name, _espressif_bin_dirs())
            or _which(env, qemu_name)
            or qemu_name
        )
    else:
        qemu = _which(env, qemu_name) or qemu_name
    edk2_aarch64 = None
    if arch == "arm64" and load_kind == "uefi" and system.get("target") != "metal":
        edk2_aarch64 = _find_edk2_aarch64(qemu)
        if not edk2_aarch64:
            log_path.write_text("\n".join(log), encoding="utf-8")
            return _error(
                "edk2-aarch64-code.fd not found for UEFI QEMU boot; "
                "install QEMU EDK2 AArch64 firmware or set OSA_EDK2_AARCH64",
                log_path=str(log_path),
            )
    try:
        run_configs = run_config_mod.resolve_run_configs(system.get("run") or {})
    except ValueError as exc:
        return _error(str(exc))
    run_cfg = run_configs.get("default") or {}
    oafs2_specs = []
    for item in build_cfg.get("oafs2_files") or []:
        if not isinstance(item, dict):
            continue
        name = str(item.get("path") or "").strip("/")
        source = item.get("source")
        if not name or not source:
            continue
        source_path = Path(str(source))
        if not source_path.is_absolute():
            source_path = root / source_path
        if not source_path.is_file():
            return _error(f"oafs2_files source not found: {source_path}")
        oafs2_specs.append((name, source_path))
    min_sizes = {}
    if oafs2_specs:
        need_blocks = OAFS2_DATA_START_LBA - 2048 + OAFS2_ROOT_DIR_BLOCKS
        for _name, source_path in oafs2_specs:
            size = source_path.stat().st_size
            need_blocks += (size + 511) // 512
        need_bytes = need_blocks * 512
        for disk in run_cfg.get("disks") or []:
            for fmt in disk.get("formats") or []:
                if fmt.get("type") == "oafs2" and disk.get("file"):
                    min_sizes[str(disk["file"])] = need_bytes
                    break
            if min_sizes:
                break
    _create_disks(image_dir, run_cfg, min_sizes)
    if oafs2_specs:
        for disk in run_cfg.get("disks") or []:
            if any(fmt.get("type") == "oafs2" for fmt in disk.get("formats") or []):
                disk_path = image_dir / str(disk.get("file") or "")
                if disk_path.is_file():
                    format_oafs2_sources(disk_path, oafs2_specs)
                    break
    try:
        ext2_files = []
        for file_spec in build_cfg.get("ext2_files") or []:
            size = int(file_spec.get("size") or 0)
            if size < 0 or not file_spec.get("path"):
                continue
            pattern = str(file_spec.get("pattern") or "").encode("utf-8")
            if pattern:
                data = (pattern * ((size + len(pattern) - 1) // len(pattern)))[:size]
            else:
                data = bytes(size)
            ext2_files.append({"path": file_spec["path"], "data": data})
        for generated in image_config.image_config_files(
                system, assembly_plan, run_cfg, app_layout):
            ext2_files.append({
                "path": generated["path"],
                "data": generated["data"],
            })
        _install_user_files(
            image_dir,
            run_cfg,
            user_images,
            (build_cfg.get("user_files") or []) + ext2_files,
            root=root,
        )
        if load_kind == "uefi" and system.get("target") == "metal":
            expanded = _expand_user_files(
                Path(root or Path.cwd()), user_images,
                (build_cfg.get("user_files") or []) + ext2_files,
            )
            for rel_path, data in expanded:
                rel_path = rel_path.lstrip("/")
                if not rel_path or rel_path.startswith("EFI/") or rel_path == "kernel.elf":
                    continue
                dest = image_dir / rel_path
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(data)
    except Exception as exc:
        return _error(f"user file install failed: {exc}")
    if load_kind == "uefi":
        kernel_name = str((system.get("load") or {}).get("file") or "kernel.elf")
    else:
        kernel_name = run_cfg.get("kernel", "firmware.elf")
    if kernel_name != "firmware.elf":
        shutil.copyfile(elf, image_dir / kernel_name)
    if load_kind == "uefi" and loader_path is None:
        log_path.write_text("\n".join(log), encoding="utf-8")
        return _error("UEFI ESP image requires a built BOOTAA64.EFI", log_path=str(log_path))
    if system.get("target") == "metal":
        load_kind = (system.get("load") or {}).get("kind")
        if load_kind == "luckfox-sd":
            try:
                _build_luckfox_sd_image(
                    boot_dir, image_dir, run_cfg, system.get("load") or {})
            except Exception as exc:
                return _error(f"Luckfox SD image failed: {exc}")
        elif load_kind == "t113-sd":
            try:
                _build_t113_sd_image(
                    boot_dir, image_dir, run_cfg, system.get("load") or {})
            except Exception as exc:
                return _error(f"T113 SD image failed: {exc}")
    run_script = None
    run_scripts: dict[str, str] = {}
    if system.get("target") != "metal":
        run_script, run_scripts, run_configs = _write_run_scripts(
            image_dir,
            qemu,
            system.get("run") or {},
            arch=arch,
            load_cfg=system.get("load") or {},
            edk2_aarch64=edk2_aarch64,
        )
        run_cfg = run_configs.get("default") or run_cfg

    manifest = {
        "apiVersion": "osa/v0",
        "kind": "FirmwareImage",
        "system": system["metadata"]["name"],
        "version": system["metadata"]["version"],
        "target": system["target"],
        "family": plan["family"],
        "toolchain": plan["toolchain"],
        "platform": platform.get("id"),
        "arch": platform.get("arch"),
        "boot": boot_id,
        "topology": (family.get("build") or {}).get("topology"),
        "image": kernel_name,
        "binary": "firmware.bin",
        "loader": "EFI/BOOT/BOOTAA64.EFI" if load_kind == "uefi" else None,
        "kernel": kernel_name if load_kind == "uefi" else None,
        "bios": edk2_aarch64,
        "run": run_script,
        "run_config": run_cfg,
        "run_configs": run_configs,
        "run_scripts": run_scripts,
        "qemu": qemu,
        "verify": system.get("verify") or {},
        "built": built,
    }
    report(100, "完成")
    load_cfg = system.get("load") or {}
    if load_cfg.get("kind") == "uefi":
        has_user_files = bool((system.get("build") or {}).get("user_files"))
        manifest["load"] = {
            "interface": "uefi",
            "binary": "EFI/BOOT/BOOTAA64.EFI",
            "loader": "EFI/BOOT/BOOTAA64.EFI",
            "kernel": kernel_name,
            "address": str(load_cfg.get("address") or "0xF1000000"),
            "note": (
                "copy EFI/, kernel.elf, apps/, etc/ and usr/ from the image "
                "directory to the root of a single FAT32 partition, disable "
                "Secure Boot and boot EFI/BOOT/BOOTAA64.EFI"
                if has_user_files
                else "copy EFI/BOOT/BOOTAA64.EFI and kernel.elf to the FAT32 ESP, "
                "disable Secure Boot and boot BOOTAA64.EFI"
            ),
        }
    if system.get("target") == "metal":
        expect = (system.get("verify") or {}).get("expect") or []
        if esp32c3_flash is not None:
            port = str(esp32c3_flash["port"])
            baud = int(esp32c3_flash["baud"])
            chip = str(esp32c3_flash["chip"])
            manifest["load"] = {
                "interface": "esptool",
                "chip": chip,
                "port": port,
                "baud": baud,
                "offset": "0x0",
                "binary": "firmware.bin",
                "note": (
                    f"esptool.py --chip {chip} -p {port} -b {baud} "
                    "write_flash 0x0 firmware.bin"
                ),
            }
            load_lines = [
                f"OS-Anything ESP32-C3 image: {system['metadata']['name']}@{system['metadata']['version']}",
                "",
                "Flash over ESP32-C3 USB Serial/JTAG:",
                f"  esptool.py --chip {chip} -p {port} -b {baud} write_flash 0x0 firmware.bin",
                "  layout: bootloader 0x0, partition-table 0x8000, app 0x10000",
                "  (hold BOOT and tap RESET if the port is not detected)",
                "",
                "Serial monitor:",
                f"  screen {port} 115200",
                "",
                "Expected serial output:",
            ]
        elif esp32_flash is not None:
            port = str(esp32_flash["port"])
            baud = int(esp32_flash["baud"])
            chip = str(esp32_flash["chip"])
            manifest["load"] = {
                "interface": "esptool",
                "chip": chip,
                "port": port,
                "baud": baud,
                "offset": "0x0",
                "binary": "firmware.bin",
                "note": (
                    f"esptool.py --chip {chip} -p {port} -b {baud} "
                    "write_flash 0x1000 bootloader.bin 0x10000 partition-table.bin 0x20000 app.bin"
                ),
            }
            load_lines = [
                f"OS-Anything ESP32 image: {system['metadata']['name']}@{system['metadata']['version']}",
                "",
                "Flash over classic ESP32 CH340 USB-TTL:",
                "  enter download mode (DTR=GPIO0 low + RTS reset, or hold BOOT and tap RESET)",
                f"  esptool.py --chip esp32 -p {port} -b {baud} --before no_reset "
                "write_flash 0x1000 bootloader.bin 0x10000 partition-table.bin 0x20000 app.bin",
                "  layout: bootloader 0x1000, partition-table 0x10000, app 0x20000",
                "  merged firmware.bin can be written at 0x0",
                "",
                "Serial monitor:",
                f"  screen {port} 115200",
                "",
                "Expected serial output:",
            ]
        elif load_cfg.get("kind") == "t113-sd":
            address = str(load_cfg.get("address") or "0x41000000")
            manifest["load"] = {
                "interface": "allwinner-sd",
                "binary": "sdcard.img",
                "firmware": "firmware.bin",
                "address": address,
                "partitions": {
                    "mbr": 0,
                    "uboot": 16,
                    "oafs2": 2048,
                    "fat32": 16384,
                    "ext2": 114688,
                },
                "asset_uboot": "assets/u-boot-sunxi-with-spl.bin",
                "flash_method": "allwinner-fel",
                "note": "write sdcard.img to microSD or use osa flash over Allwinner FEL",
            }
            load_lines = [
                f"OS-Anything T113 image: {system['metadata']['name']}@{system['metadata']['version']}",
                "",
                "microSD card (Allwinner SPL + U-Boot + OS-Anything):",
                "  macOS:  diskutil list; diskutil unmountDisk /dev/diskN",
                "          sudo dd if=sdcard.img of=/dev/rdiskN bs=1m conv=fsync",
                "  Linux:  sudo dd if=sdcard.img of=/dev/sdX bs=1m conv=fsync",
                "  Windows: write sdcard.img with balenaEtcher or Rufus",
                "  partition layout: MBR@0, U-Boot 8K, oafs 7M@1M,",
                "                    fat 48M@8M, ext2 32M@56M",
                "  /fat root carries firmware.bin and boot.scr; U-Boot bootcmd:",
                f"    fatload mmc 0:1 {address} firmware.bin && go {address}",
                "",
                "Direct flash over USB Allwinner FEL (no SD card swap):",
                f"  osa flash --system {system['metadata']['name']}",
                "  (enter FEL: hold BOOT/FEL while powering on, or boot with no SD)",
                "",
                "Console: UART0 (PE2/PE3, 115200 8N1, USB-TTL RX/TX crossed)",
                "",
                "Expected serial output:",
            ]
        elif load_cfg.get("kind") == "luckfox-sd":
            address = str(load_cfg.get("address") or "0x02000000")
            manifest["load"] = {
                "interface": "rockchip-sd",
                "binary": "sdcard.img",
                "firmware": "firmware.bin",
                "address": address,
                "partitions": LUCKFOX_ENV_PARTS,
                "asset_idblock": "assets/idblock.img",
                "asset_uboot": "assets/uboot.img",
                "note": "write sdcard.img to a microSD card, boot on Luckfox Pico Mini",
            }
            load_lines = [
                f"OS-Anything Luckfox image: {system['metadata']['name']}@{system['metadata']['version']}",
                "",
                "microSD card (Rockchip SPL + U-Boot + OS-Anything):",
                "  macOS:  diskutil list; diskutil unmountDisk /dev/diskN",
                "          sudo dd if=sdcard.img of=/dev/rdiskN bs=1m conv=fsync",
                "  Linux:  sudo dd if=sdcard.img of=/dev/sdX bs=1m conv=fsync",
                "  Windows: write sdcard.img with balenaEtcher or Rufus",
                "  partition layout: env 32K@0, idblock 512K@32K, uboot 480K@544K,",
                "                    oafs 7M@1M, fat 48M@8M, ext2 32M@56M",
                "  /fat root carries firmware.bin; U-Boot bootcmd:",
                "    mmc dev 1; fatload mmc 1:5 0x02000000 firmware.bin && go 0x02000000",
                "",
                "Console: UART2 (115200 8N1, USB-TTL RX/TX crossed)",
                "",
                "Expected serial output:",
            ]
        elif load_cfg.get("kind") == "uefi":
            kernel_file = str(load_cfg.get("file") or "kernel.elf")
            address = str(load_cfg.get("address") or "0xF1000000")
            has_user_files = bool(
                (system.get("build") or {}).get("user_files")
            )
            load_lines = [
                f"OS-Anything SC8280XP UEFI image: {system['metadata']['name']}@{system['metadata']['version']}",
                "",
                "FAT32 SD card layout (single FAT32 partition):",
                "  /EFI/BOOT/BOOTAA64.EFI  (UEFI loader)",
                f"  /{kernel_file}  (microkernel ELF, loaded at {address})",
            ]
            if has_user_files:
                load_lines.extend([
                    "  /apps/      (ewokos-nsh desktop TSX apps)",
                    "  /etc/      (desk config)",
                    "  /usr/      (fonts, wallpapers)",
                ])
            load_lines.extend([
                "",
                "1. Disable Secure Boot in firmware setup.",
                (
                    "2. Copy EFI/, kernel.elf, apps/, etc/ and usr/ from this image directory"
                    if has_user_files
                    else "2. Copy EFI/BOOT/BOOTAA64.EFI and the kernel ELF to the root of"
                ),
                (
                    "   to the root of one FAT32 SD/USB partition."
                    if has_user_files
                    else "   a FAT32 USB ESP."
                ),
                "3. Insert the USB card reader / SD card and boot BOOTAA64.EFI from",
                "   the firmware boot menu.",
                "4. The loader reserves the kernel window, reads /kernel.elf, exits boot",
                "   services and jumps to EL1 with MMU/caches off.",
                "5. The microkernel starts usb (SC8280XP xHCI + Himax touch),",
                "   mounts the same FAT32 partition as /fat and binds /apps, /etc/desk",
                "   and /usr/system before launching ewokos-nsh.",
                "",
                "Console: UART17 GENI TX @ 0x00884000 115200 8N1 (firmware-initialized, TX-only)",
                "Display: fallback linear FB 0xC6200000, 1600x2560 stride 6400 ARGB8888 (portrait; GOP reports 2560x1600)",
                "",
                "Expected serial output:",
            ])
        elif load_cfg.get("kind") == "rpi-firmware":
            load_file = str(load_cfg.get("file") or "kernel8.img")
            load_path = image_dir / load_file
            if objcopy:
                proc = subprocess.run(
                    [objcopy, "-O", "binary", str(elf), str(load_path)],
                    cwd=out_dir,
                    capture_output=True,
                    text=True,
                    env=env,
                )
                log.append("$ " + " ".join(
                    [objcopy, "-O", "binary", str(elf), str(load_path)]))
                log.append((proc.stdout or "") + (proc.stderr or ""))
                log_path.write_text("\n".join(log), encoding="utf-8")
                if proc.returncode != 0:
                    return _error("Raspberry Pi kernel image objcopy failed",
                                  log_path=str(log_path))
            else:
                shutil.copyfile(bin_path, load_path)
            config_path = image_dir / "config.txt"
            config_path.write_text(
                "\n".join([
                    "# OS-Anything Raspberry Pi 5",
                    "arm_64bit=1",
                    f"kernel={load_file}",
                    "kernel_address=" +
                    str(load_cfg.get("address") or "0x80000"),
                    "enable_uart=1",
                ]) + "\n",
                encoding="utf-8",
            )
            manifest["load"] = {
                "interface": "rpi-firmware",
                "address": str(load_cfg.get("address") or "0x80000"),
                "binary": load_file,
                "config": "config.txt",
                "note": "copy config.txt and the raw binary to the boot partition",
            }
            load_lines = [
                f"OS-Anything Raspberry Pi 5 image: {system['metadata']['name']}@{system['metadata']['version']}",
                "",
                "Raspberry Pi 5 firmware:",
                f"  copy {load_file} to the boot partition",
                "  config.txt:",
                "    arm_64bit=1",
                f"    kernel={load_file}",
                f"    kernel_address={load_cfg.get('address') or '0x80000'}",
                "    enable_uart=1",
                "    uart_2ndstage=1",
                "",
                "Expected serial output:",
            ]
        else:
            address = str(load_cfg.get("address") or "0x40000000")
            binary = str(load_cfg.get("file") or "firmware.bin")
            manifest["load"] = {
                "interface": "uboot",
                "address": address,
                "binary": binary,
                "note": f"load the binary at {address}, then `go {address}`",
            }
            load_lines = [
                f"OS-Anything metal image: {system['metadata']['name']}@{system['metadata']['version']}",
                "",
                "U-Boot (YMODEM):",
                f"  loady {address}",
                f"  <send {binary} with ymodem>",
                f"  go {address}",
                "",
                "U-Boot (FAT boot partition):",
                f"  fatload mmc 0:1 {address} {binary}",
                f"  go {address}",
                "",
                "Expected serial output:",
            ]
        load_lines.extend(f"  {line}" for line in expect)
        (image_dir / "LOAD.txt").write_text("\n".join(load_lines) + "\n", encoding="utf-8")
    manifest_path = image_dir / "manifest.yml"
    util.save_yaml(manifest_path, manifest)
    fingerprint_path = out_dir / "build" / "fingerprint.txt"
    fingerprint_path.parent.mkdir(parents=True, exist_ok=True)
    fingerprint_path.write_text(fingerprint + "\n", encoding="utf-8")

    return {
        "ok": True,
        "built": built,
        "skipped": 0,
        "errors": [],
        "cached": False,
        "manifest": manifest,
        "manifest_path": str(manifest_path),
        "image_dir": str(image_dir),
        "launcher": None,
    }


def _error(message: str, log_path: str | None = None) -> dict:
    return {
        "ok": False,
        "built": 0,
        "skipped": 0,
        "errors": [message],
        "manifest": {},
        "manifest_path": None,
        "image_dir": None,
        "log": log_path,
    }
