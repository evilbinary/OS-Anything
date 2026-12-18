# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-15

from __future__ import annotations

import shutil
import tempfile
import unittest
from pathlib import Path

import yaml

from osa import assembly, compose, spec

ROOT = Path(__file__).resolve().parents[2]


def _explicit_system(domains: dict, instances: dict, links=None) -> dict:
    doc = {
        "family": "microkernel@0.1",
        "target": "qemu",
        "toolchain": "aarch64-none-elf",
        "metadata": {"name": "assembly-test"},
        "assembly": {
            "domains": domains,
            "instances": instances,
            "links": links or [],
        },
    }
    return doc


class AssemblyTest(unittest.TestCase):
    def _resolve_microkernel(self, system: dict) -> dict:
        family = spec.load_family(ROOT, "microkernel")
        toolchain = spec.load_toolchain(ROOT, "aarch64-none-elf")
        return assembly.resolve(
            ROOT,
            system,
            family,
            toolchain=toolchain,
            toolchain_id="aarch64-none-elf",
            target="qemu",
        )

    def test_legacy_profiles_have_assembly_plan(self) -> None:
        cases = {
            "raspi5-microkernel-userdrivers-qemu": "declared",
            "xiaoai-lx04": "legacy",
            "learning-os-host": "declared",
            "basic-os-qemu": "declared",
            "raspi5-microkernel-qemu": "declared",
            "rpi5": "declared",
        }
        for name, source in cases.items():
            with self.subTest(profile=name):
                result = compose.compose(
                    ROOT, ROOT / "profiles" / name / "system.yml", persist=False
                )
                self.assertTrue(result["ok"], result.get("error"))
                plan = result["data"]["plan"]
                profile = yaml.safe_load(
                    (ROOT / "profiles" / name / "system.yml").read_text()
                )
                self.assertEqual(plan["system"], profile["metadata"]["name"])
                self.assertEqual(plan["assembly"]["kind"], "AssemblyPlan")
                self.assertEqual(plan["assembly"]["source"], source)
                self.assertIn("assembly", result["data"]["lock"])

    def test_declared_process_and_kernel_links(self) -> None:
        result = compose.compose(
            ROOT, ROOT / "profiles" / "rpi5" / "system.yml", persist=False
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]["assembly"]
        self.assertEqual(plan["source"], "declared")
        self.assertEqual(plan["domains"]["kernel"]["kind"], "kernel")
        self.assertEqual(plan["domains"]["vfs"]["kind"], "process")
        self.assertEqual(plan["domains"]["vfs"]["entry"], "vfs")
        links = {
            (link["consumer"], link["interface"]): link
            for link in plan["links"]
        }
        self.assertEqual(
            links[("vfs", "block.v1")]["provider"], "block"
        )
        self.assertEqual(links[("vfs", "block.v1")]["binding"], "kernel")
        self.assertEqual(
            links[("console", "serial.v1")]["binding"], "kernel"
        )
        self.assertIn("vfs", [app["id"] for app in assembly.user_apps(plan)])

    def test_userdrivers_profile_colocates_components_and_uses_ipc(self) -> None:
        result = compose.compose(
            ROOT,
            ROOT / "profiles" / "raspi5-microkernel-userdrivers-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]["assembly"]
        self.assertEqual(plan["source"], "declared")
        self.assertEqual(plan["instances"]["vfs-core"]["domain"], "vfs")
        self.assertEqual(plan["instances"]["blocksvc"]["domain"], "block")
        self.assertEqual(plan["instances"]["blk"]["domain"], "block")
        links = {
            (link["consumer"], link["interface"]): link
            for link in plan["links"]
        }
        self.assertEqual(
            links[("block", "block-service.v1")]["provider"], "blocksvc"
        )
        self.assertEqual(
            links[("block", "block-service.v1")]["binding"], "direct"
        )
        self.assertEqual(
            links[("vfs", "block.v1")]["provider"], "blk"
        )
        self.assertEqual(
            links[("vfs", "block.v1")]["binding"], "ipc"
        )
        self.assertEqual(
            links[("vfs", "runtime.v1")]["binding"], "kernel"
        )
        self.assertEqual(
            links[("console", "serial.v1")]["provider"], "serial"
        )

    def test_embed_all_users_false_uses_per_app_embed_flags(self) -> None:
        from osa.families import firmware_image

        embedded = {"console", "init", "vfs"}
        self.assertEqual(
            firmware_image._embedded_app_symbol("console", False, embedded),
            "oa_user_console_elf",
        )
        self.assertEqual(
            firmware_image._embedded_app_symbol("init", False, embedded),
            "oa_init_elf",
        )
        self.assertIsNone(
            firmware_image._embedded_app_symbol("hello", False, embedded)
        )
        self.assertEqual(
            firmware_image._embedded_app_symbol("hello", True, set()),
            "oa_user_hello_elf",
        )

    def test_shorthand_instances_and_apps_sugar(self) -> None:
        system = {
            "assembly": {
                "domains": {"kernel": {"kind": "kernel", "entry": "microkernel"}},
                "instances": {
                    "microkernel": "microkernel@0.1.0",
                    "uart": {
                        "component": "uart-pl011@0.1.0",
                        "interfaces": ["serial.v1"],
                    },
                },
                "apps": {
                    "console": "console",
                    "vfs": {
                        "component": "system/vfs@0.1.0",
                        "embed": True,
                    },
                },
            }
        }
        raw = assembly.normalize(ROOT, system, {})
        self.assertEqual(raw["instances"]["microkernel"]["domain"], "kernel")
        self.assertEqual(raw["instances"]["uart"]["domain"], "kernel")
        self.assertEqual(raw["domains"]["console"]["kind"], "process")
        self.assertEqual(raw["domains"]["console"]["entry"], "console")
        self.assertEqual(raw["instances"]["console"]["domain"], "console")
        self.assertEqual(
            raw["instances"]["vfs"]["component"], "system/vfs@0.1.0"
        )
        self.assertTrue(raw["instances"]["vfs"]["config"]["embed"])

    def test_explicit_direct_and_kernel_and_ipc_binding(self) -> None:
        # A temporary provider/consumer pair exercises all three binding
        # derivations without relying on any one real component's domain policy.
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        shutil.copytree(ROOT / "contracts", tmp / "contracts")
        drivers = tmp / "system" / "shared" / "drivers"
        drivers.mkdir(parents=True)
        shutil.copyfile(
            ROOT / "system" / "shared" / "drivers" / "serial.v1.yml",
            drivers / "serial.v1.yml",
        )
        for name, role, provides, requires in (
            ("fake-serial", "driver", ["serial.v1"], []),
            ("fake-console", "app", [], ["serial.v1"]),
        ):
            comp = tmp / "components" / name
            (comp / "src").mkdir(parents=True)
            (comp / "src" / f"{name}.c").write_text("", encoding="utf-8")
            (comp / "component.yml").write_text(
                "apiVersion: osa/v0\n"
                "kind: Component\n"
                f"id: {name}\n"
                f"role: {role}\n"
                "version: 0.1.0\n"
                "description: test component\n"
                "author: test\n"
                "license: Apache-2.0\n"
                "language: c\n"
                "targets: [qemu]\n"
                "toolchains: [aarch64-none-elf]\n"
                "architectures: [arm64]\n"
                f"provides: {provides}\n"
                f"requires: {requires}\n"
                "compatibility:\n"
                "  families: microkernel\n"
                "  domain: [kernel, process]\n"
                "implementations:\n"
                "  default:\n"
                f"    source: src/{name}.c\n",
                encoding="utf-8",
            )
        family = spec.load_family(ROOT, "microkernel")
        toolchain = spec.load_toolchain(ROOT, "aarch64-none-elf")

        def resolve(system: dict) -> dict:
            return assembly.resolve(
                tmp,
                system,
                family,
                toolchain=toolchain,
                toolchain_id="aarch64-none-elf",
                target="qemu",
            )

        kernel_system = _explicit_system(
            {
                "kernel": {"kind": "kernel", "entry": "fake-serial"},
                "console": {"kind": "process", "entry": "fake-console"},
            },
            {
                "serial": {
                    "component": "fake-serial@0.1.0",
                    "domain": "kernel",
                    "interfaces": ["serial.v1"],
                },
                "console": {
                    "component": "fake-console@0.1.0",
                    "domain": "console",
                },
            },
        )
        plan = resolve(kernel_system)
        link = next(item for item in plan["links"] if item["consumer"] == "console")
        self.assertEqual(link["binding"], "kernel")

        direct_system = _explicit_system(
            {
                "console": {"kind": "process", "entry": "fake-console"},
            },
            {
                "serial": {
                    "component": "fake-serial@0.1.0",
                    "domain": "console",
                    "interfaces": ["serial.v1"],
                },
                "console": {
                    "component": "fake-console@0.1.0",
                    "domain": "console",
                },
            },
        )
        plan = resolve(direct_system)
        link = next(item for item in plan["links"] if item["consumer"] == "console")
        self.assertEqual(link["binding"], "direct")

        ipc_system = _explicit_system(
            {
                "console": {"kind": "process", "entry": "fake-console"},
                "serial": {"kind": "process", "entry": "fake-serial"},
            },
            {
                "serial": {
                    "component": "fake-serial@0.1.0",
                    "domain": "serial",
                    "interfaces": ["serial.v1"],
                },
                "console": {
                    "component": "fake-console@0.1.0",
                    "domain": "console",
                },
            },
        )
        plan = resolve(ipc_system)
        link = next(item for item in plan["links"] if item["consumer"] == "console")
        self.assertEqual(link["binding"], "ipc")
        self.assertEqual(plan["instances"]["serial"]["endpoint"], 8)
        self.assertEqual(plan["instances"]["serial"]["device_id"], 0)

    def test_multiple_explicit_links_for_same_interface(self) -> None:
        result = compose.compose(
            ROOT,
            ROOT / "profiles" / "raspi5-microkernel-devices-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]["assembly"]
        links = [
            (link["provider"], link["binding"])
            for link in plan["links"]
            if link["consumer"] == "vfs"
            and link["interface"] == "block.v1"
        ]
        self.assertEqual(
            links,
            [
                ("root", "direct"),
                ("data0", "ipc"),
                ("raw0", "ipc"),
                ("extra0", "ipc"),
            ],
        )
        self.assertEqual(plan["instances"]["root"]["domain"], "vfs")
        self.assertEqual(plan["instances"]["data0"]["endpoint"], 8)
        self.assertEqual(plan["instances"]["data0"]["device_id"], 0)
        self.assertEqual(plan["instances"]["raw0"]["endpoint"], 8)
        self.assertEqual(plan["instances"]["raw0"]["device_id"], 1)
        self.assertEqual(plan["instances"]["extra0"]["endpoint"], 9)
        self.assertEqual(plan["instances"]["extra0"]["device_id"], 0)

    def test_duplicate_explicit_link_to_same_provider_rejected(self) -> None:
        system = _explicit_system(
            {
                "console": {"kind": "process", "entry": "console"},
            },
            {
                "uart": {
                    "component": "uart-pl011@0.1.0",
                    "domain": "console",
                },
                "console": {
                    "component": "console@0.1.0",
                    "domain": "console",
                },
            },
            links=[
                {"from": "console", "requires": "serial.v1", "to": "uart"},
                {"from": "console", "requires": "serial.v1", "to": "uart"},
            ],
        )
        with self.assertRaises(assembly.AssemblyError):
            self._resolve_microkernel(system)

    def test_unresolved_and_ambiguous_providers(self) -> None:
        missing = _explicit_system(
            {"console": {"kind": "process", "entry": "console"}},
            {
                "console": {
                    "component": "console@0.1.0",
                    "domain": "console",
                }
            },
        )
        with self.assertRaises(assembly.AssemblyError):
            self._resolve_microkernel(missing)

        ambiguous = _explicit_system(
            {
                "kernel": {"kind": "kernel"},
                "kernel2": {"kind": "kernel"},
                "console": {"kind": "process", "entry": "console"},
            },
            {
                "uart1": {
                    "component": "uart-pl011@0.1.0",
                    "domain": "kernel",
                },
                "uart2": {
                    "component": "uart-pl011@0.1.0",
                    "domain": "kernel2",
                },
                "console": {
                    "component": "console@0.1.0",
                    "domain": "console",
                },
            },
        )
        with self.assertRaises(assembly.AssemblyError):
            self._resolve_microkernel(ambiguous)

        disambiguated = _explicit_system(
            {
                "kernel": {"kind": "kernel"},
                "kernel2": {"kind": "kernel"},
                "console": {"kind": "process", "entry": "console"},
            },
            {
                "uart1": {
                    "component": "uart-pl011@0.1.0",
                    "domain": "kernel",
                },
                "uart2": {
                    "component": "uart-pl011@0.1.0",
                    "domain": "kernel2",
                },
                "console": {
                    "component": "console@0.1.0",
                    "domain": "console",
                },
            },
            links=[
                {
                    "from": "console",
                    "requires": "serial.v1",
                    "to": "uart2",
                }
            ],
        )
        plan = self._resolve_microkernel(disambiguated)
        link = next(item for item in plan["links"] if item["consumer"] == "console")
        self.assertEqual(link["provider"], "uart2")
        self.assertEqual(link["binding"], "kernel")

    def test_needs_cycle_is_rejected(self) -> None:
        system = _explicit_system(
            {"host": {"kind": "host"}},
            {
                "a": {
                    "component": "sched@0.1.0",
                    "domain": "host",
                    "needs": ["b"],
                },
                "b": {
                    "component": "paging@0.1.0",
                    "domain": "host",
                    "needs": ["a"],
                },
            },
        )
        family = {
            "id": "sim",
            "interfaces": {"sched": "sched.v1", "paging": "vm.paging.v1"},
        }
        with self.assertRaises(assembly.AssemblyError):
            assembly.resolve(ROOT, system, family)

    def _temp_rpc_project(self) -> tuple[Path, dict]:
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        shutil.copytree(ROOT / "contracts", tmp / "contracts")
        shared = tmp / "system" / "shared"
        (shared / "abi").mkdir(parents=True)
        (shared / "bindings").mkdir(parents=True)
        (shared / "abi" / "sched.v1.yml").write_text(
            (ROOT / "system" / "shared" / "abi" / "sched.v1.yml").read_text(),
            encoding="utf-8",
        )
        (shared / "bindings" / "sched.rpc.yml").write_text(
            "apiVersion: osa/v0\n"
            "kind: Binding\n"
            "id: sched.rpc\n"
            "interface: sched.v1\n"
            "binding: rpc\n"
            "operations:\n"
            "  - { name: ping, op: 1, handler: op_ping }\n",
            encoding="utf-8",
        )
        for name, role, provides, requires in [
            ("provider", "service", ["sched.v1"], []),
            ("client", "app", [], ["sched.v1"]),
        ]:
            comp_dir = tmp / "components" / name
            (comp_dir / "src").mkdir(parents=True)
            (comp_dir / "src" / f"{name}.c").write_text("", encoding="utf-8")
            (comp_dir / "component.yml").write_text(
                "apiVersion: osa/v0\n"
                "kind: Component\n"
                f"id: {name}\n"
                f"role: {role}\n"
                "version: 0.1.0\n"
                "description: test component\n"
                "author: test\n"
                "license: Apache-2.0\n"
                "language: c\n"
                "targets: [host]\n"
                "toolchains: [native]\n"
                f"provides: {provides}\n"
                f"requires: {requires}\n"
                "implementations:\n"
                "  default:\n"
                f"    source: src/{name}.c\n",
                encoding="utf-8",
            )
        return tmp, {
            "id": "test",
            "interfaces": {"sched": "sched.v1"},
        }

    def test_rpc_link_requires_transport_address_and_protocol(self) -> None:
        tmp, family = self._temp_rpc_project()
        base_system = {
            "assembly": {
                "domains": {
                    "local": {"kind": "process", "entry": "client"},
                    "node1": {
                        "kind": "remote",
                        "transport": "tcp",
                        "address": "node1.local:7000",
                    },
                },
                "instances": {
                    "app": {"component": "client@0.1.0", "domain": "local"},
                    "store": {
                        "component": "provider@0.1.0",
                        "domain": "node1",
                        "interfaces": ["sched.v1"],
                    },
                },
            }
        }
        plan = assembly.resolve(tmp, base_system, family)
        link = plan["links"][0]
        self.assertEqual(link["binding"], "rpc")
        self.assertEqual(link["transport"], "tcp")
        self.assertEqual(link["address"], "node1.local:7000")

        yaml_doc = yaml.safe_load(yaml.safe_dump(base_system))
        del yaml_doc["assembly"]["domains"]["node1"]["transport"]
        del yaml_doc["assembly"]["domains"]["node1"]["address"]
        with self.assertRaises(assembly.AssemblyError):
            assembly.resolve(tmp, yaml_doc, family)

        with_transport = yaml.safe_load(yaml.safe_dump(base_system))
        with_transport["assembly"]["links"] = [
            {
                "from": "app",
                "requires": "sched.v1",
                "to": "store",
                "binding": "rpc",
                "transport": "tcp",
                "address": "node1.local:7000",
            }
        ]
        (tmp / "system" / "shared" / "bindings" / "sched.rpc.yml").unlink()
        with self.assertRaises(assembly.AssemblyError):
            assembly.resolve(tmp, with_transport, family)

    def test_remote_domain_rejects_local_resources(self) -> None:
        tmp, family = self._temp_rpc_project()
        manifest = tmp / "components" / "provider" / "component.yml"
        manifest.write_text(
            manifest.read_text(encoding="utf-8") + "resources:\n  mmio: true\n",
            encoding="utf-8",
        )
        system = {
            "assembly": {
                "domains": {
                    "node1": {
                        "kind": "remote",
                        "transport": "tcp",
                        "address": "node1:7000",
                    }
                },
                "instances": {
                    "store": {
                        "component": "provider@0.1.0",
                        "domain": "node1",
                    }
                },
            }
        }
        with self.assertRaises(assembly.AssemblyError):
            assembly.resolve(tmp, system, family)


if __name__ == "__main__":
    unittest.main()
