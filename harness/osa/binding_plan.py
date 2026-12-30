# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16
#
# Language-neutral binding layout planner.
#
# Reads interface binding declarations from system/shared/bindings/*.yml and
# turns an AssemblyPlan into per-app binding data for every binding-backed
# interface.  The result contains no C strings or language-specific output; a
# language backend (for example codegen_c.py) emits concrete tables.

from __future__ import annotations

import copy
import re
from pathlib import Path

from . import spec, util

_DIRECT_BINDINGS = ("direct", "kernel")
_MAX_VFS_PATH = 160


class BindingPlanError(ValueError):
    """Raised when an app descriptor or mount configuration is invalid."""


def _positive_int(value: object, context: str) -> int:
    if isinstance(value, bool) or not isinstance(value, int) or value <= 0:
        raise BindingPlanError(f"{context} must be a positive integer")
    return value


def _int_list(value: object, context: str) -> list[int]:
    if not isinstance(value, list):
        raise BindingPlanError(f"{context} must be a list")
    out: list[int] = []
    for item in value:
        number = _positive_int(item, f"{context} entry")
        if number not in out:
            out.append(number)
    return out


def _endpoint_names(root: Path) -> dict[str, int]:
    """Read OA_EP_* names and MK_EP_* aliases from the public IPC headers."""
    names: dict[str, int] = {}
    paths = [
        root / "components/runtime/runtime-core/include/oa_ipc.h",
        root / "components/services/syscall-mk/include/mk_syscall.h",
    ]
    for path in paths:
        try:
            text = path.read_text(encoding="utf-8")
        except OSError:
            continue
        for line in text.splitlines():
            match = re.match(
                r"^\s*#define\s+(OA|MK)_EP_([A-Z0-9_]+)\s+(\d+)\s*$",
                line,
            )
            if not match:
                continue
            names[match.group(2).lower()] = int(match.group(3))
    return names


def _endpoint_id(
    value: object, names: dict[str, int], context: str
) -> int:
    if isinstance(value, bool):
        raise BindingPlanError(
            f"{context} must be a positive integer or endpoint name"
        )
    if isinstance(value, int):
        if value <= 0:
            raise BindingPlanError(f"{context} must be a positive integer")
        return value
    if isinstance(value, str):
        key = value.strip().lower()
        if key.startswith("mk_ep_"):
            key = key[6:]
        elif key.startswith("oa_ep_"):
            key = key[6:]
        if key in names:
            return names[key]
        known = ", ".join(sorted(names))
        raise BindingPlanError(
            f"{context}: unknown endpoint name {value!r} "
            f"(known: {known})"
        )
    raise BindingPlanError(
        f"{context} must be a positive integer or endpoint name"
    )


def _grant_list(
    value: object, names: dict[str, int], context: str
) -> list[int]:
    if not isinstance(value, list):
        raise BindingPlanError(f"{context} must be a list")
    out: list[int] = []
    for item in value:
        number = _endpoint_id(item, names, f"{context} entry")
        if number not in out:
            out.append(number)
    return out


def _mount_entry(value: object, context: str) -> dict:
    if not isinstance(value, dict):
        raise BindingPlanError(f"{context} must be a mapping")
    path = str(value.get("path") or "")
    device = str(value.get("device") or "")
    fs = str(value.get("fs") or "")
    if not path.startswith("/") or len(path) >= _MAX_VFS_PATH:
        raise BindingPlanError(
            f"{context}.path must be an absolute path shorter than {_MAX_VFS_PATH}"
        )
    if not device:
        raise BindingPlanError(f"{context}.device is required")
    if not fs:
        raise BindingPlanError(f"{context}.fs is required")
    return {"path": path, "device": device, "fs": fs}


def _slug(text: object) -> str:
    out = "".join(ch if ch.isalnum() else "_" for ch in str(text))
    return out or "app"


def _interface_slug(interface_id: str) -> str:
    return _slug(interface_id.split(".", 1)[0])


def _config_scalar_text(value: object) -> str | None:
    if isinstance(value, bool):
        return "1" if value else "0"
    if isinstance(value, (int, float)):
        return str(value)
    if isinstance(value, str):
        return value
    return None


