# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16

from __future__ import annotations

import shutil
import tempfile
import unittest
from pathlib import Path

from osa import pipeline, spec

ROOT = Path(__file__).resolve().parents[2]


def _temp_repo() -> Path:
    tmp = Path(tempfile.mkdtemp())
    shutil.copytree(ROOT / "contracts", tmp / "contracts")
    (tmp / "system" / "shared" / "abi").mkdir(parents=True)
    (tmp / "system" / "shared" / "bindings").mkdir(parents=True)
    (tmp / "system" / "shared" / "abi" / "foo.v1.yml").write_text(
        (ROOT / "system" / "shared" / "abi" / "ping.v1.yml").read_text(
            encoding="utf-8"
        ).replace("id: ping.v1", "id: foo.v1"),
        encoding="utf-8",
    )
    return tmp


class ConventionTest(unittest.TestCase):
    def test_repo_bindings_follow_interface_convention(self) -> None:
        paths = sorted((ROOT / "system/shared/bindings").glob("*.yml"))
        self.assertTrue(paths)
        for path in paths:
            with self.subTest(binding=path.name):
                spec.validate_file(ROOT, path)

    def test_binding_must_reference_existing_interface(self) -> None:
        tmp = _temp_repo()
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        path = tmp / "system/shared/bindings/foo.ipc.yml"
        path.write_text(
            "apiVersion: osa/v0\n"
            "kind: Binding\n"
            "id: foo.ipc\n"
            "interface: missing.v1\n"
            "binding: ipc\n"
            "operations:\n"
            "  - { name: ping, op: 1 }\n",
            encoding="utf-8",
        )
        with self.assertRaises(RuntimeError):
            spec.validate_file(tmp, path)

    def test_binding_name_must_match_interface_and_type(self) -> None:
        tmp = _temp_repo()
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        path = tmp / "system/shared/bindings/bar.ipc.yml"
        path.write_text(
            "apiVersion: osa/v0\n"
            "kind: Binding\n"
            "id: bar.ipc\n"
            "interface: foo.v1\n"
            "binding: ipc\n"
            "operations:\n"
            "  - { name: ping, op: 1 }\n",
            encoding="utf-8",
        )
        with self.assertRaises(RuntimeError):
            spec.validate_file(tmp, path)

    def test_binding_id_must_match_filename(self) -> None:
        tmp = _temp_repo()
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        path = tmp / "system/shared/bindings/foo.ipc.yml"
        path.write_text(
            "apiVersion: osa/v0\n"
            "kind: Binding\n"
            "id: foo.direct\n"
            "interface: foo.v1\n"
            "binding: direct\n"
            "operations:\n"
            "  - { name: ping, op: 1 }\n",
            encoding="utf-8",
        )
        with self.assertRaises(RuntimeError):
            spec.validate_file(tmp, path)

    def test_interface_id_must_match_filename(self) -> None:
        tmp = _temp_repo()
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        path = tmp / "system/shared/abi/foo.v1.yml"
        path.write_text(
            "apiVersion: osa/v0\n"
            "kind: Interface\n"
            "id: bar.v1\n"
            "version: 1.0.0\n"
            "status: draft\n"
            "summary: test\n"
            "author: test\n"
            "license: Apache-2.0\n"
            "methods:\n"
            "  - { name: ping, output: i32 }\n"
            "compatibility:\n"
            "  abi: function-call\n"
            "  languages: [c]\n",
            encoding="utf-8",
        )
        with self.assertRaises(RuntimeError):
            spec.validate_file(tmp, path)

    def test_component_rejects_codegen_metadata_fields(self) -> None:
        doc = {
            "apiVersion": "osa/v0",
            "kind": "Component",
            "id": "demo",
            "role": "driver",
            "version": "0.1.0",
            "description": "demo",
            "author": "test",
            "license": "Apache-2.0",
            "language": "c",
            "targets": ["host"],
            "provides": ["block.v1"],
            "adapters": {"block": {"ops": "demo_ops"}},
            "implementations": {"default": {"source": "src/demo.c"}},
        }
        with self.assertRaises(RuntimeError):
            spec.validate_doc(ROOT, doc)

    def test_validate_all_collects_binding_contracts(self) -> None:
        paths = {
            Path(item["path"]).as_posix()
            for item in pipeline.validate_all(ROOT)
        }
        self.assertIn("system/shared/bindings/block.ipc.yml", paths)
        self.assertIn("system/shared/abi/ping.v1.yml", paths)

    def test_validate_all_runs_interface_conformance(self) -> None:
        items = {item["path"]: item for item in pipeline.validate_all(ROOT)}
        block = items.get("verify-interface:block.v1")
        self.assertIsNotNone(block)
        self.assertTrue(block["ok"], block)
        self.assertIn("6/6 methods", block.get("summary", ""))
        ping = items.get("verify-interface:ping.v1")
        self.assertIsNotNone(ping)
        self.assertTrue(ping["ok"])
        self.assertIn("skipped", ping)


if __name__ == "__main__":
    unittest.main()
