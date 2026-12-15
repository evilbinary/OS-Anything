# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-15
#
# Profile `devices:` resolution and validation.
#
# The profile schema is intentionally small (KISS):
#   devices.<name>:
#     interfaces: [block.v1]
#     driver: virtio-blk@0.1.0     # optional for service-only providers
#     target: vfs | kernel         # direct/kernel binding
#     process: block               # ipc binding (must exist in user_apps)
#     needs: [lower-device]        # optional stacked/manager dependency
#
# Derived data (device_id, endpoint, driver instance) is not written by the
# profile.  C code generation lives in devicegen.py.

from __future__ import annotations

from pathlib import Path

from . import spec

OA_DEVICE_ENDPOINT_BASE = 8
OA_DEVICE_ENDPOINT_MAX = 16

FS_IDS = {"oafs2": 1, "fat32": 2, "ext2": 3}


class DeviceError(ValueError):
    pass


def _split_ref(ref: str) -> tuple[str, str | None]:
    text = str(ref).strip()
    if "@" in text:
        name, version = text.split("@", 1)
    else:
        name, version = text, None
    name = name.rstrip("/")
    if name.startswith("components/"):
        parts = name.split("/")
        name = "/".join(parts[-2:]) if len(parts) >= 3 else parts[-1]
    return name, version


def symbol_name(text: str) -> str:
    return "".join(ch if ch.isalnum() else "_" for ch in text)


def driver_ops_symbol(component_id: str) -> str:
    return f"{symbol_name(component_id)}_driver_ops"


def _user_app_ids(system: dict) -> list[str]:
    build = system.get("build") or {}
    raw = build.get("user_apps")
    if raw is None:
        raw = system.get("apps") or []
    ids: list[str] = []
    for entry in raw:
        if isinstance(entry, str):
            ids.append(entry)
        elif isinstance(entry, dict):
            app_id = entry.get("id") or entry.get("component")
            if app_id:
                ids.append(str(app_id))
    return ids


def _check_driver(root: Path, driver_ref: str, interfaces: list[str]) -> tuple[str, str | None]:
    driver_id, version = _split_ref(driver_ref)
    try:
        component = spec.load_component(root, driver_id)
    except Exception as exc:
        raise DeviceError(str(exc)) from exc
    if version and component.get("version") != version:
        raise DeviceError(
            f"device driver version mismatch: {driver_id}@{version}, "
            f"available {component.get('version')}"
        )
    role = component.get("role")
    if role not in ("driver",):
        raise DeviceError(
            f"device driver {driver_id} has role={role}, expected driver"
        )
    provided = set(str(item) for item in component.get("provides") or [])
    missing = [iface for iface in interfaces if iface not in provided]
    if missing:
        raise DeviceError(
            f"driver {driver_id} does not provide {', '.join(missing)}"
        )
    return driver_id, version


