# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16
#
# Generic C firmware code emitter for binding layouts.
#
# Consumes the language-neutral layout from binding_plan.py and emits per-app
# C config headers/tables for every binding-backed interface.  It does not
# know interface-specific names; all identifiers derive from interface
# metadata and binding entries.

from __future__ import annotations

from pathlib import Path

from . import util


def _c_string(value: object) -> str:
    text = str(value if value is not None else "")
    text = text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", " ")
    return f'"{text}"'


def _slug(text: object) -> str:
    out = "".join(ch if ch.isalnum() else "_" for ch in str(text))
    return out or "app"


def write_common_headers(build_dir: Path, layout: dict) -> None:
    build_dir = Path(build_dir)
    for meta in layout.get("interfaces", {}).values():
        slug = meta["slug"]
        macro = meta["macro"]
        text = f'''/* Generated from AssemblyPlan bindings; do not edit. */
#ifndef OA_{macro}_APP_GENERATED_H
#define OA_{macro}_APP_GENERATED_H

#define OA_{macro}_BINDING_DIRECT 1
#define OA_{macro}_BINDING_IPC 2

struct oa_{slug}_ops;

typedef struct {{
    const char *name;
    int binding;
    const struct oa_{slug}_ops *ops;
    int instance;
    int endpoint;
    int device_id;
    const char *service;
}} oa_{slug}_device_t;

typedef struct {{
    const char *service_name;
    int service_endpoint;
    const char *const *service_devices;
    unsigned long service_device_count;
    const oa_{slug}_device_t *devices;
    unsigned long device_count;
}} oa_{slug}_app_config_t;

extern const oa_{slug}_app_config_t g_oa_{slug}_app_config;

#endif /* OA_{macro}_APP_GENERATED_H */
'''
        util.write_text_if_changed(
            build_dir / f"oa_{slug}_app.generated.h", text
        )


def _write_app_header(app_dir: Path, app_id: str, info: dict) -> None:
    app_id = str(info.get("id") or app_id)
    root = info.get("root_mount") if isinstance(info.get("root_mount"), dict) else {}
    root_device = str(root.get("device") or "")
    root_fs = str(root.get("fs") or "")
    root_path = str(root.get("path") or "")
    header = [
        "/* Generated from AssemblyPlan; do not edit. */",
        "#ifndef OA_APP_CONFIG_GENERATED_H",
        "#define OA_APP_CONFIG_GENERATED_H",
        "",
        f"#define OA_APP_NAME {_c_string(app_id)}",
        f"#define OA_APP_ENDPOINT {int(info.get('endpoint') or 0)}",
        f"#define OA_APP_ROOT_DEVICE {_c_string(root_device)}",
        f"#define OA_APP_ROOT_FS {_c_string(root_fs)}",
        f"#define OA_APP_ROOT_PATH {_c_string(root_path)}",
        "",
        "#endif /* OA_APP_CONFIG_GENERATED_H */",
        "",
    ]
    util.write_text_if_changed(
        app_dir / "oa_app_config.generated.h", "\n".join(header)
    )


def _write_interface_app_source(
    app_dir: Path,
    app_id: str,
    meta: dict,
    interface_info: dict,
) -> Path:
    slug = meta["slug"]
    macro = meta["macro"]
    devices = list(interface_info.get("devices") or [])
    service = interface_info.get("service") or {}
    service_devices = list(service.get("devices") or [])
    used_ops: list[str] = []
    for device in devices:
        if device.get("binding") == "direct":
            ops = str(device.get("ops") or "")
            if ops and ops not in used_ops:
                used_ops.append(ops)

    source = [
        "/* Generated from AssemblyPlan bindings; do not edit. */",
        f'#include "oa_{slug}_app.generated.h"',
        "",
    ]
    for ops in used_ops:
        source.append(f"extern const struct oa_{slug}_ops {ops};")
    if used_ops:
        source.append("")
    if devices:
        source.append(
            f"static const oa_{slug}_device_t g_oa_app_bindings[] = {{"
        )
        for device in devices:
            direct = device.get("binding") == "direct"
            ops_expr = f"&{device.get('ops')}" if direct else "0"
            binding_expr = (
                f"OA_{macro}_BINDING_DIRECT"
                if direct
                else f"OA_{macro}_BINDING_IPC"
            )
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
                        binding_expr,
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
            f"static const oa_{slug}_device_t g_oa_app_bindings[] = "
            "{{0, 0, 0, 0, 0, 0, 0}};"
        )
    source.append(f"#define OA_APP_DEVICE_COUNT {len(devices)}")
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
    source.append(
        f"const oa_{slug}_app_config_t g_oa_{slug}_app_config = {{"
    )
    source.append(f"    {_c_string(service.get('name') or app_id)},")
    source.append(f"    {int(service.get('endpoint') or 0)},")
    source.append("    g_oa_app_service_devices,")
    source.append("    OA_APP_SERVICE_DEVICE_COUNT,")
    source.append("    g_oa_app_bindings,")
    source.append("    OA_APP_DEVICE_COUNT,")
    source.append("};")
    source.append("")
    path = app_dir / f"oa_{slug}_app.c"
    util.write_text_if_changed(path, "\n".join(source))
    return path


