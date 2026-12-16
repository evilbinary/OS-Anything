# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16
#
# Assembly-driven block.v1 adapter code generation.
#
# The generic AssemblyPlan knows instances/links/endpoints/device ids.  This
# adapter turns block.v1 providers and links into:
#   - one per-app block device table (direct ops instance or IPC endpoint/id)
#   - one per-app block service device table (device_id -> local instance)
#   - one per-app VFS mount table (config.mounts)
#
# Consumers still only see block.v1's name based integer handle API.

from __future__ import annotations

from pathlib import Path

from . import assembly, spec

BLOCK_INTERFACE = "block.v1"
BLOCK_SERVICE_INTERFACE = "block-service.v1"
BLOCK_OPS_SYMBOLS = {
    "virtio-blk": "virtio_blk_ops",
    "sdhci-rk3568": "sdhci_rk3568_ops",
}
LEGACY_BLOCK_ENDPOINT = 7


def _c_string(value: object) -> str:
    text = str(value if value is not None else "")
    text = text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", " ")
    return f'"{text}"'


def _slug(text: str) -> str:
    out = "".join(ch if ch.isalnum() else "_" for ch in str(text))
    return out or "app"


def empty_app_info(app_id: str) -> dict:
    return {
        "id": str(app_id),
        "entry": str(app_id),
        "component_id": "",
        "devices": [],
        "service": None,
        "mounts": [],
        "grants": [],
        "needs_mmio": False,
    }


def _entry_instance_name(
    instances: dict, domain_name: str, domain: dict
) -> tuple[str | None, dict | None]:
    entry_ref = domain.get("entry")
    if not entry_ref:
        return None, None
    members = [
        (name, instance)
        for name, instance in instances.items()
        if instance.get("domain") == domain_name
    ]
    for name, instance in members:
        if (
            name == entry_ref
            or instance.get("component_id") == entry_ref
            or instance.get("component") == entry_ref
        ):
            return name, instance
    return None, None