def _flatten_config(config: object, prefix: str = "") -> list[tuple[str, str]]:
    entries: list[tuple[str, str]] = []
    if not isinstance(config, dict):
        return entries
    for raw_key, value in config.items():
        key = f"{prefix}.{raw_key}" if prefix else str(raw_key)
        if isinstance(value, dict):
            entries.extend(_flatten_config(value, key))
            continue
        if isinstance(value, list):
            continue
        text = _config_scalar_text(value)
        if text is not None:
            entries.append((key, text))
    return entries


def binding_interfaces(root: Path) -> dict[str, dict]:
    """Return binding-backed interfaces keyed by interface id."""
    root = Path(root)
    found: dict[str, dict] = {}
    for path in sorted((root / "system" / "shared" / "bindings").glob("*.yml")):
        try:
            doc = util.load_yaml(path)
        except Exception:
            continue
        if not isinstance(doc, dict) or doc.get("kind") != "Binding":
            continue
        interface_id = str(doc.get("interface") or "")
        if not interface_id:
            continue
        language = str(doc.get("language") or "c")
        try:
            spec.load_interface(root, interface_id)
        except Exception:
            continue
        meta = found.setdefault(
            interface_id,
            {
                "id": interface_id,
                "slug": _interface_slug(interface_id),
                "macro": _interface_slug(interface_id).upper(),
                "bindings": [],
                "languages": [],
            },
        )
        binding_name = str(doc.get("binding") or "")
        if binding_name and binding_name not in meta["bindings"]:
            meta["bindings"].append(binding_name)
        if language not in meta["languages"]:
            meta["languages"].append(language)
    return found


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


def _component_mmio(doc: dict) -> tuple[int, int] | None:
    """Return (pa, size) for a component's first mmio match, if declared."""
    pa = None
    for match in doc.get("matches") or []:
        text = str(match)
        if not text.startswith("mmio:"):
            continue
        try:
            pa = int(text.split(":", 1)[1], 0)
        except ValueError:
            continue
        break
    if pa is None:
        return None
    resources = doc.get("resources") or {}
    if not isinstance(resources, dict):
        resources = {}
    size = resources.get("mmio_size", 0x1000)
    try:
        size = int(size, 0) if isinstance(size, str) else int(size)
    except (TypeError, ValueError):
        size = 0x1000
    if size <= 0:
        size = 0x1000
    return pa, size


