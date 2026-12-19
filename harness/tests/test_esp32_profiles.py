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
                        platform: str, context: str,
                        kernel: str = "kernel-mini") -> None:
        path = ROOT / "profiles" / name / "system.yml"
        result = compose.compose(ROOT, path, persist=False)
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        self.assertEqual(plan["toolchain"].split("@", 1)[0], toolchain)
        self.assertEqual(plan["platform"]["id"], platform)
        self.assertEqual(plan["platform"]["arch"], arch)
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["kernel"]["component"], f"{kernel}@0.1.0")
        self.assertIn("serial", instances)
        self.assertIn("exception", instances)
        self.assertIn("timerh", instances)
        self.assertIn("intc", instances)
        self.assertEqual(instances["context"]["component"].split("@", 1)[0],
                         context)
        doc = spec.load_component(ROOT, "uart-esp32")
        self.assertIn(arch, doc.get("architectures") or [])
        self.assertIn(toolchain, doc.get("toolchains") or [])
        ctx = spec.load_component(ROOT, context)
        self.assertIn("context.v1", ctx.get("provides") or [])

    def test_esp32_profile_resolves(self) -> None:
        self._assert_profile(
            "esp32-qemu", "xtensa", "xtensa-esp32-elf", "esp32-qemu",
            "context-xtensa"
        )

    def test_esp32_c3_profile_resolves(self) -> None:
        self._assert_profile(
            "esp32-c3-qemu", "riscv32", "riscv32-esp-elf", "esp32-c3-qemu",
            "context-riscv32"
        )

    def test_esp32_c3_watch_profile_resolves(self) -> None:
        self._assert_profile(
            "esp32-c3-watch", "riscv32", "riscv32-esp-elf",
            "esp32-c3-watch", "context-riscv32", kernel="kernel"
        )
        path = ROOT / "profiles" / "esp32-c3-watch" / "system.yml"
        result = compose.compose(ROOT, path, persist=False)
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        self.assertEqual(plan["platform"]["boot"], "boot-esp32-c3")
        components = {
            name: info["component"].split("@", 1)[0]
            for name, info in plan["assembly"]["instances"].items()
        }
        self.assertEqual(components["serial"], "usb-serial-jtag")
        self.assertEqual(components["lcd"], "display-st7789")
        self.assertEqual(components["touch"], "touch-cst816s")
        self.assertEqual(components["wlan"], "wlan-esp32c3")
        self.assertEqual(components["watch"], "watch")
        self.assertEqual(components["board"], "board-esp32-c3-watch")
        self.assertIn("lvgl", components)


if __name__ == "__main__":
    unittest.main()
