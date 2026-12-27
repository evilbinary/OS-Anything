# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-25
#
# Build-time image configuration generation shared by image families:
# profile account seed (users.seed.json with PIN hashes), identity store
# location, login config, and /etc/fstab for generated bind mounts.

from __future__ import annotations

import hashlib
import json
from pathlib import Path

from . import util

DEFAULT_IDENTITY_STORE_DIR = "/etc"
IDENTITY_STORE_FILENAME = "users.json"
IDENTITY_SEED_FILENAME = "users.seed.json"
DEFAULT_PIN_ITERS = 1000

OPT_LEVELS = ("0", "1", "2", "3")


def build_cflags(build_cfg: dict, base_cflags: list[str]) -> list[str]:
    flags = list(base_cflags)

    def _text_list(value) -> list[str]:
        if value is None:
            return []
        if isinstance(value, str):
            return [value] if value else []
        if isinstance(value, (list, tuple)):
            return [str(item) for item in value if str(item)]
        return []

    opt_level = build_cfg.get("opt_level")
    if opt_level is not None:
        level = str(opt_level).strip()
        if level.startswith("-O"):
            level = level[2:]
        elif level.startswith("O") or level.startswith("o"):
            level = level[1:]
        if level not in OPT_LEVELS:
            raise ValueError(
                f"unsupported build.opt_level {opt_level!r}; "
                f"expected one of {', '.join(OPT_LEVELS)}"
            )
        replacement = f"-O{level}"
        for index, flag in enumerate(flags):
            if flag.startswith("-O"):
                flags[index] = replacement
                break
        else:
            flags.append(replacement)
    for flag in _text_list(build_cfg.get("cflags")):
        flags.append(flag)
    return flags


def c_string(value: object) -> str:
    text = str(value if value is not None else "")
    text = text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", " ")
    return f'"{text}"'


def write_assembly_header(path: Path, plan: dict) -> None:
    domains = list((plan.get("domains") or {}).items())
    instances = list((plan.get("instances") or {}).values())
    links = list(plan.get("links") or [])
    lines = [
        "/* Generated from AssemblyPlan; do not edit. */",
        "#ifndef OA_ASSEMBLY_GENERATED_H",
        "#define OA_ASSEMBLY_GENERATED_H",
        "",
        "typedef struct {",
        "    const char *name;",
        "    const char *kind;",
        "    const char *entry;",
        "} oa_assembly_domain_t;",
        "",
        "typedef struct {",
        "    const char *name;",
        "    const char *component;",
        "    const char *domain;",
        "    const char *implementation;",
        "    int endpoint;",
        "    int device_id;",
        "} oa_assembly_instance_t;",
        "",
        "typedef struct {",
        "    const char *consumer;",
        "    const char *interface_id;",
        "    const char *provider;",
        "    const char *binding;",
        "    const char *transport;",
        "    const char *address;",
        "} oa_assembly_link_t;",
        "",
    ]
    if domains:
        lines.append("static const oa_assembly_domain_t g_oa_domains[] = {")
        for name, info in domains:
            lines.append(
                "    {"
                + ", ".join(
                    [
                        c_string(name),
                        c_string(info.get("kind")),
                        c_string(info.get("entry") or ""),
                    ]
                )
                + "},"
            )
        lines.append("};")
    else:
        lines.append(
            "static const oa_assembly_domain_t g_oa_domains[] = {{\"\", \"\", \"\"}};"
        )
    lines.append(f"#define OA_ASSEMBLY_DOMAIN_COUNT {len(domains)}")
    lines.append("")
    if instances:
        lines.append("static const oa_assembly_instance_t g_oa_instances[] = {")
        for info in instances:
            lines.append(
                "    {"
                + ", ".join(
                    [
                        c_string(info.get("name")),
                        c_string(info.get("component")),
                        c_string(info.get("domain")),
                        c_string(info.get("implementation") or ""),
                        str(int(info.get("endpoint") or 0)),
                        str(int(info.get("device_id") or 0)),
                    ]
                )
                + "},"
            )
        lines.append("};")
    else:
        lines.append(
            "static const oa_assembly_instance_t g_oa_instances[] = "
            "{{\"\", \"\", \"\", \"\", 0, 0}};"
        )
    lines.append(f"#define OA_ASSEMBLY_INSTANCE_COUNT {len(instances)}")
    lines.append("")
    if links:
        lines.append("static const oa_assembly_link_t g_oa_links[] = {")
        for link in links:
            lines.append(
                "    {"
                + ", ".join(
                    [
                        c_string(link.get("consumer")),
                        c_string(link.get("interface")),
                        c_string(link.get("provider")),
                        c_string(link.get("binding")),
                        c_string(link.get("transport") or ""),
                        c_string(link.get("address") or ""),
                    ]
                )
                + "},"
            )
        lines.append("};")
    else:
        lines.append(
            "static const oa_assembly_link_t g_oa_links[] = "
            "{{\"\", \"\", \"\", \"\", \"\", \"\"}};"
        )
    lines.append(f"#define OA_ASSEMBLY_LINK_COUNT {len(links)}")
    lines += ["", "#endif /* OA_ASSEMBLY_GENERATED_H */", ""]
    util.write_text_if_changed(path, "\n".join(lines))


