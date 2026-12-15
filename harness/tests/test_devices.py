# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-15

from __future__ import annotations

import copy
import tempfile
import unittest
from pathlib import Path

from osa import devicegen, devices, spec, util

ROOT = Path(__file__).resolve().parents[2]


class DeviceProfileTests(unittest.TestCase):
    def _profile(self) -> dict:
        return util.load_yaml(ROOT / "profiles/raspi5-microkernel-devices/system.yml")

    def test_resolve_multi_device_layout(self) -> None:
        system = self._profile()
        spec.validate_doc(ROOT, system)
        resolved, processes, block = devices.resolve(ROOT, system)
        self.assertEqual(
            list(resolved.keys()), ["root", "data0", "raw0", "extra0"]
        )
        self.assertEqual(resolved["root"]["binding"], "direct")
        self.assertEqual(resolved["root"]["target"], "vfs")
        self.assertEqual(resolved["data0"]["binding"], "ipc")
        self.assertEqual(resolved["data0"]["process"], "block")
        self.assertEqual(resolved["data0"]["device_id"], 0)
        self.assertEqual(resolved["raw0"]["device_id"], 1)
        self.assertEqual(resolved["extra0"]["process"], "block2")
        self.assertEqual(resolved["extra0"]["device_id"], 0)
        self.assertEqual(processes["block"]["endpoint"], 8)
        self.assertEqual(processes["block2"]["endpoint"], 9)
        self.assertEqual(resolved["data0"]["driver_instance"], 1)
        self.assertEqual(resolved["raw0"]["driver_instance"], 2)
        self.assertEqual(resolved["extra0"]["driver_instance"], 3)
        self.assertEqual(
            [m["path"] for m in block["mounts"]], ["/ext2", "/fat", "/mnt"]
        )

    def test_generated_headers_and_glue(self) -> None:
        system = self._profile()
        resolved, processes, block = devices.resolve(ROOT, system)
        with tempfile.TemporaryDirectory() as tmp:
            header = Path(tmp) / "oa_device_config.generated.h"
            devicegen.write_device_header(header, resolved)
            text = header.read_text(encoding="utf-8")
            self.assertIn('"raw0"', text)
            self.assertNotIn("oa_block_mount_cfg_t", text)
            mounts = Path(tmp) / "oa_block_mounts.generated.h"
            devicegen.write_block_mounts_header(mounts, block)
            mtext = mounts.read_text(encoding="utf-8")
            self.assertIn('"/mnt", "data0", 1', mtext)
            kernel_h = Path(tmp) / "oa_kernel_device_config.generated.h"
            kernel_c = Path(tmp) / "oa_kernel_device_config.generated.c"
            plan = {
                "devices": resolved,
                "device_processes": processes,
                "platform": spec.load_platform(ROOT, "raspi5-qemu"),
            }
            devicegen.write_kernel_config(ROOT, plan, kernel_h, kernel_c)
            htext = kernel_h.read_text(encoding="utf-8")
            ctext = kernel_c.read_text(encoding="utf-8")
            self.assertIn("g_oa_kernel_device_apps[]", htext)
            self.assertIn("oa_kernel_app_mmio(", htext)
            self.assertIn('{"block2", oa_user_block2_elf', ctext)
            self.assertIn("g_oa_kernel_device_app_count = 2", ctext)
        plan = {"devices": resolved}
        vfs_glue = devicegen.app_glue(plan, "vfs")
        self.assertIn('oa_block_streq(name, "root")', vfs_glue)
        block_glue = devicegen.app_glue(plan, "block")
        self.assertIn('{0, "data0", &virtio_blk_driver_ops, 1}', block_glue)
        self.assertIn('{1, "raw0", &virtio_blk_driver_ops, 2}', block_glue)
        block2_glue = devicegen.app_glue(plan, "block2")
        self.assertIn('{0, "extra0", &virtio_blk_driver_ops, 3}', block2_glue)
        self.assertIsNone(devicegen.app_glue(plan, "shell"))

    def test_rejects_both_target_and_process(self) -> None:
        system = self._profile()
        bad = copy.deepcopy(system)
        bad["devices"]["root"]["process"] = "block"
        with self.assertRaises(devices.DeviceError):
            devices.resolve(ROOT, bad)

    def test_rejects_unknown_mount_device(self) -> None:
        system = self._profile()
        bad = copy.deepcopy(system)
        bad["block"]["mounts"][0]["device"] = "missing"
        with self.assertRaises(devices.DeviceError):
            devices.resolve(ROOT, bad)

    def test_rejects_dependency_cycle(self) -> None:
        system = {
            "build": {"user_apps": [{"id": "vfs", "component": "system/vfs"}]},
            "devices": {
                "root": {
                    "interfaces": ["block.v1"],
                    "driver": "virtio-blk@0.1.0",
                    "target": "vfs",
                    "needs": ["root"],
                }
            },
        }
        with self.assertRaises(devices.DeviceError):
            devices.resolve(ROOT, system)


if __name__ == "__main__":
    unittest.main()
