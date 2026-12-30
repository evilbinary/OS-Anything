# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-15
#
# Generic component assembly model: domain / instance / link -> AssemblyPlan.
#
# Legacy profile fields (components, build.user_apps, bindings) are normalized
# into the same plan.  Resolution validates component/interface references,
# derives link bindings from domain relationships, checks needs DAGs, and
# allocates derived endpoint/device ids.

from __future__ import annotations

import copy
from pathlib import Path

from . import spec, util

DOMAIN_KINDS = ("kernel", "process", "host", "remote")
LINK_BINDINGS = ("direct", "ipc", "kernel", "sim", "host", "rpc")
ENDPOINT_BASE = 8


class AssemblyError(ValueError):
    pass


def split_ref(ref: str) -> tuple[str, str | None]:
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


def _canonical_ref(component_id: str, version: str | None) -> str:
    return f"{component_id}@{version}" if version else component_id


def _load_component(root: Path, component_id: str, cache: dict | None) -> dict:
    if cache is not None and component_id in cache:
        return cache[component_id]
    component = spec.load_component(root, component_id)
    if cache is not None:
        cache[component_id] = component
    return component


def _has_local_resources(instance: dict, component: dict) -> bool:
    if instance.get("resources"):
        return True
    resources = component.get("resources") or {}
    if not isinstance(resources, dict):
        return False
    return any(bool(resources.get(key)) for key in ("mmio", "irq", "dma"))


def derive_binding(
    consumer_domain: str,
    consumer_kind: str,
    provider_domain: str,
    provider_kind: str,
) -> str | None:
    if consumer_domain == provider_domain:
        return "host" if provider_kind == "host" else "direct"
    if consumer_kind == "remote" or provider_kind == "remote":
        return "rpc"
    if provider_kind == "kernel":
        return "kernel"
    if provider_kind == "process" and consumer_kind == "process":
        return "ipc"
    if provider_kind == "host" and consumer_kind == "host":
        return "host"
    if provider_kind == "host":
        return "host"
    if provider_kind == "process":
        return "ipc"
    return None


