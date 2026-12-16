# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16

from __future__ import annotations

import shutil
import tempfile
import unittest
from pathlib import Path

from osa import binding_plan, codegen_c, compose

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
        _LAYOUT_CACHE[profile] = binding_plan.collect_layout(ROOT, plan)
    return _LAYOUT_CACHE[profile]


class AppBindingsTest(unittest.TestCase):

    def test_multi_device_profile_layout(self) -> None:
        layout = _layout("raspi5-microkernel-devices-qemu")
        apps = layout["apps"]
        iface_id = "block.v1"

        vfs = apps["vfs"]
        self.assertEqual(
            [
                (d["name"], d["binding"], d["instance"], d["endpoint"],
                 d["device_id"], d["service"])
                for d in vfs["interfaces"][iface_id]["devices"]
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
        self.assertEqual(vfs["service_endpoint"], 0)

        block = apps["block"]
        self.assertEqual(
            [(d["name"], d["instance"])
             for d in block["interfaces"][iface_id]["devices"]],
            [("data0", 1), ("raw0", 2)],
        )
        service = block["interfaces"][iface_id]["service"]
        self.assertEqual(service["name"], "block")
        self.assertEqual(service["endpoint"], 8)
        self.assertEqual(service["devices"], ["data0", "raw0"])
        self.assertEqual(block["service_endpoint"], 8)
        self.assertTrue(block["is_service"])
        self.assertEqual(block["grants"], [])

        block2 = apps["block2"]
        self.assertEqual(
            [(d["name"], d["instance"])
             for d in block2["interfaces"][iface_id]["devices"]],
            [("extra0", 3)],
        )
        self.assertEqual(
            block2["interfaces"][iface_id]["service"]["endpoint"], 9
        )
        self.assertEqual(
            block2["interfaces"][iface_id]["service"]["devices"], ["extra0"]
        )

        probe = apps["blk-test"]
        self.assertEqual(
            [(d["name"], d["endpoint"], d["device_id"])
             for d in probe["interfaces"][iface_id]["devices"]],
            [("data0", 8, 0), ("raw0", 8, 1), ("extra0", 9, 0)],
        )
        self.assertFalse(probe["needs_mmio"])
        self.assertEqual(probe["grants"], [8, 9])

    def test_single_device_layouts(self) -> None:
        iface_id = "block.v1"
        direct = _layout("raspi5-microkernel-qemu")["apps"]
        self.assertEqual(
            [(d["name"], d["binding"], d["instance"])
             for d in direct["vfs"]["interfaces"][iface_id]["devices"]],
            [("block", "direct", 0)],
        )
        self.assertTrue(direct["vfs"]["needs_mmio"])

        ipc = _layout("raspi5-microkernel-userdrivers-qemu")["apps"]
        self.assertEqual(
            [(d["name"], d["binding"], d["endpoint"], d["device_id"],
              d["service"])
             for d in ipc["vfs"]["interfaces"][iface_id]["devices"]],
            [("blk", "ipc", 8, 0, "block")],
        )
        self.assertEqual(ipc["vfs"]["grants"], [8])
        self.assertFalse(ipc["vfs"]["needs_mmio"])
        self.assertEqual(
            [(d["name"], d["binding"], d["instance"])
             for d in ipc["block"]["interfaces"][iface_id]["devices"]],
            [("blk", "direct", 0)],
        )
        self.assertTrue(ipc["block"]["needs_mmio"])
        self.assertEqual(
            ipc["block"]["interfaces"][iface_id]["service"]["devices"],
            ["blk"],
        )
        self.assertEqual(
            ipc["block"]["interfaces"][iface_id]["service"]["endpoint"], 8
        )
        self.assertEqual(ipc["block"]["grants"], [])

    def test_generated_app_tables(self) -> None:
        layout = _layout("raspi5-microkernel-devices-qemu")
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        files = codegen_c.write_apps(tmp, layout)
        common = (tmp / "oa_block_app.generated.h").read_text(encoding="utf-8")
        self.assertIn("g_oa_block_app_config", common)
        self.assertIn("OA_BLOCK_BINDING_IPC", common)

        vfs_header = (
            files["vfs"]["include_dir"] / "oa_app_config.generated.h"
        ).read_text(encoding="utf-8")
        self.assertIn('#define OA_APP_ROOT_DEVICE "root"', vfs_header)
        self.assertIn('#define OA_APP_ROOT_FS "ext2"', vfs_header)
        self.assertIn('#define OA_APP_ROOT_PATH "/ext2"', vfs_header)
        self.assertNotIn("oa_app_mount_t", vfs_header)
        self.assertNotIn("OA_APP_MOUNT_COUNT", vfs_header)

        def block_source(app_id: str) -> str:
            for path in files[app_id]["sources"]:
                if path.name == "oa_block_app.c":
                    return path.read_text(encoding="utf-8")
            raise AssertionError("missing oa_block_app.c")

        vfs_source = block_source("vfs")
        self.assertIn(
            '{"root", OA_BLOCK_BINDING_DIRECT, &virtio_blk_ops, 0', vfs_source
        )
        self.assertIn('{"extra0", OA_BLOCK_BINDING_IPC, 0, 0, 9, 0, "block2"}',
                      vfs_source)

        block_source_text = block_source("block")
        self.assertIn('"data0",\n    "raw0",', block_source_text)
        self.assertIn("    8,", block_source_text)

        probe_source = block_source("blk-test")
        self.assertIn('{"raw0", OA_BLOCK_BINDING_IPC, 0, 0, 8, 1, "block"}',
                      probe_source)

    def test_fstab_contains_bind_and_device_mounts(self) -> None:
        from osa.families import firmware_image

        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        layout = _layout("raspi5-microkernel-devices-qemu")
        text = firmware_image._fstab_text(
            {"mounts": [{"path": "/bin", "source": "/ext2/bin"}]}, layout
        )
        self.assertIsNotNone(text)
        self.assertIn("# target source\n/bin /ext2/bin", text)
        self.assertIn("# device mountpoint fs\nroot /ext2 ext2", text)
        self.assertIn("data0 /mnt oafs2", text)
        self.assertIn("extra0 /fat fat32", text)

    def test_startup_table_default_and_config(self) -> None:
        layout = _layout("raspi5-microkernel-devices-qemu")
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        order = list(layout["apps"].keys())
        header = codegen_c.write_startup_header(tmp, layout, order)
        text = header.read_text(encoding="utf-8")
        for name in ("block", "block2", "vfs", "worker", "shell", "captest"):
            self.assertIn(f'"{name}"', text)
        self.assertNotIn('"hello"', text)

        layout["apps"]["vfs"]["config"]["startup"] = True
        layout["apps"]["shell"]["config"]["startup"] = {"cpu": 1}
        header = codegen_c.write_startup_header(tmp, layout, order)
        text = header.read_text(encoding="utf-8")
        self.assertIn('{"vfs", -1}', text)
        self.assertIn('{"shell", 1}', text)
        self.assertIn("#define OA_STARTUP_APP_COUNT 2", text)


if __name__ == "__main__":
    unittest.main()
