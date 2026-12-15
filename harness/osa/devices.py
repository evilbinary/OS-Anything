# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-15
#
# Profile `devices:` resolution and deterministic code generation.
#
# The profile schema is intentionally small (KISS):
#   devices.<name>:
#     interfaces: [block.v1]
#     driver: virtio-blk@0.1.0     # optional for service-only providers
#     target: vfs | kernel         # direct/kernel binding
#     process: block               # ipc binding (must exist in user_apps)
#     needs: [lower-device]        # optional stacked/manager dependency
#
# Derived data (device_id, endpoint, driver instance, per-app glue) is not
# written by the profile.

from __future__ import annotations

import re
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


def _c_string(value) -> str:
    if value is None:
        return "0"
    text = str(value)
    text = text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", " ")
    return f'"{text}"'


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


def write_header(path: Path, devices: dict, block_cfg: dict) -> None:
    """Emit oa_device_config.generated.h shared by client/client/service."""
    path = Path(path)
    lines = [
        "/* Generated from profile devices; do not edit. */",
        "#ifndef OA_DEVICE_CONFIG_GENERATED_H",
        "#define OA_DEVICE_CONFIG_GENERATED_H",
        "",
        "#define OA_DEV_BINDING_DIRECT 1",
        "#define OA_DEV_BINDING_IPC 2",
        "#define OA_DEV_BINDING_KERNEL 3",
        "",
        "typedef struct {",
        "    const char *name;",
        "    const char *const *interfaces;",
        "    int interface_count;",
        "    const char *driver;",
        "    int binding;",
        "    int endpoint;",
        "    int device_id;",
        "    int driver_instance;",
        "    const char *process;",
        "    const char *target;",
        "} oa_device_cfg_t;",
        "",
        "typedef struct {",
        "    const char *path;",
        "    const char *device;",
        "    int fs_id;",
        "    const char *fs_name;",
        "} oa_block_mount_cfg_t;",
        "",
    ]
    entries = list(devices.values())
    for index, info in enumerate(entries):
        values = ", ".join(_c_string(item) for item in info["interfaces"])
        lines.append(
            f"static const char *const oa_dev_ifaces_{index}[] = {{{values}}};"
        )
    if entries:
        lines.append("static const oa_device_cfg_t g_oa_device_cfg[] = {")
        for index, info in enumerate(entries):
            binding = {
                "direct": "OA_DEV_BINDING_DIRECT",
                "ipc": "OA_DEV_BINDING_IPC",
                "kernel": "OA_DEV_BINDING_KERNEL",
            }[info["binding"]]
            lines.append(
                "    {"
                + ", ".join(
                    [
                        _c_string(info["name"]),
                        f"oa_dev_ifaces_{index}",
                        str(len(info["interfaces"])),
                        _c_string(info.get("driver")),
                        binding,
                        str(info.get("endpoint", 0)),
                        str(info.get("device_id", 0)),
                        str(info.get("driver_instance", 0)),
                        _c_string(info.get("process")),
                        _c_string(info.get("target")),
                    ]
                )
                + "},"
            )
        lines.append("};")
        lines.append(f"#define OA_CFG_DEVICE_COUNT {len(entries)}")
    else:
        lines.append(
            "static const oa_device_cfg_t g_oa_device_cfg[] = "
            "{{0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};"
        )
        lines.append("#define OA_CFG_DEVICE_COUNT 0")

    mounts = (block_cfg or {}).get("mounts") or []
    if mounts:
        lines.append("static const oa_block_mount_cfg_t g_oa_block_mounts[] = {")
        for mount in mounts:
            lines.append(
                "    {"
                + ", ".join(
                    [
                        _c_string(mount["path"]),
                        _c_string(mount["device"]),
                        str(int(mount["fs_id"])),
                        _c_string(mount["fs"]),
                    ]
                )
                + "},"
            )
        lines.append("};")
        lines.append(f"#define OA_CFG_BLOCK_MOUNT_COUNT {len(mounts)}")
    else:
        lines.append(
            "static const oa_block_mount_cfg_t g_oa_block_mounts[] = "
            "{{0, 0, 0, 0}};"
        )
        lines.append("#define OA_CFG_BLOCK_MOUNT_COUNT 0")

    lines += [
        "",
        "static inline int oa_cfg_streq(const char *a, const char *b) {",
        "    if (!a || !b) {",
        "        return 0;",
        "    }",
        "    while (*a && *a == *b) {",
        "        a++;",
        "        b++;",
        "    }",
        "    return *a == *b;",
        "}",
        "",
        "static inline int oa_cfg_has_interface(const oa_device_cfg_t *dev,",
        "                                       const char *interface_id) {",
        "    if (!dev || !interface_id) {",
        "        return 0;",
        "    }",
        "    for (int i = 0; i < dev->interface_count; i++) {",
        "        if (oa_cfg_streq(dev->interfaces[i], interface_id)) {",
        "            return 1;",
        "        }",
        "    }",
        "    return 0;",
        "}",
        "",
        "static inline const oa_device_cfg_t *oa_cfg_find_device(",
        "    const char *name) {",
        "    for (int i = 0; i < OA_CFG_DEVICE_COUNT; i++) {",
        "        if (oa_cfg_streq(g_oa_device_cfg[i].name, name)) {",
        "            return &g_oa_device_cfg[i];",
        "        }",
        "    }",
        "    return 0;",
        "}",
        "",
        "#endif /* OA_DEVICE_CONFIG_GENERATED_H */",
        "",
    ]
    path.write_text("\n".join(lines), encoding="utf-8")