def _normalize_legacy(
    root: Path, system: dict, family: dict, cache: dict | None = None
) -> dict:
    build = system.get("build") or {}
    kernel_exclude = {str(item) for item in build.get("kernel_exclude") or []}
    family_kind = (family.get("build") or {}).get("kind")
    if family_kind == "sim-bundle":
        base_name, base_kind = "host", "host"
        base_entry = "sim-main"
    else:
        base_name, base_kind = "kernel", "kernel"
        base_entry = None

    domains: dict[str, dict] = {base_name: {"kind": base_kind}}
    if base_entry:
        domains[base_name]["entry"] = base_entry

    comp_entries: list[dict] = []
    for key, ref in (system.get("components") or {}).items():
        component_id, version = split_ref(str(ref))
        try:
            component = _load_component(root, component_id, cache)
        except Exception as exc:
            raise AssemblyError(str(exc)) from exc
        if base_kind == "kernel" and component.get("role") == "kernel" and not base_entry:
            base_entry = component_id
        excluded = str(key) in kernel_exclude or component_id in kernel_exclude
        comp_entries.append(
            {
                "name": str(key),
                "component": _canonical_ref(component_id, version),
                "component_id": component_id,
                "version": version,
                "component_doc": component,
                "excluded": excluded,
                "domain": None if excluded else base_name,
            }
        )

    if base_kind == "kernel" and base_entry:
        domains[base_name]["entry"] = base_entry

    raw_apps = build.get("user_apps")
    if raw_apps is None:
        raw_apps = system.get("apps") or []
    if not isinstance(raw_apps, list):
        raise AssemblyError("build.user_apps must be a list")

    apps: list[dict] = []
    for raw in raw_apps:
        if isinstance(raw, str):
            app_id = raw
            component_ref = raw
            config = {}
        elif isinstance(raw, dict):
            app_id = raw.get("id") or raw.get("component")
            component_ref = raw.get("component") or raw.get("id")
            config = {
                key: copy.deepcopy(value)
                for key, value in raw.items()
                if key not in ("id", "component")
            }
        else:
            raise AssemblyError("build.user_apps entries must be strings or mappings")
        if not app_id or not component_ref:
            raise AssemblyError("user app entry needs id and component")
        if isinstance(raw, dict) and raw.get("source"):
            raise AssemblyError(
                f"legacy user app {app_id}: source paths are not supported in assembly; "
                "use a component id"
            )
        component_id, version = split_ref(str(component_ref))
        try:
            component = _load_component(root, component_id, cache)
        except Exception as exc:
            raise AssemblyError(str(exc)) from exc
        apps.append(
            {
                "id": str(app_id),
                "component": _canonical_ref(component_id, version),
                "component_id": component_id,
                "version": version,
                "component_doc": component,
                "config": config,
            }
        )

    # Legacy provider map follows profile component order.  It is used only to
    # co-locate kernel-excluded provider components with the user process that
    # links them, matching what the legacy builders did.
    provider_map: dict[str, dict] = {}
    for entry in comp_entries:
        for interface_id in entry["component_doc"].get("provides") or []:
            provider_map.setdefault(str(interface_id), entry)

    for app in apps:
        app_id = app["id"]
        domains[app_id] = {"kind": "process", "entry": app_id}
        visited: set[str] = set()

        def place(entry: dict) -> None:
            if entry["name"] in visited:
                return
            visited.add(entry["name"])
            if entry["excluded"] and entry["domain"] is None:
                entry["domain"] = app_id
            for required in entry["component_doc"].get("requires") or []:
                provider = provider_map.get(str(required))
                if provider is not None and provider["excluded"]:
                    place(provider)

        def walk_app(component_doc: dict) -> None:
            for required in component_doc.get("requires") or []:
                provider = provider_map.get(str(required))
                if provider is not None and provider["excluded"]:
                    place(provider)

        walk_app(app["component_doc"])

    leftovers = [entry for entry in comp_entries if entry["domain"] is None]
    if leftovers:
        domains.setdefault("user", {"kind": "process", "entry": leftovers[0]["name"]})
        for entry in leftovers:
            entry["domain"] = "user"

    instances: dict[str, dict] = {}
    for entry in comp_entries:
        instance: dict = {
            "component": entry["component"],
            "domain": entry["domain"],
        }
        instances[entry["name"]] = instance
    for app in apps:
        instance = {
            "component": app["component"],
            "domain": app["id"],
            "_legacy_app": True,
        }
        if app["config"]:
            instance["config"] = app["config"]
        instances[app["id"]] = instance

    return {
        "domains": domains,
        "instances": instances,
        "links": [],
        "_source": "legacy",
        "_legacy_bindings": copy.deepcopy(system.get("bindings") or {}),
    }