def collect_layout(root: Path, plan: dict) -> dict:
    """Derive language-neutral per-app binding data from an AssemblyPlan."""
    root = Path(root)
    domains = plan.get("domains") or {}
    instances = plan.get("instances") or {}
    links = list(plan.get("links") or [])

    interfaces = binding_interfaces(root)
    endpoint_names = _endpoint_names(root)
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

    # Per-interface provider map.  The provider ops symbol convention is
    # <component_id>_ops with non-alphanumeric chars mapped to underscore.
    providers: dict[str, dict[str, dict]] = {
        interface_id: {} for interface_id in interfaces
    }
    for interface_id in interfaces:
        disk_index = 0
        for name, instance in instances.items():
            if interface_id not in (instance.get("interfaces") or []):
                continue
            component_id = str(instance.get("component_id") or "")
            doc = component(component_id)
            if doc.get("role") not in ("driver", "service"):
                continue
            device_id = instance.get("device_id")
            mmio = _component_mmio(doc)
            providers[interface_id][str(name)] = {
                "name": str(name),
                "domain": str(instance.get("domain") or ""),
                "component_id": component_id,
                "ops": f"{_slug(component_id)}_ops",
                "disk_index": disk_index,
                "endpoint": int(instance.get("endpoint") or 0),
                "device_id": int(device_id) if device_id is not None else None,
                "mmio_pa": mmio[0] if mmio else 0,
                "mmio_size": mmio[1] if mmio else 0,
            }
            disk_index += 1

    apps: dict[str, dict] = {}
    for domain_name, domain in domains.items():
        if domain.get("kind") != "process":
            continue
        app_id = str(domain_name)
        info = {
            "id": app_id,
            "entry": app_id,
            "component_id": "",
            "mounts": [],
            "root_mount": {},
            "config": {},
            "endpoint": 0,
            "service_endpoint": 0,
            "is_service": False,
            "boot_uart": False,
            "devices_by_interface": {},
            "interfaces": {},
            "grants": [],
            "needs_mmio": False,
            "mmio_pa": 0,
            "mmio_size": 0,
        }
        entry_name, entry_instance = _entry_instance_name(
            instances, app_id, domain
        )
        if not entry_instance or not entry_name:
            apps[app_id] = info
            continue
        info["entry"] = entry_name
        info["component_id"] = str(entry_instance.get("component_id") or "")
        config = copy.deepcopy(entry_instance.get("config") or {})
        if not isinstance(config, dict):
            raise BindingPlanError(f"app {app_id}: config must be a mapping")
        info["config"] = config
        raw_mounts = config.get("mounts") or []
        if not isinstance(raw_mounts, list):
            raise BindingPlanError(f"app {app_id}: config.mounts must be a list")
        mounts = [
            _mount_entry(item, f"app {app_id}: mounts[{index}]")
            for index, item in enumerate(raw_mounts)
        ]
        if mounts and "root" not in config:
            raise BindingPlanError(
                f"app {app_id}: config.mounts requires an explicit config.root"
            )
        root_mount: dict = {}
        if "root" in config:
            root_mount = _mount_entry(config.get("root"), f"app {app_id}: root")
        mount_paths = []
        if root_mount:
            mount_paths.append(root_mount["path"])
        for mount in mounts:
            if mount["path"] in mount_paths:
                raise BindingPlanError(
                    f"app {app_id}: duplicate mountpoint {mount['path']}"
                )
            mount_paths.append(mount["path"])
        info["mounts"] = mounts
        info["root_mount"] = root_mount
        boot_uart = config.get("boot_uart", False)
        if not isinstance(boot_uart, bool):
            raise BindingPlanError(f"app {app_id}: boot_uart must be a boolean")
        info["boot_uart"] = boot_uart

        domain_members = [
            (name, instance)
            for name, instance in instances.items()
            if instance.get("domain") == app_id
        ]
        # A driver compiled into this app may itself require another
        # interface (for example camera -> gpio/i2c).  Follow the link graph
        # from the app entry so those direct providers are described in the
        # generated per-app binding table too.
        reachable_names: set[str] = {entry_name}
        changed = True
        while changed:
            changed = False
            for link in links:
                if str(link.get("consumer") or "") not in reachable_names:
                    continue
                provider_name = str(link.get("provider") or "")
                if provider_name and provider_name not in reachable_names:
                    reachable_names.add(provider_name)
                    changed = True

        all_devices: list[dict] = []
        grants: list[int] = []
        needs_mmio = False
        app_service_endpoint = 0

        for interface_id, meta in interfaces.items():
            iface_providers = providers[interface_id]
            local = [
                iface_providers[name]
                for name, _instance in domain_members
                if name in iface_providers
            ]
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
                        "mmio_pa": provider.get("mmio_pa", 0),
                        "mmio_size": provider.get("mmio_size", 0),
                    }
                )

            for link in links:
                if link.get("consumer") not in reachable_names:
                    continue
                if link.get("interface") != interface_id:
                    continue
                provider = iface_providers.get(str(link.get("provider")))
                if not provider:
                    continue
                if link.get("binding") in _DIRECT_BINDINGS:
                    add_device(
                        {
                            "name": provider["name"],
                            "binding": "direct",
                            "ops": provider["ops"],
                            "instance": provider["disk_index"],
                            "endpoint": 0,
                            "device_id": 0,
                            "service": None,
                            "mmio_pa": provider.get("mmio_pa", 0),
                            "mmio_size": provider.get("mmio_size", 0),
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
            local_endpoints = [
                item["endpoint"] for item in local if item["endpoint"] > 0
            ]
            if local_endpoints:
                service_endpoint = local_endpoints[0]
                ordered = sorted(
                    local,
                    key=lambda item: (
                        item["device_id"]
                        if item["device_id"] is not None
                        else 1 << 30
                    ),
                )
                service_info = {
                    "name": app_id,
                    "endpoint": service_endpoint,
                    "devices": [item["name"] for item in ordered],
                }
                if app_service_endpoint <= 0:
                    app_service_endpoint = service_endpoint

            info["interfaces"][interface_id] = {
                "devices": devices,
                "service": service_info,
            }
            info["devices_by_interface"][interface_id] = devices
            all_devices.extend(devices)

        for device in all_devices:
            if device["binding"] == "ipc" and device["endpoint"] > 0:
                if device["endpoint"] not in grants:
                    grants.append(device["endpoint"])
            if device["binding"] == "direct":
                needs_mmio = True
            if (
                device["binding"] == "direct"
                and info["mmio_pa"] == 0
                and int(device.get("mmio_pa") or 0) > 0
            ):
                info["mmio_pa"] = int(device["mmio_pa"])
                info["mmio_size"] = int(device.get("mmio_size") or 0x1000)
        info["grants"] = grants
        info["needs_mmio"] = needs_mmio
        if app_service_endpoint <= 0:
            for _name, instance in domain_members:
                endpoint = int(instance.get("endpoint") or 0)
                if endpoint > 0:
                    app_service_endpoint = endpoint
                    break
        info["service_endpoint"] = app_service_endpoint
        info["is_service"] = bool(app_service_endpoint > 0)
        if "endpoint" in config:
            endpoint = _endpoint_id(
                config.get("endpoint"), endpoint_names,
                f"app {app_id}: config.endpoint"
            )
        else:
            endpoint = app_service_endpoint
        info["endpoint"] = endpoint
        if "grants" in config and config.get("grants") is not None:
            configured_grants = _grant_list(
                config.get("grants"), endpoint_names,
                f"app {app_id}: config.grants"
            )
        else:
            configured_grants = _grant_list(
                (plan.get("defaults") or {}).get("app_grants") or [],
                endpoint_names,
                "assembly.defaults.app_grants",
            )
        merged_grants: list[int] = []
        for item in list(configured_grants) + list(grants):
            if item not in merged_grants:
                merged_grants.append(item)
        info["grants"] = merged_grants
        config_entries: list[dict] = []
        seen_config_instances: set[str] = set()
        config_sources = [name for name, _inst in domain_members]
        for link in links:
            if link.get("consumer") == entry_name:
                provider_name = str(link.get("provider") or "")
                if provider_name and provider_name not in config_sources:
                    config_sources.append(provider_name)
        for member_name in config_sources:
            if member_name in seen_config_instances:
                continue
            seen_config_instances.add(member_name)
            member = instances.get(member_name) or {}
            for key, value in _flatten_config(member.get("config") or {}):
                config_entries.append(
                    {
                        "instance": member_name,
                        "key": key,
                        "value": value,
                    }
                )
        info["instance_config"] = config_entries
        apps[app_id] = info

    _validate_layout(plan, apps)
    return {
        "interfaces": interfaces,
        "apps": apps,
    }


def _validate_layout(plan: dict, apps: dict[str, dict]) -> None:
    endpoints: dict[int, str] = {}
    boot_uart_owners: list[str] = []
    for app_id, info in apps.items():
        endpoint = int(info.get("endpoint") or 0)
        if endpoint > 0:
            if endpoint in endpoints:
                raise BindingPlanError(
                    f"duplicate app endpoint {endpoint}: "
                    f"{endpoints[endpoint]}, {app_id}"
                )
            endpoints[endpoint] = app_id
        if info.get("boot_uart"):
            boot_uart_owners.append(app_id)
        config = info.get("config") or {}
        if "startup" not in config:
            continue
        value = config.get("startup")
        if value is True:
            continue
        if not isinstance(value, dict):
            raise BindingPlanError(
                f"app {app_id}: config.startup must be true or a mapping"
            )
        for key in value:
            if key != "cpu":
                raise BindingPlanError(
                    f"app {app_id}: config.startup has unknown field {key!r}"
                )
        cpu = value.get("cpu", -1)
        if isinstance(cpu, bool) or not isinstance(cpu, int) or cpu < -1:
            raise BindingPlanError(
                f"app {app_id}: config.startup.cpu must be an integer >= -1"
            )
    if len(boot_uart_owners) > 1:
        raise BindingPlanError(
            "boot_uart can only be assigned to one app: "
            + ", ".join(boot_uart_owners)
        )
    known_endpoints = set(endpoints)
    for instance in (plan.get("instances") or {}).values():
        endpoint = int(instance.get("endpoint") or 0)
        if endpoint > 0:
            known_endpoints.add(endpoint)
    for app_id, info in apps.items():
        for endpoint in info.get("grants") or []:
            if endpoint not in known_endpoints:
                raise BindingPlanError(
                    f"app {app_id}: grant endpoint {endpoint} is not defined"
                )


def collect_apps(root: Path, plan: dict) -> dict[str, dict]:
    """Compatibility helper returning the per-app portion of the layout."""
    return collect_layout(root, plan)["apps"]