def collect_layout(root: Path, plan: dict) -> dict[str, dict]:
    """Derive per-process block bindings from an AssemblyPlan."""
    root = Path(root)
    domains = plan.get("domains") or {}
    instances = plan.get("instances") or {}
    links = list(plan.get("links") or [])

    component_cache: dict[str, dict] = {}

    def component(component_id: str) -> dict:
        if component_id not in component_cache:
            try:
                component_cache[component_id] = spec.load_component(
                    root, component_id
                )
            except Exception:
                component_cache[component_id] = {}
        return component_cache[component_id]

    providers: dict[str, dict] = {}
    disk_index = 0
    for name, instance in instances.items():
        if BLOCK_INTERFACE not in (instance.get("interfaces") or []):
            continue
        component_id = str(instance.get("component_id") or "")
        doc = component(component_id)
        if doc.get("role") not in ("driver", "service"):
            continue
        ops = BLOCK_OPS_SYMBOLS.get(component_id)
        if not ops:
            continue
        device_id = instance.get("device_id")
        providers[str(name)] = {
            "name": str(name),
            "domain": str(instance.get("domain") or ""),
            "component_id": component_id,
            "ops": ops,
            "disk_index": disk_index,
            "endpoint": int(instance.get("endpoint") or 0),
            "device_id": int(device_id) if device_id is not None else None,
        }
        disk_index += 1

    app_infos: dict[str, dict] = {}
    for domain_name, domain in domains.items():
        if domain.get("kind") != "process":
            continue
        app_id = str(domain_name)
        info = empty_app_info(app_id)
        entry_name, entry_instance = _entry_instance_name(
            instances, app_id, domain
        )
        if not entry_instance or not entry_name:
            app_infos[app_id] = info
            continue
        info["entry"] = entry_name
        info["component_id"] = str(entry_instance.get("component_id") or "")
        info["mounts"] = list((entry_instance.get("config") or {}).get("mounts") or [])

        domain_members = [
            (name, instance)
            for name, instance in instances.items()
            if instance.get("domain") == app_id
        ]
        local = [
            providers[name]
            for name, _instance in domain_members
            if name in providers
        ]
        is_service = any(
            BLOCK_SERVICE_INTERFACE in (instance.get("interfaces") or [])
            for _name, instance in domain_members
        )

        devices: list[dict] = []
        seen_names: set[str] = set()

        def add_device(item: dict) -> None:
            if item["name"] in seen_names:
                return
            seen_names.add(item["name"])
            devices.append(item)

        for provider in local:
            add_device(
                {
                    "name": provider["name"],
                    "binding": "direct",
                    "ops": provider["ops"],
                    "instance": provider["disk_index"],
                    "endpoint": 0,
                    "device_id": 0,
                    "service": None,
                }
            )

        for link in links:
            if link.get("consumer") != entry_name:
                continue
            if link.get("interface") != BLOCK_INTERFACE:
                continue
            provider = providers.get(str(link.get("provider")))
            if not provider:
                continue
            if link.get("binding") in ("direct", "kernel"):
                add_device(
                    {
                        "name": provider["name"],
                        "binding": "direct",
                        "ops": provider["ops"],
                        "instance": provider["disk_index"],
                        "endpoint": 0,
                        "device_id": 0,
                        "service": None,
                    }
                )
            elif link.get("binding") == "ipc":
                add_device(
                    {
                        "name": provider["name"],
                        "binding": "ipc",
                        "ops": None,
                        "instance": 0,
                        "endpoint": provider["endpoint"],
                        "device_id": int(provider["device_id"] or 0),
                        "service": provider["domain"],
                    }
                )

        service_info = None
        if is_service:
            if local:
                ordered = sorted(
                    local,
                    key=lambda item: (
                        item["device_id"]
                        if item["device_id"] is not None
                        else 1 << 30
                    ),
                )
                service_names = [item["name"] for item in ordered]
                endpoints = [item["endpoint"] for item in local if item["endpoint"]]
                service_endpoint = endpoints[0] if endpoints else 0
            else:
                # Legacy profiles keep the driver source inside services/block
                # and have no explicit driver instance; expose one local handle.
                legacy_name = app_id if app_id else "block"
                add_device(
                    {
                        "name": legacy_name,
                        "binding": "direct",
                        "ops": "virtio_blk_ops",
                        "instance": 0,
                        "endpoint": 0,
                        "device_id": 0,
                        "service": None,
                    }
                )
                service_names = [legacy_name]
                service_endpoint = 0
            service_info = {
                "name": app_id,
                "endpoint": service_endpoint,
                "devices": service_names,
            }

        grants: list[int] = []
        for device in devices:
            if device["binding"] == "ipc" and device["endpoint"] > 0:
                if device["endpoint"] not in grants:
                    grants.append(device["endpoint"])

        app_entry_requires = list(entry_instance.get("requires") or [])
        if (
            not devices
            and not is_service
            and BLOCK_INTERFACE in app_entry_requires
        ):
            # Legacy userdrivers vfs has no explicit provider link; its block
            # client falls back to the service registry and boot endpoint.
            if any(
                other.get("service")
                and other["service"].get("endpoint") == 0
                for other in app_infos.values()
            ):
                grants.append(LEGACY_BLOCK_ENDPOINT)

        info["devices"] = devices
        info["service"] = service_info
        info["grants"] = grants
        info["needs_mmio"] = bool(
            any(device["binding"] == "direct" for device in devices)
        )
        app_infos[app_id] = info

    # A legacy block service app may be processed after vfs; patch fallback
    # grants for any app that uses the implicit legacy service endpoint.
    has_legacy_service = any(
        info.get("service") and info["service"].get("endpoint") == 0
        for info in app_infos.values()
    )
    for info in app_infos.values():
        if (
            has_legacy_service
            and not info["devices"]
            and not info.get("service")
            and BLOCK_INTERFACE in (plan.get("instances") or {})
            .get(info.get("entry"), {})
            .get("requires", [])
        ):
            if LEGACY_BLOCK_ENDPOINT not in info["grants"]:
                info["grants"].append(LEGACY_BLOCK_ENDPOINT)
    return app_infos


def write_common_header(build_dir: Path) -> None:
    text = '''/* Generated from AssemblyPlan block adapters; do not edit. */
#ifndef OA_BLOCK_APP_GENERATED_H
#define OA_BLOCK_APP_GENERATED_H

#define OA_BLOCK_BINDING_DIRECT 1
#define OA_BLOCK_BINDING_IPC 2

struct oa_block_ops;

typedef struct {
    const char *name;
    int binding;
    const struct oa_block_ops *ops;
    int instance;
    int endpoint;
    int device_id;
    const char *service;
} oa_block_device_t;

typedef struct {
    const char *service_name;
    int service_endpoint;
    const char *const *service_devices;
    unsigned long service_device_count;
    const oa_block_device_t *devices;
    unsigned long device_count;
} oa_block_app_config_t;

extern const oa_block_app_config_t g_oa_block_app_config;

#endif /* OA_BLOCK_APP_GENERATED_H */
'''
    (Path(build_dir) / "oa_block_app.generated.h").write_text(
        text, encoding="utf-8"
    )