def _normalize_declared(system: dict) -> dict:
    assembly = copy.deepcopy(system["assembly"])
    if not isinstance(assembly, dict):
        raise AssemblyError("assembly must be a mapping")
    domains = assembly.get("domains") or {}
    instances_in = assembly.get("instances") or {}
    if not isinstance(domains, dict):
        raise AssemblyError("assembly.domains must be a mapping")
    if not isinstance(instances_in, dict):
        raise AssemblyError("assembly.instances must be a mapping")

    default_domain = None
    for domain_name, domain in domains.items():
        if isinstance(domain, dict) and domain.get("kind") == "kernel":
            default_domain = domain_name
            break
    if default_domain is None:
        for domain_name, domain in domains.items():
            if isinstance(domain, dict) and domain.get("kind") == "host":
                default_domain = domain_name
                break
    if default_domain is None and len(domains) == 1:
        default_domain = next(iter(domains))

    instances: dict[str, dict] = {}
    for name, value in instances_in.items():
        if isinstance(value, str):
            if default_domain is None:
                raise AssemblyError(
                    f"assembly instance {name} needs a domain "
                    "(no default kernel/host domain)"
                )
            instances[str(name)] = {
                "component": value,
                "domain": default_domain,
            }
            continue
        if not isinstance(value, dict):
            raise AssemblyError(
                f"assembly instance {name} must be a component string or mapping"
            )
        item = copy.deepcopy(value)
        if not item.get("component"):
            raise AssemblyError(f"assembly instance {name} missing component")
        if not item.get("domain"):
            if default_domain is None:
                raise AssemblyError(
                    f"assembly instance {name} needs a domain "
                    "(no default kernel/host domain)"
                )
            item["domain"] = default_domain
        instances[str(name)] = item

    defaults_in = assembly.get("defaults") or {}
    if not isinstance(defaults_in, dict):
        raise AssemblyError("assembly.defaults must be a mapping")
    defaults: dict = {}
    for key in defaults_in:
        if key != "app_grants":
            raise AssemblyError(f"assembly.defaults has unknown field {key!r}")
    if "app_grants" in defaults_in:
        raw_grants = defaults_in.get("app_grants")
        if not isinstance(raw_grants, list):
            raise AssemblyError("assembly.defaults.app_grants must be a list")
        grants: list[object] = []
        for value in raw_grants:
            if isinstance(value, bool):
                raise AssemblyError(
                    "assembly.defaults.app_grants entries must be positive "
                    "integers or endpoint names"
                )
            if isinstance(value, int):
                if value <= 0:
                    raise AssemblyError(
                        "assembly.defaults.app_grants entries must be "
                        "positive integers or endpoint names"
                    )
            elif isinstance(value, str):
                if not value.strip():
                    raise AssemblyError(
                        "assembly.defaults.app_grants entries must be "
                        "positive integers or endpoint names"
                    )
                value = value.strip()
            else:
                raise AssemblyError(
                    "assembly.defaults.app_grants entries must be positive "
                    "integers or endpoint names"
                )
            if value not in grants:
                grants.append(value)
        defaults["app_grants"] = grants

    raw_apps = assembly.get("apps")
    app_entries: list[tuple[str, str, dict]] = []
    if raw_apps is not None:
        if isinstance(raw_apps, dict):
            for app_id, value in raw_apps.items():
                if isinstance(value, str):
                    app_entries.append((str(app_id), value, {}))
                elif isinstance(value, dict):
                    item = copy.deepcopy(value)
                    component_ref = item.pop("component", None) or str(app_id)
                    item.pop("id", None)
                    app_entries.append(
                        (str(app_id), str(component_ref), item)
                    )
                else:
                    raise AssemblyError(
                        f"assembly app {app_id} must be a component string or mapping"
                    )
        elif isinstance(raw_apps, list):
            for raw in raw_apps:
                if isinstance(raw, str):
                    app_entries.append((raw, raw, {}))
                elif isinstance(raw, dict):
                    app_id = raw.get("id") or raw.get("component")
                    component_ref = raw.get("component") or raw.get("id")
                    if not app_id or not component_ref:
                        raise AssemblyError(
                            "assembly app entry needs id and component"
                        )
                    config = {
                        key: copy.deepcopy(value)
                        for key, value in raw.items()
                        if key not in ("id", "component")
                    }
                    app_entries.append(
                        (str(app_id), str(component_ref), config)
                    )
                else:
                    raise AssemblyError(
                        "assembly app entries must be strings or mappings"
                    )
        else:
            raise AssemblyError("assembly.apps must be a mapping or list")

    for app_id, component_ref, config in app_entries:
        if app_id in domains:
            raise AssemblyError(
                f"assembly app {app_id} duplicates domain {app_id}"
            )
        if app_id in instances:
            raise AssemblyError(
                f"assembly app {app_id} duplicates instance {app_id}"
            )
        domains[app_id] = {"kind": "process", "entry": app_id}
        instance: dict = {
            "component": component_ref,
            "domain": app_id,
        }
        if config:
            instance["config"] = config
        instances[app_id] = instance

    return {
        "domains": domains,
        "instances": instances,
        "links": assembly.get("links") or [],
        "defaults": defaults,
        "_source": "declared",
        "_legacy_bindings": copy.deepcopy(system.get("bindings") or {}),
    }


def normalize(
    root: Path, system: dict, family: dict, cache: dict | None = None
) -> dict:
    root = Path(root)
    if system.get("assembly") is not None:
        if system.get("components"):
            raise AssemblyError(
                "system cannot define both assembly and legacy components"
            )
        if (system.get("build") or {}).get("user_apps"):
            raise AssemblyError(
                "system cannot define both assembly and legacy build.user_apps"
            )
        return _normalize_declared(system)
    return _normalize_legacy(root, system, family, cache)