def write_startup_header(
    build_dir: Path, layout: dict, app_order: list[str]
) -> Path:
    """Generate init's startup app table from profile config or app defaults."""
    build_dir = Path(build_dir)
    apps = layout.get("apps") or {}
    order = [str(app_id) for app_id in app_order]
    startup_apps = [
        app_id
        for app_id, info in apps.items()
        if isinstance(info.get("config"), dict)
        and "startup" in info["config"]
    ]
    missing = sorted(app_id for app_id in startup_apps if app_id not in order)
    if missing:
        raise ValueError(
            "config.startup references unknown app: " + ", ".join(missing)
        )
    configured = any(
        isinstance((apps.get(str(app_id)) or {}).get("config"), dict)
        and "startup" in (apps.get(str(app_id)) or {}).get("config", {})
        for app_id in app_order
    )
    entries: list[tuple[str, int]] = []
    seen: set[str] = set()

    def add(app_id: str, cpu: int, strict: bool = False) -> None:
        if app_id in seen:
            return
        if app_id not in apps:
            if strict:
                raise ValueError(f"startup references unknown app {app_id}")
            return
        seen.add(app_id)
        entries.append((app_id, cpu))

    if configured:
        for app_id in app_order:
            info = apps.get(str(app_id)) or {}
            config = info.get("config") or {}
            if "startup" not in config:
                continue
            value = config.get("startup")
            if value is True:
                add(str(app_id), -1, strict=True)
            elif isinstance(value, dict):
                cpu = value.get("cpu", -1)
                if isinstance(cpu, bool) or not isinstance(cpu, int) or cpu < -1:
                    raise ValueError(
                        f"app {app_id}: config.startup.cpu must be an integer >= -1"
                    )
                add(str(app_id), cpu, strict=True)
            else:
                raise ValueError(
                    f"app {app_id}: config.startup must be true or a mapping"
                )
    else:
        # Default app code table: bootstrap control-plane services, registered
        # device services, and core userland services.
        for app_id, cpu in (
            ("service", -1),
            ("console", -1),
            ("clock", -1),
        ):
            add(app_id, cpu)
        for app_id in app_order:
            info = apps.get(str(app_id)) or {}
            if info.get("is_service"):
                add(str(app_id), -1)
        for app_id, cpu in (
            ("vfs", -1),
            ("worker", 1),
            ("shell", 1),
            ("captest", -1),
        ):
            add(app_id, cpu)

    lines = [
        "/* Generated from AssemblyPlan startup config; do not edit. */",
        "#ifndef OA_STARTUP_GENERATED_H",
        "#define OA_STARTUP_GENERATED_H",
        "",
        "typedef struct {",
        "    const char *name;",
        "    int cpu;",
        "} oa_startup_app_t;",
        "",
    ]
    if entries:
        lines.append(
            "static const oa_startup_app_t g_oa_startup_apps[] = {"
        )
        for app_id, cpu in entries:
            lines.append(
                f"    {{{_c_string(app_id)}, {cpu}}},"
            )
        lines.append("};")
    else:
        lines.append(
            "static const oa_startup_app_t g_oa_startup_apps[] = "
            '{{0, -1}};'
        )
    lines.append(f"#define OA_STARTUP_APP_COUNT {len(entries)}")
    lines += ["", "#endif /* OA_STARTUP_GENERATED_H */", ""]
    path = build_dir / "oa_startup.generated.h"
    util.write_text_if_changed(path, "\n".join(lines))
    return path