def resolve(root: Path, system: dict) -> tuple[dict, dict, dict]:
    """Validate and resolve profile devices/block config.

    Returns (devices, processes, block_config).
    """
    root = Path(root)
    raw = system.get("devices")
    block_cfg = _resolve_block(root, system, raw)
    if raw is None:
        return {}, {}, block_cfg
    if not isinstance(raw, dict):
        raise DeviceError("devices must be a mapping keyed by device name")

    apps = _user_app_ids(system)
    app_set = set(apps)
    devices: dict[str, dict] = {}
    process_endpoints: dict[str, int] = {}
    process_device_counts: dict[str, int] = {}
    driver_instances: dict[str, int] = {}
    next_endpoint = OA_DEVICE_ENDPOINT_BASE

    for name, entry in raw.items():
        if not isinstance(entry, dict):
            raise DeviceError(f"device {name}: entry must be a mapping")
        interfaces = entry.get("interfaces")
        if not isinstance(interfaces, list) or not interfaces:
            raise DeviceError(f"device {name}: interfaces must be a non-empty list")
        interfaces = [str(item) for item in interfaces]
        for iface in interfaces:
            try:
                spec.load_interface(root, iface)
            except Exception as exc:
                raise DeviceError(f"device {name}: {exc}") from exc

        target = entry.get("target")
        process = entry.get("process")
        if target is not None and process is not None:
            raise DeviceError(f"device {name}: target and process are mutually exclusive")
        if target is None and process is None:
            raise DeviceError(f"device {name}: needs target or process")
        if target == "kernel":
            binding = "kernel"
        elif target is not None:
            binding = "direct"
            if str(target) not in app_set:
                raise DeviceError(
                    f"device {name}: target {target!r} is not a build.user_apps id"
                )
        else:
            binding = "ipc"
            if str(process) not in app_set:
                raise DeviceError(
                    f"device {name}: process {process!r} is not a build.user_apps id"
                )

        driver_ref = entry.get("driver")
        driver_id = None
        driver_version = None
        if driver_ref:
            driver_id, driver_version = _check_driver(
                root, str(driver_ref), interfaces
            )
        elif binding in ("direct", "kernel"):
            raise DeviceError(f"device {name}: direct/kernel binding requires driver")

        needs = entry.get("needs") or []
        if not isinstance(needs, list):
            raise DeviceError(f"device {name}: needs must be a list")
        needs = [str(item) for item in needs]

        endpoint = 0
        device_id = 0
        if binding == "ipc":
            proc = str(process)
            if proc not in process_endpoints:
                if next_endpoint >= OA_DEVICE_ENDPOINT_MAX:
                    raise DeviceError(
                        "too many device processes; increase OA_IPC_MAX_ENDPOINTS"
                    )
                process_endpoints[proc] = next_endpoint
                next_endpoint += 1
                process_device_counts[proc] = 0
            endpoint = process_endpoints[proc]
            device_id = process_device_counts[proc]
            process_device_counts[proc] += 1

        driver_instance = 0
        if driver_id is not None:
            driver_instance = driver_instances.get(driver_id, 0)
            driver_instances[driver_id] = driver_instance + 1

        devices[str(name)] = {
            "name": str(name),
            "interfaces": interfaces,
            "driver": driver_id,
            "driver_version": driver_version,
            "binding": binding,
            "target": str(target) if target is not None else None,
            "process": str(process) if process is not None else None,
            "needs": needs,
            "endpoint": endpoint,
            "device_id": device_id,
            "driver_instance": driver_instance,
        }

    for name, info in devices.items():
        for need in info["needs"]:
            if need not in devices:
                raise DeviceError(f"device {name}: needs unknown device {need!r}")
    _check_cycles(devices)

    processes: dict[str, dict] = {}
    for name, info in devices.items():
        proc = info.get("process")
        if not proc:
            continue
        entry = processes.setdefault(
            proc,
            {
                "name": proc,
                "endpoint": info["endpoint"],
                "devices": [],
                "drivers": [],
            },
        )
        entry["devices"].append(name)
        if info.get("driver") and info["driver"] not in entry["drivers"]:
            entry["drivers"].append(info["driver"])
    return devices, processes, block_cfg


def _resolve_block(root: Path, system: dict, raw_devices) -> dict:
    block = system.get("block") or {}
    if not isinstance(block, dict):
        raise DeviceError("block must be a mapping")
    mounts = block.get("mounts") or []
    if not isinstance(mounts, list):
        raise DeviceError("block.mounts must be a list")
    out = []
    for index, mount in enumerate(mounts):
        if not isinstance(mount, dict):
            raise DeviceError(f"block.mounts[{index}] must be a mapping")
        path = str(mount.get("path") or "")
        device = str(mount.get("device") or "")
        fs_name = str(mount.get("fs") or "")
        if not path.startswith("/"):
            raise DeviceError(f"block.mounts[{index}]: path must be absolute")
        if fs_name not in FS_IDS:
            raise DeviceError(
                f"block.mounts[{index}]: fs must be one of {', '.join(FS_IDS)}"
            )
        if raw_devices is not None:
            if not isinstance(raw_devices, dict) or device not in raw_devices:
                raise DeviceError(
                    f"block.mounts[{index}]: device {device!r} is not in devices"
                )
            info = raw_devices.get(device) or {}
            if "block.v1" not in (info.get("interfaces") or []):
                raise DeviceError(
                    f"block.mounts[{index}]: device {device!r} lacks block.v1"
                )
        out.append(
            {
                "path": path,
                "device": device,
                "fs": fs_name,
                "fs_id": FS_IDS[fs_name],
            }
        )
    return {"mounts": out}


def _check_cycles(devices: dict[str, dict]) -> None:
    state: dict[str, int] = {}

    def visit(name: str, stack: list[str]) -> None:
        mark = state.get(name, 0)
        if mark == 1:
            raise DeviceError(
                "device dependency cycle: " + " -> ".join([*stack, name])
            )
        if mark == 2:
            return
        state[name] = 1
        for need in devices[name].get("needs") or []:
            visit(need, [*stack, name])
        state[name] = 2

    for name in devices:
        visit(name, [])


def app_driver_components(devices: dict, app_id: str) -> list[str]:
    """Drivers whose sources must be linked into an app."""
    out: list[str] = []
    for info in devices.values():
        if info.get("binding") == "direct" and info.get("target") == app_id:
            driver = info.get("driver")
        elif info.get("binding") == "ipc" and info.get("process") == app_id:
            driver = info.get("driver")
        else:
            continue
        if driver and driver not in out:
            out.append(driver)
    return out