def _check_rpc_protocol(root: Path, interface_id: str) -> None:
    bindings_dir = Path(root) / "system" / "shared" / "bindings"
    for path in sorted(bindings_dir.glob("*.rpc.yml")):
        try:
            doc = util.load_yaml(path)
        except Exception:
            continue
        if not isinstance(doc, dict):
            continue
        if doc.get("binding") == "rpc" and doc.get("interface") == interface_id:
            return
    raise AssemblyError(
        f"rpc link requires a {interface_id} protocol declaration "
        "(system/shared/bindings/*.rpc.yml)"
    )


def _legacy_override(bindings: dict, provider: dict) -> str | None:
    if not bindings:
        return None
    component_id = provider.get("component_id") or ""
    keys = {
        provider.get("name"),
        component_id,
        component_id.rsplit("/", 1)[-1],
    }
    for key, value in bindings.items():
        if str(key) not in keys:
            continue
        if isinstance(value, str):
            binding = value
        elif isinstance(value, dict):
            binding = value.get("binding")
        else:
            binding = None
        if binding in LINK_BINDINGS:
            return str(binding)
    return None


def _topo_order(
    instances: dict, deps: dict[str, set[str]]
) -> tuple[list[str], list[str]]:
    dependents: dict[str, list[str]] = {name: [] for name in instances}
    indegree: dict[str, int] = {}
    for name, items in deps.items():
        indegree[name] = len(items)
        for item in items:
            dependents[item].append(name)

    index = {name: i for i, name in enumerate(instances)}
    ready = sorted(
        (name for name in instances if indegree[name] == 0), key=index.get
    )
    order: list[str] = []
    while ready:
        current = ready.pop(0)
        order.append(current)
        for nxt in dependents[current]:
            indegree[nxt] -= 1
            if indegree[nxt] == 0:
                ready.append(nxt)
        ready.sort(key=index.get)
    remaining = [name for name in instances if name not in order]
    return order, remaining


def _startup_order(instances: dict, links: list[dict]) -> list[str]:
    needs_deps: dict[str, set[str]] = {name: set() for name in instances}
    for name, instance in instances.items():
        for need in instance.get("needs") or []:
            if need not in instances:
                raise AssemblyError(f"instance {name} needs unknown instance {need}")
            if need == name:
                raise AssemblyError(f"instance {name} cannot need itself")
            needs_deps[name].add(need)
    needs_order, needs_remaining = _topo_order(instances, needs_deps)
    if needs_remaining:
        raise AssemblyError(
            "assembly needs cycle: " + ", ".join(needs_remaining)
        )

    full_deps = {name: set(items) for name, items in needs_deps.items()}
    for link in links:
        if link["provider"] != link["consumer"]:
            full_deps[link["consumer"]].add(link["provider"])
    full_order, full_remaining = _topo_order(instances, full_deps)
    # Legacy kernel components can have mutually recursive interface
    # requirements (for example microkernel <-> syscall-mk).  Those are link
    # dependencies, not startup needs; fall back to the validated needs order.
    if full_remaining:
        return needs_order
    return full_order


def _assign_endpoints(domains: dict, instances: dict, links: list[dict]) -> None:
    targets = {
        link["provider"]
        for link in links
        if link["binding"] in ("ipc", "rpc")
    }
    if not targets:
        return
    reserved = {
        int(instance["endpoint"])
        for instance in instances.values()
        if instance.get("endpoint")
    }
    next_endpoint = ENDPOINT_BASE
    for domain_name, domain in domains.items():
        if domain["kind"] not in ("process", "remote"):
            continue
        members = [
            instance
            for instance in instances.values()
            if instance["domain"] == domain_name
        ]
        providers = [inst for inst in members if inst["name"] in targets]
        if not providers:
            continue
        explicit = [inst for inst in providers if inst.get("endpoint")]
        if explicit:
            endpoint = int(explicit[0]["endpoint"])
        else:
            while next_endpoint in reserved:
                next_endpoint += 1
            endpoint = next_endpoint
            next_endpoint += 1
        for device_id, instance in enumerate(providers):
            if not instance.get("endpoint"):
                instance["endpoint"] = endpoint
            instance["device_id"] = device_id


