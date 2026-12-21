# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-21

from __future__ import annotations

import unittest
from pathlib import Path

from osa import spec

ROOT = Path(__file__).resolve().parents[2]


class KernelCatalogTest(unittest.TestCase):
    def test_kernel_readme_lists_entries_and_subsystems(self) -> None:
        readme = (ROOT / "components" / "kernel" / "README.md").read_text(
            encoding="utf-8"
        )
        for name in (
            "kernel-mini",
            "kernel-posix",
            "kernel-pro",
            "microkernel",
            "unikernel",
            "process-mt",
            "syscall-mono",
            "syscall-mono-posix",
            "futex",
            "thread",
            "sched-thread",
            "thread-qemu",
            "process-mt-qemu",
            "mono-user-qemu",
            "mono-posix-qemu",
            "mono-pthread-qemu",
            "mono-musl-qemu",
            "microkernel-musl-qemu",
        ):
            self.assertIn(name, readme)

    def test_kernel_entry_and_layer_metadata(self) -> None:
        for cid in (
            "kernel",
            "kernel-mini",
            "kernel-posix",
            "kernel-pro",
            "microkernel",
            "unikernel",
        ):
            doc = spec.load_component(ROOT, cid)
            self.assertIn("kernel.v1", doc.get("provides") or [], cid)

        kernel_pro = spec.load_component(ROOT, "kernel-pro")
        self.assertIn("monolithic", kernel_pro.get("description", ""))
        self.assertIn("process-mt.v1", kernel_pro.get("requires") or [])
        self.assertIn("mono.syscall.v1", kernel_pro.get("requires") or [])
        self.assertIn("futex.v1", kernel_pro.get("requires") or [])
        self.assertIn("aarch64-none-elf",
                      kernel_pro.get("toolchains") or [])
        self.assertIn("arm64", kernel_pro.get("architectures") or [])
        self.assertIn(
            "monolithic",
            spec.normalize_compatibility(kernel_pro)["families"],
        )

        process_mt = spec.load_component(ROOT, "process-mt")
        self.assertIn("process-mt.v1", process_mt.get("provides") or [])
        self.assertIn("thread.v1", process_mt.get("requires") or [])
        self.assertIn(
            "monolithic",
            spec.normalize_compatibility(process_mt)["families"],
        )

        sched_thread = spec.load_component(ROOT, "sched-thread")
        self.assertIn("sched-thread.v1", sched_thread.get("provides") or [])

        aspace_nommu = spec.load_component(ROOT, "aspace-nommu")
        self.assertIn("process-mt.v1", aspace_nommu.get("description", ""))

        cpu_arm64 = spec.load_component(ROOT, "cpu-arm64")
        self.assertEqual(cpu_arm64.get("status"), "deprecated")


if __name__ == "__main__":
    unittest.main()