def _platform_mmio(root: Path, platform: dict | None, driver_id: str):
    if not platform:
        return None
    component = spec.load_component(root, driver_id)
    resources = component.get("resources") or {}
    if not resources.get("mmio"):
        return None
    for device in platform.get("devices") or []:
        if device.get("driver") != driver_id:
            continue
        match = str(device.get("match") or "")
        if not match.startswith("mmio:"):
            continue
        try:
            pa = int(match[len("mmio:"):], 0)
        except ValueError:
            continue
        size = int(resources.get("mmio_size") or 0x4000)
        va = int(resources.get("mmio_va") or 0x48600000)
        return pa, va, size
    return None


def app_mmio_map(root: Path, platform: dict | None, devices: dict) -> dict[str, tuple[int, int, int]]:
    result: dict[str, tuple[int, int, int]] = {}
    for info in devices.values():
        driver = info.get("driver")
        if not driver:
            continue
        mapping = _platform_mmio(root, platform, driver)
        if mapping is None:
            continue
        app = info.get("process") or (
            info.get("target") if info.get("binding") == "direct" else None
        )
        if app and app != "kernel" and app not in result:
            result[str(app)] = mapping
    return result


def write_kernel_header(
    root: Path,
    plan: dict,
    path: Path,
) -> None:
    """Emit oa_kernel_device_config.generated.h for the microkernel."""
    root = Path(root)
    path = Path(path)
    devices = plan.get("devices") or {}
    processes = plan.get("device_processes") or {}
    platform = plan.get("platform") or {}
    mmio = app_mmio_map(root, platform, devices)

    lines = [
        "/* Generated from profile devices; do not edit. */",
        "#ifndef OA_KERNEL_DEVICE_CONFIG_GENERATED_H",
        "#define OA_KERNEL_DEVICE_CONFIG_GENERATED_H",
        "",
        "typedef struct {",
        "    const char *name;",
        "    const unsigned char *elf;",
        "    const unsigned long *size;",
        "    int endpoint;",
        "    unsigned long mmio_pa;",
        "    unsigned long mmio_va;",
        "    unsigned long mmio_size;",
        "} oa_kernel_device_app_t;",
        "",
    ]
    for app in processes:
        symbol = f"oa_user_{symbol_name(app)}_elf"
        lines.append(
            f"extern const unsigned char {symbol}[] __attribute__((weak));"
        )
        lines.append(
            f"extern const unsigned long {symbol}_size __attribute__((weak));"
        )
    if processes:
        lines.append("static const oa_kernel_device_app_t g_oa_kernel_device_apps[] = {")
        for app, info in processes.items():
            symbol = f"oa_user_{symbol_name(app)}_elf"
            mapping = mmio.get(app)
            pa, va, size = mapping if mapping else (0, 0, 0)
            lines.append(
                f'    {{"{app}", {symbol}, &{symbol}_size, '
                f"{int(info['endpoint'])}, 0x{pa:x}UL, 0x{va:x}UL, 0x{size:x}UL}},"
            )
        lines.append("};")
        lines.append(
            f"#define OA_KERNEL_DEVICE_APP_COUNT {len(processes)}"
        )
    else:
        lines.append(
            "static const oa_kernel_device_app_t g_oa_kernel_device_apps[] = "
            "{{0, 0, 0, 0, 0, 0, 0}};"
        )
        lines.append("#define OA_KERNEL_DEVICE_APP_COUNT 0")

    lines += [
        "",
        "typedef struct {",
        "    const char *name;",
        "    unsigned long pa;",
        "    unsigned long va;",
        "    unsigned long size;",
        "} oa_kernel_app_mmio_t;",
        "",
    ]
    if mmio:
        lines.append("static const oa_kernel_app_mmio_t g_oa_kernel_app_mmio[] = {")
        for app, (pa, va, size) in mmio.items():
            lines.append(
                f'    {{"{app}", 0x{pa:x}UL, 0x{va:x}UL, 0x{size:x}UL}},'
            )
        lines.append("};")
        lines.append(f"#define OA_KERNEL_APP_MMIO_COUNT {len(mmio)}")
    else:
        lines.append(
            "static const oa_kernel_app_mmio_t g_oa_kernel_app_mmio[] = "
            "{{0, 0, 0, 0}};"
        )
        lines.append("#define OA_KERNEL_APP_MMIO_COUNT 0")

    lines += [
        "",
        "static inline int oa_kernel_app_mmio(const char *name,",
        "                                     unsigned long *pa,",
        "                                     unsigned long *va,",
        "                                     unsigned long *size) {",
        "    for (int i = 0; i < OA_KERNEL_APP_MMIO_COUNT; i++) {",
        "        const char *a = g_oa_kernel_app_mmio[i].name;",
        "        const char *b = name;",
        "        if (!a || !b) {",
        "            continue;",
        "        }",
        "        while (*a && *a == *b) {",
        "            a++;",
        "            b++;",
        "        }",
        "        if (*a != 0 || *b != 0) {",
        "            continue;",
        "        }",
        "        if (pa) {",
        "            *pa = g_oa_kernel_app_mmio[i].pa;",
        "        }",
        "        if (va) {",
        "            *va = g_oa_kernel_app_mmio[i].va;",
        "        }",
        "        if (size) {",
        "            *size = g_oa_kernel_app_mmio[i].size;",
        "        }",
        "        return 1;",
        "    }",
        "    return 0;",
        "}",
        "",
        "#endif /* OA_KERNEL_DEVICE_CONFIG_GENERATED_H */",
        "",
    ]
    path.write_text("\n".join(lines), encoding="utf-8")