def resolve(
    root: Path,
    system: dict,
    family: dict,
    toolchain: dict | None = None,
    toolchain_id: str | None = None,
    target: str | None = None,
    interface_slots: set[str] | None = None,
    platform: dict | None = None,
) -> dict:
    root = Path(root)
    component_cache: dict = {}
    try:
        raw = normalize(root, system, family, component_cache)
    except AssemblyError:
        raise
    except Exception as exc:
        raise AssemblyError(str(exc)) from exc

    source = raw.get("_source", "legacy")
    legacy = source == "legacy"
    domains_in = raw.get("domains")
    instances_in = raw.get("instances")
    if not isinstance(domains_in, dict) or not domains_in:
        raise AssemblyError("assembly.domains must be a non-empty mapping")
    if not isinstance(instances_in, dict) or not instances_in:
        raise AssemblyError("assembly.instances must be a non-empty mapping")

    domains: dict[str, dict] = {}
    for domain_name, domain_raw in domains_in.items():
        if not isinstance(domain_raw, dict):
            raise AssemblyError(f"domain {domain_name} must be a mapping")
        kind = domain_raw.get("kind")
        if kind not in DOMAIN_KINDS:
            raise AssemblyError(
                f"domain {domain_name} has unknown kind {kind!r}; "
                f"expected one of {', '.join(DOMAIN_KINDS)}"
            )
        domain = {"kind": kind}
        for field in ("entry", "transport", "address", "config", "resources"):
            if field in domain_raw:
                domain[field] = copy.deepcopy(domain_raw[field])
        domains[str(domain_name)] = domain

    family_interfaces = set(
        interface_slots
        if interface_slots is not None
        else (family.get("interfaces") or {}).values()
    )
    family_id = str(family.get("id") or "")
    platform_arch = str((platform or {}).get("arch") or "")
    platform_cpu = (platform or {}).get("cpu") or {}
    platform_isa = str(platform_cpu.get("isa") or "")
    toolchain_language = (toolchain or {}).get("language")
    toolchain_languages = [
        str(item)
        for item in ((toolchain or {}).get("languages") or [])
    ]
    if toolchain_language and toolchain_language not in toolchain_languages:
        toolchain_languages.insert(0, str(toolchain_language))

    instances: dict[str, dict] = {}
    component_docs: dict[str, dict] = {}
    for name, instance_raw in instances_in.items():
        if not isinstance(instance_raw, dict):
            raise AssemblyError(f"instance {name} must be a mapping")
        component_ref = instance_raw.get("component")
        domain_name = instance_raw.get("domain")
        if not component_ref:
            raise AssemblyError(f"instance {name} missing component")
        if not domain_name:
            raise AssemblyError(f"instance {name} missing domain")
        if domain_name not in domains:
            raise AssemblyError(
                f"instance {name} references unknown domain {domain_name}"
            )
        component_id, version = split_ref(str(component_ref))
        try:
            component = _load_component(root, component_id, component_cache)
        except Exception as exc:
            raise AssemblyError(str(exc)) from exc
        if version and component.get("version") != version:
            raise AssemblyError(
                f"component version mismatch: {component_id}@{version}, "
                f"available {component.get('version')}"
            )
        legacy_app = legacy and bool(instance_raw.get("_legacy_app"))
        if not legacy_app:
            if (
                toolchain_languages
                and component.get("language") not in toolchain_languages
            ):
                raise AssemblyError(
                    f"language mismatch: toolchain {(toolchain_id or '')}="
                    f"{'/'.join(toolchain_languages)}, component "
                    f"{component_id}={component.get('language')}"
                )
            if (
                toolchain_id
                and component.get("toolchains")
                and toolchain_id not in component["toolchains"]
            ):
                raise AssemblyError(
                    f"component {component_id} does not support toolchain {toolchain_id}"
                )
            if target and target not in (component.get("targets") or []):
                raise AssemblyError(
                    f"component {component_id} does not support target {target}"
                )

        architectures = [str(item) for item in component.get("architectures") or []]
        if platform_arch and architectures and platform_arch not in architectures:
            raise AssemblyError(
                f"component {component_id} does not support arch {platform_arch} "
                f"(supports: {', '.join(architectures)})"
            )

        compatibility = spec.normalize_compatibility(component)
        compat_families = compatibility["families"]
        try:
            family_match = spec.compatibility_matches(compat_families, family_id)
        except ValueError as exc:
            raise AssemblyError(
                f"component {component_id} compatibility.families: {exc}"
            ) from exc
        if compat_families and family_id and not family_match:
            raise AssemblyError(
                f"component {component_id} does not support family {family_id} "
                f"(supports: {', '.join(compat_families)})"
            )
        domain_kind = domains[domain_name]["kind"]
        compat_domains = compatibility["domain"]
        try:
            domain_match = spec.compatibility_matches(compat_domains, domain_kind)
        except ValueError as exc:
            raise AssemblyError(
                f"component {component_id} compatibility.domain: {exc}"
            ) from exc
        if compat_domains and not domain_match:
            raise AssemblyError(
                f"component {component_id} does not support domain {domain_kind} "
                f"(supports: {', '.join(compat_domains)})"
            )
        compat_isa = compatibility["isa"]
        try:
            isa_match = spec.compatibility_matches(compat_isa, platform_isa)
        except ValueError as exc:
            raise AssemblyError(
                f"component {component_id} compatibility.isa: {exc}"
            ) from exc
        if compat_isa and platform_isa and not isa_match:
            raise AssemblyError(
                f"component {component_id} does not support isa {platform_isa} "
                f"(supports: {', '.join(compat_isa)})"
            )

        provides = [str(item) for item in component.get("provides") or []]
        if instance_raw.get("interfaces") is not None:
            interfaces = [str(item) for item in instance_raw["interfaces"]]
            for interface_id in interfaces:
                if interface_id not in provides:
                    raise AssemblyError(
                        f"instance {name}: interface {interface_id} is not "
                        f"provided by component {component_id}"
                    )
        else:
            interfaces = provides

        for interface_id in interfaces:
            try:
                spec.load_interface(root, interface_id)
            except Exception as exc:
                raise AssemblyError(f"instance {name}: {exc}") from exc
            if legacy and family_interfaces and interface_id not in family_interfaces:
                raise AssemblyError(
                    f"component {component_id} provides {interface_id}, "
                    f"which family {family.get('id')} does not define"
                )

        implementations = component.get("implementations") or {}
        impl_name = (
            "default"
            if "default" in implementations
            else next(iter(implementations), None)
        )
        impl = implementations.get(impl_name) if impl_name else {}
        config = instance_raw.get("config") or {}
        if not isinstance(config, dict):
            raise AssemblyError(f"instance {name} config must be a mapping")
        needs = [str(item) for item in instance_raw.get("needs") or []]
        resources = copy.deepcopy(instance_raw.get("resources") or [])
        if not isinstance(resources, list):
            raise AssemblyError(f"instance {name} resources must be a list")

        instance_entry = {
            "name": str(name),
            "component": f"{component_id}@{component.get('version', '0.0.0')}",
            "component_id": component_id,
            "version": str(component.get("version")),
            "source": spec.component_dir(root, component_id).relative_to(root).as_posix(),
            "domain": str(domain_name),
            "interfaces": interfaces,
            "requires": [str(item) for item in component.get("requires") or []],
            "config": copy.deepcopy(config),
            "needs": needs,
            "resources": resources,
            "implementation": impl_name,
            "path": (impl or {}).get("source"),
        }
        if instance_raw.get("endpoint") is not None:
            endpoint = instance_raw.get("endpoint")
            if (
                isinstance(endpoint, bool)
                or not isinstance(endpoint, int)
                or endpoint <= 0
                or endpoint >= 32
            ):
                raise AssemblyError(
                    f"instance {name}: endpoint must be an integer in 1..31"
                )
            instance_entry["endpoint"] = int(endpoint)
        instances[str(name)] = instance_entry
        component_docs[str(name)] = component

    for name, instance in instances.items():
        domain = domains[instance["domain"]]
        if domain["kind"] == "remote" and _has_local_resources(
            instance, component_docs[name]
        ):
            raise AssemblyError(
                f"remote domain instance {name} cannot claim local hardware resources"
            )

    explicit_links: dict[tuple[str, str], list[dict]] = {}
    raw_links = raw.get("links") or []
    if not isinstance(raw_links, list):
        raise AssemblyError("assembly.links must be a list")
    for raw_link in raw_links:
        if not isinstance(raw_link, dict):
            raise AssemblyError("assembly link must be a mapping")
        consumer_name = raw_link.get("from")
        interface_id = raw_link.get("requires")
        provider_name = raw_link.get("to")
        if consumer_name not in instances:
            raise AssemblyError(f"link references unknown consumer {consumer_name}")
        if provider_name not in instances:
            raise AssemblyError(f"link references unknown provider {provider_name}")
        if not interface_id:
            raise AssemblyError("link missing requires interface")
        consumer = instances[consumer_name]
        provider = instances[provider_name]
        if interface_id not in consumer["requires"]:
            raise AssemblyError(
                f"link {consumer_name}->{provider_name}: {consumer_name} "
                f"does not require {interface_id}"
            )
        if interface_id not in provider["interfaces"]:
            raise AssemblyError(
                f"link {consumer_name}->{provider_name}: {provider_name} "
                f"does not provide {interface_id}"
            )
        binding = raw_link.get("binding")
        if binding is not None and binding not in LINK_BINDINGS:
            raise AssemblyError(
                f"link {consumer_name}->{provider_name}: unknown binding {binding}"
            )
        key = (str(consumer_name), str(interface_id))
        entries = explicit_links.setdefault(key, [])
        if any(str(item.get("to")) == str(provider_name) for item in entries):
            raise AssemblyError(
                f"duplicate link for {consumer_name} requires {interface_id} "
                f"to {provider_name}"
            )
        entries.append(raw_link)

    legacy_bindings: dict = {}
    for key, value in (raw.get("_legacy_bindings") or {}).items():
        if isinstance(value, str):
            binding = value
        elif isinstance(value, dict):
            binding = value.get("binding")
        else:
            binding = None
        if binding in LINK_BINDINGS:
            legacy_bindings[str(key)] = binding

    links: list[dict] = []

    def append_link(
        consumer_name: str,
        interface_id: str,
        provider_name: str,
        explicit: dict | None,
    ) -> None:
        consumer = instances[consumer_name]
        consumer_domain = domains[consumer["domain"]]
        provider = instances[provider_name]
        provider_domain = domains[provider["domain"]]
        binding = None
        if explicit is not None and explicit.get("binding"):
            binding = str(explicit["binding"])
        if binding is None:
            binding = derive_binding(
                consumer["domain"],
                consumer_domain["kind"],
                provider["domain"],
                provider_domain["kind"],
            )
        override = _legacy_override(legacy_bindings, provider)
        if override and not (explicit is not None and explicit.get("binding")):
            binding = override
        if binding is None:
            raise AssemblyError(
                f"cannot derive binding for link {consumer_name} -> "
                f"{provider_name} ({interface_id})"
            )

        link: dict = {
            "consumer": consumer_name,
            "interface": interface_id,
            "provider": provider_name,
            "binding": binding,
        }
        for field in ("transport", "address", "timeout_ms"):
            if explicit is not None and field in explicit:
                link[field] = explicit[field]
        if binding == "rpc":
            transport = link.get("transport") or provider_domain.get("transport")
            address = link.get("address") or provider_domain.get("address")
            if not transport:
                transport = consumer_domain.get("transport")
            if not address:
                address = consumer_domain.get("address")
            if not transport or not address:
                raise AssemblyError(
                    f"rpc link {consumer_name}->{provider_name} "
                    f"({interface_id}) requires transport and address"
                )
            link["transport"] = str(transport)
            link["address"] = str(address)
            _check_rpc_protocol(root, interface_id)
        links.append(link)

    for consumer_name, consumer in instances.items():
        consumer_domain = domains[consumer["domain"]]
        for interface_id in consumer["requires"]:
            explicit_list = explicit_links.get((consumer_name, interface_id)) or []
            if explicit_list:
                for explicit in explicit_list:
                    append_link(
                        consumer_name,
                        interface_id,
                        str(explicit["to"]),
                        explicit,
                    )
                continue

            candidates = [
                instance["name"]
                for instance in instances.values()
                if interface_id in instance["interfaces"]
                and instance["name"] != consumer_name
            ]
            if not candidates:
                if legacy and consumer_domain["kind"] == "process":
                    continue
                raise AssemblyError(
                    f"instance {consumer_name} requires {interface_id} "
                    "but no provider is selected"
                )
            if len(candidates) > 1:
                narrowed = [
                    name for name in candidates if name in consumer["needs"]
                ]
                if len(narrowed) == 1:
                    candidates = narrowed
                else:
                    raise AssemblyError(
                        f"instance {consumer_name} requires {interface_id} "
                        f"but has multiple providers: {', '.join(candidates)}; "
                        "add an explicit link"
                    )
            append_link(consumer_name, interface_id, candidates[0], None)

    startup_order = _startup_order(instances, links)

    for domain in domains.values():
        domain["components"] = []
    for instance in instances.values():
        domains[instance["domain"]]["components"].append(instance["name"])

    _assign_endpoints(domains, instances, links)

    return {
        "apiVersion": "osa/v0",
        "kind": "AssemblyPlan",
        "source": source,
        "domains": domains,
        "instances": instances,
        "links": links,
        "defaults": copy.deepcopy(raw.get("defaults") or {}),
        "startup_order": startup_order,
    }