def _write_instance_config_source(app_dir: Path, info: dict) -> Path:
    entries = list(info.get("instance_config") or [])
    lines = [
        "/* Generated from AssemblyPlan instance config; do not edit. */",
        '#include "oa_config.h"',
        "",
        "typedef struct {",
        "    const char *instance;",
        "    const char *key;",
        "    const char *value;",
        "} oa_instance_config_entry_t;",
        "",
        "static const oa_instance_config_entry_t g_oa_instance_config[] = {",
    ]
    if entries:
        for entry in entries:
            lines.append(
                "    {"
                + ", ".join(
                    [
                        _c_string(entry.get("instance")),
                        _c_string(entry.get("key")),
                        _c_string(entry.get("value")),
                    ]
                )
                + "},"
            )
    else:
        lines.append("    {0, 0, 0},")
    lines += [
        "};",
        f"#define OA_INSTANCE_CONFIG_COUNT {len(entries)}",
        "",
        "static int oa_config_text_eq(const char *a, const char *b) {",
        "    if (!a || !b) {",
        "        return 0;",
        "    }",
        "    while (*a && *a == *b) {",
        "        a++;",
        "        b++;",
        "    }",
        "    return *a == 0 && *b == 0;",
        "}",
        "",
        "const char *oa_instance_config_get(const char *instance, const char *key) {",
        "    if (!instance || !key) {",
        "        return 0;",
        "    }",
        "    for (unsigned long i = 0; i < OA_INSTANCE_CONFIG_COUNT; i++) {",
        "        if (oa_config_text_eq(g_oa_instance_config[i].instance, instance) &&",
        "            oa_config_text_eq(g_oa_instance_config[i].key, key)) {",
        "            return g_oa_instance_config[i].value;",
        "        }",
        "    }",
        "    return 0;",
        "}",
        "",
        "int oa_instance_config_get_int(const char *instance, const char *key,",
        "                               int default_value) {",
        "    const char *text = oa_instance_config_get(instance, key);",
        "    if (!text) {",
        "        return default_value;",
        "    }",
        "    while (*text == ' ' || *text == '\\t') {",
        "        text++;",
        "    }",
        "    int sign = 1;",
        "    if (*text == '-') {",
        "        sign = -1;",
        "        text++;",
        "    } else if (*text == '+') {",
        "        text++;",
        "    }",
        "    if (*text < '0' || *text > '9') {",
        "        return default_value;",
        "    }",
        "    int value = 0;",
        "    while (*text >= '0' && *text <= '9') {",
        "        value = value * 10 + (*text - '0');",
        "        text++;",
        "    }",
        "    return value * sign;",
        "}",
        "",
    ]
    path = app_dir / "oa_instance_config.c"
    util.write_text_if_changed(path, "\n".join(lines))
    return path


def write_app(build_dir: Path, app_id: str, layout: dict) -> dict:
    """Write generic app config header and all binding tables for one app."""
    build_dir = Path(build_dir)
    app_id = str(app_id)
    info = (layout.get("apps") or {}).get(app_id) or {}
    app_dir = build_dir / "apps" / _slug(app_id)
    app_dir.mkdir(parents=True, exist_ok=True)
    _write_app_header(app_dir, app_id, info)

    sources: list[Path] = [
        _write_instance_config_source(app_dir, info),
    ]
    for interface_id, meta in (layout.get("interfaces") or {}).items():
        c_bindings = meta.get("languages") or []
        if c_bindings and "c" not in c_bindings:
            continue
        iface_info = (info.get("interfaces") or {}).get(interface_id) or {}
        sources.append(
            _write_interface_app_source(app_dir, app_id, meta, iface_info)
        )
    return {
        "include_dir": app_dir,
        "sources": sources,
        "config": info,
    }


def write_apps(build_dir: Path, layout: dict) -> dict[str, dict]:
    write_common_headers(build_dir, layout)
    out: dict[str, dict] = {}
    for app_id in (layout.get("apps") or {}):
        out[app_id] = write_app(build_dir, app_id, layout)
    return out
