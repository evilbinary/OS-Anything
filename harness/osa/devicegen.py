# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-15
#
# Generated C data/binding glue for resolved profile devices.  Validation and
# resolution stay in devices.py; this module only writes generated artifacts.

from __future__ import annotations

from pathlib import Path

from . import spec
from .devices import driver_ops_symbol, symbol_name


def _c_string(value) -> str:
    if value is None:
        return "0"
    text = str(value)
    text = text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", " ")
    return f'"{text}"'


def write_device_header(path: Path, devices: dict) -> None:
    """Emit oa_device_config.generated.h: block client device descriptors."""
    path = Path(path)
    entries = list(devices.values())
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
        "    int binding;",
        "    int endpoint;",
        "    int device_id;",
        "    const char *process;",
        "} oa_device_cfg_t;",
        "",
    ]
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
                        binding,
                        str(info.get("endpoint", 0)),
                        str(info.get("device_id", 0)),
                        _c_string(info.get("process")),
                    ]
                )
                + "},"
            )
        lines.append("};")
        lines.append(f"#define OA_CFG_DEVICE_COUNT {len(entries)}")
    else:
        lines.append(
            "static const oa_device_cfg_t g_oa_device_cfg[] = "
            "{{0, 0, 0, 0, 0, 0, 0}};"
        )
        lines.append("#define OA_CFG_DEVICE_COUNT 0")
    lines += ["", "#endif /* OA_DEVICE_CONFIG_GENERATED_H */", ""]
    path.write_text("\n".join(lines), encoding="utf-8")


def write_block_mounts_header(path: Path, block_cfg: dict) -> None:
    """Emit oa_block_mounts.generated.h: VFS mount table only."""
    path = Path(path)
    mounts = (block_cfg or {}).get("mounts") or []
    lines = [
        "/* Generated from profile block.mounts; do not edit. */",
        "#ifndef OA_BLOCK_MOUNTS_GENERATED_H",
        "#define OA_BLOCK_MOUNTS_GENERATED_H",
        "",
        "typedef struct {",
        "    const char *path;",
        "    const char *device;",
        "    int fs_id;",
        "} oa_block_mount_cfg_t;",
        "",
    ]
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
                    ]
                )
                + "},"
            )
        lines.append("};")
        lines.append(f"#define OA_CFG_BLOCK_MOUNT_COUNT {len(mounts)}")
    else:
        lines.append(
            "static const oa_block_mount_cfg_t g_oa_block_mounts[] = "
            "{{0, 0, 0}};"
        )
        lines.append("#define OA_CFG_BLOCK_MOUNT_COUNT 0")
    lines += ["", "#endif /* OA_BLOCK_MOUNTS_GENERATED_H */", ""]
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


def _app_mmio_map(root: Path, platform: dict | None, devices: dict):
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


def write_kernel_config(root: Path, plan: dict, header_path: Path,
                        source_path: Path) -> None:
    """Emit kernel device app/mmio config as a declaration header + data module."""
    root = Path(root)
    header_path = Path(header_path)
    source_path = Path(source_path)
    devices = plan.get("devices") or {}
    processes = plan.get("device_processes") or {}
    platform = plan.get("platform") or {}
    mmio = _app_mmio_map(root, platform, devices)

    header = [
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
        "typedef struct {",
        "    const char *name;",
        "    unsigned long pa;",
        "    unsigned long va;",
        "    unsigned long size;",
        "} oa_kernel_app_mmio_t;",
        "",
        "extern const oa_kernel_device_app_t g_oa_kernel_device_apps[];",
        "extern const unsigned long g_oa_kernel_device_app_count;",
        "extern const oa_kernel_app_mmio_t g_oa_kernel_app_mmio[];",
        "extern const unsigned long g_oa_kernel_app_mmio_count;",
        "int oa_kernel_app_mmio(const char *name, unsigned long *pa,",
        "                       unsigned long *va, unsigned long *size);",
        "",
        "#endif /* OA_KERNEL_DEVICE_CONFIG_GENERATED_H */",
        "",
    ]
    header_path.write_text("\n".join(header), encoding="utf-8")

    source = [
        "/* Generated from profile devices; do not edit. */",
        '#include "oa_kernel_device_config.generated.h"',
        "",
    ]
    for app in processes:
        symbol = f"oa_user_{symbol_name(app)}_elf"
        source.append(
            f"extern const unsigned char {symbol}[] __attribute__((weak));"
        )
        source.append(
            f"extern const unsigned long {symbol}_size __attribute__((weak));"
        )
    if processes:
        source.append("const oa_kernel_device_app_t g_oa_kernel_device_apps[] = {")
        for app, info in processes.items():
            symbol = f"oa_user_{symbol_name(app)}_elf"
            pa, va, size = mmio.get(app, (0, 0, 0))
            source.append(
                f'    {{"{app}", {symbol}, &{symbol}_size, '
                f"{int(info['endpoint'])}, 0x{pa:x}UL, 0x{va:x}UL, 0x{size:x}UL}},"
            )
        source.append("};")
        count = len(processes)
    else:
        source.append(
            "const oa_kernel_device_app_t g_oa_kernel_device_apps[] = "
            "{{0, 0, 0, 0, 0, 0, 0}};"
        )
        count = 0
    source.append(f"const unsigned long g_oa_kernel_device_app_count = {count};")
    source.append("")

    if mmio:
        source.append("const oa_kernel_app_mmio_t g_oa_kernel_app_mmio[] = {")
        for app, (pa, va, size) in mmio.items():
            source.append(f'    {{"{app}", 0x{pa:x}UL, 0x{va:x}UL, 0x{size:x}UL}},')
        source.append("};")
        mmio_count = len(mmio)
    else:
        source.append(
            "const oa_kernel_app_mmio_t g_oa_kernel_app_mmio[] = {{0, 0, 0, 0}};"
        )
        mmio_count = 0
    source.append(f"const unsigned long g_oa_kernel_app_mmio_count = {mmio_count};")
    source += [
        "",
        "int oa_kernel_app_mmio(const char *name, unsigned long *pa,",
        "                       unsigned long *va, unsigned long *size) {",
        "    for (unsigned long i = 0; i < g_oa_kernel_app_mmio_count; i++) {",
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
    ]
    source_path.write_text("\n".join(source), encoding="utf-8")


def app_glue(plan: dict, app_id: str) -> str | None:
    """Generate only the binding glue needed by this app, or None."""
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
    if not direct and not service:
        return None

    lines = [
        "/* Generated per-app block binding glue; do not edit. */",
        '#include "block_driver.h"',
        "",
    ]
    externs = sorted({driver for _, driver in direct + service})
    for driver in externs:
        lines.append(f"extern const block_driver_ops_t {driver_ops_symbol(driver)};")
    lines.append("")

    if direct:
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
                f"    if (oa_block_streq(name, {_c_string(info['name'])})) {{",
                f"        *ops = &{driver_ops_symbol(driver)};",
                f"        *instance = {int(info.get('driver_instance', 0))};",
                "        return 0;",
                "    }",
            ]
        lines += ["    return -2;", "}", ""]

    if service:
        lines.append(
            "static const oa_block_service_device_t g_oa_block_service_glue[] = {"
        )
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
        lines += [
            "};",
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