def write_build_info_header(path: Path, system: dict, platform: dict) -> None:
    meta = system.get("metadata") or {}
    board = platform.get("board") or {}
    cpu = platform.get("cpu") or {}

    model = str(cpu.get("model") or "unknown cpu")
    display_names = {
        "cortex-a76": "Cortex-A76",
        "cortex-a55": "Cortex-A55",
        "cortex-a53": "Cortex-A53",
        "cortex-a35": "Cortex-A35",
        "cortex-a9": "Cortex-A9",
        "cortex-a8": "Cortex-A8",
        "cortex-a7": "Cortex-A7",
        "cortex-a15": "Cortex-A15",
        "arm926": "ARM926EJ-S",
        "arm926ej-s": "ARM926EJ-S",
        "arm1176": "ARM1176EJ-S",
        "rv64": "RV64",
        "riscv64": "RV64",
        "x86_64": "x86-64",
        "qemu64": "QEMU64",
        "x86": "x86",
        "qemu32": "QEMU32",
    }
    cpu_text = display_names.get(model.lower(), model)
    if cpu.get("cores"):
        cpu_text += f" x{cpu['cores']}"
    if cpu.get("clock"):
        cpu_text += f" @ {cpu['clock']}"

    board_name = str(board.get("model") or platform.get("id") or "unknown board")
    soc = board.get("soc")
    board_text = f"{board_name} ({soc})" if soc else board_name
    firmware = board.get("firmware") or platform.get("firmware") or "baremetal"
    homepage = (
        meta.get("homepage")
        or meta.get("repository")
        or "https://github.com/evilbinary/OS-Anything"
    )

    lines = [
        "#ifndef OA_BUILD_INFO_H",
        "#define OA_BUILD_INFO_H",
        f"#define OA_SYSTEM_NAME {c_string(meta.get('name') or 'OS-Anything')}",
        f"#define OA_SYSTEM_VERSION {c_string(meta.get('version') or '0.0.0')}",
        f"#define OA_PROJECT_URL {c_string(homepage)}",
        f"#define OA_PROJECT_AUTHOR {c_string(meta.get('author') or '')}",
        f"#define OA_BOARD_SUMMARY {c_string(board_text)}",
        f"#define OA_FIRMWARE_NAME {c_string(firmware)}",
        f"#define OA_CPU_SUMMARY {c_string(cpu_text)}",
        f"#define OA_PLATFORM_ID {c_string(platform.get('id') or '')}",
        "#endif",
    ]
    util.write_text_if_changed(path, "\n".join(lines) + "\n")




def identity_pin_hash(pin: str, salt_hex: str,
                      iterations: int = DEFAULT_PIN_ITERS) -> str:
    salt = salt_hex.encode("ascii")
    digest = hashlib.sha256(salt + pin.encode("utf-8")).digest()
    for _ in range(1, max(1, iterations)):
        digest = hashlib.sha256(digest + salt).digest()
    return digest.hex()