def write_app(build_dir: Path, app_id: str, info: dict | None) -> dict:
    """Write per-app generated header and block config translation unit."""
    build_dir = Path(build_dir)
    info = info or empty_app_info(app_id)
    app_dir = build_dir / "apps" / _slug(app_id)
    app_dir.mkdir(parents=True, exist_ok=True)

    mounts = info.get("mounts") or []
    header = [
        "/* Generated from AssemblyPlan; do not edit. */",
        "#ifndef OA_APP_CONFIG_GENERATED_H",
        "#define OA_APP_CONFIG_GENERATED_H",
        "",
        f"#define OA_APP_NAME {_c_string(info.get('id') or app_id)}",
        f"#define OA_APP_ENDPOINT {int((info.get('service') or {}).get('endpoint') or 0)}",
        f"#define OA_BLOCK_MOUNT_COUNT {len(mounts)}",
        "",
        "typedef struct {",
        "    const char *path;",
        "    const char *device;",
        "    const char *fs;",
        "} oa_block_mount_t;",
        "",
    ]
    if mounts:
        header.append("static const oa_block_mount_t g_oa_block_mounts[] = {")
        for mount in mounts:
            header.append(
                "    {"
                + ", ".join(
                    [
                        _c_string(mount.get("path")),
                        _c_string(mount.get("device")),
                        _c_string(mount.get("fs")),
                    ]
                )
                + "},"
            )
        header.append("};")
    else:
        header.append(
            "static const oa_block_mount_t g_oa_block_mounts[] = {{0, 0, 0}};"
        )
    header += ["", "#endif /* OA_APP_CONFIG_GENERATED_H */", ""]
    header_path = app_dir / "oa_app_config.generated.h"
    header_path.write_text("\n".join(header), encoding="utf-8")

    devices = info.get("devices") or []
    service = info.get("service") or {}
    service_devices = list(service.get("devices") or [])
    used_ops: list[str] = []
    for device in devices:
        if device.get("binding") == "direct":
            ops = str(device.get("ops") or "")
            if ops and ops not in used_ops:
                used_ops.append(ops)

    source = [
        "/* Generated from AssemblyPlan block adapter; do not edit. */",
        '#include "oa_block_app.generated.h"',
        "",
    ]
    for ops in used_ops:
        source.append(f"extern const struct oa_block_ops {ops};")
    if used_ops:
        source.append("")
    if devices:
        source.append("static const oa_block_device_t g_oa_app_block_devices[] = {")
        for device in devices:
            direct = device.get("binding") == "direct"
            ops_expr = f"&{device.get('ops')}" if direct else "0"
            service_expr = (
                _c_string(device.get("service"))
                if device.get("service")
                else "0"
            )
            source.append(
                "    {"
                + ", ".join(
                    [
                        _c_string(device.get("name")),
                        "OA_BLOCK_BINDING_DIRECT"
                        if direct
                        else "OA_BLOCK_BINDING_IPC",
                        ops_expr,
                        str(int(device.get("instance") or 0)),
                        str(int(device.get("endpoint") or 0)),
                        str(int(device.get("device_id") or 0)),
                        service_expr,
                    ]
                )
                + "},"
            )
        source.append("};")
    else:
        source.append(
            "static const oa_block_device_t g_oa_app_block_devices[] = "
            "{{0, 0, 0, 0, 0, 0, 0}};"
        )
    source.append(f"#define OA_APP_BLOCK_DEVICE_COUNT {len(devices)}")
    source.append("")
    if service_devices:
        source.append(
            "static const char *const g_oa_app_service_devices[] = {"
        )
        for name in service_devices:
            source.append(f"    {_c_string(name)},")
        source.append("};")
    else:
        source.append(
            "static const char *const g_oa_app_service_devices[] = {0};"
        )
    source.append(
        f"#define OA_APP_SERVICE_DEVICE_COUNT {len(service_devices)}"
    )
    source.append("")
    source.append("const oa_block_app_config_t g_oa_block_app_config = {")
    source.append(f"    {_c_string(service.get('name') or app_id)},")
    source.append(f"    {int(service.get('endpoint') or 0)},")
    source.append("    g_oa_app_service_devices,")
    source.append("    OA_APP_SERVICE_DEVICE_COUNT,")
    source.append("    g_oa_app_block_devices,")
    source.append("    OA_APP_BLOCK_DEVICE_COUNT,")
    source.append("};")
    source.append("")
    source_path = app_dir / "oa_block_app.c"
    source_path.write_text("\n".join(source), encoding="utf-8")
    return {
        "include_dir": app_dir,
        "source": source_path,
        "config": info,
    }


def write_apps(build_dir: Path, layout: dict[str, dict]) -> dict[str, dict]:
    write_common_header(build_dir)
    out: dict[str, dict] = {}
    for app_id, info in layout.items():
        out[app_id] = write_app(build_dir, app_id, info)
    return out
