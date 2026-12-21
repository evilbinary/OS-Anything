# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-21

from __future__ import annotations

import unittest
from pathlib import Path

from osa import interface_verifier, spec

ROOT = Path(__file__).resolve().parents[2]


class ProcessMtContractTest(unittest.TestCase):
    def test_process_mt_interface_contract(self) -> None:
        iface = spec.load_interface(ROOT, "process-mt.v1")
        methods = {m["name"] for m in iface.get("methods") or []}
        self.assertEqual(len(methods), 39)
        for required in (
            "process_mt_init",
            "process_mt_create",
            "process_mt_create_user",
            "process_mt_fork",
            "process_mt_current",
            "process_mt_set_current",
            "process_mt_exit",
            "process_mt_wait",
            "process_mt_block",
            "process_mt_wake",
            "process_mt_raise_event",
        ):
            self.assertIn(required, methods)
        self.assertTrue(all(name.startswith("process_mt_") for name in methods))
        self.assertEqual(iface.get("version"), "1.0.0")

    def test_legacy_process_v1_is_untouched(self) -> None:
        iface = spec.load_interface(ROOT, "process.v1")
        self.assertEqual(iface.get("version"), "1.3.0")
        self.assertNotIn("process_mt_pid_t", iface.get("types") or {})
        self.assertNotIn("process_mt_entry_t", iface.get("types") or {})

    def test_process_mt_component_fuses_thread_and_matches_abi(self) -> None:
        doc = spec.load_component(ROOT, "process-mt")
        self.assertIn("process-mt.v1", doc.get("provides") or [])
        self.assertNotIn("process.v1", doc.get("provides") or [])
        self.assertNotEqual(doc.get("status"), "planned")
        self.assertIn("thread.v1", doc.get("requires") or [])
        families = spec.normalize_compatibility(doc)["families"]
        self.assertIn("monolithic", families)
        self.assertNotIn("baremetal", families)
        impl = (doc.get("implementations") or {}).get("default") or {}
        source = spec.component_dir(ROOT, "process-mt") / impl["source"]
        self.assertTrue(source.is_file())
        text = source.read_text(encoding="utf-8")
        for symbol in (
            "thread_init",
            "thread_create",
            "thread_create_user",
            "thread_clone_user",
            "thread_exit_group",
            "thread_join",
        ):
            self.assertIn(symbol, text)
        result = interface_verifier.verify_interface(ROOT, "process-mt.v1")
        self.assertTrue(result["ok"], result.get("error"))
        data = result["data"]
        self.assertIn("39/39 methods", data["summary"])
        self.assertIn("1/1 providers", data["summary"])

    def test_process_mt_demo_uses_process_layer(self) -> None:
        doc = spec.load_component(ROOT, "process-mt-demo")
        self.assertIn("process-mt.v1", doc.get("requires") or [])
        self.assertNotEqual(doc.get("status"), "planned")
        impl = (doc.get("implementations") or {}).get("default") or {}
        source = spec.component_dir(ROOT, "process-mt-demo") / impl["source"]
        self.assertTrue(source.is_file())
        text = source.read_text(encoding="utf-8")
        for symbol in (
            "process_mt_create_user",
            "process_mt_exit",
            "process_mt_wait",
        ):
            self.assertIn(symbol, text)
        self.assertNotIn("process_mt_init", text)
        kernel_pro = spec.load_component(ROOT, "kernel-pro")
        impl = (kernel_pro.get("implementations") or {}).get("default") or {}
        source = spec.component_dir(ROOT, "kernel-pro") / impl["source"]
        self.assertIn(
            "process_mt_init", source.read_text(encoding="utf-8")
        )


if __name__ == "__main__":
    unittest.main()