def users_json_bytes(build_cfg: dict) -> bytes | None:
    users = build_cfg.get("users")
    if not users:
        return None
    if not isinstance(users, list):
        raise RuntimeError("build.users must be a list")
    entries: list[dict] = []
    seen_uids: set[int] = set()
    seen_names: set[str] = set()
    next_uid = 1000
    for idx, raw in enumerate(users):
        if not isinstance(raw, dict):
            raise RuntimeError(f"build.users[{idx}] must be a mapping")
        name = str(raw.get("name") or "")
        pin = str(raw.get("pin") or "")
        if not name or len(name) >= 32 or "/" in name or "\\" in name:
            raise RuntimeError(f"build.users[{idx}] invalid name")
        if not pin or len(pin) > 64:
            raise RuntimeError(f"build.users[{idx}] invalid pin")
        display = str(raw.get("display") or name)
        if len(display) >= 40:
            raise RuntimeError(f"build.users[{idx}] display too long")
        avatar = str(raw.get("avatar") or "")
        if len(avatar) >= 16:
            raise RuntimeError(f"build.users[{idx}] avatar too long")
        role = str(raw.get("role") or "standard").lower()
        if role in ("admin", "administrator"):
            role = "admin"
        elif role in ("guest", "standard"):
            pass
        else:
            raise RuntimeError(f"build.users[{idx}] invalid role: {role}")
        uid = raw.get("uid")
        if uid is None:
            while next_uid in seen_uids:
                next_uid += 1
            uid = next_uid
        try:
            uid = int(uid)
        except (TypeError, ValueError) as exc:
            raise RuntimeError(f"build.users[{idx}] invalid uid") from exc
        if uid < 1000 or uid >= 65534:
            raise RuntimeError(f"build.users[{idx}] uid out of user range")
        if uid in seen_uids:
            raise RuntimeError(f"build.users[{idx}] duplicate uid {uid}")
        if name in seen_names:
            raise RuntimeError(f"build.users[{idx}] duplicate name {name}")
        seen_uids.add(uid)
        seen_names.add(name)
        next_uid = max(next_uid, uid + 1)
        salt = hashlib.sha256(
            f"osa-users:{uid}:{name}".encode("utf-8")
        ).hexdigest()[:16]
        entries.append({
            "uid": uid,
            "name": name,
            "display": display,
            "role": role,
            "auto_login": bool(raw.get("auto_login", False)),
            "disabled": bool(raw.get("disabled", False)),
            "avatar": avatar,
            "pin_salt": salt,
            "pin_hash": identity_pin_hash(pin, salt),
            "pin_iters": DEFAULT_PIN_ITERS,
        })
    document = {
        "version": 1,
        "next_uid": max((int(u["uid"]) for u in entries), default=1000) + 1,
        "default_uid": 1000,
        "users": entries,
    }
    return (json.dumps(document, ensure_ascii=False, separators=(",", ":")) +
            "\n").encode("utf-8")


def normalize_store_dir(raw: object) -> str:
    if not isinstance(raw, str) or not raw.startswith("/") or ".." in raw:
        return DEFAULT_IDENTITY_STORE_DIR
    clean = raw.rstrip("/")
    if not clean or len(clean) >= 64:
        return DEFAULT_IDENTITY_STORE_DIR
    return clean


def identity_store_dir(assembly_plan: dict | None) -> str:
    instances = (assembly_plan or {}).get("instances") or {}
    inst = instances.get("identity") or {}
    cfg = inst.get("config") if isinstance(inst, dict) else {}
    if not isinstance(cfg, dict):
        cfg = {}
    nested = cfg.get("config") if isinstance(cfg.get("config"), dict) else {}
    raw = nested.get("store_dir") or cfg.get("store_dir")
    return normalize_store_dir(raw)


def _session_login_app(assembly_plan: dict | None) -> str:
    instances = (assembly_plan or {}).get("instances") or {}
    inst = instances.get("session-launcher") or {}
    cfg = inst.get("config") if isinstance(inst, dict) else {}
    if not isinstance(cfg, dict):
        cfg = {}
    nested = cfg.get("config") if isinstance(cfg.get("config"), dict) else {}
    login = nested.get("login") if isinstance(nested.get("login"), dict) else {}
    app = login.get("app") or nested.get("app") or cfg.get("app")
    return str(app or "yui-shell")


