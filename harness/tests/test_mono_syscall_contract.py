# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-21

from __future__ import annotations

import unittest
from pathlib import Path

from osa import compose, interface_verifier, spec

ROOT = Path(__file__).resolve().parents[2]


class MonoSyscallContractTest(unittest.TestCase):
    def test_mono_syscall_interface_contract(self) -> None:
        iface = spec.load_interface(ROOT, "mono.syscall.v1")
        methods = {m["name"] for m in iface.get("methods") or []}
        self.assertEqual(methods, {
            "mono_syscall_init",
            "mono_syscall_register",
            "mono_syscall_dispatch",
        })
        numbers = ((iface.get("types") or {}).get("mono_syscall_number")
                   or {}).get("values") or []
        for required in (
            "OA_MONO_SYS_WRITE",
            "OA_MONO_SYS_TICKS",
            "OA_MONO_SYS_GETPID",
            "OA_MONO_SYS_EXIT",
            "OA_MONO_SYS_GETTID",
            "OA_MONO_SYS_EXIT_GROUP",
            "OA_MONO_SYS_SET_TLS",
            "OA_MONO_SYS_GET_TLS",
            "OA_MONO_SYS_CLONE",
            "OA_MONO_SYS_FUTEX",
        ):
            self.assertIn(required, numbers)
        self.assertEqual(iface.get("version"), "1.0.0")

    def test_syscall_mono_component_matches_abi(self) -> None:
        doc = spec.load_component(ROOT, "syscall-mono")
        self.assertIn("mono.syscall.v1", doc.get("provides") or [])
        self.assertNotEqual(doc.get("status"), "planned")
        requires = set(doc.get("requires") or [])
        self.assertIn("process-mt.v1", requires)
        self.assertIn("thread.v1", requires)
        self.assertIn("futex.v1", requires)
        families = spec.normalize_compatibility(doc)["families"]
        self.assertIn("monolithic", families)
        self.assertNotIn("baremetal", families)
        impl = (doc.get("implementations") or {}).get("default") or {}
        source = spec.component_dir(ROOT, "syscall-mono") / impl["source"]
        self.assertTrue(source.is_file())
        text = source.read_text(encoding="utf-8")
        for symbol in (
            "process_mt_current",
            "process_mt_thread_current",
            "process_mt_thread_exit",
            "process_mt_exit",
            "process_mt_thread_set_tls",
            "process_mt_thread_tls",
            "process_mt_thread_create_user",
            "futex_wait",
            "futex_wake",
            "futex_remove_tid",
            "futex_remove_pid",
        ):
            self.assertIn(symbol, text)
        result = interface_verifier.verify_interface(ROOT, "mono.syscall.v1")
        self.assertTrue(result["ok"], result.get("error"))
        data = result["data"]
        self.assertIn("3/3 methods", data["summary"])
        self.assertIn("1/1 providers", data["summary"])

    def test_kernel_pro_uses_syscall_mono(self) -> None:
        doc = spec.load_component(ROOT, "kernel-pro")
        self.assertIn("mono.syscall.v1", doc.get("requires") or [])
        impl = (doc.get("implementations") or {}).get("default") or {}
        source = spec.component_dir(ROOT, "kernel-pro") / impl["source"]
        text = source.read_text(encoding="utf-8")
        self.assertIn("mono_syscall_init", text)
        self.assertIn("mono_syscall_dispatch", text)
        self.assertIn("sync_entry", text)

    def test_process_mt_profile_includes_syscall_mono(self) -> None:
        result = compose.compose(
            ROOT, ROOT / "profiles" / "process-mt-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["syscall-mono"]["component"],
                         "syscall-mono@0.1.0")
        self.assertEqual(instances["futex"]["component"], "futex@0.1.0")
        self.assertNotIn("syscall-posix", instances)

    def test_mono_posix_placeholder_reserved(self) -> None:
        iface = spec.load_interface(ROOT, "mono.posix.v1")
        self.assertEqual(iface.get("status"), "draft")
        methods = {m["name"] for m in iface.get("methods") or []}
        self.assertIn("mono_posix_init", methods)
        doc = spec.load_component(ROOT, "syscall-mono-posix")
        self.assertEqual(doc.get("status"), "planned")
        self.assertIn("mono.posix.v1", doc.get("provides") or [])
        self.assertIn("mono.syscall.v1", doc.get("requires") or [])


if __name__ == "__main__":
    unittest.main()
