# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16

from __future__ import annotations

import shutil
import tempfile
import unittest
from pathlib import Path

from osa import blockgen, compose

ROOT = Path(__file__).resolve().parents[2]


_LAYOUT_CACHE: dict[str, dict] = {}


def _layout(profile: str) -> dict:
    if profile not in _LAYOUT_CACHE:
        result = compose.compose(
            ROOT, ROOT / "profiles" / profile / "system.yml", persist=False
        )
        if not result["ok"]:
            raise AssertionError(result.get("error"))
        plan = result["data"]["plan"]["assembly"]
        _LAYOUT_CACHE[profile] = blockgen.collect_layout(ROOT, plan)
    return _LAYOUT_CACHE[profile]


class BlockGenTest(unittest.TestCase):

    def test_multi_device_profile_layout(self) -> None:
        layout = _layout("raspi5-microkernel-devices-qemu")

        vfs = layout["vfs"]
        self.assertEqual(
            [
                (d["name"], d["binding"], d["instance"], d["endpoint"],
                 d["device_id"], d["service"])
                for d in vfs["devices"]
            ],
            [
                ("root", "direct", 0, 0, 0, None),
                ("data0", "ipc", 0, 8, 0, "block"),
                ("raw0", "ipc", 0, 8, 1, "block"),
                ("extra0", "ipc", 0, 9, 0, "block2"),
            ],
        )
        self.assertEqual(
            [m["device"] for m in vfs["mounts"]],
            ["root", "data0", "extra0"],
        )
        self.assertTrue(vfs["needs_mmio"])
        self.assertEqual(vfs["grants"], [8, 9])

        block = layout["block"]
        self.assertEqual(
            [(d["name"], d["instance"]) for d in block["devices"]],
            [("data0", 1), ("raw0", 2)],
        )
        self.assertEqual(block["service"]["name"], "block")
        self.assertEqual(block["service"]["endpoint"], 8)
        self.assertEqual(block["service"]["devices"], ["data0", "raw0"])
        self.assertEqual(block["grants"], [])

        block2 = layout["block2"]
        self.assertEqual(
            [(d["name"], d["instance"]) for d in block2["devices"]],
            [("extra0", 3)],
        )
        self.assertEqual(block2["service"]["endpoint"], 9)
        self.assertEqual(block2["service"]["devices"], ["extra0"])

        probe = layout["blk-test"]
        self.assertEqual(
            [(d["name"], d["endpoint"], d["device_id"]) for d in probe["devices"]],
            [("data0", 8, 0), ("raw0", 8, 1), ("extra0", 9, 0)],
        )
        self.assertFalse(probe["needs_mmio"])
        self.assertEqual(probe["grants"], [8, 9])

    def test_single_device_layouts(self) -> None:
        direct = _layout("raspi5-microkernel-qemu")
        self.assertEqual(
            [(d["name"], d["binding"], d["instance"])
             for d in direct["vfs"]["devices"]],
            [("block", "direct", 0)],
        )
        self.assertTrue(direct["vfs"]["needs_mmio"])

        ipc = _layout("raspi5-microkernel-userdrivers-qemu")
        self.assertEqual(
            [(d["name"], d["binding"], d["endpoint"], d["device_id"],
              d["service"])
             for d in ipc["vfs"]["devices"]],
            [("blk", "ipc", 8, 0, "block")],
        )
        self.assertEqual(ipc["vfs"]["grants"], [8])
        self.assertFalse(ipc["vfs"]["needs_mmio"])
        self.assertEqual(
            [(d["name"], d["binding"], d["instance"])
             for d in ipc["block"]["devices"]],
            [("blk", "direct", 0)],
        )
        self.assertTrue(ipc["block"]["needs_mmio"])
        self.assertEqual(
            ipc["block"]["service"]["devices"],
            ["blk"],
        )
        self.assertEqual(ipc["block"]["service"]["endpoint"], 8)
        self.assertEqual(ipc["block"]["grants"], [])

    def test_generated_app_tables(self) -> None:
        layout = _layout("raspi5-microkernel-devices-qemu")
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        files = blockgen.write_apps(tmp, layout)
        common = (tmp / "oa_block_app.generated.h").read_text(encoding="utf-8")
        self.assertIn("g_oa_block_app_config", common)
        self.assertIn("OA_BLOCK_BINDING_IPC", common)

        vfs_header = (
            files["vfs"]["include_dir"] / "oa_app_config.generated.h"
        ).read_text(encoding="utf-8")
        self.assertIn("#define OA_BLOCK_MOUNT_COUNT 3", vfs_header)
        self.assertIn('{"/mnt", "data0", "oafs2"}', vfs_header)

        vfs_source = files["vfs"]["source"].read_text(encoding="utf-8")
        self.assertIn(
            '{"root", OA_BLOCK_BINDING_DIRECT, &virtio_blk_ops, 0', vfs_source
        )
        self.assertIn('{"extra0", OA_BLOCK_BINDING_IPC, 0, 0, 9, 0, "block2"}',
                      vfs_source)

        block_source = files["block"]["source"].read_text(encoding="utf-8")
        self.assertIn('"data0",\n    "raw0",', block_source)
        self.assertIn("    8,", block_source)

        probe_source = files["blk-test"]["source"].read_text(encoding="utf-8")
        self.assertIn('{"raw0", OA_BLOCK_BINDING_IPC, 0, 0, 8, 1, "block"}',
                      probe_source)


if __name__ == "__main__":
    unittest.main()