def login_conf_bytes(build_cfg: dict, assembly_plan: dict | None) -> bytes | None:
    raw_users = build_cfg.get("users") or []
    if not isinstance(raw_users, list):
        raise RuntimeError("build.users must be a list")
    auto = [u for u in raw_users
            if isinstance(u, dict) and u.get("auto_login")]
    if not auto:
        return None
    if len(auto) > 1:
        raise RuntimeError("build.users: only one auto_login account is allowed")
    raw = auto[0]
    name = str(raw.get("name") or "")
    pin = str(raw.get("pin") or "")
    if not name or not pin or "\n" in pin or "\r" in pin:
        raise RuntimeError("build.users: invalid auto_login account")
    users_data = users_json_bytes(build_cfg)
    doc = json.loads(users_data) if users_data else {"users": []}
    entry = next((u for u in doc.get("users") or []
                  if u.get("name") == name), None)
    if entry is None:
        raise RuntimeError("build.users: auto_login account missing uid")
    app = _session_login_app(assembly_plan)
    if not app or "\n" in app or "\r" in app:
        raise RuntimeError("session-launcher login.app is invalid")
    return (
        f"user={name}\n"
        f"pin={pin}\n"
        f"uid={entry['uid']}\n"
        f"app={app}\n"
    ).encode("utf-8")


def generated_config_files(system: dict, assembly_plan: dict | None) -> list[dict]:
    """Return build-time generated image files as {path, data, mode}."""
    build_cfg = system.get("build") or {}
    data = users_json_bytes(build_cfg)
    if data is None:
        return []
    store_dir = identity_store_dir(assembly_plan)
    files = [{
        "path": f"{store_dir.lstrip('/')}/{IDENTITY_SEED_FILENAME}",
        "data": data,
        "mode": 0o100600,
    }]
    login_data = login_conf_bytes(build_cfg, assembly_plan)
    if login_data is not None:
        files.append({
            "path": "etc/login.conf",
            "data": login_data,
            "mode": 0o100600,
        })
    return files


def image_config_files(system: dict, assembly_plan: dict | None,
                       run_cfg: dict, app_layout: dict) -> list[dict]:
    """Collect all build-time generated config files for an image.

    Image families can install the returned {path, data, mode} entries into
    whichever root filesystem they produce (ext2, FAT, initramfs, ...).
    """
    files = generated_config_files(system, assembly_plan)
    store_dir = identity_store_dir(assembly_plan)
    fstab = fstab_text(run_cfg, app_layout, system.get("build") or {},
                       store_dir)
    if fstab is not None:
        files.append({
            "path": "etc/fstab",
            "data": fstab.encode("utf-8"),
            "mode": 0o100644,
        })
    if (system.get("build") or {}).get("users"):
        # Persistent /users needs existing ext2 directories for the bind
        # mount; this placeholder creates both /users and /users/Public.
        files.append({"path": "users/Public/.keep", "data": b"",
                      "mode": 0o100644})
    return files


def fstab_text(run_cfg: dict, app_layout: dict,
               build_cfg: dict | None = None,
               store_dir: str = DEFAULT_IDENTITY_STORE_DIR) -> str | None:
    """Render image /etc/fstab from run mounts, accounts mount and app mounts."""
    lines: list[str] = []
    bind_lines: list[str] = []
    for mount in run_cfg.get("mounts") or []:
        path = str(mount.get("path") or "")
        source = str(mount.get("source") or "")
        if path.startswith("/") and source.startswith("/"):
            bind_lines.append(f"{path} {source}")
    if build_cfg and build_cfg.get("users"):
        store = normalize_store_dir(store_dir)
        required = ["/etc", "/users"]
        if store != "/etc" and store != "/users":
            required.append(store)
        for target in required:
            if not any(line.startswith(target + " ") for line in bind_lines):
                bind_lines.append(f"{target} /ext2{target}")
    if bind_lines:
        lines.append("# target source")
        lines.extend(bind_lines)

    device_lines: list[str] = []
    for app in (app_layout.get("apps") or {}).values():
        for mount in app.get("mounts") or []:
            if not isinstance(mount, dict):
                continue
            device = str(mount.get("device") or "")
            path = str(mount.get("path") or "")
            fs = str(mount.get("fs") or "")
            if device and path.startswith("/") and fs:
                device_lines.append(f"{device} {path} {fs}")
    if device_lines:
        lines.append("# device mountpoint fs")
        lines.extend(device_lines)

    if not lines:
        return None
    return "\n".join(lines) + "\n"