def app_glue(root: Path, plan: dict, app_id: str) -> str:
    """Generate per-app block binding glue source."""
    root = Path(root)
    devices = plan.get("devices") or {}
    direct: list[tuple[dict, str]] = []
    service: list[tuple[dict, str]] = []
    for info in devices.values():
        if "block.v1" not in (info.get("interfaces") or []):
            continue
        driver = info.get("driver")
        if not driver:
            continue
        if info.get("binding") == "direct" and info.get("target") == app_id:
            direct.append((info, driver))
        elif info.get("binding") == "ipc" and info.get("process") == app_id:
            service.append((info, driver))

    lines = [
        "/* Generated per-app device binding glue; do not edit. */",
        '#include "block_driver.h"',
        '#include "oa_device_config.generated.h"',
        "",
    ]
    externs = sorted({driver for _, driver in direct + service})
    for driver in externs:
        lines.append(
            f"extern const block_driver_ops_t {driver_ops_symbol(driver)};"
        )
    if externs:
        lines.append("")

    lines += [
        "int oa_block_direct_lookup(const char *name,",
        "                           const block_driver_ops_t **ops,",
        "                           int *instance) {",
        "    if (!name || !ops || !instance) {",
        "        return -22;",
        "    }",
    ]
    for info, driver in direct:
        lines += [
            f"    if (oa_cfg_streq(name, {_c_string(info['name'])})) {{",
            f"        *ops = &{driver_ops_symbol(driver)};",
            f"        *instance = {int(info.get('driver_instance', 0))};",
            "        return 0;",
            "    }",
        ]
    lines += ["    return -2;", "}", ""]

    if service:
        lines.append("static const oa_block_service_device_t g_oa_block_service_glue[] = {")
        for info, driver in service:
            lines.append(
                "    {"
                + ", ".join(
                    [
                        str(int(info.get("device_id", 0))),
                        _c_string(info["name"]),
                        f"&{driver_ops_symbol(driver)}",
                        str(int(info.get("driver_instance", 0))),
                    ]
                )
                + "},"
            )
        lines.append("};")
    else:
        lines.append(
            "static const oa_block_service_device_t g_oa_block_service_glue[] = "
            "{{0, 0, 0, 0}};"
        )
    lines += [
        f"#define OA_BLOCK_SERVICE_GLUE_COUNT {len(service)}",
        "",
        "int oa_block_service_device_count(void) {",
        "    return OA_BLOCK_SERVICE_GLUE_COUNT;",
        "}",
        "",
        "const oa_block_service_device_t *oa_block_service_device_at(int index) {",
        "    if (index < 0 || index >= OA_BLOCK_SERVICE_GLUE_COUNT) {",
        "        return 0;",
        "    }",
        "    return &g_oa_block_service_glue[index];",
        "}",
        "",
    ]
    return "\n".join(lines)
