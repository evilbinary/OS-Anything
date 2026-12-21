# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-21

from __future__ import annotations

import unittest
from pathlib import Path

from osa import compose, interface_verifier, spec

ROOT = Path(__file__).resolve().parents[2]


class SchedThreadContractTest(unittest.TestCase):
    def test_sched_thread_interface_contract(self) -> None:
        iface = spec.load_interface(ROOT, "sched-thread.v1")
        methods = {m["name"] for m in iface.get("methods") or []}
        self.assertEqual(methods, {"sched_thread_reset", "sched_thread_pick"})
        self.assertEqual(iface.get("version"), "1.0.0")

    def test_sched_thread_component_matches_abi(self) -> None:
        doc = spec.load_component(ROOT, "sched-thread")
        self.assertIn("sched-thread.v1", doc.get("provides") or [])
        self.assertNotEqual(doc.get("status"), "planned")
        impl = (doc.get("implementations") or {}).get("default") or {}
        source = spec.component_dir(ROOT, "sched-thread") / impl["source"]
        self.assertTrue(source.is_file())
        result = interface_verifier.verify_interface(ROOT, "sched-thread.v1")
        self.assertTrue(result["ok"], result.get("error"))
        data = result["data"]
        self.assertIn("2/2 methods", data["summary"])
        self.assertIn("1/1 providers", data["summary"])

    def test_kernel_pro_uses_thread_scheduler_without_process(self) -> None:
        doc = spec.load_component(ROOT, "kernel-pro")
        self.assertIn("kernel.v1", doc.get("provides") or [])
        self.assertNotEqual(doc.get("status"), "planned")
        requires = set(doc.get("requires") or [])
        self.assertIn("thread.v1", requires)
        self.assertIn("sched-thread.v1", requires)
        self.assertIn("process-mt.v1", requires)
        self.assertNotIn("process.v1", requires)
        self.assertNotIn("sched.v1", requires)
        impl = (doc.get("implementations") or {}).get("default") or {}
        source = spec.component_dir(ROOT, "kernel-pro") / impl["source"]
        self.assertTrue(source.is_file())
        text = source.read_text(encoding="utf-8")
        self.assertIn("process_mt_init", text)
        self.assertIn("process_mt_current", text)
        self.assertIn("thread_switch_to", text)
        self.assertIn("sched_thread_pick", text)
        self.assertNotIn("process_switch_to", text)

    def test_thread_profile_resolves(self) -> None:
        result = compose.compose(
            ROOT, ROOT / "profiles" / "thread-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        self.assertEqual(plan["family"].split("@", 1)[0], "monolithic")
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["kernel"]["component"], "kernel-pro@0.1.0")
        self.assertEqual(instances["thread"]["component"], "thread@0.1.0")
        self.assertEqual(
            instances["sched-thread"]["component"], "sched-thread@0.1.0"
        )
        self.assertEqual(instances["demo"]["component"], "thread-demo@0.1.0")
        self.assertEqual(instances["process-mt"]["component"],
                         "process-mt@0.1.0")
        self.assertEqual(instances["syscall-mono"]["component"],
                         "syscall-mono@0.1.0")
        self.assertEqual(instances["futex"]["component"], "futex@0.1.0")
        self.assertEqual(instances["aspace"]["component"],
                         "aspace-nommu@0.1.0")
        self.assertNotIn("process", instances)
        self.assertNotIn("sched", instances)

    def test_process_mt_profile_resolves(self) -> None:
        result = compose.compose(
            ROOT, ROOT / "profiles" / "process-mt-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        self.assertEqual(plan["family"].split("@", 1)[0], "monolithic")
        self.assertEqual(plan["platform"]["id"], "raspi3-qemu")
        self.assertEqual(plan["toolchain"].split("@", 1)[0],
                         "aarch64-none-elf")
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["kernel"]["component"], "kernel-pro@0.1.0")
        self.assertEqual(
            instances["process-mt"]["component"], "process-mt@0.1.0"
        )
        self.assertEqual(instances["syscall-mono"]["component"],
                         "syscall-mono@0.1.0")
        self.assertEqual(instances["futex"]["component"], "futex@0.1.0")
        self.assertEqual(instances["aspace"]["component"],
                         "aspace-arm64@0.1.0")
        self.assertEqual(instances["serial"]["component"],
                         "uart-pl011@0.1.0")
        self.assertEqual(instances["exception"]["component"],
                         "exception-arm64@0.1.0")
        self.assertEqual(instances["context"]["component"],
                         "context-arm64@0.1.0")
        self.assertEqual(instances["intc"]["component"],
                         "bcm2836-intc@0.1.0")
        self.assertEqual(instances["timerh"]["component"],
                         "timer-bcm2836@0.1.0")
        self.assertEqual(instances["mmu"]["component"],
                         "mmu-armv8a@0.1.0")
        self.assertEqual(instances["thread"]["component"], "thread@0.1.0")
        self.assertEqual(
            instances["sched-thread"]["component"], "sched-thread@0.1.0"
        )
        self.assertEqual(instances["demo"]["component"],
                         "process-mt-demo@0.1.0")
        self.assertNotIn("process", instances)
        self.assertNotIn("sched", instances)

    def test_threads_belong_to_monolithic_family(self) -> None:
        monolithic = spec.load_family(ROOT, "monolithic")
        baremetal = spec.load_family(ROOT, "baremetal")
        mono_interfaces = set((monolithic.get("interfaces") or {}).values())
        bare_interfaces = set((baremetal.get("interfaces") or {}).values())
        self.assertIn("thread.v1", mono_interfaces)
        self.assertIn("sched-thread.v1", mono_interfaces)
        self.assertIn("process-mt.v1", mono_interfaces)
        self.assertIn("mono.syscall.v1", mono_interfaces)
        self.assertIn("mono.posix.v1", mono_interfaces)
        self.assertIn("futex.v1", mono_interfaces)
        self.assertNotIn("thread.v1", bare_interfaces)
        self.assertNotIn("sched-thread.v1", bare_interfaces)
        self.assertNotIn("process-mt.v1", bare_interfaces)
        self.assertNotIn("mono.syscall.v1", bare_interfaces)
        self.assertNotIn("futex.v1", bare_interfaces)
        self.assertEqual((monolithic.get("build") or {}).get("kind"),
                         "firmware-image")
        for cid in ("kernel-pro", "thread", "sched-thread", "thread-demo",
                    "process-mt", "syscall-mono", "futex",
                    "syscall-mono-posix"):
            doc = spec.load_component(ROOT, cid)
            families = spec.normalize_compatibility(doc)["families"]
            self.assertIn("monolithic", families, cid)
            self.assertNotIn("baremetal", families, cid)


if __name__ == "__main__":
    unittest.main()