def providers(plan: dict) -> dict[str, str]:
    """Map interface ids to the first provider component id in plan order."""
    out: dict[str, str] = {}
    for instance in (plan.get("instances") or {}).values():
        for interface_id in instance.get("interfaces") or []:
            out.setdefault(str(interface_id), str(instance.get("component_id")))
    return out


def providers_for(plan: dict, entry_name: str) -> dict[str, str]:
    """Resolve interface providers reachable from one app entry.

    Multiple components may provide the same interface (for example USB
    storage and NVMe both provide block.v1).  The global first-provider map
    is therefore only a fallback; explicit plan links and same-domain local
    providers determine which implementation must be compiled into an app.
    """
    instances = plan.get("instances") or {}
    link_map: dict[tuple[str, str], str] = {}
    for link in plan.get("links") or []:
        consumer = str(link.get("consumer") or "")
        interface_id = str(link.get("interface") or "")
        provider = str(link.get("provider") or "")
        if consumer and interface_id and provider:
            link_map[(consumer, interface_id)] = provider
    out: dict[str, str] = {}
    seen: set[str] = set()

    def walk(name: str) -> None:
        if name in seen or name not in instances:
            return
        seen.add(name)
        instance = instances[name]
        domain = instance.get("domain")
        for interface_id in instance.get("requires") or []:
            interface_id = str(interface_id)
            provider_name = link_map.get((name, interface_id))
            if provider_name is None:
                candidates = [
                    other_name
                    for other_name, other in instances.items()
                    if other_name != name
                    and other.get("domain") == domain
                    and interface_id in (other.get("interfaces") or [])
                ]
                if len(candidates) == 1:
                    provider_name = candidates[0]
            if not provider_name or provider_name not in instances:
                continue
            provider = instances[provider_name]
            component_id = str(provider.get("component_id") or "")
            if component_id:
                out.setdefault(interface_id, component_id)
            walk(provider_name)

    walk(str(entry_name))
    for interface_id, component_id in providers(plan).items():
        out.setdefault(interface_id, component_id)
    return out


def user_apps(plan: dict) -> list[dict]:
    """Return process-domain entry apps in assembly order."""
    domains = plan.get("domains") or {}
    instances = plan.get("instances") or {}
    out: list[dict] = []
    for domain_name, domain in domains.items():
        if domain.get("kind") != "process":
            continue
        entry_ref = domain.get("entry")
        if not entry_ref:
            continue
        members = [
            instance
            for instance in instances.values()
            if instance.get("domain") == domain_name
        ]
        entry = next(
            (
                instance
                for instance in members
                if instance.get("name") == entry_ref
                or instance.get("component_id") == entry_ref
                or instance.get("component") == entry_ref
            ),
            None,
        )
        if entry is None:
            raise AssemblyError(
                f"domain {domain_name} entry {entry_ref!r} is not an instance "
                "in that domain"
            )
        config = entry.get("config") or {}
        app: dict = {
            "id": domain_name,
            "component": entry["component_id"],
            "embed": bool(config.get("embed", False)),
        }
        for key in ("args", "env", "source"):
            if key in config:
                app[key] = copy.deepcopy(config[key])
        out.append(app)
    return out
