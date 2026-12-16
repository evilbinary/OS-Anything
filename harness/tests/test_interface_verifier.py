# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16

from __future__ import annotations

import shutil
import tempfile
import unittest
from pathlib import Path

from osa import interface_verifier

ROOT = Path(__file__).resolve().parents[2]


def _temp_repo(source: str, language: str = "c") -> Path:
    tmp = Path(tempfile.mkdtemp())
    shutil.copytree(ROOT / "contracts", tmp / "contracts")
    shared = tmp / "system" / "shared"
    (shared / "abi").mkdir(parents=True)
    (shared / "bindings").mkdir(parents=True)
    (shared / "abi" / "foo.v1.yml").write_text(
        "apiVersion: osa/v0\n"
        "kind: Interface\n"
        "id: foo.v1\n"
        "version: 1.0.0\n"
        "status: draft\n"
        "summary: test interface\n"
        "author: test\n"
        "license: Apache-2.0\n"
        "methods:\n"
        "  - name: foo_add\n"
        "    inputs:\n"
        "      - { name: a, type: i32 }\n"
        "      - { name: b, type: i32 }\n"
        "    output: i32\n"
        "    side_effects: none\n"
        "compatibility:\n"
        "  abi: function-call\n"
        f"  languages: [{language}]\n",
        encoding="utf-8",
    )
    comp = tmp / "components" / "demo"
    (comp / "src").mkdir(parents=True)
    suffix = ".rs" if language == "rust" else ".c"
    (comp / "component.yml").write_text(
        "apiVersion: osa/v0\n"
        "kind: Component\n"
        "id: demo\n"
        "role: driver\n"
        "version: 0.1.0\n"
        "status: experimental\n"
        "description: test component\n"
        "author: test\n"
        "license: Apache-2.0\n"
        f"language: {language}\n"
        "targets: [host]\n"
        "provides: [foo.v1]\n"
        "requires: []\n"
        "implementations:\n"
        "  default:\n"
        f"    source: src/demo{suffix}\n",
        encoding="utf-8",
    )
    (comp / "src" / f"demo{suffix}").write_text(source, encoding="utf-8")
    return tmp


class InterfaceVerifierTest(unittest.TestCase):
    def test_block_v1_implementations_are_checked(self) -> None:
        result = interface_verifier.verify_interface(ROOT, "block.v1")
        self.assertTrue(result["ok"], result)
        data = result["data"]
        self.assertEqual(
            data["methods"],
            [
                "block_open",
                "block_close",
                "block_capacity",
                "block_read",
                "block_write",
                "block_flush",
            ],
        )
        names = {item["component"] for item in data["providers"]}
        self.assertTrue({"virtio-blk", "sdhci-rk3568", "libuser"} <= names)
        self.assertEqual(data["planned"], ["ahci", "mmc", "nvme"])
        self.assertEqual(len(data["planned"]), 3)

    def test_matching_c_function_passes(self) -> None:
        tmp = _temp_repo("int foo_add(int a, int b) { return a + b; }\n")
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        result = interface_verifier.verify_interface(tmp, "foo.v1")
        self.assertTrue(result["ok"], result)

    def test_missing_c_function_fails(self) -> None:
        tmp = _temp_repo("int foo_other(int a) { return a; }\n")
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        result = interface_verifier.verify_interface(tmp, "foo.v1")
        self.assertFalse(result["ok"])
        self.assertIn("missing function definition: foo_add", result["data"]["providers"][0]["errors"])

    def test_wrong_c_parameter_type_fails(self) -> None:
        tmp = _temp_repo("int foo_add(int a, long b) { return a + (int)b; }\n")
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        result = interface_verifier.verify_interface(tmp, "foo.v1")
        self.assertFalse(result["ok"])
        errors = result["data"]["providers"][0]["errors"]
        self.assertTrue(any("params (i32, i64) != (i32, i32)" in e for e in errors), errors)

    def test_static_c_function_fails(self) -> None:
        tmp = _temp_repo("static int foo_add(int a, int b) { return a + b; }\n")
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        result = interface_verifier.verify_interface(tmp, "foo.v1")
        self.assertFalse(result["ok"])
        self.assertIn("function must not be static", result["data"]["providers"][0]["errors"][0])

    def test_rust_function_definition_is_checked(self) -> None:
        tmp = _temp_repo(
            'pub extern "C" fn foo_add(a: i32, b: i32) -> i32 { a + b }\n',
            language="rust",
        )
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        result = interface_verifier.verify_interface(tmp, "foo.v1")
        self.assertTrue(result["ok"], result)


if __name__ == "__main__":
    unittest.main()
