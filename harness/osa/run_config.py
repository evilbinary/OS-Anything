# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-20
#
# QEMU run-config resolution: profile run.configs overlays, CLI overrides and
# direct interactive QEMU argv construction.

from __future__ import annotations

import copy
import os
import re
from collections.abc import Iterable
from pathlib import Path

RUN_CONFIG_NAME_RE = re.compile(r"^[A-Za-z][A-Za-z0-9_-]*$")
RUN_CONFIG_LAUNCH_KEYS = frozenset(
    {
        "machine",
        "cpu",
        "memory",
        "kernel",
        "serial",
        "display",
        "extra_args",
    }
)
RUN_SERIAL_VALUES = ("stdio", "none")
RUN_DISPLAY_VALUES = ("none", "gtk", "sdl", "cocoa", "dbus", "curses")

QEMU_ARCH_BINARIES = {
    "arm": "qemu-system-arm",
    "riscv64": "qemu-system-riscv64",
    "riscv32": "qemu-system-riscv32",
    "xtensa": "qemu-system-xtensa",
    "x86": "qemu-system-i386",
    "x86_64": "qemu-system-x86_64",
    "arm64": "qemu-system-aarch64",
}


def qemu_binary_name(arch: str | None) -> str:
    return QEMU_ARCH_BINARIES.get(str(arch or ""), "qemu-system-aarch64")


def _validate_name(name: str) -> None:
    if not RUN_CONFIG_NAME_RE.match(name):
        raise ValueError(
            f"run.configs: invalid config name '{name}' "
            "(use letters, digits, '_' or '-', starting with a letter)"
        )
    if name == "default":
        raise ValueError("run.configs: name 'default' is reserved")


def _validate_launch_override(name: str, override: dict) -> None:
    unknown = sorted(set(override) - RUN_CONFIG_LAUNCH_KEYS)
    if unknown:
        raise ValueError(
            f"run.configs.{name}: unsupported key(s): {', '.join(unknown)}"
        )
    if "extra_args" in override:
        extra = override["extra_args"]
        if extra is None:
            pass
        elif not isinstance(extra, list):
            raise ValueError(f"run.configs.{name}.extra_args must be a list")
        else:
            for item in extra:
                if not isinstance(item, str):
                    raise ValueError(
                        f"run.configs.{name}.extra_args items must be strings"
                    )
    if "display" in override and override["display"] not in RUN_DISPLAY_VALUES:
        raise ValueError(
            f"run.configs.{name}.display must be one of: "
            + ", ".join(RUN_DISPLAY_VALUES)
        )
    if "serial" in override and override["serial"] not in RUN_SERIAL_VALUES:
        raise ValueError(
            f"run.configs.{name}.serial must be one of: "
            + ", ".join(RUN_SERIAL_VALUES)
        )


def resolve_run_configs(run: dict | None) -> dict[str, dict]:
    """Return {'default': base, '<name>': merged, ...} for a profile run block.

    Named configs are launch-parameter overlays.  Scalar fields replace the
    base value; ``extra_args`` is appended to the base list.
    """
    run = run or {}
    if not isinstance(run, dict):
        raise ValueError("run must be a mapping")
    base = {
        str(key): copy.deepcopy(value)
        for key, value in run.items()
        if key != "configs"
    }
    configs = run.get("configs")
    resolved: dict[str, dict] = {"default": copy.deepcopy(base)}
    if configs is None:
        return resolved
    if not isinstance(configs, dict):
        raise ValueError("run.configs must be a mapping")
    for raw_name, override in configs.items():
        name = str(raw_name)
        _validate_name(name)
        if override is None:
            override = {}
        if not isinstance(override, dict):
            raise ValueError(f"run.configs.{name} must be a mapping")
        _validate_launch_override(name, override)
        merged = copy.deepcopy(base)
        for key, value in override.items():
            if key == "extra_args":
                extra = [] if value is None else list(value)
                merged["extra_args"] = list(base.get("extra_args") or []) + extra
            else:
                merged[key] = copy.deepcopy(value)
        resolved[name] = merged
    return resolved


def select_run_config(configs: dict[str, dict], name: str | None) -> tuple[str, dict]:
    key = name or "default"
    if key not in configs:
        available = ", ".join(sorted(configs))
        raise ValueError(
            f"unknown run config '{key}'; available run configs: {available}"
        )
    return key, copy.deepcopy(configs[key])


