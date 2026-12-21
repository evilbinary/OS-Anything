# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-18

from __future__ import annotations

import unittest
from pathlib import Path

from osa import spec

ROOT = Path(__file__).resolve().parents[2]


class ContextContractTest(unittest.TestCase):
    def test_context_v1_extended_abi(self) -> None:
        iface = spec.load_interface(ROOT, "context.v1")
        methods = {m["name"] for m in iface.get("methods") or []}
        for required in (
            "context_init",
            "context_create",
            "context_create_user",
            "context_clone",
            "context_switch",
            "context_activate",
            "context_deactivate",
            "context_bind_aspace",
            "context_set_aspace_switch",
            "context_frame_get",
            "context_frame_set",
            "context_get_reg",
            "context_set_reg",
            "context_set_tls",
            "context_get_tls",
        ):
            self.assertIn(required, methods)
        self.assertEqual(iface.get("version"), "1.3.0")
        self.assertIn("OA_CONTEXT_FLAG_KERNEL",
                      ((iface.get("types") or {}).get("context_flags") or {})
                      .get("values") or [])
        self.assertNotIn("v2", iface.get("id", ""))

    def test_context_providers_are_active(self) -> None:
        for cid in (
            "context-arm64",
            "context-riscv64",
            "context-riscv32",
            "context-x86",
            "context-armv7m",
            "context-xtensa",
        ):
            doc = spec.load_component(ROOT, cid)
            self.assertIn("context.v1", doc.get("provides") or [])
            self.assertNotEqual(doc.get("status"), "planned")
            impl = (doc.get("implementations") or {}).get("default") or {}
            self.assertTrue((spec.component_dir(ROOT, cid) / impl["source"]).is_file())

    def test_exception_vectors_use_context_frame_macros(self) -> None:
        arm = (ROOT / "components/kernel/exception-arm64/src/vectors.S").read_text(
            encoding="utf-8"
        )
        self.assertIn('context_frame_arm64.inc', arm)
        self.assertIn("OA_CONTEXT_SAVE_FRAME", arm)
        self.assertIn("OA_CONTEXT_RESTORE_FRAME", arm)
        rv = (ROOT / "components/kernel/exception-riscv64/src/vectors.S").read_text(
            encoding="utf-8"
        )
        self.assertIn('context_frame_riscv64.inc', rv)
        self.assertIn("OA_CONTEXT_SAVE_TRAP", rv)
        self.assertIn("OA_CONTEXT_RESTORE_TRAP", rv)

    def test_process_and_kernel_use_extended_context(self) -> None:
        process = (ROOT / "components/kernel/process/src/process.c").read_text(
            encoding="utf-8"
        )
        self.assertIn("context_create_user", process)
        self.assertIn("context_clone", process)
        self.assertIn("context_activate", process)
        self.assertIn("context_set_reg", process)
        self.assertNotIn("exception_frame_create_user", process)
        self.assertNotIn("OA_EXCEPTION_FRAME_SIZE", process)
        for name in (
            "raspi5-qemu",
            "raspi5-microkernel-qemu",
            "basic-os-qemu",
            "riscv-virt-qemu",
            "x86-64-qemu",
            "esp32-qemu",
            "esp32-c3-qemu",
        ):
            raw = (ROOT / "profiles" / name / "system.yml").read_text(encoding="utf-8")
            self.assertIn("context-", raw, name)


if __name__ == "__main__":
    unittest.main()
