# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-18

from __future__ import annotations

import unittest
from pathlib import Path

from osa import compose, spec

ROOT = Path(__file__).resolve().parents[2]


class Esp32ProfilesTest(unittest.TestCase):
    def _assert_profile(self, name: str, arch: str, toolchain: str,
                        platform: str, context: str | None = None) -> None:
        path = ROOT / "profiles" / name / "system.yml"
        result = compose.compose(ROOT, path, persist=False)
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        self.assertEqual(plan["toolchain"].split("@", 1)[0], toolchain)
        self.assertEqual(plan["platform"]["id"], platform)
        self.assertEqual(plan["platform"]["arch"], arch)
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["kernel"]["component"], "kernel@0.1.0")
        self.assertIn("serial", instances)
        self.assertIn("exception", instances)
        self.assertIn("timerh", instances)
        self.assertIn("intc", instances)
        if context is not None:
            self.assertEqual(instances["context"]["component"].split("@", 1)[0],
                             context)
            ctx = spec.load_component(ROOT, context)
            self.assertIn("context.v1", ctx.get("provides") or [])
        doc = spec.load_component(ROOT, "uart-esp32")
        self.assertIn(arch, doc.get("architectures") or [])
        self.assertIn(toolchain, doc.get("toolchains") or [])

    def test_esp32_profile_resolves(self) -> None:
        self._assert_profile(
            "esp32-qemu", "xtensa", "xtensa-esp32-elf", "esp32-qemu",
            "context-xtensa"
        )

    def test_esp32_c3_profile_resolves(self) -> None:
        self._assert_profile(
            "esp32-c3-qemu", "riscv32", "riscv32-esp-elf", "esp32-c3-qemu"
        )


if __name__ == "__main__":
    unittest.main()