def validate_display(value: str) -> str:
    if value not in RUN_DISPLAY_VALUES:
        raise ValueError(
            f"invalid display backend '{value}'; choose one of: "
            + ", ".join(RUN_DISPLAY_VALUES)
        )
    return value


def validate_serial(value: str) -> str:
    if value not in RUN_SERIAL_VALUES:
        raise ValueError(
            f"invalid serial mode '{value}'; choose one of: "
            + ", ".join(RUN_SERIAL_VALUES)
        )
    return value


def apply_run_overrides(
    config: dict,
    *,
    display: str | None = None,
    serial: str | None = None,
    qemu_args: Iterable[str] | None = None,
) -> dict:
    out = copy.deepcopy(config)
    if display is not None:
        out["display"] = validate_display(display)
    if serial is not None:
        out["serial"] = validate_serial(serial)
    extra_args = list(qemu_args or [])
    if extra_args:
        out["extra_args"] = list(out.get("extra_args") or []) + extra_args
    return out


def _find_aarch64_edk2(qemu: str, bios: str | None = None) -> str | None:
    candidates: list[Path] = []
    if bios:
        candidates.append(Path(bios))
    override = os.environ.get("OSA_EDK2_AARCH64")
    if override:
        candidates.append(Path(override))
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


def qemu_argv(
    image_dir: Path,
    qemu: str,
    run_cfg: dict,
    arch: str | None = None,
    load_cfg: dict | None = None,
    bios: str | None = None,
) -> list[str]:
    """Build the QEMU argv for direct interactive execution."""
    image_dir = Path(image_dir)
    machine = str(run_cfg.get("machine") or "virt")
    args: list[str] = [str(qemu), "-M", machine]
    cpu = run_cfg.get("cpu")
    if cpu is None and arch not in ("xtensa", "riscv32"):
        cpu = "cortex-a53"
    if cpu:
        args.extend(["-cpu", str(cpu)])
    memory = run_cfg.get("memory")
    if memory is None and arch not in ("xtensa", "riscv32"):
        memory = "1G"
    if memory:
        args.extend(["-m", str(memory)])
    uefi_boot = str((load_cfg or {}).get("interface") or "") == "uefi"
    if uefi_boot:
        edk2 = _find_aarch64_edk2(str(qemu), bios)
        if not edk2:
            raise ValueError(
                "edk2-aarch64-code.fd not found for UEFI QEMU run "
                "(install QEMU EDK2 AArch64 firmware or set OSA_EDK2_AARCH64)"
            )
        args.extend(["-bios", edk2])
    else:
        kernel = str(run_cfg.get("kernel") or "firmware.elf")
        args.extend(["-kernel", str(image_dir / kernel)])
    extra_list = [str(item) for item in (run_cfg.get("extra_args") or [])]
    for disk in run_cfg.get("disks") or []:
        interface = str(disk.get("interface") or "virtio")
        disk_id = str(disk.get("id") or "blk")
        name = disk.get("file")
        if not name:
            continue
        if interface == "sd":
            args.extend(
                [
                    "-drive",
                    (
                        f"if=sd,id={disk_id},file={image_dir / str(name)},"
                        "format=raw"
                    ),
                ]
            )
            continue
        if interface != "virtio":
            continue
        cache = str(disk.get("cache") or "writethrough")
        args.extend(
            [
                "-drive",
                (
                    f"file={image_dir / str(name)},if=none,format=raw,"
                    f"id={disk_id},cache={cache}"
                ),
                "-device",
                f"virtio-blk-device,drive={disk_id}",
            ]
        )
    if uefi_boot:
        # Attach the ESP directory after user disks so virtio-blk instance 0
        # is the profile's data disk; EDK2 still finds the ESP on the later
        # removable block device.
        args.extend(
            [
                "-drive",
                f"file=fat:rw:{image_dir},format=raw,if=virtio",
            ]
        )
    if arch in ("xtensa", "riscv32"):
        if arch == "riscv32" and not any(
            item.startswith("-icount") for item in extra_list
        ):
            args.extend(["-icount", "3"])
        args.extend(extra_list)
        args.append("-nographic")
    else:
        serial = str(run_cfg.get("serial") or "stdio")
        serial_arg = "mon:stdio" if serial == "stdio" else serial
        display = str(run_cfg.get("display") or "none")
        args.extend(
            [
                "-serial",
                serial_arg,
                "-display",
                display,
                "-no-reboot",
            ]
        )
        args.extend(extra_list)
    return args
