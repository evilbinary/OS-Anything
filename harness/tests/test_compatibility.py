# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-18

from __future__ import annotations

import shutil
import tempfile
import unittest
from pathlib import Path

from osa import assembly, hub, packager, spec

ROOT = Path(__file__).resolve().parents[2]


def _component_doc(compatibility: dict | None = None, architectures=None) -> dict:
    doc = {
        "apiVersion": "osa/v0",
        "kind": "Component",
        "id": "demo",
        "role": "app",
        "version": "0.1.0",
        "description": "compat test",
        "author": "test",
        "license": "Apache-2.0",
        "language": "c",
        "targets": ["qemu"],
        "provides": [],
        "implementations": {"default": {"source": "src/demo.c"}},
    }
    if compatibility is not None:
        doc["compatibility"] = compatibility
    if architectures is not None:
        doc["architectures"] = architectures
    return doc


class CompatibilityTest(unittest.TestCase):
    def test_schema_accepts_scalar_and_list(self) -> None:
        cases = [
            {"families": "microkernel", "domain": "process"},
            {
                "families": ["microkernel", "baremetal"],
                "domain": ["process", "kernel"],
            },
            {"families": "*", "domain": "*"},
            {
                "families": "re:^micro.*$",
                "domain": "re:^(kernel|process)$",
            },
            {
                "families": ["re:^bare.*$", "microkernel"],
                "domain": ["re:^host$", "kernel"],
            },
            {"isa": "armv7a"},
            {"isa": ["armv5", "armv7a"]},
            {"isa": ["re:^armv", "*"]},
        ]
        for compatibility in cases:
            with self.subTest(compatibility=compatibility):
                spec.validate_doc(
                    ROOT, _component_doc(compatibility=compatibility)
                )

    def test_schema_rejects_invalid_compatibility(self) -> None:
        for compatibility in (
            {"domain": "user"},
            {"domain": ["process", "user"]},
            {"families": ""},
            {"families": ["Bad Family"]},
            {"families": "re:"},
            {"isa": "Bad ISA"},
            {"isa": ["armv7a", ""]},
        ):
            with self.subTest(compatibility=compatibility):
                with self.assertRaises(RuntimeError):
                    spec.validate_doc(
                        ROOT, _component_doc(compatibility=compatibility)
                    )

    def test_normalize_compatibility(self) -> None:
        self.assertEqual(
            spec.normalize_compatibility(
                {
                    "compatibility": {
                        "families": "microkernel",
                        "domain": "process",
                        "isa": "armv7a",
                    }
                }
            ),
            {
                "families": ["microkernel"],
                "domain": ["process"],
                "isa": ["armv7a"],
            },
        )
        self.assertEqual(
            spec.normalize_compatibility(
                {
                    "compatibility": {
                        "families": ["baremetal", "microkernel"],
                        "domain": ["kernel", "process"],
                        "isa": ["armv5", "armv7a"],
                    }
                }
            ),
            {
                "families": ["baremetal", "microkernel"],
                "domain": ["kernel", "process"],
                "isa": ["armv5", "armv7a"],
            },
        )
        self.assertEqual(
            spec.normalize_compatibility({}),
            {"families": [], "domain": [], "isa": []},
        )
        self.assertTrue(spec.compatibility_matches([], "kernel"))
        self.assertTrue(spec.compatibility_matches(["*"], "process"))
        self.assertTrue(spec.compatibility_matches(["re:^micro"], "microkernel"))
        self.assertFalse(spec.compatibility_matches(["re:^micro$"], "microkernel"))
        with self.assertRaises(ValueError):
            spec.compatibility_matches(["re:("], "kernel")

    def _project(self, compatibility: dict, architectures=None) -> Path:
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        shutil.copytree(ROOT / "contracts", tmp / "contracts")
        (tmp / "system" / "families" / "microkernel").mkdir(parents=True)
        (tmp / "system" / "families" / "microkernel" / "family.yml").write_text(
            "id: microkernel\n", encoding="utf-8"
        )
        (tmp / "system" / "families" / "baremetal").mkdir(parents=True)
        (tmp / "system" / "families" / "baremetal" / "family.yml").write_text(
            "id: baremetal\n", encoding="utf-8"
        )
        comp = tmp / "components" / "demo"
        (comp / "src").mkdir(parents=True)
        (comp / "src" / "demo.c").write_text("", encoding="utf-8")
        doc = _component_doc(
            compatibility=compatibility, architectures=architectures
        )
        lines = [
            "apiVersion: osa/v0",
            "kind: Component",
            f"id: {doc['id']}",
            f"role: {doc['role']}",
            f"version: {doc['version']}",
            f"description: {doc['description']}",
            f"author: {doc['author']}",
            f"license: {doc['license']}",
            f"language: {doc['language']}",
            "targets: [qemu]",
            "provides: []",
        ]
        if architectures is not None:
            lines.append(
                "architectures: [" + ", ".join(architectures) + "]"
            )
        lines += ["compatibility:"]
        families = compatibility.get("families")
        domain = compatibility.get("domain")

        def scalar(value: str) -> str:
            return '"*"' if value == "*" else value

        lines.append(
            "  families: "
            + (
                scalar(families)
                if isinstance(families, str)
                else "[" + ", ".join(scalar(item) for item in families) + "]"
            )
        )
        lines.append(
            "  domain: "
            + (
                scalar(domain)
                if isinstance(domain, str)
                else "[" + ", ".join(scalar(item) for item in domain) + "]"
            )
        )
        if "isa" in compatibility:
            isa = compatibility.get("isa")
            lines.append(
                "  isa: "
                + (
                    scalar(isa)
                    if isinstance(isa, str)
                    else "[" + ", ".join(scalar(item) for item in isa) + "]"
                )
            )
        lines += [
            "implementations:",
            "  default:",
            "    source: src/demo.c",
            "",
        ]
        (comp / "component.yml").write_text("\n".join(lines), encoding="utf-8")
        return tmp

    def _system(self, *, domain_kind: str = "process") -> dict:
        return {
            "assembly": {
                "domains": {"app": {"kind": domain_kind}},
                "instances": {
                    "demo": {"component": "demo@0.1.0", "domain": "app"}
                },
                "links": [],
            }
        }

    def test_resolve_enforces_families_and_domain(self) -> None:
        tmp = self._project(
            {"families": "microkernel", "domain": "process"}
        )
        family = {"id": "microkernel"}
        plan = assembly.resolve(tmp, self._system(), family)
        self.assertEqual(plan["instances"]["demo"]["component_id"], "demo")

        with self.assertRaisesRegex(
            assembly.AssemblyError, "does not support family baremetal"
        ):
            assembly.resolve(tmp, self._system(), {"id": "baremetal"})
        with self.assertRaisesRegex(
            assembly.AssemblyError, "does not support domain kernel"
        ):
            assembly.resolve(
                tmp, self._system(domain_kind="kernel"), family
            )

    def test_resolve_accepts_multiple_values_and_wildcard(self) -> None:
        tmp = self._project(
            {
                "families": ["microkernel", "baremetal"],
                "domain": ["process", "kernel"],
            }
        )
        plan = assembly.resolve(
            tmp,
            self._system(domain_kind="kernel"),
            {"id": "baremetal"},
        )
        self.assertEqual(plan["instances"]["demo"]["component_id"], "demo")

        wildcard = self._project({"families": "*", "domain": "*"})
        plan = assembly.resolve(
            wildcard,
            self._system(domain_kind="kernel"),
            {"id": "baremetal"},
        )
        self.assertEqual(plan["instances"]["demo"]["component_id"], "demo")

    def test_resolve_supports_regex_patterns(self) -> None:
        tmp = self._project(
            {"families": "re:^micro.*$", "domain": "re:^(process|kernel)$"}
        )
        plan = assembly.resolve(
            tmp,
            self._system(domain_kind="kernel"),
            {"id": "microkernel"},
        )
        self.assertEqual(plan["instances"]["demo"]["component_id"], "demo")
        with self.assertRaisesRegex(
            assembly.AssemblyError, "does not support family baremetal"
        ):
            assembly.resolve(tmp, self._system(), {"id": "baremetal"})
        with self.assertRaisesRegex(
            assembly.AssemblyError, "does not support domain host"
        ):
            assembly.resolve(
                tmp,
                self._system(domain_kind="host"),
                {"id": "microkernel"},
            )

    def test_resolve_rejects_invalid_regex(self) -> None:
        tmp = self._project({"families": "re:(", "domain": "process"})
        with self.assertRaisesRegex(
            assembly.AssemblyError, "invalid compatibility regex"
        ):
            assembly.resolve(tmp, self._system(), {"id": "microkernel"})

    def test_resolve_enforces_isa(self) -> None:
        tmp = self._project(
            {
                "families": "microkernel",
                "domain": "process",
                "isa": "armv7a",
            },
            architectures=["arm"],
        )
        family = {"id": "microkernel"}
        with self.assertRaisesRegex(
            assembly.AssemblyError, "does not support isa armv5"
        ):
            assembly.resolve(
                tmp,
                self._system(),
                family,
                platform={"arch": "arm", "cpu": {"isa": "armv5"}},
            )
        plan = assembly.resolve(
            tmp,
            self._system(),
            family,
            platform={"arch": "arm", "cpu": {"isa": "armv7a"}},
        )
        self.assertEqual(plan["instances"]["demo"]["component_id"], "demo")
        # Missing platform cpu.isa skips ISA matching during migration.
        plan = assembly.resolve(
            tmp, self._system(), family, platform={"arch": "arm"}
        )
        self.assertEqual(plan["instances"]["demo"]["component_id"], "demo")

    def test_resolve_supports_isa_patterns(self) -> None:
        tmp = self._project(
            {
                "families": "microkernel",
                "domain": "process",
                "isa": ["re:^armv7"],
            },
            architectures=["arm"],
        )
        plan = assembly.resolve(
            tmp,
            self._system(),
            {"id": "microkernel"},
            platform={"arch": "arm", "cpu": {"isa": "armv7a"}},
        )
        self.assertEqual(plan["instances"]["demo"]["component_id"], "demo")

    def test_resolve_enforces_architecture(self) -> None:
        tmp = self._project(
            {"families": "microkernel", "domain": "process"},
            architectures=["arm64"],
        )
        family = {"id": "microkernel"}
        with self.assertRaisesRegex(
            assembly.AssemblyError, "does not support arch x86_64"
        ):
            assembly.resolve(
                tmp, self._system(), family, platform={"arch": "x86_64"}
            )
        plan = assembly.resolve(
            tmp, self._system(), family, platform={"arch": "arm64"}
        )
        self.assertEqual(plan["instances"]["demo"]["component_id"], "demo")

    def test_hub_index_includes_normalized_compatibility(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            hub_dir = Path(raw) / "hub"
            hub_dir.mkdir()
            packager.package_component(
                ROOT,
                "display-bcm2712",
                hub_dir / "drivers-display-bcm2712-0.1.0-src.tar.gz",
            )
            index = hub.build_index(ROOT, hub_dir=hub_dir)
            entry = next(
                item
                for item in index["packages"]
                if item["name"] == "display-bcm2712"
            )
            self.assertEqual(
                entry["compatibility"],
                {
                    "families": ["microkernel"],
                    "domain": ["process"],
                    "isa": ["armv8a"],
                },
            )


if __name__ == "__main__":
    unittest.main()
